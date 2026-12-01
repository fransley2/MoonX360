/* SPDX-License-Identifier: LGPL-2.1-or-later
 * MPEG-2 IDCT and sparse DC reconstruction from Moonlight360's
 * patches/ffmpeg-xenon-vmx128.patch (v0.4.1 / 184a29f5).
 * Adapted from AltiVec to Xbox 360 XDK VMX128 intrinsics.
 */
#pragma once

typedef __vector4 xv_u8, xv_s8, xv_s16, xv_s32, xv_u32, xv_f32;

/* Generated (see the comment above xm_dc_add): by DC coefficient + 2048, which pattern. */
static const uint8_t xm_mismatch_pattern[4096] = {
    0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,
    0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,
    0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,
    0,0,1,2,3,4,0,0,0,0,1,2,3,4,0,0,0,0,1,5,3,4,0,0,0,0,1,5,3,4,0,0,
    0,0,1,5,3,4,0,0,0,0,1,5,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,
    0,0,1,6,3,4,0,0,0,0,1,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,
    0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,
    0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,
    0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,
    0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,
    0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,
    0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,4,0,0,0,0,0,6,3,7,0,0,
    0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,
    0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,
    0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,
    0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,
    0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,
    0,0,0,6,3,7,0,0,0,0,0,6,3,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,0,0,0,6,8,7,0,0,
    0,0,0,6,8,7,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,0,0,0,6,8,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,
    0,0,0,6,10,9,0,0,0,0,0,6,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,0,0,0,11,10,9,0,0,
    0,0,0,11,10,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,
    0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,
    0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,
    0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,
    0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,
    0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,0,0,0,11,12,9,0,0,
    0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,
    0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,
    0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,
    0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,
    0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,
    0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,0,0,0,13,12,9,0,0,
    0,0,0,13,12,9,0,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,0,0,0,13,12,9,14,0,
    0,0,0,13,12,9,14,0,0,0,0,13,12,15,14,0,0,0,0,13,12,15,14,0,0,0,0,13,12,15,14,0,
    0,0,0,13,12,15,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,
    0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,
    0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,
    0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,0,0,0,13,12,16,14,0,
};
/* The patterns, a row of eight a line; pattern 0 is none. */
static XM_ALIGNED const int8_t xm_mismatch_patterns[17][64] = {
    { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,1,0,1,0,0,0,0,1,0,1,0,1,0,0,1,0,1,0,1,0,0,0,0,1,0,1,0,1,0,0,1,0,1,0,1,0,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,-1,-1,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,-1,-1,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,-1,0,-1,0,0,0,0,-1,0,-1,0,0,0,0,0,0,-1,0,-1,0,0,0,0,-1,0,-1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,1,0,1,0,0,0,0,1,0,1,0,0,0,0,1,0,1,0,1,0,0,0,0,1,0,1,0,1,0,0,0,0,1,0,1,0,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,1,0,1,0,0,0,0,1,0,1,0,1,0,0,0,0,1,0,1,0,1,0,0,0,0,1,0,1,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,0,-1,0,0,0,0,0,0,-1,0,-1,0,0,0,0,-1,0,-1,0,0,0,0,0,0,-1,0,-1,0,0,0,0,-1,0,-1,0,0,0,0,0,0,-1,0,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,-1,0,-1,0,-1,0,-1,-1,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,-1,-1,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,-1,-1,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,-1,-1,0,-1,0,-1,0,-1,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,0,-1,0,0,0,0,0,0,-1,0,-1,0,0,0,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,0,0,0,-1,0,-1,0,0,0,0,0,0,-1,0,0,0,0,0,0,0,0,0,0,0,0 },
    { 1,0,1,0,1,0,1,0,0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1,0,1,0,1 },
    { 0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,1,0,1,0,0,0,0,0,0,1,0,1,0,0,0,0,1,0,1,0,0,0,0,0,0,1,0,1,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,1,0,1,0,1,0,0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1,0,1,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,1,0,0,0,0,0,0,1,0,1,0,0,0,0,1,0,1,0,0,0,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,-1,0,0,0,0,0,0,-1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,-1,0,-1,0,0,0,0,0,0,-1,0,-1,0,0,0,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,0,0,0,-1,0,-1,0,0,0,0,0,0,-1,0,-1,0,0,0,0,0,0,0,0,0,0 },
    { 0,0,0,0,0,0,0,0,0,0,-1,0,-1,0,0,0,0,-1,0,-1,0,-1,0,0,0,0,-1,0,-1,0,-1,0,0,-1,0,-1,0,-1,0,0,0,0,-1,0,-1,0,-1,0,0,0,0,-1,0,-1,0,0,0,0,0,0,0,0,0,0 },
};

