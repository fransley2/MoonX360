#include "xdk.h"
#include "video_shared.h"
#include <xgraphics.h>
#include <malloc.h>
#include <string.h>

extern "C" {
#include <libavcodec/avcodec.h>
}

struct shared_video_layout {
    int width,height;
    UINT pitch[3],offset[3],visible_bytes[3],total;
    D3DTexture texture[3];
};

struct shared_video_frame {
    volatile LONG refs;
    bool physical;
    BYTE *memory;
    shared_video_layout layout;
};

/* Only the single decode producer allocates or changes the pool. Consumers
 * release refs with interlocked operations after dropping the frame or fence. */
static shared_video_frame pool[8];
static shared_video_layout current_layout;

static bool make_layout(AVCodecContext *c,shared_video_layout *layout)
{
    memset(layout,0,sizeof(*layout));
    const int w=c->width,h=c->height;
    if (w<=0 || h<=0 || w>1920 || h>1080 || (w&1) || (h&1))
        return false;
    int padded_w=w,padded_h=h,align[AV_NUM_DATA_POINTERS];
    avcodec_align_dimensions2(c,&padded_w,&padded_h,align);
    if (padded_w<w || padded_h<h || padded_w>2048 || padded_h>1120)
        return false;

    UINT offset=0;
    for (int i=0;i<3;i++) {
        const int shift=i!=0;
        const int pw=w>>shift, ph=h>>shift;
        const int cw=(padded_w+shift)>>shift, ch=(padded_h+shift)>>shift;
        UINT min_size=0,texture_size=0;
        XGTEXTURE_DESC desc;
        D3DTexture *tex=&layout->texture[i];
        min_size=XGSetTextureHeader(pw,ph,1,0,D3DFMT_LIN_L8,0,0,0,0,tex,NULL,NULL);
        if (!min_size) return false;
        XGGetTextureDesc(tex,0,&desc);
        UINT pitch=desc.RowPitch;
        if (pitch<(UINT)cw) pitch=((UINT)cw+255u)&~255u;
        if (!pitch || align[i]<=0 || (pitch % (UINT)align[i])) return false;
        texture_size=XGSetTextureHeader(pw,ph,1,0,D3DFMT_LIN_L8,0,0,0,pitch,tex,NULL,NULL);
        XGGetTextureDesc(tex,0,&desc);
        if (!texture_size || desc.RowPitch!=pitch || desc.Width!=(UINT)pw || desc.Height!=(UINT)ph)
            return false;
        layout->offset[i]=offset;
        layout->pitch[i]=pitch;
        layout->visible_bytes[i]=pitch*ph;
        const UINT decoder_size=pitch*ch+128u;
        const UINT needed=decoder_size>texture_size?decoder_size:texture_size;
        offset+=(needed+4095u)&~4095u;
    }
    layout->width=w;layout->height=h;layout->total=offset;
    return true;
}

static shared_video_frame *allocate_frame(const shared_video_layout &layout)
{
    for (unsigned i=0;i<sizeof(pool)/sizeof(pool[0]);i++) {
        shared_video_frame *f=pool+i;
        if (InterlockedCompareExchange(&f->refs,0,0)!=0) continue;
        if (!f->memory || f->layout.width!=layout.width || f->layout.height!=layout.height ||
            f->layout.total!=layout.total ||
            memcmp(f->layout.pitch,layout.pitch,sizeof(layout.pitch))) {
            if (f->memory) XPhysicalFree(f->memory);
            f->memory=(BYTE *)XPhysicalAlloc(layout.total,MAXULONG_PTR,4096,PAGE_READWRITE);
            if (!f->memory) break;
            memset(f->memory,0,layout.total);
            f->layout=layout;
            for (int k=0;k<3;k++)
                XGOffsetResourceAddress(&f->layout.texture[k],f->memory+layout.offset[k]);
        }
        f->physical=true;
        InterlockedExchange(&f->refs,1);
        return f;
    }

    /* A live MPEG picture requires stable strides even if GPU slots are full.
     * Preserve the exact pitch for an ordinary CPU-backed frame and upload it. */
    shared_video_frame *f=(shared_video_frame *)calloc(1,sizeof(*f));
    if (!f) return NULL;
    f->memory=(BYTE *)_aligned_malloc(layout.total,128);
    if (!f->memory) { free(f);return NULL; }
    f->layout=layout;f->refs=1;
    memset(f->memory,0,layout.total);
    return f;
}

