#pragma once
/* UI Core: adaptive screen frame (16:9 / 4:3 and other layouts) with a
 * CRT-aware safe area. All values are logical pixels on the 720-line canvas
 * whose width comes from ui_layout_geometry.h (1280 for 16:9, 960 for 4:3).
 *
 * Content, headers and footers must be placed inside ui_frame.safe; only
 * backgrounds may extend to the full canvas. */
#include <stdbool.h>
#include "design_system.h"
#include "theme.h"

struct ui_rect { int x,y,w,h; };
struct ui_frame {
    int canvas_w, canvas_h;
    bool narrow;            /* 4:3, 5:4, 1:1: fewer columns, larger text */
    bool large_text;
    struct ui_rect full, safe, content;
    int columns;            /* recommended card columns for grids/rails */
    int header_h, footer_h;
};

static inline struct ui_rect ui_rect_make(int x,int y,int w,int h){struct ui_rect r;r.x=x;r.y=y;r.w=w;r.h=h;return r;}
static inline struct ui_rect ui_rect_inset(struct ui_rect r,int dx,int dy)
{
    r.x+=dx;r.y+=dy;r.w-=2*dx;r.h-=2*dy;if(r.w<0)r.w=0;if(r.h<0)r.h=0;return r;
}

/* safe_percent: user UI safe area, 0..10 % per edge (config ui_safe_area).
 * crt: analog/CRT output; enforces at least the 5 % action-safe margin
 * because overscan hides the outer edge on most tubes. */
static inline struct ui_frame ui_frame_make(int canvas_w,int canvas_h,int safe_percent,bool crt)
{
    struct ui_frame f;
    int pct,mx,my;
    if(canvas_w<=0)canvas_w=1280;
    if(canvas_h<=0)canvas_h=720;
    pct=safe_percent<0?0:safe_percent>10?10:safe_percent;
    if(crt && pct<5)pct=5;
    f.canvas_w=canvas_w;f.canvas_h=canvas_h;
    f.narrow=(long long)canvas_w*9<(long long)canvas_h*14; /* below ~14:9 */
    f.large_text=f.narrow || crt;
    f.full=ui_rect_make(0,0,canvas_w,canvas_h);
    mx=canvas_w*pct/100;my=canvas_h*pct/100;
    /* Never closer to the edge than the design system's minimum gutter. */
    {int min_x=f.narrow?DS_SPACE_XL:DS_SAFE_X;if(mx<min_x)mx=min_x;}
    if(my<DS_SPACE_LG)my=DS_SPACE_LG;
    mx=ds_snap((float)mx);my=ds_snap((float)my);
    f.safe=ui_rect_make(mx,my,canvas_w-2*mx,canvas_h-2*my);
    f.header_h=f.large_text?ds_space(22):ds_space(20);
    f.footer_h=f.large_text?ds_space(16):ds_space(14);
    f.content=ui_rect_make(f.safe.x,f.safe.y+f.header_h,f.safe.w,f.safe.h-f.header_h-f.footer_h);
    if(f.content.h<0)f.content.h=0;
    f.columns=f.narrow?3:5;
    return f;
}

/* Width of one of `columns` equal cells with `gap` between them. */
static inline int ui_frame_cell_w(const struct ui_frame *f,int columns,int gap)
{
    if(columns<1)columns=1;
    return (f->content.w-gap*(columns-1))/columns;
}
/* Clamp a rectangle into the safe area (used for dialogs and toasts). */
static inline struct ui_rect ui_frame_clamp(const struct ui_frame *f,struct ui_rect r)
{
    const struct ui_rect *s=&f->safe;
    if(r.w>s->w)r.w=s->w;
    if(r.h>s->h)r.h=s->h;
    if(r.x<s->x)r.x=s->x;
    if(r.y<s->y)r.y=s->y;
    if(r.x+r.w>s->x+s->w)r.x=s->x+s->w-r.w;
    if(r.y+r.h>s->y+s->h)r.y=s->y+s->h-r.h;
    return r;
}
