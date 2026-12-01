/* Original Xenonlight menu renderer. No video shader/state ownership changes. */
#include "xdk.h"
#include "../../src/performance.h"
#include <d3dx9shader.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/ui/ui.h"
#include "../../src/ui/draw.h"
#include "../../src/platform.h"
#include "../../src/launch_cover.h"
#include "../../src/ui_layout_geometry.h"

#define GLYPH_W 1024
#define GLYPH_H 512
#define GLYPH_MAX 2048
#define GLYPH_HASH_SIZE 4096
#define IMAGE_MAX 19 /* twelve covers, two transition backgrounds, custom image, button atlas, brand icon, Host Hub contour + glow */
struct ui_vertex {float x,y,u,v;DWORD color;};
struct glyph_slot {const void *key;int x,y,w,h;};
struct image_slot {const void *key;DWORD generation;int w,h;D3DTexture *texture;unsigned stamp;};
static D3DVertexDeclaration *ui_decl;
static D3DVertexShader *ui_vs;
static D3DPixelShader *ui_texture_ps,*ui_shape_ps,*ui_solid_ps,*launch_ps;
static D3DPixelShader *backdrop_ps; /* optional: a compile failure keeps the gradient */
static bool backdrop_tried;
static D3DTexture *glyph_texture;
static uint32_t *glyph_pixels;
static glyph_slot glyphs[GLYPH_MAX];
static short glyph_hash[GLYPH_HASH_SIZE];
static int glyph_count,pack_x,pack_y,pack_row;
static unsigned glyph_upload_count;
static image_slot images[IMAGE_MAX];
struct image_failure {const void *key;DWORD generation,at;int w,h;bool used;};
static image_failure image_failures[IMAGE_MAX];
static unsigned next_image_failure;
static unsigned frame_stamp;
static DWORD previous_fence;
static bool glyph_dirty;
static ui_vertex batch[6*256];
static const char ui_shader[]=
    "struct P {float2 pos:POSITION;float2 uv:TEXCOORD0;float4 color:COLOR0;};"
    "struct R {float4 pos:POSITION;float2 uv:TEXCOORD0;float4 color:COLOR0;};"
    "R vertex(P p){R r;r.pos=float4(p.pos,0,1);r.uv=p.uv;r.color=p.color;return r;}"
    "sampler atlas:register(s0);"
    "float4 sample_ui(R p):COLOR{return tex2D(atlas,p.uv)*p.color;}"
    "float4 solid_ui(float4 color:COLOR0):COLOR{return color;}"
    "float4 box:register(c0);float4 upper:register(c1);float4 lower:register(c2);"
    "struct S {float2 uv:TEXCOORD0;};"
    "float4 shape(S p):COLOR {float4 c=lerp(upper,lower,p.uv.y);"
    "if(box.z>0 || box.w>0){float2 q=abs((p.uv-.5)*box.xy)-(.5*box.xy-box.z);"
    "float d=length(max(q,0))+min(max(q.x,q.y),0)-box.z;"
    "c.a*=saturate(.5-d);if(box.w>0)c.a*=saturate(d+box.w+.5);}return c;}"
    "sampler words:register(s1);sampler scene:register(s2);sampler previous:register(s3);"
    "float4 rect:register(c3);float4 phase:register(c4);float4 flags:register(c5);"
    "float4 detail:register(c6);float4 text_layout:register(c7);float4 layout:register(c8);"
    "float4 bd_res:register(c9);float4 bd_acc:register(c10);float4 bd_sec:register(c11);"
    "float4 bd_top:register(c12);float4 bd_base:register(c13);float4 bd_glow:register(c14);float4 bd_misc:register(c15);"
    "float bd_tri(float x){float f=abs(frac(x)-.5)*4-1;return f*(1.5-.5*f*f);}"
    "float bd_soft(float d,float w){float k=saturate(1-abs(d)/w);return k*k*(3-2*k);}"
    "float4 backdrop(S p):COLOR{"
    " float2 uv=p.uv;float t=bd_res.z;float k=bd_misc.x;"
    " float3 c=lerp(bd_top.rgb,bd_base.rgb,uv.y);"
    " float3 a=bd_acc.rgb*k,b=bd_sec.rgb*k;"
    " if(bd_res.w<1.5){"
    "  float y1=.44+.10*bd_tri(uv.x*.52+t*.031)+.045*bd_tri(uv.x*1.07-t*.019);"
    "  float y2=.28+.07*bd_tri(uv.x*.40-t*.024);"
    "  float y3=.62+.06*bd_tri(uv.x*.73+t*.016);"
    "  c+=a*(.22*bd_soft(uv.y-y1,.30)+.11*bd_soft(uv.y-y3,.25))+b*.13*bd_soft(uv.y-y2,.26);"
    " }else if(bd_res.w<2.5){"
    "  float y1=.24+.07*bd_tri(uv.x*.61+t*.027)+.03*bd_tri(uv.x*1.9-t*.041);"
    "  float y2=.34+.06*bd_tri(uv.x*.47-t*.022)+.02*bd_tri(uv.x*2.3+t*.035);"
    "  float s1=bd_soft(uv.y-y1,.11),s2=bd_soft(uv.y-y2,.15);"
    "  float veil=saturate(1-(uv.y-y1)*2.2)*step(y1,uv.y)*.10;"
    "  c+=a*(.42*s1+veil*.6)+b*.24*s2;"
    " }else{"
    "  float y1=.40+.12*bd_tri(uv.x*.30+uv.y*.20+t*.012);"
    "  float y2=.70+.10*bd_tri(uv.x*.26-t*.010);"
    "  c+=a*.16*bd_soft(uv.y-y1,.55)+b*.10*bd_soft(uv.y-y2,.45);"
    " }"
    " if(bd_glow.z>0){float2 gd=(uv*bd_res.xy-bd_glow.xy)/bd_glow.z;float g=saturate(1-dot(gd,gd)*.22);c+=a*g*g*g*.16;}"
    " c+=(frac(dot(uv*bd_res.xy,float2(.0637,.1051)))-.5)*.005;"
    " return float4(c,1);"
    "}"
    "float4 opening(S p):COLOR {"
    " float2 xy=p.uv*float2(layout.x,720);"
    " float3 top_c=float3(12,17,22)/255,bot_c=float3(6,9,12)/255;"
    " float3 c=lerp(top_c,bot_c,p.uv.y);"
    " float2 vc=p.uv-0.5;float vig=saturate(1.0-dot(vc,vc)*1.35);"
    " c*=(0.72+0.28*vig);"
    " float2 amb=(xy-float2(layout.x*0.5,290))/float2(420,300);"
    " float aura_bg=exp(-dot(amb,amb)*2.2)*phase.w;"
    " c+=lerp(float3(0.05,0.08,0.11),detail.yzw*0.12,0.35)*aura_bg;"
    " if(flags.x>0)c=lerp(tex2D(scene,p.uv).rgb,c,phase.w);"
    " float2 c_half=rect.zw*0.5;float cr=min(12.0,min(c_half.x,c_half.y));"
    " float2 cq=abs(xy-(rect.xy+c_half))-(c_half-cr);"
    " float d_cov=length(max(cq,0))+min(max(cq.x,cq.y),0)-cr;"
    " if(d_cov>0&&d_cov<44){"
    "  c*=1.0-exp(-d_cov*0.11)*0.52*phase.w;"
    "  c+=lerp(float3(0.68,0.78,0.86),detail.yzw,0.25)*exp(-d_cov*0.085)*0.13*phase.w;"
    " }"
    " float cov_a=saturate(0.5-d_cov);"
    " if(cov_a>0){"
    "  float2 q=saturate((xy-rect.xy)/rect.zw);"
    "  float3 fallback=float3(32,39,42)/255;"
    "  float2 logo=float2((xy.x-rect.x-rect.z*.5+256)/512,(xy.y-rect.y-rect.w*.5+24)/48);"
    "  if(all(logo>=0)&&all(logo<=1)){float4 g=tex2D(words,float2(logo.x,(text_layout.w+logo.y*48)/512));fallback=lerp(fallback,g.rgb,g.a);}"
    "  if(flags.w>0){float4 old=tex2D(previous,q);fallback=lerp(fallback,old.rgb,old.a);}"
    "  float4 art=tex2D(atlas,q);float3 card_c=lerp(fallback,art.rgb,art.a*phase.z);"
    "  float rim=saturate(1.3-abs(d_cov+0.6))*0.28*phase.w;"
    "  card_c=lerp(card_c,float3(0.86,0.92,0.96),rim);"
    "  c=lerp(c,card_c,cov_a);"
    " }"
    " float2 t=(xy-float2(layout.y,472))/float2(512,48);"
    " if(all(t>=0)&&all(t<=1)){float4 g=tex2D(words,float2(t.x,t.y*48/512));c=lerp(c,g.rgb,g.a*phase.y);}"
    " t=(xy-float2(layout.y,520))/float2(512,text_layout.y);"
    " if(all(t>=0)&&all(t<=1)){float4 g=tex2D(words,float2(t.x,(text_layout.x+flags.y*text_layout.y+t.y*text_layout.y)/512));c=lerp(c,g.rgb,g.a*phase.y);}"
    " float2 sp=xy-float2(layout.x*0.5,562);"
    " float dist=abs(length(sp)-10.5);"
    " if(dist<7.0){"
    "  float ang=frac((layout.w-atan2(sp.y,sp.x))*0.15915494);"
    "  float tail=saturate(1.0-ang/0.65);float fade=tail*tail;"
    "  c+=detail.yzw*exp(-dist*0.55)*(0.05+0.16*fade)*phase.y;"
    "  float ring=saturate(1.65-dist);"
    "  if(ring>0){"
    "   float3 sc=lerp(float3(46,56,62)/255,lerp(detail.yzw,float3(0.80,0.96,0.84),fade*0.30),fade);"
    "   c=lerp(c,sc,ring*(0.38+0.62*fade)*phase.y);"
    "  }"
    " }"
    " float2 pill_half=float2(min(270.0,layout.x*0.5-60.0),16.0);"
    " float2 pq=abs(xy-float2(layout.x*0.5,610))-(pill_half-16.0);"
    " float d_pill=length(max(pq,0))+min(max(pq.x,pq.y),0)-16.0;"
    " float pill_a=saturate(0.5-d_pill);"
    " if(pill_a>0){"
    "  c=lerp(c,float3(0.08,0.11,0.14),0.36*pill_a*phase.y);"
    "  float pb=saturate(1.1-abs(d_pill+0.5))*0.14*phase.y;"
    "  c=lerp(c,float3(0.70,0.78,0.84),pb);"
    " }"
    " t=(xy-float2(layout.y,586))/float2(512,48);"
    " if(all(t>=0)&&all(t<=1)){float4 g=tex2D(words,float2(t.x,(48+t.y*48)/512));c=lerp(c,g.rgb,g.a*phase.y);}"
    " t=(xy-float2(layout.y,648))/float2(512,24);"
    " if(all(t>=0)&&all(t<=1)){float4 g=tex2D(words,float2(t.x,(text_layout.z+detail.x*24+t.y*24)/512));c=lerp(c,g.rgb,g.a*phase.y);}"
    " return float4(c,phase.x);"
    "}"
