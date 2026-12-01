/* UI Core (Phase 2) host checks: theme tokens, motion, focus, frame/safe
 * area and components recorded through the real software renderer. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../src/ui/theme.h"
#include "../../src/ui/motion.h"
#include "../../src/ui/focus.h"
#include "../../src/ui/frame.h"
#include "../../src/ui/components.h"
#include "../../src/ui/draw.h"
#include "../../src/ui/font.h"
#include "../../src/ui/actions.h"
#include "../../src/ui/ui.h"
#include "../../src/config.h"

static bool near_f(float a,float b,float e){return fabsf(a-b)<=e;}

static void test_theme(void)
{
    struct ds_theme a=ds_theme_make(DS_THEME_AURORA,0),c=ds_theme_make(DS_THEME_CLASSIC,1);
    assert(a.bg_base==HEX(0x07110E) && a.surface==HEX(0x142B23) && a.accent==HEX(0x82F9A2));
    assert(a.text==HEX(0xF0FFF5) && a.text_secondary==HEX(0x8CA99A));
    assert(ds_theme_make(DS_THEME_AURORA,2).accent==ds_accent_palette[2]); /* user accent wins */
    assert(c.bg_base==DS_BG_BASE && c.accent==ds_accent_palette[1] && c.focus==c.accent);
    struct ds_type_style t=ds_type(DS_T_TITLE,0),tl=ds_type(DS_T_TITLE,1);
    assert(t.px==DS_TYPE_TITLE && tl.px>t.px && tl.px==(float)(int)tl.px);
    assert(ds_space(4)==DS_SPACE_MD && ds_snap(17.0f)==16 && ds_snap(18.0f)==20 && ds_snap(-3.0f)==-4);
}

static void test_easing_and_lerp(void)
{
    for(int k=0;k<=4;k++){assert(near_f(ui_ease(k,0.0f),0.0f,1e-5f));assert(near_f(ui_ease(k,1.0f),1.0f,1e-5f));}
    assert(ui_ease(UI_EASE_OUT_CUBIC,0.5f)>0.5f);                 /* front-loaded */
    assert(near_f(ui_ease(UI_EASE_IN_OUT_CUBIC,0.5f),0.5f,1e-5f)); /* symmetric */
    float peak=0;for(int i=0;i<=100;i++){float v=ui_ease_out_back(i/100.0f);if(v>peak)peak=v;}
    assert(peak>1.0f && peak<1.06f);
    assert(ui_lerp_color(0xFF000000u,0xFFFFFFFFu,0.5f)==0xFF808080u);
    assert(ui_lerp_color(0x00000000u,0xFF102030u,1.0f)==0xFF102030u);
    assert(ui_color_opacity(0xFF112233u,0.5f)==0x80112233u);
}

static void test_approach_frame_rate_independent(void)
{
    /* 60 Hz vs 30 Hz vs 120 Hz over the same 400 ms land on the same value */
    float a=0,b=0,c=0;
    for(int i=0;i<24;i++)a=ui_approach(a,1000,16,100,true);   /* 384 ms */
    for(int i=0;i<12;i++)b=ui_approach(b,1000,32,100,true);
    for(int i=0;i<48;i++)c=ui_approach(c,1000,8,100,true);
    assert(near_f(a,b,1.0f) && near_f(a,c,1.0f));
    assert(near_f(ui_approach(0,1000,100,100,true),500,0.5f));  /* half-life */
    assert(ui_approach(0,1000,16,100,false)==1000);              /* reduced motion snaps */
    assert(ui_approach(0,1000,5000,100,true)<1000.0f+1e-3f);     /* stall clamp: no overshoot */
}

