/*
 * H.264 deblocking a macroblock at a time, Xenon VMX (XDK intrinsics):
 * 8-bit, 4:2:0, progressive frame macroblocks.
 *
 * Adapted from Moonlight360 v0.5.0 (libavcodec/ppc/h264_xenon_deblock.h and
 * h264_xenon_vmx.h of patches/ffmpeg-xenon-vmx128.patch, commit 867d9d0a,
 * https://github.com/everythings-gonna-be-alright/moonlight360), itself part
 * of FFmpeg under the LGPL 2.1 or later. Changes: GCC AltiVec -> XDK __v*
 * intrinsics, loops written out (MSVC does not unroll them reliably), and
 * the strengths taken from FFmpeg 1.2's own bS[2][4][4] (fast path) instead
 * of the picture tables.
 *
 * FFmpeg filters an edge per call (16 luma pixels or 8 of a chroma plane),
 * and every call moves its thresholds and, for vertical edges, the pixels
 * through memory. Here one call filters all of a macroblock's edges of one
 * direction: vertical edges transpose the 16 rows into columns once, filter
 * edge after edge in registers and transpose back; Cb and Cr share vectors.
 *
 * The filter arithmetic is that of FFmpeg's AltiVec loop filter
 * (ppc/h264_altivec.c), which is exact against the C filters; the startup
 * selftest (h264_vmx.c) compares each kernel with FFmpeg's C filters.
 */
#ifndef XBOX_H264_MB_DEBLOCK_H
#define XBOX_H264_MB_DEBLOCK_H

typedef __vector4 xv;

#define XB_SPLAT8(n) __vspltisb(n)

static __forceinline xv xd_diff_lt(xv a, xv b, xv limit)
{
    return __vcmpgtub(limit, __vor(__vsububs(a, b), __vsububs(b, a)));
}

static __forceinline xv xd_mask(xv p1, xv p0, xv q0, xv q1, xv alpha, xv beta)
{
    return __vand(__vand(xd_diff_lt(p0, q0, alpha), xd_diff_lt(p1, p0, beta)), xd_diff_lt(q1, q0, beta));
}

/* delta = clip(((q0 - p0) * 4 + (p1 - q1) + 4) >> 3, -tc, tc), in bytes. */
static __forceinline void xd_p0_q0(xv p1, xv *p0, xv *q0, xv q1, xv tc)
{
    const xv one = XB_SPLAT8(1);
    const xv v160 = __vslb(XB_SPLAT8(10), XB_SPLAT8(4));
    xv s1 = __vavgub(p1, __vnor(q1, q1));
    xv s2 = __vsrb(s1, one);
    xv down, up;
    s1 = __vavgub(*q0, __vnor(*p0, *p0));
    s2 = __vavgub(s2, __vand(__vxor(*p0, *q0), one));
    s2 = __vaddubs(s2, s1);
    down = __vminub(tc, __vsububs(v160, s2));
    up = __vminub(tc, __vsububs(s2, v160));
    *p0 = __vaddubs(__vsububs(*p0, down), up);
    *q0 = __vaddubs(__vsububs(*q0, up), down);
}

/* (2*p1 + p0 + q1 + 2) >> 2 */
static __forceinline xv xd_intra(xv p1, xv p0, xv q1)
{
    const xv f = __vsububm(__vavgub(p0, q1), __vand(__vxor(p0, q1), XB_SPLAT8(1)));
    return __vavgub(f, p1);
}

static __forceinline xv xd_p1(xv p0, xv p1, xv p2, xv q0, xv tc)
{
    const xv avg = __vavgub(p0, q0);
    const xv odd = __vand(__vxor(avg, p2), XB_SPLAT8(1));
    const xv unclipped = __vsububs(__vavgub(avg, p2), odd);
    return __vminub(__vaddubs(p1, tc), __vmaxub(__vsububs(p1, tc), unclipped));
}

/* Normal luma filter; tc0 per pixel, -1 (0xFF) where the edge is left alone. */
static __forceinline void xd_luma_normal(xv p2, xv *p1, xv *p0, xv *q0, xv *q1, xv q2, xv alpha, xv beta, xv tc0)
{
    const xv mask = __vand(xd_mask(*p1, *p0, *q0, *q1, alpha, beta), __vcmpgtsb(tc0, __vspltisb(-1)));
    const xv p1mask = __vand(xd_diff_lt(p2, *p0, beta), mask);
    const xv q1mask = __vand(xd_diff_lt(q2, *q0, beta), mask);
    const xv np1 = xd_p1(*p0, *p1, p2, *q0, __vand(p1mask, tc0));
    const xv nq1 = xd_p1(*p0, *q1, q2, *q0, __vand(q1mask, tc0));
    const xv tc = __vsububm(__vsububm(__vand(tc0, mask), p1mask), q1mask);
    xd_p0_q0(*p1, p0, q0, *q1, tc);
    *p1 = np1;
    *q1 = nq1;
}

