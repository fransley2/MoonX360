/*
 * Logical 1280x720 screens: XDK records bounded GPU primitives and cached
 * glyphs/images; the host preview and allocation failure path use a canvas.
 * The platform presents each complete frame with ui_present().
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "canvas.h"
#include "navigation.h"

enum ui_icon {
    ICON_PLAY, ICON_LINK, ICON_UNLINK, ICON_MONITOR, ICON_GEAR, ICON_STOP, ICON_REFRESH,
    ICON_INFO, ICON_ERROR, ICON_CHECK
};

enum ui_host_state { HOST_UNKNOWN, HOST_CONNECTING, HOST_OFFLINE, HOST_UNPAIRED, HOST_PAIRED };

struct ui_host {
    const char *name;           /* host name, or NULL if unknown */
    const char *address;        /* IP address, or "" */
    int state;                  /* enum ui_host_state */
    const char *running_app;    /* NULL when nothing is running */
    const char *detail;         /* error text or server version, may be NULL */
};

struct ui_menu_item {
    const char *title;
    const char *subtitle;
    int icon;
    bool enabled;
};

struct ui_app {
    const char *name;
    const uint32_t *art;        /* ui_art_size() pixels, or NULL for a placeholder */
    bool running;
    bool favorite;
    uint32_t generation;        /* texture cache identity across recycled pointers */
    const char *detail;         /* optional (e.g. per-app stream profile); NULL = none */
};

struct ui_setting {
    const char *label;
    const char *value;
    const char *help;
};

struct ui_stat {
    const char *label;
    char value[64];
};

bool ui_init(int width, int height);
bool ui_init_layout(int width, int height, int layout);
#ifdef _XBOX
void ui_configure_layout(int layout,int source_w,int source_h);
#endif
canvas_t *ui_canvas(void);
/* Size that box art should be scaled to before passing it to ui_draw_apps. */
void ui_art_size(int *w, int *h);
/* Columns in the app grid, for d-pad navigation. */
int ui_apps_columns(void);
int ui_apps_rows(void);

void ui_draw_splash(const char *status, uint32_t t_ms);
void ui_draw_startup_splash(const char *status, uint32_t t_ms);
void ui_splash_restart(void);
/* ms since the splash first appeared (0 if never shown); one continuous clock from boot */
uint32_t ui_splash_elapsed(uint32_t now);
void ui_draw_splash_exit(float progress);
void ui_draw_main(const struct ui_host *host, const struct ui_menu_item *items, int n, int sel,
                  const char *console_ip, uint32_t t_ms);
void ui_draw_apps(const struct ui_host *host, const struct ui_app *apps, int n, int sel, uint32_t t_ms);
void ui_draw_settings(const struct ui_setting *rows, int n, int sel);
void ui_draw_settings_page(const char *title, const struct ui_setting *rows, int n, int sel);
void ui_draw_settings_options(const char *title,const struct ui_setting *rows,const int *kinds,int n,int sel);
/* Explicit tab/category ancestry for settings and all nested dialogs. -1 clears. */
void ui_set_settings_context(int page,int category);
/* Fixed-size menu ancestry. Restore the returned token on every exit. */
int ui_location_enter(const char *title);
/* Host/game names never pass through the translation dictionary. */
int ui_location_enter_raw(const char *title);
void ui_location_restore(int token);
void ui_location_path(char *out,int capacity,const char *section,const char *leaf);
void ui_draw_ip_editor(const int octets[4], int sel);
void ui_draw_pair(const struct ui_host *host, const char *pin, uint32_t t_ms);
void ui_draw_busy(const char *title, const char *message, uint32_t t_ms);
void ui_draw_host_failure(const char *title,const char *reason);
void ui_draw_confirm(const char *title,const char *message,const char *confirm);
void ui_draw_switch_confirm(int selected);
void ui_draw_profiles(const struct ui_setting *rows,int n,int selected,int factory_count,int more_row);
void ui_draw_message(int icon, const char *title, const char *text);
void ui_draw_stats(const char *title, const struct ui_stat *stats, int n, const char *note);
void ui_draw_stream_stats(const char *title, const struct ui_stat *stats, int n, const char *note, bool retry);
void ui_set_exit_shortcut(int choice);
/* Release the optional static home-screen cache before allocating stream buffers. */
void ui_drop_main_cache(void);
void ui_library_art_window(int count,int selected,int *first,int *end);
void ui_draw_log(const char *title, const char *const *lines, int count, int first);

/* Platform: shows the canvas on screen (present_xenon.c / the PC preview). */
void ui_present(void);
/* Analog/CRT output: every screen frame keeps the 5 % action-safe margin. */
void ui_set_frame_crt(bool crt);

struct ui_dashboard {
    const char *profile, *connection;
    const struct ui_app *recent;
    int recent_count;
    const struct ui_app *resume; /* independent validated Continue target, or NULL */
    int resume_id;
    const struct ui_app *featured; /* running app or latest valid play history */
    int featured_id;
    const char *update_badge; /* compact Home badge when an update is available or ready */
};
void ui_draw_dashboard(const struct ui_host *host,const struct ui_menu_item *items,int n,int sel,
    const char *console_ip,const struct ui_dashboard *dashboard);
