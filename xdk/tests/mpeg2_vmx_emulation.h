/* Byte-order and arithmetic model for the MPEG-2 XDK kernels. */
#include "vmx_idct_emulation.h"

#define XM_ALIGNED __declspec(align(16))
#define XV_INLINE static inline
#define __loadunalignedvector(p) load(p)
#define __stvx(v,p,n) memcpy((p)+(n), (v).b, 16)
static __vector4 xm_load_vec(const void *p) { return load(p); }
static __vector4 xm_load_words(const void *p)
{
    __vector4 r;
    for(int i=0;i<4;i++) {
        uint32_t bits;
        memcpy(&bits,(const uint8_t *)p+i*4,4);
        pw(&r,i,bits);
    }
    return r;
}
static __vector4 xm_load_coeff(const int16_t *p)
{
    __vector4 r;
    for(int i=0;i<8;i++) ph(&r,i,p[i]);
    return r;
}
struct xm_block_halves {
    const int16_t *p;
    explicit xm_block_halves(const int16_t *v):p(v) {}
    uint64_t operator[](int i) const {
        uint64_t r=0;
        for(int j=0;j<4;j++) r=(r<<16)|(uint16_t)p[4*i+j];
        return r;
    }
};
static __vector4 xm_load8(const uint8_t *p)
{
    __vector4 r=__vzero();memcpy(r.b,p,8);return r;
}
static void xv_store8(uint8_t *p,__vector4 v,int) { memcpy(p,v.b,8); }
static void __stvlx(__vector4 v,uint8_t *p,int) { memcpy(p,v.b,16-((uintptr_t)p&15)); }
static void __stvrx(__vector4 v,uint8_t *p,int)
{
    const size_t end=(uintptr_t)p&15;
    memcpy(p+16-end,v.b+16-end,end);
}
static __vector4 xm_splat_byte(int v) { __vector4 r;memset(r.b,v,16);return r; }
static __vector4 __vspltisb(int v) { return xm_splat_byte(v); }
static __vector4 xv_widen(__vector4 v) { return __vmrghb(__vzero(),v); }
static __vector4 __vsrh(__vector4 v,__vector4 s)
{
    __vector4 r;for(int i=0;i<8;i++) ph(&r,i,h(v,i)>>(h(s,i)&15));return r;
}
static __vector4 __vavgub(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<16;i++) r.b[i]=(a.b[i]+b.b[i]+1)/2;return r;
}
static __vector4 __vaddubs(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<16;i++) r.b[i]=(uint8_t)clip(a.b[i]+b.b[i],0,255);return r;
}
static __vector4 __vsububs(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<16;i++) r.b[i]=(uint8_t)clip(a.b[i]-b.b[i],0,255);return r;
}
static __vector4 xm_unpack_byte(__vector4 v,int start)
{
    __vector4 r;for(int i=0;i<8;i++) ph(&r,i,(int8_t)v.b[start+i]);return r;
}
static __vector4 xm_unpack_half(__vector4 v,int start)
{
    __vector4 r;for(int i=0;i<4;i++) pw(&r,i,(uint32_t)sh(v,start+i));return r;
}
#define __vupkhsb(v) xm_unpack_byte(v,0)
#define __vupklsb(v) xm_unpack_byte(v,8)
#define __vupkhsh(v) xm_unpack_half(v,0)
#define __vupklsh(v) xm_unpack_half(v,4)
static __vector4 xm_merge(__vector4 a,__vector4 b,int n,int start)
{
    __vector4 r;
    for(int i=0;i<8;i+=n) {
        memcpy(r.b+2*i,a.b+start+i,n);
        memcpy(r.b+2*i+n,b.b+start+i,n);
    }
    return r;
}
#define __vmrglb(a,b) xm_merge(a,b,1,8)
#define __vmrghh(a,b) xm_merge(a,b,2,0)
#define __vmrglh(a,b) xm_merge(a,b,2,8)
#define __vmrghw(a,b) xm_merge(a,b,4,0)
#define __vmrglw(a,b) xm_merge(a,b,4,8)
static __vector4 __vcmpequw(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<4;i++) pw(&r,i,w(a,i)==w(b,i)?0xffffffffu:0);return r;
}
static __vector4 __vsel(__vector4 a,__vector4 b,__vector4 m)
{
    __vector4 r;for(int i=0;i<16;i++) r.b[i]=(a.b[i]&~m.b[i])|(b.b[i]&m.b[i]);return r;
}
static __vector4 __vor(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<16;i++) r.b[i]=a.b[i]|b.b[i];return r;
}
static __vector4 __vand(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<16;i++) r.b[i]=a.b[i]&b.b[i];return r;
}
static __vector4 __vmaxsh(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<8;i++) ph(&r,i,sh(a,i)>sh(b,i)?sh(a,i):sh(b,i));return r;
}
static __vector4 __vsubshs(__vector4 a,__vector4 b)
{
    __vector4 r;for(int i=0;i<8;i++) ph(&r,i,clip(sh(a,i)-sh(b,i),-32768,32767));return r;
}
/* Record form: CR6 0x80 when every lane compares true, 0x20 when none does (xnamath.h's masks). */
static __vector4 __vcmpgtshR(__vector4 a,__vector4 b,unsigned int *cr)
{
    __vector4 r;int all=1,none=1;
    for(int i=0;i<8;i++){const int gt=sh(a,i)>sh(b,i);ph(&r,i,gt?0xffff:0);if(gt)none=0;else all=0;}
    *cr=(all?0x80u:0u)|(none?0x20u:0u);return r;
}
static float xf(__vector4 v,int i) { uint32_t bits=w(v,i);float f;memcpy(&f,&bits,4);return f; }
static void xpf(__vector4 *v,int i,float f) { uint32_t bits;memcpy(&bits,&f,4);pw(v,i,bits); }
static __vector4 __vcfsx(__vector4 v,unsigned shift)
{
    __vector4 r;for(int i=0;i<4;i++) xpf(&r,i,(float)(int32_t)w(v,i)/(1u<<shift));return r;
}
static __vector4 __vctsxs(__vector4 v,unsigned shift)
{
    __vector4 r;for(int i=0;i<4;i++) pw(&r,i,(uint32_t)(int32_t)(xf(v,i)*(1u<<shift)));return r;
}
static __vector4 __vmaddfp(__vector4 a,__vector4 b,__vector4 c)
{
    __vector4 r;for(int i=0;i<4;i++) xpf(&r,i,(float)((double)xf(a,i)*xf(b,i)+xf(c,i)));return r;
}
static __vector4 __vnmsubfp(__vector4 a,__vector4 b,__vector4 c)
{
    __vector4 r;for(int i=0;i<4;i++) xpf(&r,i,(float)(xf(c,i)-(double)xf(a,i)*xf(b,i)));return r;
}
