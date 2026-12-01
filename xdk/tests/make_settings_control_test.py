"""Navigate the real settings state machine solely with controller events."""
from pathlib import Path
import sys
root=Path(__file__).resolve().parents[2]
s=(root/'src/app.c').read_text()
def function(sig):
    a=s.index(sig);b=s.index('{',a)+1;depth=1
    while depth:depth+=(s[b]=='{')-(s[b]=='}');b+=1
    return s[a:b]
fixture=r'''
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <deque>
#include <string>
#include <set>
#include <Limelight.h>
#include "../src/config.h"
#include "../src/version_info.h"
#include "../src/crt_output.h"
#include "../src/frame_pacing.h"
#include "../src/video.h"
#include "../src/settings_layout.h"
#include "../src/ui_layout_geometry.h"
#include "../src/ui/ui.h"
#include "../src/ui/smart_keyboard.h"
static int crt_output_status_stub=0;
static int plat_crt_output_status(void){return crt_output_status_stub;}
static void plat_crt_output_query(struct crt_output_status *st){
    memset(st,0,sizeof(*st));
    st->console_output_kind=crt_output_status_stub==1?CRT_OUTPUT_480I:CRT_OUTPUT_HIDEF;
    st->display_width=crt_output_status_stub==1?640:1920;st->display_height=crt_output_status_stub==1?480:1080;
    st->interlaced=crt_output_status_stub==1?1:0;st->refresh_hz_x100=6000;
    st->reason=crt_output_status_stub==1?CRT_REASON_NO_PLUGIN:CRT_REASON_HIDEF_MODE;
}
static config cfg; static bool startup_hub;
static int settings_initial_group=-1,navigation_pending=-1,settings_navigation_page=-1;
static struct {int count;} session_history;
static const int resolutions[][2]={{640,480},{854,480},{1280,720},{1920,1080}};
static std::deque<int> keys;
static std::set<std::string> pages,options;
static bool allow_write=true;static unsigned messages,restarts;
static unsigned saves,hosts_calls,diagnosis_calls;static int selected_language=-1;
static int input_menu_pressed(){assert(!keys.empty());int key=keys.front();keys.pop_front();return key;}
static void plat_sleep_ms(unsigned){}
static void plat_log(const char*){}
static int context_page=-1,context_category=-1,depth;
static std::string ancestry[8];
struct Draw {std::string title,label,path;int selection,page,category;std::string value;};
static std::deque<Draw> draws;
static bool profile_editor_active,profile_editor_save;
static bool server_ok=true;
static void connection_diagnosis_menu(){diagnosis_calls++;}
static bool host_details(){hosts_calls++;return false;}
static bool recover_host_ui(){return true;}
static void refresh_server(){hosts_calls++;}
void ui_set_settings_context(int page,int category){context_page=page;context_category=category;}

void ui_draw_settings_page(const char *title,const ui_setting *rows,int n,int sel){
    assert(n>0 && sel>=0 && sel<n);pages.insert(title);
    for(int i=0;i<n;i++){assert(rows[i].label && rows[i].value);options.insert(rows[i].label);}
    std::string path;for(int i=0;i<depth;i++){if(i)path+=" > ";path+=ancestry[i];}
    draws.push_back({title,rows[sel].label,path,sel,context_page,context_category,rows[sel].value});
}
int ui_location_enter(const char *s){int token=depth;if(s && (depth==0 || ancestry[depth-1]!=s)){assert(depth<8);ancestry[depth++]=s;}return token;}
void ui_location_restore(int token){assert(token>=0 && token<=depth);depth=token;}
void ui_draw_settings_options(const char *title,const ui_setting *rows,const int *kinds,int n,int sel){
    for(int i=0;i<n;i++)assert(kinds[i]>=UI_OPTION_OPEN && kinds[i]<=UI_OPTION_INFO);
    ui_draw_settings_page(title,rows,n,sel);
}
void ui_present(){}
void ui_set_exit_shortcut(int){}
bool storage_write(const char*,const void*,size_t){saves++;return allow_write;}
char *storage_read(const char*,size_t*){errno=ENOENT;return NULL;}
static bool profile_links_pending(){return false;}
static void message(int,const char*,const char*){messages++;}
static bool plat_has_renderer_choice(){return false;}
static bool plat_benchmark_available(){return true;}
static bool plat_has_diagnostics(){return true;}
static void plat_diagnostics_configure(bool){}
static void plat_run_benchmark(){}
static int wait_button();
void ui_draw_confirm(const char*,const char*,const char*){}
static void save_current_profile(){}
static const char *selected_profile_name(){return config_preset_name(config_video_preset(&cfg));}
static void stream_profile_menu(){assert(context_page==UI_STREAM || context_page==UI_SETTINGS);while(!(wait_button()&B_FLAG)){};}
static void pointer_settings_menu(){}
static const char *selected_resolution;
static bool run_smart_keyboard(enum sk_mode mode,char *out,int capacity,const char *,const char *) {
    assert(mode==SK_MODE_RESOLUTION);
    if(!selected_resolution)return false;
    snprintf(out,capacity,"%s",selected_resolution);
    return true;
}
static void launch_defaults_menu(){while(!(wait_button()&B_FLAG)){};}
static void ui_memory_menu(){}
static void network_diagnostics_menu(){}
static void latency_diagnostics_menu(){}
static void log_viewer(){}
static void history_menu(){}
static void advisor_menu(){}
static void host_options_menu(){hosts_calls++;}
static void hosts_menu(int){hosts_calls++;}
static void calibrate_sticks(){}
static void power_menu(bool){}
static bool plat_power_available(){return true;}
static void plat_display_info(char *out,size_t n){snprintf(out,n,"1920x1080p 59.94 Hz");}
static int plat_resolve_ui_layout(int layout){
    if(layout>UI_LAYOUT_AUTO && layout<UI_LAYOUT_COUNT)return layout;
    return (crt_output_status_stub==1 || cfg.display_mode==4)?UI_LAYOUT_4_3:UI_LAYOUT_16_9;
}
void ui_set_language(int language){selected_language=language;}
/* Simulates XGetLanguage(); queried only when the preference is Auto. */
static int console_language_stub=UI_XC_LANGUAGE_GERMAN;static unsigned console_language_queries;
static int plat_console_language(){console_language_queries++;return console_language_stub;}
static int apply_ui_language(void)
{
    int console_language=cfg.language==CONFIG_LANGUAGE_AUTO?plat_console_language():UI_XC_LANGUAGE_UNAVAILABLE;
    int effective=ui_language_resolve(cfg.language,console_language);
    ui_set_language(effective);
    return effective;
}
static unsigned wallpaper_calls;
static void choose_wallpaper(){wallpaper_calls++;}
void ui_set_appearance(int,int){}
void ui_set_motion(bool){}
void ui_set_effects(bool){}
void ui_set_theme(int){}
static bool merged_hosts;
void ui_set_merged_hosts(bool merged){merged_hosts=merged;}
void ui_set_backdrop(int){}
void ui_set_library_layout(int){}
void ui_set_stream_hud(int,int){}
static bool plat_restart_available(){return true;}
static bool plat_restart_app(){restarts++;return false;}
const char *ui_translate(const char *s){return s;}
/* CODE */

static void begin(bool stream=false){
    assert(keys.empty());draws.clear();depth=0;navigation_pending=-1;
    settings_initial_group=stream?SETTINGS_STREAM:-1;
}
static void finish(){settings_menu();assert(keys.empty() && depth==0 && context_page==-1);}
static void down(int n){while(n-->0)keys.push_back(DOWN_FLAG);}
static void open_category(int c){down(c);keys.push_back(A_FLAG);}
static void back(int n){while(n-->0)keys.push_back(B_FLAG);}
int main(){
    config_defaults(&cfg);cfg.home_layout=CONFIG_HOME_DASHBOARD;config_apply_preset(&cfg,CONFIG_PROFILE_STANDARD);
    config original=cfg;begin();keys={B_FLAG};finish();assert(!memcmp(&cfg,&original,sizeof(cfg)));
    assert(draws.front().title=="Settings");
    const int destinations[]={MENU_PCS,MENU_CONTROLS,MENU_APPEARANCE_SCREEN,MENU_ADVANCED,MENU_SYSTEM,MENU_GENERAL};
    for(int c=0;c<6;c++){begin();down(c);keys.push_back(A_FLAG);back(2);finish();assert(draws.front().title=="Settings");bool found=false;for(auto d:draws)if(d.title==settings_pages[destinations[c]].title)found=true;assert(found);}
    // Distinct four-row Stream root, direct profile selection, Video and Audio.
    cfg=original;begin(true);keys={DOWN_FLAG,A_FLAG,DOWN_FLAG,RIGHT_FLAG,B_FLAG,B_FLAG};finish();
    assert(cfg.fps==config_cycle_fps(original.fps,1) && cfg.stream_profile==0);
    begin(true);keys={DOWN_FLAG,A_FLAG,DOWN_FLAG,DOWN_FLAG,RIGHT_FLAG,B_FLAG,B_FLAG};finish();assert(cfg.bitrate_kbps==original.bitrate_kbps+1000);
    cfg=original;
    begin(true);keys={DOWN_FLAG,A_FLAG,A_FLAG,B_FLAG,B_FLAG};finish();
    assert(!memcmp(&cfg,&original,sizeof(cfg)));
    selected_resolution="1024x768";
    begin(true);keys={DOWN_FLAG,A_FLAG,A_FLAG,B_FLAG,B_FLAG};finish();
    assert(cfg.width==1024 && cfg.height==768 && cfg.fps==original.fps);
    assert(cfg.bitrate_kbps==original.bitrate_kbps && cfg.display_mode==original.display_mode && cfg.stream_profile==0);
    selected_resolution=NULL;
    cfg.width=800;cfg.height=600;cfg.ui_layout=UI_LAYOUT_AUTO;
    crt_output_status_stub=0;
    begin();open_category(2);open_category(2);down(1);
    keys.push_back(LEFT_FLAG);keys.push_back(RIGHT_FLAG);keys.push_back(RIGHT_FLAG);
    back(3);finish();
    assert(cfg.ui_layout==UI_LAYOUT_4_3 && cfg.width==800 && cfg.height==600 && cfg.display_mode==original.display_mode);
    bool saw_auto=false,saw_ultrawide=false;
    for(const auto &d:draws)if(d.label=="Interface layout") {
        if(d.value=="Auto (16:9)")saw_auto=true;
        if(d.value=="21:9")saw_ultrawide=true;
    }
    assert(saw_auto && saw_ultrawide);
    // Interface language: Auto is the default and asks the console; a manual
    // choice applies at once without a query; returning to Auto asks again.
    {
        config before=cfg;cfg.language=CONFIG_LANGUAGE_AUTO;console_language_stub=UI_XC_LANGUAGE_GERMAN;
        unsigned q0=console_language_queries;
        begin();open_category(2);down(3);
        keys.push_back(RIGHT_FLAG);                      /* Auto -> English */
        keys.push_back(LEFT_FLAG);                       /* English -> Auto: query the console again */
        keys.push_back(LEFT_FLAG);                       /* Auto -> Русский */
        back(2);finish();
        assert(cfg.language==CONFIG_LANGUAGE_RUSSIAN && selected_language==CONFIG_LANGUAGE_RUSSIAN);
        assert(console_language_queries==q0+1);
        bool saw_auto=false,saw_english=false,saw_russian=false;
        for(const auto &d:draws)if(d.label=="Interface language") {
            if(d.value=="Auto (Xbox language)")saw_auto=true;
            if(d.value=="English")saw_english=true;
            if(d.value=="\xd0\xa0\xd1\x83\xd1\x81\xd1\x81\xd0\xba\xd0\xb8\xd0\xb9")saw_russian=true;
        }
        assert(saw_auto && saw_english && saw_russian);
        /* Back to Auto with a console set to an unsupported language: English. */
        console_language_stub=UI_XC_LANGUAGE_JAPANESE;
        begin();open_category(2);down(3);keys.push_back(RIGHT_FLAG);back(2);finish();
        assert(cfg.language==CONFIG_LANGUAGE_AUTO && selected_language==CONFIG_LANGUAGE_ENGLISH && console_language_queries==q0+2);
        cfg=before;
    }
    // On a 4:3 CRT, Auto reports Auto (4:3) even when stream resolution is 1280x720.
    cfg.width=1280;cfg.height=720;cfg.ui_layout=UI_LAYOUT_AUTO;crt_output_status_stub=1;
    draws.clear();begin();open_category(2);open_category(2);down(1);back(3);finish();
    bool saw_crt_auto=false;
    for(const auto &d:draws)if(d.label=="Interface layout" && d.value=="Auto (4:3)")saw_crt_auto=true;
    assert(saw_crt_auto);
    crt_output_status_stub=0;
    cfg=original;begin(true);keys={RIGHT_FLAG,B_FLAG};finish();assert(cfg.stream_profile==CONFIG_PROFILE_WIRELESS);
    begin(true);keys={RIGHT_FLAG,B_FLAG};finish();assert(cfg.stream_profile==CONFIG_PROFILE_CRT_DISPLAY && cfg.width==640 && cfg.height==480);
    begin(true);keys={LEFT_FLAG,B_FLAG};finish();assert(cfg.stream_profile==CONFIG_PROFILE_WIRELESS);
    for(int c=0;c<6;c++)for(int key:{LB_FLAG,RB_FLAG}){begin();down(c);keys.push_back(A_FLAG);keys.push_back(key);finish();assert(navigation_pending==(key==LB_FLAG?UI_PAGE_COUNT:UI_HOME));}
    cfg=original;begin();down(2);keys.push_back(A_FLAG);keys.push_back(A_FLAG);keys.push_back(RIGHT_FLAG);down(1);keys.push_back(RIGHT_FLAG);back(3);finish();assert(cfg.ui_background==1 && cfg.ui_accent==1);
    keys={UP_FLAG,A_FLAG,B_FLAG};appearance_menu();assert(keys.empty() && wallpaper_calls==1);
    keys={UP_FLAG,LEFT_FLAG,RIGHT_FLAG,B_FLAG};appearance_menu();assert(keys.empty() && wallpaper_calls==1);
    keys={};down(7);keys.push_back(RIGHT_FLAG);keys.push_back(B_FLAG);
    appearance_menu();assert(keys.empty() && cfg.home_layout==CONFIG_HOME_HOST_HUB && merged_hosts);
    down(7);keys.push_back(RIGHT_FLAG);keys.push_back(B_FLAG);
    appearance_menu();assert(keys.empty() && cfg.home_layout==CONFIG_HOME_DASHBOARD && !merged_hosts);
    unsigned prior=hosts_calls,prior_diagnosis=diagnosis_calls;begin();keys.push_back(A_FLAG);keys.push_back(A_FLAG);down(1);keys.push_back(A_FLAG);down(1);keys.push_back(A_FLAG);back(2);finish();assert(hosts_calls==prior+2 && diagnosis_calls==prior_diagnosis+1);
    bool mdns=cfg.mdns_discovery;begin();keys.push_back(A_FLAG);down(3);keys.push_back(RIGHT_FLAG);back(2);finish();assert(cfg.mdns_discovery!=mdns);
    cfg=original;config_apply_preset(&cfg,CONFIG_PROFILE_SMOOTH);
    begin(true);keys.push_back(DOWN_FLAG);keys.push_back(A_FLAG);down(4);keys.push_back(RIGHT_FLAG);back(2);finish();assert(!cfg.fast_decode && cfg.stream_profile==0 && cfg.image_quality==1);
    for(int expected:{2,0}) {
        begin(true);keys.push_back(DOWN_FLAG);keys.push_back(A_FLAG);down(4);keys.push_back(RIGHT_FLAG);back(2);finish();
        assert(cfg.image_quality==expected && cfg.stream_profile==0);
    }
    int video_pos=0;
    for(int i=0;i<SETTINGS_ENTRY_COUNT;i++)if(settings_entries[i].page==MENU_STREAM_ADJUST) {
        if(settings_entries[i].setting==SET_RENDERER && !plat_has_renderer_choice())continue;
        if(settings_entries[i].setting>=0 && settings_item_hidden(settings_entries[i].setting))continue;
        if(settings_entries[i].child==MENU_CRT_PICTURE)break;
        if(settings_entries[i].setting>=0 || !settings_child_hidden(settings_entries[i].child))
            video_pos++;
    }
    // CRT Picture is accessible on non-CRT presets (Smooth 1280x720) as well as CRT / CRT Retro (240p).
    cfg=original;config_select_factory(&cfg,CONFIG_PROFILE_SMOOTH);
    begin(true);keys.push_back(DOWN_FLAG);keys.push_back(A_FLAG);down(video_pos);back(2);finish();
    bool saw_picture_row=false;
    for(auto d:draws)if(d.label=="CRT Picture")saw_picture_row=true;
    assert(saw_picture_row);
    assert(options.find("GPU post-deblock")==options.end());

    config_select_factory(&cfg,CONFIG_PROFILE_CRT_DISPLAY);
    crt_output_status_stub=1;
    cfg.crt_clarity=false;
    for(int expected:{1,0}) {
        begin(true);keys.push_back(DOWN_FLAG);keys.push_back(A_FLAG);down(video_pos);keys.push_back(A_FLAG);down(1);keys.push_back(RIGHT_FLAG);back(3);finish();
        assert(cfg.crt_clarity==(expected!=0));bool displayed=false;
        for(auto d:draws)if(d.label=="CRT Interlace Clarity (Experimental)" && d.value==(expected?"On":"Off"))displayed=true;
        assert(displayed);
    }
    // Scaling filter cycles cleanly inside CRT Picture and rejects Clarity on non-480i.
    crt_output_status_stub=-1;cfg.crt_clarity=false;
    begin(true);keys.push_back(DOWN_FLAG);keys.push_back(A_FLAG);down(video_pos);keys.push_back(A_FLAG);keys.push_back(RIGHT_FLAG);down(1);keys.push_back(RIGHT_FLAG);back(3);finish();
    assert(cfg.crt_scaling==CRT_SCALE_POINT && !cfg.crt_clarity);
    crt_output_status_stub=0;
    // The reused editor omits selection/coverage, saves only on explicit Save, and never writes global config.
    unsigned prior_saves=saves;profile_editor_active=true;profile_editor_save=false;
    cfg=original;begin(true);keys={A_FLAG,DOWN_FLAG,DOWN_FLAG,RIGHT_FLAG,B_FLAG,B_FLAG};finish();assert(!profile_editor_save && saves==prior_saves && cfg.bitrate_kbps==original.bitrate_kbps+1000);
    begin(true);keys={DOWN_FLAG,DOWN_FLAG,A_FLAG};finish();assert(profile_editor_save && saves==prior_saves);profile_editor_active=profile_editor_save=false;
    // Destructive preferences require the existing explicit confirmation; failed writes preserve data.
    keys={A_FLAG};maintenance_menu(0);assert(keys.empty() && !restarts);
    cfg.bitrate_kbps=70000;strcpy(cfg.host,"PC");strcpy(cfg.host_uuid,"uuid");
    keys={DOWN_FLAG,A_FLAG};maintenance_menu(0);assert(cfg.bitrate_kbps==6000 && !strcmp(cfg.host,"PC") && !strcmp(cfg.host_uuid,"uuid"));
    cfg.bitrate_kbps=50000;allow_write=false;keys={DOWN_FLAG,A_FLAG};maintenance_menu(0);assert(cfg.bitrate_kbps==50000);
    keys={DOWN_FLAG,A_FLAG};maintenance_menu(1);assert(!restarts);allow_write=true;
    keys={DOWN_FLAG,A_FLAG};maintenance_menu(1);assert(restarts==1);
    puts("PASS: actual full-width Settings / Stream separation, A/B/Left/Right, inline fields, Stream tab, nested tabs, host details/test, appearance, decoder and safe maintenance.");
}

'''
code=function('static void cycle_stream_profile(')+'\n'+function('static bool tab_key(')+'\n'+function('static int wait_button(void)\n{')+'\n'+function('static bool confirm_action(')+'\n'+function('static void overlay_options_menu(void)\n{')+'\n'+function('static void maintenance_menu(int selected)\n{')+'\n'+function('static void appearance_menu(void)\n{')+'\n'+function('static void crt_screen_adjustment_menu(')+'\n'+function('static void crt_output_status_menu(')+'\n'+function('static void edit_custom_stream_resolution(')+'\n'+function('static bool settings_child_hidden(')+'\n'+function('static bool settings_item_hidden(')+'\n'+function('static void settings_menu(void)\n{')
Path(sys.argv[1]).write_text(fixture.replace('/* CODE */',code))
