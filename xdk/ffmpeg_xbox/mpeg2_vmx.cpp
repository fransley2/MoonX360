/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <xtl.h>
#include <stdint.h>
#include <string.h>

extern "C" {
#include "libavcodec/dsputil.h"
#include "libavcodec/simple_idct.h"
}
#include "mpeg2_vmx.h"

#define XM_ALIGNED __declspec(align(16))
#define XV_INLINE static __forceinline

XV_INLINE __vector4 xm_load_vec(const void *p) { return __lvx(p,0); }
#define xm_load_words xm_load_vec
#define xm_load_coeff xm_load_vec

struct xm_block_halves {
    const int16_t *coeff;
    explicit xm_block_halves(const int16_t *p):coeff(p) {}
    uint64_t operator[](int index) const {
        uint64_t v;
        memcpy(&v,coeff+4*index,sizeof(v));
        return v;
    }
};

XV_INLINE __vector4 xm_load8(const uint8_t *p)
{
    if (((uintptr_t)p & 15) <= 8)
        return __lvlx(p,0);
    XM_ALIGNED uint8_t bytes[16]={0};
    memcpy(bytes,p,8);
    return __lvx(bytes,0);
}

XV_INLINE void xv_store8(uint8_t *p,__vector4 v,int)
{
    if (((uintptr_t)p & 3)==0) {
        v=__vperm(v,v,__lvsr(p,0));
        __stvewx(v,p,0);
        __stvewx(v,p,4);
    } else {
        XM_ALIGNED uint8_t bytes[16];
        __stvx(v,bytes,0);
        memcpy(p,bytes,8);
    }
}

XV_INLINE __vector4 xm_splat_byte(int n)
{
    __vector4 low=__vspltb(__lvsl((const void *)(uintptr_t)(n&15),0),0);
    __vector4 high=__vspltb(__lvsl((const void *)(uintptr_t)((n>>4)&15),0),0);
    return __vaddubm(low,__vslb(high,__vspltisb(4)));
}

XV_INLINE __vector4 xv_widen(__vector4 v) { return __vmrghb(__vzero(),v); }

#include "mpeg2_idct_vmx.h"

/* Rounded half-pixel interpolation and whole-pixel copies. The original
 * no-rounding half-pixel entries stay on FFmpeg's C path. */
template <int width>
XV_INLINE __vector4 xm_load_pixels(const uint8_t *p)
{
    return width==8 ? xm_load8(p) : __loadunalignedvector(p);
}

template <int width,int x,int y,bool average>
static void xm_motion(uint8_t *dst,const uint8_t *src,ptrdiff_t stride,int height)
{
    for (int row=0;row<height;row++,src+=stride,dst+=stride) {
        __vector4 a=xm_load_pixels<width>(src);
        if (x && y) {
            __vector4 b=xm_load_pixels<width>(src+1);
            __vector4 c=xm_load_pixels<width>(src+stride);
            __vector4 d=xm_load_pixels<width>(src+stride+1);
            __vector4 bias=__vspltish(2), zero=__vzero();
            __vector4 hi=__vadduhm(__vadduhm(xv_widen(a),xv_widen(b)),
                                   __vadduhm(xv_widen(c),xv_widen(d)));
            __vector4 lo=hi;
            if (width==16)
                lo=__vadduhm(__vadduhm(__vmrglb(zero,a),__vmrglb(zero,b)),
                             __vadduhm(__vmrglb(zero,c),__vmrglb(zero,d)));
            a=__vpkshus(__vsrh(__vadduhm(hi,bias),bias),__vsrh(__vadduhm(lo,bias),bias));
        } else if (x || y) {
            a=__vavgub(a,xm_load_pixels<width>(src+(x?1:stride)));
        }
        if (average) a=__vavgub(a,xm_load_pixels<width>(dst));
        if (width==8) xv_store8(dst,a,0);
        else if (((uintptr_t)dst&15)==0) __stvx(a,dst,0);
        else { __stvlx(a,dst,0);__stvrx(a,dst,16); }
    }
}