static void test_tween(void)
{
    struct ui_motion_policy on=ui_motion_policy_make(true,true),off=ui_motion_policy_make(false,true);
    struct ui_tween t;ui_tween_snap(&t,ui_visual_make(0,0,1.0f,UI_UNFOCUS_OPACITY,0xFF000000u));
    struct ui_visual focus=ui_visual_make(100,0,UI_FOCUS_SCALE,1.0f,0xFFFFFFFFu);
    ui_tween_to(&t,focus,1000,UI_MOTION_FOCUS_MS,UI_EASE_OUT_CUBIC,&on);
    assert(t.active);
    /* Same elapsed time => same state, independent of how many ticks ran. */
    struct ui_tween u=t;
    for(uint32_t now=1000;now<=1090;now+=16)ui_tween_tick(&t,now,&on);
    ui_tween_tick(&t,1090,&on);ui_tween_tick(&u,1090,&on);
    assert(near_f(t.now.x,u.now.x,1e-3f) && near_f(t.now.scale,u.now.scale,1e-4f));
    assert(t.now.x>50 && t.now.x<100);
    /* Retarget mid-flight starts from the current value (no jump). */
    float mid=t.now.x;ui_tween_to(&t,ui_visual_make(0,0,1,0.7f,0),1090,UI_MOTION_FOCUS_MS,UI_EASE_OUT_CUBIC,&on);
    ui_tween_tick(&t,1091,&on);assert(near_f(t.now.x,mid,3.0f));
    ui_tween_tick(&t,5000,&on);assert(!t.active && t.now.x==0 && t.now.opacity==0.7f);
    /* Opacity never overshoots even with OUT_BACK. */
    ui_tween_to(&t,ui_visual_make(0,0,1,1.0f,0),6000,200,UI_EASE_OUT_BACK,&on);
    for(uint32_t now=6000;now<=6200;now+=10){ui_tween_tick(&t,now,&on);assert(t.now.opacity<=1.0f);}
    /* Reduced motion: target applied immediately. */
    ui_tween_to(&t,focus,7000,UI_MOTION_FOCUS_MS,UI_EASE_OUT_CUBIC,&off);
    assert(!t.active && t.now.x==100 && t.now.scale==UI_FOCUS_SCALE);
}

static void test_focus(void)
{
    struct ui_focus f;ui_focus_init(&f,UI_FOCUS_RAIL,1,false);
    int keys[5]={11,22,33,44,55};
    ui_focus_set_count(&f,3,keys);assert(f.selected==0 && f.key==11);
    assert(ui_focus_move(&f,1,0,keys) && f.selected==1 && f.key==22);
    assert(!ui_focus_move(&f,0,1,keys));                 /* rail ignores vertical */
    ui_focus_move(&f,1,0,keys);assert(!ui_focus_move(&f,1,0,keys) && f.selected==2); /* no wrap */
    /* A host discovered asynchronously is inserted first: focus follows the item. */
    int reordered[4]={99,11,22,33};
    ui_focus_set_count(&f,4,reordered);assert(f.selected==3 && f.key==33);
    /* Item removed: clamps instead of pointing past the end. */
    int shrunk[2]={99,11};ui_focus_set_count(&f,2,shrunk);assert(f.selected==1);
    ui_focus_set_count(&f,0,NULL);assert(f.selected==0 && !ui_focus_move(&f,1,0,NULL));
    struct ui_focus w;ui_focus_init(&w,UI_FOCUS_LIST,1,true);ui_focus_set_count(&w,3,NULL);
    ui_focus_move(&w,0,-1,NULL);assert(w.selected==2);   /* wrap */
    struct ui_focus g;ui_focus_init(&g,UI_FOCUS_GRID,3,false);ui_focus_set_count(&g,7,NULL);
    ui_focus_move(&g,0,1,NULL);ui_focus_move(&g,0,1,NULL);assert(g.selected==6);
    /* Memory per screen */
    struct ui_focus_memory m;memset(&m,0,sizeof(m));
    f.selected=1;f.key=11;ui_focus_remember(&m,7,&f);f.selected=0;f.key=99;
    int back[3]={5,6,11};f.count=3;ui_focus_restore(&m,7,&f,back);assert(f.selected==2);
    /* Ring: first placement snaps, later moves animate. */
    struct ui_motion_policy on=ui_motion_policy_make(true,true);
    ui_focus_ring_to(&f,10,20,30,40,0,&on);float x,y,ww,hh;ui_focus_ring(&f,&x,&y,&ww,&hh);
    assert(x==10 && y==20 && ww==30 && hh==40 && !f.ring.active);
    ui_focus_ring_to(&f,110,20,30,40,0,&on);assert(f.ring.active);
}

static void test_frame(void)
{
    struct ui_frame w=ui_frame_make(1280,720,0,false),n=ui_frame_make(960,720,0,false),crt=ui_frame_make(960,720,0,true);
    assert(!w.narrow && !w.large_text && w.safe.x==DS_SAFE_X && w.columns==5);
    assert(n.narrow && n.large_text && n.columns==3 && n.safe.x>=DS_SPACE_XL);
    /* CRT enforces >= 5% action-safe margin. */
    assert(crt.safe.x>=48 && crt.safe.y>=36 && crt.safe.x%DS_SPACE_XS==0);
    struct ui_frame big=ui_frame_make(1280,720,10,false);assert(big.safe.x==128 && big.safe.y==72);
    assert(ui_frame_make(1280,720,99,false).safe.x==128);   /* clamped to 10% */
    assert(w.content.y==w.safe.y+w.header_h && w.content.y+w.content.h==w.safe.y+w.safe.h-w.footer_h);
    int cell=ui_frame_cell_w(&w,5,18);assert(cell*5+18*4<=w.content.w);
    struct ui_rect r=ui_frame_clamp(&crt,ui_rect_make(-50,-50,2000,100));
    assert(r.x==crt.safe.x && r.w==crt.safe.w && r.y==crt.safe.y);
}

