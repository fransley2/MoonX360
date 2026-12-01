#pragma once
/* Host Hub dynamic background (Phase 4).
 *
 * Two small textures are generated on the CPU once per theme/accent and
 * then only re-used:
 *   - topographic contour lines, 1024x576 ARGB (2.25 MiB), drawn as one
 *     full-screen textured quad whose UV window drifts slowly (no upload);
 *   - a radial glow, 128x128 ARGB (64 KB), used for the selected-host
 *     illumination and a slow light sweep.
 * Per frame cost: one gradient + up to three batched textured quads.
 * No render targets, blur, bloom or per-frame texture creation.
 *
 * Reduced effects: gradient only. Reduced motion: static layers.
 * hub_background_release() frees the textures before a stream starts. */
#include <stdbool.h>
#include "host_hub.h"

#define HUB_BG_W 1024
#define HUB_BG_H 576
#define HUB_GLOW 128

/* Background style: 0 contours (default), 1 waves, 2 aurora, 3 mist (GPU shader
 * styles: a few dozen ALU per pixel, no noise or textures; theme colours). */
void ui_set_backdrop(int style);
int ui_get_backdrop(void);
void hub_background_attach(struct hub_view *v);
void hub_background_draw(const struct ds_ctx *d,float glow_x,float glow_y,float glow_r,void *user);
/* A copied recipe lets the retained scene refresh its background on its own. */
struct hub_background_scene {
    struct ds_theme theme;
    struct ui_frame frame;
    struct ui_motion_policy policy;
    float scale,glow_x,glow_y,glow_r;
};
void hub_background_render(canvas_t *canvas,const struct hub_background_scene *scene,uint32_t now);
/* True when the background itself needs frames (drifting layers). */
bool hub_background_animating(const struct ui_motion_policy *p);
/* Releases CPU pixels and retires their GPU copies (call before streaming). */
void hub_background_release(void);
/* Generation budget in texture rows per drawn frame (<=0: build at once).
 * The default spreads 576 rows over 24 frames. */
void hub_background_set_budget(int rows);
/* Advances (or, with rows<=0, completes) texture generation off the draw
 * path, e.g. during the splash. */
void hub_background_prepare(const struct ds_theme *t,int rows);
/* True while a texture build is in progress (caller should keep drawing). */
bool hub_background_pending(void);
/* Test/diagnostic: bytes currently held and regeneration count. */
unsigned hub_background_bytes(void);
unsigned hub_background_generations(void);