static __forceinline void xd_strong_side(xv p3, xv p2, xv p1, xv p0, xv q0, xv q1, xv *n0, xv *n1, xv *n2)
{
    const xv one = __vspltish(1), two = __vspltish(2), three = __vspltish(3), four = __vspltish(4);
    const xv s = __vadduhm(__vadduhm(p1, p0), q0);
    *n0 = __vsrh(__vadduhm(__vadduhm(__vadduhm(p2, q1), __vslh(s, one)), four), three);
    *n1 = __vsrh(__vadduhm(__vadduhm(p2, s), two), two);
    *n2 = __vsrh(__vadduhm(__vadduhm(__vadduhm(__vslh(__vadduhm(p3, p2), one), p2), s), four), three);
}

/* Strong luma filter (bS 4). */
static __forceinline void xd_luma_strong(xv p3, xv *p2, xv *p1, xv *p0, xv *q0, xv *q1, xv *q2, xv q3,
                                         xv alpha, xv beta)
{
    const xv zero = __vspltisb(0), two = XB_SPLAT8(2);
    const xv mask = xd_mask(*p1, *p0, *q0, *q1, alpha, beta);
    const xv small = __vand(mask, xd_diff_lt(*p0, *q0, __vaddubm(__vsrb(alpha, two), two)));
    const xv long_p = __vand(small, xd_diff_lt(*p2, *p0, beta));
    const xv long_q = __vand(small, xd_diff_lt(*q2, *q0, beta));
    const xv short_p0 = xd_intra(*p1, *p0, *q1), short_q0 = xd_intra(*q1, *q0, *p1);
    xv a0, a1, a2, b0, b1, b2, lp0, lp1, lp2, lq0, lq1, lq2;
#define XD_HI(v) __vmrghb(zero, v)
#define XD_LO(v) __vmrglb(zero, v)
    xd_strong_side(XD_HI(p3), XD_HI(*p2), XD_HI(*p1), XD_HI(*p0), XD_HI(*q0), XD_HI(*q1), &a0, &a1, &a2);
    xd_strong_side(XD_LO(p3), XD_LO(*p2), XD_LO(*p1), XD_LO(*p0), XD_LO(*q0), XD_LO(*q1), &b0, &b1, &b2);
    lp0 = __vpkshus(a0, b0); lp1 = __vpkshus(a1, b1); lp2 = __vpkshus(a2, b2);
    xd_strong_side(XD_HI(q3), XD_HI(*q2), XD_HI(*q1), XD_HI(*q0), XD_HI(*p0), XD_HI(*p1), &a0, &a1, &a2);
    xd_strong_side(XD_LO(q3), XD_LO(*q2), XD_LO(*q1), XD_LO(*q0), XD_LO(*p0), XD_LO(*p1), &b0, &b1, &b2);
    lq0 = __vpkshus(a0, b0); lq1 = __vpkshus(a1, b1); lq2 = __vpkshus(a2, b2);
#undef XD_HI
#undef XD_LO
    *p0 = __vsel(*p0, __vsel(short_p0, lp0, long_p), mask);
    *p1 = __vsel(*p1, lp1, long_p);
    *p2 = __vsel(*p2, lp2, long_p);
    *q0 = __vsel(*q0, __vsel(short_q0, lq0, long_q), mask);
    *q1 = __vsel(*q1, lq1, long_q);
    *q2 = __vsel(*q2, lq2, long_q);
}

static __forceinline void xd_chroma_edge(xv p1, xv *p0, xv *q0, xv q1, xv alpha, xv beta, xv tc, int intra)
{
    const xv mask = xd_mask(p1, *p0, *q0, q1, alpha, beta);
    if (!intra) {
        xd_p0_q0(p1, p0, q0, q1, __vand(tc, mask));
    } else {
        const xv np0 = xd_intra(p1, *p0, q1), nq0 = xd_intra(q1, *q0, p1);
        *p0 = __vsel(*p0, np0, mask);
        *q0 = __vsel(*q0, nq0, mask);
    }
}

/* ---- transposes (written out: x0..x15 stay in registers) ---- */

#define XD_MH(a, b) __vmrghb(a, b)
#define XD_ML(a, b) __vmrglb(a, b)