static void test_components(void)
{
    canvas_t cv;assert(font_init() && cv_init(&cv,1280,720));
    struct ds_theme t=ds_theme_make(DS_THEME_AURORA,0);
    struct ui_frame fr=ui_frame_make(1280,720,0,false);
    struct ds_ctx d=ds_ctx_make(&cv,&t,&fr,0);
    cv_fill(&cv,0,0,1280,720,t.bg_base);
    struct ui_rect card=ui_rect_make(200,200,192,192);
    struct ui_visual v=ui_visual_make(0,0,1.2f,1.0f,0);
    ds_card(&d,card,&v,true);
    assert(cv.px[296*1280+296]!=t.bg_base);                 /* card filled at centre */
    assert(cv.px[(200-12)*1280+296]!=t.bg_base);           /* scaled 1.2x past its rect */
    int bw=ds_status_badge(&d,DS_STATUS_ONLINE,100,100);assert(bw>40);
    assert(strcmp(ds_status_label(DS_STATUS_CONNECTING),"Connecting")==0);
    assert(ds_status_color(&t,DS_STATUS_ONLINE)==t.ok && ds_status_color(&t,DS_STATUS_OFFLINE)==t.idle);
    /* Reduced effects: glow draws nothing. */
    uint32_t before=cv.px[600*1280+900];
    d.policy.effects=false;ds_glow(&d,900,600,80,1.0f);assert(cv.px[600*1280+900]==before);
    d.policy.effects=true;ds_glow(&d,900,600,80,1.0f);assert(cv.px[600*1280+900]!=before);
    /* Large text frame uses larger glyphs. */
    struct ui_frame nf=ui_frame_make(960,720,0,true);struct ds_ctx dn=ds_ctx_make(&cv,&t,&nf,0);
    assert(ds_text_width(&dn,DS_T_BODY,"Gaming PC")>ds_text_width(&d,DS_T_BODY,"Gaming PC"));
    const char *buttons[2]={"A","B"},*labels[2]={"Select","Back"};ds_hint_bar(&d,buttons,labels,2);
    cv_free(&cv);
}

/* Pure footer fit: optional hints drop from the end, essential never do. */
static void test_hint_fit(void)
{
    int w[5]={100,100,100,100,100},gap;bool ess[5]={true,false,false,false,true},keep[5];
    assert(ds_hint_fit(w,ess,5,1000,24,12,keep,&gap)==500+4*24 && gap==24);           /* roomy */
    assert(ds_hint_fit(w,ess,5,560,24,12,keep,&gap)==560 && gap==15 && keep[3]);      /* tighter gap */
    int t=ds_hint_fit(w,ess,5,440,24,12,keep,&gap);
    assert(t<=440 && gap==13 && keep[0] && keep[4] && keep[1] && keep[2] && !keep[3]); /* drops the last optional only */
    t=ds_hint_fit(w,ess,5,420,24,12,keep,&gap);
    assert(t<=420 && keep[0] && keep[4] && keep[1] && !keep[2] && !keep[3]);          /* then the next one */
    t=ds_hint_fit(w,ess,5,150,24,12,keep,&gap);
    assert(keep[0] && keep[4] && !keep[1] && !keep[2] && !keep[3] && t>150);          /* essentials overflow: caller shortens */
    assert(ds_hint_essential("A","Type") && ds_hint_essential("B","Close") && ds_hint_essential("Start","Done"));
    assert(!ds_hint_essential("Y","Refresh") && !ds_hint_essential("RT","Symbols"));
    /* Availability masks shared by legend and input. */
    assert(!(ui_library_actions(0)&(UI_ACT_PLAY|UI_ACT_DETAILS|UI_ACT_MOVE)));
    assert((ui_library_actions(0)&(UI_ACT_BACK|UI_ACT_MENU|UI_ACT_REFRESH))==(UI_ACT_BACK|UI_ACT_MENU|UI_ACT_REFRESH));
    assert((ui_library_actions(3)&(UI_ACT_PLAY|UI_ACT_DETAILS|UI_ACT_MOVE))==(UI_ACT_PLAY|UI_ACT_DETAILS|UI_ACT_MOVE));
    assert(!(ui_hub_actions(1,true)&UI_ACT_OPTIONS) && (ui_hub_actions(2,false)&UI_ACT_OPTIONS) && (ui_hub_actions(1,true)&UI_ACT_PLAY));
}

