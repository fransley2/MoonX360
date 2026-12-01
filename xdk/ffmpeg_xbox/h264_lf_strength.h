/*
 * H.264 boundary strengths for a whole macroblock, the h264_loop_filter_strength
 * hook of FFmpeg 1.2's H264DSPContext.
 *
 * FFmpeg 1.2 only provides this hook as x86 assembly (x86/h264_deblock.asm),
 * and ff_h264_filter_mb_fast() falls back to the slower ff_h264_filter_mb()
 * when the hook is NULL. So on Xbox every macroblock went through the scalar
 * per-edge path. This C version gives the same strengths, so the batched
 * per-macroblock path in h264_loopfilter.c runs on Xenon too.
 *
 * Iteration order and the mask/step semantics follow the x86 routine:
 *   dir 1 (horizontal edges): edges 0..edges-1 by step; an edge e with
 *     (e & mask_mv1) has no motion-vector check (strength 0 unless nnz).
 *   dir 0 (vertical edges): rows 0..3; a row r with (r & mask_mv0) reuses
 *     the motion-vector result of the last row checked (row 0), as the
 *     partitions guarantee identical motion along the column.
 * The motion-vector/reference test itself is check_mv() of h264_loopfilter.c
 * (the scalar reference), so the strengths are identical to the scalar path.
 *
 * Part of FFmpeg's H.264 decoder logic (LGPL 2.1 or later). Plain C, so the
 * host test (tests/make_lf_strength_test.py) can compile it unchanged.
 */
#ifndef XBOX_H264_LF_STRENGTH_H
#define XBOX_H264_LF_STRENGTH_H

#include <stdint.h>

static __inline int xlfs_absdiff_ge(int a, int b, int limit)
{
    int d = a - b;
    return (d < 0 ? -d : d) >= limit;
}

/* check_mv() of h264_loopfilter.c, on the caches handed to the hook. */
static __inline int xlfs_check_mv(int8_t ref[2][40], int16_t mv[2][40][2],
                                  int bidir, int b, int bn, int mvy_limit)
{
    int v = ref[0][b] != ref[0][bn];
    if (!v && ref[0][b] != -1)
        v = ((unsigned)(mv[0][b][0] - mv[0][bn][0] + 3) >= 7U) |
            xlfs_absdiff_ge(mv[0][b][1], mv[0][bn][1], mvy_limit);
    if (bidir) {
        if (!v)
            v = (ref[1][b] != ref[1][bn]) |
                ((unsigned)(mv[1][b][0] - mv[1][bn][0] + 3) >= 7U) |
                xlfs_absdiff_ge(mv[1][b][1], mv[1][bn][1], mvy_limit);
        if (v) {
            if ((ref[0][b] != ref[1][bn]) | (ref[1][b] != ref[0][bn]))
                return 1;
            return ((unsigned)(mv[0][b][0] - mv[1][bn][0] + 3) >= 7U) |
                   xlfs_absdiff_ge(mv[0][b][1], mv[1][bn][1], mvy_limit) |
                   ((unsigned)(mv[1][b][0] - mv[0][bn][0] + 3) >= 7U) |
                   xlfs_absdiff_ge(mv[1][b][1], mv[0][bn][1], mvy_limit);
        }
    }
    return v;
}

static void xbox_h264_loop_filter_strength(int16_t bS[2][4][4], uint8_t nnz[40],
                                           int8_t ref[2][40], int16_t mv[2][40][2],
                                           int bidir, int edges, int step,
                                           int mask_mv0, int mask_mv1, int field)
{
    const int mvy_limit = field ? 2 : 4;
    int e, i;
    int carry[4] = { 0, 0, 0, 0 };

    /* Horizontal edges: bS[1][edge][column]. */
    for (e = 0; e < edges; e += step) {
        for (i = 0; i < 4; i++) {
            const int b = 12 + 8 * e + i, bn = b - 8;
            if (nnz[b] | nnz[bn])
                bS[1][e][i] = 2;
            else if (e & mask_mv1)
                bS[1][e][i] = 0;
            else
                bS[1][e][i] = (int16_t)xlfs_check_mv(ref, mv, bidir, b, bn, mvy_limit);
        }
    }
    /* Vertical edges: bS[0][edge][row]; edge i of row e. Only the edges
     * h264_filter_mb_fast_internal reads are computed: edge 0 alone when
     * edges == 1 (16x16, no residual), even edges with the 8x8 transform
     * (step 2); the others are left unwritten, as their values are unused. */
    for (e = 0; e < 4; e++) {
        for (i = 0; i < 4; i += (edges == 1 ? 4 : step)) {
            const int b = 12 + 8 * e + i, bn = b - 1;
            if (!(e & mask_mv0))
                carry[i] = xlfs_check_mv(ref, mv, bidir, b, bn, mvy_limit);
            bS[0][i][e] = (int16_t)((nnz[b] | nnz[bn]) ? 2 : carry[i]);
        }
    }
}

#endif
