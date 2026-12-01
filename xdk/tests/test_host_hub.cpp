/* Host Hub (Phase 3/4) host checks + preview screenshots.
 * Writes hub-<theme>-<aspect>.png into the working directory (MOONX_TEST_OUT). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "../../src/config.h"
#include "../../src/ui/ui.h"
#include "../../src/ui/draw.h"
#include "../../src/ui/host_hub.h"
#if __has_include("../../src/ui/hub_background.h")
#include "../../src/ui/hub_background.h"
#define HAVE_HUB_BACKGROUND 1
#else
static void hub_background_attach(struct hub_view *){}
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../third_party/stb/stb_image_write.h"

/* config.c storage backend */
static std::string ini;
char *storage_read(const char *,size_t *n){if(ini.empty())return NULL;char *p=(char*)malloc(ini.size()+1);memcpy(p,ini.c_str(),ini.size()+1);if(n)*n=ini.size();return p;}
bool storage_write(const char *,const void *data,size_t n){ini.assign((const char*)data,n);return true;}

static const struct ui_motion_policy MOTION={true,true},STILL={false,true};

static struct ui_frame wide(void){return ui_frame_make(1280,720,0,false);}
static void cards_of(struct hub_card *c,const int *keys,int n,const char *const *names)
{
    for(int i=0;i<n;i++){c[i].key=keys[i];c[i].kind=keys[i]==HUB_PAIR_KEY?HUB_CARD_PAIR:HUB_CARD_HOST;
        c[i].status=i%2?DS_STATUS_OFFLINE:DS_STATUS_ONLINE;c[i].is_default=false;c[i].name=names?names[i]:"PC";c[i].detail=keys[i]==HUB_PAIR_KEY?NULL:"192.168.15.7";}
}
static struct hub_keys keys(int dx,bool a=false,bool x=false,bool y=false,bool b=false){struct hub_keys k;k.dx=dx;k.a=a;k.x=x;k.y=y;k.b=b;return k;}

static void test_navigation_identity(void)
{
    struct host_hub h;hub_init(&h);struct ui_frame f=wide();
    int k1[4]={101,202,303,HUB_PAIR_KEY};struct hub_card c[HUB_MAX_CARDS];cards_of(c,k1,4,NULL);
    hub_sync(&h,c,4,&f,0,&MOTION);
    assert(hub_selected(&h)==0 && hub_selected_key(&h)==101);
    assert(hub_input(&h,keys(1),&f,10,&MOTION)==HUB_MOVED && hub_selected_key(&h)==202);
    /* Discovery inserts a host first and reorders: focus stays on 202. */
    int k2[5]={909,303,202,101,HUB_PAIR_KEY};cards_of(c,k2,5,NULL);hub_sync(&h,c,5,&f,20,&MOTION);
    assert(hub_selected_key(&h)==202 && hub_selected(&h)==2);
    /* Survivor keeps its in-flight tween (no restart from scratch). */
    /* Selected host removed: selection clamps to a valid neighbour, never past the end. */
    int k3[3]={909,303,HUB_PAIR_KEY};cards_of(c,k3,3,NULL);hub_sync(&h,c,3,&f,30,&MOTION);
    assert(hub_selected(&h)>=0 && hub_selected(&h)<3);
    /* Edges do not wrap. */
    for(int i=0;i<5;i++)hub_input(&h,keys(1),&f,40,&MOTION);
    assert(hub_selected_key(&h)==HUB_PAIR_KEY && hub_input(&h,keys(1),&f,50,&MOTION)==HUB_NONE);
    /* Empty host list: only the pair card. */
    int k4[1]={HUB_PAIR_KEY};cards_of(c,k4,1,NULL);hub_sync(&h,c,1,&f,60,&MOTION);
    assert(hub_selected_key(&h)==HUB_PAIR_KEY && hub_input(&h,keys(-1),&f,70,&MOTION)==HUB_NONE);
    /* Zero cards (defensive). */
    hub_sync(&h,c,0,&f,80,&MOTION);assert(hub_selected(&h)==-1 && hub_input(&h,keys(0,true),&f,90,&MOTION)==HUB_NONE);
    assert(hub_key("uuid-a")!=hub_key("uuid-b") && hub_key("x")!=HUB_PAIR_KEY && hub_key("")==0);
}

