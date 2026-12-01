/* Host Hub model + renderer; see host_hub.h. Logical units throughout. */
#include <string.h>
#include "host_hub.h"
#include "draw.h"
#include "ui.h"
#include "actions.h"

#define P(v) ((float)(v)*d->scale)

int hub_key(const char *identity)
{
    uint32_t h=2166136261u;
    if(!identity || !identity[0])return 0;
    while(*identity)h=(h^(unsigned char)*identity++)*16777619u;
    h&=0x7FFFFFFFu;
    return (int)(h==HUB_PAIR_KEY?h-1:h);
}

void hub_init(struct host_hub *h)
{
    memset(h,0,sizeof(*h));
    ui_focus_init(&h->focus,UI_FOCUS_RAIL,1,false);
    ui_tween_snap(&h->glow,ui_visual_make(0,0,0,0,0));
}

float hub_card_diameter(const struct ui_frame *f){return f->large_text?136.0f:150.0f;}
float hub_carousel_y(const struct ui_frame *f){return (float)f->content.y+(float)f->content.h*0.50f;}
static float hub_center_x(const struct ui_frame *f){return (float)f->safe.x+(float)f->safe.w*0.5f;}
static float hub_spacing(const struct ui_frame *f){return hub_card_diameter(f)*(f->narrow?1.42f:1.58f);}

int hub_selected(const struct host_hub *h){return h->count?h->focus.selected:-1;}
int hub_selected_key(const struct host_hub *h){return h->count?h->keys[h->focus.selected]:-1;}

struct ui_visual hub_target(const struct host_hub *h,const struct ui_frame *f,int index)
{
    int off=index-h->focus.selected,dist=off<0?-off:off;
    float D=hub_card_diameter(f),x=(float)off*hub_spacing(f);
    float scale=dist==0?HUB_SELECTED_SCALE:dist==1?1.0f:HUB_FAR_SCALE;
    float opacity=dist==0?1.0f:dist==1?HUB_NEIGHBOR_OPACITY:dist==2?HUB_FAR_OPACITY:0.0f;
    /* Neighbours make room for the enlarged selection. */
    if(off)x+=(off>0?1.0f:-1.0f)*D*(HUB_SELECTED_SCALE-1.0f)*0.5f;
    return ui_visual_make(hub_center_x(f)+x,0,scale,opacity,0);
}

static void retarget(struct host_hub *h,const struct ui_frame *f,uint32_t now,const struct ui_motion_policy *p)
{
    int i;
    for(i=0;i<h->count;i++)ui_tween_to(&h->card[i],hub_target(h,f,i),now,HUB_MOVE_MS,UI_EASE_OUT_CUBIC,p);
    if(h->count){
        struct ui_visual g=hub_target(h,f,h->focus.selected);
        g.scale=hub_card_diameter(f)*HUB_SELECTED_SCALE*0.5f;g.opacity=1.0f;
        if(h->glow.to.scale==0)ui_tween_snap(&h->glow,g);
        else ui_tween_to(&h->glow,g,now,HUB_MOVE_MS,UI_EASE_OUT_CUBIC,p);
    }
}

void hub_sync(struct host_hub *h,const struct hub_card *cards,int count,const struct ui_frame *f,
              uint32_t now,const struct ui_motion_policy *p)
{
    struct ui_tween next[HUB_MAX_CARDS];int keys[HUB_MAX_CARDS],i,j;
    bool fresh[HUB_MAX_CARDS];
    if(count>HUB_MAX_CARDS)count=HUB_MAX_CARDS;
    if(count<0)count=0;
    for(i=0;i<count;i++){
        keys[i]=cards[i].key;fresh[i]=true;
        for(j=0;j<h->count;j++)if(h->keys[j]==keys[i]){next[i]=h->card[j];fresh[i]=false;break;}
    }
    memcpy(h->keys,keys,sizeof(int)*(size_t)count);
    h->count=count;
    ui_focus_set_count(&h->focus,count,h->keys);
    for(i=0;i<count;i++){
        if(fresh[i]){
            /* New card: appear in place (fade in), never fly in from elsewhere. */
            struct ui_visual t=hub_target(h,f,i),start=t;
            start.opacity=(h->seeded && p && p->motion)?0.0f:t.opacity;
            ui_tween_snap(&next[i],start);
        }
        h->card[i]=next[i];
    }
    h->seeded=true;
    retarget(h,f,now,p);
}

int hub_input(struct host_hub *h,struct hub_keys k,const struct ui_frame *f,uint32_t now,const struct ui_motion_policy *p)
{
    /* Activation keys win over movement in the same poll: a press is one intent. */
    unsigned acts=ui_hub_actions(h->count,h->count && h->keys[h->focus.selected]==HUB_PAIR_KEY);
    if(k.a)return (acts&UI_ACT_PLAY)?HUB_ACTIVATE:HUB_NONE;
    if(k.x)return (acts&UI_ACT_OPTIONS)?HUB_OPTIONS:HUB_NONE;
    if(k.y)return HUB_REFRESH;
    if(k.b)return HUB_BACK;
    if(k.dx && ui_focus_move(&h->focus,k.dx>0?1:-1,0,h->keys)){retarget(h,f,now,p);return HUB_MOVED;}
    return HUB_NONE;
}

