/*
 * Internal interfaces of the Xbox 360 SDK build (xdk/src/*.cpp).
 */
#pragma once

#include <xtl.h>
#include <stdint.h>

/*
 * Hardware thread layout while streaming (three cores, two threads each):
 *   0  main, Moonlight dispatch/VideoDec; Balanced: Opus, XAudio2 and input
 *   1,2,4[,3] FFmpeg slice workers after patch_worker_map.py (3 or 4)
 *   5  video presentation (Render), VideoRecv (HIGHEST, off HW0/VideoDec),
 *      and low-latency InputSend; Legacy additionally puts audio/input here
 * Physical pairs are HW0/1, HW2/3, HW4/5 (SDK XSetThreadProcessor).
 * SDK CreateThread inherits the creator processor and starts at NORMAL.
 * VideoDec inherits the connection task's HW0; VideoRecv is pinned to HW5 at
 * HIGHEST by win_net.c so ~1500+ recvfrom/s never preempts VideoDec or worker 0.
 * AudioDec moves to xdk_aux_processor().
 * Legacy changes auxiliary placement only; both modes use the patched workers.
 * xdk_audit_thread records H/priority on actual console entry; do not guess H.
 */
#define HW_THREAD_RENDER 5
/* Normal-priority auxiliary tasks share HW0; render stays alone on HW5. */
int xdk_aux_processor(void);
void xdk_set_thread_layout(int balanced);
#define HW_THREAD_ART    2   /* box art decoding; only runs outside a stream */

/* UI coordinates stay logical. Runtime display/backbuffer sizes are separate;
 * GFX_* are compatibility aliases for the existing UI/fullscreen quad callers. */
#define UI_LOGICAL_WIDTH  1280
#define UI_LOGICAL_HEIGHT 720
#define GFX_WIDTH UI_LOGICAL_WIDTH
#define GFX_HEIGHT UI_LOGICAL_HEIGHT

/* Decoder set-up and the VMX self-test; once at startup, after the network
 * (the self-test reports to the debug log). */
void video_xdk_init(void);
bool video_xdk_is_streaming(void);

bool gfx_init(void);

/* Exclusive use of the D3D device from the calling thread (UI or video). */
D3DDevice *gfx_begin(void);
void gfx_end(void);
/* Before XLaunchNewImage: waits for all GPU work and keeps the device lock,
 * so no other thread submits GPU work while the title is replaced. */
void gfx_quiesce_for_launch(void);

/* Draws a textured rectangle (logical UI coordinates) with one of the pixel shaders.
 * The caller sets the textures: RGB uses sampler 0, YUV uses 0 (Y), 1 (U), 2 (V). */
enum gfx_shader { GFX_SHADER_RGB, GFX_SHADER_YUV_FAST, GFX_SHADER_YUV_QUALITY, GFX_SHADER_RGBA, GFX_SHADER_CRT_CLARITY, GFX_SHADER_YUV_SMOOTH, GFX_SHADER_YUV_SMOOTH_CRT, GFX_SHADER_YUV_BICUBIC, GFX_SHADER_YUV_POST_DEBLOCK, GFX_SHADER_YUV_SHARP_BILINEAR };
bool gfx_smoothing_available(bool crt);
bool gfx_bicubic_available(void);
bool gfx_post_deblock_available(void);
bool gfx_sharp_bilinear_available(void);
bool gfx_crt_240p_backbuffer_active(void);
bool gfx_set_crt_240p_backbuffer(bool enable);
uint64_t gfx_texture_allocation_bytes(D3DTexture *texture);
bool gfx_crt_clarity_available(void);
bool gfx_crt_shader_compiled(void);
bool gfx_display_known(void);
bool gfx_display_widescreen(void);
int gfx_resolved_ui_layout(int layout);
void gfx_ui_viewport(int cw,int ch,int ow,int oh,int *l,int *t,int *r,int *b);
#define GFX_SHADER_YUV GFX_SHADER_YUV_FAST
void gfx_draw_rect_uv(D3DDevice *dev, int shader, float x0, float y0, float x1, float y1,
                      float u0, float v0, float u1, float v1);
void gfx_draw_rect(D3DDevice *dev, int shader, float x0, float y0, float x1, float y1);
void gfx_draw_layout_rect(D3DDevice *dev,int shader,float x0,float y0,float x1,float y1);
int gfx_layout_width(void);
void gfx_set_stream_layout(int width,int height);
/* Straight-alpha HUD draw restores all blend states; white-mask conversion is local to HUDs. */
void gfx_draw_hud_rect(D3DDevice *dev,float x0,float y0,float x1,float y1);
void gfx_hud_pixels(uint32_t *pixels,int width,int height);

