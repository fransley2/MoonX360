/* UI Core components; see components.h. Inputs are logical units. */
#include "components.h"
#include "draw.h"
#include "font.h"
#include "ui.h"
#include <string.h>

#define P(v) ((float)(v)*d->scale)
#define PI(v) ((int)((float)(v)*d->scale+0.5f))

struct ds_ctx ds_ctx_make_scaled(canvas_t *canvas,const struct ds_theme *theme,const struct ui_frame *frame,uint32_t now,float scale)
{
    struct ds_ctx d;
    d.canvas=canvas;d.theme=theme;d.frame=frame;d.now=now;d.scale=scale>0?scale:1.0f;
    d.policy=ui_motion_policy_make(ui_motion_enabled(),ui_effects_enabled());
    return d;
}
struct ds_ctx ds_ctx_make(canvas_t *canvas,const struct ds_theme *theme,const struct ui_frame *frame,uint32_t now)
{
    return ds_ctx_make_scaled(canvas,theme,frame,now,1.0f);
}

static const char *const status_labels[DS_STATUS_COUNT]={"Online","Offline","Sleeping","Connecting","Pairing required","Network unavailable"};

const char *ds_status_label(int status)
{
    return ui_translate(status_labels[status>=0 && status<DS_STATUS_COUNT?status:DS_STATUS_OFFLINE]);
}
uint32_t ds_status_color(const struct ds_theme *t,int status)
{
    switch(status){
    case DS_STATUS_ONLINE:return t->ok;
    case DS_STATUS_SLEEPING:case DS_STATUS_PAIRING:return t->warn;
    case DS_STATUS_CONNECTING:return t->accent;
    case DS_STATUS_NO_NETWORK:return t->error;
    default:return t->idle;
    }
}

static struct ds_type_style style_of(const struct ds_ctx *d,int role)
{
    return ds_type(role,d->frame?d->frame->large_text:false);
}
static int face_of(const struct ds_type_style *s){return s->bold?FONT_BOLD:FONT_REGULAR;}
int ds_text_width(const struct ds_ctx *d,int role,const char *text)
{
    struct ds_type_style s=style_of(d,role);
    return (int)((float)font_text_width(face_of(&s),P(s.px),text?text:"")/d->scale+0.5f);
}
int ds_text_colored(const struct ds_ctx *d,int role,int x,int baseline,int max_w,uint32_t color,const char *text)
{
    struct ds_type_style s=style_of(d,role);
    int end,start=PI(x);
    if(!text || !text[0])return 0;
    if(max_w>0)end=font_draw_fit(d->canvas,face_of(&s),P(s.px),start,PI(baseline),PI(max_w),color,text);
    else end=font_draw(d->canvas,face_of(&s),P(s.px),start,PI(baseline),color,text);
    return (int)((float)(end-start)/d->scale+0.5f);
}
int ds_text(const struct ds_ctx *d,int role,int x,int baseline,int max_w,const char *text)
{
    struct ds_type_style s=style_of(d,role);
    return ds_text_colored(d,role,x,baseline,max_w,ds_type_color(d->theme,&s),text);
}
void ds_text_center(const struct ds_ctx *d,int role,float cx,int baseline,int max_w,uint32_t color,const char *text)
{
    int w=ds_text_width(d,role,text);
    if(max_w>0 && w>max_w)w=max_w;
    ds_text_colored(d,role,(int)(cx-(float)w*0.5f),baseline,max_w,color,text);
}
void ds_text_right(const struct ds_ctx *d,int role,int right,int baseline,uint32_t color,const char *text)
{
    ds_text_colored(d,role,right-ds_text_width(d,role,text),baseline,0,color,text);
}

void ds_surface(const struct ds_ctx *d,struct ui_rect r,bool elevated)
{
    if(elevated && d->policy.effects)
        ui_shadow(d->canvas,P(r.x),P(r.y),P(r.w),P(r.h),P(DS_RADIUS_LG),P(12),ARGB(110,0,0,0));
    ui_round(d->canvas,P(r.x),P(r.y),P(r.w),P(r.h),P(DS_RADIUS_LG),elevated?d->theme->elevated:d->theme->surface);
}

void ds_card(const struct ds_ctx *d,struct ui_rect r,const struct ui_visual *v,bool focused)
{
    float scale=v?v->scale:1.0f,opacity=v?v->opacity:1.0f;
    float w=(float)r.w*scale,h=(float)r.h*scale;
    float x=(float)r.x+((float)r.w-w)*0.5f,y=(float)r.y+((float)r.h-h)*0.5f;
    uint32_t fill=focused?d->theme->elevated:d->theme->surface;
    if(opacity<=0.0f)return;
    if(focused && d->policy.effects)ui_shadow(d->canvas,P(x),P(y),P(w),P(h),P(DS_RADIUS_LG),P(14),ui_color_opacity(ARGB(130,0,0,0),opacity));
    ui_round(d->canvas,P(x),P(y),P(w),P(h),P(DS_RADIUS_LG),ui_color_opacity(fill,opacity));
    if(focused)ds_focus_ring(d,x,y,w,h);
}

