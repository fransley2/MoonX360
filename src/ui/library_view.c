/* Game Library layouts; see library_view.h. Logical units throughout. */
#include <stdio.h>
#include <string.h>
#include "library_view.h"
#include "draw.h"
#include "ui.h"

#define P(v) ((float)(v)*d->scale)
#define LIB_MOVE_MS 200u

/* ---- geometry ---- */
static float grid_gap(const struct ui_frame *f){return f->narrow?(float)ds_space(4):(float)ds_space(5);}
static float grid_label_h(const struct ui_frame *f){return (float)ds_space(f->large_text?13:11);}
static float grid_top(const struct ui_frame *f){return (float)f->content.y+(float)ds_space(12);}
/* Cover size comes from the height (two full rows always visible), columns
 * from the width: 16:9 gets more columns, 4:3 fewer but equally readable. */
static float grid_cell_h(const struct ui_frame *f)
{
    float avail=(float)(f->content.y+f->content.h)-grid_top(f);
    return (avail-2.0f*grid_label_h(f))/2.0f-2.0f;
}
static float grid_cell_w(const struct ui_frame *f){return grid_cell_h(f)/1.5f;}
int library_grid_columns(const struct ui_frame *f)
{
    int c=(int)(((float)f->content.w+grid_gap(f))/(grid_cell_w(f)+grid_gap(f)));
    return c<2?2:c>8?8:c;
}
static float grid_x0(const struct ui_frame *f)
{
    int c=library_grid_columns(f);
    float used=(float)c*grid_cell_w(f)+(float)(c-1)*grid_gap(f);
    return (float)f->content.x+((float)f->content.w-used)*0.5f;
}
static float grid_row_step(const struct ui_frame *f){return grid_cell_h(f)+grid_label_h(f);}
static int grid_visible_rows(const struct ui_frame *f)
{
    float avail=(float)(f->content.y+f->content.h)-grid_top(f);
    int r=(int)(avail/grid_row_step(f));return r<1?1:r;
}
/* Cinematic: carousel cover size and baseline. */
static float cine_cover_w(const struct ui_frame *f){return f->narrow?132.0f:150.0f;}
static float cine_cover_h(const struct ui_frame *f){return cine_cover_w(f)*1.5f;}
static float cine_step(const struct ui_frame *f){return cine_cover_w(f)+(float)ds_space(5);}
static float cine_row_y(const struct ui_frame *f){return (float)(f->content.y+f->content.h)-cine_cover_h(f)*1.12f-(float)ds_space(4);}

void library_view_init(struct library_view *v,int layout)
{
    memset(v,0,sizeof(*v));v->layout=layout;ui_tween_snap(&v->scroll,ui_visual_make(0,0,1,1,0));
}

int library_navigate(int layout,int selected,int count,int columns,int dx,int dy)
{
    int next=selected;
    if(count<=0)return 0;
    if(selected<0 || selected>=count)selected=0;
    if(layout==LIBRARY_GRID){
        if(columns<1)columns=1;
        next=ui_grid_move(selected,count,columns,dx,dy);
    } else {
        next=selected+dx+dy*5;      /* up/down pages through the carousel */
        if(next<0)next=0;
        if(next>=count)next=count-1;
    }
    return next;
}

static float grid_target_y(const struct ui_frame *f,int count,int selected)
{
    int cols=library_grid_columns(f),rows=(count+cols-1)/cols,vis=grid_visible_rows(f);
    int row=selected/cols,first=row-(vis-1)/2;
    if(first>rows-vis)first=rows-vis;
    if(first<0)first=0;
    return (float)first*grid_row_step(f);
}
static float cine_target_x(const struct ui_frame *f,int selected){return (float)selected*cine_step(f);}

void library_visible_range(const struct library_view *v,const struct ui_frame *f,int count,int selected,int *first,int *end)
{
    if(v->layout==LIBRARY_GRID){
        int cols=library_grid_columns(f),row=(int)(v->scroll.to.y/grid_row_step(f)+0.5f);
        *first=(row>0?row-1:0)*cols;
        *end=(row+grid_visible_rows(f)+1)*cols;
    } else {
        int half=(int)((float)f->canvas_w/cine_step(f)*0.5f)+1;
        *first=selected-half;*end=selected+half+1;
    }
    if(*first<0)*first=0;
    if(*end>count)*end=count;
    if(*first>*end)*first=*end;
}

