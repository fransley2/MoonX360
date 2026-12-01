/*
 * What src/app.c needs from each build: libxenon (src/main.c) and the
 * Xbox 360 SDK build (xdk/src/main_xdk.cpp). Everything else (UI, GameStream
 * client, video/audio/input callbacks behind video.h/audio.h/input.h) has the
 * same interface on both.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "console_link.h"
#include "crt_output.h"

#ifdef __cplusplus
extern "C" {
#endif

uint32_t plat_now_ms(void);
/* Sleeps (or, with 0, just lets other threads run). */
void plat_sleep_ms(unsigned int ms);

typedef struct plat_thread plat_thread;
/* Runs fn(arg) concurrently with the caller; NULL if it couldn't start. */
plat_thread *plat_thread_start(void *(*fn)(void *), void *arg);
void plat_thread_join(plat_thread *t);
/* UI worker mailbox: acquire/release publication, not a video-path lock. */
int plat_atomic_load(volatile int *value);
void plat_atomic_store(volatile int *value,int next);

/* Decodes PNG/JPEG box art and scales it to tw x th, preferably on a core
 * that isn't running the UI. Returns ARGB pixels or NULL. */
uint32_t *plat_decode_art(const unsigned char *data, size_t len, int tw, int th);

/* The console's IP address for display, e.g. "192.168.1.99". */
const char *plat_console_ip(void);
#include "startup_trace.h" /* network state, milestones, cadence */
int plat_network_link(void); /* console's local link only, not the complete host path */
int plat_crt_output_status(void); /* 1 SD interlaced NTSC-class, -1 incompatible, 0 unknown */
struct crt_output_status;
void plat_crt_output_query(struct crt_output_status *out);
bool plat_crt_240p_enter(int width, int height);
bool plat_crt_240p_exit(void);
bool plat_crt_240p_active(void);

/* Adjusts loaded settings to what this build supports (e.g. renderer). */
void plat_fixup_config(struct config *cfg);

/* Whether the "Renderer" setting means anything on this build. */
bool plat_has_renderer_choice(void);

/* One line of debug output. The SDK build broadcasts it on the LAN (UDP port
 * 47555, see xdk/scripts/log_listener.py); libxenon drops it. */
void plat_log(const char *line);
/* Cold connection diagnostics: save the bounded RAM trace once, outside workers. */
void plat_connection_trace_flush(void);
/* Last shutdown phase, persisted only during teardown on the SDK build. */
void plat_shutdown_stage(const char *stage);
bool plat_has_diagnostics(void);
void plat_diagnostics_configure(bool enabled);
void plat_diagnostics_checkpoint(const char *phase);
void plat_diagnostics_flush(void);
#ifdef _XBOX
/* Cold, bounded copies of the last five completed diagnostic sessions. */
void plat_archive_session_reports(void);
#endif
/* A bounded textual snapshot for the in-app viewer. */
void plat_diagnostics_read(char *out, size_t capacity, bool previous);
/* Once the connecting UI is finished, release its GPU-only textures. */
void plat_release_menu_textures(void);

/* Decoder benchmark on a recorded stream (SDK build only). The run shows its
 * own progress and result screens. */
bool plat_benchmark_available(void);
void plat_run_benchmark(void);

/* Physical mode is owned by the console dashboard, not the stream resolution. */
void plat_display_info(char *out,size_t capacity);
int plat_display_refresh_x100(void);
int plat_resolve_ui_layout(int layout);
bool plat_power_available(void);
/* XGetLanguage() value (XC_LANGUAGE_*), or UI_XC_LANGUAGE_UNAVAILABLE.
 * Read-only and offline; called at startup and when Auto is selected. */
int plat_console_language(void);
bool plat_system_ui_active(void);
bool plat_power_action(bool restart);
bool plat_restart_available(void);
bool plat_restart_app(void);
/* Called only after the shared stream/session teardown has completed. */
void plat_exit_to_dashboard(void);

#ifdef _XBOX
/* 1 accepted, 0 cancelled, -1 unavailable (controller editor fallback). */
int plat_edit_profile_name(char *name,size_t capacity);
int plat_edit_text(char *text,size_t capacity,const char *title);
#endif

/* Runs the whole app (splash, identity, menus). Platform init must be done. */
void app_main(const struct config *startup_config);
#ifdef _XBOX
/* One-shot XDK launch data. Returns false for absent/invalid data. */
struct moonx_launch_data;
bool plat_direct_launch_read(struct moonx_launch_data *out);
void plat_direct_launch_stage(const char *stage);
/* Completes the brief visible intro on normal starts before opening the menus. */
void plat_finish_startup_splash(void);
/* Starts decoder preparation in the background (non-blocking). */
void plat_begin_video_prepare(void);
/* Blocks (with splash) until the decoder is ready. */
void plat_prepare_video(void);
#endif

#ifdef __cplusplus
}
#endif