/* 16 rows -> 16 columns in place (and back): two rounds of two merge passes. */
#define XD_T16_PASS(d, s) \
    d##0 = XD_MH(s##0, s##8);  d##1 = XD_ML(s##0, s##8);  d##2 = XD_MH(s##1, s##9);  d##3 = XD_ML(s##1, s##9); \
    d##4 = XD_MH(s##2, s##10); d##5 = XD_ML(s##2, s##10); d##6 = XD_MH(s##3, s##11); d##7 = XD_ML(s##3, s##11); \
    d##8 = XD_MH(s##4, s##12); d##9 = XD_ML(s##4, s##12); d##10 = XD_MH(s##5, s##13); d##11 = XD_ML(s##5, s##13); \
    d##12 = XD_MH(s##6, s##14); d##13 = XD_ML(s##6, s##14); d##14 = XD_MH(s##7, s##15); d##15 = XD_ML(s##7, s##15);
#define XD_T16(x, y) { XD_T16_PASS(y, x) XD_T16_PASS(x, y) XD_T16_PASS(y, x) XD_T16_PASS(x, y) }

/* ---- luma ---- */

static __forceinline xv xd_edge_tc(xv tc, int e)
{
    static const __declspec(align(16)) unsigned char spread[4][16] = {
        { 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3 },
        { 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7 },
        { 8, 8, 8, 8, 9, 9, 9, 9, 10, 10, 10, 10, 11, 11, 11, 11 },
        { 12, 12, 12, 12, 13, 13, 13, 13, 14, 14, 14, 14, 15, 15, 15, 15 },
    };
    return __vperm(tc, tc, *(const xv *)spread[e]);
}

#define XD_LD(off, p) __lvx((p), (off))
#define XD_ST(v, off, p) __stvx((v), (p), (off))

/* Vertical edges of the 16x16 luma block at pix (pix and stride 16-aligned).
 * e0: left edge 0 none, 1 normal, 2 strong; inner: 0 none, 1 middle (8x8
 * transform), 2 all three. tc: 16 limits, edge after edge, top to bottom. */