/* Sixteen bytes of n (0 to 255), made without a trip through memory: a vector load behind the store of the value
 * would wait about 60 cycles on this CPU. lvsl gives the low four bits of an address as its first byte. */
XV_INLINE xv_u8 xv_splat_byte(unsigned n)
{
    return xm_splat_byte(n);
}

/* Adds an inter block to its eight by eight pixels when the block's last coefficient in scan order is the first:
 * then only the DC coefficient is set, and perhaps the very last one at 1, which MPEG-2's mismatch control toggles in
 * about half of all blocks. Nearly half of a stream's blocks are of this kind. FFmpeg's simple IDCT, which the
 * encoder's pictures are made with too, turns the DC coefficient alone into one value q for all 64 pixels, and the
 * two together into q plus a pattern of -1, 0 and +1 that depends on the DC coefficient: 17 patterns in all, for
 * most DC values the empty one. The tables hold them (made by trying every DC value against the IDCT's arithmetic;
 * checked against ff_simple_idct_add_int16_8bit for each). The same pixels as the IDCT, without its multiplies.
 * Returns 0, with nothing done, for a block or a destination it doesn't cover. dest is 8-aligned. */
XV_INLINE int xm_dc_add(uint8_t *dest, ptrdiff_t stride, const int16_t *block)
{
    const int dc = block[0];
    if ((unsigned)(dc + 2048) >= 4096 || (unsigned)block[63] > 1 || ((uintptr_t)dest & 7))
        return 0;
    const int q = (131064 * (dc + 4)) >> 20;   /* W4 * (8 * dc + 32) >> 20: -256 to 256 */
    const int pattern = block[63] ? xm_mismatch_pattern[dc + 2048] : 0;
    if (!pattern) {
        /* One value for all: a saturating add or subtract of bytes clips as the IDCT's add does. */
        if (!q)
            return 1;
        const int size = q < 0 ? -q : q;
        const xv_u8 amount = xv_splat_byte(size > 255 ? 255 : size);   /* 255 already clips any pixel */
        if (q > 0)
            for (int y = 0; y < 8; y++, dest += stride)
                xv_store8(dest, __vaddubs(xm_load8(dest), amount), 0);
        else
            for (int y = 0; y < 8; y++, dest += stride)
                xv_store8(dest, __vsububs(xm_load8(dest), amount), 0);
        return 1;
    }
    const int8_t *const rows = xm_mismatch_patterns[pattern];
    const xv_u8 high = q < 0 ? (xv_u8)__vspltisb(-1) : q > 255 ? __vspltisb(1) : __vspltisb(0);
    const xv_s16 q16 = (xv_s16)__vmrghb(high, xv_splat_byte(q & 255));
    for (int y = 0; y < 8; y += 2) {
        const xv_s8 two = xm_load_vec(rows + y * 8);
        xv_s16 r = __vadduhm(__vadduhm(q16, __vupkhsb(two)), xv_widen(xm_load8(dest)));
        xv_store8(dest, __vpkshus(r, r), 0);
        dest += stride;
        r = __vadduhm(__vadduhm(q16, __vupklsb(two)), xv_widen(xm_load8(dest)));
        xv_store8(dest, __vpkshus(r, r), 0);
        dest += stride;
    }
    return 1;
}

/* The same for an intra block, whose pixels are the transform's values themselves: q and the pattern, clipped. */
XV_INLINE int xm_dc_put(uint8_t *dest, ptrdiff_t stride, const int16_t *block)
{
    const int dc = block[0];
    if ((unsigned)(dc + 2048) >= 4096 || (unsigned)block[63] > 1 || ((uintptr_t)dest & 7))
        return 0;
    const int q = (131064 * (dc + 4)) >> 20;
    const int pattern = block[63] ? xm_mismatch_pattern[dc + 2048] : 0;
    if (!pattern) {
        const xv_u8 value = xv_splat_byte(q < 0 ? 0 : q > 255 ? 255 : q);
        for (int y = 0; y < 8; y++, dest += stride)
            xv_store8(dest, value, 0);
        return 1;
    }
    const int8_t *const rows = xm_mismatch_patterns[pattern];
    const xv_u8 high = q < 0 ? (xv_u8)__vspltisb(-1) : q > 255 ? __vspltisb(1) : __vspltisb(0);
    const xv_s16 q16 = (xv_s16)__vmrghb(high, xv_splat_byte(q & 255));
    for (int y = 0; y < 8; y += 2) {
        const xv_s8 two = xm_load_vec(rows + y * 8);
        xv_s16 r = __vadduhm(q16, __vupkhsb(two));
        xv_store8(dest, __vpkshus(r, r), 0);
        dest += stride;
        r = __vadduhm(q16, __vupklsb(two));
        xv_store8(dest, __vpkshus(r, r), 0);
        dest += stride;
    }
    return 1;
}