bool hub_tick(struct host_hub *h,uint32_t now,const struct ui_motion_policy *p)
{
    bool moving=false;int i;
    for(i=0;i<h->count;i++)if(ui_tween_tick(&h->card[i],now,p))moving=true;
    if(ui_tween_tick(&h->glow,now,p))moving=true;
    return moving;
}
bool hub_animating(const struct host_hub *h)
{
    int i;
    for(i=0;i<h->count;i++)if(h->card[i].active)return true;
    return h->glow.active;
}

/* ------------------------------------------------------------ drawing */

static void draw_monitor(const struct ds_ctx *d,float cx,float cy,float D,uint32_t color)
{
    float w=D*0.42f,hh=D*0.27f,x=cx-w*0.5f,y=cy-hh*0.62f,t=D*0.028f;
    ui_outline(d->canvas,P(x),P(y),P(w),P(hh),P(D*0.03f),P(t<2?2:t),color);
    ui_line(d->canvas,P(cx),P(y+hh),P(cx),P(y+hh+D*0.08f),P(t<2?2:t),color);
    ui_line(d->canvas,P(cx-D*0.10f),P(y+hh+D*0.09f),P(cx+D*0.10f),P(y+hh+D*0.09f),P(t<2?2:t),color);
}
static void draw_plus(const struct ds_ctx *d,float cx,float cy,float D,uint32_t color)
{
    float a=D*0.15f,t=D*0.03f;
    ui_line(d->canvas,P(cx-a),P(cy),P(cx+a),P(cy),P(t),color);
    ui_line(d->canvas,P(cx),P(cy-a),P(cx),P(cy+a),P(t),color);
}

static float edge_fade(const struct ui_frame *f,float x,float r)
{
    float left=(float)f->safe.x,right=(float)(f->safe.x+f->safe.w),k=1.0f;
    if(x-r<left)k=1.0f-(left-(x-r))/(2.0f*r);
    if(x+r>right)k=1.0f-((x+r)-right)/(2.0f*r);
    return k<0?0:k>1?1:k;
}

static const char *activate_label(const struct hub_card *c)
{
    if(!c)return "Select";
    if(c->kind==HUB_CARD_PAIR)return "Pair new PC";
    if(c->status==DS_STATUS_PAIRING)return "Pair";
    if(c->status==DS_STATUS_OFFLINE || c->status==DS_STATUS_SLEEPING)return "Wake / Connect";
    return "Connect";
}

static void draw_top_bar(const struct ds_ctx *d,const struct hub_view *v)
{
    static const char *const tabs[HUB_TAB_COUNT]={"PCs","Library","Settings"};
    struct ds_shell_status st;
    st.network_state=v->network_state;st.status_text=v->network_text;st.clock=v->clock;
    st.brand=v->brand;st.brand_size=v->brand_size;st.brand_generation=v->brand_generation;
    ds_shell_brand_status(d,&st);
    ds_tab_strip(d,tabs,HUB_TAB_COUNT,HUB_TAB_HOSTS,-1);
}

static void draw_card(const struct ds_ctx *d,const struct hub_card *c,const struct ui_visual *v,bool selected,float cy,float D)
{
    const struct ds_theme *t=d->theme;
    float r=D*0.5f*v->scale,op=v->opacity;
    uint32_t fill=selected?t->elevated:t->surface,ink=selected?t->text:t->text_secondary;
    if(op<=0.01f)return;
    if(selected && d->policy.effects)ui_shadow(d->canvas,P(v->x-r),P(cy-r),P(2*r),P(2*r),P(r),P(18),ui_color_opacity(ARGB(140,0,0,0),op));
    ui_circle(d->canvas,P(v->x),P(cy),P(r),ui_color_opacity(fill,op));
    ui_ring(d->canvas,P(v->x),P(cy),P(r),P(1.5f),ui_color_opacity(selected?t->border_strong:t->border,op));
    if(c->kind==HUB_CARD_PAIR)draw_plus(d,v->x,cy,D*v->scale,ui_color_opacity(selected?t->accent:ink,op));
    else {
        draw_monitor(d,v->x,cy,D*v->scale,ui_color_opacity(ink,op));
        /* Status dot on the rim (bottom-right). */
        ui_circle(d->canvas,P(v->x+r*0.68f),P(cy+r*0.68f),P(D*0.06f*v->scale+2),ui_color_opacity(t->bg_base,op));
        ui_circle(d->canvas,P(v->x+r*0.68f),P(cy+r*0.68f),P(D*0.06f*v->scale),ui_color_opacity(ds_status_color(t,c->status),op));
    }
    if(selected)ds_focus_ring_circle(d,v->x,cy,r+ds_space(2),op);
}