static __forceinline void xd_luma_v_work(uint8_t *pix, int stride, xv alpha0, xv beta0, xv alphaI, xv betaI,
                                         xv tc, const int e0, const int inner)
{
    if (!inner) {
        /* The left edge alone: 8 columns, 4 each side of it. Row r: 4 bytes of
         * the left MB then 4 of this one, from a 16-byte shift. */
        xv w0, w1, w2, w3, w4, w5, w6, w7, w8, w9, w10, w11, w12, w13, w14, w15;
        xv b0, b1, b2, b3, b4, b5, b6, b7, c0, c1, c2, c3, c4, c5, c6, c7;
        xv k0, k1, k2, k3, k4, k5, k6, k7;
#define XD_W(n) w##n = __vsldoi(XD_LD((n) * stride, pix - 16), XD_LD((n) * stride, pix), 12)
        XD_W(0); XD_W(1); XD_W(2); XD_W(3); XD_W(4); XD_W(5); XD_W(6); XD_W(7);
        XD_W(8); XD_W(9); XD_W(10); XD_W(11); XD_W(12); XD_W(13); XD_W(14); XD_W(15);
#undef XD_W
        /* first 8 bytes of 16 rows -> 8 columns (k0..k7) */
        b0 = XD_MH(w0, w8); b1 = XD_MH(w1, w9); b2 = XD_MH(w2, w10); b3 = XD_MH(w3, w11);
        b4 = XD_MH(w4, w12); b5 = XD_MH(w5, w13); b6 = XD_MH(w6, w14); b7 = XD_MH(w7, w15);
        c0 = XD_MH(b0, b4); c1 = XD_ML(b0, b4); c2 = XD_MH(b1, b5); c3 = XD_ML(b1, b5);
        c4 = XD_MH(b2, b6); c5 = XD_ML(b2, b6); c6 = XD_MH(b3, b7); c7 = XD_ML(b3, b7);
        b0 = XD_MH(c0, c4); b1 = XD_ML(c0, c4); b2 = XD_MH(c1, c5); b3 = XD_ML(c1, c5);
        b4 = XD_MH(c2, c6); b5 = XD_ML(c2, c6); b6 = XD_MH(c3, c7); b7 = XD_ML(c3, c7);
        k0 = XD_MH(b0, b4); k1 = XD_ML(b0, b4); k2 = XD_MH(b1, b5); k3 = XD_ML(b1, b5);
        k4 = XD_MH(b2, b6); k5 = XD_ML(b2, b6); k6 = XD_MH(b3, b7); k7 = XD_ML(b3, b7);
        if (e0 == 2)
            xd_luma_strong(k0, &k1, &k2, &k3, &k4, &k5, &k6, k7, alpha0, beta0);
        else
            xd_luma_normal(k1, &k2, &k3, &k4, &k5, k6, alpha0, beta0, xd_edge_tc(tc, 0));
        /* 8 columns -> rows: g[k] = row 2k (bytes 0-7), row 2k+1 (8-15) */
        c0 = XD_MH(k0, k4); c1 = XD_ML(k0, k4); c2 = XD_MH(k1, k5); c3 = XD_ML(k1, k5);
        c4 = XD_MH(k2, k6); c5 = XD_ML(k2, k6); c6 = XD_MH(k3, k7); c7 = XD_ML(k3, k7);
        b0 = XD_MH(c0, c4); b1 = XD_ML(c0, c4); b2 = XD_MH(c1, c5); b3 = XD_ML(c1, c5);
        b4 = XD_MH(c2, c6); b5 = XD_ML(c2, c6); b6 = XD_MH(c3, c7); b7 = XD_ML(c3, c7);
        c0 = XD_MH(b0, b4); c1 = XD_ML(b0, b4); c2 = XD_MH(b1, b5); c3 = XD_ML(b1, b5);
        c4 = XD_MH(b2, b6); c5 = XD_ML(b2, b6); c6 = XD_MH(b3, b7); c7 = XD_ML(b3, b7);
        /* stvewx stores the word its address selects. Word at pix-4 is word 3
         * of its block, word at pix is word 0: rotate the row's 8 bytes there. */
#define XD_PUT8(g, n) { \
            uint8_t *const row = pix + 2 * (n) * stride; \
            const xv even = __vsldoi(g, g, 4), odd = __vsldoi(g, g, 12); \
            __stvewx(even, row, -4); __stvewx(even, row, 0); \
            __stvewx(odd, row + stride, -4); __stvewx(odd, row + stride, 0); }
        XD_PUT8(c0, 0) XD_PUT8(c1, 1) XD_PUT8(c2, 2) XD_PUT8(c3, 3)
        XD_PUT8(c4, 4) XD_PUT8(c5, 5) XD_PUT8(c6, 6) XD_PUT8(c7, 7)
#undef XD_PUT8
    } else {
        xv x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15;
        xv y0, y1, y2, y3, y4, y5, y6, y7, y8, y9, y10, y11, y12, y13, y14, y15;
        xv l0 = x0, l1 = x0, l2 = x0, l3 = x0; /* left MB's last 4 columns */
        if (e0) {
            xv a0, a1, a2, a3, a4, a5, a6, a7, b0, b1, b2, b3, c0, c1, d0, d1;
#define XD_L(n) XD_LD((n) * stride, pix - 16)
            a0 = XD_ML(XD_L(0), XD_L(8)); a1 = XD_ML(XD_L(1), XD_L(9)); a2 = XD_ML(XD_L(2), XD_L(10));
            a3 = XD_ML(XD_L(3), XD_L(11)); a4 = XD_ML(XD_L(4), XD_L(12)); a5 = XD_ML(XD_L(5), XD_L(13));
            a6 = XD_ML(XD_L(6), XD_L(14)); a7 = XD_ML(XD_L(7), XD_L(15));
#undef XD_L
            b0 = XD_ML(a0, a4); b1 = XD_ML(a1, a5); b2 = XD_ML(a2, a6); b3 = XD_ML(a3, a7);
            c0 = XD_MH(b0, b2); c1 = XD_ML(b0, b2); d0 = XD_MH(b1, b3); d1 = XD_ML(b1, b3);
            l0 = XD_MH(c0, d0); l1 = XD_ML(c0, d0); l2 = XD_MH(c1, d1); l3 = XD_ML(c1, d1);
        }
        x0 = XD_LD(0, pix); x1 = XD_LD(stride, pix); x2 = XD_LD(2 * stride, pix); x3 = XD_LD(3 * stride, pix);
        x4 = XD_LD(4 * stride, pix); x5 = XD_LD(5 * stride, pix); x6 = XD_LD(6 * stride, pix);
        x7 = XD_LD(7 * stride, pix); x8 = XD_LD(8 * stride, pix); x9 = XD_LD(9 * stride, pix);
        x10 = XD_LD(10 * stride, pix); x11 = XD_LD(11 * stride, pix); x12 = XD_LD(12 * stride, pix);
        x13 = XD_LD(13 * stride, pix); x14 = XD_LD(14 * stride, pix); x15 = XD_LD(15 * stride, pix);
        XD_T16(x, y)
        if (e0 == 2)
            xd_luma_strong(l0, &l1, &l2, &l3, &x0, &x1, &x2, x3, alpha0, beta0);
        else if (e0)
            xd_luma_normal(l1, &l2, &l3, &x0, &x1, x2, alpha0, beta0, xd_edge_tc(tc, 0));
        if (e0) {
            /* 4 columns -> rows; g[k] = rows 4k..4k+3, 4 bytes each. */
            const xv e0v = XD_MH(l0, l2), e1v = XD_ML(l0, l2), f0 = XD_MH(l1, l3), f1 = XD_ML(l1, l3);
            const xv g0 = XD_MH(e0v, f0), g1 = XD_ML(e0v, f0), g2 = XD_MH(e1v, f1), g3 = XD_ML(e1v, f1);
#define XD_PUT4(g, n) { \
            uint8_t *const row = pix + 4 * (n) * stride; \
            __stvewx(__vsldoi(g, g, 4), row, -4); \
            __stvewx(__vsldoi(g, g, 8), row + stride, -4); \
            __stvewx(__vsldoi(g, g, 12), row + 2 * stride, -4); \
            __stvewx(g, row + 3 * stride, -4); }
            XD_PUT4(g0, 0) XD_PUT4(g1, 1) XD_PUT4(g2, 2) XD_PUT4(g3, 3)
#undef XD_PUT4
        }
        if (inner == 2)
            xd_luma_normal(x1, &x2, &x3, &x4, &x5, x6, alphaI, betaI, xd_edge_tc(tc, 1));
        xd_luma_normal(x5, &x6, &x7, &x8, &x9, x10, alphaI, betaI, xd_edge_tc(tc, 2));
        if (inner == 2)
            xd_luma_normal(x9, &x10, &x11, &x12, &x13, x14, alphaI, betaI, xd_edge_tc(tc, 3));
        XD_T16(x, y)
        XD_ST(x0, 0, pix); XD_ST(x1, stride, pix); XD_ST(x2, 2 * stride, pix); XD_ST(x3, 3 * stride, pix);
        XD_ST(x4, 4 * stride, pix); XD_ST(x5, 5 * stride, pix); XD_ST(x6, 6 * stride, pix);
        XD_ST(x7, 7 * stride, pix); XD_ST(x8, 8 * stride, pix); XD_ST(x9, 9 * stride, pix);
        XD_ST(x10, 10 * stride, pix); XD_ST(x11, 11 * stride, pix); XD_ST(x12, 12 * stride, pix);
        XD_ST(x13, 13 * stride, pix); XD_ST(x14, 14 * stride, pix); XD_ST(x15, 15 * stride, pix);
    }
}