/* ---- The 8x8 inverse transform ----
 * FFmpeg's simple IDCT (simple_idct_template.c, 8 bits), the one the encoder's pictures are made with too, so
 * every pixel must come out the same: in C it is some 350 integer multiplies a block, about 3,400 cycles on this CPU
 * (decbench, 2026-11-25), and VMX128 has no integer multiply at all. It does multiply floats, and a float holds
 * integers up to 2^24 exactly. So each 16-bit input is split into its low 8 bits and the rest, both small enough
 * that their products with the transform's constants, and the sums of up to four of those, stay under 2^24:
 * computed in floats they are exact whatever the rounding mode, and the two halves are put together as integers.
 * The products with W4 = 2^14 - 1 are a shift and a subtraction. Sums of 32 bits wrap as the C code's do. */

#define XM_W1 22725
#define XM_W2 21407
#define XM_W3 19266
#define XM_W5 12873
#define XM_W6 8867
#define XM_W7 4520
static XM_ALIGNED const float xm_w[6][4] = {
    { XM_W1, XM_W1, XM_W1, XM_W1 }, { XM_W2, XM_W2, XM_W2, XM_W2 }, { XM_W3, XM_W3, XM_W3, XM_W3 },
    { XM_W5, XM_W5, XM_W5, XM_W5 }, { XM_W6, XM_W6, XM_W6, XM_W6 }, { XM_W7, XM_W7, XM_W7, XM_W7 },
};
static XM_ALIGNED const int32_t xm_ints[3][4] = {
    { 255, 255, 255, 255 }, { 524256, 524256, 524256, 524256 } /* W4 * 32 */, { 20, 20, 20, 20 },
};
/* A block whose rows 4 to 7 hold nothing but the mismatch bit (the last coefficient at 1): the row pass turns row 7
 * into 2 -6 9 -11 11 -9 6 -2. Rows 6 and 7 as the column pass takes them, for columns 0 to 3 and 4 to 7; and what
 * row 7 then adds to the column pass's odd half, b0 to b3, in the same columns. */
#define XM_MISMATCH_B(w) { 2 * (w), -6 * (w), 9 * (w), -11 * (w) }, { 11 * (w), -9 * (w), 6 * (w), -2 * (w) }
static XM_ALIGNED const int32_t xm_mismatch_b[4][2][4] = {
    { XM_MISMATCH_B(XM_W7) }, { XM_MISMATCH_B(-XM_W5) }, { XM_MISMATCH_B(XM_W3) }, { XM_MISMATCH_B(-XM_W1) },
};
static XM_ALIGNED const uint8_t xm_halves[2][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23 },
    { 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31 },
};

/* Which of a pass's eight inputs there are: all; x0 to x3 only (the rest are zero and not looked at); or, in the
 * column pass, x0 to x3 and the mismatch bit's row 7, whose share is the constants above. */
enum { XM_ALL, XM_FOUR, XM_FOUR_AND_MISMATCH };

XV_INLINE xv_f32 xm_weight(int i)
{
    const float *p = xm_w[i];
    return xm_load_words(p);
}

XV_INLINE xv_s32 xm_int(int i)
{
    const int32_t *p = xm_ints[i];
    return xm_load_words(p);
}


/* w * x for 32-bit lanes within 16 bits, as floats: the low 8 bits' share and the rest's. */
#define XM_SPLIT(x, from) \
    const xv_s32 x = from; \
    const xv_f32 x##l = __vcfsx(__vand(x, low), 0), x##h = __vcfsx(__vsraw(x, eight), 0)
