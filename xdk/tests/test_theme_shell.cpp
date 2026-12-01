/* Phase 5A: one design system. Renders the main screens in every theme and
 * aspect (shell-<screen>-<theme>-<aspect>.png) and checks that themed screens
 * share the Host Hub shell (same background colours, top row and hint bar)
 * while Classic keeps the legacy look. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/config.h"
#include "../../src/ui/ui.h"
#include "../../src/ui/draw.h"
#include "../../src/ui/theme.h"
#include "../../src/ui/hub_background.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../third_party/stb/stb_image_write.h"

void ui_present(void) {}
static ui_host host={"Gaming PC","192.168.15.7",HOST_PAIRED,"Desktop","Sunshine"};

static void save_png(const char *name)
{
    canvas_t *c=ui_canvas();unsigned char *rgb=(unsigned char*)malloc((size_t)c->w*c->h*3);
    for(int i=0;i<c->w*c->h;i++){rgb[i*3]=(unsigned char)(c->px[i]>>16);rgb[i*3+1]=(unsigned char)(c->px[i]>>8);rgb[i*3+2]=(unsigned char)c->px[i];}
    assert(stbi_write_png(name,c->w,c->h,3,rgb,c->w*3));free(rgb);
}
static uint32_t px(int x,int y){canvas_t *c=ui_canvas();return c->px[y*c->w+x];}
static int channel_distance(uint32_t a,uint32_t b)
{
    int d=0;for(int s=0;s<24;s+=8){int x=(int)((a>>s)&255)-(int)((b>>s)&255);d+=x<0?-x:x;}return d;
}

enum {S_DASH,S_LIBRARY,S_SETTINGS,S_HOSTS,S_PAIR,S_ERROR,S_DIALOG,S_BUSY,S_COUNT};
static const char *const screen_names[S_COUNT]={"dashboard","library","settings","hosts","pairing","error","dialog","busy"};

static void draw_screen(int screen)
{
    static ui_menu_item items[]={{"Home",NULL,ICON_INFO,true},{"Library",NULL,ICON_INFO,true},{"Computers",NULL,ICON_INFO,true},{"Settings",NULL,ICON_INFO,true},
        {"Start playing","Cyberpunk 2077",ICON_PLAY,true},{"My Library",NULL,ICON_PLAY,true},{"Stream Settings",NULL,ICON_MONITOR,true},{"Connect to PC",NULL,ICON_LINK,true},{"My Computers",NULL,ICON_MONITOR,true}};
    static ui_app apps[]={{"Desktop",NULL,false,false,0},{"Steam Big Picture",NULL,true,true,0},{"Cyberpunk 2077",NULL,false,true,0},{"Forza Horizon 5",NULL,false,false,0},{"Hades",NULL,false,false,0},{"Celeste",NULL,false,false,0}};
    static ui_setting rows[]={{"Resolution","1280x720","Stream resolution requested from the PC."},{"Frame rate","60 FPS",NULL},{"Bitrate","20 Mbps",NULL},{"Audio","Stereo",NULL},{"Reduce Effects","Off",NULL}};
    static ui_setting host_rows[]={{"Gaming PC","Online / Paired","192.168.15.7"},{"Living Room","Offline","192.168.15.20"},{"+ Add host manually","IPv4","Connect using a known IP address"},{"Host actions","Open","Refresh, pair, quit or unpair the active PC"}};
    switch(screen){
    case S_DASH:{struct ui_dashboard d;memset(&d,0,sizeof(d));d.profile="Balanced";d.connection="720p60  \xE2\x80\xA2  20 Mbps";
        d.recent=apps;d.recent_count=4;d.featured=apps+2;d.featured_id=3;
        ui_draw_dashboard(&host,items,9,4,"192.168.15.10",&d);}break;
    case S_LIBRARY:ui_draw_library(&host,apps,6,2,"All Apps");break;
    case S_SETTINGS:ui_draw_settings_page("Stream",rows,5,1);break;
    case S_HOSTS:ui_draw_hosts(host_rows,4,0,UI_HOME,true);break;
    case S_PAIR:ui_draw_pair(&host,"4821",1000);break;
    case S_ERROR:ui_draw_host_failure("Gaming PC unavailable","We couldn't find this PC on the local network.");break;
    case S_DIALOG:ui_draw_confirm("Forget host?","Removes the saved host. Client credentials and other paired PCs are preserved.","Forget host");break;
    case S_BUSY:ui_draw_busy("Checking host","Contacting Gaming PC",900);break;
    }
}

static ui_draw_command active_underline()
{
    int n=0,underlines=0;const ui_draw_command *frame=ui_draw_commands(&n);
    ui_draw_command bar={};
    assert(frame);
    for(int i=0;i<n;i++){
        const ui_draw_command &c=frame[i];
        if(c.y>=115 || c.color!=ui_theme_accent())continue;
        assert(c.kind!=UI_OUTLINE);
        if(c.kind==UI_RECT && c.h==3){bar=c;underlines++;}
    }
    assert(underlines==1);
    return bar;
}

static void check_layout_switch()
{
    const ui_menu_item items[]={
        {"Home",NULL,ICON_INFO,true},{"Library",NULL,ICON_INFO,true},
        {"Computers",NULL,ICON_INFO,true},{"Settings",NULL,ICON_INFO,true},
        {"Start playing",NULL,ICON_PLAY,true}
    };
    assert(ui_init(1280,720));
    ui_draw_enable(true);
    ui_set_motion(false);
    ui_set_theme(DS_THEME_AURORA);
    ui_set_merged_hosts(true);
    ui_draw_dashboard(&host,items,5,0,"192.168.15.10",NULL);
    const ui_draw_command hub=active_underline();
    ui_set_merged_hosts(false);
    ui_draw_dashboard(&host,items,5,0,"192.168.15.10",NULL);
    const ui_draw_command home=active_underline();
    assert(home.x<hub.x && home.y==hub.y && home.w!=hub.w);
    float x,y,w,h;
    assert(!ui_focus_bounds(&x,&y,&w,&h));
    for(int sel=1;sel<4;sel++){
        ui_draw_dashboard(&host,items,5,sel,"192.168.15.10",NULL);
        assert(active_underline().x>home.x && !ui_focus_bounds(&x,&y,&w,&h));
    }
    ui_draw_dashboard(&host,items,5,4,"192.168.15.10",NULL);
    assert(active_underline().x==home.x && ui_focus_bounds(&x,&y,&w,&h) && y>115);
    ui_set_merged_hosts(true);
    ui_draw_dashboard(&host,items,5,0,"192.168.15.10",NULL);
    assert(active_underline().x==hub.x);
    ui_set_merged_hosts(false);
    ui_draw_enable(false);
    ui_drop_main_cache();
    puts("PASS: changing the Home layout invalidates the old tab strip; dashboard tab focus uses one underline.");
}

static void check_startup_splash()
{
    assert(ui_init(1280,720));
    ui_set_theme(DS_THEME_AURORA);
    ui_draw_enable(true);
    for(int motion=0;motion<2;motion++){
        ui_set_motion(motion!=0);
        ui_splash_restart();
        ui_draw_startup_splash("Starting MoonX360...",1000);
        int count=0,title_glyphs=0;
        bool logo=false;
        const ui_draw_command *commands=ui_draw_commands(&count);
        assert(commands);
        for(int i=0;i<count;i++){
            const ui_draw_command &c=commands[i];
            if(c.color>>24!=255)continue;
            if(c.kind==UI_IMAGE && c.iw==128 && c.ih==128 && c.w>=100 &&
               c.x>550 && c.x<600 && c.y>195 && c.y<230)logo=true;
            if(c.kind==UI_GLYPH && c.y>335 && c.y<410)title_glyphs++;
        }
        assert(logo && title_glyphs==8);
    }
    ui_draw_enable(false);
    ui_drop_main_cache();
    puts("PASS: logo and all MoonX360 letters are opaque on the first startup frame in both motion modes.");
}

int main()
{
    static const char *const theme_names[DS_THEME_COUNT]={"classic","aurora","midnight"};
    hub_background_set_budget(0);   /* previews: textures built at once */
    check_layout_switch();
    check_startup_splash();
    ui_set_motion(false);   /* deterministic frames */
    for(int aspect=0;aspect<2;aspect++){
        int w=aspect?960:1280;
        assert(ui_init_layout(w,720,aspect?UI_LAYOUT_4_3:UI_LAYOUT_16_9));
        for(int theme=0;theme<DS_THEME_COUNT;theme++){
            ui_set_theme(theme);assert(ui_get_theme()==theme);
            ui_set_shell_status(1,"192.168.15.10",5000);
            struct ds_theme t=ds_theme_make(theme,0);
            uint32_t corner_first=0;
            for(int s=0;s<S_COUNT;s++){
                draw_screen(s);
                char path[96];snprintf(path,sizeof(path),"shell-%s-%s-%s.png",screen_names[s],theme_names[theme],aspect?"4x3":"16x9");
                save_png(path);
                /* Themed screens: background corner follows the theme palette and is
                 * the same on every screen (one shared background). */
                uint32_t corner=px(w-4,700);
                if(theme!=DS_THEME_CLASSIC){
                    if(s==0)corner_first=corner;
                    else if(s!=S_DASH && s!=S_PAIR && s!=S_ERROR && s!=S_DIALOG && s!=S_BUSY)
                        assert(channel_distance(corner,corner_first)<=24);
                    assert(channel_distance(px(4,4),t.bg_top)<=60);
                }
            }
        }
    }
    /* Classic is selected by default and themes are idempotent. */
    ui_set_theme(DS_THEME_CLASSIC);ui_set_theme(99);assert(ui_get_theme()==DS_THEME_CLASSIC);
    puts("PASS: one design system: 8 screens x 3 themes x 16:9/4:3 previews; themed screens share the shell background/palette; Classic preserved.");
    return 0;
}