/* Horizontal edges of the 16x16 block: rows loaded as needed, stored once
 * no later edge changes them. */
static __forceinline void xd_luma_h_work(uint8_t *pix, int stride, xv alpha0, xv beta0, xv alphaI, xv betaI,
                                         xv tc, const int e0, const int inner)
{
    xv r0, r1, r2, r3, r4, r5, r6, r7, r8, r9, r10, r11, r12, r13, r14;
#define R(n) XD_LD((n) * stride, pix)
    r1 = R(1); r2 = R(2); r3 = R(3); r4 = R(4); r5 = R(5); r6 = R(6);
    if (e0) {
        xv t1 = R(-3), t2 = R(-2), t3 = R(-1);
        r0 = R(0);
        if (e0 == 2) {
            xd_luma_strong(R(-4), &t1, &t2, &t3, &r0, &r1, &r2, r3, alpha0, beta0);
            XD_ST(t1, -3 * stride, pix);
        } else {
            xd_luma_normal(t1, &t2, &t3, &r0, &r1, r2, alpha0, beta0, xd_edge_tc(tc, 0));
        }
        XD_ST(t2, -2 * stride, pix);
        XD_ST(t3, -stride, pix);
        XD_ST(r0, 0, pix);
        XD_ST(r1, stride, pix);
        if (e0 == 2 && inner != 2)
            XD_ST(r2, 2 * stride, pix);
    }
    if (inner == 2) {
        xd_luma_normal(r1, &r2, &r3, &r4, &r5, r6, alphaI, betaI, xd_edge_tc(tc, 1));
        XD_ST(r2, 2 * stride, pix); XD_ST(r3, 3 * stride, pix); XD_ST(r4, 4 * stride, pix); XD_ST(r5, 5 * stride, pix);
    }
    if (inner) {
        r7 = R(7); r8 = R(8); r9 = R(9); r10 = R(10);
        xd_luma_normal(r5, &r6, &r7, &r8, &r9, r10, alphaI, betaI, xd_edge_tc(tc, 2));
        XD_ST(r6, 6 * stride, pix); XD_ST(r7, 7 * stride, pix); XD_ST(r8, 8 * stride, pix); XD_ST(r9, 9 * stride, pix);
    }
    if (inner == 2) {
        r11 = R(11); r12 = R(12); r13 = R(13); r14 = R(14);
        xd_luma_normal(r9, &r10, &r11, &r12, &r13, r14, alphaI, betaI, xd_edge_tc(tc, 3));
        XD_ST(r10, 10 * stride, pix); XD_ST(r11, 11 * stride, pix); XD_ST(r12, 12 * stride, pix);
        XD_ST(r13, 13 * stride, pix);
    }
#undef R
    (void)r0;
}