/* The two shares of a sum back together: an exact 32-bit integer. */
#define XM_JOIN(s) __vadduwm(__vctsxs(s##h, 8), __vctsxs(s##l, 0))

/* One pass over four rows or four columns at once, a lane each. A row's (column's) eight values x0 to x7 come two
 * to a vector, 16 bits each: x0 in the first half of p01 and x1 in the second, and so on; o0 to o7 are its results
 * as 32-bit integers, (a +- b) >> shift. rows: the row pass, where the C code turns a row with nothing but its first
 * value into eight times that value, not what the formula gives. half: for XM_FOUR_AND_MISMATCH, which columns the
 * lanes are (0: 0 to 3, 1: 4 to 7). single: every multiplied input (all but x0 and x4) is within +-XM_SMALL, so
 * each product and each sum of products stays under 2^24 with the inputs whole: one multiply a product, no split
 * (Moonlight360 v0.6.1, af533bc).
 * Macros, not functions: results handed back through pointers, even from an inlined function, are kept on the
 * stack by this compiler, and each is read back within a few instructions of being stored. */
#define XM_PASS(p01, p23, p45, p67, rows, inputs, half, single, o0, o1, o2, o3, o4, o5, o6, o7) \
    do { \
        const int all = (inputs) == XM_ALL; \
        const xv_s32 low = xm_int(0); \
        xv_u32 eight = __vspltisw(8); \
        xv_f32 zero = (xv_f32)__vspltisw(0); \
        /* The odd half first (it needs the most registers, and the even half's sums would hold four of them): an \
         * input at a time over all eight sums, so that no multiply waits for the one before it. */ \
        xv_s32 b0, b1, b2, b3; \
        if (single) { \
            const xv_f32 w1 = xm_weight(0), w3 = xm_weight(2), w5 = xm_weight(3), w7 = xm_weight(5); \
            xv_f32 f0, f1, f2, f3; \
            { \
                const xv_f32 x1 = __vcfsx(__vupklsh(p01), 0); \
                f0 = __vmaddfp(w1, x1, zero); \
                f1 = __vmaddfp(w3, x1, zero); \
                f2 = __vmaddfp(w5, x1, zero); \
                f3 = __vmaddfp(w7, x1, zero); \
            } \
            { \
                const xv_f32 x3 = __vcfsx(__vupklsh(p23), 0); \
                f0 = __vmaddfp(w3, x3, f0); \
                f1 = __vnmsubfp(w7, x3, f1); \
                f2 = __vnmsubfp(w1, x3, f2); \
                f3 = __vnmsubfp(w5, x3, f3); \
            } \
            if (all) { \
                const xv_f32 x5 = __vcfsx(__vupklsh(p45), 0); \
                const xv_f32 x7 = __vcfsx(__vupklsh(p67), 0); \
                f0 = __vmaddfp(w5, x5, f0); \
                f1 = __vnmsubfp(w1, x5, f1); \
                f2 = __vmaddfp(w7, x5, f2); \
                f3 = __vmaddfp(w3, x5, f3); \
                f0 = __vmaddfp(w7, x7, f0); \
                f1 = __vnmsubfp(w5, x7, f1); \
                f2 = __vmaddfp(w3, x7, f2); \
                f3 = __vnmsubfp(w1, x7, f3); \
            } \
            b0 = __vctsxs(f0, 0); \
            b1 = __vctsxs(f1, 0); \
            b2 = __vctsxs(f2, 0); \
            b3 = __vctsxs(f3, 0); \
            if ((inputs) == XM_FOUR_AND_MISMATCH) { \
                b0 = __vadduwm(b0, xm_load_words(xm_mismatch_b[0][half])); \
                b1 = __vadduwm(b1, xm_load_words(xm_mismatch_b[1][half])); \
                b2 = __vadduwm(b2, xm_load_words(xm_mismatch_b[2][half])); \
                b3 = __vadduwm(b3, xm_load_words(xm_mismatch_b[3][half])); \
            } \
        } else { \
            const xv_f32 w1 = xm_weight(0), w3 = xm_weight(2), w5 = xm_weight(3), w7 = xm_weight(5); \
            xv_f32 b0l, b0h, b1l, b1h, b2l, b2h, b3l, b3h; \
            { \
                XM_SPLIT(x1, __vupklsh(p01)); \
                b0l = __vmaddfp(w1, x1l, zero); \
                b0h = __vmaddfp(w1, x1h, zero); \
                b1l = __vmaddfp(w3, x1l, zero); \
                b1h = __vmaddfp(w3, x1h, zero); \
                b2l = __vmaddfp(w5, x1l, zero); \
                b2h = __vmaddfp(w5, x1h, zero); \
                b3l = __vmaddfp(w7, x1l, zero); \
                b3h = __vmaddfp(w7, x1h, zero); \
            } \
            { \
                XM_SPLIT(x3, __vupklsh(p23)); \
                b0l = __vmaddfp(w3, x3l, b0l); \
                b0h = __vmaddfp(w3, x3h, b0h); \
                b1l = __vnmsubfp(w7, x3l, b1l); \
                b1h = __vnmsubfp(w7, x3h, b1h); \
                b2l = __vnmsubfp(w1, x3l, b2l); \
                b2h = __vnmsubfp(w1, x3h, b2h); \
                b3l = __vnmsubfp(w5, x3l, b3l); \
                b3h = __vnmsubfp(w5, x3h, b3h); \
            } \
            if (all) { \
                { \
                    XM_SPLIT(x5, __vupklsh(p45)); \
                    b0l = __vmaddfp(w5, x5l, b0l); \
                    b0h = __vmaddfp(w5, x5h, b0h); \
                    b1l = __vnmsubfp(w1, x5l, b1l); \
                    b1h = __vnmsubfp(w1, x5h, b1h); \
                    b2l = __vmaddfp(w7, x5l, b2l); \
                    b2h = __vmaddfp(w7, x5h, b2h); \
                    b3l = __vmaddfp(w3, x5l, b3l); \
                    b3h = __vmaddfp(w3, x5h, b3h); \
                } \
                { \
                    XM_SPLIT(x7, __vupklsh(p67)); \
                    b0l = __vmaddfp(w7, x7l, b0l); \
                    b0h = __vmaddfp(w7, x7h, b0h); \
                    b1l = __vnmsubfp(w5, x7l, b1l); \
                    b1h = __vnmsubfp(w5, x7h, b1h); \
                    b2l = __vmaddfp(w3, x7l, b2l); \
                    b2h = __vmaddfp(w3, x7h, b2h); \
                    b3l = __vnmsubfp(w1, x7l, b3l); \
                    b3h = __vnmsubfp(w1, x7h, b3h); \
                } \
            } \
            b0 = XM_JOIN(b0); \
            b1 = XM_JOIN(b1); \
            b2 = XM_JOIN(b2); \
            b3 = XM_JOIN(b3); \
            if ((inputs) == XM_FOUR_AND_MISMATCH) { \
                b0 = __vadduwm(b0, xm_load_words(xm_mismatch_b[0][half])); \
                b1 = __vadduwm(b1, xm_load_words(xm_mismatch_b[1][half])); \
                b2 = __vadduwm(b2, xm_load_words(xm_mismatch_b[2][half])); \
                b3 = __vadduwm(b3, xm_load_words(xm_mismatch_b[3][half])); \
            } \
        } \
        /* The even half: W4 = 2^14 - 1 times x0 +- x4, and W2 and W6 on x2 and x6. */ \
        xv_s32 e, d, u, v; \
        { \
            xv_u32 fourteen = __vspltisw(14); \
            const xv_s32 round = (rows) ? __vslw(__vspltisw(1), __vspltisw(10)) : xm_int(1); \
            const xv_s32 x0 = __vupkhsh(p01); \
            xv_s32 sum = x0, difference = x0; \
            if (all) { \
                const xv_s32 x4 = __vupkhsh(p45); \
                sum = __vadduwm(x0, x4); \
                difference = __vsubuwm(x0, x4); \
            } \
            const xv_s32 sum14 = __vslw(sum, fourteen), difference14 = all ? __vslw(difference, fourteen) : sum14; \
            e = __vadduwm(__vsubuwm(sum14, sum), round); \
            d = all ? __vadduwm(__vsubuwm(difference14, difference), round) : e; \
            if (rows) { \
                /* Lanes whose x1 to x7 are all zero. */ \
                xv_s32 others = __vor(__vupklsh(p01), __vor(__vupkhsh(p23), __vupklsh(p23))); \
                if (all) { \
                    const xv_s16 rest = __vor(p45, p67); \
                    others = __vor(others, __vor(__vupkhsh(rest), __vupklsh(rest))); \
                } \
                const __vector4 dc_only = __vcmpequw(others, __vspltisw(0)); \
                e = __vsel(e, sum14, dc_only); \
                d = all ? __vsel(d, difference14, dc_only) : e; \
            } \
            const xv_f32 w2 = xm_weight(1), w6 = xm_weight(4); \
            if (single) { \
                const xv_f32 x2 = __vcfsx(__vupkhsh(p23), 0); \
                xv_f32 uf = __vmaddfp(w2, x2, zero), vf = __vmaddfp(w6, x2, zero); \
                if (all) { \
                    const xv_f32 x6 = __vcfsx(__vupkhsh(p67), 0); \
                    uf = __vmaddfp(w6, x6, uf); \
                    vf = __vnmsubfp(w2, x6, vf); \
                } \
                u = __vctsxs(uf, 0); \
                v = __vctsxs(vf, 0); \
            } else { \
                XM_SPLIT(x2, __vupkhsh(p23)); \
                xv_f32 ul = __vmaddfp(w2, x2l, zero), uh = __vmaddfp(w2, x2h, zero); \
                xv_f32 vl = __vmaddfp(w6, x2l, zero), vh = __vmaddfp(w6, x2h, zero); \
                if (all) { \
                    XM_SPLIT(x6, __vupkhsh(p67)); \
                    ul = __vmaddfp(w6, x6l, ul); \
                    uh = __vmaddfp(w6, x6h, uh); \
                    vl = __vnmsubfp(w2, x6l, vl); \
                    vh = __vnmsubfp(w2, x6h, vh); \
                } \
                u = XM_JOIN(u); \
                v = XM_JOIN(v); \
            } \
        } \
        const xv_s32 a0 = __vadduwm(e, u), a1 = __vadduwm(d, v), a2 = __vsubuwm(d, v), a3 = __vsubuwm(e, u); \
        const xv_u32 shift = (rows) ? __vspltisw(11) : (xv_u32)xm_int(2); \
        o0 = __vsraw(__vadduwm(a0, b0), shift); \
        o7 = __vsraw(__vsubuwm(a0, b0), shift); \
        o1 = __vsraw(__vadduwm(a1, b1), shift); \
        o6 = __vsraw(__vsubuwm(a1, b1), shift); \
        o2 = __vsraw(__vadduwm(a2, b2), shift); \
        o5 = __vsraw(__vsubuwm(a2, b2), shift); \
        o3 = __vsraw(__vadduwm(a3, b3), shift); \
        o4 = __vsraw(__vsubuwm(a3, b3), shift); \
    } while (0)

