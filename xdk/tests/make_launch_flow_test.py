"""Execute production launch entry/preflight, before transport initialization."""
from pathlib import Path
import sys

root=Path(__file__).resolve().parents[2]
source=(root/'src/app.c').read_text(encoding='utf-8')
def function(signature):
    a=source.index(signature);b=source.index('{',a)+1;depth=1
    while depth:depth+=(source[b]=='{')-(source[b]=='}');b+=1
    return source[a:b]

once=function('static bool stream_once(')
prefix=once[:once.index('    /* A cached online')]+ '\nreturn true;\n}'
begin=function('static void launch_selected_begin(')
assert begin.count('launch_begin(cover_delay')==1 and begin.count('art_launch_begin(app_id)')==1 and begin.count('ui_launch_begin(&launch_app')==1
assert once.index('launch_selected_begin(app_id,app_title)')<once.index('discovery_pause();')<once.index('refresh_server();')
retry=once[once.index('    if(cj.ret!=0 && !task_was_cancelled && !task_timed_out && !launch_cancelled()'):once.index('    if(task_was_cancelled || task_timed_out)',once.index('    if(cj.ret!=0 && !task_was_cancelled && !task_timed_out && !launch_cancelled()'))]
assert 'launch_begin(' not in retry and 'launch_end(' not in retry and 'launch_prepare(' not in retry
assert 'ui_draw_launch' not in source
stream=function('static void stream(int app_id,')
assert stream.index('launch_selected_begin(app_id,selected_title)')<stream.index('prepare_selected_app(app_id)')
assert 'offer_crt_display' not in stream and 'config_crt_display' not in stream
environment=function('static void log_stream_environment(')
assert 'config_crt_profile' not in environment and 'message(' not in environment
assert 'wait_button(' not in environment and 'config_select_factory(' not in environment