/* Copies to write-combined texture memory; false if locking/layout is invalid. */
bool gfx_upload(D3DTexture *tex, const void *src, int src_pitch, int row_bytes, int rows);
/* Optional small translucent telemetry texture. Caller owns gfx_begin/end. */
struct overlay_telemetry;
bool gfx_overlay_update(const struct overlay_telemetry *t);
bool gfx_overlay_deferred(void);
bool gfx_overlay_set(const char *text);
void gfx_overlay_draw(D3DDevice *d);
void gfx_mouse_draw(D3DDevice *d);
void gfx_stream_menu_draw(D3DDevice *d,unsigned decoded,unsigned shown,unsigned dropped,unsigned decode_us,bool detailed);
void gfx_stream_menu_submitted(DWORD fence);
void gfx_stream_menu_reset(D3DDevice *d);
struct sk_remote_session;
bool input_smart_keyboard_snapshot(struct sk_remote_session *out,unsigned *revision);
void gfx_overlay_mark_used(DWORD fence);
void gfx_overlay_clear(D3DDevice *d);
void gfx_release_ui_textures(void);
bool gfx_ui_draw(D3DDevice *d);
void gfx_ui_submitted(DWORD fence);
void gfx_ui_release(D3DDevice *d);
void gfx_system_ui_init(void);
bool gfx_system_ui_active(void);
/* Nonblocking Guide heartbeat; called by the stream's own render thread. */
void gfx_present_system_ui(void);
void gfx_wait_fence(D3DDevice *d,DWORD fence);
bool gfx_ui_ready(void);

/* CPU-cached texture operations never acquire the device from the decoder.
 * XDK LockRect/UnlockRect are valid off-owner on unbound, fenced resources. */
struct gfx_copy_cost { DWORD lock_us, copy_us; bool verify; unsigned mismatch_rows; };
uint64_t gfx_now_us(void);
void gfx_backbuffer_size(int *w, int *h);
void gfx_display_size(int *w, int *h);
float gfx_display_hz(void);
bool gfx_display_interlaced(void);
bool gfx_quality_available(void);
bool gfx_fence_pending(DWORD fence);
bool gfx_cached_upload(D3DTexture *texture, const BYTE *src, int src_pitch,
                       int width, int height, struct gfx_copy_cost *cost);
/* Only for textures whose immutable format/dimensions were checked at creation. */
bool gfx_cached_upload_prevalidated(D3DTexture *texture, const BYTE *src, int src_pitch,
                                    int width, int height, struct gfx_copy_cost *cost);
bool gfx_cached_selftest(D3DDevice *d);
bool cached_video_init(int width, int height);
bool cached_video_enable_history(void); /* cold: before producer/render start */
void cached_video_reset_smoothing_diagnostics(void); /* session boundary, including forced Legacy */
struct smoothing_diagnostics;
int cached_video_prepare_smoothing(int current,int strength,D3DTexture **previous,float *alpha);
void cached_video_smoothing_drawn(void);
void cached_video_presented(int current,bool shown);
void cached_video_invalidate_history(void);
void cached_video_smoothing_snapshot(struct smoothing_diagnostics *out);
int cached_video_publish(const BYTE *const planes[3], const int pitches[3], struct gfx_copy_cost *cost);
struct shared_video_frame;
int cached_video_publish_picture(const BYTE *const planes[3],const int pitches[3],struct gfx_copy_cost *cost,uint64_t picture,shared_video_frame *shared=NULL);
void cached_video_sync_shared(D3DDevice *device,int slot);
struct frame_pacing_record;
void cached_video_set_last_meta(const struct frame_pacing_record *meta);
bool cached_video_get_slot_meta(int slot, struct frame_pacing_record *out);
unsigned cached_video_prune_if_stale(int mode, uint64_t now_us, uint32_t max_age_us);
uint64_t cached_video_picture(int slot);
uint64_t cached_video_ready_time(int slot);
uint32_t cached_video_frame_serial(int slot);
bool cached_video_has_ready(void); /* Read-only; no D3D ownership or fence queries. */
int cached_video_take(D3DTexture **planes, unsigned *discarded);
void cached_video_submitted(int slot, DWORD fence);
void cached_video_cleanup(D3DDevice *d);
uint64_t cached_video_memory(void);
void cached_video_snapshot(unsigned *ready,unsigned *in_flight);
unsigned cached_video_prune_ready(void);

bool gfx_upload_timed(D3DTexture *tex,const void *src,int src_pitch,int row_bytes,int rows,struct gfx_copy_cost *cost);

extern "C" void xdk_audit_thread(const char *name);

bool gfx_launch_pending(void);
void gfx_launch_draw(D3DDevice *d,bool usable);

void gfx_launch_idle(D3DDevice *d);