static const op_pixels_func xm_put[2][4]={
    {xm_motion<16,0,0,false>,xm_motion<16,1,0,false>,xm_motion<16,0,1,false>,xm_motion<16,1,1,false>},
    {xm_motion<8,0,0,false>,xm_motion<8,1,0,false>,xm_motion<8,0,1,false>,xm_motion<8,1,1,false>}
};
static const op_pixels_func xm_avg[2][4]={
    {xm_motion<16,0,0,true>,xm_motion<16,1,0,true>,xm_motion<16,0,1,true>,xm_motion<16,1,1,true>},
    {xm_motion<8,0,0,true>,xm_motion<8,1,0,true>,xm_motion<8,0,1,true>,xm_motion<8,1,1,true>}
};

/* A macroblock's six blocks (768 bytes) cleared with 48 vector stores, from Moonlight360 v0.6.1 (af533bc). Here
 * FFmpeg's clear_blocks is the C memset (HAVE_ALTIVEC is 0), so any gain must show in the benchmark. */
static void xm_clear_blocks(int16_t *blocks)
{
    if ((uintptr_t)blocks & 15) {
        memset(blocks,0,sizeof(int16_t)*6*64);
        return;
    }
    uint8_t *p=(uint8_t *)blocks;
    const __vector4 zero=__vzero();
    for (int i=0;i<(int)(sizeof(int16_t)*6*64);i+=128) {
        __stvx(zero,p,i);      __stvx(zero,p,i+16);
        __stvx(zero,p,i+32);   __stvx(zero,p,i+48);
        __stvx(zero,p,i+64);   __stvx(zero,p,i+80);
        __stvx(zero,p,i+96);   __stvx(zero,p,i+112);
    }
}

unsigned ff_xbox_mpeg2_flags;

static void xm_idct_add(uint8_t *dst,int stride,int16_t *block)
{
    if (((uintptr_t)dst | (unsigned)stride)&7 || ((uintptr_t)block&15))
        ff_simple_idct_add_8(dst,stride,block);
    else
        xm_idct(dst,stride,block,1);
}

static void xm_idct_put(uint8_t *dst,int stride,int16_t *block)
{
    if (((uintptr_t)dst | (unsigned)stride)&7 || ((uintptr_t)block&15))
        ff_simple_idct_put_8(dst,stride,block);
    else
        xm_idct(dst,stride,block,0);
}

/* The same with XBOX_MPEG2_IDCT_SMALL: passes whose inputs allow it take one multiply a product. */
static void xm_idct_add_small(uint8_t *dst,int stride,int16_t *block)
{
    if (((uintptr_t)dst | (unsigned)stride)&7 || ((uintptr_t)block&15))
        ff_simple_idct_add_8(dst,stride,block);
    else
        xm_idct_any(dst,stride,block,1,1);
}

static void xm_idct_put_small(uint8_t *dst,int stride,int16_t *block)
{
    if (((uintptr_t)dst | (unsigned)stride)&7 || ((uintptr_t)block&15))
        ff_simple_idct_put_8(dst,stride,block);
    else
        xm_idct_any(dst,stride,block,0,1);
}

int ff_xbox_mpeg2_dc(uint8_t *dst,int stride,const int16_t *block,int add)
{
    if ((stride&7) || !(ff_xbox_mpeg2_flags & XBOX_MPEG2_DC)) return 0;
    return add ? xm_dc_add(dst,stride,block) : xm_dc_put(dst,stride,block);
}

void ff_xbox_mpeg2_dsp_init(DSPContext *dsp)
{
    if ((ff_xbox_mpeg2_flags & XBOX_MPEG2_IDCT) &&
        dsp->idct_add==ff_simple_idct_add_8 && dsp->idct_put==ff_simple_idct_put_8) {
        const bool small=(ff_xbox_mpeg2_flags & XBOX_MPEG2_IDCT_SMALL)!=0;
        dsp->idct_add=small?xm_idct_add_small:xm_idct_add;
        dsp->idct_put=small?xm_idct_put_small:xm_idct_put;
    }
    if (ff_xbox_mpeg2_flags & XBOX_MPEG2_CLEAR)
        dsp->clear_blocks=xm_clear_blocks;
    if (ff_xbox_mpeg2_flags & XBOX_MPEG2_MC) {
        for (int width=0;width<2;width++) {
            for (int pos=0;pos<4;pos++) {
                dsp->put_pixels_tab[width][pos]=xm_put[width][pos];
                dsp->avg_pixels_tab[width][pos]=xm_avg[width][pos];
            }
            dsp->put_no_rnd_pixels_tab[width][0]=xm_put[width][0];
        }
    }
}

#include "mpeg2_vmx_verify.h"