static int shared_get_buffer(AVCodecContext *c,AVFrame *f)
{
    if (c->pix_fmt!=AV_PIX_FMT_YUV420P && c->pix_fmt!=AV_PIX_FMT_YUVJ420P)
        return avcodec_default_get_buffer(c,f);
    if (current_layout.width!=c->width || current_layout.height!=c->height) {
        shared_video_layout layout;
        if (!make_layout(c,&layout))
            return avcodec_default_get_buffer(c,f);
        current_layout=layout;
    }
    shared_video_frame *memory=allocate_frame(current_layout);
    if (!memory) return AVERROR(ENOMEM);
    for (int i=0;i<3;i++) {
        f->base[i]=f->data[i]=memory->memory+memory->layout.offset[i];
        f->linesize[i]=memory->layout.pitch[i];
    }
    f->extended_data=f->data;
    f->opaque=memory;
    f->type=FF_BUFFER_TYPE_USER;
    return 0;
}

static void shared_release_buffer(AVCodecContext *c,AVFrame *f)
{
    if (f->type!=FF_BUFFER_TYPE_USER) {
        avcodec_default_release_buffer(c,f);
        return;
    }
    shared_video_release((shared_video_frame *)f->opaque);
    memset(f->data,0,sizeof(f->data));
    memset(f->base,0,sizeof(f->base));
    f->opaque=NULL;
}

static int shared_reget_buffer(AVCodecContext *c,AVFrame *f)
{
    if (f->data[0] && f->type==FF_BUFFER_TYPE_USER) {
        /* These stream decoders request new references via get_buffer.
         * Refuse writable aliasing if a future decoder uses reget_buffer. */
        shared_video_frame *mem=(shared_video_frame *)f->opaque;
        return mem && InterlockedCompareExchange(&mem->refs,0,0)==1 ? 0 : AVERROR(EINVAL);
    }
    return avcodec_default_reget_buffer(c,f);
}

void shared_video_configure(AVCodecContext *codec)
{
    codec->flags|=CODEC_FLAG_EMU_EDGE;
    codec->get_buffer=shared_get_buffer;
    codec->release_buffer=shared_release_buffer;
    codec->reget_buffer=shared_reget_buffer;
    memset(&current_layout,0,sizeof(current_layout));
}

shared_video_frame *shared_video_candidate(const AVFrame *f,int *why)
{
    int reason=SHARED_FALLBACK_NOT_USER;
    shared_video_frame *mem=NULL;
    if (f->type==FF_BUFFER_TYPE_USER && f->opaque) {
        mem=(shared_video_frame *)f->opaque;
        if (!mem->physical) reason=SHARED_FALLBACK_NOT_PHYSICAL;
        else if (f->width!=mem->layout.width || f->height!=mem->layout.height) reason=SHARED_FALLBACK_SIZE;
        else {
            reason=-1;
            for (int i=0;i<3;i++)
                if (f->data[i]!=mem->memory+mem->layout.offset[i] ||
                    f->linesize[i]!=(int)mem->layout.pitch[i]) reason=SHARED_FALLBACK_LAYOUT;
        }
    }
    if (why) *why=reason;
    return reason<0?mem:NULL;
}

void shared_video_retain(shared_video_frame *f) { InterlockedIncrement(&f->refs); }
void shared_video_release(shared_video_frame *f)
{
    const bool physical=f->physical;
    if (InterlockedDecrement(&f->refs)==0 && !physical) {
        _aligned_free(f->memory);
        free(f);
    }
}

void shared_video_writeback(shared_video_frame *f)
{
    for (int i=0;i<3;i++) {
        const BYTE *data=f->memory+f->layout.offset[i];
        for (UINT offset=0;offset<f->layout.visible_bytes[i];offset+=128)
            __dcbst(offset,data);
    }
    __sync();
}

void shared_video_invalidate(D3DDevice *d,shared_video_frame *f)
{
    for (int i=0;i<3;i++)
        d->InvalidateGpuCache(f->memory+f->layout.offset[i],
                              f->layout.visible_bytes[i],D3DINVALIDATEGPUCACHE_INLINE);
}

D3DTexture *shared_video_texture(shared_video_frame *f,int plane)
{
    return &f->layout.texture[plane];
}

void shared_video_trim(void)
{
    for (unsigned i=0;i<sizeof(pool)/sizeof(pool[0]);i++) {
        shared_video_frame *f=pool+i;
        if (f->memory && InterlockedCompareExchange(&f->refs,0,0)==0) {
            XPhysicalFree(f->memory);
            f->memory=NULL;
        }
    }
}
