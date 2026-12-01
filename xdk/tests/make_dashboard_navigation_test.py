"""Exercise production Home and Library button dispatch with deterministic input."""
from pathlib import Path
import sys
root=Path(__file__).resolve().parents[2]
app=(root/'src/app.c').read_text()
ui=(root/'src/ui/ui.c').read_text()
def function(source,signature):
    a=source.index(signature);b=source.index('{',a)+1;depth=1
    while depth:
        depth+=(source[b]=='{')-(source[b]=='}');b+=1
    return source[a:b]
fixture=r"""
#include <assert.h>
#include <stdio.h>
static void cl_log(const char*,...){}
static void plat_log(const char*){}
#include <stdlib.h>
#include <string.h>
#include <deque>
#include <Limelight.h>
#include "../src/config.h"
#include "../src/app_list_cache.h"
#include "../src/host_compat.h"
static app_list_cache app_cache;
static uint32_t plat_now_ms();
#include "../src/settings_layout.h"
#include "../src/ui/ui.h"
#include "../src/ui/draw.h"
#include "../src/ui/actions.h"
static void log_present_stats(const char*){}
void ui_draw_memory(ui_memory_info *out){memset(out,0,sizeof(*out));}
#include "../src/session_history.h"
#include "../src/library_state.h"
#include "../src/host_cache.h"
#include "../src/mdns.h"
#include "../src/home_art.h"
#define MAX_APPS 64
struct Done {};
struct plat_thread {};
static config cfg;
static bool startup_hub;
static int appearance_calls,config_writes;
static const char *host_key(){return cfg.host;}
static const char *home_key(){return cfg.host;}
static void art_drain(){}
static bool wallpaper_load_poll(){return false;}
static void art_home_update(int,int,const int*,int){}
static void art_pause(bool){}
static void art_loader_start(){}
static plat_thread *art_worker;
static struct {unsigned clock;} art_cache;
static unsigned art_disk_hits,art_memory_hits,art_downloads,art_failures,art_stale_used;
static void ui_cover_invalidate(void*,const char*){}
static int selected_host_index();
static bool wake_accept=true;static int wake_calls;
static bool wake_host(){wake_calls++;return wake_accept;}
static struct {int current_game;bool paired;char hostname[64],address[64];} server;
static struct {int id;char name[64];} apps[MAX_APPS];
static uint32_t *app_art[MAX_APPS],art_generation[MAX_APPS];
static int app_count,art_version,art_cancel;
static bool manual_accept,inject_host;
static int manual_calls,host_rows_seen;
static session_history session_history;
static library_favorites favorites;
static host_cache hosts;
static int selected_host_index(){for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,cfg.host))return i;return -1;}
static home_art_cache home_art;
static struct {bool used;} attempts[32];
static bool task_was_cancelled,easy_connect_offered;
static char server_error[64];
static mdns_state dns;
int mdns_candidates(const mdns_state*,mdns_candidate*,int){return 0;}
static bool require_identity(){return true;}
static void easy_connect(){}
static void connection_note(const char*,const char*){}
static void connection_diagnosis_menu(){}
static bool recover_host_ui(){return true;}
static const char *host_display_name(){return "PC";}
static gs_error_code gs_error_kind(){return GS_ERROR_PROTOCOL;}
static bool server_ok=true,stream_return_home,host_cache_save_failed,details_play,app_exit_pending;
static bool art_host_online=true;
static unsigned next_discovery=99,next_socket_retry=99,discovery_round=3;
static int navigation_pending=-1,settings_initial_group=-1;
static char library_query[64];
static bool edit_search_query(char *text){strcpy(text,"game");return true;}
static void appearance_menu(){appearance_calls++;cfg.ui_background=4;}
static int library_size=1,last_play_id,first_play_id,last_resume_id,last_featured_id;static bool add_recent_on_play;
static int plays,details,pauses,library_calls,context_calls,loads,draws,settings_calls,host_panels,history_calls;
static std::deque<int> keys;
static int refresh_failure,refresh_restore_checks,refresh_error_draws,refresh_error_version,last_gallery_id;
static bool gallery_visible,refresh_restore_pending;
static void expect_refresh_restore(){refresh_restore_pending=true;refresh_error_draws=draws;refresh_error_version=art_version;}
char *storage_read(const char*,size_t*){return NULL;}
bool storage_write(const char*,const void*,size_t){config_writes++;return true;}
static int input_menu_pressed(){
    if(keys.empty())throw Done();
    if(refresh_restore_pending && !keys.front()) {
        assert(gallery_visible && draws==refresh_error_draws+1 && art_version==refresh_error_version);
        refresh_restore_pending=false;refresh_restore_checks++;
    }
    int key=keys.front();keys.pop_front();return key;
}
static uint32_t now_ms;
static void plat_sleep_ms(unsigned ms){now_ms+=ms;}
static const char *plat_console_ip(){return "192.168.1.2";}
static void plat_shutdown_stage(const char*){}
static bool discovery_tick(){
    if(inject_host){inject_host=false;hosts.count=1;strcpy(hosts.hosts[0].name,"Bedroom PC");
        strcpy(hosts.hosts[0].ip,"192.168.1.9");hosts.hosts[0].online=true;return true;}
    return false;
}
static void discovery_pause(){pauses++;}
static void refresh_server(){server_ok=refresh_failure!=1;}
static unsigned short host_port(const char*){return 47989;}
static void refresh_server_at(unsigned short,bool){refresh_server();}
static void *refresh_task(void*){return NULL;}
static void do_pair(){server.paired=true;}
static void clear_apps(){app_count=0;app_cache.valid=false;}
static void settings_menu(){settings_calls++;}
static void app_menu(){library_calls++;}
static void message(int,const char*,const char*){gallery_visible=false;if(refresh_failure)expect_refresh_restore();}
static void connection_alert(const char *title,const char *reason,const char*){message(0,title,reason);}
static void host_options_menu(){context_calls++;}
static void hosts_menu(int page){assert(page==UI_HOME);host_panels++;}
static void history_menu(){history_calls++;}
static bool host_details(){details++;return details_play;}
static bool tab_from_host_settings;
static void manage_host(){details++;if(tab_from_host_settings)navigation_pending=UI_STREAM;}
static bool edit_ip(char *ip,size_t cap){manual_calls++;if(manual_accept){snprintf(ip,cap,"192.168.1.10");return true;}return false;}
static const char *selected_profile_name(){return config_preset_name(config_video_preset(&cfg));}
static const char *game_profile_label(int){return selected_profile_name();}
const char *ui_translate(const char *s){return s;}
static ui_host host_view(){ui_host h={"PC","PC",HOST_PAIRED,NULL,NULL};return h;}
static const char *app_name(int id){for(int i=0;i<app_count;i++)if(apps[i].id==id)return apps[i].name;return NULL;}
static void stream(int id,const char *name){
    assert(id>=42 && id<42+library_size && !strcmp(name,apps[id-42].name));
    if(!plays)first_play_id=id;last_play_id=id;plays++;
    if(add_recent_on_play){session_record r={};strcpy(r.host,cfg.host);strcpy(r.app,"Stale title");r.app_id=43;history_push(&session_history,&r);stream_return_home=true;}
}
static bool app_details(int){details++;return details_play;}
static bool app_details_for(int id,const char *name,int index){
    if(index>=0)assert(index<app_count && apps[index].id==id && !strcmp(name,apps[index].name));
    else assert(id==server.current_game && !strcmp(name,"Running app"));
    details++;return details_play;}
static void library_context(int*){context_calls++;}
void ui_library_art_window(int count,int,int *first,int *end){*first=0;*end=count;}
static int library_map(int,int *map){for(int i=0;i<app_count;i++)map[i]=i;return app_count;}
static void draw_apps(int selected,int,const int *map,const bool*,int count){draws++;gallery_visible=true;last_gallery_id=count?apps[map[selected]].id:0;}
static void stop_art_loader(plat_thread **p){*p=NULL;}
static void plat_atomic_store(int *p,int v){*p=v;}
static void *art_loader(void*){return NULL;}
static plat_thread *plat_thread_start(void *(*)(void*),void*){return NULL;}
static void art_update(const int*,int,int,int){}
static void *applist_task(void*){return NULL;}
static void *quit_task(void*){return NULL;}
static void run_busy(const char *title,const char*,void *(*)(void*),void *count){
    if(!strcmp(title,"Stopping app")){*(bool*)count=true;server.current_game=0;return;}
    app_list_cache_store(&app_cache,host_key(),plat_now_ms());loads++;*(int*)count=library_size;app_count=library_size;
    for(int i=0;i<library_size;i++){apps[i].id=42+i;sprintf(apps[i].name,"Library game %d",42+i);}}
static void artwork_refresh_apps(const char *title,int *count){
    gallery_visible=false;
    if(refresh_failure>=3){*count=-1;task_was_cancelled=refresh_failure==4;expect_refresh_restore();return;}
    run_busy(title,NULL,applist_task,count);
}
static const char *gs_error(){return "Error";}
int ui_location_enter(const char*){return 0;}
void ui_location_restore(int){}
void ui_present(){}
bool ui_focus_tick(uint32_t){return false;}
void ui_home_cancel_prepare(){}
bool ui_home_tick(uint32_t){return false;}
bool ui_home_prepare_cover(const char*,const ui_app*,uint32_t){return false;}
bool ui_library_tick(uint32_t){return false;}
int ui_get_library_layout(){return 0;}
/* Classic rail navigation (the production default layout). */
int ui_library_navigate(int sel,int count,int dx,int dy){int n=sel+dx+dy*5;if(n<0)n=0;if(n>=count)n=count?count-1:0;return n;}
static uint32_t plat_now_ms(){return now_ms;}
static int backdrop_passes;
bool ui_effects_enabled(){return true;}
bool hub_background_pending(){return backdrop_passes>0;}
void ui_draw_hosts(const ui_setting *rows,int n,int sel,int page,bool){
    assert(n==hosts.count+2 && sel>=0 && sel<n);assert(page==UI_HOME || page==UI_SETTINGS);
    assert(!strcmp(rows[hosts.count].label,"+ Add host manually"));host_rows_seen=n;
    if(backdrop_passes)backdrop_passes--;
}
int ui_apps_columns(){return 6;}
void ui_art_size(int *w,int *h){*w=150;*h=200;}
void ui_drop_main_cache(){}
void ui_draw_dashboard(const ui_host*,const ui_menu_item*,int n,int sel,const char*,const ui_dashboard *d){
    assert(n==9+d->recent_count && sel>=0 && sel<n && d->recent_count<=8);
    assert(!strcmp(d->profile,"Smooth"));
    assert(!strcmp(d->connection,"720p60  \xE2\x80\xA2  6 Mbps"));
    last_resume_id=d->resume_id;
    last_featured_id=d->featured_id;
    assert((d->featured_id>0)==(d->featured!=NULL));
    if(d->featured)assert(d->featured->name);
    if(d->resume){bool valid=false;for(int i=0;i<app_count;i++)if(apps[i].id==d->resume_id && !strcmp(apps[i].name,d->resume->name))valid=true;assert(valid);}
    for(int i=0;i<d->recent_count;i++)assert(d->recent[i].name);
    draws++;
}
/* PRODUCTION */
static void reset(){
    refresh_failure=refresh_restore_checks=last_gallery_id=0;gallery_visible=refresh_restore_pending=task_was_cancelled=false;
    library_query[0]=0;
    app_cache.valid=false;
    wake_accept=true;wake_calls=0;
    library_size=1;last_play_id=first_play_id=last_resume_id=last_featured_id=0;add_recent_on_play=false;stream_return_home=false;
    config_defaults(&cfg);cfg.home_layout=CONFIG_HOME_DASHBOARD;config_select_factory(&cfg,CONFIG_PROFILE_SMOOTH);strcpy(cfg.host,"PC");server.paired=true;server.current_game=0;
    server_ok=true;navigation_pending=-1;app_count=0;art_version=0;session_history.count=0;
    plays=details=pauses=library_calls=context_calls=loads=draws=settings_calls=history_calls=0;details_play=false;host_panels=0;hosts.count=0;manual_accept=inject_host=false;manual_calls=0;appearance_calls=config_writes=0;
    next_discovery=99;next_socket_retry=99;discovery_round=3;
}
static void home(std::initializer_list<int> input){keys=input;try{dashboard_menu();assert(false);}catch(Done&){}}
int main(){
    navigation_pending=-1;assert(tab_key(RB_FLAG,UI_LIBRARY) && navigation_pending==UI_PAGE_COUNT);
    navigation_pending=-1;assert(tab_key(RB_FLAG,UI_PAGE_COUNT) && navigation_pending==UI_SETTINGS);
    navigation_pending=-1;assert(tab_key(RB_FLAG,UI_SETTINGS) && navigation_pending==UI_HOME);
    navigation_pending=-1;assert(tab_key(LB_FLAG,UI_SETTINGS) && navigation_pending==UI_PAGE_COUNT);
    assert(ui_dashboard_move_tiles(3,1,0,9,0)==3);
    reset();keys={A_FLAG,B_FLAG};actual_app_menu();assert(plays==1 && details==0);
    reset();keys={X_FLAG,B_FLAG};actual_app_menu();assert(plays==0 && details==1);
    reset();details_play=true;keys={X_FLAG,B_FLAG};actual_app_menu();assert(plays==1 && details==1);
    reset();keys={Y_FLAG,B_FLAG};actual_app_menu();assert(loads==2 && plays==0);
    reset();library_size=6;keys={RIGHT_FLAG,RIGHT_FLAG,Y_FLAG,A_FLAG,B_FLAG};actual_app_menu();assert(last_play_id==44 && loads==2);
    // Warm/stationary Library: neither artwork nor animation can mask a missed
    // redraw after an error dialog is dismissed or refresh work is cancelled.
    for(int failure=1;failure<=4;failure++) {
        reset();library_size=6;int seeded=-1;run_busy("Seed cached list",NULL,applist_task,&seeded);
        refresh_failure=failure;server_ok=failure!=1;server.paired=failure!=2;
        keys={RIGHT_FLAG,RIGHT_FLAG,Y_FLAG,0,0,B_FLAG};actual_app_menu();
        assert(refresh_restore_checks==1 && !refresh_restore_pending && gallery_visible);
        assert(draws==refresh_error_draws+1 && last_gallery_id==44 && app_count==6 && !plays);
    }
    puts("PASS: actual Library refresh restores warm gallery before idle input after offline/unpaired/HTTP error/cancel; selection retained, no artwork-version or animation trigger.");
    reset();keys={PLAY_FLAG,B_FLAG};actual_app_menu();assert(context_calls==1 && plays==0);
    // Empty library: the legend offers no Play/Details, and the handler agrees
    // (same ui_library_actions mask): A, X and the D-pad do nothing; Start, Y, B work.
    reset();library_size=0;keys={A_FLAG,X_FLAG,RIGHT_FLAG,DOWN_FLAG,B_FLAG};actual_app_menu();
    assert(plays==0 && details==0 && last_gallery_id==0);
    reset();library_size=0;keys={PLAY_FLAG,Y_FLAG,B_FLAG};actual_app_menu();assert(context_calls==1 && loads==2 && plays==0);
    puts("PASS: empty Library accepts exactly the advertised actions (Back, Menu, Refresh).");
    reset();home({RIGHT_FLAG,A_FLAG});assert(library_calls==1 && details==0);
    reset();home({RIGHT_FLAG,RIGHT_FLAG,A_FLAG});assert(host_panels==1);
    reset();home({RIGHT_FLAG,RIGHT_FLAG,RIGHT_FLAG,A_FLAG});assert(settings_calls==1 && !library_calls);
    reset();home({DOWN_FLAG,DOWN_FLAG,A_FLAG});assert(library_calls==1 && appearance_calls==0);
    reset();home({DOWN_FLAG,A_FLAG});assert(library_calls==1 && !plays);
    reset();server.current_game=42;home({A_FLAG});assert(plays==1 && last_play_id==42 && last_featured_id==42);
    reset();server.current_game=42;home({X_FLAG});assert(details==1 && !plays);
    reset();server.current_game=999;home({X_FLAG});assert(details==1 && !plays && last_featured_id==999);
    reset();server.current_game=42;home({DOWN_FLAG,RIGHT_FLAG,RIGHT_FLAG,RIGHT_FLAG,A_FLAG});assert(!server.current_game && !plays);
    reset();home({Y_FLAG});assert(library_calls==1 && !plays);
    reset();home({PLAY_FLAG});assert(context_calls==1 && !library_calls);
    reset();server.current_game=42;home({RB_FLAG});assert(library_calls==1 && plays==0);
    reset();session_history.count=1;strcpy(session_history.records[0].host,"PC");
    strcpy(session_history.records[0].app,"Game");session_history.records[0].app_id=42;
    home({A_FLAG});assert(plays==1 && details==0 && last_play_id==42);
    reset();session_history.count=1;strcpy(session_history.records[0].host,"PC");
    strcpy(session_history.records[0].app,"Game");session_history.records[0].app_id=42;
    home({X_FLAG});assert(plays==0 && details==1);
    reset();session_history.count=1;strcpy(session_history.records[0].host,"PC");
    strcpy(session_history.records[0].app,"Game");session_history.records[0].app_id=42;
    home({DOWN_FLAG,UP_FLAG,A_FLAG});assert(plays==1 && last_play_id==42 && last_featured_id==42);
    reset();session_history.count=1;strcpy(session_history.records[0].host,"PC");
    strcpy(session_history.records[0].app,"Game");session_history.records[0].app_id=42;
    home({DOWN_FLAG,DOWN_FLAG,RIGHT_FLAG,RIGHT_FLAG,A_FLAG});assert(history_calls==1 && !plays);
    reset();session_history.count=1;strcpy(session_history.records[0].host,"PC");
    strcpy(session_history.records[0].app,"Game");session_history.records[0].app_id=42;
    home({DOWN_FLAG,DOWN_FLAG,A_FLAG});assert(library_calls==1 && !plays);
    reset();keys={Y_FLAG,0,B_FLAG};actual_hosts_menu(UI_HOME);assert(pauses==1 && host_rows_seen==2);
    reset();backdrop_passes=3;keys={0,0,0,0,B_FLAG};actual_hosts_menu(UI_HOME);assert(backdrop_passes==0);
    reset();inject_host=true;keys={0,B_FLAG};actual_hosts_menu(UI_HOME);assert(host_rows_seen==3 && pauses==1);
    reset();inject_host=true;keys={A_FLAG};actual_hosts_menu(UI_HOME);assert(!strcmp(cfg.host,"192.168.1.9") && pauses==1);
    reset();manual_accept=true;keys={A_FLAG};actual_hosts_menu(UI_SETTINGS);assert(manual_calls==1 && !strcmp(cfg.host,"192.168.1.10"));
    reset();inject_host=true;keys={X_FLAG,B_FLAG};actual_hosts_menu(UI_HOME);assert(details==1 && plays==0);
    reset();inject_host=true;tab_from_host_settings=true;keys={X_FLAG};actual_hosts_menu(UI_SETTINGS);
    assert(keys.empty() && navigation_pending==UI_STREAM);tab_from_host_settings=false;
    // An active session is reported separately; recent actions use real library IDs.
    reset();library_size=6;server.current_game=43;
    session_history.count=1;strcpy(session_history.records[0].host,"PC");strcpy(session_history.records[0].app,"GTA stale");session_history.records[0].app_id=42;
    home({A_FLAG});assert(last_play_id==43 && last_resume_id==43 && last_featured_id==43);
    reset();library_size=6;add_recent_on_play=true;
    session_history.count=1;strcpy(session_history.records[0].host,"PC");strcpy(session_history.records[0].app,"Old title");session_history.records[0].app_id=42;
    home({A_FLAG,A_FLAG});assert(plays==2 && first_play_id==42 && last_play_id==43);
    reset();session_history.count=1;strcpy(session_history.records[0].host,"OTHER PC");session_history.records[0].app_id=42;home({0});assert(!last_resume_id);
    reset();server_ok=false;hosts.count=1;strcpy(hosts.hosts[0].ip,cfg.host);hosts.hosts[0].auto_wake=true;wake_accept=false;
    home_connect(false);assert(wake_calls==1 && !plays && !library_calls && !server_ok);
    wake_accept=true;home_connect(false);assert(wake_calls==2 && server_ok && library_calls==1);
    puts("PASS: four native top destinations, Y search, real recent A/X routing, library/hosts shortcuts, focus persistence and host identity.");
}
"""
code='\n'.join([
    function(ui,'int ui_dashboard_move_tiles('),
    function(app,'static bool tab_key('),
    function(app,'static void set_item('),
    function(app,'static void home_connect('),
    function(app,'static void app_menu(void)').replace('static void app_menu(void)','static void actual_app_menu(void)'),
    function(app,'static void home_sync_apps(void)'),
    function(app,'static void home_search(void)'),
    function(app,'static void dashboard_menu(void)'),
    function(app,'static int easy_connect_auto_row('),
    function(app,'static bool choose_pc('),
    function(app,'static void hosts_menu(int page)\n{').replace('static void hosts_menu(int page)','static void actual_hosts_menu(int page)')])
Path(sys.argv[1]).write_text(fixture.replace('/* PRODUCTION */',code))
