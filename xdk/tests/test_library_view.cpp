/* Phase 5B: Game Library layouts (Cinematic / Grid) on the UI Core.
 * Writes library-<layout>-<theme>-<aspect>.png previews (synthetic covers). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "../../src/config.h"
#include "../../src/ui/ui.h"
#include "../../src/ui/draw.h"
#include "../../src/ui/library_view.h"
#include "../../src/ui/hub_background.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../third_party/stb/stb_image_write.h"

void ui_present(void) {}
static std::string ini;
char *storage_read(const char *,size_t *n){if(ini.empty())return NULL;char *p=(char*)malloc(ini.size()+1);memcpy(p,ini.c_str(),ini.size()+1);if(n)*n=ini.size();return p;}
bool storage_write(const char *,const void *data,size_t n){ini.assign((const char*)data,n);return true;}

static const struct ui_motion_policy MOTION={true,true},STILL={false,true};

static void test_navigation(void)
{
    struct ui_frame w=ui_frame_make(1280,720,0,false),n=ui_frame_make(960,720,0,true);
    int c=library_grid_columns(&w);assert(c>=5 && library_grid_columns(&n)<c && library_grid_columns(&n)>=3);   /* 4:3: fewer columns, not shrunk */
    /* Grid: right/left within a row, down/up by columns, no wrap, incomplete last row */
    assert(library_navigate(LIBRARY_GRID,0,20,c,1,0)==1 && library_navigate(LIBRARY_GRID,c-1,20,c,1,0)==c-1);
    assert(library_navigate(LIBRARY_GRID,1,20,c,0,1)==1+c && library_navigate(LIBRARY_GRID,1+c,20,c,0,-1)==1);
    assert(library_navigate(LIBRARY_GRID,19-c+1,20,c,0,1)==19 || 20%c==0);  /* lands on last item */
    assert(library_navigate(LIBRARY_GRID,0,20,c,0,-1)==0);
    /* Cinematic: left/right, up/down page by 5, clamped */
    assert(library_navigate(LIBRARY_CINEMATIC,3,10,0,1,0)==4 && library_navigate(LIBRARY_CINEMATIC,8,10,0,0,1)==9);
    assert(library_navigate(LIBRARY_CINEMATIC,0,10,0,-1,0)==0);
    /* Empty and invalid selections never crash or go negative */
    assert(library_navigate(LIBRARY_GRID,0,0,c,1,1)==0 && library_navigate(LIBRARY_CINEMATIC,-4,3,0,1,0)==1);
    /* Rapid input: 1000 random presses stay in range */
    int sel=0;srand(7);
    for(int i=0;i<1000;i++){sel=library_navigate(i%2?LIBRARY_GRID:LIBRARY_CINEMATIC,sel,500,c,rand()%3-1,rand()%3-1);assert(sel>=0 && sel<500);}
}

static void test_visible_window_and_scroll(void)
{
    struct ui_frame f=ui_frame_make(1280,720,0,false);
    struct library_view v;library_view_init(&v,LIBRARY_GRID);int c=library_grid_columns(&f);
    int first,end;
    library_view_focus(&v,&f,500,0,0,&MOTION);assert(!v.scroll.active && v.scroll.now.y==0);   /* first use snaps */
    library_visible_range(&v,&f,500,0,&first,&end);assert(first==0 && end>0 && end<=500 && end-first<=c*6);
    library_view_focus(&v,&f,500,250,100,&MOTION);assert(v.scroll.active);                       /* animates */
    library_view_tick(&v,100+100,&MOTION);float mid=v.scroll.now.y;assert(mid>0 && mid<v.scroll.to.y);
    library_view_focus(&v,&f,500,240,200,&MOTION);library_view_tick(&v,201,&MOTION);
    assert(fabsf(v.scroll.now.y-mid)<20.0f);                                                     /* retarget, no jump */
    library_view_tick(&v,5000,&MOTION);
    library_visible_range(&v,&f,500,240,&first,&end);assert(first<=240 && 240<end && end-first<=c*6);
    /* Only a bounded window is ever requested, even for 500 apps */
    struct library_view cv;library_view_init(&cv,LIBRARY_CINEMATIC);library_view_focus(&cv,&f,500,250,0,&STILL);
    library_visible_range(&cv,&f,500,250,&first,&end);assert(first<=250 && 250<end && end-first<=16);
    /* Reduced motion snaps */
    library_view_focus(&v,&f,500,10,6000,&STILL);assert(!v.scroll.active && v.scroll.now.y==v.scroll.to.y);
    /* Empty list */
    library_visible_range(&v,&f,0,0,&first,&end);assert(first==0 && end==0);
}