/* The row pass over four of the block's rows, r0 to r3: its results as the column pass takes them, 16 bits each as
 * the C code stores them, two rows a vector: the four rows' columns 0 to 3 in y01 and y23, columns 4 to 7 in z01
 * and z23. four: the rows' columns 4 to 7 are empty. */
#define XM_ROW_PASS(r0, r1, r2, r3, four, single, y01, y23, z01, z23) \
    do { \
        xv_s16 rr0 = r0; \
        /* x0 to x7: a lane a row. */ \
        const xv_s16 rt0 = __vmrghh(rr0, r2), rt1 = __vmrghh(r1, r3); \
        const xv_s16 c01 = __vmrghh(rt0, rt1), c23 = __vmrglh(rt0, rt1); \
        xv_s16 c45 = c01, c67 = c01; \
        if (!(four)) { \
            const xv_s16 rt2 = __vmrglh(rr0, r2), rt3 = __vmrglh(r1, r3); \
            c45 = __vmrghh(rt2, rt3); \
            c67 = __vmrglh(rt2, rt3); \
        } \
        xv_s32 ro0, ro1, ro2, ro3, ro4, ro5, ro6, ro7; \
        XM_PASS(c01, c23, c45, c67, 1, (four) ? XM_FOUR : XM_ALL, 0, single, ro0, ro1, ro2, ro3, ro4, ro5, ro6, ro7); \
        /* Back to a row a group of four, cut to 16 bits. */ \
        const xv_s16 p02 = __vpkuwum(ro0, ro2), p13 = __vpkuwum(ro1, ro3); \
        const xv_s16 p46 = __vpkuwum(ro4, ro6), p57 = __vpkuwum(ro5, ro7); \
        const xv_s32 m0 = (xv_s32)__vmrghh(p02, p13), m1 = (xv_s32)__vmrglh(p02, p13); \
        const xv_s32 m2 = (xv_s32)__vmrghh(p46, p57), m3 = (xv_s32)__vmrglh(p46, p57); \
        y01 = __vmrghw(m0, m1); \
        y23 = __vmrglw(m0, m1); \
        z01 = __vmrghw(m2, m3); \
        z23 = __vmrglw(m2, m3); \
    } while (0)