/* ---- chroma, both planes ---- */

/* 8 rows' first 8 bytes -> columns, two a vector: o[k] = column 2k (0-7), 2k+1 (8-15). */
#define XD_8X8(r0, r1, r2, r3, r4, r5, r6, r7, o0, o1, o2, o3) { \
        const xv m0 = XD_MH(r0, r4), m1 = XD_MH(r1, r5), m2 = XD_MH(r2, r6), m3 = XD_MH(r3, r7); \
        const xv n0 = XD_MH(m0, m2), n1 = XD_ML(m0, m2), n2 = XD_MH(m1, m3), n3 = XD_ML(m1, m3); \
        o0 = XD_MH(n0, n2); o1 = XD_ML(n0, n2); o2 = XD_MH(n1, n3); o3 = XD_ML(n1, n3); }

static const __declspec(align(16)) unsigned char xd_firsts[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23 };
static const __declspec(align(16)) unsigned char xd_lasts[16] = { 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31 };

/* Vertical edges of the 8x8 blocks at cb, cr (8-aligned, same phase; stride
 * 16-aligned). Lanes: Cb's 8 rows then Cr's. Pixels go back a byte at a time
 * (stvebx), only p0 and q0 of each row change. */
static __forceinline void xd_chroma_v_work(uint8_t *cb, uint8_t *cr, int stride, xv alpha0, xv beta0, xv tc0,
                                           xv alphaI, xv betaI, xv tcI, const int e0, const int inner)
{
    const int from = e0 ? -2 : 2, last = e0 && inner ? 7 : 3;
    const xv shift = __lvsl(cb, from);
    const xv firsts = *(const xv *)xd_firsts, lasts = *(const xv *)xd_lasts;
    xv rb0, rb1, rb2, rb3, rb4, rb5, rb6, rb7, rr0, rr1, rr2, rr3, rr4, rr5, rr6, rr7;
    xv kb0, kb1, kb2, kb3, kr0, kr1, kr2, kr3;
    xv p1, p0, q0, q1;
#define XD_CR(dst, base, n) dst = __vperm(XD_LD(from + (n) * stride, base), XD_LD(from + last + (n) * stride, base), shift)
    XD_CR(rb0, cb, 0); XD_CR(rb1, cb, 1); XD_CR(rb2, cb, 2); XD_CR(rb3, cb, 3);
    XD_CR(rb4, cb, 4); XD_CR(rb5, cb, 5); XD_CR(rb6, cb, 6); XD_CR(rb7, cb, 7);
    XD_CR(rr0, cr, 0); XD_CR(rr1, cr, 1); XD_CR(rr2, cr, 2); XD_CR(rr3, cr, 3);
    XD_CR(rr4, cr, 4); XD_CR(rr5, cr, 5); XD_CR(rr6, cr, 6); XD_CR(rr7, cr, 7);
#undef XD_CR
    if (e0 && inner) {
        XD_8X8(rb0, rb1, rb2, rb3, rb4, rb5, rb6, rb7, kb0, kb1, kb2, kb3)
        XD_8X8(rr0, rr1, rr2, rr3, rr4, rr5, rr6, rr7, kr0, kr1, kr2, kr3)
    } else {
        /* 4 columns a plane: Cb's 4 bytes of a row, then Cr's. */
        xv o0, o1, o2, o3;
        XD_8X8(__vmrghw(rb0, rr0), __vmrghw(rb1, rr1), __vmrghw(rb2, rr2), __vmrghw(rb3, rr3),
               __vmrghw(rb4, rr4), __vmrghw(rb5, rr5), __vmrghw(rb6, rr6), __vmrghw(rb7, rr7), o0, o1, o2, o3)
        kb0 = o0; kb1 = o1; kr0 = o2; kr1 = o3;
        kb2 = kb3 = kr2 = kr3 = o0;
    }
#define XD_CV_ROW(n, at) { \
        const xv b = __vsplth(pairs_b, n), r = __vsplth(pairs_r, n); \
        __stvebx(b, cb + (n) * stride, (at) - 1); __stvebx(b, cb + (n) * stride, (at)); \
        __stvebx(r, cr + (n) * stride, (at) - 1); __stvebx(r, cr + (n) * stride, (at)); }