void library_view_focus(struct library_view *v,const struct ui_frame *f,int count,int selected,uint32_t now,const struct ui_motion_policy *p)
{
    struct ui_visual t=v->scroll.to;
    if(v->layout==LIBRARY_GRID)t.y=grid_target_y(f,count,selected);
    else t.x=cine_target_x(f,selected);
    if(!v->seeded){ui_tween_snap(&v->scroll,t);v->seeded=true;return;}
    ui_tween_to(&v->scroll,t,now,LIB_MOVE_MS,UI_EASE_OUT_CUBIC,p);
}
bool library_view_tick(struct library_view *v,uint32_t now,const struct ui_motion_policy *p){return ui_tween_tick(&v->scroll,now,p);}

/* ---- drawing ---- */
static void cover(const struct ds_ctx *d,const struct library_item *it,float x,float y,float w,float h,float opacity,bool focused)
{
    const struct ds_theme *t=d->theme;
    if(opacity<=0.01f)return;
    if(focused && d->policy.effects)ui_shadow(d->canvas,P(x),P(y),P(w),P(h),P(DS_RADIUS_LG),P(16),ui_color_opacity(ARGB(150,0,0,0),opacity));
    if(it->art && it->art_w>0 && it->art_h>0)
        ui_picture_region(d->canvas,it->art,it->art_w,it->art_h,0,0,it->art_w,it->art_h,P(x),P(y),P(w),P(h),(unsigned)(opacity*255.0f),it->generation);
    else {
        /* Placeholder: themed surface, title initial, no fake artwork. */
        char initial[2]={it->name && it->name[0]?it->name[0]:'?',0};
        ui_round(d->canvas,P(x),P(y),P(w),P(h),P(DS_RADIUS_LG),ui_color_opacity(t->surface,opacity));
        ui_round(d->canvas,P(x),P(y),P(w),P(3),P(1.5f),ui_color_opacity(t->accent,opacity*0.8f));
        ds_text_center(d,DS_T_DISPLAY,x+w*0.5f,(int)(y+h*0.42f),(int)w,ui_color_opacity(t->text_muted,opacity),initial);
        ds_text_center(d,DS_T_CAPTION,x+w*0.5f,(int)(y+h*0.78f),(int)(w-ds_space(4)),ui_color_opacity(t->text_secondary,opacity),it->name?it->name:"");
    }
    if(it->running){int bw=ds_text_width(d,DS_T_BADGE,ui_translate("RUNNING"))+ds_space(4);
        ui_round(d->canvas,P(x+ds_space(2)),P(y+ds_space(2)),P(bw),P(ds_space(5)),P(ds_space(1)),ui_color_opacity(t->ok,opacity));
        ds_text_colored(d,DS_T_BADGE,(int)x+ds_space(4),(int)y+ds_space(6),0,ui_color_opacity(t->bg_base,opacity),ui_translate("RUNNING"));}
    if(it->favorite)ui_circle(d->canvas,P(x+w-ds_space(4)),P(y+ds_space(4)),P(ds_space(1)+2),ui_color_opacity(t->warn,opacity));
    if(focused)ds_focus_ring(d,x,y,w,h);
}

/* Title row. focused (grid only) is the selected game's full name: cover
 * labels are cut to the cell width, so the row repeats it in full, readable
 * from the couch, between the view title and the position counter. */
static void draw_title_row(const struct ds_ctx *d,const char *title,int selected,int count,const char *focused)
{
    const struct ui_frame *f=d->frame;char pos[24];
    int base=f->content.y+ds_space(7),right=f->content.x+f->content.w,title_w,pos_w=0,max_title=f->content.w*2/3;
    title_w=ds_text_width(d,DS_T_TITLE,title?title:"");
    if(focused && focused[0] && title_w>f->content.w/3)max_title=f->content.w/3;
    title_w=ds_text_colored(d,DS_T_TITLE,f->content.x,base,max_title,d->theme->text,title?title:"");
    if(count>0){snprintf(pos,sizeof(pos),"%d / %d",selected+1,count);pos_w=ds_text_width(d,DS_T_SUB,pos);
        ds_text_right(d,DS_T_SUB,right,base,d->theme->text_muted,pos);}
    if(focused && focused[0]){
        int gap=ds_space(6),x0=f->content.x+title_w+gap,x1=right-pos_w-(pos_w?gap:0),w=ds_text_width(d,DS_T_BODY,focused);
        if(x1-x0>ds_space(20)){
            if(w>x1-x0)w=x1-x0;
            ds_text_colored(d,DS_T_BODY,x1-w,base,w,d->theme->text,focused);
        }
    }
}

