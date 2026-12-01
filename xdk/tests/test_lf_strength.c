/* Host test: xbox_h264_loop_filter_strength (ffmpeg_xbox/h264_lf_strength.h)
 * against the scalar boundary-strength rules of FFmpeg 1.2's
 * h264_loopfilter.c (check_mv per 4x4 block, internal-edge mask_edge_tab),
 * on random but valid macroblock partitions, with the masks, edge count and
 * step exactly as h264_filter_mb_fast_internal computes them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ffmpeg_xbox/h264_lf_strength.h"

#define MB_TYPE_16x16 0x0008
#define MB_TYPE_16x8  0x0010
#define MB_TYPE_8x16  0x0020
#define MB_TYPE_8x8   0x0040
#define MB_TYPE_8x8DCT 0x01000000

static unsigned seed = 12345;
static unsigned rnd(unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; }

static uint8_t nnz[40];
static int8_t ref[2][40];
static int16_t mv[2][40][2];

/* check_mv() of h264_loopfilter.c, written out again independently. */
static int ref_check_mv(int bidir, int b, int bn, int lim)
{
    int v = ref[0][b] != ref[0][bn];
    if (!v && ref[0][b] != -1)
        v = (unsigned)(mv[0][b][0] - mv[0][bn][0] + 3) >= 7U ||
            abs(mv[0][b][1] - mv[0][bn][1]) >= lim;
    if (bidir) {
        if (!v)
            v = ref[1][b] != ref[1][bn] ||
                (unsigned)(mv[1][b][0] - mv[1][bn][0] + 3) >= 7U ||
                abs(mv[1][b][1] - mv[1][bn][1]) >= lim;
        if (v) {
            if (ref[0][b] != ref[1][bn] || ref[1][b] != ref[0][bn]) return 1;
            return (unsigned)(mv[0][b][0] - mv[1][bn][0] + 3) >= 7U ||
                   abs(mv[0][b][1] - mv[1][bn][1]) >= lim ||
                   (unsigned)(mv[1][b][0] - mv[0][bn][0] + 3) >= 7U ||
                   abs(mv[1][b][1] - mv[0][bn][1]) >= lim;
        }
    }
    return v;
}

static int partition(void)
{
    static const int t[4] = { MB_TYPE_16x16, MB_TYPE_16x8, MB_TYPE_8x16, MB_TYPE_8x8 };
    return t[rnd(4)];
}

/* Region id of 4x4 block (x,y) in a macroblock of type t (motion is equal
 * within a region). 8x8: sub-blocks random per call via sub[]. */
static int region(int t, int x, int y, const int *sub)
{
    if (t & MB_TYPE_16x16) return 0;
    if (t & MB_TYPE_16x8) return y >> 1;
    if (t & MB_TYPE_8x16) return x >> 1;
    {
        int q = (y >> 1) * 2 + (x >> 1);
        switch (sub[q]) {
        case 0: return 10 + q;                         /* 8x8 */
        case 1: return 20 + q * 2 + (y & 1);           /* 8x4 */
        case 2: return 40 + q * 2 + (x & 1);           /* 4x8 */
        default: return 60 + q * 4 + (y & 1) * 2 + (x & 1); /* 4x4 */
        }
    }
}

static void motion(int idx, int bidir, int8_t r[2], int16_t m[2][2], int base)
{
    (void)idx;
    ref[0][idx] = r[0]; ref[1][idx] = r[1];
    mv[0][idx][0] = m[0][0]; mv[0][idx][1] = m[0][1];
    mv[1][idx][0] = m[1][0]; mv[1][idx][1] = m[1][1];
    (void)bidir; (void)base;
}

static void random_motion(int bidir, int8_t r[2], int16_t m[2][2])
{
    int use = bidir ? rnd(3) : 0; /* 0 L0, 1 L1, 2 Bi */
    int l;
    for (l = 0; l < 2; l++) {
        int used = (l == 0 && use != 1) || (l == 1 && use != 0);
        if (!bidir && l == 1) used = 0;
        if (used) {
            r[l] = (int8_t)rnd(3);
            m[l][0] = (int16_t)((int)rnd(13) - 6);
            m[l][1] = (int16_t)((int)rnd(13) - 6);
        } else {
            r[l] = -1;
            m[l][0] = m[l][1] = 0;
        }
    }
}

/* Fills an MB's 4x4 blocks given by coordinates in the 8-wide cache. */
static void fill_mb(int t, int bidir, int x0, int x1, int y0, int y1, int ox, int oy)
{
    int sub[4], x, y, i;
    int8_t rr[80][2];
    int16_t mm[80][2][2];
    char done[80];
    memset(done, 0, sizeof(done));
    for (i = 0; i < 4; i++) sub[i] = rnd(4);
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            int g = region(t, x, y, sub);
            if (!done[g]) { random_motion(bidir, rr[g], mm[g]); done[g] = 1; }
            motion(12 + (x - ox) + 8 * (y - oy), bidir, rr[g], mm[g], 0);
        }
}

