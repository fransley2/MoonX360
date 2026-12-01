/* Host Hub dynamic background; see hub_background.h. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "hub_background.h"
#include "draw.h"

#define P(v) ((float)(v)*d->scale)
#define TWO_PI 6.2831853f

static uint32_t *contour,*glow;
static uint32_t texture_key,generation=0x48554200u,generations;
/* Theme crossfade: gradient colours ease from the previous palette. */
static uint32_t from_top,from_base,to_top,to_base,fade_started;static bool have_palette;

static uint32_t palette_key(const struct ds_theme *t)
{
    uint32_t h=2166136261u,v[4];int i;
    v[0]=t->accent;v[1]=t->text_secondary;v[2]=t->bg_base;v[3]=t->bg_top;
    for(i=0;i<4;i++)h=(h^v[i])*16777619u;
    return h?h:1u;
}

/* Build one bounded strip per draw. Two height rows suffice to estimate
 * where each contour crosses the pixels between rows. */
enum {TERMS=5,BUILD_IDLE=0,BUILD_LINES,BUILD_DONE};
static struct {
    uint32_t key,line,major;
    int stage,row;
    float sx[TERMS][HUB_BG_W+1],sy[TERMS][HUB_BG_H+1],height[2][HUB_BG_W+1];
} job;
static int rows_per_frame=24;
/* 0: contour textures; 1..3: shader styles (ui_backdrop). */
static int backdrop_style=0;
void ui_set_backdrop(int style)
{
    int next=style>=0 && style<=3?style:0;
    if(next!=backdrop_style && next>0)hub_background_release();
    backdrop_style=next;
}
int ui_get_backdrop(void){return backdrop_style;}
void hub_background_set_budget(int rows){rows_per_frame=rows;}

static void field_row(int y)
{
    float *out=job.height[y&1];
    const float w0=job.sy[0][y],w1=job.sy[1][y],w2=job.sy[2][y],w3=job.sy[3][y],w4=job.sy[4][y];
    for(int x=0;x<=HUB_BG_W;x++)
        out[x]=w0*job.sx[0][x]+w1*job.sx[1][x]+w2*job.sx[2][x]+w3*job.sx[3][x]+w4*job.sx[4][x];
}
static void job_start(const struct ds_theme *t,uint32_t key)
{
    static const float fx[TERMS]={1.0f,2.0f,3.0f,1.0f,5.0f},fy[TERMS]={1.0f,1.0f,2.0f,3.0f,2.0f};
    static const float px[TERMS]={0.3f,1.9f,0.7f,2.6f,1.1f},py[TERMS]={1.2f,0.4f,2.2f,0.9f,2.8f};
    static const float amp[TERMS]={1.0f,0.55f,0.35f,0.28f,0.16f};
    for(int i=0;i<TERMS;i++){
        const float dx=TWO_PI*fx[i]/HUB_BG_W,dy=TWO_PI*fy[i]*0.5f/HUB_BG_H;
        for(int x=0;x<=HUB_BG_W;x++)job.sx[i][x]=sinf(px[i]+dx*x);
        for(int y=0;y<=HUB_BG_H;y++)job.sy[i][y]=sinf(py[i]+dy*y)*amp[i]*7.0f;
    }
    field_row(0);
    job.key=key;job.stage=BUILD_LINES;job.row=0;
    job.line=t->text_secondary&0x00FFFFFFu;job.major=t->accent&0x00FFFFFFu;
}
/* Advances the build by up to rows rows (<=0: finish the texture). */
static bool job_step(int rows)
{
    int stop=rows>0 && rows<HUB_BG_H-job.row?job.row+rows:HUB_BG_H;
    for(int y=job.row;y<stop;y++){
        field_row(y+1);
        const float *row=job.height[y&1],*next=job.height[(y+1)&1];
        const float fade=1.0f-0.45f*(float)y/HUB_BG_H;
        uint32_t *out=contour+y*HUB_BG_W;
        for(int x=0;x<HUB_BG_W;x++){
            float v=row[x],gx=row[x+1]-v,gy=next[x]-v;
            int level=(int)(v+16.5f)-16; /* field is in [-16, 16] */
            bool major=(level%4)==0;
            float delta=v-level,dist2=delta*delta;
            float width=major?2.0f:1.65f;
            float limit=width*width*(gx*gx+gy*gy)+1e-8f;
            float coverage=dist2<limit?1.0f-dist2/limit:0.0f;
            float alpha=coverage*coverage*fade*(major?62.0f:36.0f);
            out[x]=((uint32_t)(alpha+0.5f)<<24)|(major?job.major:job.line);
        }
    }
    job.row=stop;
    if(stop==HUB_BG_H)job.stage=BUILD_DONE;
    return job.stage==BUILD_DONE;
}
static void build_glow(const struct ds_theme *t)
{
    int x,y;uint32_t rgb=t->accent&0x00FFFFFFu;
    for(y=0;y<HUB_GLOW;y++)for(x=0;x<HUB_GLOW;x++){
        float dx=((float)x+0.5f)/(HUB_GLOW*0.5f)-1.0f,dy=((float)y+0.5f)/(HUB_GLOW*0.5f)-1.0f;
        float r=sqrtf(dx*dx+dy*dy),a=r>=1.0f?0.0f:(1.0f-r);
        a=a*a*(3.0f-2.0f*a);a*=a;   /* smooth, soft-edged falloff */
        glow[y*HUB_GLOW+x]=((uint32_t)(a*255.0f+0.5f)<<24)|rgb;
    }
}
/* Returns true when textures for this palette are complete and drawable. */
static bool ensure_textures(const struct ds_theme *t)
{
    uint32_t key=palette_key(t);
    if(contour && glow && key==texture_key)return true;
    if(!contour)contour=(uint32_t*)malloc(sizeof(uint32_t)*HUB_BG_W*HUB_BG_H);
    if(!glow)glow=(uint32_t*)malloc(sizeof(uint32_t)*HUB_GLOW*HUB_GLOW);
    if(!contour || !glow){hub_background_release();return false;}
    if(job.stage==BUILD_IDLE || job.key!=key){
        if(texture_key){ui_draw_retire_image(contour);ui_draw_retire_image(glow);texture_key=0;}
        job_start(t,key);
    }
    if(!job_step(rows_per_frame))return false;
    job.stage=BUILD_IDLE;build_glow(t);
    texture_key=key;generation++;generations++;
    return true;
}
bool hub_background_pending(void){return job.stage!=BUILD_IDLE && job.stage!=BUILD_DONE;}
void hub_background_prepare(const struct ds_theme *t,int rows)
{
    if(backdrop_style>0)return;   /* shader styles need no CPU textures */
    int saved=rows_per_frame;rows_per_frame=rows;ensure_textures(t);rows_per_frame=saved;
}

