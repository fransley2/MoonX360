#pragma once
/* UI Core: centralized focus management.
 *
 * One struct per focusable collection (list, grid, horizontal rail). It owns
 * the selection, keeps it valid when the collection grows or shrinks (hosts
 * appearing asynchronously must never steal or lose focus), remembers the
 * last focus per screen, and exposes an animated focus ring. Activation is
 * never implied by focus changes: only an explicit button press activates. */
#include <stdbool.h>
#include <stdint.h>
#include "navigation.h"
#include "motion.h"

enum ui_focus_shape { UI_FOCUS_LIST, UI_FOCUS_GRID, UI_FOCUS_RAIL };

struct ui_focus {
    int shape, count, columns, selected;
    bool wrap;
    int key;               /* stable identity of the selected item (e.g. host index hash); -1 none */
    struct ui_tween ring;  /* animated focus rectangle: x,y = origin, scale = width, opacity = height */
};

static inline void ui_focus_init(struct ui_focus *f,int shape,int columns,bool wrap)
{
    f->shape=shape;f->count=0;f->columns=columns>0?columns:1;f->selected=0;f->wrap=wrap;f->key=-1;
    ui_tween_snap(&f->ring,ui_visual_make(0,0,0,0,0));
}

/* Updates the item count. When keys[] is given, focus follows the item
 * whose key was selected (e.g. a cached host reordered by discovery). */
static inline void ui_focus_set_count(struct ui_focus *f,int count,const int *keys)
{
    int i;
    f->count=count<0?0:count;
    if(keys && f->key>=0)for(i=0;i<f->count;i++)if(keys[i]==f->key){f->selected=i;return;}
    if(f->selected>=f->count)f->selected=f->count?f->count-1:0;
    if(f->selected<0)f->selected=0;
    f->key=(keys && f->count)?keys[f->selected]:-1;
}

/* Applies a direction; returns true when the selection changed. */
static inline bool ui_focus_move(struct ui_focus *f,int dx,int dy,const int *keys)
{
    int before=f->selected,next=before;
    if(f->count<=0)return false;
    if(f->shape==UI_FOCUS_GRID) next=ui_grid_move(before,f->count,f->columns,dx,dy);
    else {
        int step=f->shape==UI_FOCUS_RAIL?dx:dy;
        if(!step)return false;
        next=before+(step>0?1:-1);
        if(next<0)next=f->wrap?f->count-1:0;
        if(next>=f->count)next=f->wrap?0:f->count-1;
    }
    f->selected=next;
    if(keys)f->key=keys[next];
    return next!=before;
}

/* Moves the focus ring toward a target rectangle (logical px). */
static inline void ui_focus_ring_to(struct ui_focus *f,float x,float y,float w,float h,uint32_t now,
                                    const struct ui_motion_policy *p)
{
    bool first=f->ring.to.scale==0 && f->ring.to.opacity==0;
    struct ui_visual v=ui_visual_make(x,y,w,h,0);
    if(first){ui_tween_snap(&f->ring,v);return;}  /* never animate in from (0,0) */
    ui_tween_to(&f->ring,v,now,UI_MOTION_FOCUS_MS,UI_EASE_OUT_CUBIC,p);
}
static inline void ui_focus_ring(const struct ui_focus *f,float *x,float *y,float *w,float *h)
{
    *x=f->ring.now.x;*y=f->ring.now.y;*w=f->ring.now.scale;*h=f->ring.now.opacity;
}

/* ---- Per-screen focus memory (returning to a screen restores focus) ---- */
#define UI_FOCUS_MEMORY 16
struct ui_focus_memory { int screen[UI_FOCUS_MEMORY], key[UI_FOCUS_MEMORY], index[UI_FOCUS_MEMORY], used; };
static inline void ui_focus_remember(struct ui_focus_memory *m,int screen,const struct ui_focus *f)
{
    int i,slot=-1;
    for(i=0;i<m->used;i++)if(m->screen[i]==screen){slot=i;break;}
    if(slot<0){slot=m->used<UI_FOCUS_MEMORY?m->used++:UI_FOCUS_MEMORY-1;}
    m->screen[slot]=screen;m->key[slot]=f->key;m->index[slot]=f->selected;
}
static inline void ui_focus_restore(const struct ui_focus_memory *m,int screen,struct ui_focus *f,const int *keys)
{
    int i;
    for(i=0;i<m->used;i++)if(m->screen[i]==screen){
        f->key=m->key[i];f->selected=m->index[i];ui_focus_set_count(f,f->count,keys);return;
    }
}