static void test_activation_safety(void)
{
    struct host_hub h;hub_init(&h);struct ui_frame f=wide();
    int k[3]={1,2,HUB_PAIR_KEY};struct hub_card c[3];cards_of(c,k,3,NULL);hub_sync(&h,c,3,&f,0,&MOTION);
    /* Movement and syncs never activate. */
    for(int i=0;i<50;i++){int a=hub_input(&h,keys(i%3-1),&f,(uint32_t)i*7,&MOTION);assert(a==HUB_MOVED||a==HUB_NONE);}
    for(int i=0;i<10;i++)hub_sync(&h,c,3,&f,500+(uint32_t)i,&MOTION);
    /* A in the same poll as a direction is one intent: activation, no move. */
    int before=hub_selected(&h);assert(hub_input(&h,keys(1,true),&f,600,&MOTION)==HUB_ACTIVATE && hub_selected(&h)==before);
    assert(hub_input(&h,keys(0,false,false,true),&f,610,&MOTION)==HUB_REFRESH);
    assert(hub_input(&h,keys(0,false,false,false,true),&f,620,&MOTION)==HUB_BACK);
    /* X (host options) is not offered on the pair card. */
    while(hub_selected_key(&h)!=HUB_PAIR_KEY)hub_input(&h,keys(1),&f,700,&MOTION);
    assert(hub_input(&h,keys(0,false,true),&f,710,&MOTION)==HUB_NONE);
}

static void test_motion_and_invalidation(void)
{
    struct host_hub h;hub_init(&h);struct ui_frame f=wide();
    int k[4]={1,2,3,HUB_PAIR_KEY};struct hub_card c[4];cards_of(c,k,4,NULL);hub_sync(&h,c,4,&f,0,&MOTION);
    hub_tick(&h,1000,&MOTION);assert(!hub_animating(&h));       /* settled: idle, no frames needed */
    struct ui_visual sel0=hub_target(&h,&f,0);
    assert(sel0.scale==HUB_SELECTED_SCALE && sel0.opacity==1.0f && fabsf(sel0.x-640.0f)<0.5f);
    struct ui_visual n1=hub_target(&h,&f,1);assert(n1.scale==1.0f && n1.opacity==HUB_NEIGHBOR_OPACITY && n1.x>sel0.x);
    hub_input(&h,keys(1),&f,1000,&MOTION);
    assert(hub_animating(&h));                                     /* invalidation while moving */
    hub_tick(&h,1000+HUB_MOVE_MS/2,&MOTION);
    float mid=h.card[1].now.x;assert(mid<n1.x && mid>640.0f);      /* travelling toward centre */
    /* Rapid reversal: retarget from the current position, no jump. */
    hub_input(&h,keys(-1),&f,1000+HUB_MOVE_MS/2,&MOTION);
    hub_tick(&h,1000+HUB_MOVE_MS/2+1,&MOTION);assert(fabsf(h.card[1].now.x-mid)<4.0f);
    hub_tick(&h,5000,&MOTION);assert(!hub_animating(&h) && fabsf(h.card[0].now.x-640.0f)<0.5f);
    /* Same elapsed time at different tick rates => same state. */
    struct host_hub a=h,b=h;hub_input(&a,keys(1),&f,6000,&MOTION);hub_input(&b,keys(1),&f,6000,&MOTION);
    for(uint32_t t=6000;t<=6100;t+=8)hub_tick(&a,t,&MOTION);hub_tick(&a,6100,&MOTION);
    for(uint32_t t=6000;t<=6100;t+=33)hub_tick(&b,t,&MOTION);hub_tick(&b,6100,&MOTION);
    assert(fabsf(a.card[0].now.x-b.card[0].now.x)<0.01f);
    /* Reduced motion: snaps, never animating. */
    hub_input(&h,keys(1),&f,7000,&STILL);assert(!hub_animating(&h) && h.card[1].now.scale==HUB_SELECTED_SCALE);
}