;

static ID3DXBuffer *compile_ui(const char *entry,const char *profile) {
    ID3DXBuffer *code=NULL,*error=NULL;
    HRESULT hr=D3DXCompileShader(ui_shader,(UINT)strlen(ui_shader),NULL,NULL,entry,profile,0,&code,&error,NULL);
    if(error){OutputDebugStringA((const char*)error->GetBufferPointer());error->Release();}
    return SUCCEEDED(hr)?code:NULL;
}
static bool initialize(D3DDevice *d) {
    if(ui_decl && ui_vs && ui_texture_ps && ui_shape_ps && ui_solid_ps && launch_ps)return true;
    static const D3DVERTEXELEMENT9 elements[]={
        {0,0,D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},
        {0,8,D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,0},
        {0,16,D3DDECLTYPE_D3DCOLOR,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_COLOR,0},D3DDECL_END()};
    if(!ui_decl && FAILED(d->CreateVertexDeclaration(elements,&ui_decl)))return false;
    ID3DXBuffer *code;
    if(!ui_vs){code=compile_ui("vertex","vs_3_0");if(!code)return false;HRESULT hr=d->CreateVertexShader((DWORD*)code->GetBufferPointer(),&ui_vs);code->Release();if(FAILED(hr))return false;}
    if(!ui_texture_ps){code=compile_ui("sample_ui","ps_3_0");if(!code)return false;HRESULT hr=d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&ui_texture_ps);code->Release();if(FAILED(hr))return false;}
    if(!ui_shape_ps){code=compile_ui("shape","ps_3_0");if(!code)return false;HRESULT hr=d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&ui_shape_ps);code->Release();if(FAILED(hr))return false;}
    if(!ui_solid_ps){code=compile_ui("solid_ui","ps_3_0");if(!code)return false;HRESULT hr=d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&ui_solid_ps);code->Release();if(FAILED(hr))return false;}
    if(!launch_ps){code=compile_ui("opening","ps_3_0");if(!code)return false;HRESULT hr=d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&launch_ps);code->Release();if(FAILED(hr))return false;}
    if(!backdrop_tried){
        backdrop_tried=true;code=compile_ui("backdrop","ps_3_0");
        if(code){if(FAILED(d->CreatePixelShader((DWORD*)code->GetBufferPointer(),&backdrop_ps)))backdrop_ps=NULL;code->Release();}
        plat_log(backdrop_ps?"[UI] shader backgrounds ready\n":"[UI] shader backgrounds unavailable; gradient fallback\n");
    }
    return true;
}
static unsigned glyph_bucket(const void *key) {
    return (unsigned)((((uintptr_t)key >> 3) * 2654435761u) & (GLYPH_HASH_SIZE - 1));
}
static void reset_glyphs(void) {
    glyph_count=pack_x=pack_y=pack_row=0;
    memset(glyph_hash,-1,sizeof(glyph_hash));
    memset(glyph_pixels,0,GLYPH_W*GLYPH_H*4);glyph_dirty=true;
}
static glyph_slot *glyph(const ui_draw_command *c) {
    unsigned h=glyph_bucket(c->pixels);
    for(unsigned probe=0;probe<GLYPH_HASH_SIZE;probe++) {
        short idx=glyph_hash[(h+probe)&(GLYPH_HASH_SIZE-1)];
        if(idx<0)break;
        if(glyphs[idx].key==c->pixels)return glyphs+idx;
    }
    if(c->iw<=0||c->ih<=0||c->iw+2>GLYPH_W||c->ih+2>GLYPH_H||glyph_count==GLYPH_MAX)return NULL;
    if(pack_x+c->iw+2>GLYPH_W){pack_x=0;pack_y+=pack_row;pack_row=0;}
    if(pack_y+c->ih+2>GLYPH_H)return NULL;
    int idx=glyph_count++;
    glyph_slot *g=glyphs+idx;g->key=c->pixels;g->x=pack_x+1;g->y=pack_y+1;g->w=c->iw;g->h=c->ih;
    for(unsigned probe=0;probe<GLYPH_HASH_SIZE;probe++) {
        unsigned b=(h+probe)&(GLYPH_HASH_SIZE-1);
        if(glyph_hash[b]<0){glyph_hash[b]=(short)idx;break;}
    }
    const BYTE *mask=(const BYTE*)c->pixels;
    for(int y=0;y<g->h;y++)for(int x=0;x<g->w;x++)glyph_pixels[(g->y+y)*GLYPH_W+g->x+x]=ARGB(mask[y*c->stride+x],255,255,255);
    pack_x+=c->iw+2;if(c->ih+2>pack_row)pack_row=c->ih+2;glyph_dirty=true;return g;
}
static bool upload(D3DTexture *t,const void *p,int w,int h) {
    PerfScope timing(PERF_UI_UPLOAD);
    bool ok=gfx_upload(t,p,w*4,w*4,h);
    return ok;
}
static image_slot *cached_image(const ui_draw_command *c) {
    for(int i=0;i<IMAGE_MAX;i++)if(images[i].key==c->pixels && images[i].generation==c->generation &&
        images[i].w==c->iw && images[i].h==c->ih){images[i].stamp=frame_stamp;return images+i;}
    return NULL;
}
static image_slot *image(D3DDevice *d,const ui_draw_command *c) {
    image_slot *cached=cached_image(c);if(cached)return cached;
    DWORD now=GetTickCount();
    for(int i=0;i<IMAGE_MAX;i++)if(image_failures[i].used && image_failures[i].key==c->pixels &&
        image_failures[i].generation==c->generation && image_failures[i].w==c->iw && image_failures[i].h==c->ih){
        if(now-image_failures[i].at<1000u)return NULL;
        image_failures[i].used=false;
    }
    int slot=-1;for(int i=0;i<IMAGE_MAX;i++)if(!images[i].texture){slot=i;break;}
    if(slot<0)for(int i=0;i<IMAGE_MAX;i++)if(images[i].stamp!=frame_stamp && (slot<0||images[i].stamp<images[slot].stamp))slot=i;
    if(slot<0)return NULL;
    uint64_t upload_started=perf_enabled()?perf_clock():0;
    D3DTexture *replacement=NULL;
    bool created=SUCCEEDED(d->CreateTexture(c->iw,c->ih,1,0,D3DFMT_LIN_A8R8G8B8,0,&replacement,NULL));
    bool uploaded=created && upload(replacement,c->pixels,c->iw,c->ih);
    if(!uploaded){
        if(replacement)replacement->Release();
        image_failure *failure=image_failures+(next_image_failure++%IMAGE_MAX);
        failure->key=c->pixels;failure->generation=c->generation;failure->w=c->iw;failure->h=c->ih;failure->at=now;failure->used=true;
        char line[128];snprintf(line,sizeof(line),"[ART] stage=texture outcome=%s size=%dx%d retry_ms=1000\n",created?"upload_failed":"allocation_failed",c->iw,c->ih);plat_log(line);
        return NULL;
    }
    if(upload_started){char trace[160];snprintf(trace,sizeof(trace),"[ART] stage=gpu generation=%u width=%d height=%d upload_us=%u evict=%d\n",c->generation,c->iw,c->ih,(unsigned)(perf_clock()-upload_started),images[slot].texture!=NULL);plat_log(trace);}
    image_slot *s=images+slot;if(s->texture)s->texture->Release();memset(s,0,sizeof(*s));s->texture=replacement;
    s->key=c->pixels;s->generation=c->generation;s->w=c->iw;s->h=c->ih;s->stamp=frame_stamp;return s;
}
static void color_f(DWORD color,float out[4]) {out[0]=((color>>16)&255)/255.0f;out[1]=((color>>8)&255)/255.0f;out[2]=(color&255)/255.0f;out[3]=(color>>24)/255.0f;}
struct ui_projection {float sx,sy,ox,oy;int bw,bh,left,top,right,bottom;};
static ui_projection projection(int cw,int ch)
{
    ui_projection p;gfx_backbuffer_size(&p.bw,&p.bh);
    gfx_ui_viewport(cw,ch,p.bw,p.bh,&p.left,&p.top,&p.right,&p.bottom);
    p.sx=(p.right-p.left)/(float)cw;p.sy=(p.bottom-p.top)/(float)ch;
    p.ox=(float)p.left;p.oy=(float)p.top;return p;
}
static void project(ui_vertex *v,float x,float y,const ui_projection &p)
{v->x=(p.ox+x*p.sx)*2/p.bw-1;v->y=1-(p.oy+y*p.sy)*2/p.bh;}
static void quad(ui_vertex *v,float x,float y,float w,float h,float u,float top,float right,float bottom,DWORD color,const ui_projection &p) {
    float xs[6]={x,x+w,x,x,x+w,x+w},ys[6]={y,y,y+h,y+h,y,y+h};
    float us[6]={u,right,u,u,right,right},vs[6]={top,top,bottom,bottom,top,bottom};
    for(int i=0;i<6;i++){project(v+i,xs[i],ys[i],p);v[i].u=us[i];v[i].v=vs[i];v[i].color=color;}
}
static void clip(D3DDevice *d,const ui_draw_command *c,const ui_projection &p) {
    RECT r={(LONG)(p.ox+c->clip[0]*p.sx),(LONG)(p.oy+c->clip[1]*p.sy),
            (LONG)(p.ox+c->clip[2]*p.sx),(LONG)(p.oy+c->clip[3]*p.sy)};
    d->SetScissorRect(&r);
}
static bool is_solid_batchable(const ui_draw_command *c) {
    if(c->kind==UI_RECT)return c->r<=0.0f;
    return c->kind==UI_GRADIENT || c->kind==UI_LINE || c->kind==UI_TRIANGLE;
}
static unsigned emit_solid(ui_vertex *out,const ui_draw_command *c,const ui_projection &p) {
    if(c->kind==UI_RECT || c->kind==UI_GRADIENT) {
        DWORD top_c=c->color,bot_c=c->kind==UI_GRADIENT?c->bottom:c->color;
        float xs[6]={c->x,c->x+c->w,c->x,c->x,c->x+c->w,c->x+c->w};
        float ys[6]={c->y,c->y,c->y+c->h,c->y+c->h,c->y,c->y+c->h};
        DWORD cs[6]={top_c,top_c,bot_c,bot_c,top_c,bot_c};
        for(int v=0;v<6;v++){project(out+v,xs[v],ys[v],p);out[v].u=0;out[v].v=0;out[v].color=cs[v];}
        return 6;
    }
    if(c->kind==UI_LINE) {
        float dx=c->w-c->x,dy=c->h-c->y,length=sqrtf(dx*dx+dy*dy);if(length<0.01f)return 0;
        float nx=-dy/length*c->t*0.5f,ny=dx/length*c->t*0.5f;
        float xs[6]={c->x+nx,c->w+nx,c->x-nx,c->x-nx,c->w+nx,c->w-nx};
        float ys[6]={c->y+ny,c->h+ny,c->y-ny,c->y-ny,c->h+ny,c->h-ny};
        for(int v=0;v<6;v++){project(out+v,xs[v],ys[v],p);out[v].u=0;out[v].v=0;out[v].color=c->color;}
        return 6;
    }
    if(c->kind==UI_TRIANGLE) {
        float xs[3]={c->x,c->w,c->x2},ys[3]={c->y,c->h,c->y2};
        for(int v=0;v<3;v++){project(out+v,xs[v],ys[v],p);out[v].u=0;out[v].v=0;out[v].color=c->color;}
        return 3;
    }
    return 0;
}
bool gfx_ui_draw(D3DDevice *d) {
    int count;const ui_draw_command *list=ui_draw_commands(&count);if(!list)return false;
    if(!gfx_ui_ready())return false;
    if(!initialize(d))return false;
    if(!glyph_pixels){glyph_pixels=(uint32_t*)malloc(GLYPH_W*GLYPH_H*4);if(!glyph_pixels)return false;reset_glyphs();}
    if(!glyph_texture && FAILED(d->CreateTexture(GLYPH_W,GLYPH_H,1,0,D3DFMT_LIN_A8R8G8B8,0,&glyph_texture,NULL)))return false;
    bool fit=false;
    for(int attempt=0;attempt<2 && !fit;attempt++) {
        fit=true;for(int i=0;i<count;i++)if(list[i].kind==UI_GLYPH && !glyph(list+i)){fit=false;break;}
        if(!fit)reset_glyphs();
    }
    if(!fit)return false;
    if(glyph_dirty){if(!upload(glyph_texture,glyph_pixels,GLYPH_W,GLYPH_H))return false;glyph_upload_count++;}
    glyph_dirty=false;frame_stamp++;
    // Reserve all visible images before evicting any entries from the previous frame.
    for(int i=0;i<count;i++)if(list[i].kind==UI_IMAGE)
        for(int j=0;j<IMAGE_MAX;j++)if(images[j].key==list[i].pixels && images[j].generation==list[i].generation)images[j].stamp=frame_stamp;
    bool missing=false;
    for(int i=0;i<count;i++)if(list[i].kind==UI_IMAGE && !image(d,list+i))missing=true;
    ui_draw_retry_images(missing);
    canvas_t *canvas=ui_canvas();ui_projection p=projection(canvas->w,canvas->h);
    if(p.left || p.top || p.right!=p.bw || p.bottom!=p.bh)d->Clear(0,NULL,D3DCLEAR_TARGET,0xff000000,1.0f,0);
    d->SetVertexDeclaration(ui_decl);d->SetVertexShader(ui_vs);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);d->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE);
    int last_clip[4]={-1,-1,-1,-1};
    D3DTexture *bound_tex=(D3DTexture*)(uintptr_t)1; /* force initial sync */
    D3DPixelShader *bound_ps=NULL;
    uint32_t draw_calls=0,batched_cmds=0,state_changes=0;
    for(int i=0;i<count;i++) {
        const ui_draw_command *c=list+i;if(c->clip[0]>=c->clip[2]||c->clip[1]>=c->clip[3])continue;
        if(memcmp(last_clip,c->clip,sizeof(last_clip))) {
            clip(d,c,p);memcpy(last_clip,c->clip,sizeof(last_clip));state_changes++;
        }
        if(c->kind==UI_GLYPH) {
            unsigned n=0;int j=i;
            while(j<count && n<256 && list[j].kind==UI_GLYPH && !memcmp(list[j].clip,c->clip,sizeof(c->clip))) {
                const ui_draw_command *t=list+j;glyph_slot *g=glyph(t);if(!g)break;
                quad(batch+n*6,t->x,t->y,(float)g->w,(float)g->h,(float)g->x/GLYPH_W,(float)g->y/GLYPH_H,
                    (float)(g->x+g->w)/GLYPH_W,(float)(g->y+g->h)/GLYPH_H,t->color,p);n++;j++;
            }
            if(n){
                if(bound_tex!=glyph_texture){d->SetTexture(0,glyph_texture);bound_tex=glyph_texture;state_changes++;}
                if(bound_ps!=ui_texture_ps){d->SetPixelShader(ui_texture_ps);bound_ps=ui_texture_ps;state_changes++;}
                d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,n*2,batch,sizeof(ui_vertex));
                draw_calls++;batched_cmds+=n;
            }
            i=j-1;
        } else if(c->kind==UI_IMAGE) {
            image_slot *s=cached_image(c);
            if(!s){
                /* Keep the rest of the native scene usable; retry just this image. */
                quad(batch,c->x,c->y,c->w,c->h,0,0,1,1,0xffffffff,p);
                float box[4]={c->w,c->h,0,0},color[4];color_f(0xff20272au,color);
                if(bound_tex!=NULL){d->SetTexture(0,NULL);bound_tex=NULL;state_changes++;}
                if(bound_ps!=ui_shape_ps){d->SetPixelShader(ui_shape_ps);bound_ps=ui_shape_ps;state_changes++;}
                d->SetPixelShaderConstantF(0,box,1);
                d->SetPixelShaderConstantF(1,color,1);d->SetPixelShaderConstantF(2,color,1);
                d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,batch,sizeof(ui_vertex));
                draw_calls++;batched_cmds++;continue;
            }
            unsigned n=0;int j=i;
            while(j<count && n<256 && list[j].kind==UI_IMAGE && !memcmp(list[j].clip,c->clip,sizeof(c->clip))) {
                const ui_draw_command *t=list+j;image_slot *ts=cached_image(t);
                if(!ts || ts->texture!=s->texture)break;
                quad(batch+n*6,t->x,t->y,t->w,t->h,(t->sx+t->x2)/t->iw,(t->sy+t->y2)/t->ih,
                    (t->sx+t->x2+t->sw)/t->iw,(t->sy+t->y2+t->sh)/t->ih,t->color,p);n++;j++;
            }
            if(n){
                if(bound_tex!=s->texture){d->SetTexture(0,s->texture);bound_tex=s->texture;state_changes++;}
                if(bound_ps!=ui_texture_ps){d->SetPixelShader(ui_texture_ps);bound_ps=ui_texture_ps;state_changes++;}
                d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,n*2,batch,sizeof(ui_vertex));
                draw_calls++;batched_cmds+=n;
            }
            i=j-1;
        } else if(c->kind==UI_BACKDROP) {
            quad(batch,c->x,c->y,c->w,c->h,0,0,1,1,0xffffffff,p);
            float res[4]={c->w,c->h,c->t,c->r},acc[4],sec[4],top[4],base[4];
            float glow[4]={c->x2-c->x,c->y2-c->y,c->glow_r,0},misc[4]={c->intensity,0,0,0};
            color_f(c->color,acc);color_f(c->bottom,sec);color_f(c->top,top);color_f(c->base,base);
            if(bound_tex!=NULL){d->SetTexture(0,NULL);bound_tex=NULL;state_changes++;}
            if(backdrop_ps){
                if(bound_ps!=backdrop_ps){d->SetPixelShader(backdrop_ps);bound_ps=backdrop_ps;state_changes++;}
                d->SetPixelShaderConstantF(9,res,1);d->SetPixelShaderConstantF(10,acc,1);d->SetPixelShaderConstantF(11,sec,1);
                d->SetPixelShaderConstantF(12,top,1);d->SetPixelShaderConstantF(13,base,1);
                d->SetPixelShaderConstantF(14,glow,1);d->SetPixelShaderConstantF(15,misc,1);
            } else {
                float box[4]={c->w,c->h,0,0};
                if(bound_ps!=ui_shape_ps){d->SetPixelShader(ui_shape_ps);bound_ps=ui_shape_ps;state_changes++;}
                d->SetPixelShaderConstantF(0,box,1);d->SetPixelShaderConstantF(1,top,1);d->SetPixelShaderConstantF(2,base,1);
            }
            d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,batch,sizeof(ui_vertex));
            draw_calls++;batched_cmds++;
        } else if(is_solid_batchable(c)) {
            unsigned verts=0,cmds=0;int j=i;
            while(j<count && verts+6<=6*256 && is_solid_batchable(list+j) && !memcmp(list[j].clip,c->clip,sizeof(c->clip))) {
                verts+=emit_solid(batch+verts,list+j,p);cmds++;j++;
            }
            if(verts>=3){
                if(bound_tex!=NULL){d->SetTexture(0,NULL);bound_tex=NULL;state_changes++;}
                if(bound_ps!=ui_solid_ps){d->SetPixelShader(ui_solid_ps);bound_ps=ui_solid_ps;state_changes++;}
                d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,verts/3,batch,sizeof(ui_vertex));
                draw_calls++;batched_cmds+=cmds;
            }
            i=j-1;
        } else {
            float width=c->w,height=c->h;
            quad(batch,c->x,c->y,width,height,0,0,1,1,0xffffffff,p);
            float box[4]={width,height,c->r,c->kind==UI_OUTLINE?c->t:0},top[4],bottom[4];
            color_f(c->color,top);color_f(c->kind==UI_GRADIENT?c->bottom:c->color,bottom);
            if(bound_tex!=NULL){d->SetTexture(0,NULL);bound_tex=NULL;state_changes++;}
            if(bound_ps!=ui_shape_ps){d->SetPixelShader(ui_shape_ps);bound_ps=ui_shape_ps;state_changes++;}
            d->SetPixelShaderConstantF(0,box,1);
            d->SetPixelShaderConstantF(1,top,1);d->SetPixelShaderConstantF(2,bottom,1);
            d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,batch,sizeof(ui_vertex));
            draw_calls++;batched_cmds++;
        }
    }
    d->SetTexture(0,NULL);d->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
    unsigned cover_bytes=0,atlas_bytes=0,covers=0;
    for(int i=0;i<IMAGE_MAX;i++)if(images[i].texture) {
        unsigned bytes=images[i].w*images[i].h*4;
        if((images[i].w==512||images[i].w==256)&&images[i].h==32)atlas_bytes+=bytes;else {cover_bytes+=bytes;covers++;}
    }
    ui_draw_gpu_memory(GLYPH_W*GLYPH_H*4,cover_bytes,atlas_bytes,covers);
    ui_draw_render_stats(draw_calls,batched_cmds,state_changes,glyph_upload_count);
    return true;
}
void gfx_ui_submitted(DWORD fence){previous_fence=fence;}
bool gfx_ui_ready(void){return !gfx_fence_pending(previous_fence);}
void gfx_ui_release(D3DDevice *d) {
    d->SetTexture(0,NULL);if(previous_fence)gfx_wait_fence(d,previous_fence);previous_fence=0;
    for(int i=0;i<IMAGE_MAX;i++){if(images[i].texture)images[i].texture->Release();memset(images+i,0,sizeof(images[i]));}
    memset(image_failures,0,sizeof(image_failures));next_image_failure=0;ui_draw_retry_images(false);
    if(glyph_texture)glyph_texture->Release();glyph_texture=NULL;
    free(glyph_pixels);glyph_pixels=NULL;glyph_count=pack_x=pack_y=pack_row=0;
    memset(glyph_hash,-1,sizeof(glyph_hash));glyph_upload_count=0;
    // Shader objects are small persistent device resources; no video state is modified.
    ui_draw_gpu_memory(0,0,0,0);ui_draw_render_stats(0,0,0,0);ui_draw_suspend();
}