fixture=r'''
#define _XBOX 1
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include "../src/config.h"
#include "../src/crt_output.h"
#include "../src/connection_flow.h"
#include "../src/product_features.h"
#include "../src/aurora_launch.h"
#include "../src/launch_settings.h"
#include "../src/launch_cover.h"
#include "../src/ui/ui.h"
#include "../src/ui/design_system.h"
static config cfg;
static bool require_identity(){return true;}
static void update_service_set_streaming(bool){}
static void plat_begin_video_prepare(){}
static bool mpeg2_host_missing;
void ui_toast_show(int,const char*,uint32_t,uint32_t){}
static unsigned session_generation,task_generation,launch_validated_operation;
static int launch_validated_app;static char launch_identity[96];
static void cl_log(const char*,...){}
static bool stream_return_home,launch_connecting,task_was_cancelled,server_ok,active,cancelled,aurora_direct_active;
static bool fail_host,cancel_refresh,pair_needed,pair_cancel,pair_failure;
static int busy_draws,pair_draws,begins,ends,presents,refreshes,recovers,phase;
static volatile int launch_handoff,task_cancel;
static uint32_t launch_ui_started;
static char launch_pair_pin[5];static ui_app launch_app;
static struct {int id;} apps[1]={{42}};
static int app_count=1,home_art;
static uint32_t pixels=123,*app_art[1]={&pixels},art_generation[1]={1};
static struct {bool paired;int current_game;char uuid[80],address[64];} server;
static const char *host_key(){return "uuid:PC";}
static const char *home_key(){return host_key();}
static const uint32_t *home_art_get(int*,const char*,int,uint32_t*){return NULL;}
static const char *selected_profile_name(){return "Smooth";}
char *storage_read(const char*,size_t*){errno=ENOENT;return NULL;}
bool storage_write(const char*,const void*,size_t){return true;}
static void crypto_random(void *p,size_t n){memset(p,1,n);}
static uint32_t plat_now_ms(){return 100;}
static void plat_atomic_store(volatile int *p,int n){*p=n;}
static int plat_atomic_load(volatile int *p){return *p;}
void launch_set_wait(unsigned){}
void launch_begin(unsigned wait,bool){assert(!active);assert(wait==0 || wait==5000);active=true;cancelled=false;begins++;}
bool launch_active(){return active;}
bool launch_cancelled(){return cancelled;}
void launch_end(){assert(active);active=false;ends++;}
void launch_command(bool cancel,bool){cancelled|=cancel;}
void launch_set_status(launch_status status){assert(active);phase=status;}
bool launch_prepare(){assert(active);return true;}
bool launch_refresh_text(){assert(active);return true;}
void launch_present(){assert(active);presents++;}
bool launch_offer_art(const uint32_t*,int,int,uint32_t){return true;}
void ui_art_size(int *w,int *h){*w=*h=1;}
void ui_launch_begin(const ui_app*,uint32_t,bool){assert(active);}
void ui_launch_session(const char*,int,int,int,int){}
static int crt_status=1;static bool crt_note;
static int plat_crt_output_status(){return crt_status;}
static void plat_crt_output_query(struct crt_output_status *st){
    memset(st,0,sizeof(*st));
    st->console_output_kind=crt_status==1?CRT_OUTPUT_480I:CRT_OUTPUT_HIDEF;
    st->display_width=crt_status==1?640:1920;st->display_height=crt_status==1?480:1080;
    st->interlaced=crt_status==1?1:0;st->refresh_hz_x100=6000;
    st->plugin_detected=crt_status==1?1:0;st->plugin_ver=crt_status==1?0x00021700u:0u;
    st->retro_240p_available=crt_status==1?1:0;st->reason=crt_status==1?CRT_REASON_READY:CRT_REASON_HIDEF_MODE;
}
static bool prepare_retro_240p_session(){return true;}
void ui_launch_crt_note(bool show){assert(active);crt_note=show;}
void ui_launch_pair_pin(const char *pin){assert(strlen(pin)==4);}
static void ui_draw_software(){}
static void draw_launch(void*,uint32_t){assert(active);}
static void art_launch_begin(int){assert(active);}
static void art_launch_tick(){assert(active);}
static void discovery_pause(){assert(active && presents);}
static bool recover_host_ui(){assert(!active);recovers++;return false;}
struct busy_view {const char *title;char message[200];};
static volatile int task_phase;
void ui_draw_busy(const char*,const char*,uint32_t){busy_draws++;}
/* BUSY */
static void refresh_server(){
    assert(active);refreshes++;busy_view v={"Checking host",""};draw_busy(&v,100);
    if(cancel_refresh){task_was_cancelled=true;launch_command(true,false);}
    server_ok=!fail_host;server.paired=!pair_needed;
}
static void do_pair(){assert(active);launch_set_status(LAUNCH_PAIRING);assert(strlen(launch_pair_pin)==4);pair_draws++;server.paired=!pair_cancel && !pair_failure;pair_needed=false;if(pair_failure)launch_end();if(pair_cancel){task_was_cancelled=true;launch_command(true,false);}}
static void message(int,const char*,const char*){assert(!active);}
#define ICON_INFO 1
/* PREFLIGHT */
static moonx_launch_data aurora_direct_data;static struct game_bindings game_bindings;
static unsigned adaptive_reconnects,video_reconnects;static bool preflight_reject;
static int preflights,transports;
static void history_text(char *out,size_t size,const char *text){snprintf(out,size,"%s",text);}
static void log_stream_environment(){}
static bool prepare_selected_app(int){assert(active && presents);preflights++;refresh_server();return !preflight_reject;}
static bool stream_session(int id,const char *name){transports++;assert(stream_once(id,name));launch_end();return false;}
static bool input_close_app_requested(){return false;}
static void remember_played_art(int){assert(!active);}
static void *quit_task(void*){return NULL;}
static const char *gs_error(){return "fixture";}
static void run_busy(const char*,const char*,void *(*)(void*),void*){assert(false);}
/* ENTRY */
int main(){
    cfg.width=1280;cfg.height=720;cfg.fps=60;cfg.bitrate_kbps=12000;cfg.launch_cover_ms=5000;
    const char *titles[]={"Desktop","Steam Big Picture","Normal game"};
    for(int i=0;i<3;i++){
        begins=ends=presents=refreshes=0;task_was_cancelled=false;
        assert(stream_once(42,titles[i]));assert(begins==1 && ends==0 && refreshes==1 && presents==1 && !busy_draws);launch_end();
    }
    for(int profile=CONFIG_PROFILE_CRT;profile<=CONFIG_PROFILE_CRT_RETRO_240P;profile++)for(int status=-1;status<=1;status++) {
        config_select_factory(&cfg,profile);config saved=cfg;crt_status=status;task_was_cancelled=false;
        assert(stream_once(42,"CRT game") && active);
        assert(crt_note==(status!=1) && !memcmp(&cfg,&saved,sizeof(cfg)));launch_end();
    }
    config_select_factory(&cfg,CONFIG_PROFILE_SMOOTH);crt_status=0;task_was_cancelled=false;
    assert(stream_once(42,"Normal game") && !crt_note);launch_end();crt_status=1;
    cancel_refresh=true;task_was_cancelled=false;assert(!stream_once(42,"Game") && !active);cancel_refresh=false;
    fail_host=true;task_was_cancelled=false;assert(!stream_once(42,"Game") && !active && recovers==1);fail_host=false;
    pair_needed=true;task_was_cancelled=false;assert(stream_once(42,"Game") && pair_draws==1 && active);launch_end();
    pair_needed=pair_cancel=true;task_was_cancelled=false;assert(!stream_once(42,"Game") && !active && pair_draws==2);
    pair_needed=pair_failure=true;pair_cancel=false;task_was_cancelled=false;int prior=refreshes;assert(!stream_once(42,"Game") && !active && refreshes==prior+1);pair_failure=false;
    pair_needed=pair_cancel=false;task_was_cancelled=false;server.current_game=99;assert(!stream_once(42,"Game") && !active);
    // One-shot proof expires on app/operation/UUID/address/state/cancel drift.
    server_ok=server.paired=true;server.current_game=0;active=true;cancelled=false;
    strcpy(cfg.host_uuid,"pc-one");strcpy(server.uuid,"pc-one");strcpy(cfg.host,"10.0.0.1");strcpy(server.address,cfg.host);
    launch_validated_app=42;launch_validated_operation=task_generation+1;
    assert(launch_preflight_consume(42) && !launch_preflight_consume(42));
    for(int mode=0;mode<7;mode++){
        launch_validated_app=42;launch_validated_operation=task_generation+1;
        if(mode==0)launch_validated_app=99;
        if(mode==1)launch_validated_operation++;
        if(mode==2)strcpy(server.uuid,"pc-two");
        if(mode==3)strcpy(server.address,"10.0.0.2");
        if(mode==4)server_ok=false;
        if(mode==5)server.paired=false;
        if(mode==6)cancelled=true;
        assert(!launch_preflight_consume(42) && !launch_validated_operation);
        strcpy(server.uuid,cfg.host_uuid);strcpy(server.address,cfg.host);server_ok=server.paired=true;cancelled=false;
    }
    task_generation=0xffffffffu;launch_validated_operation=0;assert(!launch_preflight_consume(42));
    launch_end();task_generation=0;
    // The actual outer Play route starts one cover BEFORE preparation and
    // consumes its exact proof without another discovery/server refresh.
    server.current_game=0;begins=ends=refreshes=presents=0;
    stream(42,"Game");assert(begins==1 && ends==1 && refreshes==1 && preflights==1 && transports==1);
    config requested=cfg;preflight_reject=true;begins=ends=refreshes=presents=0;
    stream(42,"Game");assert(begins==1 && ends==1 && transports==1 && preflights==2 && !active && !memcmp(&requested,&cfg,sizeof(cfg)));
    puts("PASS: actual Desktop/Steam/game entry starts exactly one owner before discovery/HTTP, no busy overlay; cancel/offline/pairing/other-app exits; stereo retry retains owner");
}
'''
Path(sys.argv[1]).write_text(fixture.replace('/* BUSY */',function('static void draw_busy(')).replace('/* PREFLIGHT */',function('static bool launch_preflight_consume(')+'\n'+function('static int launch_selected_delay(')+'\n'+begin+'\n'+prefix).replace('/* ENTRY */',stream),encoding='utf-8')