void ds_focus_ring(const struct ds_ctx *d,float x,float y,float w,float h)
{
    const float pad=(float)DS_FOCUS_BORDER+1.0f,halo=pad+(float)DS_FOCUS_BORDER;
    if(w<=0 || h<=0)return;
    /* Dark halo outside the accent ring: the ring stays visible on light
     * covers and wallpapers, where an accent-on-art edge alone disappears. */
    ui_outline(d->canvas,P(x-halo),P(y-halo),P(w+2*halo),P(h+2*halo),P(DS_RADIUS_LG+halo),P(2),ARGB(170,0,0,0));
    ui_outline(d->canvas,P(x-pad),P(y-pad),P(w+2*pad),P(h+2*pad),P(DS_RADIUS_LG+pad),P(DS_FOCUS_BORDER),d->theme->focus);
}
void ds_focus_ring_circle(const struct ds_ctx *d,float cx,float cy,float radius,float opacity)
{
    if(radius<=0 || opacity<=0)return;
    ui_ring(d->canvas,P(cx),P(cy),P(radius),P(DS_FOCUS_BORDER),ui_color_opacity(d->theme->focus,opacity));
}

void ds_glow(const struct ds_ctx *d,float cx,float cy,float radius,float intensity)
{
    /* Five discs approximate a radial falloff; total alpha capped so stacking
     * never saturates. Five batched commands, no render-target pass. */
    static const float rings[5]={1.00f,0.80f,0.62f,0.46f,0.32f};
    int i;
    if(!d->policy.effects || radius<=0 || intensity<=0)return;
    if(intensity>1.0f)intensity=1.0f;
    for(i=0;i<5;i++){
        float a=(float)(d->theme->glow>>24)*intensity*(0.16f+0.06f*(float)i);
        ui_circle(d->canvas,P(cx),P(cy),P(radius*rings[i]),(d->theme->glow&0x00FFFFFFu)|((uint32_t)(a>255?255:a)<<24));
    }
}

static void badge_metrics(const struct ds_ctx *d,int status,int *w,int *h,int *dot)
{
    struct ds_type_style s=style_of(d,DS_T_BADGE);
    int pad=ds_space(2);
    *dot=(int)(s.px*0.55f);*h=(int)(s.px+ds_space(2));
    *w=pad+*dot+ds_space(2)+ds_text_width(d,DS_T_BADGE,ds_status_label(status))+pad;
}
int ds_status_badge_width(const struct ds_ctx *d,int status){int w,h,dot;badge_metrics(d,status,&w,&h,&dot);return w;}
int ds_status_badge(const struct ds_ctx *d,int status,int x,int baseline)
{
    struct ds_type_style s=style_of(d,DS_T_BADGE);
    int w,h,dot,pad=ds_space(2);
    int top=baseline-(int)s.px-ds_space(1);
    uint32_t color=ds_status_color(d->theme,status);
    float pulse=1.0f;
    badge_metrics(d,status,&w,&h,&dot);
    if(status==DS_STATUS_CONNECTING && d->policy.motion){
        /* 1.2 s triangle wave 0.45..1.0, time based. */
        uint32_t ph=d->now%1200u;float t=(float)(ph<600u?ph:1200u-ph)/600.0f;
        pulse=0.45f+0.55f*t;
    }
    ui_round(d->canvas,P(x),P(top),P(w),P(h),P((float)h*0.5f),DS_BG_PILL);
    ui_circle(d->canvas,P(x+pad+dot/2),P((float)top+(float)h*0.5f),P((float)dot*0.5f),ui_color_opacity(color,pulse));
    ds_text_colored(d,DS_T_BADGE,x+pad+dot+ds_space(2),baseline-ds_space(1)/2,0,d->theme->text,ds_status_label(status));
    return w;
}

