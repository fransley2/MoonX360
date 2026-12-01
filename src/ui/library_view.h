#pragma once
/* Game Library layouts on the UI Core (Phase 5B).
 *
 *   CINEMATIC: featured selection (large cover + title, status, profile)
 *              over a horizontal cover carousel centred on the selection.
 *   GRID:      adaptive cover grid; 16:9 and 4:3 use different columns.
 *   CLASSIC:   the legacy library renderer (not handled here).
 *
 * Pure model (navigation, visible window, scroll tween) + renderer. The
 * caller owns the app list, artwork and actions; focus never activates. */
#include <stdbool.h>
#include <stdint.h>
#include "components.h"

enum library_layout { LIBRARY_CLASSIC, LIBRARY_CINEMATIC, LIBRARY_GRID, LIBRARY_LAYOUT_COUNT };

struct library_item {
    const char *name;
    const uint32_t *art; int art_w, art_h; uint32_t generation;   /* art may be NULL */
    bool running, favorite;
    const char *detail;     /* e.g. per-app stream profile; may be NULL */
};

struct library_view {
    int layout;
    struct ui_tween scroll;  /* x = cinematic carousel offset, y = grid row offset (logical) */
    bool seeded;
};

void library_view_init(struct library_view *v,int layout);
/* Columns for the grid in this frame (16:9 wider, 4:3 denser but larger text). */
int library_grid_columns(const struct ui_frame *f);
/* Applies one direction; returns the new selection (clamped, no wrap). */
int library_navigate(int layout,int selected,int count,int columns,int dx,int dy);
/* Items worth loading art for, [first,end) (visible + one row/item margin). */
void library_visible_range(const struct library_view *v,const struct ui_frame *f,int count,int selected,int *first,int *end);
/* Retargets the scroll for the selection; snaps on first use or reduced motion. */
void library_view_focus(struct library_view *v,const struct ui_frame *f,int count,int selected,uint32_t now,const struct ui_motion_policy *p);
bool library_view_tick(struct library_view *v,uint32_t now,const struct ui_motion_policy *p);

void library_view_draw(const struct library_view *v,const struct ds_ctx *d,const struct library_item *items,int count,
                       int selected,const char *title);