int main(void)
{
    long iter, compared = 0, failures = 0;
    for (iter = 0; iter < 2000000; iter++) {
        int bidir = rnd(2), field = rnd(2), lim = field ? 2 : 4;
        int mb_type = partition() | (rnd(2) ? MB_TYPE_8x8DCT : 0);
        int left_type = partition(), top_type = partition();
        int cbp = 0, x, y, e, i, dir, edges, step, mask_edge0, mask_edge1;
        int16_t bS[2][4][4];

        if ((mb_type & MB_TYPE_8x8DCT) && (mb_type & MB_TYPE_8x8) && rnd(2)) mb_type &= ~MB_TYPE_8x8DCT;
        memset(nnz, 0, sizeof(nnz));
        memset(ref, -2, sizeof(ref));
        memset(mv, 0, sizeof(mv));
        /* current MB: cache x 0..3, y 0..3 */
        fill_mb(mb_type, bidir, 0, 3, 0, 3, 0, 0);
        /* left neighbour's right column: its x = 3 -> cache x = -1 */
        fill_mb(left_type, bidir, 3, 3, 0, 3, 4, 0);
        /* top neighbour's bottom row: its y = 3 -> cache y = -1 */
        fill_mb(top_type, bidir, 0, 3, 3, 3, 0, 4);
        for (y = -1; y < 4; y++)
            for (x = -1; x < 4; x++)
                if (x >= 0 || y >= 0) {
                    int sparse = (int)rnd(4);
                    if (!(x < 0 && y < 0)) nnz[12 + x + 8 * y] = rnd(4) < (unsigned)sparse ? (uint8_t)rnd(3) : 0;
                }
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++)
                if (nnz[12 + x + 8 * y]) cbp |= 1 << ((y >> 1) * 2 + (x >> 1));
        if (!rnd(4)) { /* empty residual, common case */
            for (y = 0; y < 4; y++) for (x = 0; x < 4; x++) nnz[12 + x + 8 * y] = 0;
            cbp = 0;
        }

        /* Exactly as h264_filter_mb_fast_internal. */
        if ((mb_type & MB_TYPE_8x8DCT) && (cbp & 7) == 7) continue; /* constant strength 2 */
        mask_edge1 = (3 * (((5 * mb_type) >> 5) & 1)) | (mb_type >> 4 & 1);
        mask_edge1 = (mb_type & (MB_TYPE_16x16 | MB_TYPE_8x16)) ? 3 : (mb_type & MB_TYPE_16x8) ? 1 : 0;
        mask_edge0 = ((mb_type & (MB_TYPE_16x16 | MB_TYPE_8x16)) &&
                      (left_type & (MB_TYPE_16x16 | MB_TYPE_8x16))) ? 3 : 0;
        step = (mb_type & MB_TYPE_8x8DCT) ? 2 : 1;
        edges = ((mb_type & MB_TYPE_16x16) && !(cbp & 15)) ? 1 : 4;
        memset(bS, 0x55, sizeof(bS));
        xbox_h264_loop_filter_strength(bS, nnz, ref, mv, bidir, edges, step, mask_edge0, mask_edge1, field);

        for (dir = 0; dir < 2; dir++) {
            static const uint8_t mask_edge_tab[2][8] = { { 0, 3, 3, 3, 1, 1, 1, 1 }, { 0, 3, 1, 1, 3, 3, 3, 3 } };
            const int mask_edge = mask_edge_tab[dir][(mb_type >> 3) & 7];
            for (e = 0; e < 4; e++) {
                if (edges == 1 && e) continue;
                if ((mb_type & MB_TYPE_8x8DCT) && (e & 1)) continue;
                for (i = 0; i < 4; i++) {
                    int bx = dir ? i : e, by = dir ? e : i;
                    int b = 12 + bx + 8 * by, bn = b - (dir ? 8 : 1);
                    int want, got = bS[dir][e][i];
                    if (nnz[b] | nnz[bn]) want = 2;
                    else if (e && (e & mask_edge)) want = 0;
                    else want = ref_check_mv(bidir, b, bn, lim);
                    compared++;
                    if (want != got) {
                        if (failures++ < 10)
                            printf("FAIL iter %ld dir %d edge %d blk %d: want %d got %d (mb %x left %x bidir %d)\n",
                                   iter, dir, e, i, want, got, mb_type, left_type, bidir);
                    }
                }
            }
        }
    }
    printf("lf-strength: %ld block edges compared, %ld mismatches\n", compared, failures);
    return failures != 0;
}