/* One key: atlas glyph at its own aspect (shoulders are wider), else a pill. */
static int glyph_token(const struct ds_ctx *d,const char *token,int x,int baseline,bool draw)
{
    struct ds_type_style s=style_of(d,DS_T_CAPTION);
    int size=(int)(s.px*1.35f),aw=ui_button_atlas_width(token),top=baseline-size+(int)(s.px*0.2f);
    if(aw>0){
        int w=size*aw/32;
        if(draw)ui_button(d->canvas,token,PI(x),PI(top),PI(w),PI(size));
        return w;
    }
    {const char *name=ui_translate(token);
     int pad=ds_space(2),w=ds_text_width(d,DS_T_CAPTION,name)+2*pad;
     if(w<size)w=size;
     if(draw){
         ui_round(d->canvas,P(x),P(top+ds_space(1)),P(w),P(size-ds_space(2)),P(DS_RADIUS_MD),DS_BTN_SYSTEM);
         ds_text_colored(d,DS_T_CAPTION,x+(w-ds_text_width(d,DS_T_CAPTION,name))/2,baseline-ds_space(1)/2,0,d->theme->text,name);
     }
     return w;}
}
int ds_button_glyph(const struct ds_ctx *d,const char *button,int x,int baseline,bool draw)
{
    char buf[48],*p,*start;int w=0,n=0;bool plus=false;
    if(!button || !button[0])return 0;
    if(ui_button_atlas_width(button)>0 || strlen(button)>=sizeof(buf))return glyph_token(d,button,x,baseline,draw);
    memcpy(buf,button,strlen(button)+1);
    for(p=start=buf;;p++){
        bool end=!*p,sep=end || *p=='/' || *p=='+' || *p==' ';
        if(!sep)continue;
        if(*p=='+')plus=true;
        if(p>start){
            char saved=*p;*p=0;
            if(n){
                if(plus){int pw=ds_text_width(d,DS_T_CAPTION,"+");
                    w+=ds_space(1);
                    if(draw)ds_text_colored(d,DS_T_CAPTION,x+w,baseline,0,d->theme->text_secondary,"+");
                    w+=pw+ds_space(1);}
                else w+=ds_space(1);
            }
            w+=glyph_token(d,start,x+w,baseline,draw);n++;plus=false;
            *p=saved;
        }
        if(end)break;
        start=p+1;
    }
    return w;
}
int ds_button_hint_width(const struct ds_ctx *d,const char *button,const char *label)
{
    int g=ds_button_glyph(d,button,0,0,false);
    return g+(g?ds_space(2):0)+ds_text_width(d,DS_T_CAPTION,ui_translate(label));
}
static int hint_draw(const struct ds_ctx *d,const char *button,const char *label,int x,int baseline,int label_max)
{
    int w=ds_button_glyph(d,button,x,baseline,true);
    if(w)w+=ds_space(2);
    w+=ds_text_colored(d,DS_T_CAPTION,x+w,baseline,label_max,d->theme->text,ui_translate(label));
    return w;
}
int ds_button_hint(const struct ds_ctx *d,const char *button,const char *label,int x,int baseline)
{
    return hint_draw(d,button,label,x,baseline,0);
}

int ds_shell_baseline(const struct ds_ctx *d){return d->frame->safe.y+ds_space(8);}
void ds_shell_brand_status(const struct ds_ctx *d,const struct ds_shell_status *s)
{
    const struct ui_frame *f=d->frame;const struct ds_theme *t=d->theme;
    int top=f->safe.y,base=ds_shell_baseline(d),x=f->safe.x,right=f->safe.x+f->safe.w;
    if(s->brand && s->brand_size>0){
        ui_picture_region(d->canvas,s->brand,s->brand_size,s->brand_size,0,0,s->brand_size,s->brand_size,
            P(x),P(top+ds_space(1)),P(ds_space(10)),P(ds_space(10)),255,s->brand_generation);
        x+=ds_space(12);
    }
    ds_text_colored(d,DS_T_SECTION,x,base,0,t->text,"MoonX360");
    {int clock_w=s->clock?ds_text_width(d,DS_T_SUB,s->clock):0;
     const char *net=s->status_text?s->status_text:"";
     uint32_t dot=s->network_state==1?t->ok:s->network_state==0?t->warn:t->error;
     int max_w=f->narrow?f->safe.w/7:f->safe.w/4,net_w=ds_text_width(d,DS_T_CAPTION,net),nx;
     if(net_w>max_w)net_w=max_w;
     nx=right-clock_w-(clock_w?ds_space(6):0)-net_w;
     if(s->clock)ds_text_colored(d,DS_T_SUB,right-clock_w,base,0,t->text,s->clock);
     ds_text_colored(d,DS_T_CAPTION,nx,base,max_w,t->text_secondary,net);
     ui_circle(d->canvas,P(nx-ds_space(3)),P(base-ds_space(2)),P(ds_space(1)+1),dot);}
}
void ds_tab_strip(const struct ds_ctx *d,const char *const *tabs,int count,int active,int focus)
{
    const struct ui_frame *f=d->frame;const struct ds_theme *t=d->theme;
    int base=ds_shell_baseline(d),widths[8],gap=f->narrow?ds_space(5):ds_space(10),total=0,tx,i;
    if(count>8)count=8;
    int selected=focus>=0 && focus<count?focus:active;
    for(i=0;i<count;i++){widths[i]=ds_text_width(d,DS_T_SUB,ui_translate(tabs[i]));total+=widths[i]+(i?gap:0);}
    tx=(int)((float)f->safe.x+(float)f->safe.w*0.5f-(float)total*0.5f);
    for(i=0;i<count;i++){
        ds_text_colored(d,DS_T_SUB,tx,base,0,i==selected?t->text:t->text_secondary,ui_translate(tabs[i]));
        if(i==selected)ui_tab_indicator(d->canvas,count,P(tx),P(base+ds_space(2)),P(widths[i]),P(3),P(1.5f),t->accent);
        tx+=widths[i]+gap;
    }
}

