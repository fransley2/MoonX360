#pragma once
/* UI Core: frame-rate independent motion on top of anim.h.
 *
 * Every animation is a function of elapsed real time (ms), never of the
 * number of frames drawn, so 30/60 Hz or a dropped frame changes smoothness
 * but never duration or end state. Reduced motion snaps to the end value;
 * reduced effects is a separate flag that components use to skip glow,
 * dynamic backgrounds and other purely decorative work. */
#include <stdbool.h>
#include <stdint.h>
#include <math.h>
#include "anim.h"

/* ---- Motion tokens (UI Next) ---- */
#define UI_MOTION_FOCUS_MS   180u
#define UI_MOTION_FAST_MS    120u
#define UI_MOTION_SLOW_MS    320u
#define UI_FOCUS_SCALE       1.20f
#define UI_UNFOCUS_OPACITY   0.70f

struct ui_motion_policy { bool motion; bool effects; };
static inline struct ui_motion_policy ui_motion_policy_make(bool motion_enabled,bool effects_enabled)
{
    struct ui_motion_policy p;p.motion=motion_enabled;p.effects=effects_enabled;return p;
}

/* ---- Easings (t in [0,1]) ---- */
enum ui_ease { UI_EASE_LINEAR, UI_EASE_OUT_CUBIC, UI_EASE_OUT_QUAD, UI_EASE_IN_OUT_CUBIC, UI_EASE_OUT_BACK };
static inline float ui_ease_in_out_cubic(float t)
{
    t=ui_anim_clamp01(t);
    if(t<0.5f)return 4.0f*t*t*t;
    {float f=-2.0f*t+2.0f;return 1.0f-f*f*f*0.5f;}
}
/* Gentle overshoot (~4%) for focus "pop"; ends exactly at 1. */
static inline float ui_ease_out_back(float t)
{
    const float c1=1.10f,c3=c1+1.0f;float u;
    t=ui_anim_clamp01(t);u=t-1.0f;
    return 1.0f+c3*u*u*u+c1*u*u;
}
static inline float ui_ease(int kind,float t)
{
    switch(kind){
    case UI_EASE_LINEAR:return ui_anim_clamp01(t);
    case UI_EASE_OUT_QUAD:return ui_ease_out_quad(t);
    case UI_EASE_IN_OUT_CUBIC:return ui_ease_in_out_cubic(t);
    case UI_EASE_OUT_BACK:return ui_ease_out_back(t);
    default:return ui_ease_out_cubic(t);
    }
}

/* ---- Interpolation ---- */
static inline uint32_t ui_lerp_color(uint32_t a,uint32_t b,float t)
{
    uint32_t out=0;int shift;t=ui_anim_clamp01(t);
    for(shift=0;shift<32;shift+=8){
        float ca=(float)((a>>shift)&255u),cb=(float)((b>>shift)&255u);
        out|=((uint32_t)(ca+(cb-ca)*t+0.5f)&255u)<<shift;
    }
    return out;
}
static inline uint32_t ui_color_opacity(uint32_t c,float opacity)
{
    float a=(float)(c>>24)*ui_anim_clamp01(opacity);
    return (c&0x00FFFFFFu)|((uint32_t)(a+0.5f)<<24);
}

/* Exponential approach by half-life: identical curve at any frame rate,
 * for values whose target keeps moving (scroll follow, parallax). */
static inline float ui_approach(float current,float target,uint32_t dt_ms,uint32_t half_life_ms,bool motion)
{
    float k,d;
    if(!motion || !half_life_ms)return target;
    if(dt_ms>250u)dt_ms=250u; /* a stall must not teleport, nor overshoot */
    /* remaining fraction 0.5^(dt/h): composing two 8 ms steps equals one 16 ms step */
    k=expf(-0.69314718f*(float)dt_ms/(float)half_life_ms);
    d=target-current;
    if(d<0.25f && d>-0.25f)return target;
    return target-d*k;
}

/* ---- Visual tween: position, scale, opacity and color in one record ---- */
struct ui_visual { float x,y,scale,opacity; uint32_t color; };
struct ui_tween {
    struct ui_visual from,to,now;
    uint32_t started,duration_ms;
    int ease;
    bool active;
};
static inline struct ui_visual ui_visual_make(float x,float y,float scale,float opacity,uint32_t color)
{
    struct ui_visual v;v.x=x;v.y=y;v.scale=scale;v.opacity=opacity;v.color=color;return v;
}
static inline void ui_tween_snap(struct ui_tween *t,struct ui_visual v)
{
    t->from=t->to=t->now=v;t->started=0;t->duration_ms=0;t->ease=UI_EASE_OUT_CUBIC;t->active=false;
}
static inline bool ui_visual_equal(const struct ui_visual *a,const struct ui_visual *b)
{
    return a->x==b->x && a->y==b->y && a->scale==b->scale && a->opacity==b->opacity && a->color==b->color;
}
/* Retargets from the current (possibly mid-flight) state: no jumps. */
static inline void ui_tween_to(struct ui_tween *t,struct ui_visual target,uint32_t now,uint32_t duration_ms,int ease,
                               const struct ui_motion_policy *p)
{
    if(ui_visual_equal(&t->to,&target) && (t->active || ui_visual_equal(&t->now,&target)))return;
    t->from=t->now;t->to=target;t->started=now;t->duration_ms=duration_ms;t->ease=ease;
    t->active=p && p->motion && duration_ms>0 && !ui_visual_equal(&t->from,&target);
    if(!t->active)t->now=target;
}
/* Returns true while the value changed this tick (caller should redraw). */
static inline bool ui_tween_tick(struct ui_tween *t,uint32_t now,const struct ui_motion_policy *p)
{
    float k,e;
    if(!t->active)return false;
    if(!p || !p->motion){t->now=t->to;t->active=false;return true;}
    k=ui_anim_progress(now,t->started,t->duration_ms);e=ui_ease(t->ease,k);
    t->now.x=ui_anim_lerp(t->from.x,t->to.x,e);
    t->now.y=ui_anim_lerp(t->from.y,t->to.y,e);
    t->now.scale=ui_anim_lerp(t->from.scale,t->to.scale,e);
    /* Opacity and color never overshoot, even with OUT_BACK. */
    t->now.opacity=ui_anim_lerp(t->from.opacity,t->to.opacity,ui_anim_clamp01(e));
    t->now.color=ui_lerp_color(t->from.color,t->to.color,e);
    if(k>=1.0f){t->now=t->to;t->active=false;}
    return true;
}