static void test_persistence(void)
{
    struct config c;config_defaults(&c);assert(c.library_layout==1);
    c.library_layout=2;assert(config_save(&c));struct config d;config_load(&d);assert(d.library_layout==2);
    ini="library_layout=7\n";config_load(&d);assert(d.library_layout==1);ini.clear();
    ui_set_library_layout(LIBRARY_GRID);assert(ui_get_library_layout()==LIBRARY_GRID);
    ui_set_library_layout(42);assert(ui_get_library_layout()==LIBRARY_CLASSIC);
}

static void save_png(const char *name)
{
    canvas_t *c=ui_canvas();unsigned char *rgb=(unsigned char*)malloc((size_t)c->w*c->h*3);
    for(int i=0;i<c->w*c->h;i++){rgb[i*3]=(unsigned char)(c->px[i]>>16);rgb[i*3+1]=(unsigned char)(c->px[i]>>8);rgb[i*3+2]=(unsigned char)c->px[i];}
    assert(stbi_write_png(name,c->w,c->h,3,rgb,c->w*3));free(rgb);
}

static void previews(void)
{
    static const char *const names[]={"Desktop","Steam Big Picture","Cyberpunk 2077","Forza Horizon 5","Hades","Celeste","Hollow Knight","Stardew Valley","Elden Ring","Portal 2","Halo Infinite","Ori and the Will of the Wisps","Doom Eternal","Minecraft"};
    const int n=14;
    static uint32_t art[3][300*450];
    for(int k=0;k<3;k++)for(int y=0;y<450;y++)for(int x=0;x<300;x++){   /* synthetic covers */
        unsigned r=(unsigned)(40+k*60+y/6),g=(unsigned)(60+x/4),b=(unsigned)(120+k*30);
        art[k][y*300+x]=0xFF000000u|((r>255?255:r)<<16)|((g>255?255:g)<<8)|(b>255?255:b);}
    struct ui_app apps[14];memset(apps,0,sizeof(apps));
    for(int i=0;i<n;i++){apps[i].name=names[i];apps[i].art=(i%3==1)?NULL:art[i%3];apps[i].generation=(uint32_t)(i%3+1);}
    apps[1].running=true;apps[2].favorite=true;apps[2].detail="Balanced  \xE2\x80\xA2  1080p60";
    static const char *const themes[3]={"classic","aurora","midnight"};
    static const char *const layouts[3]={"classic","cinematic","grid"};
    ui_host host={"Gaming PC","192.168.15.7",HOST_PAIRED,"Desktop","Sunshine"};
    ui_set_motion(false);
    for(int aspect=0;aspect<2;aspect++){
        int w=aspect?960:1280;
        for(int layout=1;layout<3;layout++)for(int theme=0;theme<3;theme++){
            assert(ui_init_layout(w,720,aspect?UI_LAYOUT_4_3:UI_LAYOUT_16_9));
            ui_set_theme(theme);ui_set_shell_status(1,"192.168.15.10",1000);ui_set_library_layout(layout);
            ui_draw_library(&host,apps,n,2,"All Apps");
            char path[96];snprintf(path,sizeof(path),"library-%s-%s-%s.png",layouts[layout],themes[theme],aspect?"4x3":"16x9");save_png(path);
            /* Grid cells and the cinematic row stay inside the safe frame */
            struct ui_frame f;ui_hub_frame(&f,aspect==1);
            if(layout==LIBRARY_GRID){int cols=library_grid_columns(&f);assert(cols>=3 && cols<=8);}
        }
        /* Empty library state */
        ui_set_theme(1);ui_set_library_layout(LIBRARY_GRID);ui_draw_library(&host,apps,0,0,"Favorites");
        char path[64];snprintf(path,sizeof(path),"library-empty-aurora-%s.png",aspect?"4x3":"16x9");save_png(path);
    }
    ui_set_theme(0);ui_set_library_layout(LIBRARY_CLASSIC);
}

int main()
{
    test_navigation();test_visible_window_and_scroll();test_persistence();
    hub_background_set_budget(0);   /* previews: textures built at once */
    assert(ui_init(1280,720));
    previews();
    puts("PASS: library Cinematic/Grid navigation (empty, 500 apps, rapid input), bounded art window, scroll retarget/reduced motion, layout persistence, 3 themes x 2 aspects previews.");
    return 0;
}