/* Leftmost / rightmost non-background column inside [y0,y1). */
static void ink_span(const canvas_t *cv,uint32_t bg,int y0,int y1,int *left,int *right)
{
    *left=cv->w;*right=-1;
    for(int y=y0;y<y1;y++)for(int x=0;x<cv->w;x++)if(cv->px[y*cv->w+x]!=bg){if(x<*left)*left=x;if(x>*right)*right=x;}
}

/* Rendered footer: measured keys, localized labels, safe area, 4:3 + CRT. */
static void test_hint_bar_render(void)
{
    canvas_t cv;assert(font_init() && cv_init(&cv,1280,720));
    struct ds_theme t=ds_theme_make(DS_THEME_AURORA,0);
    static const char *kb_b[7]={"A","X","Y","LT","RT","Start","B"};
    static const char *kb_l[7]={"Type","Delete","Space","Shift","Symbols","Done","Cancel"};
    /* Shoulder glyphs keep the atlas aspect; composites measure both keys. */
    {struct ui_frame fr=ui_frame_make(1280,720,0,false);struct ds_ctx d=ds_ctx_make(&cv,&t,&fr,0);
     int a=ds_button_glyph(&d,"A",0,0,false),lb=ds_button_glyph(&d,"LB",0,0,false),both=ds_button_glyph(&d,"LB/RB",0,0,false);
     int plus=ds_button_glyph(&d,"Back + L3",0,0,false),pill=ds_button_glyph(&d,"Select",0,0,false);
     assert(lb>a && both>2*lb && plus>2*a && pill>=a);
     assert(ds_button_hint_width(&d,"LB","Library")>ds_button_hint_width(&d,"A","Library"));}
    for(int lang=0;lang<CONFIG_LANGUAGE_COUNT;lang++)for(int shape=0;shape<3;shape++){
        int cw=shape==0?1280:960;bool crt=shape==2;
        struct ui_frame fr=ui_frame_make(cw,720,0,crt);struct ds_ctx d=ds_ctx_make(&cv,&t,&fr,0);
        int left,right,y0=fr.safe.y+fr.safe.h-40,y1=fr.safe.y+fr.safe.h+8;
        ui_set_language(lang);
        cv_fill(&cv,0,0,cv.w,cv.h,t.bg_base);
        ds_hint_bar(&d,kb_b,kb_l,7);
        ink_span(&cv,t.bg_base,y0,y1<720?y1:720,&left,&right);
        assert(right>left && left>=fr.safe.x && right<fr.safe.x+fr.safe.w);    /* never past the safe edge */
        /* Confirm / Cancel always present: B (red) glyph pixels exist in the row. */
        bool red=false;for(int y=y0;y<y1 && y<720 && !red;y++)for(int x=left;x<=right;x++){uint32_t p=cv.px[y*cv.w+x];
            if(((p>>16)&255)>170 && ((p>>8)&255)<110 && (p&255)<110){red=true;break;}}
        assert(red);
        /* Auxiliary text keeps its own column on the right. */
        cv_fill(&cv,0,0,cv.w,cv.h,t.bg_base);
        ds_hint_bar_aux(&d,kb_b,kb_l,7,"12 / 340");
        ink_span(&cv,t.bg_base,y0,y1<720?y1:720,&left,&right);
        assert(left>=fr.safe.x && right<fr.safe.x+fr.safe.w);
    }
    ui_set_language(CONFIG_LANGUAGE_ENGLISH);
    cv_free(&cv);
}

int main()
{
    test_theme();test_easing_and_lerp();test_approach_frame_rate_independent();
    test_tween();test_focus();test_frame();test_components();test_hint_fit();test_hint_bar_render();
    puts("PASS: UI Core theme tokens, easing/lerp, frame-rate independent approach and tweens, reduced motion/effects, focus follow/clamp/memory/ring, 16:9/4:3/CRT safe frame, components on the software renderer, measured footer fit (EN/ES/PT-BR x 16:9/4:3/CRT, essential hints kept, aux column, shared action masks).");
    return 0;
}