#define XD_CV_EDGE(KB0, KB1, KR0, KR1, alpha, beta, tc, intra, at) { \
        p1 = __vperm(KB0, KR0, firsts); p0 = __vperm(KB0, KR0, lasts); \
        q0 = __vperm(KB1, KR1, firsts); q1 = __vperm(KB1, KR1, lasts); \
        xd_chroma_edge(p1, &p0, &q0, q1, alpha, beta, tc, intra); \
        { const xv pairs_b = __vmrghb(q0, p0), pairs_r = __vmrglb(q0, p0); \
          XD_CV_ROW(0, at) XD_CV_ROW(1, at) XD_CV_ROW(2, at) XD_CV_ROW(3, at) \
          XD_CV_ROW(4, at) XD_CV_ROW(5, at) XD_CV_ROW(6, at) XD_CV_ROW(7, at) } }
    if (e0)
        XD_CV_EDGE(kb0, kb1, kr0, kr1, alpha0, beta0, tc0, e0 == 2, 0)
    if (inner) {
        if (e0)
            XD_CV_EDGE(kb2, kb3, kr2, kr3, alphaI, betaI, tcI, 0, 4)
        else
            XD_CV_EDGE(kb0, kb1, kr0, kr1, alphaI, betaI, tcI, 0, 4)
    }
#undef XD_CV_EDGE
#undef XD_CV_ROW
}

static const __declspec(align(16)) unsigned char xd_join[2][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23 },
    { 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31 },
};

/* Horizontal edges: lanes are Cb's 8 columns then Cr's. */
static __forceinline void xd_chroma_h_work(uint8_t *cb, uint8_t *cr, int stride, xv alpha0, xv beta0, xv tc0,
                                           xv alphaI, xv betaI, xv tcI, const int e0, const int inner)
{
    const int second = (int)(((uintptr_t)cb >> 3) & 1);
    const xv pick = *(const xv *)xd_join[second];
    uint8_t *const px = second ? cr : cb, *const py = second ? cb : cr;
    xv p1, p0, q0, q1;
#define XD_ROW(n) __vperm(XD_LD((n) * stride, cb), XD_LD((n) * stride, cr), pick)
#define XD_PUT(v, n) { \
        const xv x = (v), y = __vsldoi(v, v, 8); \
        __stvewx(x, px + (n) * stride, 0); __stvewx(x, px + (n) * stride, 4); \
        __stvewx(y, py + (n) * stride, 0); __stvewx(y, py + (n) * stride, 4); }
    if (e0) {
        p1 = XD_ROW(-2); p0 = XD_ROW(-1); q0 = XD_ROW(0); q1 = XD_ROW(1);
        xd_chroma_edge(p1, &p0, &q0, q1, alpha0, beta0, tc0, e0 == 2);
        XD_PUT(p0, -1)
        XD_PUT(q0, 0)
    }
    if (inner) {
        p1 = XD_ROW(2); p0 = XD_ROW(3); q0 = XD_ROW(4); q1 = XD_ROW(5);
        xd_chroma_edge(p1, &p0, &q0, q1, alphaI, betaI, tcI, 0);
        XD_PUT(p0, 3)
        XD_PUT(q0, 4)
    }
#undef XD_ROW
#undef XD_PUT
}

/* ---- kernels, one per (direction, e0, inner) ---- */

typedef void (*xd_luma_fn)(uint8_t *pix, int stride, xv alpha0, xv beta0, xv alphaI, xv betaI, xv tc);
typedef void (*xd_chroma_fn)(uint8_t *cb, uint8_t *cr, int stride, xv alpha0, xv beta0, xv tc0,
                             xv alphaI, xv betaI, xv tcI);