static void draw_grid(const struct library_view *v,const struct ds_ctx *d,const struct library_item *items,int count,int selected)
{
    const struct ui_frame *f=d->frame;
    int cols=library_grid_columns(f),first,end,i;
    float cw=grid_cell_w(f),ch=grid_cell_h(f),gap=grid_gap(f),top=grid_top(f),step=grid_row_step(f);
    float clip_top=(float)f->content.y+ds_space(9),clip_bottom=(float)(f->content.y+f->content.h);
    library_visible_range(v,f,count,selected,&first,&end);
    cv_clip(d->canvas,0,(int)P(clip_top),(int)P(f->canvas_w),(int)P(clip_bottom-clip_top));
    for(i=first;i<end;i++){
        float x=grid_x0(f)+(float)(i%cols)*(cw+gap),y=top+(float)(i/cols)*step-v->scroll.now.y;
        bool sel=i==selected;float grow=sel?1.06f:1.0f,w=cw*grow,h=ch*grow;
        if(y+ch<clip_top || y>clip_bottom)continue;
        cover(d,items+i,x-(w-cw)*0.5f,y-(h-ch)*0.5f,w,h,sel?1.0f:0.86f,sel);
        ds_text_center(d,sel?DS_T_BODY:DS_T_CAPTION,x+cw*0.5f,(int)(y+ch+ds_space(7)),(int)cw,
            sel?d->theme->text:d->theme->text_secondary,items[i].name?items[i].name:"");
    }
    cv_unclip(d->canvas);
}

static void draw_cinematic(const struct library_view *v,const struct ds_ctx *d,const struct library_item *items,int count,int selected)
{
    const struct ui_frame *f=d->frame;const struct ds_theme *t=d->theme;
    float cw=cine_cover_w(f),ch=cine_cover_h(f),step=cine_step(f),row=cine_row_y(f);
    float cx=(float)f->safe.x+(float)f->safe.w*0.5f;
    int first,end,i;
    /* Featured selection */
    if(selected>=0 && selected<count){
        const struct library_item *s=items+selected;
        float fh=row-(float)f->content.y-(float)ds_space(16),fw=fh/1.5f;
        float fx=(float)f->content.x,fy=(float)f->content.y+ds_space(12);
        float tx=fx+fw+(float)ds_space(8),tw=(float)(f->content.x+f->content.w)-tx;
        if(fh>ds_space(20)){
            cover(d,s,fx,fy,fw,fh,1.0f,false);
            ds_text_colored(d,DS_T_DISPLAY,(int)tx,(int)fy+ds_space(13),(int)tw,t->text,s->name?s->name:"");
            {int y=(int)fy+ds_space(21);
             if(s->running){ds_text_colored(d,DS_T_SUB,(int)tx,y,0,t->ok,ui_translate("Running on your PC"));y+=ds_space(7);}
             if(s->detail){ds_text_colored(d,DS_T_SUB,(int)tx,y,(int)tw,t->text_secondary,s->detail);y+=ds_space(7);}
             if(s->favorite){ds_text_colored(d,DS_T_CAPTION,(int)tx,y,0,t->warn,ui_translate("Favorite"));}}
        }
    }
    /* Carousel centred on the (animated) selection */
    library_visible_range(v,f,count,selected,&first,&end);
    for(i=first;i<end;i++){
        float x=cx+(float)i*step-v->scroll.now.x-cw*0.5f;
        bool sel=i==selected;int dist=i-selected<0?selected-i:i-selected;
        float grow=sel?1.12f:1.0f,w=cw*grow,h=ch*grow,op=sel?1.0f:dist==1?0.82f:0.62f;
        if(x+w<0 || x>(float)f->canvas_w)continue;
        if(x<(float)f->safe.x-cw*0.5f || x+cw>(float)(f->safe.x+f->safe.w)+cw*0.5f)op*=0.5f;
        cover(d,items+i,x-(w-cw)*0.5f,row-(h-ch),w,h,op,sel);
    }
}

void library_view_draw(const struct library_view *v,const struct ds_ctx *d,const struct library_item *items,int count,
                       int selected,const char *title)
{
    draw_title_row(d,title,selected,count,v->layout==LIBRARY_GRID && selected>=0 && selected<count?items[selected].name:NULL);
    if(count<=0){
        ds_text_center(d,DS_T_BODY,(float)d->frame->safe.x+(float)d->frame->safe.w*0.5f,d->frame->content.y+d->frame->content.h/2,
            d->frame->safe.w,d->theme->text_secondary,ui_translate("No apps here. Use Start to change view."));
        return;
    }
    if(v->layout==LIBRARY_GRID)draw_grid(v,d,items,count,selected);
    else draw_cinematic(v,d,items,count,selected);
}