/* The column pass over four columns: two rows a vector in, two rows a vector out (16 bits, the four columns of one
 * row, then of the next). */
#define XM_COLUMN_PASS(y01, y23, y45, y67, inputs, half, single, q01, q23, q45, q67) \
    do { \
        xv_s16 cy01 = y01, cy23 = y23, cy45 = y45, cy67 = y67; \
        xv_s32 co0, co1, co2, co3, co4, co5, co6, co7; \
        XM_PASS(cy01, cy23, cy45, cy67, 0, inputs, half, single, co0, co1, co2, co3, co4, co5, co6, co7); \
        q01 = __vpkswss(co0, co1); \
        q23 = __vpkswss(co2, co3); \
        q45 = __vpkswss(co4, co5); \
        q67 = __vpkswss(co6, co7); \
    } while (0)

/* For the passes with one multiply a product (single above), from Moonlight360 v0.6.1 (af533bc, LGPL 2.1 or
 * later): an input within +-XM_SMALL keeps (W1 + W3 + W5 + W7) * 282 = 16,746,288 under 2^24, so every product and
 * sum of products is exact in a float. The lanes looked at: a row's columns other than 0 and 4 (x0 and x4 are not
 * multiplied by floats), and in the column pass's two-rows vectors the second row only (rows 1 and 5; rows 0 and 4
 * are x0 and x4). */