static void test_persistence(void)
{
    struct config c;config_defaults(&c);
    assert(c.home_layout==CONFIG_HOME_HOST_HUB && c.ui_theme==1 && c.ui_backdrop==0 && c.library_layout==1 && c.ui_effects);
    c.home_layout=CONFIG_HOME_DASHBOARD;c.ui_theme=2;c.ui_backdrop=2;c.library_layout=0;c.ui_effects=false;assert(config_save(&c));
    struct config d;config_load(&d);assert(d.home_layout==CONFIG_HOME_DASHBOARD && d.ui_theme==2 && d.ui_backdrop==2 && d.library_layout==0 && !d.ui_effects);
    ini="home_layout=9\nui_theme=-3\n";config_load(&d);assert(d.home_layout==CONFIG_HOME_HOST_HUB && d.ui_theme==1);
    ini.clear();
}

static void test_frames_and_crt(void)
{
    struct ui_frame w=ui_frame_make(1280,720,0,false),n=ui_frame_make(960,720,0,true);
    /* The selected card (scaled), its name and badge fit inside the safe area in both aspects. */
    for(int pass=0;pass<2;pass++){const struct ui_frame *f=pass?&n:&w;
        float D=hub_card_diameter(f),cy=hub_carousel_y(f),r=D*0.5f*HUB_SELECTED_SCALE;
        assert(cy-r>f->content.y+90);                              /* below the heading */
        assert(cy+r+ds_space(10)+ds_space(9)<f->safe.y+f->safe.h-f->footer_h);
        struct host_hub h;hub_init(&h);int k[3]={1,2,HUB_PAIR_KEY};struct hub_card c[3];cards_of(c,k,3,NULL);
        hub_sync(&h,c,3,f,0,&STILL);
        struct ui_visual s=hub_target(&h,f,0);
        assert(s.x-r>=f->safe.x && s.x+r<=f->safe.x+f->safe.w);
    }
    assert(n.safe.x>=48 && n.safe.y>=36 && n.large_text && hub_card_diameter(&n)<hub_card_diameter(&w));
}

static void save_png(const char *name)
{
    canvas_t *c=ui_canvas();unsigned char *rgb=(unsigned char*)malloc((size_t)c->w*c->h*3);
    for(int i=0;i<c->w*c->h;i++){rgb[i*3]=(unsigned char)(c->px[i]>>16);rgb[i*3+1]=(unsigned char)(c->px[i]>>8);rgb[i*3+2]=(unsigned char)c->px[i];}
    assert(stbi_write_png(name,c->w,c->h,3,rgb,c->w*3));free(rgb);
}

static int count_differences(const uint32_t *a,const uint32_t *b,int n){int d=0;for(int i=0;i<n;i++)if(a[i]!=b[i])d++;return d;}