void hub_background_release(void)
{
    job.stage=BUILD_IDLE;
    if(contour){ui_draw_retire_image(contour);free(contour);contour=NULL;}
    if(glow){ui_draw_retire_image(glow);free(glow);glow=NULL;}
    texture_key=0;
}
unsigned hub_background_bytes(void)
{
    return (contour?HUB_BG_W*HUB_BG_H*4u:0u)+(glow?HUB_GLOW*HUB_GLOW*4u:0u);
}
unsigned hub_background_generations(void){return generations;}
bool hub_background_animating(const struct ui_motion_policy *p){return p && p->motion && p->effects;}
void hub_background_attach(struct hub_view *v){v->background=hub_background_draw;v->user=NULL;}

static float drift(uint32_t now,uint32_t period_ms,float phase)
{
    return sinf(TWO_PI*(float)(now%period_ms)/(float)period_ms+phase);
}

void hub_background_draw(const struct ds_ctx *d,float glow_x,float glow_y,float glow_r,void *user)
{
    struct hub_background_scene scene={*d->theme,*d->frame,d->policy,d->scale,glow_x,glow_y,glow_r};
    (void)user;
    if(!ui_draw_background_begin(d->canvas,&scene,d->now))
        hub_background_render(d->canvas,&scene,d->now);
}

void hub_background_render(canvas_t *canvas,const struct hub_background_scene *d,uint32_t time)
{
    const struct ds_theme *t=&d->theme;
    float cw=(float)d->frame.canvas_w,ch=(float)d->frame.canvas_h;
    float glow_x=d->glow_x,glow_y=d->glow_y,glow_r=d->glow_r;
    uint32_t top=t->bg_top,base=t->bg_base;
    /* Gradient with a short crossfade when the theme changes. */
    if(!have_palette){from_top=to_top=top;from_base=to_base=base;have_palette=true;fade_started=time;}
    if(top!=to_top || base!=to_base){from_top=to_top;from_base=to_base;to_top=top;to_base=base;fade_started=time;}
    {float k=d->policy.motion?ui_ease_out_cubic(ui_anim_progress(time,fade_started,320u)):1.0f;
     top=ui_lerp_color(from_top,to_top,k);base=ui_lerp_color(from_base,to_base,k);}
    if(backdrop_style>0 && d->policy.effects) {
        /* Shader styles: continuous motion from the clock (no texture steps).
         * Seconds wrap hourly to keep float precision. */
        float seconds=d->policy.motion?(float)(time%3600000u)*0.001f:0.0f;
        ui_backdrop(canvas,0,0,P(cw)+1,P(ch)+1,backdrop_style,seconds,t->accent,t->text_secondary,top,base,
                    P(glow_x),P(glow_y),glow_r>0?P(glow_r*2.6f):0.0f,1.0f);
        return;
    }
    ui_gradient(canvas,0,0,(int)P(cw)+1,(int)P(ch)+1,top,base);
    if(!d->policy.effects || !ensure_textures(t))return;   /* gradient only until ready */
    {
        uint32_t now=d->policy.motion?time:0u;
        /* UV window with the canvas aspect, drifting inside the texture. */
        float sh=HUB_BG_H*0.86f,sw=sh*cw/ch;
        float mx=((float)HUB_BG_W-sw)*0.5f,my=((float)HUB_BG_H-sh)*0.5f;
        if(sw>HUB_BG_W){sw=HUB_BG_W;sh=sw*ch/cw;mx=0;my=((float)HUB_BG_H-sh)*0.5f;}
        float sx=mx+mx*0.9f*drift(now,61000u,0.0f),sy=my+my*0.9f*drift(now,47000u,1.3f);
        ui_picture_region(canvas,contour,HUB_BG_W,HUB_BG_H,sx,sy,(int)sw,(int)sh,0,0,P(cw),P(ch),255,generation);
        /* Slow light sweep across the upper half. */
        {float lw=cw*1.1f,lh=ch*0.9f,lx=cw*0.5f+cw*0.30f*drift(now,37000u,0.6f)-lw*0.5f,ly=-lh*0.35f;
         ui_picture_region(canvas,glow,HUB_GLOW,HUB_GLOW,0,0,HUB_GLOW,HUB_GLOW,P(lx),P(ly),P(lw),P(lh),46,generation);}
        /* Accent illumination behind the selected host. */
        if(glow_r>0){float s=glow_r*2.0f*2.3f;
            ui_picture_region(canvas,glow,HUB_GLOW,HUB_GLOW,0,0,HUB_GLOW,HUB_GLOW,P(glow_x-s*0.5f),P(glow_y-s*0.5f),P(s),P(s),150,generation);}
    }
}
