"""Exercise production identity ownership and per-PC pin state with simulated storage."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[2]
app = (root / 'src/app.c').read_text(encoding='utf-8')
gs = (root / 'src/gamestream.c').read_text(encoding='utf-8')
identity = app[app.index('static plat_thread *identity_worker;'):
               app.index('/* ------------------------------------------------------------ messages */')]
pins = gs[gs.index('static bool peer_path('):gs.index('static bool request(')]
onboarding = app[app.index("static void easy_connect(void)\n{"):app.index("/* Cold network operation:")]
pairing = app[app.index("static void do_pair_from(int line)\n{"):app.index("#define do_pair()")]
source = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <map>
#include <string>
#include "../src/wake.h"
#include "../src/input.h"

struct client_identity {};
enum crypto_identity_result { CRYPTO_IDENTITY_FAILED, CRYPTO_IDENTITY_MISSING,
    CRYPTO_IDENTITY_LOADED, CRYPTO_IDENTITY_GENERATED };
static client_identity identity;
static bool rng_ready=true,have_identity,gs_ok=true,paired_files,broken_files;
static bool task_was_cancelled,task_start_failed,aurora_direct_active,press_back;
static unsigned tick,app_entered_ms,reads,generations,publishes,joins,dialogs,cleanup;
struct plat_thread { void *(*fn)(void *); void *arg; };
static plat_thread pending;
#define B_FLAG 0x01
#define ICON_ERROR 0

static uint32_t plat_now_ms(){return tick;}
static int plat_atomic_load(volatile int *p){return *p;}
static void plat_atomic_store(volatile int *p,int n){*p=n;}
static void plat_log(const char*){}
static bool crypto_init(){return true;}
static int input_menu_pressed(){bool back=press_back;press_back=false;return back?B_FLAG:0;}
static void ui_draw_busy(const char*,const char*,uint32_t){}
static void ui_present(){}
static void message(int,const char*,const char*){dialogs++;}
static bool gs_init(client_identity*){publishes++;return gs_ok;}
static void crypto_free_identity(client_identity*){cleanup++;}
static crypto_identity_result crypto_load_identity(client_identity*,bool generate){
    reads++;
    if(broken_files)return CRYPTO_IDENTITY_FAILED;
    if(paired_files)return CRYPTO_IDENTITY_LOADED;
    if(!generate)return CRYPTO_IDENTITY_MISSING;
    generations++;paired_files=true;return CRYPTO_IDENTITY_GENERATED;
}
static plat_thread *plat_thread_start(void *(*fn)(void *),void *arg){
    assert(!pending.fn);pending={fn,arg};return &pending;
}
static void finish_worker(){
    assert(pending.fn);auto fn=pending.fn;pending.fn=NULL;fn(pending.arg);
}
static void plat_thread_join(plat_thread *p){assert(p==&pending && !pending.fn);joins++;}
static void plat_sleep_ms(unsigned ms){tick+=ms;finish_worker();}
/* IDENTITY */

struct gs_server {bool peer_known;char uuid[80];unsigned char peer[32];};
static std::map<std::string,std::string> files;
static unsigned writes;
static bool fail_write;
static int mbedtls_sha256_ret(const unsigned char *in,size_t len,unsigned char *out,int) {
    memset(out,0,32);for(size_t i=0;i<len;i++)out[i%32]^=in[i];return 0;
}
static void bytes_to_hex(const unsigned char *in,char *out,size_t len){
    const char hex[]="0123456789abcdef";
    while(len--){*out++=hex[*in>>4];*out++=hex[*in++&15];}
    *out=0;
}
static char *storage_read(const char *name,size_t *size){
    auto it=files.find(name);
    if(it==files.end()){errno=ENOENT;return NULL;}
    *size=it->second.size();char *out=(char*)malloc(*size+1);
    memcpy(out,it->second.data(),*size);out[*size]=0;return out;
}
static bool storage_write(const char *path,const void *data,size_t len){
    if(fail_write)return false;
    writes++;files[path]=std::string((const char*)data,len);return true;
}
/* PINS */

static const int UI_HOME=0;
static struct {bool paired;} server;
static bool host_chosen,pair_approved,pair_cancelled;
static unsigned pair_calls,library_calls;
static bool choose_pc(int page,bool guided){assert(page==UI_HOME && guided);return host_chosen;}
static void connection_note(const char*,const char*){}
static void do_pair(){++pair_calls;server.paired=pair_approved;task_was_cancelled=pair_cancelled;}
static void app_menu(){assert(server.paired && !task_was_cancelled);++library_calls;}
/* ONBOARDING */

enum gs_error_code {GS_ERROR_NONE,GS_ERROR_TIMEOUT,GS_ERROR_IDENTITY};
static enum gs_error_code test_error;
static const char *test_stage;
static bool server_ok,task_timed_out,test_refresh_fails;
static unsigned task_limit_ms,retry_refreshes,retry_attempts,retry_alerts;
static bool test_wait_pin;
static char retry_pins[2][5];
static char server_error[]="Test PC offline";
enum {HOST_PAIRING,UI_OPTION_ACTION,UI_OPTION_OPEN,A_FLAG=0x1000,UP_FLAG=1,DOWN_FLAG=2};
struct ui_setting {const char *label,*value,*help;};
struct pair_job {char pin[5];bool ok;};
static void discovery_pause(){}
static void task_state(int){}
static void crypto_random(void *data,size_t size){memset(data,5,size);}
static void *pair_task(void *){return NULL;}
static void draw_pair(void*,uint32_t){}
static void run_task(void *(*)(void *),void *ctx,void (*)(void*,uint32_t),void*)
{
    task_was_cancelled=false;
    pair_job *job=(pair_job*)ctx;
    assert(retry_attempts<2 && task_limit_ms==85000);
    strcpy(retry_pins[retry_attempts],job->pin);
    job->ok=retry_attempts++!=0;
    test_error=job->ok?GS_ERROR_NONE:GS_ERROR_TIMEOUT;
    test_stage=test_wait_pin?"PAIRING_WAIT_PIN":"PAIRING_VERIFY_TLS";
}
static const char *gs_error(){return "Test pairing failed";}
static gs_error_code gs_error_kind(){return test_error;}
static const char *gs_pairing_stage(){return test_stage;}
static void ui_draw_settings_options(const char*,const ui_setting*,const int*,int,int){}
static int wait_button(){return retry_alerts?B_FLAG:A_FLAG;}
static bool repair_selected_connection(){return false;}
static void connection_diagnosis_menu(){}
static bool forget_selected_host(){return false;}
static void pairing_help(){}
static void refresh_server(){retry_refreshes++;server_ok=!test_refresh_fails;}
static void connection_alert(const char*,const char*,const char*){retry_alerts++;}
/* PAIR_RETRY */

int main(){
    easy_connect();assert(!pair_calls && !library_calls);
    host_chosen=true;pair_cancelled=true;
    easy_connect();assert(pair_calls==1 && !library_calls);
    pair_cancelled=false;
    easy_connect();assert(pair_calls==2 && !library_calls);
    pair_approved=true;
    easy_connect();assert(pair_calls==3 && library_calls==1);
    easy_connect();assert(pair_calls==3 && library_calls==2);

    // Home only requests a load. Connecting during that read joins it first.
    assert(identity_start(false) && !have_identity && reads==0);
    assert(require_identity() && have_identity && reads==2 && generations==1 && publishes==1 && joins==2);
    assert(require_identity() && reads==2);
    have_identity=false;
    assert(identity_start(false));finish_worker();
    assert(!have_identity);identity_collect();
    assert(have_identity && generations==1 && joins==3);

    have_identity=false;broken_files=true;
    assert(!require_identity() && !have_identity && generations==1 && dialogs==1);
    broken_files=false;gs_ok=false;
    assert(!require_identity() && !have_identity && cleanup==1);
    gs_ok=true;
    assert(identity_start(false));
    press_back=true;assert(!require_identity() && task_was_cancelled && !have_identity);
    finish_worker();assert(require_identity() && have_identity && generations==1);

    server.paired=false; server_ok=true; test_wait_pin=true;
    do_pair_from(1);
    assert(retry_attempts==2 && retry_refreshes==0 && strcmp(retry_pins[0],retry_pins[1]));
    test_wait_pin=false;retry_attempts=0;
    do_pair_from(1);
    assert(retry_attempts==2 && retry_refreshes==1);
    test_refresh_fails=true;retry_attempts=0;
    do_pair_from(1);
    assert(retry_attempts==1 && retry_refreshes==2 && retry_alerts==1 && task_was_cancelled);

    gs_server pc={true,"saved-pc",{1}},other={true,"other-pc",{2}},loaded={};
    assert(gs_remember_peer(&pc) && gs_remember_peer(&other) && writes==2);
    assert(gs_remember_peer(&pc) && writes==2);
    assert(gs_use_saved_peer(&loaded,"SAVED-PC") && loaded.peer_known && loaded.peer[0]==1);
    assert(!peer_matches_record("saved-pc",other.peer));
    fail_write=true;assert(!gs_reset_saved_peer(pc.uuid) && peer_matches_record(pc.uuid,pc.peer));
    fail_write=false;assert(gs_reset_saved_peer(pc.uuid) && peer_matches_record(pc.uuid,other.peer));
    assert(gs_use_saved_peer(&loaded,pc.uuid) && !loaded.peer_known);
    assert(gs_use_saved_peer(&loaded,other.uuid) && loaded.peer_known && loaded.peer[0]==2);
    char path[36];assert(peer_path(pc.uuid,path) && strlen(path)+4<=42);
    files[path]="corrupt";assert(!gs_use_saved_peer(&loaded,pc.uuid) && !peer_matches_record(pc.uuid,pc.peer));
    puts("PASS: clean/paired startup, immediate Connect, cancellation, failure and retry, scoped pin rotation and corrupt trust storage.");
}
"""
Path(sys.argv[1]).write_text(source.replace('/* IDENTITY */', identity).replace('/* PINS */', pins)
                            .replace('/* ONBOARDING */', onboarding).replace('/* PAIR_RETRY */', pairing),
                            encoding='utf-8')