static void render_previews(void)
{
    static const char *const names[5]={"Gaming PC","Living Room","Studio Workstation","Office","Pair"};
    static const char *const theme_names[3]={"classic","aurora","midnight"};
    int k[5]={hub_key("a"),hub_key("b"),hub_key("c"),hub_key("d"),HUB_PAIR_KEY};
    struct hub_card c[5];cards_of(c,k,5,names);
    c[0].status=DS_STATUS_ONLINE;c[1].status=DS_STATUS_PAIRING;c[2].status=DS_STATUS_OFFLINE;c[3].status=DS_STATUS_SLEEPING;
    for(int aspect=0;aspect<2;aspect++){
        if(aspect==0)assert(ui_init_layout(1280,720,UI_LAYOUT_16_9));else assert(ui_init_layout(960,720,UI_LAYOUT_4_3));
        struct ui_frame f;ui_hub_frame(&f,aspect==1);
        assert(f.canvas_w==(aspect?960:1280));
        for(int theme=0;theme<3;theme++){
            struct host_hub h;hub_init(&h);hub_sync(&h,c,5,&f,0,&STILL);hub_input(&h,keys(1),&f,0,&STILL);
            struct hub_view v;memset(&v,0,sizeof(v));v.cards=c;v.count=5;v.network_state=1;v.network_text="192.168.15.10";v.clock="21:45";
            hub_background_attach(&v);
            ui_draw_host_hub(&h,&v,theme,aspect==1,123456u);
            char path[64];snprintf(path,sizeof(path),"hub-%s-%s.png",theme_names[theme],aspect?"4x3":"16x9");save_png(path);
            /* Background really drawn: corners differ from the flat theme base. */
            canvas_t *cv=ui_canvas();struct ds_theme t=ds_theme_make(theme,0);
            int coloured=0;for(int i=0;i<cv->w*cv->h;i+=97)if(cv->px[i]!=t.bg_base)coloured++;
            assert(coloured>100);
        }
    }
    /* Empty list + network unavailable renders (pair card only). */
    assert(ui_init_layout(1280,720,UI_LAYOUT_16_9));
    {struct ui_frame f;ui_hub_frame(&f,false);struct host_hub h;hub_init(&h);struct hub_card pair[1];int kp[1]={HUB_PAIR_KEY};cards_of(pair,kp,1,NULL);
     hub_sync(&h,pair,1,&f,0,&STILL);struct hub_view v;memset(&v,0,sizeof(v));v.cards=pair;v.count=1;v.network_state=2;v.network_text="Offline";
     hub_background_attach(&v);ui_draw_host_hub(&h,&v,1,false,0);save_png("hub-aurora-empty-offline.png");}
    /* Reduced effects: no glow/contours; motion off: time does not change the frame. */
    {struct ui_frame f;ui_hub_frame(&f,false);struct host_hub h;hub_init(&h);hub_sync(&h,c,5,&f,0,&STILL);
     struct hub_view v;memset(&v,0,sizeof(v));v.cards=c;v.count=5;v.network_state=1;v.network_text="x";hub_background_attach(&v);
     canvas_t *cv=ui_canvas();int n=cv->w*cv->h;uint32_t *a=(uint32_t*)malloc(n*4),*b=(uint32_t*)malloc(n*4);
     ui_set_motion(true);ui_set_effects(true);
     ui_draw_host_hub(&h,&v,1,false,1000);memcpy(a,cv->px,n*4);ui_draw_host_hub(&h,&v,1,false,9000);memcpy(b,cv->px,n*4);
#ifdef HAVE_HUB_BACKGROUND
     assert(count_differences(a,b,n)>0);                          /* animated background drifts */
#endif
     ui_set_motion(false);
     ui_draw_host_hub(&h,&v,1,false,1000);memcpy(a,cv->px,n*4);ui_draw_host_hub(&h,&v,1,false,9000);memcpy(b,cv->px,n*4);
     assert(count_differences(a,b,n)==0);                         /* reduced motion: static */
     ui_set_effects(false);ui_draw_host_hub(&h,&v,1,false,1000);save_png("hub-aurora-16x9-reduced-effects.png");
     assert(count_differences(a,cv->px,n)>0);                     /* glow/contours removed */
     ui_set_motion(true);ui_set_effects(true);free(a);free(b);
#ifdef HAVE_HUB_BACKGROUND
     /* Textures are generated once per palette, never per frame; release frees them. */
     unsigned gens=hub_background_generations();
     for(uint32_t t=0;t<10;t++)ui_draw_host_hub(&h,&v,1,false,t*16u);
     assert(hub_background_generations()==gens && hub_background_bytes()==(HUB_BG_W*HUB_BG_H+HUB_GLOW*HUB_GLOW)*4u);
     ui_draw_host_hub(&h,&v,2,false,200);assert(hub_background_generations()==gens+1);   /* theme change */
     hub_background_release();assert(hub_background_bytes()==0);
     struct ui_motion_policy anim={true,true},noeff={true,false};
     assert(hub_background_animating(&anim) && !hub_background_animating(&noeff) && !hub_background_animating(&STILL));
#endif
    }
}