/* Prepared outside drawing; the previous image remains valid during fades. */
bool ui_home_prepare_cover(const char *host,const struct ui_app *app,uint32_t now);
void ui_home_cancel_prepare(void);
void ui_home_set_user_wallpaper(const uint32_t *pixels,int width,int height);
/* Preparation is CPU-only. The caller frees the result after publishing it on the UI thread. */
uint32_t *ui_home_prepare_user_wallpaper(const uint32_t *pixels,int width,int height);
void ui_home_apply_prepared_wallpaper(const uint32_t *prepared);
void ui_draw_library(const struct ui_host *host,const struct ui_app *apps,int n,int sel,const char *filter);
/* Library layout (enum library_layout: 0 Classic, 1 Cinematic, 2 Grid). */
void ui_set_library_layout(int layout);
int ui_get_library_layout(void);
/* Navigation step for the active library layout (no activation). */
int ui_library_navigate(int selected,int count,int dx,int dy);
void ui_draw_list(const char *title,const struct ui_setting *rows,int n,int sel);
void ui_draw_advisor(const struct ui_stat *rows,int n,const char *note,bool can_apply);

int ui_dashboard_move(int selected,int dx,int dy,int count);
void ui_set_page(int page);
/* Effective language (0..CONFIG_LANGUAGE_COUNT-1), never Auto: resolve the
 * saved preference with ui_language_resolve() first. */
void ui_set_language(int language);
const char *ui_catalog_lookup(int language,const char *english);
int ui_get_language(void);
const char *ui_translate(const char *english);
/* Home: four destinations, one contextual action, up to eight recents, four shortcuts. */
int ui_dashboard_move_tiles(int selected,int dx,int dy,int count,int recents);

void ui_draw_app_details(const struct ui_host*,const struct ui_app*,const char *profile,const char *coverage,int selected);
void ui_app_details_aurora(bool enabled,bool exists);
void ui_app_details_meta(const char *resolution,const char *last_played);
void ui_app_details_enter(const char *app_name,uint32_t now_ms);
bool ui_app_details_tick(uint32_t now_ms);
void ui_app_details_finish(void);
void ui_draw_performance(const char *grade,const char *mode,float shown,const char *decode,
    const char *latency,const char *cause,const char *note,bool can_apply);

void ui_draw_hosts(const struct ui_setting *rows,int n,int sel,int page,bool searching);
/* Host Hub (Home layout). theme: enum ds_theme_id. crt: enforce CRT action-safe margins. */
struct host_hub;struct hub_view;struct ui_frame;
void ui_hub_frame(struct ui_frame *out,bool crt);
void ui_draw_host_hub(const struct host_hub *hub,struct hub_view *view,int theme,bool crt,uint32_t now);

/* Global theme, changed only by the local UI outside a streaming session. */
void ui_set_appearance(int background,int accent);
/* App-wide theme (enum ds_theme_id). Classic = legacy look; others use the shell. */
void ui_set_theme(int theme);
void ui_draw_phone_input(const char *title, const char *url, const unsigned char *qr, int size, const char *status);
void ui_set_backdrop(int style); /* hub_background.c: 0 contours, 1 waves, 2 aurora, 3 mist */
/* Host Hub layout: PCs live on Home, so the shell shows PCs/Library/Settings. */
void ui_set_merged_hosts(bool merged);
int ui_get_theme(void);
/* Shell status line (network state 0/1/2, short text) and animation clock. */
void ui_set_shell_status(int network_state,const char *text,uint32_t now);
uint32_t ui_theme_accent(void);
void ui_set_motion(bool enabled);
bool ui_focus_tick(uint32_t now);

void ui_set_stream_hud(int menu_style,int mouse_hud);
int ui_stream_menu_style(void);
int ui_mouse_hud_mode(void);

void ui_launch_begin(const struct ui_app *app,uint32_t now,bool motion);
void ui_launch_pair_pin(const char *pin);
void ui_launch_session(const char *profile,int width,int height,int fps,int bitrate_kbps);
void ui_launch_crt_note(bool show); /* Prepared once in the existing loading atlas. */

void ui_launch_origin(float *x,float *y,float *w,float *h);
void ui_launch_text(uint32_t *pixels,int width,int height);

/* Tick only while Library owns the menu; returns whether its container moved. */
bool ui_library_tick(uint32_t now);

bool ui_home_tick(uint32_t now);

/* Non-blocking Xbox-style toast notification (top-right safe area). */
void ui_toast_show(int kind, const char *text, uint32_t now_ms, uint32_t duration_ms);
bool ui_toast_tick(uint32_t now_ms);
void ui_toast_clear(void);

/* Reusable safe-area clamped context menu anchored near the focused item. */
void ui_draw_context_menu(const char *title, const struct ui_setting *items, int count, int selected, float anchor_x, float anchor_y);

struct ui_hint { const char *button; const char *label; };
void ui_surface_begin(const char *section, const char *leaf);
void ui_surface_end(const struct ui_hint *hints, int count, const char *right);
void ui_surface_metrics(float *out_w, float *out_h, float *out_scale, uint32_t *out_accent, uint32_t *out_sel);

/* MoonX360 Smart Virtual Keyboard (16:9 & 4:3 CRT, Design System integrated). */
struct sk_state;
void ui_draw_smart_keyboard(const struct sk_state *sk);

/* Native App Updates screen (Settings -> General -> App Updates). */
struct ui_update_view {
    int state;              /* enum update_state */
    int channel;            /* 0 Stable, 1 Beta */
    bool auto_check;
    bool has_previous;
    bool rollback_pending;
    bool migration_mode;
    const char *installed_version;
    int installed_build;
    const char *available_version;
    int available_build;
    const char *status_text;
    const char *notes;
    uint64_t download_total;
    uint64_t download_done;
    uint32_t speed_bps;
    int progress_pct;
};
void ui_draw_app_updates(const struct ui_update_view *view, int sel, uint32_t now_ms);