#define XM_SMALL 282
#define XM_CR6_ALL_FALSE 0x20   /* xnamath.h XM_CRMASK_CR6FALSE */
static XM_ALIGNED const int16_t xm_small[3][8] = {
    { XM_SMALL, XM_SMALL, XM_SMALL, XM_SMALL, XM_SMALL, XM_SMALL, XM_SMALL, XM_SMALL },
    { 0, -1, -1, -1, 0, -1, -1, -1 },
    { 0, 0, 0, 0, -1, -1, -1, -1 },
};

/* |v| saturated, so no lane wraps to a negative. */
XV_INLINE xv_s16 xm_abs(xv_s16 v)
{
    return __vmaxsh(v, __vsubshs(__vzero(), v));
}

/* m's lanes all <= XM_SMALL. */
XV_INLINE int xm_all_small(xv_s16 m)
{
    unsigned int cr;
    __vcmpgtshR(m, xm_load_coeff(xm_small[0]), &cr);
    return (cr & XM_CR6_ALL_FALSE) != 0;
}

/* Rows a to d as the row pass takes them: every value but columns 0 and 4 within +-XM_SMALL. */
XV_INLINE int xm_rows_small(xv_s16 a, xv_s16 b, xv_s16 c, xv_s16 d)
{
    const xv_s16 m = __vmaxsh(__vmaxsh(xm_abs(a), xm_abs(b)), __vmaxsh(xm_abs(c), xm_abs(d)));
    return xm_all_small(__vand(m, xm_load_coeff(xm_small[1])));
}

/* A column pass's inputs (two rows a vector): rows 1, 2, 3, 5, 6 and 7 within +-XM_SMALL. four: y45 and y67 are
 * not there. */
XV_INLINE int xm_columns_small(xv_s16 y01, xv_s16 y23, xv_s16 y45, xv_s16 y67, int four)
{
    const xv_s16 second = xm_load_coeff(xm_small[2]);
    xv_s16 m = __vmaxsh(__vand(xm_abs(y01), second), xm_abs(y23));
    if (!four)
        m = __vmaxsh(m, __vmaxsh(__vand(xm_abs(y45), second), xm_abs(y67)));
    return xm_all_small(m);
}

#define XM_COLUMN_PASS_ANY(y01, y23, y45, y67, inputs, half, try_single, q01, q23, q45, q67) \
    do { \
        if ((try_single) && xm_columns_small(y01, y23, y45, y67, (inputs) != XM_ALL)) \
            XM_COLUMN_PASS(y01, y23, y45, y67, inputs, half, 1, q01, q23, q45, q67); \
        else \
            XM_COLUMN_PASS(y01, y23, y45, y67, inputs, half, 0, q01, q23, q45, q67); \
    } while (0)

