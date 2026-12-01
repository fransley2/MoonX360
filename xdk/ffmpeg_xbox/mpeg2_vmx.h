#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct DSPContext;
/* XBOX_MPEG2_DIRECT: Moonlight360's direct forward 16x16 motion path in
 * mpegvideo.c (ml360-mpeg2-direct-mc.patch); uses the hpel tables above. */
/* Moonlight360 v0.6.1 (af533bc), each off unless asked for and measured:
 * XBOX_MPEG2_READER     a macroblock read through a local bit reader (ml361-mpeg2-reader.patch, mpeg12.c);
 *                       granted only with XBOX_MPEG2_COEF.
 * XBOX_MPEG2_COEF       inter coefficients from a 10-bit table (same patch); escapes and long codes stay on
 *                       FFmpeg's code.
 * XBOX_MPEG2_CLEAR      a macroblock's six blocks cleared with vector stores instead of memset.
 * XBOX_MPEG2_IDCT_SMALL the IDCT's passes with inputs within +-282 take one float multiply a product; needs
 *                       XBOX_MPEG2_IDCT. */
enum { XBOX_MPEG2_IDCT=1, XBOX_MPEG2_DC=2, XBOX_MPEG2_MC=4, XBOX_MPEG2_DIRECT=8,
       XBOX_MPEG2_READER=16, XBOX_MPEG2_COEF=32, XBOX_MPEG2_CLEAR=64, XBOX_MPEG2_IDCT_SMALL=128 };
#define XBOX_MPEG2_V061 (XBOX_MPEG2_READER|XBOX_MPEG2_COEF|XBOX_MPEG2_CLEAR|XBOX_MPEG2_IDCT_SMALL)
extern unsigned ff_xbox_mpeg2_flags;
unsigned ff_xbox_mpeg2_validate(unsigned requested);
void ff_xbox_mpeg2_dsp_init(struct DSPContext *dsp);
int ff_xbox_mpeg2_dc(uint8_t *dst,int stride,const int16_t *block,int add);

#ifdef __cplusplus
}
#endif