/* Dedicated launch resources. The menu prepares them before handing device
 * ownership to video. Text and art are immutable uploads, never decoded here. */
static D3DTexture *launch_backdrop,*launch_text,*launch_art[2];
static DWORD launch_fence,launch_background_fence;
static struct launch_cover cover;
static struct launch_visual visual;
static volatile LONG launch_block,launch_cancel,launch_reveal,launch_first,launch_first_ms,launch_status,launch_art_ready;
static bool launch_resources,launch_prepared,launch_attempted,launch_have_generation;
static uint32_t *launch_staging;
static const uint32_t *launch_initial;
static int launch_aw,launch_ah,launch_current;
static uint32_t launch_generation;
static bool launch_previous,launch_upload_failed;
static DWORD launch_upload_attempted;
static unsigned launch_milestone;
static struct launch_segments launch_segments;
static float launch_accent[4];
extern "C" void launch_begin(unsigned wait_ms,bool motion)
{
    launch_cover_begin(&cover,wait_ms,motion);
    InterlockedExchange(&launch_cancel,0);InterlockedExchange(&launch_reveal,0);
    InterlockedExchange(&launch_first,0);InterlockedExchange(&launch_first_ms,0);
    InterlockedExchange(&launch_art_ready,0);InterlockedExchange(&launch_status,0);
    InterlockedExchange(&launch_block,1);launch_resources=true;launch_prepared=launch_attempted=launch_have_generation=false;
    launch_initial=NULL;launch_generation=0;launch_previous=false;launch_current=-1;launch_upload_failed=false;launch_upload_attempted=0;
    launch_milestone=0;memset(&launch_segments,0,sizeof(launch_segments));color_f(ui_theme_accent(),launch_accent);
}
extern "C" void launch_set_wait(unsigned wait_ms){cover.wait_ms=wait_ms>10000?10000:wait_ms;}
extern "C" void launch_retry(void)
{
    /* The failed connection has stopped its render thread. Keep the same
     * presentation resources/clock, but wait for this attempt's first frame. */
    cover.first=cover.revealing=false;cover.first_ms=cover.fade_ms=0;
    InterlockedExchange(&launch_first,0);InterlockedExchange(&launch_first_ms,0);
    InterlockedExchange(&launch_reveal,0);InterlockedExchange(&launch_status,LAUNCH_RETRYING);
}
extern "C" void launch_set_status(enum launch_status status)
{if(status>=0 && status<LAUNCH_STATUS_COUNT)InterlockedExchange(&launch_status,(LONG)status);}
extern "C" bool launch_active(void){return InterlockedCompareExchange(&launch_block,0,0)!=0;}
extern "C" bool launch_has_video(void){return InterlockedCompareExchange(&launch_first,0,0)!=0;}
extern "C" bool launch_cancelled(void){return InterlockedCompareExchange(&launch_cancel,0,0)!=0;}
extern "C" void launch_command(bool cancel,bool reveal)
{
    if(cancel)InterlockedExchange(&launch_cancel,1);
    if(reveal && launch_has_video())InterlockedExchange(&launch_reveal,1);
}
extern "C" void launch_decoded(void)
{
    if(launch_active() && !launch_has_video()) {
        InterlockedExchange(&launch_first_ms,(LONG)GetTickCount());InterlockedExchange(&launch_first,1);
    }
}
extern "C" bool launch_offer_art(const uint32_t *pixels,int w,int h,uint32_t generation)
{
    if(!launch_active() || !pixels || (launch_have_generation && generation==launch_generation))return false;
    if(!launch_attempted){
        int aw,ah;ui_art_size(&aw,&ah);if(w!=aw || h!=ah)return false;
        launch_initial=pixels;launch_generation=generation;launch_have_generation=true;return true;
    }
    if(!launch_prepared)return false; /* failed preparation must never retain a borrowed cache pointer */
    if(w!=launch_aw || h!=launch_ah || !launch_staging || InterlockedCompareExchange(&launch_art_ready,0,0))return false;
    /* The producer owns this fixed staging buffer until release publication;
     * cache replacement can then safely release the old CPU image. */
    memcpy(launch_staging,pixels,(size_t)w*h*4);launch_generation=generation;launch_have_generation=true;
    InterlockedExchange(&launch_art_ready,1);return true;
}
extern "C" void launch_collect(void)
{
    /* Producer only. The renderer publishes inactive after its last CPU upload
     * and never reads staging again while inactive, even if a GPU fence remains. */
    if(!launch_active()){free(launch_staging);launch_staging=NULL;}
}
static void launch_release(D3DDevice *d,bool wait)
{
    if(wait && launch_fence)gfx_wait_fence(d,launch_fence);
    if(gfx_fence_pending(launch_fence))return;
    for(int i=0;i<4;i++)d->SetTexture(i,NULL);
    if(launch_backdrop)launch_backdrop->Release();launch_backdrop=NULL;
    if(launch_text)launch_text->Release();launch_text=NULL;
    for(int i=0;i<2;i++){if(launch_art[i])launch_art[i]->Release();launch_art[i]=NULL;}
    if(wait){free(launch_staging);launch_staging=NULL;}launch_initial=NULL;
    launch_fence=launch_background_fence=0;launch_resources=false;
    /* Producer observes prepared throughout the active lifetime. Renderer-side
     * fence cleanup must not race its bounded staging publication. */
    if(wait)launch_prepared=false;
}
extern "C" bool launch_prepare(void)
{
    if(launch_attempted)return launch_prepared;
    launch_attempted=true;
    ui_draw_software();canvas_t *c=ui_canvas();ui_art_size(&launch_aw,&launch_ah);
    launch_staging=(uint32_t*)malloc((size_t)launch_aw*launch_ah*4);
    uint32_t *text=(uint32_t*)malloc(LAUNCH_TEXT_W*LAUNCH_TEXT_H*4);
    if(text)ui_launch_text(text,LAUNCH_TEXT_W,LAUNCH_TEXT_H);
    D3DDevice *d=gfx_begin();
    bool ok=initialize(d) && launch_staging && text;
    if(ok)ok=SUCCEEDED(d->CreateTexture(c->w,c->h,1,0,D3DFMT_LIN_A8R8G8B8,0,&launch_backdrop,NULL)) && upload(launch_backdrop,c->px,c->w,c->h);
    if(ok)ok=SUCCEEDED(d->CreateTexture(LAUNCH_TEXT_W,LAUNCH_TEXT_H,1,0,D3DFMT_LIN_A8R8G8B8,0,&launch_text,NULL)) && upload(launch_text,text,LAUNCH_TEXT_W,LAUNCH_TEXT_H);
    for(int i=0;i<2 && ok;i++)ok=SUCCEEDED(d->CreateTexture(launch_aw,launch_ah,1,0,D3DFMT_LIN_A8R8G8B8,0,&launch_art[i],NULL));
    if(ok && launch_initial){
        if(upload(launch_art[0],launch_initial,launch_aw,launch_ah))launch_current=0;
        else launch_have_generation=false; /* allow the producer to retry the same image */
    }
    float x,y,w,h;ui_launch_origin(&x,&y,&w,&h);
    launch_visual_begin(&visual,GetTickCount(),cover.motion,x,y,w,h,launch_current>=0);
    launch_initial=NULL;launch_prepared=true;
    if(!ok){launch_release(d,true);launch_resources=true;} /* opaque, cancellable fallback */
    gfx_end();free(text);return ok;
}
extern "C" bool launch_refresh_text(void)
{
    if(!launch_active() || !launch_prepared || !launch_text)return false;
    uint32_t *text=(uint32_t*)malloc(LAUNCH_TEXT_W*LAUNCH_TEXT_H*4);if(!text)return false;
    ui_launch_text(text,LAUNCH_TEXT_W,LAUNCH_TEXT_H);
    D3DDevice *d=gfx_begin();if(launch_fence)gfx_wait_fence(d,launch_fence);
    bool ok=upload(launch_text,text,LAUNCH_TEXT_W,LAUNCH_TEXT_H);
    gfx_end();free(text);return ok;
}
extern "C" void launch_end(void)
{
    D3DDevice *d=gfx_begin();launch_release(d,true);memset(&cover,0,sizeof(cover));
    InterlockedExchange(&launch_block,0);InterlockedExchange(&launch_cancel,0);
    InterlockedExchange(&launch_reveal,0);InterlockedExchange(&launch_first,0);InterlockedExchange(&launch_art_ready,0);gfx_end();
}
bool gfx_launch_pending(void){return launch_resources;}
void gfx_launch_draw(D3DDevice *d,bool usable)
{
    if(!launch_resources)return;
    DWORD now=GetTickCount();
    if(launch_active() && InterlockedCompareExchange(&launch_art_ready,0,0) && launch_prepared && !gfx_fence_pending(launch_fence) &&
       (!launch_upload_failed || now-launch_upload_attempted>=1000u)) {
        int next=launch_current==0?1:0;
        if(upload(launch_art[next],launch_staging,launch_aw,launch_ah)) {
            launch_previous=launch_current>=0;launch_current=next;launch_visual_art_ready(&visual,now);
            launch_upload_failed=false;InterlockedExchange(&launch_art_ready,0);
        } else {
            /* Keep both the valid GPU cover and the bounded staging publication.
             * The producer cannot overwrite it until a successful retry. */
            launch_upload_failed=true;launch_upload_attempted=now;
        }
    }
    struct launch_visual_sample v;launch_visual_get(&visual,now,&v);
    int canvas_width=ui_canvas()->w,canvas_height=ui_canvas()->h;
    v.x-=(1280-canvas_width)*0.5f*v.dim; /* center the finished cover in the current canvas */
    if(!cover.first && launch_has_video())launch_cover_frame(&cover,(DWORD)InterlockedCompareExchange(&launch_first_ms,0,0));
    if(launch_cancelled())launch_cover_cancel(&cover);
    enum launch_status status=launch_display_status((enum launch_status)InterlockedCompareExchange(&launch_status,0,0),launch_has_video(),launch_cancelled());
    unsigned milestone=launch_status_progress(status);if(milestone>launch_milestone)launch_milestone=milestone;
    unsigned alpha=launch_cover_alpha(&cover,now,usable && !v.intro,InterlockedCompareExchange(&launch_reveal,0,0)!=0);
    if(!alpha){InterlockedExchange(&launch_block,0);launch_release(d,false);return;}
    if(!v.intro && launch_backdrop && !gfx_fence_pending(launch_background_fence)) {
        d->SetTexture(2,NULL);launch_backdrop->Release();launch_backdrop=NULL;
    }
    if(!launch_prepared || !launch_ps){d->Clear(0,NULL,D3DCLEAR_TARGET,0xff080b0e,1,0);return;}
    d->SetVertexDeclaration(ui_decl);d->SetVertexShader(ui_vs);d->SetPixelShader(launch_ps);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    float rect[4]={v.x,v.y,v.w,v.h},phase[4]={alpha/255.0f,v.title,v.art,v.dim};
    (void)launch_segments_tick(&launch_segments,launch_milestone,now);
    float flags[4]={v.intro && launch_backdrop?1.0f:0.0f,(float)status,launch_current>=0?1.0f:0.0f,launch_previous?1.0f:0.0f};
    float detail[4]={launch_has_video() && !launch_cancelled()?1.0f:0.0f,launch_accent[0],launch_accent[1],launch_accent[2]};
    d->SetPixelShaderConstantF(3,rect,1);d->SetPixelShaderConstantF(4,phase,1);d->SetPixelShaderConstantF(5,flags,1);
    d->SetPixelShaderConstantF(6,detail,1);
    static const float text_layout[4]={(float)LAUNCH_STATUS_Y,(float)LAUNCH_STATUS_H,(float)LAUNCH_HINT_Y,(float)LAUNCH_LOGO_Y};
    d->SetPixelShaderConstantF(7,text_layout,1);
    float spin=cover.motion?((float)(now%900u)/900.0f)*6.2831853f-1.5707963f:-1.5707963f;
    float layout[4]={(float)canvas_width,(canvas_width-512)*0.5f,(canvas_width-512)*0.5f+130,spin};
    d->SetPixelShaderConstantF(8,layout,1);
    d->SetTexture(0,launch_current>=0?launch_art[launch_current]:launch_text);d->SetTexture(1,launch_text);
    d->SetTexture(2,launch_backdrop);d->SetTexture(3,launch_previous?launch_art[1-launch_current]:launch_text);
    ui_projection p=projection(canvas_width,canvas_height);
    quad(batch,0,0,(float)canvas_width,(float)canvas_height,0,0,1,1,0xffffffff,p);
    d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,batch,sizeof(ui_vertex));
    for(int i=0;i<4;i++)d->SetTexture(i,NULL);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);launch_fence=d->InsertFence();
    if(v.intro && launch_backdrop)launch_background_fence=launch_fence;
}
extern "C" void launch_present(void)
{
    D3DDevice *d=gfx_begin();gfx_launch_draw(d,false);
    if(!gfx_system_ui_active())d->Present(NULL,NULL,NULL,NULL);gfx_end();
}
void gfx_launch_idle(D3DDevice *d)
{
    if(!launch_resources)return;
    if(!launch_active()){gfx_launch_draw(d,false);return;}
    if(cover.revealing)return;
    gfx_launch_draw(d,false);
    if(!gfx_system_ui_active())d->Present(NULL,NULL,NULL,NULL);
}