#define XM_ROW_PASS_ANY(r0, r1, r2, r3, four, try_single, y01, y23, z01, z23) \
    do { \
        if ((try_single) && xm_rows_small(r0, r1, r2, r3)) \
            XM_ROW_PASS(r0, r1, r2, r3, four, 1, y01, y23, z01, z23); \
        else \
            XM_ROW_PASS(r0, r1, r2, r3, four, 0, y01, y23, z01, z23); \
    } while (0)

/* Two rows of results (columns 0 to 3 in q, 4 to 7 in w) added to the pixels at dest, or put there. */
XV_INLINE uint8_t *xm_two_rows(uint8_t *dest, ptrdiff_t stride, xv_s16 q, xv_s16 w, int add)
{
    xv_s16 first = __vperm(q, w, xm_load_vec(xm_halves[0])), second = __vperm(q, w, xm_load_vec(xm_halves[1]));
    if (add)
        first = __vadduhm(first, xv_widen(xm_load8(dest)));
    xv_store8(dest, __vpkshus(first, first), 0);
    dest += stride;
    if (add)
        second = __vadduhm(second, xv_widen(xm_load8(dest)));
    xv_store8(dest, __vpkshus(second, second), 0);
    return dest + stride;
}

/* The block's transform, added to the 8x8 pixels at dest (add) or put there. block and dest's rows are aligned as
 * the decoder has them: the block to 16 bytes, dest to 8. Leaves the block as it was. try_single: passes whose
 * inputs are small enough take one multiply a product (XBOX_MPEG2_IDCT_SMALL). */
XV_INLINE void xm_idct_any(uint8_t *dest, ptrdiff_t stride, const int16_t *block, int add, int try_single)
{
    const xm_block_halves halves(block);
    const xv_s16 r0 = xm_load_coeff(block + 0), r1 = xm_load_coeff(block + 8), r2 = xm_load_coeff(block + 16), r3 = xm_load_coeff(block + 24);
    xv_s16 y01, y23, z01, z23, q01, q23, q45, q67, w01, w23, w45, w67;

    if (halves[1] | halves[3] | halves[5] | halves[7])
        XM_ROW_PASS_ANY(r0, r1, r2, r3, 0, try_single, y01, y23, z01, z23);
    else
        XM_ROW_PASS_ANY(r0, r1, r2, r3, 1, try_single, y01, y23, z01, z23);
    if (halves[8] | halves[9] | halves[10] | halves[11] | halves[12] | halves[13] | halves[14] | (halves[15] > 1)) {
        const xv_s16 r4 = xm_load_coeff(block + 32), r5 = xm_load_coeff(block + 40), r6 = xm_load_coeff(block + 48), r7 = xm_load_coeff(block + 56);
        xv_s16 y45, y67, z45, z67;
        XM_ROW_PASS_ANY(r4, r5, r6, r7, 0, try_single, y45, y67, z45, z67);
        XM_COLUMN_PASS_ANY(y01, y23, y45, y67, XM_ALL, 0, try_single, q01, q23, q45, q67);
        XM_COLUMN_PASS_ANY(z01, z23, z45, z67, XM_ALL, 1, try_single, w01, w23, w45, w67);
    } else if (halves[15]) {
        XM_COLUMN_PASS_ANY(y01, y23, y01, y01, XM_FOUR_AND_MISMATCH, 0, try_single, q01, q23, q45, q67);
        XM_COLUMN_PASS_ANY(z01, z23, z01, z01, XM_FOUR_AND_MISMATCH, 1, try_single, w01, w23, w45, w67);
    } else {
        XM_COLUMN_PASS_ANY(y01, y23, y01, y01, XM_FOUR, 0, try_single, q01, q23, q45, q67);
        XM_COLUMN_PASS_ANY(z01, z23, z01, z01, XM_FOUR, 1, try_single, w01, w23, w45, w67);
    }
    dest = xm_two_rows(dest, stride, q01, w01, add);
    dest = xm_two_rows(dest, stride, q23, w23, add);
    dest = xm_two_rows(dest, stride, q45, w45, add);
    xm_two_rows(dest, stride, q67, w67, add);
}

XV_INLINE void xm_idct(uint8_t *dest, ptrdiff_t stride, const int16_t *block, int add)
{
    xm_idct_any(dest, stride, block, add, 0);
}