#define XD_LK(dir, e0, inner) \
static __declspec(noinline) void xd_luma_##dir##_##e0##inner(uint8_t *pix, int stride, xv alpha0, xv beta0, \
                                                             xv alphaI, xv betaI, xv tc) \
{ xd_luma_##dir##_work(pix, stride, alpha0, beta0, alphaI, betaI, tc, e0, inner); }
XD_LK(v, 1, 0) XD_LK(v, 2, 0) XD_LK(v, 0, 1) XD_LK(v, 1, 1)
XD_LK(v, 2, 1) XD_LK(v, 0, 2) XD_LK(v, 1, 2) XD_LK(v, 2, 2)
XD_LK(h, 1, 0) XD_LK(h, 2, 0) XD_LK(h, 0, 1) XD_LK(h, 1, 1)
XD_LK(h, 2, 1) XD_LK(h, 0, 2) XD_LK(h, 1, 2) XD_LK(h, 2, 2)
#undef XD_LK
static const xd_luma_fn xd_luma[2][3][3] = {
    { { NULL, xd_luma_v_01, xd_luma_v_02 }, { xd_luma_v_10, xd_luma_v_11, xd_luma_v_12 },
      { xd_luma_v_20, xd_luma_v_21, xd_luma_v_22 } },
    { { NULL, xd_luma_h_01, xd_luma_h_02 }, { xd_luma_h_10, xd_luma_h_11, xd_luma_h_12 },
      { xd_luma_h_20, xd_luma_h_21, xd_luma_h_22 } },
};

#define XD_CK(dir, e0, inner) \
static __declspec(noinline) void xd_chroma_##dir##_##e0##inner(uint8_t *cb, uint8_t *cr, int stride, xv alpha0, \
                                                               xv beta0, xv tc0, xv alphaI, xv betaI, xv tcI) \
{ xd_chroma_##dir##_work(cb, cr, stride, alpha0, beta0, tc0, alphaI, betaI, tcI, e0, inner); }
XD_CK(v, 1, 0) XD_CK(v, 2, 0) XD_CK(v, 0, 1) XD_CK(v, 1, 1) XD_CK(v, 2, 1)
XD_CK(h, 1, 0) XD_CK(h, 2, 0) XD_CK(h, 0, 1) XD_CK(h, 1, 1) XD_CK(h, 2, 1)
#undef XD_CK
static const xd_chroma_fn xd_chroma[2][3][2] = {
    { { NULL, xd_chroma_v_01 }, { xd_chroma_v_10, xd_chroma_v_11 }, { xd_chroma_v_20, xd_chroma_v_21 } },
    { { NULL, xd_chroma_h_01 }, { xd_chroma_h_10, xd_chroma_h_11 }, { xd_chroma_h_20, xd_chroma_h_21 } },
};

/* ---- tables and the per-direction driver ---- */

typedef union { xv v; uint8_t b[16]; } xd_vec;
/* alpha/beta in every byte; tc row: luma tc0 by bS in bytes 0-3, chroma (+1) in 4-7. */
static xd_vec xd_alpha_t[52 * 3], xd_beta_t[52 * 3], xd_tc_t[52 * 3];
static int xd_tables_ready;

static void xd_init_tables(const uint8_t *alpha, const uint8_t *beta, const int8_t (*tc0)[4])
{
    int i, s;
    for (i = 0; i < 52 * 3; i++) {
        memset(xd_alpha_t[i].b, alpha[i], 16);
        memset(xd_beta_t[i].b, beta[i], 16);
        memset(xd_tc_t[i].b, 0, 16);
        for (s = 0; s < 4; s++) {
            xd_tc_t[i].b[s] = (uint8_t)tc0[i][s];
            xd_tc_t[i].b[4 + s] = (uint8_t)(tc0[i][s] + 1);
        }
    }
    xd_tables_ready = 1;
}

/* One direction of a macroblock. bs: 16 strengths (bytes 0-4), edge after
 * edge; e0: 0/1/2; inner: 0/1/2 (luma); middle: chroma edge 2 present.
 * qp/qpn: luma quantiser and the neighbour's average; qc/qcn likewise for
 * chroma (Cb and Cr equal: chroma_qp_diff == 0 on this path). a, b: FFmpeg's
 * slice_alpha_c0_offset / slice_beta_offset (already +52, minus bit-depth). */
static __forceinline void xd_filter_dir(int dir, xv bs, int e0, int inner, int middle, int qp, int qp0,
                                        int qc, int qc0, int a, int b, uint8_t *img_y, uint8_t *img_cb,
                                        uint8_t *img_cr, int linesize, int uvlinesize)
{
    static const __declspec(align(16)) unsigned char luma_at[16] = { 0, 0, 0, 0, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16 };
    static const __declspec(align(16)) unsigned char chroma_at[16] = { 4, 4, 4, 4, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20 };
    static const __declspec(align(16)) unsigned char spread_first[16] = { 0, 0, 1, 1, 2, 2, 3, 3, 0, 0, 1, 1, 2, 2, 3, 3 };
    static const __declspec(align(16)) unsigned char spread_middle[16] = { 8, 8, 9, 9, 10, 10, 11, 11, 8, 8, 9, 9, 10, 10, 11, 11 };
    if (e0 | inner) {
        const xv tc = __vperm(xd_tc_t[qp0 + a].v, xd_tc_t[qp + a].v, __vaddubm(bs, *(const xv *)luma_at));
        xd_luma[dir][e0][inner](img_y, linesize, xd_alpha_t[qp0 + a].v, xd_beta_t[qp0 + b].v,
                                xd_alpha_t[qp + a].v, xd_beta_t[qp + b].v, tc);
    }
    if (e0 | middle) {
        const xv t = __vperm(xd_tc_t[qc0 + a].v, xd_tc_t[qc + a].v, __vaddubm(bs, *(const xv *)chroma_at));
        xd_chroma[dir][e0][middle](img_cb, img_cr, uvlinesize,
                                   xd_alpha_t[qc0 + a].v, xd_beta_t[qc0 + b].v,
                                   __vperm(t, t, *(const xv *)spread_first),
                                   xd_alpha_t[qc + a].v, xd_beta_t[qc + b].v,
                                   __vperm(t, t, *(const xv *)spread_middle));
    }
}

#endif