bool ds_hint_essential(const char *button,const char *label)
{
    static const char *const verbs[]={"Back","Cancel","OK","Done","Confirm","Close","Select","Save"};
    unsigned i;
    if(button && (!strcmp(button,"A") || !strcmp(button,"B")))return true;
    if(label)for(i=0;i<sizeof(verbs)/sizeof(verbs[0]);i++)if(!strcmp(label,verbs[i]))return true;
    return false;
}

int ds_hint_fit(const int *widths,const bool *essential,int count,int avail,int gap,int gap_min,bool *keep,int *gap_out)
{
    int i;
    if(count<0)count=0;
    if(gap_min>gap)gap_min=gap;
    for(i=0;i<count;i++)keep[i]=true;
    for(;;){
        int total=0,kept=0,g;
        for(i=0;i<count;i++)if(keep[i]){total+=widths[i];kept++;}
        if(kept<=1){*gap_out=gap;return total;}
        if(total+gap*(kept-1)<=avail){*gap_out=gap;return total+gap*(kept-1);}
        if(total+gap_min*(kept-1)<=avail){
            g=(avail-total)/(kept-1);if(g>gap)g=gap;if(g<gap_min)g=gap_min;
            *gap_out=g;return total+g*(kept-1);
        }
        for(i=count-1;i>=0;i--)if(keep[i] && !essential[i]){keep[i]=false;break;}
        if(i<0){*gap_out=gap_min;return total+gap_min*(kept-1);}
    }
}

void ds_hint_bar_aux(const struct ds_ctx *d,const char *const *buttons,const char *const *labels,int count,const char *aux)
{
    const struct ui_rect *safe=&d->frame->safe;
    int widths[DS_HINT_MAX],glyphs[DS_HINT_MAX],label_max=0,gap,total,i,x,kept=0,glyph_sum=0;
    bool essential[DS_HINT_MAX],keep[DS_HINT_MAX];
    int baseline=safe->y+safe->h-ds_space(3),gap_wide=ds_space(6),gap_min=ds_space(3);
    int aux_w=0,avail=safe->w;
    if(count>DS_HINT_MAX)count=DS_HINT_MAX;
    if(aux && aux[0]){
        int cap=safe->w/(d->frame->narrow?3:4);
        aux_w=ds_text_width(d,DS_T_CAPTION,aux);if(aux_w>cap)aux_w=cap;
        avail-=aux_w+gap_wide;
        ds_text_colored(d,DS_T_CAPTION,safe->x+safe->w-aux_w,baseline,aux_w,d->theme->text_muted,aux);
    }
    for(i=0;i<count;i++){
        glyphs[i]=ds_button_glyph(d,buttons[i],0,0,false);
        widths[i]=ds_button_hint_width(d,buttons[i],labels[i]);
        essential[i]=ds_hint_essential(buttons[i],labels[i]);
    }
    total=ds_hint_fit(widths,essential,count,avail,gap_wide,gap_min,keep,&gap);
    if(total>avail){
        /* Only essential hints left and still too wide: shorten their labels evenly. */
        for(i=0;i<count;i++)if(keep[i]){kept++;glyph_sum+=glyphs[i]+(glyphs[i]?ds_space(2):0);}
        label_max=kept?(avail-glyph_sum-gap*(kept-1))/kept:0;
        if(label_max<ds_space(6))label_max=ds_space(6);
        total=avail;
    }
    /* Centred in the safe area, but never into the auxiliary column. */
    x=safe->x+(safe->w-total)/2;
    if(x+total>safe->x+avail)x=safe->x+avail-total;
    if(x<safe->x)x=safe->x;
    for(i=0;i<count;i++)if(keep[i]){
        x+=hint_draw(d,buttons[i],labels[i],x,baseline,label_max);
        x+=gap;
    }
}
void ds_hint_bar(const struct ds_ctx *d,const char *const *buttons,const char *const *labels,int count)
{
    ds_hint_bar_aux(d,buttons,labels,count,NULL);
}
