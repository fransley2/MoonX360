#pragma once
/* UI Core: reusable components drawn through the retained draw recorder
 * (draw.h), so the GPU path batches them with every other menu command and
 * the software path renders them identically. No allocation, no textures:
 * glyphs use the shared glyph atlas, buttons the shared button atlas.
 *
 * All coordinates are LOGICAL units (720-line design space); ds_ctx.scale
 * converts them to canvas pixels, exactly like ui.c's S()/SI(). */
#include <stdbool.h>
#include <stdint.h>
#include "canvas.h"
#include "theme.h"
#include "motion.h"
#include "frame.h"

/* Host / service connection state shown by ds_status_badge. */
enum ds_status { DS_STATUS_ONLINE, DS_STATUS_OFFLINE, DS_STATUS_SLEEPING, DS_STATUS_CONNECTING,
                 DS_STATUS_PAIRING, DS_STATUS_NO_NETWORK, DS_STATUS_COUNT };

struct ds_ctx {
    canvas_t *canvas;
    const struct ds_theme *theme;
    const struct ui_frame *frame;
    struct ui_motion_policy policy;
    uint32_t now;
    float scale;            /* logical -> canvas pixels */
};

/* Context from the global UI state (theme, motion and effects preferences). */
struct ds_ctx ds_ctx_make(canvas_t *canvas,const struct ds_theme *theme,const struct ui_frame *frame,uint32_t now);
struct ds_ctx ds_ctx_make_scaled(canvas_t *canvas,const struct ds_theme *theme,const struct ui_frame *frame,uint32_t now,float scale);

const char *ds_status_label(int status);
uint32_t ds_status_color(const struct ds_theme *t,int status);

/* Text in a typography role; truncates with "..." when max_w > 0. Returns logical width drawn. */
int ds_text(const struct ds_ctx *d,int role,int x,int baseline,int max_w,const char *text);
int ds_text_colored(const struct ds_ctx *d,int role,int x,int baseline,int max_w,uint32_t color,const char *text);
int ds_text_width(const struct ds_ctx *d,int role,const char *text);
/* Centred / right-aligned variants. */
void ds_text_center(const struct ds_ctx *d,int role,float cx,int baseline,int max_w,uint32_t color,const char *text);
void ds_text_right(const struct ds_ctx *d,int role,int right,int baseline,uint32_t color,const char *text);

/* Rounded surface (card/panel), with optional elevation shadow. */
void ds_surface(const struct ds_ctx *d,struct ui_rect r,bool elevated);
/* Card that honours a tween visual (scale around its centre, opacity). */
void ds_card(const struct ds_ctx *d,struct ui_rect r,const struct ui_visual *v,bool focused);
/* Focus ring around a rectangle (logical px). */
void ds_focus_ring(const struct ds_ctx *d,float x,float y,float w,float h);
/* Circular focus ring (centre, radius). */
void ds_focus_ring_circle(const struct ds_ctx *d,float cx,float cy,float radius,float opacity);
/* Soft radial glow (layered translucent discs, no blur pass). Skipped with reduced effects. */
void ds_glow(const struct ds_ctx *d,float cx,float cy,float radius,float intensity);
/* Pill badge with status dot; "connecting" pulses unless motion is reduced. Returns logical width. */
int ds_status_badge(const struct ds_ctx *d,int status,int x,int baseline);
int ds_status_badge_width(const struct ds_ctx *d,int status);
/* Controller key glyph(s). Understands atlas names ("A", "LB", "Left / Right")
 * and composites ("LB/RB", "LT / RT", "X Y", "Back + L3"); a name without an
 * atlas glyph becomes a labelled pill. draw=false only measures, so layout
 * and drawing always agree. Returns logical width. */
int ds_button_glyph(const struct ds_ctx *d,const char *button,int x,int baseline,bool draw);
/* Controller hint: key glyph(s) + localized label. Returns logical width. */
int ds_button_hint(const struct ds_ctx *d,const char *button,const char *label,int x,int baseline);
int ds_button_hint_width(const struct ds_ctx *d,const char *button,const char *label);
/* ---- App shell (shared by Host Hub and every themed screen) ---- */
struct ds_shell_status {
    int network_state;          /* 0 initializing, 1 connected, 2 disconnected */
    const char *status_text;    /* IP, host state or other short status */
    const char *clock;          /* "HH:MM" or NULL */
    const uint32_t *brand; int brand_size; uint32_t brand_generation;
};
/* Brand (left) + status dot/text and clock (right) on the shell's top row. */
void ds_shell_brand_status(const struct ds_ctx *d,const struct ds_shell_status *s);
/* Centred text tab strip; underline follows focus when present, otherwise the active tab. */
void ds_tab_strip(const struct ds_ctx *d,const char *const *tabs,int count,int active,int focus);
/* Baseline of the shell's top row (logical units). */
int ds_shell_baseline(const struct ds_ctx *d);

/* ---- Footer hints ----
 * Confirm / back / cancel hints are essential: they are never dropped and
 * shrink last. Optional hints are dropped from the end when the localized row
 * does not fit (4:3, long translations). */
#define DS_HINT_MAX 10
bool ds_hint_essential(const char *button,const char *label);
/* Pure layout. widths[] are complete hint widths (glyph + gap + label). Marks
 * keep[], writes the gap used (gap_min..gap) and returns the row width. A
 * result above avail means even the essential hints overflow: the caller
 * shortens their labels. */
int ds_hint_fit(const int *widths,const bool *essential,int count,int avail,int gap,int gap_min,bool *keep,int *gap_out);
/* Footer row of hints inside ui_frame.safe. aux (may be NULL) is right-aligned
 * auxiliary text (position, count, status) with reserved space. */
void ds_hint_bar_aux(const struct ds_ctx *d,const char *const *buttons,const char *const *labels,int count,const char *aux);
void ds_hint_bar(const struct ds_ctx *d,const char *const *buttons,const char *const *labels,int count);