void hub_draw(const struct host_hub *h,const struct hub_view *v,const struct ds_ctx *d)
{
    const struct ui_frame *f=d->frame;const struct ds_theme *t=d->theme;
    float D=hub_card_diameter(f),cy=hub_carousel_y(f);
    int sel=hub_selected(h),i,pass;
    const struct hub_card *selected=sel>=0 && sel<v->count?v->cards+sel:NULL;
    /* Background */
    if(v->background)v->background(d,h->glow.now.x,cy,h->glow.now.scale,v->user);
    else {
        ui_gradient(d->canvas,0,0,(int)P(f->canvas_w)+1,(int)P(f->canvas_h)+1,t->bg_top,t->bg_base);
        if(selected)ds_glow(d,h->glow.now.x,cy,h->glow.now.scale*1.45f,0.55f);
    }
    draw_top_bar(d,v);
    /* Heading */
    {int title_y=f->content.y+ds_space(17),sub_y=title_y+ds_space(9);
     const char *sub=v->network_state==2?"Network unavailable. Saved computers stay listed.":
                     v->count<=1 && v->discovering?"Searching network...":
                     v->count<=1?"Pair a computer to start streaming.":"Choose a computer to start streaming.";
     ds_text_center(d,DS_T_DISPLAY,hub_center_x(f),title_y,f->safe.w,t->text,ui_translate("Ready to play?"));
     ds_text_center(d,DS_T_SUB,hub_center_x(f),sub_y,f->safe.w,t->text_secondary,ui_translate(sub));}
    /* Cards: far ones first, selection last (on top). Off-screen cards are skipped. */
    for(pass=3;pass>=0;pass--)for(i=0;i<h->count && i<v->count;i++){
        int dist=i-sel<0?sel-i:i-sel;
        struct ui_visual vis;float r;
        if(dist!=pass && !(pass==3 && dist>3))continue;
        vis=h->card[i].now;r=D*0.5f*vis.scale;
        if(vis.x+r<0 || vis.x-r>(float)f->canvas_w)continue;
        vis.opacity*=edge_fade(f,vis.x,r);
        draw_card(d,v->cards+i,&vis,i==sel,cy,D);
        if(dist<=1 && vis.opacity>0.05f){
            const struct hub_card *c=v->cards+i;
            float name_y=cy+D*0.5f*HUB_SELECTED_SCALE+ds_space(10);
            const char *name=c->kind==HUB_CARD_PAIR?ui_translate("Pair new PC"):c->name?c->name:"";
            int max_w=(int)(hub_spacing(f)-ds_space(4));
            ds_text_center(d,i==sel?DS_T_SECTION:DS_T_BODY,vis.x,(int)name_y,max_w,
                ui_color_opacity(i==sel?t->text:t->text_secondary,vis.opacity),name);
            if(i==sel){
                if(c->kind==HUB_CARD_HOST){
                    int bw=ds_status_badge_width(d,c->status);
                    ds_status_badge(d,c->status,(int)(vis.x-(float)bw*0.5f),(int)name_y+ds_space(9));
                    if(c->detail && c->detail[0])ds_text_center(d,DS_T_CAPTION,vis.x,(int)name_y+ds_space(17),max_w,t->text_muted,c->detail);
                } else ds_text_center(d,DS_T_CAPTION,vis.x,(int)name_y+ds_space(8),max_w,t->text_muted,ui_translate("Add by IP or pair a discovered PC"));
            }
        }
    }
    /* Position indicators (only when there is something to scroll). */
    if(h->count>2){
        float dot=ds_space(2),gap=ds_space(2)+2,w=0,x;
        /* Below the selected card's name, status badge and detail line (the
         * detail sits at name + 17 steps); the old +24 crossed the IP text. */
        int dy=(int)(cy+D*0.5f*HUB_SELECTED_SCALE+ds_space(10)+ds_space(23));
        for(i=0;i<h->count;i++)w+=(i==sel?dot*3:dot)+(i?gap:0);
        x=hub_center_x(f)-w*0.5f;
        for(i=0;i<h->count;i++){
            float dw=i==sel?dot*3:dot;
            ui_round(d->canvas,P(x),P(dy),P(dw),P(dot),P(dot*0.5f),i==sel?t->accent:WITH_ALPHA(t->text_muted,150));
            x+=dw+gap;
        }
    }
    /* Controller hints */
    /* Same availability mask as hub_input(); optional hints are listed in
     * drop order (last first) for narrow frames and long translations. */
    {const char *buttons[6],*labels[6];int n=0;
     unsigned acts=ui_hub_actions(h->count,selected && selected->kind==HUB_CARD_PAIR);
     if(acts&UI_ACT_PLAY){buttons[n]="A";labels[n++]=activate_label(selected);}
     if(acts&UI_ACT_OPTIONS){buttons[n]="X";labels[n++]="Options";}
     buttons[n]="Y";labels[n++]="Stream settings";
     if(acts&UI_ACT_PAGES){buttons[n]="RB";labels[n++]="Library";buttons[n]="LB";labels[n++]="Settings";}
     if(acts&UI_ACT_REFRESH){buttons[n]="Back";labels[n++]="Refresh";}
     ds_hint_bar(d,buttons,labels,n);}
}