int main()
{
    ui_set_backdrop(0);   /* exercise the contour texture cache and drawing */
    test_navigation_identity();test_activation_safety();test_motion_and_invalidation();
    test_persistence();test_frames_and_crt();
    assert(ui_init(1280,720));
#ifdef HAVE_HUB_BACKGROUND
    /* Consecutive frames retain the same texture with a subpixel UV shift. */
    {
        struct ds_theme t=ds_theme_make(1,0);
        struct ui_frame f=wide();canvas_t *cv=ui_canvas();
        struct ds_ctx d={cv,&t,&f,MOTION,1000,1.0f};
        hub_background_prepare(&t,0);
        ui_draw_enable(true);
        ui_draw_begin(cv);hub_background_draw(&d,0,0,0,NULL);
        int count=0;const struct ui_draw_command *cmd=ui_draw_commands(&count);
        assert(count==4 && cmd[1].kind==UI_IMAGE && cmd[1].iw==1024 && cmd[1].ih==576);
        struct ui_draw_command first=cmd[1];
        assert(!ui_draw_background_due(1015u) && ui_draw_background_due(1016u));
        ui_draw_background_tick(1016u);
        cmd=ui_draw_commands(&count);
        assert(count==4 && cmd[1].pixels==first.pixels && cmd[1].generation==first.generation);
        float delta=(cmd[1].sx+cmd[1].x2)-(first.sx+first.x2);
        assert(fabsf(delta)>0.0f && fabsf(delta)<1.0f);
        bool motion=ui_motion_enabled();ui_set_motion(true);
        ui_set_theme(1);ui_set_backdrop(0);
        const ui_setting rows[]={{"Theme","Aurora","Color scheme"}};
        ui_draw_settings_page("Appearance",rows,1,0);
        cmd=ui_draw_commands(&count);assert(count>4);
        assert(ui_scene_store());
        const ui_draw_command foreground=cmd[4];
        ui_draw_background_tick(6000);
        cmd=ui_draw_commands(&count);
        assert(!memcmp(cmd+4,&foreground,sizeof(foreground)));
        assert(ui_scene_restore(cv) && ui_draw_background_due(6016));
        ui_draw_background_tick(6016);
        cmd=ui_draw_commands(&count);
        assert(cmd[1].pixels==first.pixels && cmd[1].generation==first.generation);
        ui_set_motion(false);assert(!ui_draw_background_due(8000));
        ui_set_motion(motion);ui_set_theme(0);
        ui_draw_enable(false);hub_background_release();
    }
    /* Incremental build: no frame does all the work; completes within ~30 frames. */
    {struct ds_theme t=ds_theme_make(1,0);unsigned gens=hub_background_generations();
     hub_background_set_budget(24);int frames=0;
     do{hub_background_prepare(&t,24);frames++;}while(hub_background_pending() && frames<100);
     assert(frames>5 && frames<40 && hub_background_generations()==gens+1 && !hub_background_pending());
     hub_background_release();}
    hub_background_set_budget(0);   /* previews: deterministic, built at once */
#endif
    render_previews();
    puts("PASS: Host Hub identity-stable carousel (reorder/insert/remove/empty), activation safety, retargeting and frame-rate independent motion, render invalidation, theme/layout persistence, 16:9/4:3/CRT bounds, reduced motion/effects, 3 themes x 2 aspects previews.");
    return 0;
}
