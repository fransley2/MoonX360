/*
 * Moonlight's UI flow: splash, client identity, main menu, settings, pairing,
 * app grid with box art, and the streaming session. Shared by the libxenon
 * build and the Xbox 360 SDK build; platform specifics come from platform.h.
 *
 * Kept valid as both C99 and C++ (the SDK build compiles it as C++): explicit
 * casts from void*, no designated initialisers or compound literals.
 *
 * Slow operations (network requests, pairing, key generation) run in a
 * background thread while the UI keeps a spinner moving.
 */
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include "session_history.h"
#include "library_state.h"

#include <Limelight.h>

#include "crt_output.h"
#include "console_link.h"
#include "crt_resolutions.h"
#include "frame_pacing.h"
#include "platform.h"
#include "audio.h"
#include "config.h"
#include "ui_layout_geometry.h"
#include "aurora_launch.h"
#include "version_info.h"
#include "ui/design_system.h"
#ifdef _XBOX
#include "aurora_shortcuts.h"
#include "aurora_paths.h"
#include "app_catalog.h"
#include "file_explorer_app.h"
#include "update/update_service.h"
#endif
#include "app_list_cache.h"
#include "app_identity.h"
#include "performance.h"
#include "ui/host_hub.h"
#include "ui/actions.h"
#include "ui/hub_background.h"
#include "crypto.h"
#include "gamestream.h"
#include "http.h"
#include "input.h"
#include "settings_layout.h"
#include "adaptive_stream.h"
#include "stick_calibration.h"
#include "mdns.h"
#include "host_cache.h"
#include "connection_flow.h"
#include "phone_input.h"
#include "../third_party/qrcodegen/qrcodegen.h"
#include "product_features.h"
#define PROFILE_LINK_LOG(text) plat_log(text)
#include "profile_links.h"
#include "launch_cover.h"
#include "launch_settings.h"
#include "wake.h"
#include "home_art.h"
#include "video.h"
#include "ui/ui.h"
#include "ui/draw.h"
#include "ui/smart_keyboard.h"
#include "ui/image.h"
#include "ui/cover_cache.h"
#include "cover_disk.h"
#include "cover_decode.h"
#include "wallpaper.h"

#define MAX_APPS 64

static struct config cfg;
/* Effective interface language from the saved preference. Auto asks the
 * console every time it is applied (startup, reset, switching back to Auto);
 * a manual choice wins. The preference itself is never overwritten. */
static int apply_ui_language(void)
{
    int console_language=cfg.language==CONFIG_LANGUAGE_AUTO?plat_console_language():UI_XC_LANGUAGE_UNAVAILABLE;
    int effective=ui_language_resolve(cfg.language,console_language);
    ui_set_language(effective);
    return effective;
}
static bool aurora_direct_active;
static struct moonx_launch_data aurora_direct_data;
static const char *selected_profile_name(void);
static struct client_identity identity;
static struct gs_server server;
static bool have_identity;
static bool rng_ready;
static uint32_t app_entered_ms;
static bool server_ok;
static char server_error[200];

/* App list of the current host, kept for names and box art. */
static struct gs_app apps[MAX_APPS];
static uint32_t *app_art[MAX_APPS]; /* views into bounded stable-key cache */
static plat_thread *art_worker;
static uint32_t art_generation[MAX_APPS];
static int app_count;
static struct app_list_cache app_cache;

static struct session_history session_history;
static struct library_favorites favorites;
static bool history_save_failed;
#ifdef _XBOX
static uint32_t auto_live_duration_ms = 0;
#endif
static void history_menu(void);
static void advisor_menu(void);
static int settings_initial_group=-1;
static int navigation_pending=-1;
/* Active only while settings own the controller; nested dialogs unwind on tab changes. */
static int settings_navigation_page=-1;
static void host_options_menu(void);
static void *quit_task(void *arg);
static void hosts_menu(int page);
static void manage_host(void);
static bool host_details(void);
static bool recover_host_ui(void);
static bool forget_selected_host(void);
#ifdef _XBOX
static bool mpeg2_host_missing;
#endif
static const char *host_key(void);
static int selected_host_index(void);
static const char *host_alias(void);
static const char *host_display_name(void);
static const char *host_saved_identity(void);
static unsigned profile_label_revision;
static const char *game_profile_label(int id);
static void game_profile_menu(int id);
static void cycle_game_profile(int id,int direction);
static bool wake_host(void);
static struct home_art_cache home_art;
static void ui_memory_menu(void);
static void network_diagnostics_menu(void);
static void connection_diagnosis_menu(void);
static void connection_alert(const char *title,const char *reason,const char *detail);
static void pairing_help(void);
static bool repair_selected_connection(void);
static void easy_connect(void);
static bool wallpaper_load_poll(void);
#ifdef _XBOX
static void wallpaper_load_discard(void);
#endif
static bool forget_selected_host(void);
static void latency_diagnostics_menu(void);
static void launch_defaults_menu(void);
#ifdef _XBOX
static void aurora_integration_menu(void);
static void artwork_cache_menu(void);
#endif
static bool startup_hub;
static bool tab_key(int key,int page)
{
    if(!(key&(LB_FLAG|RB_FLAG)))return false;
    /* Shoulder navigation follows the four destinations drawn on every menu.
     * Stream controls remain available from Home and Settings. */
    static const int destinations[]={UI_HOME,UI_LIBRARY,UI_PAGE_COUNT,UI_SETTINGS};
    if(startup_hub || cfg.home_layout==CONFIG_HOME_HOST_HUB) {
        /* PCs / Library / Settings: the Hub is the only PC screen. */
        static const int merged[]={UI_HOME,UI_LIBRARY,UI_SETTINGS};
        int m=page==UI_LIBRARY?1:page==UI_HOME||page==UI_PAGE_COUNT?0:2;
        m=(m+(key&LB_FLAG?2:1))%3;navigation_pending=merged[m];return true;
    }
    int index=page==UI_HOME?0:page==UI_LIBRARY?1:page==UI_PAGE_COUNT?2:3;
    index=(index+(key&LB_FLAG?3:1))%4;
    navigation_pending=destinations[index];return true;
}

/* ------------------------------------------------------------ input */

#ifdef _XBOX
#ifdef __cplusplus
extern "C"
#endif
bool gfx_ui_present_pending(void);
#include "ui/present_stats.h"
#ifdef __cplusplus
extern "C"
#endif
void gfx_ui_present_stats(struct ui_present_stats *out);
#endif
/* Menu presentation: attempts vs frames that reached the display vs skips by
 * reason, and how long a pending redraw took to recover (Guide, fences). */
static void cl_log(const char *fmt, ...);
static void log_present_stats(const char *where)
{
#ifdef _XBOX
    struct ui_present_stats s;gfx_ui_present_stats(&s);
    cl_log("[PRESENT] where=%s attempts=%u submitted=%u skipped=%u system_ui=%u not_ready=%u fence=%u alloc=%u upload=%u drawn_hidden=%u recoveries=%u last_recovery_ms=%u max_recovery_ms=%u pending=%d\n",
        where,s.attempts,s.outcome[UI_PRESENT_SUBMITTED],ui_present_skipped_total(&s),s.outcome[UI_PRESENT_SKIP_SYSTEM_UI],
        s.outcome[UI_PRESENT_SKIP_NOT_READY],s.outcome[UI_PRESENT_SKIP_FENCE],s.outcome[UI_PRESENT_SKIP_ALLOC],
        s.outcome[UI_PRESENT_SKIP_UPLOAD],s.outcome[UI_PRESENT_DRAWN_HIDDEN],s.recoveries,s.last_recovery_ms,s.max_recovery_ms,s.pending);
#else
    (void)where;
#endif
}

static int wait_button(void)
{
    int b;
    if(settings_navigation_page>=0 && navigation_pending>=0)return B_FLAG;

    while ((b = input_menu_pressed()) == 0) {
#ifdef _XBOX
        if (ui_focus_tick(plat_now_ms()) || gfx_ui_present_pending())
            ui_present();
#endif
        plat_sleep_ms(8);
    }
    if(settings_navigation_page>=0 && tab_key(b,settings_navigation_page))return B_FLAG;
    return b;
}

/* ------------------------------------------------------------ background tasks */

struct task {
    void *(*fn)(void *);
    void *arg;
    void *ret;
    volatile int done;
    uint32_t started_ms,finished_ms;
};

static void *task_entry(void *p)
{
    struct task *t = (struct task *)p;

    t->started_ms=plat_now_ms();t->ret = t->fn(t->arg);t->finished_ms=plat_now_ms();
    plat_atomic_store(&t->done,1);
    return NULL;
}

struct busy_view {
    const char *title;
    char message[200];
};

/* Set once video owns the screen, so the busy screen stops drawing. */
static volatile bool ui_suspended;
static const char *home_key(void);
static void art_drain(void);
static void remember_played_art(int id);
static void stop_art_loader(plat_thread **loader);
static void art_pause(bool pause);
#ifdef _XBOX
static volatile int launch_handoff,launch_handoff_failed;
static bool launch_connecting;
static struct ui_app launch_app;
static uint32_t launch_ui_started;
static char launch_pair_pin[5];
static void launch_drop_art(void);
static void art_launch_tick(void);
static void art_launch_begin(int id);
static void art_pause(bool pause);

static void draw_launch(void *ctx,uint32_t t)
{(void)ctx;(void)t; /* Status is published by the actual connection callbacks. */}
#endif
static unsigned task_generation,session_generation;
static bool task_start_failed;
static volatile int task_cancel,task_phase;
static bool task_was_cancelled,task_timed_out,task_interrupt_transport;
static unsigned task_limit_ms=30000;
static void task_state(int state){plat_atomic_store(&task_phase,state);}

static void message(int icon,const char *title,const char *body);

/* Runs fn(arg) in a background thread and animates draw(ctx, t) until it finishes. */
static void *run_task(void *(*fn)(void *), void *arg, void (*draw)(void *ctx, uint32_t t), void *ctx)
{
    struct task t;
    plat_thread *th;
    uint32_t begun=plat_now_ms(),next_draw=begun+16;

    unsigned operation=++task_generation;
    unsigned limit=task_limit_ms;task_limit_ms=30000;
    task_start_failed=false;task_was_cancelled=false;task_timed_out=false;plat_atomic_store(&task_cancel,0);
    gs_set_request_cancel(&task_cancel);
    char operation_log[128];snprintf(operation_log,sizeof(operation_log),"[OP] begin generation=%u cancel=0 limit=%u\n",operation,limit);plat_log(operation_log);
    t.fn = fn;
    t.arg = arg;
    t.ret = NULL;
    t.done = false;
    th = plat_thread_start(task_entry, &t);
    if (th == NULL) {
        task_start_failed=true;gs_set_request_cancel(NULL);
        message(ICON_ERROR,"Background task unavailable","The operation was not started. Free resources and try again.");
        return NULL;
    }
    while (!plat_atomic_load(&t.done)) {
        uint32_t now=plat_now_ms();
        int key=input_menu_pressed();
        if(!plat_atomic_load(&task_cancel) && ((key&B_FLAG) || now-begun>=limit)) {
            plat_atomic_store(&task_cancel,1);task_state(HOST_CANCELLING);art_pause(true);
            if(key&B_FLAG)task_was_cancelled=true;else task_timed_out=true;
            next_draw=now;
        }
        if(plat_atomic_load(&task_cancel) && task_interrupt_transport)LiInterruptConnection();
#ifdef _XBOX
        if(launch_active()) {
            if(!aurora_direct_active)art_launch_tick();
            launch_command(plat_atomic_load(&task_cancel)!=0,(key&X_FLAG)!=0);
            if(launch_cancelled() && launch_connecting)LiInterruptConnection();
            if(plat_atomic_load(&launch_handoff)==1) {
                /* Same launch clock/textures survive the ownership transfer. */
                plat_release_menu_textures();launch_drop_art();
                ui_suspended=true;plat_atomic_store(&launch_handoff,2);
            }
        }
#endif
        if (!ui_suspended && (int32_t)(now-next_draw)>=0) {
            draw(ctx, now);
#ifdef _XBOX
            if(launch_active())launch_present();else
#endif
            ui_present();
#ifdef _XBOX
            next_draw=now+16;
#else
            next_draw=now+40;
#endif
        }
        if(!plat_atomic_load(&t.done))plat_sleep_ms(4);
    }
    plat_thread_join(th);
    gs_set_request_cancel(NULL);task_state(HOST_IDLE);
    uint32_t total=plat_now_ms()-begun,worker=t.finished_ms-t.started_ms;
    char timing[192];snprintf(timing,sizeof(timing),"[NET] run_task total: %u ms; worker %u ms; dispatch %u ms; return/UI %u ms; generation=%u cancel=%d timeout=%d\n",
        total,worker,t.started_ms-begun,total-(t.finished_ms-begun),operation,task_was_cancelled,task_timed_out);plat_log(timing);
    return t.ret;
}

static void draw_busy(void *ctx, uint32_t t)
{
    struct busy_view *v = (struct busy_view *)ctx;
    int phase=plat_atomic_load(&task_phase);
#ifdef _XBOX
    if(launch_active()){launch_set_status(phase==HOST_CANCELLING?LAUNCH_CANCELLING:
        phase==HOST_FETCHING_APPS || phase==HOST_SWITCHING?LAUNCH_PREPARING:LAUNCH_RESOLVING);return;}
#endif
    ui_draw_busy(v->title,phase!=HOST_IDLE?host_phase_text(phase):v->message[0]?v->message:"B cancels.",t);
}

static void *run_busy(const char *title, const char *message, void *(*fn)(void *), void *arg)
{
    struct busy_view v;

    v.title = title;
    v.message[0] = '\0';
    if (message)
        snprintf(v.message, sizeof(v.message), "%s", message);
    void *ret = run_task(fn, arg, draw_busy, &v);
    {char task_line[160];snprintf(task_line,sizeof(task_line),"[TASK] busy title=%s\n",title?title:"");plat_log(task_line);}
    return ret;
}

/* The menu owns the worker handle and publishes readiness after joining it.
 * Demand-driven generation with progress follows Moonlight360 v0.4.1
 * (everythings-gonna-be-alright, app/src/session.c, open_client/session_start). */
static plat_thread *identity_worker;
static struct identity_job {
    bool allow_generation;
    enum crypto_identity_result result;
    volatile int done;
} identity_job;

static void startup_log(const char *event, uint32_t at)
{
    char line[160];
    snprintf(line, sizeof(line), "[STARTUP] %s tick_ms=%u app_elapsed_ms=%u\n",
             event, at, at-app_entered_ms);
    plat_log(line);
}

static void *identity_task(void *arg)
{
    struct identity_job *job = (struct identity_job *)arg;
    uint32_t start = plat_now_ms();
    enum crypto_identity_result result = crypto_load_identity(&identity, job->allow_generation);
    if ((result == CRYPTO_IDENTITY_LOADED || result == CRYPTO_IDENTITY_GENERATED) && !gs_init(&identity)) {
        crypto_free_identity(&identity);
        result = CRYPTO_IDENTITY_FAILED;
    }
    const char *outcome = result == CRYPTO_IDENTITY_LOADED ? "loaded" :
                          result == CRYPTO_IDENTITY_GENERATED ? "generated" :
                          result == CRYPTO_IDENTITY_MISSING ? "missing" : "failed";
    uint32_t end = plat_now_ms();
    char line[200];
    snprintf(line, sizeof(line),
             "[STARTUP] identity mode=%s result=%s start_app_ms=%u end_app_ms=%u worker_ms=%u\n",
             job->allow_generation ? "connect" : "load-only", outcome,
             start-app_entered_ms, end-app_entered_ms, end-start);
    plat_log(line);
    job->result = result;
    plat_atomic_store(&job->done, 1);
    return NULL;
}

static bool identity_start(bool allow_generation)
{
    identity_job.allow_generation = allow_generation;
    plat_atomic_store(&identity_job.done, 0);
    identity_worker = plat_thread_start(identity_task, &identity_job);
    if (!identity_worker)
        startup_log("identity worker unavailable", plat_now_ms());
    return identity_worker != NULL;
}

static void identity_collect(void)
{
    if (!identity_worker || !plat_atomic_load(&identity_job.done))
        return;
    plat_thread_join(identity_worker);
    identity_worker = NULL;
    have_identity = identity_job.result == CRYPTO_IDENTITY_LOADED ||
                    identity_job.result == CRYPTO_IDENTITY_GENERATED;
}

static bool require_identity(void)
{
    identity_collect();
    if (have_identity)
        return true;
    task_was_cancelled = false;
    task_start_failed = false;
    if (!rng_ready)
        rng_ready = crypto_init();

    if (rng_ready && (identity_worker || identity_start(true))) {
        for (;;) {
            if (input_menu_pressed() & B_FLAG) {
                /* The worker may finish saving locally. This action sends no
                 * host requests and a retry joins the same pending worker. */
                task_was_cancelled = true;
                return false;
            }
            identity_collect();
            if (have_identity)
                return true;
            if (!identity_worker) {
                if (identity_job.result != CRYPTO_IDENTITY_MISSING || !identity_start(true))
                    break;
            }
            uint32_t now = plat_now_ms();
            ui_draw_busy("Preparing client certificate",
                         identity_job.allow_generation ?
                         "Setting up this console for connections. First-time setup can take a moment. B goes back." :
                         "Loading this console's saved certificate. B goes back.", now);
            ui_present();
            plat_sleep_ms(16);
        }
    }
    task_start_failed = true;
    if (!aurora_direct_active)
        message(ICON_ERROR, "Couldn't prepare client certificate",
                rng_ready ? "Check storage and the client certificate files, then try Connect again." :
                            "The random number generator couldn't be seeded. Try Connect again.");
    return false;
}

/* ------------------------------------------------------------ messages */

static void message(int icon, const char *title, const char *body)
{
#ifdef _XBOX
    if(launch_active())launch_end();
#endif
    ui_draw_message(icon, title, body);
    ui_present();
    while (!(wait_button() & (A_FLAG | B_FLAG)))
        ;
}

/* ------------------------------------------------------------ host state */

static const char *app_name(int id)
{
    int i;

    for (i = 0; i < app_count; i++)
        if (apps[i].id == id)
            return apps[i].name;
    for(i=0;i<session_history.count;i++)
        if(session_history.records[i].app_id==id && !strcmp(session_history.records[i].host,host_key()))
            return session_history.records[i].app;
    return NULL;
}

static struct ui_host host_view(void)
{
    static char detail[220], running[80];
    struct ui_host h;

    h.name = host_display_name();
    h.address = cfg.host;
    h.state = HOST_UNKNOWN;
    h.running_app = NULL;
    h.detail = NULL;
    if (!cfg.host[0])
        return h;
    if (!server_ok) {
        h.state = HOST_OFFLINE;
        h.detail = server_error[0] ? server_error : NULL;
        return h;
    }
    h.name = host_alias()?host_alias():server.hostname;
    h.state = server.paired ? HOST_PAIRED : HOST_UNPAIRED;
    if (server.current_game) {
        const char *n = app_name(server.current_game);
        snprintf(running, sizeof(running), "%s", n ? n : "A game or app");
        h.running_app = running;
    }
    snprintf(detail, sizeof(detail), "%s %s", server.is_nvidia ? "GeForce Experience" : "GameStream host",
             server.app_version);
    h.detail = detail;
    return h;
}

static unsigned short host_port(const char *ip);
static void remember_server(const struct gs_server *srv);
static void host_offline(const char *ip);

struct refresh_job {
    struct gs_server result;
    char ip[64],uuid[80],error[200];unsigned short port;
    bool ok,mismatch,discovery,identity_failed;
};
static bool refresh_probe(struct refresh_job *j,const char *ip,unsigned short port,unsigned ms)
{
    struct gs_server candidate;memset(&candidate,0,sizeof(candidate));
    bool ok=gs_wake_probe(&candidate,ip,port,(int)ms,&task_cancel);
    if(ok && j->uuid[0] && !wake_identity(j->uuid,candidate.uuid)){j->mismatch=true;ok=false;}
    if(ok){j->result=candidate;j->result.wake_cancel=NULL;return true;}
    gs_server_free(&candidate);return false;
}
static void *refresh_task(void *arg)
{
    struct refresh_job *j=(struct refresh_job*)arg;
    task_state(HOST_PROBING);
    char address[64];
    bool found=http_resolve_host(j->ip,address,&task_cancel) && refresh_probe(j,address,j->port,HOST_PROBE_MS);
    /* One shared LAN query. Names, TXT labels and MACs never authenticate a PC.
     * Legacy records without UUID cannot safely follow an address change. */
    if(!found && j->uuid[0] && j->discovery && !plat_atomic_load(&task_cancel)) {
        task_state(HOST_FINDING);
        struct mdns_state scan;memset(&scan,0,sizeof(scan));
        struct mdns_candidate tried[MDNS_MAX];int tried_count=0;
        uint32_t deadline=plat_now_ms()+HOST_DISCOVERY_MS,next_query=0;
        if(mdns_open()) {
            mdns_send(MDNS_SERVICE,12);
            while(!found && !plat_atomic_load(&task_cancel) && host_remaining(plat_now_ms(),deadline,HOST_DISCOVERY_MS)) {
                mdns_poll(&scan);uint32_t now=plat_now_ms();
                if(!next_query || (int32_t)(now-next_query)>=0) {
                    mdns_send(MDNS_SERVICE,12);
                    for(int i=0;i<MDNS_MAX;i++)if(scan.services[i].ptr) {
                        struct mdns_service *v=scan.services+i;
                        mdns_send(v->target[0]?v->target:v->instance,v->target[0]?1:33);
                    }
                    next_query=now+1000;
                }
                struct mdns_candidate candidates[MDNS_MAX];int n=mdns_candidates(&scan,candidates,MDNS_MAX);
                for(int i=0;i<n && !found && !plat_atomic_load(&task_cancel);i++) {
                    bool seen=false;for(int k=0;k<tried_count;k++)if(tried[k].port==candidates[i].port && !strcmp(tried[k].ip,candidates[i].ip))seen=true;
                    unsigned left=host_remaining(plat_now_ms(),deadline,800);
                    if(seen || !left || tried_count>=MDNS_MAX)continue;
                    tried[tried_count++]=candidates[i];
                    found=refresh_probe(j,candidates[i].ip,candidates[i].port,left);
                }
                if(!found)plat_sleep_ms(10);
            }
        }
        mdns_close();
    }
    if(found && !plat_atomic_load(&task_cancel)) {
        char ip[64],uuid[80];strcpy(ip,j->result.address);strcpy(uuid,j->result.uuid);
        unsigned short port=j->result.http_port,secure_port=j->result.https_port;
        gs_server_free(&j->result);memset(&j->result,0,sizeof(j->result));j->result.https_port=secure_port;
        task_state(HOST_AUTHENTICATING);
        j->result.cancel=&task_cancel;
        if(!gs_use_saved_peer(&j->result,uuid)) {
            j->identity_failed=true;
        } else {
            j->ok=gs_server_info_port(&j->result,ip,port,HOST_AUTH_MS);
            j->identity_failed=!j->ok && gs_error_kind()==GS_ERROR_IDENTITY;
        }
        /* Check again on the authenticated response, before publishing endpoint. */
        if(j->ok && uuid[0] && !wake_identity(uuid,j->result.uuid)){j->ok=false;j->mismatch=true;}
    }
    if(!j->ok)snprintf(j->error,sizeof(j->error),"%s",j->identity_failed?
        "This PC's saved certificate could not be verified.":j->mismatch?
        "The address belongs to a different PC. Its identity was rejected.":
        j->uuid[0]?"We couldn't find this PC on the local network.":
        "This legacy host has no saved server identity. Reconnect at its known address or choose the PC in Hosts to upgrade it.");
    return NULL;
}
static bool connection_identity_failed;
static bool connection_uuid_changed;
static void refresh_server_at(unsigned short port,bool confirm_legacy)
{
    connection_identity_failed=connection_uuid_changed=false;
    if(!cfg.host[0]){server_ok=false;return;}
    if(!require_identity()){server_ok=false;return;}
#ifdef _XBOX
    if(aurora_direct_active)plat_direct_launch_stage("host network resolve begin");
#endif
    struct refresh_job job;memset(&job,0,sizeof(job));
    snprintf(job.ip,sizeof(job.ip),"%s",cfg.host);snprintf(job.uuid,sizeof(job.uuid),"%s",host_saved_identity());
    job.port=port;job.discovery=aurora_direct_active || cfg.mdns_discovery;
    struct ui_host view=host_view();char title[128];
    snprintf(title,sizeof(title),ui_translate("Connecting to %s"),view.name && *view.name?view.name:ui_translate("PC"));
    server_ok=false;server_error[0]=0;
    run_busy(title,NULL,refresh_task,&job);
    connection_identity_failed=job.identity_failed;
    connection_uuid_changed=job.mismatch;
    if(confirm_legacy && job.ok && !job.uuid[0] && job.result.uuid[0] && !task_was_cancelled) {
        /* Old files have no server binding to authenticate against. A client
         * certificate may be paired with several PCs, so require one explicit
         * confirmation instead of assigning history/pairing to a reused IP. */
        struct ui_setting rows[]={{"Cancel","Back","Keep the existing saved record."},
            {"Confirm this PC",job.result.hostname[0]?job.result.hostname:"Streaming PC",job.result.uuid}};
        int choice=0;
        for(;;){ui_draw_settings_page("Confirm saved PC identity",rows,2,choice);ui_present();int key=wait_button();
            if(key&B_FLAG){job.ok=false;task_was_cancelled=true;break;}
            if(key&(UP_FLAG|DOWN_FLAG))choice=!choice;
            if(key&A_FLAG){if(!choice){job.ok=false;task_was_cancelled=true;}break;}}
    }
    if(job.ok && !task_was_cancelled && !task_timed_out && !task_start_failed) {
        if(job.result.paired && job.result.peer_known && !gs_remember_peer(&job.result))
            plat_log("[PAIR] legacy certificate pin could not be saved\n");
        gs_server_free(&server);server=job.result;memset(&job.result,0,sizeof(job.result));
        server.wake_cancel=NULL;server.cancel=NULL;server.info_timeout_ms=0;
        server.info.address=server.address;server.info.serverInfoAppVersion=server.app_version;
        server.info.serverInfoGfeVersion=server.gfe_version;server.info.rtspSessionUrl=server.rtsp_session_url;
        /* Selected identity is authoritative even when an old cache entry is missing. */
        bool cfg_changed=strcmp(cfg.host,server.address)!=0 || (server.uuid[0] && strcmp(cfg.host_uuid,server.uuid)!=0);
        snprintf(cfg.host,sizeof(cfg.host),"%s",server.address);
        if(server.uuid[0])snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",server.uuid);
        server_ok=true;remember_server(&server);if(!aurora_direct_active && cfg_changed)config_save(&cfg);
        if(aurora_direct_active){plat_log("[Aurora] host resolved\n");
#ifdef _XBOX
            plat_direct_launch_stage("host network resolved");
#endif
        }
    } else {
#ifdef _XBOX
        if(aurora_direct_active)plat_direct_launch_stage("host network resolve failed");
#endif
        host_offline(job.ip);
        snprintf(server_error,sizeof(server_error),"%s",task_start_failed?"Background task unavailable":task_was_cancelled?"Connection cancelled":task_timed_out?"Connection timed out":job.error);
    }
    gs_server_free(&job.result);
}
static void refresh_server(void)
{
    refresh_server_at(host_port(cfg.host),true);
}

/* Menu-only discovery. A single worker validates candidates; UI owns all cache/socket writes.
 * Leaving Home drains the worker with a responsive screen before ANY foreground gs_* call.
 * Streaming and Library therefore have no discovery worker, UDP polling or cache writes. */
static struct host_cache hosts;
static struct game_bindings game_bindings;
static char library_query[CONFIG_PROFILE_NAME_BYTES];
static int selected_host_index(void)
{
    for(int i=0;i<hosts.count;i++)if(cfg.host_uuid[0]?wake_identity(cfg.host_uuid,hosts.hosts[i].uuid):!strcmp(hosts.hosts[i].ip,cfg.host))return i;
    return -1;
}
static const char *host_alias(void)
{int i=selected_host_index();return i>=0 && hosts.hosts[i].alias[0]?hosts.hosts[i].alias:NULL;}
static const char *host_saved_identity(void)
{
    if(cfg.host_uuid[0])return cfg.host_uuid;
    const char *uuid="";int matches=0;
    for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,cfg.host)){matches++;uuid=hosts.hosts[i].uuid;}
    /* Recover a missing selection binding only from one unambiguous saved
     * endpoint record; names and another PC at the same IP are insufficient. */
    return matches==1?uuid:"";
}
static const char *host_display_name(void)
{
    int i=selected_host_index();if(i>=0){const struct cached_host *h=hosts.hosts+i;return h->alias[0]?h->alias:h->name[0]?h->name:"Your streaming PC";}
    return "Your streaming PC";
}
static const char *game_profile_label(int id)
{
    static char label[160];int index=binding_find(&game_bindings,host_key(),id);
    if(index<0)return selected_profile_name();
    const char *token=game_bindings.items[index].profile;
    const char *name=!strncmp(token,"user:",5)?token+5:ui_translate(config_preset_name(atoi(token+8)));
    snprintf(label,sizeof(label),"%s",name);return label;
}
static const char *host_key(void)
{
    static char key[96];const char *uuid=cfg.host_uuid;
    int index=selected_host_index();if(!*uuid && index>=0)uuid=hosts.hosts[index].uuid;
    if(*uuid){snprintf(key,sizeof(key),"uuid:%s",uuid);for(char *p=key;*p;p++)if(*p>='A'&&*p<='Z')*p+='a'-'A';return key;}
    return cfg.host;
}
static const char *host_label(const char *key)
{
    for(int i=0;i<hosts.count;i++) {
        const struct cached_host *h=hosts.hosts+i;
        if(!strcmp(key,h->ip) || (!strncmp(key,"uuid:",5) && h->uuid[0] && wake_identity(h->uuid,key+5)))return h->alias[0]?h->alias:h->name[0]?h->name:h->ip;
    }
    return key;
}
static void migrate_host_records(const char *ip,const char *key)
{
    if(!strcmp(ip,key))return;bool history_changed=false,favorites_changed=false,bindings_changed=false;
    for(int i=0;i<session_history.count;i++)if(!strcmp(session_history.records[i].host,ip)){history_text(session_history.records[i].host,96,key);history_changed=true;}
    for(int i=0;i<favorites.count;i++)if(!strcmp(favorites.entries[i].host,ip)) {
        if(library_favorite_has(&favorites,key,favorites.entries[i].id)){memmove(favorites.entries+i,favorites.entries+i+1,(--favorites.count-i)*sizeof(favorites.entries[0]));i--;}
        else history_text(favorites.entries[i].host,96,key);favorites_changed=true;
    }
    for(int i=0;i<game_bindings.count;i++)if(!strcmp(game_bindings.items[i].host,ip)) {
        if(binding_find(&game_bindings,key,game_bindings.items[i].app)>=0){memmove(game_bindings.items+i,game_bindings.items+i+1,(--game_bindings.count-i)*sizeof(game_bindings.items[0]));i--;}
        else strcpy(game_bindings.items[i].host,key);bindings_changed=true;
    }
    if(history_changed){char text[SESSION_HISTORY_BYTES];size_t n=history_encode(&session_history,text,sizeof(text));if(n)storage_write("sessions.tsv",text,n);}
    if(favorites_changed){char text[8192];size_t n=library_favorites_encode(&favorites,text,sizeof(text));if(n)storage_write("favorites.tsv",text,n);}
    if(bindings_changed && !game_bindings.read_only){char text[8192];size_t n=bindings_encode(&game_bindings,text,sizeof(text));if(n)storage_write("game-bindings.tsv",text,n);}
}
static struct mdns_state dns;
static plat_thread *probe_thread;
static struct {
    struct gs_server result;
    char ip[64];unsigned short port;
    bool ok;volatile int done,cancel;
} probe;
static uint32_t next_discovery,next_resolve,next_socket_retry,next_dns_poll;
static int discovery_round,resolve_cursor;
static bool host_cache_save_failed,mdns_ready;
static struct {char ip[64];unsigned short port;uint32_t checked;bool used;} attempts[32];

static void host_offline(const char *ip)
{
    for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,ip)) {hosts.hosts[i].online=false;hosts.hosts[i].paired=false;}
}
static void save_hosts(void)
{
    char text[8192];size_t n=host_cache_encode(&hosts,text,sizeof(text));
    host_cache_save_failed=(!n && hosts.count!=0) || !storage_write("hosts.tsv",text,n);
}
static unsigned short host_port(const char *ip)
{
    int selected=selected_host_index();if(selected>=0 && !strcmp(ip,cfg.host))return hosts.hosts[selected].port;
    for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,ip))return hosts.hosts[i].port;
    return 47989;
}
static void *probe_task(void *arg)
{
    (void)arg;
    probe.result.cancel=&probe.cancel;
    probe.ok=gs_server_info_port(&probe.result,probe.ip,probe.port,1200);
    plat_atomic_store(&probe.done,1);return NULL;
}
static void remember_server(const struct gs_server *srv)
{
    struct cached_host h;memset(&h,0,sizeof(h));
    snprintf(h.uuid,sizeof(h.uuid),"%s",srv->uuid);snprintf(h.name,sizeof(h.name),"%s",srv->hostname);
    snprintf(h.ip,sizeof(h.ip),"%s",srv->address);h.port=srv->http_port;h.online=true;h.paired=srv->paired;
    time_t seen=time(NULL);h.last_seen=seen>0?(uint32_t)seen:0;h.pairing_saved=srv->paired;
    snprintf(h.mac,sizeof(h.mac),"%s",srv->mac);
    for(int i=0;i<hosts.count;i++) {
        struct cached_host *e=hosts.hosts+i;
        bool match=h.uuid[0]?(e->uuid[0] && wake_identity(e->uuid,h.uuid)):(!e->uuid[0] && !strcmp(e->ip,h.ip));
        if(match && e->port==h.port && e->paired==h.paired && e->pairing_saved==h.pairing_saved &&
           !strcmp(e->ip,h.ip) && !strcmp(e->name,h.name) && (!h.mac[0] || !strcmp(e->mac,h.mac))) {
            e->online=true;e->last_seen=h.last_seen;
            return;
        }
    }
    char previous[64]="";
    for(int i=0;i<hosts.count;i++)if(h.uuid[0] && hosts.hosts[i].uuid[0] && wake_identity(hosts.hosts[i].uuid,h.uuid))snprintf(previous,sizeof(previous),"%s",hosts.hosts[i].ip);
    int index=host_cache_upsert(&hosts,&h);
    if(index>=0 && h.uuid[0]) {
        char key[96];snprintf(key,sizeof(key),"uuid:%s",h.uuid);for(char *p=key;*p;p++)if(*p>='A'&&*p<='Z')*p+='a'-'A';
        int same_address=0;for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,h.ip))same_address++;
        if(same_address<=1)migrate_host_records(h.ip,key);if(previous[0] && same_address<=1)migrate_host_records(previous,key);
        if(!cfg.host_uuid[0] && !strcmp(cfg.host,h.ip)){strcpy(cfg.host_uuid,h.uuid);config_save(&cfg);}
        if(previous[0] && !strcmp(cfg.host,previous) && strcmp(previous,h.ip) && wake_identity(cfg.host_uuid,h.uuid)){snprintf(cfg.host,sizeof(cfg.host),"%s",h.ip);config_save(&cfg);}
    }
    save_hosts();
}
static bool discovery_collect(void)
{
    if(!probe_thread || !plat_atomic_load(&probe.done))return false;
    plat_thread_join(probe_thread);probe_thread=NULL;
    if(plat_atomic_load(&probe.cancel)){gs_server_free(&probe.result);return false;}
    if(probe.ok) {
        for(int i=0;i<hosts.count;i++)if(!probe.result.paired && probe.result.uuid[0] &&
           wake_identity(hosts.hosts[i].uuid,probe.result.uuid) && strcmp(hosts.hosts[i].ip,probe.ip)) {
            /* A plain advertisement cannot move a previously saved PC. */
            gs_server_free(&probe.result);return false;
        }
        for(int i=0;i<hosts.count;i++)if(!hosts.hosts[i].uuid[0] && !strcmp(hosts.hosts[i].ip,probe.ip)) {
            /* A legacy IP alone does not authorize moving any saved history
             * or pairing, including PCs other than the active selection. */
            if(!strcmp(cfg.host,probe.ip)){server_ok=false;snprintf(server_error,sizeof(server_error),"Select this PC to confirm its server identity.");}
            gs_server_free(&probe.result);return true;
        }
        remember_server(&probe.result);
        if(!strcmp(cfg.host,probe.ip) && (!cfg.host_uuid[0] || wake_identity(cfg.host_uuid,probe.result.uuid))) {
            gs_server_free(&server);server=probe.result;memset(&probe.result,0,sizeof(probe.result));
            /* Published host metadata must never retain a finished worker token. */
            server.cancel=NULL;server.wake_cancel=NULL;
            server.info.address=server.address;server.info.serverInfoAppVersion=server.app_version;
            server.info.serverInfoGfeVersion=server.gfe_version;server.info.rtspSessionUrl=server.rtsp_session_url;
            server.info_timeout_ms=0;server_ok=true;server_error[0]=0;plat_milestone(MS_HOST_ONLINE);
        } else if(!strcmp(cfg.host,probe.ip) && cfg.host_uuid[0]) {
            server_ok=false;snprintf(server_error,sizeof(server_error),"%s","The PC at this IP has a different identity. Choose the intended PC again in Hosts.");
        }
    } else {
        host_offline(probe.ip);
        if(!strcmp(cfg.host,probe.ip)) {server_ok=false;snprintf(server_error,sizeof(server_error),"Host offline");}
    }
    gs_server_free(&probe.result);return true;
}
static void discovery_pause(void)
{
    mdns_close();mdns_ready=false;
    plat_atomic_store(&probe.cancel,1);
    uint32_t last=0;
    while(probe_thread && !plat_atomic_load(&probe.done)) {
        uint32_t now=plat_now_ms();
        if(now-last>=40) {
#ifdef _XBOX
            if(launch_active()){launch_set_status(LAUNCH_RESOLVING);launch_present();}else
#endif
            {ui_draw_busy("Checking host",NULL,now);ui_present();}last=now;
        }
        if(input_menu_pressed()&B_FLAG){plat_atomic_store(&probe.cancel,1);
#ifdef _XBOX
            if(launch_active())launch_command(true,false);
#endif
        }
        plat_sleep_ms(4);
    }
    discovery_collect();
}
static bool probe_start(const char *ip,unsigned short port,uint32_t now)
{
    int slot=-1;
    for(int i=0;i<32;i++) {
        if(attempts[i].used && attempts[i].port==port && !strcmp(attempts[i].ip,ip)) {
            if(now-attempts[i].checked<60000)return false;
            slot=i;break;
        }
        if((!attempts[i].used || now-attempts[i].checked>=60000) && slot<0)slot=i;
    }
    if(slot<0)return false;
    snprintf(attempts[slot].ip,sizeof(attempts[slot].ip),"%s",ip);attempts[slot].port=port;attempts[slot].checked=now;attempts[slot].used=true;
    memset(&probe,0,sizeof(probe));snprintf(probe.ip,sizeof(probe.ip),"%s",ip);probe.port=port;
    probe_thread=plat_thread_start(probe_task,NULL);
    /* Never perform HTTP inline if thread creation failed. */
    return probe_thread!=NULL;
}
static bool discovery_tick(void)
{
    identity_collect();
    uint32_t now=plat_now_ms();bool changed=discovery_collect();
    ui_set_shell_status(plat_network_state(),plat_console_ip(),now);
    /* Network comes up asynchronously: probe nothing until it has an address,
     * and re-validate every cached host the moment it does. */
    {static int last_net=-1;int net=plat_network_state();
     if(net!=last_net) {
         if(net==PLAT_NET_CONNECTED && last_net!=-1) {
             memset(attempts,0,sizeof(attempts));mdns_close();mdns_ready=false;
             next_socket_retry=0;next_discovery=0;discovery_round=0;
             plat_log("[NET] address ready; refreshing hosts\n");
         }
         last_net=net;
     }
     if(net==PLAT_NET_INITIALIZING)return changed;}
    if(cfg.mdns_discovery && plat_network_state()==PLAT_NET_CONNECTED) {
        if(!next_socket_retry || (int32_t)(now-next_socket_retry)>=0) {
            bool ready=mdns_open();
            if(ready && !mdns_ready){next_discovery=now;plat_log("[MDNS] multicast discovery ready\n");}
            if(!ready)plat_log("[MDNS] multicast unavailable; cached/manual hosts remain available\n");
            mdns_ready=ready;next_socket_retry=now+(ready?1000:30000);
        }
        if(discovery_round<3 && (!next_discovery || (int32_t)(now-next_discovery)>=0)) {
            if(!discovery_round)memset(&dns,0,sizeof(dns));mdns_send(MDNS_SERVICE,12);
            static const uint32_t intervals[]={2000,5000,15000};
            next_discovery=now+intervals[discovery_round++];
        }
        if(!next_dns_poll || (int32_t)(now-next_dns_poll)>=0){mdns_poll(&dns);next_dns_poll=now+100;}
        if(discovery_round && (int32_t)(now-next_discovery)<0 &&
           (!next_resolve || (int32_t)(now-next_resolve)>=0)) {
            /* Resolve split packets without a burst of per-frame queries. */
            for(int step=0;step<MDNS_MAX;step++) {
                struct mdns_service *v=dns.services+(resolve_cursor++%MDNS_MAX);
                if(!v->ptr)continue;
                mdns_send(v->target[0]?v->target:v->instance,v->target[0]?1:33);break;
            }
            next_resolve=now+1000;
        }
    }
    if(probe_thread || !have_identity)return changed;
    /* Cached hosts are validated before newly discovered IPs. */
    for(int i=0;i<hosts.count;i++)if(probe_start(hosts.hosts[i].ip,hosts.hosts[i].port,now))return changed;
    if(cfg.mdns_discovery) {
        struct mdns_candidate candidates[MDNS_MAX];int n=mdns_candidates(&dns,candidates,MDNS_MAX);
        for(int i=0;i<n;i++)if(probe_start(candidates[i].ip,candidates[i].port,now))break;
    }
    return changed;
}

/* ------------------------------------------------------------ IP editor */

static bool phone_entry_text(char *buf,int capacity,const char *title);
static bool edit_ip(char *ip, size_t len)
{
    int o[4] = { 192, 168, 1, 2 }, sel = 0;

    sscanf(ip, "%d.%d.%d.%d", &o[0], &o[1], &o[2], &o[3]);
    for (;;) {
        int b;

        ui_draw_ip_editor(o, sel);
        ui_present();
        b = wait_button();
        if (b & LEFT_FLAG) sel = (sel + 3) % 4;
        if (b & RIGHT_FLAG) sel = (sel + 1) % 4;
        if (b & UP_FLAG) o[sel] = (o[sel] + 1) & 255;
        if (b & DOWN_FLAG) o[sel] = (o[sel] + 255) & 255;
        if(tab_key(b,UI_HOME))return false;
        if (b & Y_FLAG) o[sel] = (o[sel] + 10) & 255;
        if (b & X_FLAG) o[sel] = (o[sel] + 246) & 255;
        if (b & BACK_FLAG) {
            /* Type the address on a phone; it fills the octets, A confirms. */
            char typed[PHONE_INPUT_TEXT_MAX];
            snprintf(typed, sizeof(typed), "%d.%d.%d.%d", o[0], o[1], o[2], o[3]);
            if (phone_entry_text(typed, 16, "Host IP address")) {
                int t[4];
                if (sk_valid_ipv4(typed) && sscanf(typed, "%d.%d.%d.%d", &t[0], &t[1], &t[2], &t[3]) == 4)
                    memcpy(o, t, sizeof(o));
                else
                    message(ICON_ERROR, "Invalid IPv4 address", "Use four numbers from 0 to 255, e.g. 192.168.1.10.");
            }
            continue;
        }
        if (b & B_FLAG)
            return false;
        if (b & A_FLAG) {
            snprintf(ip, len, "%d.%d.%d.%d", o[0], o[1], o[2], o[3]);
            return true;
        }
    }
}

/* ------------------------------------------------------------ settings */

static void log_viewer(void)
{
    char *text = (char *)malloc(16384);
    const char *lines[128];
    bool previous = false;
    int first = 0;
    if (!text) { message(ICON_ERROR, "Log unavailable", "Not enough memory for a log snapshot."); return; }
    for (;;) {
        int count = 0, b;
        char *p;
        plat_diagnostics_read(text, 16384, previous);
        p = text;
        while (*p && count < 128) {
            char *end = strchr(p, '\n');
            lines[count++] = p;
            if (!end) break;
            *end = '\0';
            p = end + 1;
        }
        if (first > count - 10) first = count > 10 ? count - 10 : 0;
        if (first < 0) first = 0;
        ui_draw_log(previous ? "Logs - previous run" : "Logs - current run", lines, count, first);
        ui_present();
        b = wait_button();
        if (b & B_FLAG) break;
        if (b & (LEFT_FLAG | RIGHT_FLAG)) { previous = !previous; first = 0; }
        if (b & UP_FLAG) first--;
        if (b & DOWN_FLAG) first++;
        if(tab_key(b,UI_SETTINGS))break;
        if (b & PLAY_FLAG) first += 10;
    }
    free(text);
}

static void calibrate_sticks(void)
{
    int sel=0,stick=0;
    for(;;) {
        struct pad pads[MAX_PADS];int mask=input_poll(pads),port=0;
        while(port<MAX_PADS && !(mask&(1<<port)))port++;
        int *minimum=stick?&cfg.right_min:&cfg.left_min,*maximum=stick?&cfg.right_max:&cfg.left_max;
        char limits[2][32],raw[64],filtered[64];
        snprintf(limits[0],32,"%d%%",*minimum);snprintf(limits[1],32,"%d%%",*maximum);
        int16_t x=0,y=0;
        if(port<MAX_PADS){x=stick?pads[port].rx:pads[port].lx;y=stick?pads[port].ry:pads[port].ly;}
        snprintf(raw,64,port<MAX_PADS?"X %d | Y %d":"No controller",x,y);
        snprintf(filtered,64,"X %d | Y %d",stick_calibrate(x,*minimum,*maximum),stick_calibrate(y,*minimum,*maximum));
        struct ui_setting rows[]={
            {"Stick",stick?"Right":"Left","Choose the stick to calibrate. Menu navigation is unchanged."},
            {"Minimum",limits[0],"Increase until the resting stick reads zero. 0-30%."},
            {"Maximum",limits[1],"Input reaches full output at this travel. 50-100%."},
            {"Raw input",raw,"Live values from the first connected controller."},
            {"Calibrated input",filtered,"Axial calibration preview. Applied when streaming."},
            {"Reset calibration","Reset","Restore both sticks to 0-100%."}};
        int kinds[]={UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_ACTION};
        ui_draw_settings_options("Stick calibration",rows,kinds,6,sel);ui_present();
        int b=input_menu_pressed();if(tab_key(b,UI_SETTINGS) || (b&B_FLAG))break;
        if(b&UP_FLAG)sel=(sel+5)%6;if(b&DOWN_FLAG)sel=(sel+1)%6;
        if(b&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)) {
            int d=b&LEFT_FLAG?-1:1;
            if(sel==0)stick=!stick;
            if(sel==1){*minimum+=d;if(*minimum<0)*minimum=0;if(*minimum>30)*minimum=30;}
            if(sel==2){*maximum+=d;if(*maximum<50)*maximum=50;if(*maximum>100)*maximum=100;}
            if(sel==5 && (b&A_FLAG)){cfg.left_min=cfg.right_min=0;cfg.left_max=cfg.right_max=100;}
        }
        plat_sleep_ms(16);
    }
}
static void desktop_mapping_menu(void)
{
    static const char *buttons[]={"A","B","X","Y","D-Pad Up","D-Pad Down","D-Pad Left","D-Pad Right","LB","RB","Start","Back (release)"};
    int selected=0;
    for(;;){struct ui_setting rows[DESKTOP_BINDINGS];int kinds[DESKTOP_BINDINGS];
        for(int i=0;i<DESKTOP_BINDINGS;i++){rows[i].label=buttons[i];rows[i].value=desktop_action_name(cfg.desktop.mapping[i]);rows[i].help="Assigning an action swaps its previous button. Back chords, R3 and axes stay reserved.";kinds[i]=UI_OPTION_CYCLE;}
        ui_draw_settings_options("Desktop controls",rows,kinds,DESKTOP_BINDINGS,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)selected=(selected+DESKTOP_BINDINGS-1)%DESKTOP_BINDINGS;if(key&DOWN_FLAG)selected=(selected+1)%DESKTOP_BINDINGS;
        if(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG))desktop_remap(&cfg.desktop,selected,(cfg.desktop.mapping[selected]+(key&LEFT_FLAG?DA_COUNT-1:1))%DA_COUNT);
    }
}
static void desktop_settings_menu(void)
{
    int page=-1,selected=0,category=0;
    for(;;) {
        char speed[24],zone[24],precision[24],scroll[24],binding[160];
        snprintf(speed,sizeof(speed),"%d%%",cfg.desktop.speed);snprintf(zone,sizeof(zone),"%d%%",cfg.desktop.deadzone);
        snprintf(precision,sizeof(precision),"%d%%",cfg.desktop.precision);snprintf(scroll,sizeof(scroll),"%d%%",cfg.desktop.scroll_speed);
        snprintf(binding,sizeof(binding),"%s",cfg.desktop_app?"Bound to another PC / ID":"Off");
        if(cfg.desktop_app && !strcmp(cfg.desktop_host,server.uuid)) {
            snprintf(binding,sizeof(binding),"App ID %d",cfg.desktop_app);
            for(int i=0;i<app_count;i++)if(apps[i].id==cfg.desktop_app)snprintf(binding,sizeof(binding),"%s [ID %d]",apps[i].name,apps[i].id);
        }
        const char *keyboards[]={"MoonX360 keyboard","Windows keyboard","Notification area"};
        struct ui_setting rows[5];int kinds[5],n=0;const char *title="Desktop Mode";
        if(page<0) {
            struct ui_setting groups[]={
                {"Behavior","Configure","Choose when Desktop Mode starts. Runtime toggles last for this session."},
                {"Pointer and scrolling","Configure","Left stick moves, right stick scrolls. LT precision, RT boost."},
                {"Keyboard","Configure","Y opens your selected keyboard. MoonX360 keyboard is the default."},
                {"Control mapping","Configure","Edit button actions. Back chords and R3 actions stay reserved."},
                {"Restore Desktop defaults","Reset","Reset only Desktop controls and its automatic launch binding."}};
            n=5;memcpy(rows,groups,sizeof(groups));
        } else if(page==0) {
            title="Desktop behavior";
            struct ui_setting options[]={
                {"Start in Desktop Mode",cfg.desktop_start?"On":"Off","Applies to new sessions. Games otherwise start with normal gamepad input."},
                {"Desktop launch application",binding,"Choose an app from this PC's library. The binding uses PC identity and App ID."}};
            n=(int)(sizeof(options)/sizeof(options[0]));memcpy(rows,options,sizeof(options));
        } else if(page==1) {
            title="Pointer and scrolling";
            struct ui_setting options[]={
                {"Sensitivity",speed,"Left stick mouse speed. LT precision takes priority over RT boost."},
                {"Deadzone",zone,"0-30 percent, independent of gamepad calibration."},
                {"Acceleration",cfg.desktop.acceleration?"On":"Off","Increase speed toward the edge of the stick."},
                {"Precision speed",precision,"LT reduces speed to this fraction; RT boosts up to 2x."},
                {"Scroll speed",scroll,"Right stick scrolls vertically and horizontally."}};
            n=(int)(sizeof(options)/sizeof(options[0]));memcpy(rows,options,sizeof(options));
        } else if(page==2) {
            title="Desktop keyboard";
            const char *kb_styles[]={"Full PC (5 rows)","Compact (3x10 letters)"};
            const char *kb_modes[]={"Direct (real keys)","Compose & Send"};
            struct ui_setting options[]={
                {"Keyboard",keyboards[cfg.desktop.keyboard],"MoonX360 types directly. Windows keyboard sends Win+Ctrl+O; Notification area only focuses Win+B."},
                {"Keyboard layout",kb_styles[cfg.desktop.kb_style&1],"Full PC has Windows/Ctrl/Alt/numbers. Compact shows 3x10 letters (best for Dual-Stick). L3 switches anytime."},
                {"Typing mode",kb_modes[cfg.desktop.kb_mode&1],"Direct types keys and Windows shortcuts live. Compose drafts text first with autocomplete. Back toggles live."}};
            n=(int)(sizeof(options)/sizeof(options[0]));memcpy(rows,options,sizeof(options));
        } else {
            title="Restore Desktop defaults?";
            struct ui_setting options[]={
                {"Cancel","Back","Keep your Desktop preferences."},
                {"Restore Desktop defaults","Reset","Other app settings, pairing and stream profiles are preserved."}};
            n=(int)(sizeof(options)/sizeof(options[0]));memcpy(rows,options,sizeof(options));
        }
        for(int i=0;i<n;i++)kinds[i]=page<0 || page==4?UI_OPTION_ACTION:UI_OPTION_CYCLE;
        if(page==0){
            kinds[0]=UI_OPTION_TOGGLE;
            if(!server.uuid[0] || !app_count){kinds[1]=UI_OPTION_INFO;rows[1].help="Open this PC's Library first to choose its Desktop application.";}
        }
        if(page==1)kinds[2]=UI_OPTION_TOGGLE;
        ui_draw_settings_options(title,rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&B_FLAG){if(page<0)return;page=-1;selected=category;continue;}
        if(key&UP_FLAG)selected=(selected+n-1)%n;if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(!(key&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)))continue;
        int direction=key&LEFT_FLAG?-1:1;
        if(page<0) {
            if(!(key&A_FLAG))continue;
            category=selected;
            if(selected==3){desktop_mapping_menu();continue;}
            page=selected;selected=0;continue;
        }
        if(page==0) {
            if(!selected)cfg.desktop_start=!cfg.desktop_start;
            else if(server.uuid[0] && app_count) {
                int index=-1;
                if(!strcmp(cfg.desktop_host,server.uuid))for(int i=0;i<app_count;i++)if(apps[i].id==cfg.desktop_app)index=i;
                index+=direction;if(index>=app_count)index=-1;if(index< -1)index=app_count-1;
                cfg.desktop_app=index<0?0:apps[index].id;snprintf(cfg.desktop_host,sizeof(cfg.desktop_host),"%s",index<0?"":server.uuid);
            }
        } else if(page==1) {
            if(selected==0){cfg.desktop.speed+=direction*25;if(cfg.desktop.speed<25)cfg.desktop.speed=200;if(cfg.desktop.speed>200)cfg.desktop.speed=25;}
            if(selected==1){cfg.desktop.deadzone+=direction*2;if(cfg.desktop.deadzone<0)cfg.desktop.deadzone=30;if(cfg.desktop.deadzone>30)cfg.desktop.deadzone=0;}
            if(selected==2)cfg.desktop.acceleration=!cfg.desktop.acceleration;
            if(selected==3){cfg.desktop.precision+=direction*5;if(cfg.desktop.precision<10)cfg.desktop.precision=75;if(cfg.desktop.precision>75)cfg.desktop.precision=10;}
            if(selected==4){cfg.desktop.scroll_speed+=direction*25;if(cfg.desktop.scroll_speed<25)cfg.desktop.scroll_speed=200;if(cfg.desktop.scroll_speed>200)cfg.desktop.scroll_speed=25;}
        } else if(page==2) {
            if(selected==0)cfg.desktop.keyboard=(cfg.desktop.keyboard+(direction>0?1:2))%3;
            else if(selected==1)cfg.desktop.kb_style=!cfg.desktop.kb_style;
            else if(selected==2)cfg.desktop.kb_mode=!cfg.desktop.kb_mode;
        }
        else if(key&A_FLAG) {
            if(selected){desktop_defaults(&cfg.desktop);cfg.desktop_start=false;cfg.desktop_app=0;cfg.desktop_host[0]=0;}
            page=-1;selected=category;
        }
    }
}
static void pointer_settings_menu(void)
{
    desktop_settings_menu();
}
static void power_menu(bool restart)
{
    if(!plat_power_available())return;
    const char *title=restart?"Restart console":"Shut down console";
    struct ui_setting rows[]={{"Cancel","Back","Return without changing console power."},
        {"Confirm",restart?"Restart":"Shut down","Save settings and perform the selected power action."}};
    int kinds[]={UI_OPTION_ACTION,UI_OPTION_ACTION},sel=0;
    for(;;) {
        ui_draw_settings_options(title,rows,kinds,2,sel);ui_present();int b=wait_button();
        if(b&B_FLAG)return;if(b&(UP_FLAG|DOWN_FLAG))sel=!sel;
        if(b&A_FLAG){if(!sel)return;break;}
    }
    discovery_pause();
    if(!plat_power_available())return;
    if(!config_save(&cfg)){message(ICON_ERROR,"Settings not saved","Power action cancelled. Check storage and try again.");return;}
    if(!plat_power_action(restart))message(ICON_ERROR,"Power action unavailable","The console did not accept this action.");
}

/* Controller editor also works without a signed-in user or a USB keyboard.
 * The XDK keyboard is preferred when available; cancellation leaves the name. */
static bool edit_profile_name(char name[CONFIG_PROFILE_NAME_BYTES])
{
#ifdef _XBOX
    int result=plat_edit_profile_name(name,CONFIG_PROFILE_NAME_BYTES);
    if(result>=0)return result!=0;
#endif
    static const char alphabet[]=" ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";
    char edited[CONFIG_PROFILE_NAME_BYTES];snprintf(edited,sizeof(edited),"%s",name);
    /* Existing UTF-8 names remain intact if cancelled. The fallback edits ASCII. */
    for(int i=0;edited[i];i++)if((unsigned char)edited[i]>=128)edited[i]='_';
    int cursor=0;
    for(;;) {
        char position[100];snprintf(position,sizeof(position),"%s | %d",edited,cursor+1);
        struct ui_setting rows[]={{"Name",position,"D-pad: position / character. X deletes; Y inserts a space. A saves; B cancels."}};
        ui_draw_settings_page("Rename profile",rows,1,0);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;
        if(key&A_FLAG){if(config_profile_name_valid(edited)){strcpy(name,edited);return true;}continue;}
        int n=(int)strlen(edited);
        if(key&LEFT_FLAG)cursor=cursor>0?cursor-1:0;
        if(key&RIGHT_FLAG)cursor=cursor<n?cursor+1:n;
        if((key&X_FLAG) && cursor<n)memmove(edited+cursor,edited+cursor+1,n-cursor);
        if((key&Y_FLAG) && n<CONFIG_PROFILE_NAME_BYTES-1){memmove(edited+cursor+1,edited+cursor,n-cursor+1);edited[cursor]=' ';}
        if(key&(UP_FLAG|DOWN_FLAG)) {
            n=(int)strlen(edited);if(cursor==n){if(n>=CONFIG_PROFILE_NAME_BYTES-1)continue;edited[n]=' ';edited[n+1]=0;}
            const char *at=strchr(alphabet,edited[cursor]);int pos=at?(int)(at-alphabet):0;
            edited[cursor]=alphabet[(pos+((key&UP_FLAG)?1:(int)sizeof(alphabet)-2))%((int)sizeof(alphabet)-1)];
        }
    }
}
static struct sk_user_dict sk_learned_words;
/* View/Back in a text field: type on a phone. A tiny LAN form with a random
 * token in its address (shown as a QR code) lives only while this screen is
 * open. Received text goes back to the field, where the user confirms it, so
 * each field's own validation still runs. Returns true when text arrived. */
static bool phone_entry_text(char *buf,int capacity,const char *title)
{
    static unsigned char qr[qrcodegen_BUFFER_LEN_MAX],scratch[qrcodegen_BUFFER_LEN_MAX],modules[177*177];
    char url[96]={0},text[PHONE_INPUT_TEXT_MAX];
    bool got=false;
    struct phone_input_server *srv=phone_input_start(plat_console_ip(),url,sizeof(url));
    if(!srv){message(ICON_ERROR,"Phone typing unavailable","The console has no network address yet, or ports 8360-8369 are busy.");return false;}
    int qr_size=0;
    if(qrcodegen_encodeText(url,scratch,qr,qrcodegen_Ecc_MEDIUM,qrcodegen_VERSION_MIN,10,qrcodegen_Mask_AUTO,true)) {
        qr_size=qrcodegen_getSize(qr);
        for(int y=0;y<qr_size;y++)for(int x=0;x<qr_size;x++)modules[y*qr_size+x]=qrcodegen_getModule(qr,x,y)?1:0;
    }
    struct phone_input_page page={ui_translate(title),ui_translate("Send to Xbox"),ui_translate("Sent. Check your TV."),
        ui_translate("Plain HTTP on your local network: do not type passwords here.")};
    struct pad pads[MAX_PADS];
    bool released=false;
    for(;;) {
        ui_draw_phone_input(title,url,qr_size?modules:NULL,qr_size,
            "Waiting for the phone. The text appears in the field; confirm it there.");
        ui_present();
        plat_sleep_ms(16);
        if(phone_input_poll(srv,buf,(size_t)capacity,&page,text)) {
            snprintf(buf,(size_t)capacity,"%s",text);
            got=true;
            break;
        }
        int mask=input_poll(pads),buttons=0;
        for(int i=0;i<MAX_PADS;i++)if(mask&(1<<i))buttons|=pads[i].buttons;
        if(!released){released=!(buttons&(BACK_FLAG|B_FLAG));continue;}
        if(buttons&(B_FLAG|BACK_FLAG))break;
    }
    phone_input_stop(srv);
    {char line[64];snprintf(line,sizeof(line),"[PHONE] closed, text %s\n",got?"received":"not sent");plat_log(line);}
    return got;
}
static void phone_entry(struct sk_state *sk,const char *title)
{
    if(phone_entry_text(sk->text,sk->max_bytes,title))sk->cursor=(int)strlen(sk->text);
}
static bool run_smart_keyboard_ex(enum sk_mode mode,char *out,int capacity,const char *title,const char *subtitle,bool latin_first)
{
    struct sk_state sk;
    sk_init(&sk,mode,SK_LANG_EN,title,subtitle,out,capacity,&sk_learned_words);
    sk.latin_first=latin_first;
    sk_configure_language(&sk,ui_get_language()); /* layout + dictionary from the interface language */
    /* Wait for controller release so opening button (e.g. Y/A) never leaks into typing. */
    struct pad pads[MAX_PADS];
    bool settled=false;
    for(;;) {
        ui_draw_smart_keyboard(&sk);
        ui_focus_tick(plat_now_ms());
        ui_present();
        plat_sleep_ms(16);
        int mask=input_poll(pads);
        struct sk_pad sp;memset(&sp,0,sizeof(sp));
        for(int i=0;i<MAX_PADS;i++)if(mask&(1<<i)) {
            int b=pads[i].buttons;
            sp.up|=(b&UP_FLAG)!=0; sp.down|=(b&DOWN_FLAG)!=0;
            sp.left|=(b&LEFT_FLAG)!=0; sp.right|=(b&RIGHT_FLAG)!=0;
            sp.a|=(b&A_FLAG)!=0; sp.b|=(b&B_FLAG)!=0;
            sp.x|=(b&X_FLAG)!=0; sp.y|=(b&Y_FLAG)!=0;
            sp.lb|=(b&LB_FLAG)!=0; sp.rb|=(b&RB_FLAG)!=0;
            sp.lt|=pads[i].lt>=140; sp.rt|=pads[i].rt>=140;
            sp.start|=(b&PLAY_FLAG)!=0; sp.back|=(b&BACK_FLAG)!=0;
            sp.ls_click|=(b&LS_CLK_FLAG)!=0; sp.rs_click|=(b&RS_CLK_FLAG)!=0;
            if(abs(pads[i].lx)>abs(sp.lx))sp.lx=pads[i].lx;
            if(abs(pads[i].ly)>abs(sp.ly))sp.ly=pads[i].ly;
            if(abs(pads[i].rx)>abs(sp.rx))sp.rx=pads[i].rx;
            if(abs(pads[i].ry)>abs(sp.ry))sp.ry=pads[i].ry;
        }
        if(!settled) {
            if(!sp.a && !sp.b && !sp.x && !sp.y && !sp.start && !sp.lt && !sp.rt && !sp.back)settled=true;
            continue;
        }
        if(sp.back) {
            phone_entry(&sk,title);
            settled=false;   /* the closing B/Back must not reach the keyboard */
            continue;
        }
        enum sk_result res=sk_step(&sk,&sp,plat_now_ms());
        if(res==SK_RESULT_CANCELLED)return false;
        if(res==SK_RESULT_ACCEPTED) {
            snprintf(out,(size_t)capacity,"%s",sk.text);
            return true;
        }
    }
}
static bool run_smart_keyboard(enum sk_mode mode,char *out,int capacity,const char *title,const char *subtitle)
{return run_smart_keyboard_ex(mode,out,capacity,title,subtitle,false);}
static bool edit_search_query(char text[CONFIG_PROFILE_NAME_BYTES])
{
    if(run_smart_keyboard(SK_MODE_SEARCH,text,CONFIG_PROFILE_NAME_BYTES,
                          "Search library","Enter a game or app name. B cancels."))
        return true;
    return false;
}
static void save_current_profile(void)
{
    struct user_profiles profiles;memset(&profiles,0,sizeof(profiles));profiles.slot=-1;
    config_profiles_load(&profiles);
    if(profile_links_pending() || profiles.read_only || profiles.count>=CONFIG_USER_PROFILE_MAX) {
        message(ICON_ERROR,"Profile not saved","Check storage, profile limit and name. Existing profiles were preserved.");return;
    }
    char name[CONFIG_PROFILE_NAME_BYTES];
    for(int number=1;;number++) {
        snprintf(name,sizeof(name),ui_translate("My profile %d"),number);bool used=false;
        for(int i=0;i<profiles.count;i++)if(!strcmp(name,profiles.items[i].name))used=true;
        if(!used)break;
    }
    if(!edit_profile_name(name))return;
    if(!config_profiles_create(&profiles,&cfg,name)) {
        message(ICON_ERROR,"Profile not saved","Check storage, profile limit and name. Existing profiles were preserved.");return;
    }
    profile_label_revision++;
    struct config next=cfg;config_profiles_apply(&profiles,profiles.count-1,&next);
    if(config_save(&next))cfg=next;
    else message(ICON_ERROR,"Profile not applied","Profile saved, but the current selection could not be saved. Select it in Stream Profile.");
}
static void cycle_stream_profile(int direction)
{
    struct user_profiles profiles;memset(&profiles,0,sizeof(profiles));profiles.slot=-1;
    config_profiles_load(&profiles);
    if(profile_links_pending()) {
        message(ICON_ERROR,"Profiles not loaded","Could not read profiles, or unknown version. Existing files were preserved.");return;
    }
    if(profiles.read_only)profiles.count=0;
    struct config next=cfg;
    if(!config_cycle_profile(&profiles,&next,direction))return;
    if(config_save(&next)){cfg=next;return;}
    message(ICON_ERROR,"Profile not applied","Could not save settings. Current selection was preserved.");
}
#ifdef _XBOX
static void file_explorer_hub_menu(void);
#endif

static void settings_menu(void);
static bool profile_editor_active,profile_editor_save;
static bool confirm_action(const char *title,const char *text,const char *action)
{
    /* Append one modal to the current scene. No background input is dispatched. */
    ui_draw_confirm(title,text,action);ui_present();
    for(;;){int key=wait_button();if(key&B_FLAG)return false;if(key&A_FLAG)return true;}
}
static void edit_stream_profile(struct user_profiles *profiles,int user,int factory)
{
    struct config original=cfg;
    if(user>=0)config_profiles_apply(profiles,user,&cfg);else config_select_factory(&cfg,factory);
    profile_editor_active=true;profile_editor_save=false;
    settings_initial_group=SETTINGS_STREAM;settings_menu();
    profile_editor_active=false;
    struct config edited=cfg;cfg=original;
    if(profile_editor_save) {
        if(user<0) {cfg=edited;save_current_profile();if(!cfg.user_profile[0])cfg=original;}
        else {
            struct user_profiles next=*profiles;config_profile_capture(&next.items[user].options,&edited);
            bool active=config_profiles_selected(profiles,&original)==user;
            if(!config_profiles_save(profiles,&next))
                message(ICON_ERROR,"Profile not saved","Could not save profile settings. Existing profile was preserved.");
            else {
                profile_label_revision++;
                if(active) {
                    struct config selected=original;config_profiles_apply(profiles,user,&selected);
                    if(config_save(&selected))cfg=selected;
                    else message(ICON_ERROR,"Profile not applied","Profile saved, but the current selection could not be saved. Select it in Stream Profile.");
                }
            }
        }
    }
    settings_navigation_page=UI_STREAM;ui_set_settings_context(UI_STREAM,SETTINGS_STREAM);
}
static void stream_profile_menu(void)
{
    struct user_profiles profiles;memset(&profiles,0,sizeof(profiles));profiles.slot=-1;
    config_profiles_load(&profiles);
    if(profiles.read_only || profile_links_pending()) {
        message(ICON_ERROR,"Profiles not loaded","Could not read profiles, or unknown version. Existing files were preserved.");return;
    }
    profile_label_revision++;
    int personal=config_profiles_selected(&profiles,&cfg),factory=config_match_factory(&cfg);
    int all[CONFIG_PROFILE_COUNT],common[CONFIG_PROFILE_COUNT],extra[CONFIG_PROFILE_COUNT];
    int factories=config_visible_factory_profiles(all,CONFIG_PROFILE_COUNT),common_count=0,extra_count=0;
    int selected=0;
    bool advanced=false;
    for(int i=0;i<factories;i++) {
        int preset=all[i];
        bool primary=config_profile_is_primary(preset);
        if(personal<0 && preset==factory){advanced=!primary;selected=primary?common_count:extra_count;}
        if(primary)common[common_count++]=preset;
        else extra[extra_count++]=preset;
    }
    if(personal>=0)selected=common_count+personal;
    for(;;) {
        if(navigation_pending>=0)return;
        const int *visible=advanced?extra:common;
        factories=advanced?extra_count:common_count;
        int profile_rows=factories+(advanced?0:profiles.count);
        int more=advanced?-1:profile_rows;
        int count=profile_rows+(advanced?1:2);
        if(selected>=count)selected=count-1;
        struct ui_setting rows[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
        char summaries[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX][100];
        for(int i=0;i<profile_rows;i++) {
            struct config preview=cfg;
            int pid=i<factories?visible[i]:0;
            if(i<factories){config_select_factory(&preview,pid);rows[i].label=ui_translate(config_preset_name(pid));}
            else {config_profiles_apply(&profiles,i-factories,&preview);rows[i].label=profiles.items[i-factories].name;}
            snprintf(summaries[i],sizeof(summaries[i]),"%dx%d | %d FPS | %.1f Mbps",preview.width,preview.height,preview.fps,preview.bitrate_kbps/1000.0);
            rows[i].value=summaries[i];
            rows[i].help=pid==CONFIG_PROFILE_SMOOTH?"720p60 compatible default (6 Mbps, VSync On, Fast Decode Off, Post-Deblock Off). Works with all hosts.":
                         pid==CONFIG_PROFILE_PERFORMANCE?"Low-latency 540p60 (5 Mbps) with automatic Catmull-Rom GPU upscale.":
                         pid==CONFIG_PROFILE_QUALITY?"Experimental 720p60 (12 Mbps, Fast Decode Off). Needs strong network and decode headroom; 60 FPS not guaranteed on all hosts.":
                         pid==CONFIG_PROFILE_STANDARD?"720p30 stable preset (6 Mbps) with maximum decode headroom.":
                         pid==CONFIG_PROFILE_MPEG2_1080?"Experimental MPEG-2 1080p60 (30 Mbps). Requires a compatible Sunshine host and wired connection.":
                         pid==CONFIG_PROFILE_H264_LEAN_1080?"Requires a wired connection and a software encoder using ultrafast on the PC. Set the Xbox output to 1080p.":
                         pid==CONFIG_PROFILE_1080_SMOOTH?"Experimental 1080p30 (10 Mbps, Fast Decode Off). For low-motion content or desktop viewing.":
                         pid==CONFIG_PROFILE_WIRELESS?"480p60 low-delay Wi-Fi preset (4 Mbps, 768 B packets, VSync Off, full deblocking).":
                         pid==CONFIG_PROFILE_CRT_DISPLAY?"4:3 SD CRT preset: 640x480, 3 Mbps, Fast Decode Off, preserves console output.":
                         pid==CONFIG_PROFILE_CRT_RETRO_240P?"240p retro preset: 640x240, Fast Decode Off, Point/Nearest, requires verified t240.xex on 480i.":
                         "Applies on the next connection.";
        }
        rows[count-1].label=ui_translate("Save current as new profile");rows[count-1].value="Save";rows[count-1].help="Save effective stream, decoder, presentation and audio parameters as a new named profile.";
        if(more>=0) {
            struct ui_setting row={"More profiles","Open","Higher resolutions, experimental profiles and CRT modes."};
            rows[more]=row;
        }
        ui_draw_profiles(rows,count,selected,factories,more);ui_present();int key=wait_button();
        if(key&B_FLAG) {
            if(!advanced)return;
            advanced=false;selected=common_count+profiles.count;continue;
        }
        if(key&UP_FLAG)selected=(selected+count-1)%count;if(key&DOWN_FLAG)selected=(selected+1)%count;
        if(selected==more) {
            if(key&A_FLAG){advanced=true;selected=0;}
            continue;
        }
        if(selected==count-1){if(key&A_FLAG){save_current_profile();config_profiles_load(&profiles);}continue;}
        int user=selected-factories,choice=user<0?visible[selected]:selected+1;
        if(key&X_FLAG){edit_stream_profile(&profiles,user,choice);config_profiles_load(&profiles);continue;}
        int action=0;
        if(key&Y_FLAG) {
            int actions=user>=0?4:3;
            for(;;) {
                struct ui_setting menu[4]={{"Use profile",rows[selected].label,rows[selected].help},
                    {"Edit settings","Open","Changes apply only when saved."},
                    {user>=0?"Rename":"Save as new profile",user>=0?"Edit":"Save","Factory presets remain unchanged."},
                    {"Delete","Confirm...","Deletes only this saved profile. Factory presets stay available."}};
                const int kinds[]={UI_OPTION_ACTION,UI_OPTION_OPEN,UI_OPTION_ACTION,UI_OPTION_ACTION};
                ui_draw_settings_options("Profile actions",menu,kinds,actions,action);ui_present();int k=wait_button();
                if(k&B_FLAG){action=-1;break;}if(k&UP_FLAG)action=(action+actions-1)%actions;if(k&DOWN_FLAG)action=(action+1)%actions;
                if(k&A_FLAG)break;
            }
            if(action<0)continue;
            if(action==1){edit_stream_profile(&profiles,user,choice);config_profiles_load(&profiles);continue;}
            if(user<0 && action==2){struct config original=cfg;config_select_factory(&cfg,choice);save_current_profile();if(!cfg.user_profile[0])cfg=original;config_profiles_load(&profiles);continue;}
            if(user>=0 && action>=2) {
                char name[CONFIG_PROFILE_NAME_BYTES];name[0]=0;
                if(action==2){strcpy(name,profiles.items[user].name);if(!edit_profile_name(name))continue;}
                else {char text[240];snprintf(text,sizeof(text),ui_translate("\"%s\" will be permanently deleted."),profiles.items[user].name);if(!confirm_action("Delete profile?",text,"Delete"))continue;}
                if(!profile_links_change(&profiles,&game_bindings,&cfg,user,name)) {
                    char diagnostic[192];snprintf(diagnostic,sizeof(diagnostic),"[PROFILE] UI operation=%s failed phase=%s errno=%d count=%d active=%d\n",*name?"rename":"delete",profile_link_stage,errno,profiles.count,config_profiles_selected(&profiles,&cfg));plat_log(diagnostic);plat_diagnostics_flush();
                    message(ICON_ERROR,"Profile not saved","Storage operation failed. Existing memory was preserved. Restart to recover any pending profile update.");return;
                }
                profile_label_revision++;
                if(!name[0] && selected>=factories+profiles.count)selected=factories+profiles.count-1;
                continue;
            }
            key=A_FLAG;
        }
        if(key&A_FLAG) {
            struct config next=cfg;
            if(user<0)config_select_factory(&next,choice);else config_profiles_apply(&profiles,user,&next);
            if(config_save(&next)){cfg=next;return;}
            message(ICON_ERROR,"Profile not applied","Could not save settings. Current selection was preserved.");
        }
    }
}
static const char *selected_profile_name(void)
{
    static char name[96],previous_name[CONFIG_PROFILE_NAME_BYTES];
    static struct stream_options previous;static int language=-1;static bool valid;static unsigned revision;
    struct stream_options current;config_profile_capture(&current,&cfg);
    if(valid && revision==profile_label_revision && language==ui_get_language() && !memcmp(&current,&previous,sizeof(current)) && !strcmp(previous_name,cfg.user_profile))return name;
    previous=current;revision=profile_label_revision;language=ui_get_language();strcpy(previous_name,cfg.user_profile);valid=true;
    struct user_profiles profiles;memset(&profiles,0,sizeof(profiles));
    if(!config_profiles_load(&profiles))profiles.count=0;
    int selected=config_profiles_selected(&profiles,&cfg);
    if(selected>=0)snprintf(name,sizeof(name),"%s",profiles.items[selected].name);
    else snprintf(name,sizeof(name),"%s",ui_translate(config_preset_name(config_match_factory(&cfg))));
    return name;
}
#ifdef _XBOX
static void choose_wallpaper(void);
#else
static void choose_wallpaper(void){message(ICON_INFO,"Choose wallpaper","Copy home-wallpaper.png to MoonX360 storage.");}
#endif
static void appearance_menu(void)
{
    static const char *backgrounds[]={"MoonX360","Midnight","Solid graphite","Custom wallpaper","Focused game art"};
    static const char *accents[]={"Xbox green","Ocean blue","Warm amber","Soft violet"};
    static const char *layouts[CONFIG_HOME_LAYOUT_COUNT]={"Dashboard","Host Hub"};
    static const char *themes[CONFIG_THEME_COUNT]={"Classic","Aurora","Midnight"};
    static const char *library_layouts[3]={"Classic","Cinematic","Grid"};
    static const char *backdrops[4]={"Contours (original)","Waves","Aurora","Mist"};
    int selected=0,location=ui_location_enter("Customize Home");
    for(;;) {
        char volume[16];snprintf(volume,sizeof(volume),"%d%%",cfg.menu_volume);
        struct ui_setting rows[]={
            {"Background",backgrounds[cfg.ui_background],"Select an image with Choose wallpaper, or copy home-wallpaper.png to storage."},
            {"Accent color",accents[cfg.ui_accent],"Changes focus, the app symbol and the streaming panel. Launcher icon stays green."},
            {"Reduce Motion",cfg.ui_motion?"Off":"On","On uses immediate focus changes and wallpaper replacement."},
            {"Reduce Effects",cfg.ui_effects?"Off":"On","On skips glow, shadows and animated backgrounds. Recommended for CRT."},
            {"Menu sounds",cfg.menu_sounds?"On":"Off","Short sounds for menu navigation and actions."},
            {"Menu volume",volume,"Independent of streaming audio volume."},
            {"Reset appearance","Reset","Restore the original geometric background and green accent."},
            {"Home layout",layouts[cfg.home_layout],"Host Hub shows your computers in a carousel. Dashboard keeps the classic Home."},
            {"Theme",themes[cfg.ui_theme],"Colors for Host Hub and new components."},
            {"Library layout",library_layouts[cfg.library_layout],"Cinematic features the selected game; Grid shows more covers; Classic keeps the original rail."},
            {"Animated background",backdrops[cfg.ui_backdrop],"Shader backgrounds for Host Hub and the Aurora/Midnight themes. Colors follow the theme and accent. Reduce Effects shows a still gradient."},
            {"Choose wallpaper","Browse","Select a PNG or JPEG image from local storage."}};
        const int kinds[]={UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_TOGGLE,UI_OPTION_TOGGLE,UI_OPTION_TOGGLE,UI_OPTION_CYCLE,UI_OPTION_ACTION,UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_OPEN};
        ui_draw_settings_options("Customize Home",rows,kinds,12,selected);ui_present();
        int key=wait_button();if(key&B_FLAG)break;
        if(key&UP_FLAG)selected=(selected+11)%12;
        if(key&DOWN_FLAG)selected=(selected+1)%12;
        if(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG)) {
            int direction=(key&LEFT_FLAG)?-1:1;
            if(selected==0)cfg.ui_background=(cfg.ui_background+direction+5)%5;
            if(selected==1)cfg.ui_accent=(cfg.ui_accent+direction+4)%4;
            if(selected==2)cfg.ui_motion=!cfg.ui_motion;
            if(selected==3)cfg.ui_effects=!cfg.ui_effects;
            if(selected==4)cfg.menu_sounds=!cfg.menu_sounds;
            if(selected==5){cfg.menu_volume+=direction*10;if(cfg.menu_volume<0)cfg.menu_volume=100;if(cfg.menu_volume>100)cfg.menu_volume=0;}
            if(selected==11 && (key&A_FLAG))choose_wallpaper();
            if(selected==9)cfg.library_layout=(cfg.library_layout+direction+3)%3;
            if(selected==7) {
                cfg.home_layout=(cfg.home_layout+direction+CONFIG_HOME_LAYOUT_COUNT)%CONFIG_HOME_LAYOUT_COUNT;
                ui_set_merged_hosts(startup_hub || cfg.home_layout==CONFIG_HOME_HOST_HUB);
            }
            if(selected==8)cfg.ui_theme=(cfg.ui_theme+direction+CONFIG_THEME_COUNT)%CONFIG_THEME_COUNT;
            if(selected==10)cfg.ui_backdrop=(cfg.ui_backdrop+direction+4)%4;
            if(selected==6 && (key&A_FLAG)){cfg.ui_background=0;cfg.ui_accent=0;cfg.ui_motion=true;cfg.ui_effects=true;cfg.menu_sounds=true;cfg.menu_volume=18;}
            ui_set_appearance(cfg.ui_background,cfg.ui_accent);ui_set_motion(cfg.ui_motion);ui_set_effects(cfg.ui_effects);ui_set_theme(cfg.ui_theme);ui_set_backdrop(cfg.ui_backdrop);ui_set_library_layout(cfg.library_layout);ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);
#ifdef _XBOX
            audio_menu_configure(cfg.menu_sounds,cfg.menu_volume);
#endif
        }
    }
    ui_location_restore(location);
}

static void overlay_options_menu(void)
{
    static const char *menus[]={"Compact","Sidebar"};
    static const char *indicators[]={"Compact","Text only","Hidden"};
    int selected=0,location=ui_location_enter("Streaming interface");
    for(;;) {
        struct ui_setting rows[]={
            {"Desktop indicator",indicators[cfg.mouse_hud],"Compact badge, text without background, or hidden. Applied next session."},
            {"Quick menu style",menus[cfg.stream_menu_style],"Compact uses fewer pixels. Sidebar keeps the larger layout. Applied next session."}};
        const int kinds[]={UI_OPTION_CYCLE,UI_OPTION_CYCLE};
        ui_draw_settings_options("Streaming interface",rows,kinds,2,selected);ui_present();
        int key=wait_button();if(key&B_FLAG)break;
        if(key&(UP_FLAG|DOWN_FLAG))selected=!selected;
        if(key&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)) {
            int direction=key&LEFT_FLAG?-1:1;
            if(!selected)cfg.mouse_hud=(cfg.mouse_hud+direction+3)%3;
            else cfg.stream_menu_style=(cfg.stream_menu_style+direction+2)%2;
        }
    }
    ui_location_restore(location);
}
static void maintenance_menu(int selected)
{
    if(selected && !plat_restart_available())return;
    const char *title=selected?"Restart app?":"Reset app settings?";
    struct ui_setting confirmation[]={{"Cancel","Back","Return without changing settings."},
        {"Confirm",selected?"Restart app":"Reset app settings",selected?
        "Save preferences and reopen this app. Does not restart the Xbox.":
        "Reset preferences; keep saved PCs, pairing and named profiles."}};
    const int kinds[]={UI_OPTION_ACTION,UI_OPTION_ACTION};
    int confirm=0;
    for(;;) {
        ui_draw_settings_options(title,confirmation,kinds,2,confirm);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&(UP_FLAG|DOWN_FLAG))confirm=!confirm;
        if(key&A_FLAG){if(!confirm)return;break;}
    }
    if(!selected) {
        if(!config_reset_preferences(&cfg)){message(ICON_ERROR,"Settings not reset","Could not save preferences. Existing settings were preserved.");return;}
        ui_set_merged_hosts(startup_hub || cfg.home_layout==CONFIG_HOME_HOST_HUB);
        apply_ui_language();ui_set_appearance(cfg.ui_background,cfg.ui_accent);ui_set_motion(cfg.ui_motion);ui_set_effects(cfg.ui_effects);ui_set_theme(cfg.ui_theme);ui_set_backdrop(cfg.ui_backdrop);ui_set_library_layout(cfg.library_layout);
        ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);ui_set_exit_shortcut(cfg.quit_combo);
        plat_diagnostics_configure(cfg.diagnostic_log);
        message(ICON_CHECK,"Settings reset","Saved PCs, pairing and named profiles were kept.");
    } else {
        if(!config_save(&cfg)){message(ICON_ERROR,"Restart cancelled","Could not save preferences. Existing settings were preserved.");return;}
        if(!plat_restart_app())message(ICON_ERROR,"Restart unavailable","Could not reopen the current executable.");
    }
}

static void crt_screen_adjustment_menu(void)
{
    int selected=0,location=ui_location_enter("Screen Adjustment");
    for(;;) {
        char val_x[32],val_y[32],val_sx[32],val_sy[32],val_over[32],val_safe[32];
        snprintf(val_x,sizeof(val_x),"%+d px",cfg.crt_pos_x);
        snprintf(val_y,sizeof(val_y),"%+d px",cfg.crt_pos_y);
        snprintf(val_sx,sizeof(val_sx),"%d%%",cfg.crt_size_x);
        snprintf(val_sy,sizeof(val_sy),"%d%%",cfg.crt_size_y);
        snprintf(val_over,sizeof(val_over),"%d%% / edge",cfg.crt_overscan);
        snprintf(val_safe,sizeof(val_safe),"%d%% / edge",cfg.ui_safe_area);
        struct ui_setting rows[10];
        int kinds[10],map_action[10],n=0;
        rows[n].label="Horizontal position";rows[n].value=val_x;rows[n].help="Center picture horizontally (-20 to +20 px) without zooming or cropping.";kinds[n]=UI_OPTION_CYCLE;map_action[n++]=0;
        rows[n].label="Vertical position";rows[n].value=val_y;rows[n].help="Center picture vertically (-20 to +20 px) without zooming or cropping.";kinds[n]=UI_OPTION_CYCLE;map_action[n++]=1;
        rows[n].label="Horizontal size";rows[n].value=val_sx;rows[n].help="Adjust game picture horizontal width (80-110%). Ignored when Integer Scaling is On.";kinds[n]=UI_OPTION_CYCLE;map_action[n++]=6;
        rows[n].label="Vertical size";rows[n].value=val_sy;rows[n].help="Adjust game picture vertical height (80-110%). Ignored when Integer Scaling is On.";kinds[n]=UI_OPTION_CYCLE;map_action[n++]=7;
        rows[n].label="Game overscan";rows[n].value=val_over;rows[n].help="0-10% margin per edge for the streamed game image only. Independent from UI safe area.";kinds[n]=UI_OPTION_CYCLE;map_action[n++]=8;
        rows[n].label="UI safe area";rows[n].value=val_safe;rows[n].help="0-10% margin per edge for menus and HUDs only. Gameplay is not cropped. App restart required.";kinds[n]=UI_OPTION_CYCLE;map_action[n++]=2;
        rows[n].label="Center image";rows[n].value="Center";rows[n].help="Reset horizontal and vertical image position offsets to 0 px.";kinds[n]=UI_OPTION_ACTION;map_action[n++]=9;
        rows[n].label="CRT TV app layout";rows[n].value="Confirm...";rows[n].help="Offer 4:3 UI, 640x480 app target and 5% UI margin. Saves previous app display settings. Requires app restart; never changes console video timing.";kinds[n]=UI_OPTION_ACTION;map_action[n++]=3;
        if(cfg.crt_display_backup) {
            rows[n].label="Restore previous app display";rows[n].value="Confirm...";rows[n].help="Restore only the app target, layout and UI margin saved before CRT setup. Other preferences remain unchanged. App restart required.";kinds[n]=UI_OPTION_ACTION;map_action[n++]=4;
        }
        rows[n].label="Reset to default";rows[n].value="Reset";rows[n].help="Restore CRT position, size, overscan and integer scaling to defaults.";kinds[n]=UI_OPTION_ACTION;map_action[n++]=5;
        if(selected>=n)selected=n-1;
        ui_draw_settings_options("Screen Adjustment",rows,kinds,n,selected);ui_present();
        int key=wait_button();
        if(key&B_FLAG)break;
        if(key&UP_FLAG)selected=(selected+n-1)%n;
        if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(key&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)) {
            int d=(key&LEFT_FLAG)?-1:1;
            int act=map_action[selected];
            if(act==0){config_customize_stream(&cfg);cfg.crt_pos_x=cfg.crt_pos_x+d<-20?-20:cfg.crt_pos_x+d>20?20:cfg.crt_pos_x+d;}
            else if(act==1){config_customize_stream(&cfg);cfg.crt_pos_y=cfg.crt_pos_y+d<-20?-20:cfg.crt_pos_y+d>20?20:cfg.crt_pos_y+d;}
            else if(act==6){config_customize_stream(&cfg);cfg.crt_size_x=cfg.crt_size_x+d<80?80:cfg.crt_size_x+d>110?110:cfg.crt_size_x+d;}
            else if(act==7){config_customize_stream(&cfg);cfg.crt_size_y=cfg.crt_size_y+d<80?80:cfg.crt_size_y+d>110?110:cfg.crt_size_y+d;}
            else if(act==8){config_customize_stream(&cfg);cfg.crt_overscan=(cfg.crt_overscan+d+11)%11;}
            else if(act==2){cfg.ui_safe_area=(cfg.ui_safe_area+d+11)%11;}
            else if(act==9 && (key&A_FLAG)){config_customize_stream(&cfg);cfg.crt_pos_x=0;cfg.crt_pos_y=0;}
            else if(act==3 && (key&A_FLAG)) {
                if(confirm_action("CRT TV app layout?","This changes only the app render target, interface layout and UI margin. App restart required. Physical component output must be 480i, TV 16:9 mode Off.","Use CRT layout")) {
                    if(!config_crt_display_commit(&cfg,true))message(ICON_ERROR,"Display settings not saved","Current app display settings were preserved.");
                }
            } else if(act==4 && (key&A_FLAG)) {
                if(confirm_action("Restore app display?","This changes only the app render target, interface layout and UI margin. App restart required. Physical component output must be 480i, TV 16:9 mode Off.","Restore")) {
                    if(!config_crt_display_commit(&cfg,false))message(ICON_ERROR,"Display settings not saved","Current app display settings were preserved.");
                }
            } else if(act==5 && (key&A_FLAG)) {
                config_customize_stream(&cfg);cfg.crt_pos_x=0;cfg.crt_pos_y=0;cfg.crt_size_x=100;cfg.crt_size_y=100;cfg.crt_overscan=0;cfg.crt_integer_scale=0;cfg.ui_safe_area=0;
            }
        }
    }
    ui_location_restore(location);
}

static void crt_output_status_menu(void)
{
    int selected=0,location=ui_location_enter("Output Status");
    for(;;) {
        struct crt_output_status st;
        plat_crt_output_query(&st);
        char phys[64],plug[48],vbuf[24];
        crt_output_format_version(st.plugin_ver,vbuf,sizeof(vbuf));
        if(st.display_width>0 && st.display_height>0)
            snprintf(phys,sizeof(phys),"%dx%d%s %.2f Hz (%s)",st.display_width,st.display_height,
                     st.interlaced?"i":"p",st.refresh_hz_x100/100.0,crt_output_mode_short(&st));
        else
            snprintf(phys,sizeof(phys),"Unknown");
        if(st.plugin_detected)snprintf(plug,sizeof(plug),"Detected (%s)",vbuf);
        else snprintf(plug,sizeof(plug),"Not detected");
        struct ui_setting rows[5]={
            {"Detected physical mode",phys,"Reported by Xbox video hardware."},
            {"t240.xex plugin",plug,"External DashLaunch plugin via S240 v3 memory beacon."},
            {"CRT Retro (240p) ready",st.retro_240p_available?"Ready":"Unavailable","Requires console 480i (60 Hz) and verified t240.xex v2.0+."},
            {"Active 240p scanout",st.active_240p?"Active":"Inactive","Confirmed only when backbuffer 640x240 and t240.xex plugin_mode=1 both match."},
            {"Diagnostic detail",crt_output_reason_text(st.reason),"Press A to re-check current console video and plugin state."}
        };
        ui_draw_settings_page("Output Status",rows,5,selected);ui_present();
        int key=wait_button();
        if(key&B_FLAG)break;
        if(key&UP_FLAG)selected=(selected+4)%5;
        if(key&DOWN_FLAG)selected=(selected+1)%5;
    }
    ui_location_restore(location);
}

static void edit_custom_stream_resolution(void)
{
    char value[12];
    int width, height;
    snprintf(value,sizeof(value),"%dx%d",cfg.width,cfg.height);
    if(!run_smart_keyboard(SK_MODE_RESOLUTION,value,sizeof(value),"Custom stream resolution",
                           "Enter even width x height. 2560-wide is for streams up to 256 lines."))return;
    if(!crt_parse_stream_resolution(value,&width,&height)) {
        char logbuf[160];
        snprintf(logbuf,sizeof(logbuf),"[RESOLUTION] stage=resolution_editor rejected=%s\n",value);
        plat_log(logbuf);
        message(ICON_ERROR,"Unsupported stream resolution",
                "Use even width and height, e.g. 800x600 or 1024x768. 2560-wide is limited to 256 lines.");
        return;
    }
    if(width==cfg.width && height==cfg.height)return;

    config_customize_stream(&cfg);
    cfg.width=width;
    cfg.height=height;
    if((width==2560 && height==240) || (!crt_resolution_is_240p_class(height) && !(width==640 && height==480)) ||
       (cfg.crt_origin_preset==CONFIG_PROFILE_CRT_RETRO_240P && !(width==640 && height==240)))
        cfg.crt_origin_preset=0;
}

static bool settings_child_hidden(int child)
{
    if(child==MENU_CRT_PICTURE)return false;
    return settings_child_hidden_for_platform(child,
#ifdef _XBOX
                                             true
#else
                                             false
#endif
    );
}
static bool settings_item_hidden(int id)
{
    if(id==SET_TEST_BITRATE || id==SET_ADAPTIVE || id==SET_RECOVERY_INFO ||
       id==SET_ADVISOR || id==SET_LAUNCH_COVER || id==SET_GPU_POST_DEBLOCK)return true;
    if(id==SET_CRT_CLARITY) {
        if(config_is_crt_retro(&cfg))return true;
        return !(plat_crt_output_status()==1 || plat_resolve_ui_layout(cfg.ui_layout)==UI_LAYOUT_4_3 || cfg.display_mode==4 || cfg.crt_clarity || config_crt_profile(&cfg));
    }
    if(id==SET_CRT_RESTORE && !cfg.crt_display_backup)return true;
    return false;
}

#ifdef _XBOX
static bool update_confirm_prompt(const char *title, const char *body, const char *confirm_label)
{
    for (;;) {
        ui_draw_confirm(title, body, confirm_label);
        ui_present();
        int k = wait_button();
        if (k & B_FLAG) return false;
        if (k & A_FLAG) return true;
    }
}

static void app_updates_menu(void)
{
    int sel = 0;
    uint32_t last_rev = 0;
    struct update_status st;
    update_service_get_status(&st);
    last_rev = st.revision;
    if (st.restored_notice) {
        ui_toast_show(UI_TOAST_WARN, "Previous version restored.", plat_now_ms(), 3500u);
        update_service_clear_restored_notice();
        update_service_get_status(&st);
        last_rev = st.revision;
    }

    for (;;) {
        if (navigation_pending >= 0) break;
        uint32_t now = plat_now_ms();
        update_service_poll(&st, &last_rev);

        int row_count = 0;
        enum { ACT_PRIMARY, ACT_CHANNEL, ACT_AUTO, ACT_ROLLBACK } actions[6];
        if (st.state == UPD_READY || st.state == UPD_AVAILABLE ||
            st.state == UPD_DOWNLOADING || st.state == UPD_VERIFYING) {
            actions[row_count++] = ACT_PRIMARY;
        } else {
            actions[row_count++] = ACT_PRIMARY;
        }
        if (st.state != UPD_DOWNLOADING && st.state != UPD_VERIFYING) {
            actions[row_count++] = ACT_CHANNEL;
            actions[row_count++] = ACT_AUTO;
            if (st.has_previous && !st.rollback_pending)
                actions[row_count++] = ACT_ROLLBACK;
        }
        if (sel >= row_count) sel = row_count - 1;
        if (sel < 0) sel = 0;

        struct ui_update_view view;
        memset(&view, 0, sizeof(view));
        view.state = (int)st.state;
        view.channel = st.channel;
        view.auto_check = st.auto_check;
        view.has_previous = st.has_previous;
        view.rollback_pending = st.rollback_pending;
        view.migration_mode = st.migration_mode;
        view.installed_version = st.installed_version;
        view.installed_build = st.installed_build;
        view.available_version = st.available_version;
        view.available_build = st.available_build;
        view.status_text = st.status_key;
        if (st.available_build > 0) {
            /* The server only offers EN, ES and PT-BR notes. */
            int notes_language = ui_language_release_notes(ui_get_language());
            view.notes = notes_language == CONFIG_LANGUAGE_PT_BR ? st.notes_pt_br :
                         notes_language == CONFIG_LANGUAGE_SPANISH ? st.notes_es : st.notes_en;
        }
        view.download_total = st.download_total;
        view.download_done = st.download_done;
        view.speed_bps = st.speed_bps;
        view.progress_pct = st.progress_pct;

        ui_draw_app_updates(&view, sel, now);
        ui_present();

        int key = input_menu_pressed();
        if (!key) {
            plat_sleep_ms((st.state == UPD_CHECKING || st.state == UPD_DOWNLOADING || st.state == UPD_VERIFYING) ? 16 : 24);
            continue;
        }
        if (tab_key(key, UI_SETTINGS)) break;
        if (key & UP_FLAG) { sel = (sel + row_count - 1) % row_count; continue; }
        if (key & DOWN_FLAG) { sel = (sel + 1) % row_count; continue; }

        if (key & B_FLAG) {
            if (st.state == UPD_DOWNLOADING || st.state == UPD_VERIFYING) {
                update_service_cancel_download();
                continue;
            }
            break;
        }

        if ((key & X_FLAG) && st.state != UPD_DOWNLOADING && st.state != UPD_VERIFYING) {
            update_service_check_now();
            continue;
        }

        if (actions[sel] == ACT_CHANNEL && (key & (LEFT_FLAG | RIGHT_FLAG | A_FLAG))) {
            int next_ch = st.channel == 0 ? 1 : 0;
            if (next_ch == 1 && !update_confirm_prompt("Switch to Beta channel?",
                    "Beta releases may contain experimental fixes. Only opt in if you want to test upcoming updates.", "Enable Beta")) {
                continue;
            }
            cfg.update_channel = next_ch;
            config_save(&cfg);
            update_service_set_channel(cfg.update_channel);
            update_service_check_now();
            continue;
        }

        if (actions[sel] == ACT_AUTO && (key & (LEFT_FLAG | RIGHT_FLAG | A_FLAG))) {
            cfg.auto_update_check = !cfg.auto_update_check;
            config_save(&cfg);
            update_service_set_auto_check(cfg.auto_update_check);
            continue;
        }

        if (!(key & A_FLAG)) continue;

        if (actions[sel] == ACT_PRIMARY) {
            if (st.state == UPD_DOWNLOADING || st.state == UPD_VERIFYING) {
                update_service_cancel_download();
            } else if (st.state == UPD_READY) {
                if (update_confirm_prompt("Restart MoonX360?",
                        "MoonX360 will reopen through the launcher to apply the prepared update. Your settings are preserved.",
                        "Restart now")) {
                    config_save(&cfg);
                    if (!plat_restart_app())
                        message(ICON_ERROR, "Restart unavailable", "Could not reopen the launcher executable.");
                }
            } else if (st.state == UPD_AVAILABLE) {
                if (update_confirm_prompt("Download update?",
                        "Download and verify the signed update package now? You can cancel anytime with B.",
                        "Download update")) {
                    update_service_start_download();
                }
            } else {
                update_service_check_now();
            }
        } else if (actions[sel] == ACT_ROLLBACK) {
            if (update_confirm_prompt("Restore previous version?",
                    "MoonX360 will restore the previous verified executable on restart. Your moonlight settings are preserved.",
                    "Restore")) {
                char err[64];
                if (update_service_request_rollback(err, sizeof(err))) {
                    if (update_confirm_prompt("Restart MoonX360?",
                            "Restart now to restore the previous version?", "Restart now")) {
                        config_save(&cfg);
                        plat_restart_app();
                    }
                } else {
                    message(ICON_ERROR, "Restore unavailable", "Could not schedule rollback to previous version.");
                }
            }
        }
    }
}
#endif

static void settings_menu(void)
{
    bool stream_page=settings_initial_group==SETTINGS_STREAM;
    int page=stream_page?MENU_STREAM:MENU_SETTINGS;
    if(!stream_page && settings_initial_group>=0)
        for(int i=0;i<MENU_COUNT;i++)if(settings_pages[i].parent==MENU_SETTINGS && settings_pages[i].category==settings_initial_group){page=i;break;}
    int focus[MENU_COUNT]={0},tokens[MENU_COUNT];
    for(int t=0;t<MENU_COUNT;t++)tokens[t]=-1;
    settings_initial_group=-1;
    settings_navigation_page=stream_page?UI_STREAM:UI_SETTINGS;
    ui_set_settings_context(settings_navigation_page,settings_pages[page].category);
    int location=ui_location_enter(stream_page?"Stream":"Settings");
    if(page!=MENU_STREAM && page!=MENU_SETTINGS)tokens[page]=ui_location_enter(settings_pages[page].title);
    for (;;) {
        if(navigation_pending>=0)break;
        ui_set_settings_context(settings_navigation_page,settings_pages[page].category);
        if(profile_editor_active && profile_editor_save)break;
#ifdef _XBOX
        if(!profile_editor_active)ui_configure_layout(cfg.ui_layout,cfg.width,cfg.height);
#endif
        int sel=focus[page];
        static const char *labels[SET_COUNT] = {
            "Stream resolution", "Frames per second (FPS)", "Video bitrate (Mbps)", "Fast decode", "Renderer", "V-Sync",
            "Optimize game settings", "Play audio on PC", "Decoder benchmark",
            "Stream Profile", "Disconnect shortcut", "Calibrate sticks", "Save session report",
            "RTP packet size",
            "On-screen statistics", "Diagnostic capture", "View logs", "H.264 slices", "Bitrate comparisons",
            "Image quality", "Record session history", "Recent sessions", "Performance analysis",
            "Find PCs automatically (mDNS)", "UI resources", "Recovery information", "Network diagnostics",
            "Streaming recommendations", "Detected video output", "Interface resolution", "Interface layout", "Interface language", "CPU layout", "Decode workers", "Restart Xbox", "Shut down Xbox", "Profile management", "Xbox audio output", "Desktop Mode", "Save profile", "Launch coverage", "Latency diagnostics", "Periodic picture refresh", "UI safe area", "CRT Interlace Clarity (Experimental)", "CRT TV app layout", "Restore previous app display", "Refresh smoothing", "Smoothing strength", "Video decoder",
            "Scaling Filter", "Aspect Ratio", "Screen Adjustment", "Output Status", "Reset CRT Settings", "GPU post-deblock", "PC Guide Button",
            "CRT Preset", "Integer Scaling", "Frame Pacing (Experimental)", "Video codec", "Shared video frames", "CPU optimization",
        };
        static const char *helps[SET_COUNT] = {
            "Resolution requested from the PC for the next stream. A: enter a custom size. Left/Right: common sizes. "
            "Interface resolution and the Xbox video output are separate settings.",
            "24, 30, 40, 50 or 60 FPS requested from the host, without interpolation. Smooth defaults to 60 FPS. "
            "Higher rates cost more decode time; rates that do not divide the 60 Hz display may look uneven.",
            "Requested bitrate: 1-70 Mbps. Changing it keeps the current decoder and image settings, then selects Custom. Applies next connection.",
            "H.264 only: On skips the deblocking filter to save decode time, with softer edges. Off keeps the filter; "
            "under overload, automatic recovery may still skip it partially. No effect on MPEG-2. Changing it selects Custom. Applies next connection.",
            "GPU: the Xenos GPU converts and scales each frame (fastest). CPU modes are fallbacks if "
            "the GPU path misbehaves.",
            "Wait for the TV's refresh before showing a frame (no tearing). Off gives slightly lower latency.",
            "Sends the standard GameStream sops=1 optimization request. Resolution/FPS use mode=WxHxFPS; host support determines game/display changes.",
            "Also play the game's audio on the host PC's speakers.",
            "Decodes the recording of your first stream with and without the console's vector "
            "unit and shows the time per frame. Takes about a minute.",
            "Applies on the next connection.",
            "Hold for 2 seconds on one controller. L3/R3 mean clicking the sticks. "
            "The full shortcut is handled locally; the app keeps running on the PC.",
            "Filters small stick movements during streaming and rescales the remaining range. "
            "0% preserves the original input. Does not affect menu navigation.",
            "Saves last-session.txt in the moonlight folder after the stream stops. "
            "No disk writes or extra drawing while streaming; overwrites the previous report.",
            "1024 bytes is the default. Larger packets reduce packet count but may fragment on some networks. Existing saved values are kept until changed.",
            "Shows measured FPS, local drops, decode/render time, RTT, host processing, video payload and queues. "
            "Text updates once per second; one extra GPU quad per shown frame. Off avoids this cost. Applies next stream. "
            "Frame gaps are not packet loss; payload Mbps is not total link bandwidth.",
            "Keeps a bounded log in RAM. Saves connection checkpoints and flushes logs after stopping/failure. "
            "Sudden crashes may lose unsaved RAM lines; saved checkpoints remain. Off by default.",
            "Browse current and previous logs. Left/Right: source. Up/Down: lines. Start: ten lines. LB/RB: tabs. "
            "This is not a kernel crash dump.",
            "Next connection only: Auto uses 8 slices for 720p60, 12 for 1080p60. "
            "Overrides 8/12/16 are diagnostic requests, not guaranteed speedups. Decode workers: 3 or 4 in Decoder settings; rebuild FFmpeg when updating this version.",
            "Next session only. 720p: 10/15/18/25 Mbps; 1080p: 12/16/20/25 Mbps. "
            "Changes the next session bitrate, not a network speed test. Compare queues, recovery, decode p99 and shown FPS.",
            "GPU image processing, separate from the H.264 filter. Quality keeps smoothing; Auto Quality may use Fast after measurement. Changing it keeps Fast Decode and selects Custom. Next connection.",
            "Keep up to 32 small summaries on this console (16 KiB file). Old duplicates are discarded first. Written after stop, never during streaming. Off preserves existing history.",
            "Browse recent sessions for this console, including host, game, quality and measured results.",
            "Advice from measured sessions. Apply explicitly selects Standard / 720p30 / 12 Mbps for the next connection. Missing metrics remain unavailable.",
            "Discover GameStream hosts on the LAN using _nvstream._tcp.local. Cached hosts remain available. No subnet scan. Paused outside Home.",
            "Show actual UI resource usage.",
            "Current automatic H.264 recovery and latest-frame behavior. This page does not change decoder, queue or recovery policy.",
            "Last stopped session: H.264 payload, decode queue age, drops, RTT and Moonlight FEC counters. Exact packet loss remains unavailable.",
            "Recommendations separate RTP/FEC reconstruction pressure, decoder overload and frequent-refresh risk. No automatic reconnect or mid-game parameter changes. Applies after sustained evidence.",
            "Video output the Xbox reports (read-only). HDMI, VGA or component mode is set in the Xbox dashboard.",
            "Resolution MoonX360 draws at, for menus and the stream picture: Auto, widescreen 480p, 720p, 1080p or 640x480 (4:3). "
            "The Xbox scales it to its video output. Applies after restarting the app; it does not change the cable or TV mode.",
            "Auto follows the Xbox display configuration. Choose a fixed aspect for the menus and stream HUD. Changes apply immediately.",
            "Language of the MoonX360 menus. Auto follows the language set on the Xbox; languages without a catalog use English. "
            "Applies immediately. Game, PC and profile names and diagnostic logs are not translated.",
            "Balanced moves audio and input to HW0; Legacy keeps them on HW5 with presentation. Both keep the patched workers on HW1,2,4[,3]; Legacy does not restore the old worker map. Next connection; compare on hardware.",
            "H.264 decode threads. Four is the default; three use one per physical core. More threads are not automatically faster. Applies next connection.",
            "Restart the console after a confirmation. No action is sent to the PC.",
            "Shut down the console after a confirmation. No action is sent to the PC.",
            "Use, edit, rename or delete profiles from Stream Profile.",
            "Stereo by default. 5.1 requires a configured surround output; unavailable outputs use stereo.",
            "Back + R3 toggles Desktop. Y opens the keyboard, R3 opens actions. Configure pointer, scrolling and buttons here.",
            "Save effective stream, decoder, presentation and audio parameters as a new named profile.",
            "Cover time after first decoded frame. This timer does not detect game readiness.",
            "Last stopped session: local input, network, decode, presentation and audio timing. Enable Diagnostic capture for a bounded 45-second report.",
            "Asks the PC for a new full picture (keyframe) at the chosen interval: Off, 0.125, 0.25, 1-10, 15, 20, 30, 45 or 60 seconds. "
            "Separate from automatic error recovery, which stays active. Applies next stream.",
            "0-10% margin per edge for menus and HUDs only. Gameplay is not cropped. App restart required.",
            "Optional vertical luma filter for measured 480i output and SD streams. No temporal IDR smoothing. May soften fine detail; compare on the TV. Falls back when unavailable.",
            "Offer 4:3 UI, 640x480 app target and 5% UI margin. Saves previous app display settings. Requires app restart; never changes console video timing.",
            "Restore only the app target, layout and UI margin saved before CRT setup. Other preferences remain unchanged. App restart required.",
            "Off by default. GPU Smooth (Experimental) mixes two raw YUV pictures for two presentations after a selected decoded IDR. Cached pipeline and an extra YUV slot are required. Failure bypasses to Fast. Check smoothing-session.txt for actual blended Present calls. Next session.",
            "Low uses at most 10% then 4% previous picture; Medium at most 15% then 7%. Motion/difference gates may bypass. This heuristic cannot guarantee clean history. Does not change refresh frequency. Next session.",
            "FFmpeg is the stable default. System GPU is unavailable in this build and blocks connection. Auto uses FFmpeg. Applies next session; independent of renderer and saved stream profiles.",
            "GPU scaling filter: Auto, Point / Nearest, Bilinear or Sharp-Bilinear.",
            "Video presentation: Fit to screen (default), Pixel-to-pixel (1:1), Crop to 4:3, 16:9, Stretch or Custom.",
            "Adjust CRT position offset, UI safe area margin and optional 4:3 CRT app layout.",
            "Inspect console video mode, t240.xex detection and active 240p/480i output status.",
            "Restore CRT Picture scaling filter, clarity, aspect ratio and position defaults.",
            "Off by default (lowest GPU cost). On enables the Xenos post-deblock shader only when the host sends H.264 IDC=1. Never modifies H.264 reference frames. Next session.",
            "Hold Start + LB for 350 ms to press the Xbox/Guide button on your PC. The console Guide button remains unchanged.",
            "Choose a CRT Picture preset (CRT Standard 480, CRT Retro 4:3, CRT Integer Sharp or CRT Low Latency).",
            "Scale by integer multiples to preserve crisp pixels with letterboxing and pillarboxing.",
            "Experimental queue and refresh cadence mode for frame pacing research. Baseline is the default.",
            "Auto tries MPEG-2 at 1080p60. MPEG-2 tries the Sunshine extension at any supported size. Unsupported hosts use H.264.",
            "Experimental direct use of decoder memory by the GPU. Requires a compatible YUV layout. Applies next session.",
            "Optimized uses the bit-exact H.264 deblocking, slice, CABAC and MPEG-2 motion paths measured on this console. Experimental adds MPEG-2 coefficient, clearing and transform paths still under test. Legacy decoder restores the previous CPU paths. Same picture either way. Next connection.",
        };
        char val[SET_COUNT][128];
        snprintf(val[SET_VIDEO_CODEC],128,"%s",stream_codec_name(cfg.stream_codec));
        snprintf(val[SET_SHARED_VIDEO],128,"%s",cfg.shared_video_frames?"Experimental":"Off");
        /* 2 (Experimental) adds the Moonlight360 v0.6.1 MPEG-2 paths that are still under test. */
        snprintf(val[SET_CPU_OPT],48,"%s",cfg.h264_cpu_opt==0?"Legacy decoder":cfg.h264_cpu_opt==2?"Experimental":"Optimized");
        snprintf(val[SET_DECODER_BACKEND],128,"%s",cfg.decoder_backend==VIDEO_DECODER_AUTO?"Auto (FFmpeg)":video_decoder_name(cfg.decoder_backend));
        snprintf(val[SET_REFRESH_SMOOTHING],128,"%s",cfg.refresh_smoothing?"GPU Smooth (Experimental)":"Off");
        snprintf(val[SET_SMOOTHING_STRENGTH],128,"%s",cfg.smoothing_strength?"Medium":"Low");
        snprintf(val[SET_UI_SAFE_AREA],128,"%d%% / edge",cfg.ui_safe_area);
        snprintf(val[SET_CRT_CLARITY],128,"%s",plat_crt_output_status()==1 || cfg.crt_clarity?(cfg.crt_clarity?"On":"Off"):"Unavailable (480i)");
        snprintf(val[SET_CRT_SCALING],128,"%s",config_crt_scaling_name(cfg.crt_scaling));
        snprintf(val[SET_CRT_ASPECT],128,"%s",config_crt_aspect_name(cfg.crt_aspect));
        snprintf(val[SET_CRT_SCREEN_ADJ],128,"%s","Open");
        {
            struct crt_output_status ost;
            plat_crt_output_query(&ost);
            snprintf(val[SET_CRT_OUTPUT_STATUS],128,"%s",
                     ost.active_240p?"240p (active)":
                     (ost.console_output_kind==CRT_OUTPUT_480I?(ost.plugin_detected?"480i (t240 OK)":"480i"):crt_output_mode_short(&ost)));
        }
        snprintf(val[SET_CRT_RESET],128,"%s","Reset");
        snprintf(val[SET_GPU_POST_DEBLOCK],128,"%s",cfg.gpu_post_deblock?"On":"Off");
        snprintf(val[SET_PC_GUIDE],128,"%s",cfg.pc_guide_enabled?"On (Start + LB, 350 ms)":"Off");
        snprintf(val[SET_CRT_PRESET],128,"%s",config_crt_preset_name(config_match_crt_preset(&cfg)));
        snprintf(val[SET_CRT_INTEGER_SCALE],128,"%s",cfg.crt_integer_scale?"On":"Off");
        snprintf(val[SET_FRAME_PACING],128,"%s",frame_pacing_mode_name(cfg.frame_pacing_mode));
        snprintf(val[SET_CRT_SETUP],128,"Confirm...");
        snprintf(val[SET_CRT_RESTORE],128,"%s",cfg.crt_display_backup?"Confirm...":"No backup");
        snprintf(val[SET_REMOTE_INPUT],48,"%s","Back + R3");
        snprintf(val[SET_AUDIO_MODE],48,"%s",cfg.audio_mode?"5.1":"Stereo");
        snprintf(val[SET_USER_PROFILES],48,"Manage");
        snprintf(val[SET_SAVE_PROFILE],48,"Save");
        snprintf(val[SET_LAUNCH_COVER],48,"%d s",cfg.launch_cover_ms/1000);
        if(cfg.refresh_interval_ms==125)snprintf(val[SET_REFRESH_INTERVAL],48,"0.125 s");
        else if(cfg.refresh_interval_ms==250)snprintf(val[SET_REFRESH_INTERVAL],48,"0.25 s");
        else if(cfg.refresh_interval_ms)snprintf(val[SET_REFRESH_INTERVAL],48,"%d s",cfg.refresh_interval_ms/1000);
        else snprintf(val[SET_REFRESH_INTERVAL],48,"Off");
        struct ui_setting rows[SET_COUNT];
        int map[SET_COUNT],children[SET_COUNT],kinds[SET_COUNT];   /* row -> setting id and interaction */
        int b, i, n = 0;

        snprintf(val[SET_RES], 48, "%dx%d", cfg.width, cfg.height);
        snprintf(val[SET_FPS], 48, "%d FPS", cfg.fps);
        snprintf(val[SET_BITRATE], 48, "%d Mbps", cfg.bitrate_kbps / 1000);
        struct stream_options effective;
        config_profile_capture(&effective,&cfg);
        char profile_summary[192];
        bool experimental=config_video_preset(&cfg)==CONFIG_PROFILE_1080_SMOOTH || config_video_preset(&cfg)==CONFIG_PROFILE_H264_LEAN_1080 || config_video_preset(&cfg)==CONFIG_PROFILE_QUALITY;
        snprintf(profile_summary,sizeof(profile_summary),"%dx%d | %d FPS | %.1f Mbps%s%s",cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps/1000.0,
            experimental?". ":"",experimental?ui_translate("Experimental: performance may drop on Xbox 360."):"");
#ifndef XDK_H264_REFERENCE_MODE
#define XDK_H264_REFERENCE_MODE 0
#endif
        snprintf(val[SET_FAST],48,"%s",fast_decode_name(XDK_H264_REFERENCE_MODE==1?0:effective.fast_decode));
        snprintf(val[SET_RENDERER], 48, "%s", cfg.renderer == RENDERER_GPU ? "GPU" :
                 cfg.renderer == RENDERER_CPU ? "CPU" : "CPU + colour matrix");
        snprintf(val[SET_VSYNC], 48, "%s", cfg.vsync ? "On" : "Off");
        snprintf(val[SET_SOPS], 48, "%s", cfg.sops ? "On" : "Off");
        snprintf(val[SET_AUDIO], 48, "%s", cfg.local_audio ? "On" : "Off");
        snprintf(val[SET_BENCH],48,"Run test");
        {
            snprintf(val[SET_PRESET], 128, "%s", selected_profile_name());
        }
        snprintf(val[SET_EXIT], 48, "%s", cfg.quit_combo == 1 ? "Back+Start+LB+RB" : "LB+RB+L3+R3");
        snprintf(val[SET_DEADZONE], 48, "L %d-%d%% | R %d-%d%%", cfg.left_min,cfg.left_max,cfg.right_min,cfg.right_max);
        snprintf(val[SET_ADAPTIVE],48,"%s",cfg.adaptive_quality?"Recommendations":"Off");
        char display_info[128];plat_display_info(display_info,sizeof(display_info));
        snprintf(val[SET_DISPLAY_INFO],48,"%s",display_info);
        static const char *display_modes[]={"Auto","480p","720p","1080p","640x480 (4:3)"};
        snprintf(val[SET_DISPLAY_MODE],48,"%s",display_modes[cfg.display_mode]);
        if(cfg.ui_layout==UI_LAYOUT_AUTO)
            snprintf(val[SET_UI_LAYOUT],48,"%s (%s)",ui_translate("Auto"),
                     ui_layout_name(plat_resolve_ui_layout(cfg.ui_layout)));
        else snprintf(val[SET_UI_LAYOUT],48,"%s",ui_layout_name(cfg.ui_layout));
        if(cfg.language==CONFIG_LANGUAGE_AUTO)snprintf(val[SET_LANGUAGE],64,"%s",ui_translate("Auto (Xbox language)"));
        else snprintf(val[SET_LANGUAGE],64,"%s",ui_language_native_name(cfg.language));
        snprintf(val[SET_CPU_LAYOUT],48,"%s",cfg.thread_layout?"Balanced":"Legacy");
        snprintf(val[SET_WORKERS],48,"%d",cfg.decode_workers);
        snprintf(val[SET_RESTART],48,"%s",plat_power_available()?"Confirm...":"Unavailable");
        snprintf(val[SET_SHUTDOWN],48,"%s",plat_power_available()?"Confirm...":"Unavailable");
        snprintf(val[SET_REPORT], 48, "%s", cfg.session_report ? "On" : "Off");
        snprintf(val[SET_PACKET], 48, "%d bytes", cfg.packet_size);
        static const char *overlay_names[]={"Off","Simple","Detailed","Developer"};
        snprintf(val[SET_OVERLAY],48,"%s",overlay_names[config_overlay_mode(&cfg)]);
        snprintf(val[SET_IMAGE_QUALITY],48,"%s",effective.image_quality==1?"Fast":effective.image_quality==2?"Quality":"Auto Quality");
        snprintf(val[SET_HISTORY],48,"%s",cfg.history_enabled?"On":"Off");
        snprintf(val[SET_HISTORY_VIEW],48,ui_translate("%d sessions"),session_history.count);
        snprintf(val[SET_ADVISOR],48,"View analysis");
        snprintf(val[SET_NETWORK_INFO],48,"View metrics");
        snprintf(val[SET_LATENCY_INFO],48,"View last session");
        snprintf(val[SET_MDNS],48,"%s",cfg.mdns_discovery?"On":"Off");
        snprintf(val[SET_MEMORY],48,"View usage");
        snprintf(val[SET_RECOVERY_INFO],48,"Automatic (current)");
        snprintf(val[SET_LOG_CAPTURE], 48, "%s", cfg.diagnostic_log ? "On" : "Off");
        snprintf(val[SET_LOG_VIEW],48,"View logs");
        snprintf(val[SET_TEST_BITRATE], 48, "%d Mbps", cfg.bitrate_kbps/1000);
        if (cfg.slice_count) snprintf(val[SET_SLICES], 48, "%d", cfg.slice_count);
        else snprintf(val[SET_SLICES], 48, "Auto");

        for (i = 0; i < SETTINGS_ENTRY_COUNT; i++) {
            const struct settings_menu_entry *entry=settings_entries+i;
            if(entry->page!=page)continue;
            if(profile_editor_active && (entry->setting==SET_PRESET || entry->setting==SET_LAUNCH_COVER))continue;
            int id=entry->setting;
            if(id<0) {
                int child=entry->child;
#ifndef _XBOX
                if(child==MENU_AURORA || child==MENU_ARTWORK_CACHE || child==MENU_FILE_EXPLORER)continue;
#endif
                if(settings_child_hidden(child))continue;
                rows[n].label=settings_pages[child].title;rows[n].value="Open";rows[n].help=settings_pages[child].help;
                kinds[n]=(child==MENU_RESTART_APP || child==MENU_RESET_APP)?UI_OPTION_ACTION:UI_OPTION_OPEN;
                if(child==MENU_RESTART_APP)rows[n].value=plat_restart_available()?"Confirm...":"Unavailable";
                if(child==MENU_RESET_APP)rows[n].value="Confirm...";
                map[n]=-1;children[n++]=child;continue;
            }
#ifndef _XBOX
            if (id==SET_VIDEO_CODEC || id==SET_SHARED_VIDEO) continue;
#endif
            if (cfg.stream_codec==STREAM_CODEC_MPEG2 && (id==SET_FAST || id==SET_SLICES || id==SET_WORKERS || id==SET_GPU_POST_DEBLOCK)) continue;
            if (settings_item_hidden(id))
                continue;
            if (id == SET_RENDERER && !plat_has_renderer_choice())
                continue;
            if (id == SET_BENCH && !plat_benchmark_available())
                continue;
            if ((id == SET_OVERLAY || id == SET_LOG_CAPTURE || id == SET_LOG_VIEW) && !plat_has_diagnostics())
                continue;
            rows[n].label = labels[id];
            rows[n].value = id==SET_DISPLAY_INFO?display_info:val[id];
            rows[n].help = id==SET_PRESET?profile_summary:helps[id];
            kinds[n]=settings_kind(id);children[n]=-1;map[n++] = id;
        }

        if(profile_editor_active && page==MENU_STREAM) {
            rows[n].label="Save profile changes";rows[n].value="Save";rows[n].help="B cancels unsaved changes. Factory presets can only be saved as a new profile.";
            kinds[n]=UI_OPTION_ACTION;children[n]=-1;map[n++]=SET_SAVE_PROFILE;
        }
        if(sel>=n)sel=focus[page]=n-1;
        ui_draw_settings_options(settings_pages[page].title,rows,kinds,n,sel);
        ui_present();
        b = wait_button();
        if(navigation_pending>=0 || tab_key(b,settings_navigation_page))break;
        if (b & UP_FLAG) focus[page]=(sel+n-1)%n;
        if (b & DOWN_FLAG) focus[page]=(sel+1)%n;
        if (b & B_FLAG) {
            if(settings_pages[page].parent<0)break;
            if(tokens[page]>=0)ui_location_restore(tokens[page]);
            tokens[page]=-1;page=settings_pages[page].parent;continue;
        }
        if(page==MENU_APPEARANCE_SCREEN && (b&X_FLAG)){appearance_menu();continue;}
        if(page==MENU_HISTORY && (b&X_FLAG)) {
            ui_location_restore(tokens[page]);
            int branch=ui_location_enter("Appearance and display");
            ui_set_settings_context(UI_SETTINGS,SETTINGS_APPEARANCE);
            overlay_options_menu();ui_location_restore(branch);
            tokens[page]=ui_location_enter(settings_pages[page].title);continue;
        }
        if((b&(A_FLAG|PLAY_FLAG)) && children[sel]>=0) {
            int child=children[sel];
            int branch=ui_location_enter(settings_pages[child].title);
            switch(child) {
            case MENU_HOSTS:hosts_menu(UI_SETTINGS);break;
            case MENU_HOST_DETAILS:host_details();break;
            case MENU_CONNECTION_TEST:connection_diagnosis_menu();break;
            case MENU_ABOUT_INFO:message(ICON_INFO,"MoonX360 v" MOONX_VERSION,"MoonX360 / Xbox 360. Based on Xenonlight and Moonlight (GPLv3). Components: FFmpeg, mbedTLS, Monocypher, Opus, ENet, nanors and stb. Inter Regular/Semibold: SIL Open Font License. Full licenses are included in the release package and source tree.");break;
            case MENU_APPEARANCE:appearance_menu();break;
            case MENU_STREAM_UI:overlay_options_menu();break;
            case MENU_RESTART_APP:maintenance_menu(1);break;
            case MENU_RESET_APP:maintenance_menu(0);break;
#ifdef _XBOX
            case MENU_AURORA:aurora_integration_menu();break;
            case MENU_ARTWORK_CACHE:artwork_cache_menu();break;
            case MENU_FILE_EXPLORER:file_explorer_hub_menu();break;
            case MENU_APP_UPDATES:app_updates_menu();break;
#endif
            default:tokens[child]=branch;page=child;continue;
            }
            ui_location_restore(branch);continue;
        }
        if (map[sel]>=0 && (b & (LEFT_FLAG | RIGHT_FLAG | A_FLAG))) {
            int d = (b & LEFT_FLAG) ? -1 : 1;
            int branch=ui_location_enter(NULL);
            switch(map[sel]) {
            case SET_FPS:case SET_BITRATE:case SET_FAST:case SET_RENDERER:case SET_VSYNC:case SET_SOPS:case SET_AUDIO:case SET_AUDIO_MODE:
            case SET_PACKET:case SET_SLICES:case SET_IMAGE_QUALITY:case SET_ADAPTIVE:case SET_CPU_LAYOUT:case SET_WORKERS:case SET_TEST_BITRATE:
            case SET_CRT_SCALING:case SET_CRT_ASPECT:case SET_CRT_PRESET:case SET_CRT_INTEGER_SCALE:case SET_FRAME_PACING:case SET_GPU_POST_DEBLOCK:
                config_customize_stream(&cfg);break;
            }
            switch (map[sel]) {
            case SET_REMOTE_INPUT:if(b&A_FLAG)pointer_settings_menu();break;
            case SET_NETWORK_INFO:if(b&A_FLAG)network_diagnostics_menu();break;
            case SET_LATENCY_INFO:if(b&A_FLAG)latency_diagnostics_menu();break;
            case SET_MDNS:cfg.mdns_discovery=!cfg.mdns_discovery;break;
            case SET_MEMORY:if(b&A_FLAG)ui_memory_menu();break;
            case SET_RECOVERY_INFO:break;
            case SET_OVERLAY: cfg.overlay_mode=(config_overlay_mode(&cfg)+d+4)%4;cfg.stats_overlay=cfg.overlay_mode!=0;break;
            case SET_IMAGE_QUALITY:config_customize_stream(&cfg);cfg.image_quality=(cfg.image_quality+d+3)%3;break;
            case SET_HISTORY:cfg.history_enabled=!cfg.history_enabled;break;
            case SET_HISTORY_VIEW:if(b&A_FLAG)history_menu();break;
            case SET_ADVISOR:if(b&A_FLAG)advisor_menu();break;
            case SET_LOG_CAPTURE:
                cfg.diagnostic_log = !cfg.diagnostic_log;
                plat_diagnostics_configure(cfg.diagnostic_log);
                break;
            case SET_LOG_VIEW:
                if (b & A_FLAG) log_viewer();
                break;
            case SET_PACKET: {
                static const int sizes[] = { 1024, 1200, 1392 };
                int packet = -1, j;
                for (j = 0; j < 3; j++) if (cfg.packet_size == sizes[j]) packet = j;
                packet = packet < 0 ? (d > 0 ? 0 : 2) : (packet + d + 3) % 3;
                cfg.packet_size = sizes[packet];
                break;
            }
            case SET_PRESET:if(b&A_FLAG)stream_profile_menu();else cycle_stream_profile(d);break;
            case SET_SAVE_PROFILE:if(b&A_FLAG){if(profile_editor_active)profile_editor_save=true;else save_current_profile();}break;
            case SET_LAUNCH_COVER:
                if(b&A_FLAG)launch_defaults_menu();
                else {
                    struct config next=cfg;
                    next.launch_cover_ms=((cfg.launch_cover_ms/1000+d+11)%11)*1000;
                    if(config_save(&next))cfg=next;
                    else message(ICON_ERROR,"Settings not saved","Could not save settings. Current selection was preserved.");
                }
                break;
            case SET_EXIT: cfg.quit_combo = !cfg.quit_combo; break;
            case SET_PC_GUIDE: cfg.pc_guide_enabled = !cfg.pc_guide_enabled; break;
            case SET_DEADZONE:if(b&A_FLAG)calibrate_sticks();break;
            case SET_ADAPTIVE:cfg.adaptive_quality=!cfg.adaptive_quality;break;
            case SET_REFRESH_SMOOTHING:config_customize_stream(&cfg);cfg.refresh_smoothing=!cfg.refresh_smoothing;break;
            case SET_SMOOTHING_STRENGTH:cfg.smoothing_strength=!cfg.smoothing_strength;break;
            case SET_GPU_POST_DEBLOCK:cfg.gpu_post_deblock=!cfg.gpu_post_deblock;break;
            case SET_REFRESH_INTERVAL:{
                cfg.refresh_interval_ms=config_cycle_refresh_interval(cfg.refresh_interval_ms,d);break;
            }
            case SET_UI_SAFE_AREA:cfg.ui_safe_area=(cfg.ui_safe_area+d+11)%11;break;
            case SET_CRT_CLARITY:
                if(plat_crt_output_status()==1 || cfg.crt_clarity){config_customize_stream(&cfg);cfg.crt_clarity=!cfg.crt_clarity;}
                else message(ICON_INFO,"CRT Clarity unavailable","480i interlaced console output is required to enable CRT Clarity.");
                break;
            case SET_CRT_SCALING:cfg.crt_scaling=config_cycle_crt_scaling(cfg.crt_scaling,d);break;
            case SET_CRT_ASPECT:cfg.crt_aspect=config_cycle_crt_aspect(cfg.crt_aspect,d);break;
            case SET_CRT_PRESET:config_apply_crt_preset(&cfg,config_cycle_crt_preset(config_match_crt_preset(&cfg),d));break;
            case SET_CRT_INTEGER_SCALE:cfg.crt_integer_scale=!cfg.crt_integer_scale;break;
            case SET_FRAME_PACING:cfg.frame_pacing_mode=frame_pacing_cycle_mode(cfg.frame_pacing_mode,d);break;
            case SET_CRT_SCREEN_ADJ:if(b&A_FLAG)crt_screen_adjustment_menu();break;
            case SET_CRT_OUTPUT_STATUS:if(b&A_FLAG)crt_output_status_menu();break;
            case SET_CRT_RESET:
                if((b&A_FLAG) && confirm_action("Reset CRT Settings?","Restore Scaling Filter, CRT Clarity, Aspect Ratio, Screen Position and Safe Area to CRT defaults.","Reset"))
                    config_crt_reset_settings(&cfg);
                break;
            case SET_CRT_SETUP:case SET_CRT_RESTORE:if(b&A_FLAG) {
                bool restore=map[sel]==SET_CRT_RESTORE;
                if(confirm_action(restore?"Restore app display?":"CRT TV app layout?",
                    "This changes only the app render target, interface layout and UI margin. App restart required. Physical component output must be 480i, TV 16:9 mode Off.",restore?"Restore":"Use CRT layout")) {
                    if(!config_crt_display_commit(&cfg,!restore))message(ICON_ERROR,"Display settings not saved","Current app display settings were preserved.");
                }
                break;
            }
            case SET_DISPLAY_INFO:break;
            case SET_DISPLAY_MODE:cfg.display_mode=(cfg.display_mode+d+5)%5;break;
            case SET_UI_LAYOUT:cfg.ui_layout=(cfg.ui_layout+d+UI_LAYOUT_COUNT)%UI_LAYOUT_COUNT;break;
            case SET_LANGUAGE:cfg.language=ui_language_cycle(cfg.language,d);apply_ui_language();break;
            case SET_CPU_LAYOUT:cfg.thread_layout=!cfg.thread_layout;break;
            case SET_WORKERS:cfg.decode_workers=cfg.decode_workers==3?4:3;break;
            case SET_CPU_OPT:{static const int order[3]={1,2,0};int k=0;while(k<2&&order[k]!=cfg.h264_cpu_opt)k++;
                cfg.h264_cpu_opt=order[(k+(d<0?2:1))%3];break;}
            case SET_RESTART:case SET_SHUTDOWN:if((b&A_FLAG) && plat_power_available())power_menu(map[sel]==SET_RESTART);break;
            case SET_REPORT: cfg.session_report = !cfg.session_report; break;
            case SET_RES: {
                if(b&A_FLAG) {
                    edit_custom_stream_resolution();
                    break;
                }
                static const int all_res[][2] = {
                    { 256, 240 }, { 320, 240 }, { 400, 240 }, { 432, 240 },
                    { 640, 240 }, { 640, 480 }, { 854, 480 }, { 960, 540 },
                    { 1280, 720 }, { 1920, 1080 }, { 1280, 240 }, { 1920, 240 },
                    { 800, 600 }, { 1024, 768 }, { 2560, 240 },
                    { 426, 240 }, { 640, 360 }, { 1152, 648 }, { 1600, 900 }
                };
                int count = (int)(sizeof(all_res) / sizeof(all_res[0]));
                int cur = 8; /* default near 1280x720 if unrecognized */
                for (int k = 0; k < count; k++)
                    if (all_res[k][0] == cfg.width && all_res[k][1] == cfg.height) { cur = k; break; }
                cur = (cur + d + count) % count;
                config_customize_stream(&cfg);
                cfg.width = all_res[cur][0];
                cfg.height = all_res[cur][1];
                if ((cfg.width == 2560 && cfg.height == 240) ||
                    (cfg.height > 240 && !(cfg.width == 640 && cfg.height == 480)) ||
                    (cfg.crt_origin_preset == CONFIG_PROFILE_CRT_RETRO_240P && !(cfg.width == 640 && cfg.height == 240)))
                    cfg.crt_origin_preset = 0;
                break;
            }
            case SET_FPS: config_customize_stream(&cfg);cfg.fps = config_cycle_fps(cfg.fps, d); break;
            case SET_BITRATE:
                config_customize_stream(&cfg);
                cfg.bitrate_kbps = config_step_bitrate(cfg.bitrate_kbps, d);
                break;
            case SET_TEST_BITRATE: config_customize_stream(&cfg);cfg.bitrate_kbps = config_test_bitrate(&cfg,d); break;
            case SET_SLICES: cfg.slice_count = config_cycle_slices(cfg.slice_count, d); break;
            case SET_VIDEO_CODEC: config_customize_stream(&cfg);cfg.stream_codec=(cfg.stream_codec+d+STREAM_CODEC_COUNT)%STREAM_CODEC_COUNT;break;
            case SET_SHARED_VIDEO: cfg.shared_video_frames=!cfg.shared_video_frames;break;
            case SET_FAST: config_customize_stream(&cfg);cfg.fast_decode = !cfg.fast_decode; break;
            case SET_DECODER_BACKEND: cfg.decoder_backend=(video_decoder_validate(cfg.decoder_backend)+d+VIDEO_DECODER_COUNT)%VIDEO_DECODER_COUNT; break;
            case SET_RENDERER: cfg.renderer = (cfg.renderer + d + RENDERER_COUNT) % RENDERER_COUNT; break;
            case SET_VSYNC: cfg.vsync = !cfg.vsync; break;
            case SET_SOPS: cfg.sops = !cfg.sops; break;
            case SET_AUDIO_MODE: cfg.audio_mode=!cfg.audio_mode; break;
            case SET_AUDIO: cfg.local_audio = !cfg.local_audio; break;
            case SET_BENCH:
                if (b & A_FLAG)
                    plat_run_benchmark();
                break;
            }
            ui_location_restore(branch);
        }
    }
    if (!profile_editor_active && !config_save(&cfg))
        message(ICON_INFO, "Settings kept for this session", "Couldn't save moonlight.ini. Check that the app folder is writable.");
    ui_set_exit_shortcut(cfg.quit_combo);
    ui_location_restore(location);
    settings_navigation_page=-1;ui_set_settings_context(-1,-1);
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
}

/* ------------------------------------------------------------ pairing */

struct pair_job {
    char pin[5];
    bool ok;
};

static void *pair_task(void *arg)
{
    struct pair_job *j = (struct pair_job *)arg;
    j->ok = gs_pair(&server, j->pin);
    return NULL;
}

static void draw_pair(void *ctx, uint32_t t)
{
    struct pair_job *j = (struct pair_job *)ctx;
#ifdef _XBOX
    if(launch_active()){launch_set_status(plat_atomic_load(&task_cancel)?LAUNCH_CANCELLING:LAUNCH_PAIRING);return;}
#endif
    struct ui_host h = host_view();
    if(plat_atomic_load(&task_cancel))ui_draw_busy("Pairing","Cancelling...",t);
    else ui_draw_pair(&h, j->pin, t);
}

struct connection_event {
    const char *stage;
    const char *code;
    int http_status;
    uint32_t request_ms;
};
static struct connection_event connection_events[8];
static unsigned connection_event_next;

static void connection_note(const char *stage,const char *code)
{
    struct connection_event *e=connection_events+(connection_event_next++ % 8);
    e->stage=stage;
    e->code=code;
    e->http_status=0;e->request_ms=0;
    if(!strncmp(stage,"PAIRING",7) || !strcmp(stage,"CHECKING_HOST") ||
       !strcmp(stage,"LOADING_APPS") || !strcmp(stage,"LAUNCHING_APP"))
        gs_request_diagnostics(&e->http_status,&e->request_ms);
}

static void do_pair_from(int line)
{
    {char trace[80];snprintf(trace,sizeof(trace),"[PAIR] request source=app.c:%d direct=%d\n",line,(int)aurora_direct_active);plat_log(trace);}
    if(!require_identity())return;
    discovery_pause();
    char previous_pin[5]={0};
    for(;;) {
        struct pair_job job={0};
        unsigned char r[4];
        crypto_random(r,sizeof(r));
        for(int i=0;i<4;i++)job.pin[i]=(char)('0'+r[i]%10);
#ifdef _XBOX
        if(launch_active())memcpy(job.pin,launch_pair_pin,sizeof(job.pin));
#endif
        if(!strcmp(job.pin,previous_pin))job.pin[3]=job.pin[3]=='9'?'0':job.pin[3]+1;
        memcpy(previous_pin,job.pin,sizeof(previous_pin));
        task_state(HOST_PAIRING);
        task_limit_ms=85000;
        run_task(pair_task,&job,draw_pair,&job);
        enum gs_error_code error=gs_error_kind();
        bool timed_out=task_timed_out || error==GS_ERROR_TIMEOUT;
        const char *stage=gs_pairing_stage();
        bool waiting_for_pin=!strcmp(stage,"PAIRING_WAIT_PIN") && error!=GS_ERROR_IDENTITY;
        connection_note(stage,job.ok?"OK":task_was_cancelled?"CANCELLED":
            timed_out?"PAIRING_TIMEOUT":error==GS_ERROR_IDENTITY?"HOST_IDENTITY_CHANGED":"PAIRING_REJECTED");
        if(task_was_cancelled || task_start_failed || job.ok)return;
#ifdef _XBOX
        if(launch_active())launch_end();
#endif
        char pairing_error[256];
        snprintf(pairing_error,sizeof(pairing_error),"%s",gs_error());
        const char *help=timed_out?"The PIN expired. Open PIN on your PC and try again.":error==GS_ERROR_IDENTITY?
            "This PC's saved certificate could not be verified.":
            pairing_error;
        const struct ui_setting rows[]={
            {"New PIN","Try again",help},
            {"Repair connection","Open","Use this after reinstalling the host or replacing its certificate."},
            {"Connection diagnostics","Open","Check the connection and see technical details."},
            {"Forget this PC","Confirm","Remove this PC from your console's saved computers."},
            {"Pairing help","Open","Open the host's PIN page on your PC."}
        };
        int selected=0;
        bool retry=false;
        while(!retry) {
            const int actions[]={UI_OPTION_ACTION,UI_OPTION_OPEN,UI_OPTION_OPEN,UI_OPTION_ACTION,UI_OPTION_OPEN};
            ui_draw_settings_options("Pairing recovery",rows,actions,5,selected);ui_present();
            int key=wait_button();
            if(key&B_FLAG){task_was_cancelled=true;return;}
            if(key&UP_FLAG)selected=(selected+4)%5;
            if(key&DOWN_FLAG)selected=(selected+1)%5;
            if(!(key&A_FLAG))continue;
            if(selected==0 || (selected==1 && repair_selected_connection())) {
                /* Before PIN approval there is no completed pairing to
                 * reconcile. Reuse the same endpoint and certificate. */
                if(selected!=0 || !waiting_for_pin || !server_ok) {
                    refresh_server();
                    if(task_was_cancelled || (server_ok && server.paired))return;
                    if(!server_ok) {
                        connection_alert("PC unavailable",
                            "Check that your PC and console are on the same network and the streaming software is running.",server_error);
                        continue;
                    }
                }
                retry=true;
            }
            if(selected==2)connection_diagnosis_menu();
            if(selected==3 && forget_selected_host())return;
            if(selected==4)pairing_help();
        }
    }
}
#define do_pair() do_pair_from(__LINE__)


/* ------------------------------------------------------------ streaming */

static volatile bool connection_terminated;
static bool stream_return_home;
static bool app_exit_pending;
static volatile int connection_poor;
static unsigned adaptive_reconnects;
static unsigned video_reconnects;
static struct video_watchdog last_video_watchdog;
static struct video_progress_snapshot last_video_progress;
static uint32_t last_video_progress_at_ms;
static void cl_connection_quality(int status) {plat_atomic_store(&connection_poor,status==CONN_STATUS_POOR);}

static volatile int termination_error;
static char stage_text[96];
static uint32_t connection_stage_ms;
static int connection_stage;

/* Moonlight's log lines go to the platform's debug output, not the screen. */
static void cl_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (!strncmp(line,"Received first video packet after ",34)) {
        perf_mark(PERF_FIRST_PACKET);
        plat_diagnostics_checkpoint("[FREEZE] first video packet received\n");
    }
    plat_log(line);
}

static void cl_stage_starting(int stage)
{
    connection_stage_ms=plat_now_ms();
    connection_stage=stage;
    cl_log("[NET] %s start\n",LiGetStageName(stage));
    cl_log("Stage starting: %s\n", LiGetStageName(stage));
    snprintf(stage_text, sizeof(stage_text), "Starting %s...", LiGetStageName(stage));
    plat_diagnostics_checkpoint(stage_text);
#ifdef _XBOX
    switch(stage) {
    case STAGE_NAME_RESOLUTION:launch_set_status(LAUNCH_RESOLVING);break;
    case STAGE_RTSP_HANDSHAKE:launch_set_status(LAUNCH_NEGOTIATING);break;
    case STAGE_VIDEO_STREAM_INIT:case STAGE_VIDEO_STREAM_START:launch_set_status(LAUNCH_VIDEO);break;
    case STAGE_AUDIO_STREAM_INIT:case STAGE_AUDIO_STREAM_START:launch_set_status(LAUNCH_AUDIO);break;
    case STAGE_CONTROL_STREAM_INIT:case STAGE_CONTROL_STREAM_START:launch_set_status(LAUNCH_CONTROL);break;
    case STAGE_INPUT_STREAM_INIT:case STAGE_INPUT_STREAM_START:launch_set_status(LAUNCH_INPUT);break;
    default:launch_set_status(LAUNCH_CONNECTING);break;
    }
    if(stage>=STAGE_VIDEO_STREAM_INIT)art_pause(true);
#endif
    /* From here on the video renderer takes over the screen. */
    if (stage >= STAGE_VIDEO_STREAM_INIT) {
#ifdef _XBOX
        if(launch_active() && plat_atomic_load(&launch_handoff)!=2) {
            if(plat_atomic_load(&launch_handoff_failed))return;
            plat_atomic_store(&launch_handoff,1);
            uint32_t handoff_start=plat_now_ms();
            while(plat_atomic_load(&launch_handoff)!=2 && !plat_atomic_load(&task_cancel) &&
                  plat_now_ms()-handoff_start<1500u)plat_sleep_ms(1);
            if(plat_atomic_load(&launch_handoff)!=2)plat_atomic_store(&launch_handoff_failed,1);
        } else
#endif
        ui_suspended = true;
    }
}
static void cl_stage_complete(int stage)
{
#ifdef _XBOX
    if(stage==STAGE_INPUT_STREAM_START)launch_set_status(LAUNCH_WAITING);
#endif
    if(stage==STAGE_RTSP_HANDSHAKE)perf_record(PERF_RTSP,(uint64_t)(plat_now_ms()-connection_stage_ms)*1000);
    cl_log("[NET] %s done %u ms\n",LiGetStageName(stage),plat_now_ms()-connection_stage_ms);
    char freeze_stage[128];
    snprintf(freeze_stage,sizeof(freeze_stage),"[FREEZE] %s complete\n",LiGetStageName(stage));
    plat_diagnostics_checkpoint(freeze_stage);
}

static int failed_connection_stage;
static void cl_stage_failed(int stage, int err)
{
    failed_connection_stage=stage;
#ifdef _XBOX
    launch_set_status(LAUNCH_FAILED);
#endif
    cl_log("Stage failed: %s (error %d)\n", LiGetStageName(stage), err);
    snprintf(stage_text, sizeof(stage_text), "%s failed (error %d)", LiGetStageName(stage), err);
    plat_diagnostics_checkpoint(stage_text);
}

#ifdef _XBOX
static DecoderRendererSetup launch_decoder_setup;
static int connection_decoder_setup(int format,int width,int height,int fps,void *ctx,int flags)
{
    if(plat_atomic_load(&launch_handoff_failed) || plat_atomic_load(&task_cancel))return -1;
    return launch_decoder_setup(format,width,height,fps,ctx,flags);
}
#endif

static void cl_connection_terminated(int err)
{
    cl_log("Connection terminated (error %d)\n", err);
    termination_error = err;
    connection_terminated = true;
}

struct launch_job {
    int app_id;
    STREAM_CONFIGURATION sc;
    bool ok;
};

static void *launch_task(void *arg)
{
    task_state(HOST_LAUNCHING);
    uint32_t begun=plat_now_ms();plat_log("[NET] launch start\n");
    struct launch_job *j = (struct launch_job *)arg;
    if(cfg.host_uuid[0] && !wake_identity(cfg.host_uuid,server.uuid)) {
        j->ok=false;server_ok=false;snprintf(server_error,sizeof(server_error),"%s","The PC at this IP has a different identity. Choose the intended PC again in Hosts.");return NULL;
    }
    j->ok = gs_launch(&server, &j->sc, j->app_id, cfg.sops, cfg.local_audio);
    if(cfg.host_uuid[0] && !wake_identity(cfg.host_uuid,server.uuid)) {j->ok=false;server_ok=false;snprintf(server_error,sizeof(server_error),"%s","The PC at this IP has a different identity. Choose the intended PC again in Hosts.");}
    cl_log("[NET] launch done %u ms (ok=%d)\n",plat_now_ms()-begun,j->ok);
    return NULL;
}

struct connect_job {
    STREAM_CONFIGURATION *sc;
    CONNECTION_LISTENER_CALLBACKS *cl;
    DECODER_RENDERER_CALLBACKS *dr;
    AUDIO_RENDERER_CALLBACKS *ar;
    int ret;
};

static void *connect_task(void *arg)
{
    task_state(HOST_NEGOTIATING);
    if(plat_atomic_load(&task_cancel))return NULL;
    uint32_t begun=plat_now_ms();plat_log("[NET] LiStartConnection start\n");
    struct connect_job *j = (struct connect_job *)arg;
    failed_connection_stage=0;
    j->ret = LiStartConnection(&server.info, j->sc, j->cl, j->dr, j->ar, NULL, 0, NULL, 0);
    perf_record(PERF_NEGOTIATION,(uint64_t)(plat_now_ms()-begun)*1000);
    if(j->ret==0)perf_mark(PERF_CONNECTED);
#ifdef _XBOX
    launch_set_status(j->ret==0?LAUNCH_WAITING:LAUNCH_FAILED);
#endif
    cl_log("[NET] LiStartConnection TOTAL %u ms (result=%d)\n",plat_now_ms()-begun,j->ret);
    return NULL;
}

static void draw_connecting(void *ctx, uint32_t t)
{
#ifdef _XBOX
    if(launch_active()){draw_launch(ctx,t);return;}
#endif
    ui_draw_busy((const char *)ctx, stage_text, t);
}

static bool show_stream_stats(uint32_t elapsed)
{
    struct video_stats vs;
    struct ui_stat st[12];
    struct performance_sample measured;video_get_session_performance(&measured);
    char title[64];
    int n = 0, b;
    bool retry = connection_terminated && termination_error != ML_ERROR_GRACEFUL_TERMINATION;

    video_get_stats(&vs);
    if (connection_terminated && termination_error != ML_ERROR_GRACEFUL_TERMINATION)
        snprintf(title, sizeof(title), ui_translate("Connection lost (error %d)"), termination_error);
    else
        snprintf(title, sizeof(title), "%s",ui_translate("Stream ended"));

    st[n].label = "Frames received / decoded / shown";
    snprintf(st[n++].value, 64, "%u / %u / %u", vs.received, vs.decoded, vs.rendered);
    st[n].label = "Dropped (decoder too slow)";
    snprintf(st[n++].value, 64, "%u", vs.dropped);
    st[n].label = "Decode time per frame";
    snprintf(st[n++].value, 64, ui_translate("%.1f ms (%d threads)"), vs.avg_decode_us / 1000.0, vs.decode_threads);
    st[n].label = "Render time per frame";
    snprintf(st[n++].value, 64, "%.1f ms (%s%s)", vs.avg_render_us / 1000.0, video_renderer_name(vs.renderer),
             vs.renderer == RENDERER_GPU && cfg.vsync ? ", incl. v-sync" : "");
    if (vs.actual_w > 0 && vs.actual_h > 0 && (vs.actual_w != cfg.width || vs.actual_h != cfg.height)) {
        st[n].label = "Requested / decoded";
        snprintf(st[n++].value, 64, "%dx%d -> %dx%d", cfg.width, cfg.height, vs.actual_w, vs.actual_h);
    }
    st[n].label="Requested / negotiated FPS";snprintf(st[n++].value,64,"%d / not exposed by host",cfg.fps);
    st[n].label="Received callback FPS";snprintf(st[n++].value,64,"%.2f",measured.callback_fps);
    st[n].label="Decoded FPS";snprintf(st[n++].value,64,"%.2f",measured.decoded_fps);
    st[n].label="Presented FPS (backend)";snprintf(st[n++].value,64,"%.2f",measured.presented_fps);

    ui_draw_stream_stats(title, st, n, retry ? "Press A to reconnect or B to return. The app stays open on the PC." :
                        "The app keeps running on the PC. Use \"Quit running app\" to close it.", retry);
    ui_present();
    do { b = wait_button(); } while (!(b & (A_FLAG | B_FLAG)));
    return retry && (b & A_FLAG) && !(b & B_FLAG);
}

static void save_session_report(uint32_t elapsed)
{
    char text[2048];
    struct video_stats vs;
    struct stream_options effective;
    int n;
    if (!cfg.session_report) return;
    config_profile_capture(&effective,&cfg);
    video_get_stats(&vs);
    n = snprintf(text, sizeof(text),
        "Moonlight session report\nrequested_video=%dx%d@%d\ndecoded_video=%dx%d\nresolution_mismatch=%d\n"
        "video=%dx%d@%d\nbitrate_kbps=%d\nfast_decode=%d\nfast_decode_saved=%d\nimage_quality=%d\n"
        "duration_ms=%u\nreceived=%u\ndecoded=%u\nrendered=%u\ndropped=%u\ndecode_errors=%u\n"
        "shown_fps=%.2f\ndecode_ms_smoothed=%.2f\nrender_ms_smoothed=%.2f\ndecode_threads=%d\n"
        "connection_terminated=%d\ntermination_error=%d\n",
        cfg.width, cfg.height, cfg.fps,
        vs.actual_w, vs.actual_h,
        (vs.actual_w > 0 && vs.actual_h > 0 && (vs.actual_w != cfg.width || vs.actual_h != cfg.height)) ? 1 : 0,
        cfg.width, cfg.height, cfg.fps, cfg.bitrate_kbps, 0, cfg.fast_decode, effective.image_quality, elapsed,
        vs.received, vs.decoded, vs.rendered, vs.dropped, vs.decode_errors,
        elapsed ? vs.rendered * 1000.0 / elapsed : 0.0, vs.avg_decode_us / 1000.0,
        vs.avg_render_us / 1000.0, vs.decode_threads, connection_terminated,
        connection_terminated ? termination_error : 0);
    if(n>0 && (size_t)n<sizeof(text)) {
        char dinfo[96]="";plat_display_info(dinfo,sizeof(dinfo));
        n+=snprintf(text+n,sizeof(text)-(size_t)n,
            "ui_layout=%s\ndisplay_info=%s\nsrc_rect=%d,%d,%d,%d\ndst_rect=%d,%d,%d,%d\n",
            ui_layout_name(plat_resolve_ui_layout(cfg.ui_layout)),dinfo,
            vs.src_left,vs.src_top,vs.src_right,vs.src_bottom,
            vs.dst_left,vs.dst_top,vs.dst_right,vs.dst_bottom);
    }
    if(n>0 && (size_t)n<sizeof(text)) {
        struct performance_sample sample;video_get_session_performance(&sample);
        char tail[96],payload[40];
        if(sample.tail_valid)snprintf(tail,sizeof(tail),"decode_p95_us=%u\ndecode_p99_us=%u",sample.decode_p95_us,sample.decode_p99_us);
        else snprintf(tail,sizeof(tail),"decode_p95_us=unavailable\ndecode_p99_us=unavailable");
        if(cfg.stats_overlay)snprintf(payload,sizeof(payload),"%.3f",sample.payload_mbps);
        else snprintf(payload,sizeof(payload),"unavailable");
        n+=snprintf(text+n,sizeof(text)-(size_t)n,
            "stream_profile=%s\ndecode_avg_us=%u\n%s\nqueue_age_us=%u\nqueue_peak_us=%u\n"
            "requested_fps=%d\nnegotiated_fps=unknown\nnegotiated_fps_source=not_exposed_by_host\n"
            "callback_fps=%.3f\ndecoded_fps=%.3f\npresent_fps=%.3f\nincoming_h264_payload_mbps=%s\n"
            "packet_loss=unavailable\nfec_recovered=unavailable\nfec_unrecoverable=unavailable\n"
            "percentiles=rolling_256_samples; Detailed/Developer overlay required\n",
            config_profile_key(config_video_preset(&cfg)),sample.decode_avg_us,tail,sample.queue_us,sample.queue_peak_us,
            cfg.fps,sample.callback_fps,sample.decoded_fps,sample.presented_fps,payload);
    }
    if (n < 0 || (size_t)n >= sizeof(text) || !storage_write("last-session.txt", text, (size_t)n))
        message(ICON_INFO, "Report not saved", "Couldn't write last-session.txt. Streaming is unaffected.");
}
static void save_video_stall_report(int video_error,const char *termination_reason)
{
#ifdef _XBOX
    if(!last_video_watchdog.classifications)return;
    struct performance_sample sample;video_get_session_performance(&sample);
    struct video_stats video_stats_snapshot;video_get_stats(&video_stats_snapshot);
    char text[1600];
    int n=snprintf(text,sizeof(text),
        "MoonX360 video stall summary\nlast_classification=%s\nclassifications_mask=%u\n"
        "max_stall_ms=%u\nrecovery_attempts_L1_to_L6=%u,%u,%u,%u,%u,%u\n"
        "successful_recoveries=%u\nfailed_recoveries=%u\nmax_queue_age_ms=%u\n"
        "max_fence_age_ms=%u\nRX=%u\nassembled=%u\nsubmitted=%u\ncallback_entered=%u\ncallback_returned=%u\ndecoded=%u\n"
        "queued=%u\nselected=%u\nuploaded=%u\nGPU_submissions=%u\n"
        "Present_calls=%u\nPresent_CPU_completions=%u\nlast_frame_serial=%u\n"
        "decoder_errors=%u\nRTP_FEC_recovered=%u\nRTP_FEC_failed=%u\n"
        "termination=%s\nvideo_error=%d\n"
        "Present_CPU_completion_does_not_prove_scanout=1\n",
        video_stall_name(last_video_watchdog.last_kind),last_video_watchdog.classifications,
        last_video_watchdog.maximum_stall_ms,
        last_video_watchdog.attempts[1],last_video_watchdog.attempts[2],
        last_video_watchdog.attempts[3],last_video_watchdog.attempts[4],
        last_video_watchdog.attempts[5],last_video_watchdog.attempts[6],
        last_video_watchdog.successes,last_video_watchdog.failures,
        last_video_progress.max_queue_age_ms,last_video_progress.max_gpu_wait_ms,
        last_video_progress.count[VP_RX],last_video_progress.count[VP_ASSEMBLED],
        last_video_progress.count[VP_SUBMITTED],last_video_progress.count[VP_CALLBACK_ENTERED],
        last_video_progress.count[VP_CALLBACK_RETURNED],last_video_progress.count[VP_DECODED],
        last_video_progress.count[VP_QUEUED],last_video_progress.count[VP_SELECTED],
        last_video_progress.count[VP_UPLOADED],last_video_progress.count[VP_GPU_SUBMITTED],
        last_video_progress.count[VP_PRESENT_CALLED],last_video_progress.count[VP_PRESENT_COMPLETED],
        last_video_progress.frame_serial,video_stats_snapshot.decode_errors,sample.fec_recovered,sample.fec_failed,
        termination_reason,video_error);
    static const char *stage_names[VP_STAGE_COUNT]={"RX","assembled","submitted","callback_entered","callback_returned","decoded",
        "queued","selected","upload_started","uploaded","GPU_submitted","Present_called","Present_completed",
        "render_iteration","audio","input","fence_completed","IDR_requested","decoder_reset"};
    if(n>0 && (size_t)n<sizeof(text))for(int i=0;i<VP_STAGE_COUNT;i++) {
        uint32_t age=last_video_progress.count[i]?
            last_video_progress_at_ms-last_video_progress.last_ms[i]:UINT32_MAX;
        int wrote=snprintf(text+n,sizeof(text)-(size_t)n,"last_%s_age_ms=%u\n",stage_names[i],age);
        if(wrote<0 || (size_t)wrote>=sizeof(text)-(size_t)n){n=-1;break;}
        n+=wrote;
    }
    if(n>0 && (size_t)n<sizeof(text) && !storage_write("last-video-stall.txt",text,(size_t)n))
        plat_log("[VIDEO STALL] last-video-stall.txt could not be saved\n");
#else
    (void)video_error;(void)termination_reason;
#endif
}

#ifdef _XBOX
static double last_capture_rates[4];
static void save_latency_capture(const struct video_stats *first,const struct video_stats *last,
                                 uint32_t first_complete)
{
    if(!cfg.diagnostic_log)return;
    struct performance_sample s;video_get_session_performance(&s);
    uint64_t duration=perf_capture_duration_us();
    uint32_t ms=(uint32_t)(duration/1000);
    /* The stopped snapshot already subtracts the capture baseline and uses
     * that counter's own window. Do not subtract first_complete twice. */
    (void)first_complete;
    last_capture_rates[0]=s.complete_frame_fps;
    last_capture_rates[1]=ms?(last->received-first->received)*1000.0/ms:0.0;
    last_capture_rates[2]=ms?(last->decoded-first->decoded)*1000.0/ms:0.0;
    last_capture_rates[3]=ms?(last->rendered-first->rendered)*1000.0/ms:0.0;
    char report[6144];size_t used=0;
#define CAP(...) do {if(used<sizeof(report)){int wrote=snprintf(report+used,sizeof(report)-used,__VA_ARGS__);if(wrote<0)return;used+=(size_t)wrote;}} while(0)
    CAP("MoonX360 latency capture\nwindow_ms=%u\nprofile=%s\nresolution=%dx%d\nrequested_fps=%d\nnegotiated_fps=unknown (host does not expose it)\nbitrate_kbps=%d\npacket_size=%d\nrequested_slices=%d (0=Auto)\nhost_type=%s\nvsync=%d\n",
        ms,selected_profile_name(),cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps,cfg.packet_size,
        cfg.slice_count,gs_host_type_name(server.metadata.type),cfg.vsync);
    CAP("fps_complete_rtp=%.3f\nfps_decoder_callback=%.3f\nfps_decoded=%.3f\nfps_present_calls=%.3f\n",
        last_capture_rates[0],last_capture_rates[1],last_capture_rates[2],last_capture_rates[3]);
    CAP("udp_packets=%u\nudp_bytes=%u\nrtp_oos=%u\nrtp_late=%u\nrtp_invalid=%u\nfec_recovered_packets=%u\nfec_failed_data_deficit=%u\nframe_loss_notifications=%u\npacket_loss_exact=unavailable\n",
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_PACKETS),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_BYTES),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_OOS),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_LATE),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_INVALID),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FEC_RECOVERED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FEC_FAILED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FRAMES_LOST));
    CAP("rtp_data_packets_accepted=%u\nrtp_fec_packets_accepted=%u\nrtp_video_data_packets_expected_session=%u\nrtp_fec_packets_expected_session=%u\n",
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_DATA_ACCEPTED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FEC_ACCEPTED),
        s.expected_video_data_packets,s.expected_fec_packets);
    CAP("udp_packets_per_sec=%.3f\nudp_bytes_per_sec=%.3f\n",
        ms?perf_last_counter_read(PERF_C_VIDEO_PACKETS)*1000.0/ms:0.0,
        ms?perf_last_counter_read(PERF_C_VIDEO_BYTES)*1000.0/ms:0.0);
    if(s.rtt_valid)CAP("rtt_last_ms=%u\n",s.rtt_ms);else CAP("rtt_last_ms=unavailable\n");
    static const struct {int metric;const char *name;} fields[]={
        {PERF_INPUT_INTERVAL,"input_poll_interval_us"},{PERF_INPUT_WORK,"input_poll_work_us"},
        {PERF_CONTROLLER_SAMPLE_ENQUEUE,"controller_sample_enqueue_us"},
        {PERF_CONTROLLER_QUEUE_SEND,"controller_queue_send_us"},
        {PERF_CONTROLLER_LOCAL,"controller_local_latency_us"},
        {PERF_INPUT_QUEUE_DEPTH,"input_queue_depth_sampled"},
        {PERF_INPUT_QUEUE_AGE,"input_holder_age_at_dequeue_us"},
        {PERF_INPUT_OLDEST_AGE,"input_oldest_holder_age_sampled_us"},
        {PERF_INPUT_SEND_WORK,"input_send_work_us"},
        {PERF_VIDEO_RECV_SAMPLED,"udp_recv_syscall_sampled_us"},
        {PERF_VIDEO_DECRYPT_SAMPLED,"decrypt_sampled_us"},
        {PERF_VIDEO_RTP_SAMPLED,"rtp_cpu_sampled_us"},
        {PERF_VIDEO_RTP_WAIT,"rtp_observed_gap_wait_us"},
        {PERF_VIDEO_RTP_FRAME_SPAN,"rtp_fec_block_span_us"},
        {PERF_VIDEO_DEPACKETIZE,"depacketize_sampled_us"},
        {PERF_VIDEO_DU_DEPTH,"decode_queue_depth"},
        {PERF_VIDEO_DU_AGE,"decode_queue_age_us"},
        {PERF_H264_DECODE,"h264_decode_us"},{PERF_POST_DECODE,"post_decode_handling_us"},
        {PERF_HOST_PROCESSING,"host_reported_processing_us"},
        {PERF_Y_TRANSFER,"y_transfer_us"},{PERF_U_TRANSFER,"u_transfer_us"},
        {PERF_V_TRANSFER,"v_transfer_us"},{PERF_YUV_TRANSFER,"yuv_transfer_us"},
        {PERF_CACHED_FREE_SLOTS,"cached_free_texture_slots"},
        {PERF_LEGACY_TEXTURE_UPLOAD,"legacy_texture_upload_us"},
        {PERF_FRAME_READY_PRESENT,"frame_ready_present_us"},
        {PERF_PRESENT_INTERVAL,"present_interval_us"},{PERF_PRESENT_CALL,"present_call_cpu_us"},
        {PERF_CPU_SUBMIT,"cpu_gpu_submit_us"},
        {PERF_AUDIO_DECODE,"opus_decode_us"},{PERF_AUDIO_BUFFERS,"audio_buffers"},
        {PERF_AUDIO_QUEUED_MS,"audio_queued_ms"}
    };
    for(unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);i++){
        struct perf_summary p;perf_get_summary(fields[i].metric,&p);
        CAP("%s n=%u current=%u ema=%u p50=%u p95=%u p99=%u max=%u\n",
            fields[i].name,p.count,p.current,p.ema,p.p50,p.p95,p.p99,p.max);
    }
    {struct perf_summary q;perf_get_summary(PERF_VIDEO_DU_AGE,&q);
     CAP("decode_queue_p95_frame_budgets=%.3f\ndecode_queue_p99_frame_budgets=%.3f\n",
         cfg.fps?q.p95*cfg.fps/1000000.0:0.0,cfg.fps?q.p99*cfg.fps/1000000.0:0.0);}
    struct perf_summary audio_drops,audio_glitches;
    perf_get_summary(PERF_AUDIO_QUEUE_FULL,&audio_drops);
    perf_get_summary(PERF_AUDIO_GLITCHES,&audio_glitches);
    CAP("input_coalesced=%u\ninput_queue_full=%u\nrtp_gap_filled_frames=%u\nrtp_gap_unresolved_frames=%u\naudio_overflow_drops=%u\naudio_engine_glitches=%u\n",
        (unsigned)perf_last_counter_read(PERF_C_INPUT_COALESCED),
        (unsigned)perf_last_counter_read(PERF_C_INPUT_QUEUE_FULL),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_WAIT_RECOVERED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_WAIT_LOST),
        (unsigned)audio_drops.total,(unsigned)audio_glitches.total);
    CAP("gpu_execution_timestamp=unavailable\nfence_completion_age=unavailable\ncontroller_to_photon=unavailable\n");
    CAP("cached_texture_slot_starvation=%u\npresent_duplicate_local_sequence=%u\n",
        s.starvation,s.present_duplicate_local_sequence);
#undef CAP
    if(used<sizeof(report))storage_write("latency-capture.txt",report,used);
}
#endif

static void record_session(int app_id,const char *title,uint32_t elapsed)
{
    if(!cfg.history_enabled)return;
    struct performance_sample sample;video_get_session_performance(&sample);
    struct video_stats vs;video_get_stats(&vs);
    if(!vs.rendered)return; /* A failed first-frame launch is not a recent game. */
    if(!sample.budget_us)sample.budget_us=1000000/(cfg.fps>0?cfg.fps:60);
    sample.target_fps=cfg.fps;
    if(!sample.shown_fps && elapsed)sample.shown_fps=vs.rendered*1000.0/elapsed;
    struct performance_result result=performance_assess(&sample);
    struct session_record record;memset(&record,0,sizeof(record));
    for(int i=0;i<app_count;i++)if(apps[i].id==app_id){snprintf(record.app_uuid,sizeof(record.app_uuid),"%s",apps[i].uuid);break;}
    time_t clock=time(NULL);record.timestamp=clock>0?(unsigned)clock:0;
    history_text(record.host,sizeof(record.host),host_key());history_text(record.app,sizeof(record.app),title);
    record.app_id=app_id;record.width=cfg.width;record.height=cfg.height;record.fps=cfg.fps;record.bitrate=cfg.bitrate_kbps;
    record.shown_milli=(unsigned)(sample.shown_fps*1000.0);record.decode_avg_us=sample.decode_avg_us;
    record.decode_p99_us=sample.decode_p99_us;record.tail_valid=sample.tail_valid;
    record.rtt_ms=sample.rtt_ms;record.rtt_valid=sample.rtt_valid;record.grade=result.grade;record.cause=result.cause;
    history_push(&session_history,&record);
    char text[SESSION_HISTORY_BYTES];size_t length=history_encode(&session_history,text,sizeof(text));
    history_save_failed=!length || !storage_write("sessions.tsv",text,length);
    if(history_save_failed)plat_log("Session history retained in RAM; save failed.\n");
}
static const struct session_record *latest_session(void)
{
    for(int i=0;i<session_history.count;i++)if(!strcmp(session_history.records[i].host,host_key()))return session_history.records+i;
    return NULL;
}
static void record_date(const struct session_record *r,char *out,size_t size)
{
    time_t t=(time_t)r->timestamp;struct tm *utc=r->timestamp?gmtime(&t):NULL;
    if(!utc || !strftime(out,size,"%Y-%m-%d %H:%M UTC",utc))snprintf(out,size,"Clock unavailable");
}
static void session_details(const struct session_record *r)
{
    struct ui_stat rows[7];int n=0;char note[256],date[48];record_date(r,date,sizeof(date));
    rows[n].label="Host";snprintf(rows[n++].value,64,"%s",host_label(r->host));
    rows[n].label="Stream";snprintf(rows[n++].value,64,"%dx%d @ %d | %d Mbps",r->width,r->height,r->fps,r->bitrate/1000);
    rows[n].label="Shown FPS";snprintf(rows[n++].value,64,"%.2f",r->shown_milli/1000.0);
    rows[n].label="Decode average / p99";
    if(r->tail_valid)snprintf(rows[n++].value,64,ui_translate("%.2f / %.2f ms (tail window)"),r->decode_avg_us/1000.0,r->decode_p99_us/1000.0);
    else snprintf(rows[n++].value,64,"%.2f ms / N/A",r->decode_avg_us/1000.0);
    rows[n].label="RTT";if(r->rtt_valid)snprintf(rows[n++].value,64,"%u ms",r->rtt_ms);else snprintf(rows[n++].value,64,"N/A");
    rows[n].label="Connection";snprintf(rows[n++].value,64,"%s",performance_grade(r->grade));
    rows[n].label="Likely bottleneck";snprintf(rows[n++].value,64,"%s",performance_cause_name(r->cause));
    snprintf(note,sizeof(note),ui_translate("%s. Tail percentiles require telemetry. Low shown FPS alone does not prove network loss.%s"),date,
        history_save_failed?ui_translate(" History not saved to disk."):"");
    ui_draw_stats(r->app,rows,n,note);ui_present();wait_button();
}
static void history_menu(void)
{
    int location=ui_location_enter("Recent Sessions");
    int sel=0;
    if(!session_history.count) {message(ICON_INFO,"Recent Sessions","Play a session to create a summary. History is saved only after streaming stops.");{ui_location_restore(location);return;}}
    for(;;) {
        struct ui_setting rows[SESSION_HISTORY_MAX];char values[SESSION_HISTORY_MAX][128],help[SESSION_HISTORY_MAX][192];
        for(int i=0;i<session_history.count;i++) {
            const struct session_record *r=session_history.records+i;char date[48];record_date(r,date,sizeof(date));
            snprintf(values[i],sizeof(values[i]),"%dp%d | %d Mbps | %.0f FPS | %s",r->height,r->fps,r->bitrate/1000,r->shown_milli/1000.0,performance_grade(r->grade));
            snprintf(help[i],sizeof(help[i]),"%s | %s | %s",date,host_label(r->host),performance_cause_name(r->cause));
            rows[i].label=r->app;rows[i].value=values[i];rows[i].help=help[i];
        }
        ui_draw_list("Recent Sessions",rows,session_history.count,sel);ui_present();int key=wait_button();
        if(key&B_FLAG){ui_location_restore(location);return;}
        if(tab_key(key,UI_SETTINGS)){ui_location_restore(location);return;}
        if(key&UP_FLAG)sel=(sel+session_history.count-1)%session_history.count;
        if(key&DOWN_FLAG)sel=(sel+1)%session_history.count;
        if(key&A_FLAG)session_details(session_history.records+sel);
    }
}
static void advisor_menu(void)
{
    const struct session_record *r=latest_session();
    if(!r) {message(ICON_INFO,"Performance Advisor","No session summary for this host. Enable Session history in System and play a session.");return;}
    for(;;) {
        bool apply=r->grade==PERF_UNSTABLE && config_video_preset(&cfg)!=CONFIG_PROFILE_STANDARD;
        char mode[64],latency[40];snprintf(mode,sizeof(mode),"%dp%d | %d Mbps",r->height,r->fps,r->bitrate/1000);
        if(r->rtt_valid)snprintf(latency,sizeof(latency),"%u ms",r->rtt_ms);else snprintf(latency,sizeof(latency),"Not measured");
        ui_draw_performance(performance_grade(r->grade),mode,r->shown_milli/1000.0f,
            r->cause==PERF_CPU?"CPU limited":r->tail_valid?"See analysis":"Tail not measured",latency,
            performance_cause_name(r->cause),apply?"Recommended: Standard / 720p30 / 6 Mbps. Apply changes only the next connection.":
            "Analysis uses your last session. No new benchmark or automatic settings change.",apply);
        ui_present();int key=wait_button();if(key&B_FLAG)return;if(key&X_FLAG)session_details(r);
        if(tab_key(key,UI_SETTINGS))return;
        if((key&A_FLAG)&&apply) {config_apply_preset(&cfg,CONFIG_PROFILE_STANDARD);
            bool saved=config_save(&cfg);message(ICON_CHECK,"Safe profile selected",saved?"Standard / 720p30 / 6 Mbps. Applies on next connection.":"Applies next connection; settings could not be saved.");return;}
    }
}

#ifdef _XBOX
static unsigned launch_validated_operation;
static int launch_validated_app;
static bool launch_preflight_consume(int app_id)
{
    bool valid=launch_validated_operation && launch_validated_operation==task_generation+1 && launch_validated_app==app_id &&
        launch_active() && !launch_cancelled() && server_ok && server.paired && server.uuid[0] &&
        !strcmp(server.uuid,cfg.host_uuid) && !strcmp(server.address,cfg.host);
    launch_validated_operation=0;return valid;
}
static char launch_identity[96];
static int launch_selected_delay(int app_id,const char *app_title)
{
    int cover_delay=cfg.launch_cover_ms;
    struct launch_settings prefs;launch_settings_load(&prefs);
    int pref=launch_setting_find(&prefs,host_key(),app_id);
    if(pref>=0){if(prefs.items[pref].seconds>=0)cover_delay=prefs.items[pref].seconds*1000;if(prefs.items[pref].desktop)cover_delay=0;}
    if(aurora_direct_active)cover_delay=0;
    /* Explicit per-host/app Desktop flag is authoritative. English protocol
     * title is a convenience fallback for previously configured hosts. */
    if(pref<0 && !strcmp(app_title,"Desktop"))cover_delay=0;
    return cover_delay;
}
/* A single launch owner starts at Play and survives preflight and handoff. */
static void launch_selected_begin(int app_id,const char *app_title)
{
    launch_validated_operation=0;
    snprintf(launch_identity,sizeof(launch_identity),"%s",host_key());
    int cover_delay=launch_selected_delay(app_id,app_title);
    launch_begin(cover_delay,cfg.launch_animation);launch_set_status(LAUNCH_RESOLVING);launch_connecting=false;plat_atomic_store(&launch_handoff,0);
    memset(&launch_app,0,sizeof(launch_app));launch_app.name=app_title;
    for(int i=0;i<app_count;i++)if(apps[i].id==app_id){launch_app.art=app_art[i];launch_app.generation=art_generation[i];break;}
    if(!aurora_direct_active && !launch_app.art)launch_app.art=home_art_get(&home_art,home_key(),app_id,&launch_app.generation);
    unsigned char pin_random[4];crypto_random(pin_random,sizeof(pin_random));
    for(int pin=0;pin<4;pin++)launch_pair_pin[pin]=(char)('0'+pin_random[pin]%10);launch_pair_pin[4]=0;
    launch_ui_started=plat_now_ms();ui_launch_begin(&launch_app,launch_ui_started,cfg.launch_animation);
    ui_launch_pair_pin(launch_pair_pin);
    ui_launch_session(selected_profile_name(),cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps);
    ui_launch_crt_note(config_crt_profile(&cfg) && plat_crt_output_status()!=1);
    /* Capture origin and hide the original tile before freezing borrowed commands.
     * Then prioritize its artwork before the expensive GPU preparation. */
    ui_draw_software();
    if(!aurora_direct_active) {
        art_launch_begin(app_id);art_launch_tick();
        /* Draining the mailbox may have replaced or evicted the borrowed image. */
        launch_app.art=NULL;launch_app.generation=0;
        for(int i=0;i<app_count;i++)if(apps[i].id==app_id){launch_app.art=app_art[i];launch_app.generation=art_generation[i];break;}
        if(!launch_app.art)launch_app.art=home_art_get(&home_art,home_key(),app_id,&launch_app.generation);
    }
    int aw,ah;ui_art_size(&aw,&ah);launch_offer_art(launch_app.art,aw,ah,launch_app.generation);
    launch_prepare();draw_launch(NULL,launch_ui_started);launch_present();
}
#endif

static bool stream_once(int app_id, const char *app_title)
{
    struct video_watchdog watchdog;memset(&watchdog,0,sizeof(watchdog));
    struct video_progress_snapshot progress;memset(&progress,0,sizeof(progress));
    uint32_t last_watchdog_ms=0;
    bool watchdog_reconnect=false;
    uint32_t connection_begun=plat_now_ms();
    stream_return_home=false;
#ifdef _XBOX
    if(!launch_active())launch_selected_begin(app_id,app_title);
    connection_begun=launch_ui_started; /* includes Play preflight and launch */
    plat_begin_video_prepare(); /* no-op if already started at boot */
#endif
    discovery_pause();
#ifdef _XBOX
    if(launch_cancelled()){launch_end();return false;}
#endif
#ifdef _XBOX
    if(!launch_preflight_consume(app_id))refresh_server();
#else
    refresh_server();
#endif
    if(task_was_cancelled || !server_ok || !server.paired) {
#ifdef _XBOX
        if(!aurora_direct_active && !task_was_cancelled && server_ok && !server.paired) {
            do_pair();if(!task_was_cancelled && server.paired)refresh_server();
        }
        if((task_was_cancelled || !server_ok || !server.paired) && launch_active())launch_end();
#else
        if(!aurora_direct_active && !task_was_cancelled && server_ok && !server.paired){do_pair();if(!task_was_cancelled && server.paired)refresh_server();}
#endif
        if(task_was_cancelled)return false;
        if(!server_ok){if(!aurora_direct_active)recover_host_ui();return false;}
        if(!server.paired)return false;
    }
    cl_log("[FREEZE] prelaunch generation=%u selected_app=%d running_app=%d cancel=%d\n",
           session_generation,app_id,server.current_game,plat_atomic_load(&task_cancel));
    if(server.current_game && server.current_game!=app_id) {
#ifdef _XBOX
        launch_end();
#endif
        message(ICON_INFO,"Another app is running","Open the running app with X, then choose Stop app.");return false;
    }

    /* A cached online flag can become stale between opening the library and
     * pressing Play. Validate/recover before every launch, never by IP alone. */
#ifndef _XBOX
    stop_art_loader(&art_worker); /* libxenon image decoder uses the graphics device. */
#endif
    perf_flush_menu(); /* The one cover worker can finish its pinned launch image. */
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
    perf_mark(PERF_CONNECT_BEGIN);
    perf_request_fps(PERF_FPS_PROFILE,cfg.fps,0);
    struct launch_job lj;
    struct connect_job cj;
    CONNECTION_LISTENER_CALLBACKS cl;
    DECODER_RENDERER_CALLBACKS dr;
    AUDIO_RENDERER_CALLBACKS ar;
    struct video_options vo;
#ifdef _XBOX
    memset(last_capture_rates,0,sizeof(last_capture_rates));
    struct video_stats capture_first,capture_last;
    uint32_t capture_first_complete=0;
    bool capture_closed=false;
#endif
    char title[128], msg[200];
    uint32_t started, elapsed, last_network_ms;
    bool local_exit;
#ifdef _XBOX
    bool launch_timed_out=false,launch_watch_video=false;
    uint32_t launch_watch_started=0,first_media_since=0;
#endif
    int adapt_reason=0;
    struct adaptive_stream adaptation={0};
    struct perf_pressure pressure_previous={0};perf_pressure_read(&pressure_previous);
    plat_atomic_store(&connection_poor,0);
    int video_error=VIDEO_STREAM_OK;

    stream_return_home = false;
    if (!crt_stream_resolution_supported(cfg.width, cfg.height)) {
        const char *reason = crt_stream_resolution_rejection_reason(cfg.width, cfg.height);
        cl_log("[RESOLUTION] stage=session_startup rejected=%dx%d reason=%s\n",
               cfg.width, cfg.height, reason ? reason : "unsupported");
        message(ICON_ERROR, "Unsupported stream resolution",
                reason ? reason : "Saved stream resolution is unsupported and was preserved.");
        return false;
    }
    ui_home_cancel_prepare();
    ui_drop_main_cache();

    memset(&lj, 0, sizeof(lj));
    LiInitializeStreamConfiguration(&lj.sc);
    lj.app_id = app_id;
    lj.sc.width = cfg.width;
    lj.sc.height = cfg.height;
    lj.sc.fps = cfg.fps;
    lj.sc.bitrate = cfg.bitrate_kbps;
    int effective_packet_size = cfg.packet_size;
#ifdef _XBOX
    effective_packet_size = console_link_effective_packet_size(cfg.packet_size, cfg.bitrate_kbps, plat_network_link());
    if (effective_packet_size != cfg.packet_size)
        cl_log("[NET] Wired >=12 Mbps: using %d B LAN packets (saved %d B)\n", effective_packet_size, cfg.packet_size);
#endif
    lj.sc.packetSize = effective_packet_size;
    lj.sc.streamingRemotely = STREAM_CFG_AUTO;
    lj.sc.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
#ifdef _XBOX
    lj.sc.audioConfiguration=audio_select_configuration(cfg.audio_mode==1);
    if(audio_fallback_reason())plat_log(audio_fallback_reason());
#endif
    lj.sc.supportedVideoFormats = VIDEO_FORMAT_H264;
#ifdef _XBOX
    if (cfg.stream_codec==STREAM_CODEC_MPEG2 ||
        (cfg.stream_codec==STREAM_CODEC_AUTO && cfg.width==1920 && cfg.height==1080 && cfg.fps==60))
        lj.sc.supportedVideoFormats |= VIDEO_FORMAT_MPEG2;
    /* An explicit MPEG-2 choice on a host without the extension silently became H.264: say so. */
    if (cfg.stream_codec==STREAM_CODEC_MPEG2 && !(server.info.serverCodecModeSupport & SCM_MPEG2)) {
        cl_log("[NET] MPEG-2 requested; host codec mask=0x%08X has no MPEG-2, using H.264\n",(unsigned)server.info.serverCodecModeSupport);
        mpeg2_host_missing=true;
    }
#endif
    lj.sc.clientRefreshRateX100 = plat_display_refresh_x100();
    lj.sc.colorSpace = video_colorspace(cfg.width, cfg.height);
    lj.sc.colorRange = COLOR_RANGE_LIMITED;
    /* Video decryption would cost CPU time we don't have; audio is cheap. */
    lj.sc.encryptionFlags = ENCFLG_AUDIO;
    perf_request_fps(PERF_FPS_STREAM_CONFIG,lj.sc.fps,lj.sc.clientRefreshRateX100);

    snprintf(title, sizeof(title), ui_translate("Starting %s"), app_title);
    plat_diagnostics_checkpoint(title);
    snprintf(msg, sizeof(msg), ui_translate("%dx%d at %d FPS, %d Mbps"), cfg.width, cfg.height, cfg.fps, cfg.bitrate_kbps / 1000);
#ifdef _XBOX
    launch_set_status(LAUNCH_PREPARING);
    run_task(launch_task,&lj,draw_launch,NULL);
    cl_log("[FREEZE] host request generation=%u app=%d result=%d resumed=%d\n",
           session_generation,app_id,lj.ok,server.launch_resumed);
    if(lj.ok && server.launch_resumed)launch_set_wait(0);
    if(launch_cancelled()){launch_end();return false;}
#else
    run_busy(title, msg, launch_task, &lj);
    if(task_was_cancelled)return false;
#endif
    perf_mark(PERF_LAUNCH_RESPONSE);
    if (!lj.ok) {
#ifdef _XBOX
        launch_end();
#endif
        perf_flush();
        perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
        plat_log(gs_error());
        cl_log("[RESOLUTION] stage=host_launch requested=%dx%d@%d error=%s\n",
               cfg.width, cfg.height, cfg.fps, gs_error());
        plat_diagnostics_flush();
        enum gs_error_code error=gs_error_kind();
        connection_note("LAUNCHING_APP",error==GS_ERROR_PERMISSION?"APP_LAUNCH_PERMISSION":
            error==GS_ERROR_APP_MISSING?"APP_MISSING":error==GS_ERROR_PAIRING?"PAIRING_REQUIRED":"APP_LAUNCH_FAILED");
        connection_alert(error==GS_ERROR_APP_MISSING?"Game no longer available":"Couldn't start the app",
            error==GS_ERROR_PERMISSION?"Enable Launch Apps for this console on your PC.":
            error==GS_ERROR_PAIRING?"Pair this console on the PC before starting an app.":
            "Check whether the app started on your PC. Reopen Library before trying again.",
            !server_ok && server_error[0]?server_error:gs_error());
        return false;
    }

    LiInitializeConnectionCallbacks(&cl);
    cl.stageStarting = cl_stage_starting;
    cl.stageComplete = cl_stage_complete;
    cl.stageFailed = cl_stage_failed;
    cl.connectionTerminated = cl_connection_terminated;
    cl.connectionStatusUpdate=cl_connection_quality;
    cl.logMessage = cl_log;
    cl.rumble = input_rumble;
    memset(&vo, 0, sizeof(vo));
    struct stream_options effective;
    config_profile_capture(&effective,&cfg);
    /* R50 R4: lock full normative H.264 deblocking (fast_decode=0) to prevent green
     * reference drift and macroblocking even if an older moonlight.ini saved fast_decode=1. */
    vo.fast_decode = false;
    vo.mpeg2_vmx=cfg.mpeg2_vmx;
    vo.h264_cpu_opt=cfg.h264_cpu_opt;
    vo.mpeg2_threads=cfg.mpeg2_threads;
    vo.mpeg2_jobs=cfg.mpeg2_jobs;
    vo.shared_video_frames=cfg.shared_video_frames;
    vo.decoder_backend = cfg.decoder_backend;
    if (vo.decoder_backend == VIDEO_DECODER_SYSTEM_GPU) vo.decoder_backend = VIDEO_DECODER_FFMPEG;
    vo.renderer = cfg.renderer;
    vo.vsync = cfg.vsync;
    vo.stats_overlay = cfg.stats_overlay && plat_has_diagnostics();
    vo.overlay_mode=config_overlay_mode(&cfg);
    vo.shader_mode=effective.image_quality;
    vo.decode_workers=cfg.decode_workers;vo.thread_layout=cfg.thread_layout;
    vo.connection_started_ms=connection_begun;
    vo.target_fps = cfg.fps;
    vo.bitrate_kbps = cfg.bitrate_kbps;
    vo.width = cfg.width;
    vo.height = cfg.height;
    vo.slice_count = cfg.slice_count;
    vo.refresh_interval_ms = cfg.refresh_interval_ms;
    vo.refresh_smoothing=effective.refresh_smoothing;vo.smoothing_strength=effective.smoothing_strength;
    vo.gpu_post_deblock=cfg.gpu_post_deblock;
    vo.crt_clarity = effective.crt_clarity!=0 && !config_is_crt_retro(&cfg);vo.packet_size=effective_packet_size;
    vo.crt_scaling = effective.crt_scaling;
    vo.crt_aspect = effective.crt_aspect;
    vo.crt_integer_scale = effective.crt_integer_scale != 0;
    vo.crt_size_x = effective.crt_size_x;
    vo.crt_size_y = effective.crt_size_y;
    vo.crt_overscan = effective.crt_overscan;
    vo.crt_pos_x = effective.crt_pos_x;
    vo.crt_pos_y = effective.crt_pos_y;
    vo.ui_safe_area = cfg.ui_safe_area;
    vo.frame_pacing_mode = effective.frame_pacing_mode;
    vo.crt_retro_240p = false;
    vo.crt_picture_context = config_crt_profile(&cfg);
    snprintf(vo.host_name,sizeof(vo.host_name),"%s",host_display_name());
    vo.color_space = lj.sc.colorSpace;
    perf_request_fps(PERF_FPS_VIDEO_OPTIONS,vo.target_fps,0);

#ifdef _XBOX
    plat_prepare_video();
#endif
    video_set_options(&vo);
    video_init_callbacks(&dr);
#ifdef _XBOX
    launch_decoder_setup=dr.setup;dr.setup=connection_decoder_setup;
    plat_atomic_store(&launch_handoff_failed,0);
#endif
    audio_init_callbacks(&ar);

    bool retro_240p_session = config_is_crt_retro(&cfg);
    bool retro_240p_entered = false;
    if (retro_240p_session) {
        /* Physical analog 240p output uses validated 640x240 backbuffer while stream width may be 256..1920. */
        if (plat_crt_240p_enter(640, 240)) {
            retro_240p_entered = true;
            vo.crt_retro_240p = true;
            video_set_options(&vo);
        } else {
#ifdef _XBOX
            if (launch_active()) launch_end();
#endif
            plat_crt_240p_exit();
            struct crt_output_status cst;
            plat_crt_output_query(&cst);
            struct ui_setting frows[2] = {
                {"Use CRT (640x480)", "480i / 60 FPS / 3 Mbps", "Continue without 240p switch; keeps console interlaced output."},
                {"Cancel", "Return", crt_output_reason_text(cst.reason)}
            };
            const int fkinds[2] = { UI_OPTION_ACTION, UI_OPTION_ACTION };
            int fchoice = 0;
            for (;;) {
                ui_draw_settings_options("CRT Retro (240p) unavailable", frows, fkinds, 2, fchoice);
                ui_present();
                int fkey = wait_button();
                if (fkey & B_FLAG) return false;
                if (fkey & (UP_FLAG | DOWN_FLAG)) fchoice = !fchoice;
                if (fkey & A_FLAG) {
                    if (fchoice != 0) return false;
                    break;
                }
            }
            config_select_factory(&cfg, CONFIG_PROFILE_CRT_DISPLAY);
            retro_240p_session = false;
            lj.sc.width = cfg.width;
            lj.sc.height = cfg.height;
            lj.sc.fps = cfg.fps;
            lj.sc.bitrate = cfg.bitrate_kbps;
            vo.width = cfg.width;
            vo.height = cfg.height;
            vo.vsync = cfg.vsync;
            vo.crt_scaling = cfg.crt_scaling;
            vo.crt_aspect = cfg.crt_aspect;
            vo.crt_integer_scale = cfg.crt_integer_scale;
            vo.crt_size_x = cfg.crt_size_x;
            vo.crt_size_y = cfg.crt_size_y;
            vo.crt_overscan = cfg.crt_overscan;
            vo.crt_pos_x = cfg.crt_pos_x;
            vo.crt_pos_y = cfg.crt_pos_y;
            vo.frame_pacing_mode = cfg.frame_pacing_mode;
            vo.crt_clarity = false;
            vo.crt_retro_240p = false;
            vo.crt_picture_context = true;
            video_set_options(&vo);
        }
    }

    connection_terminated = false;
    termination_error = 0;
    connection_stage = 0;
    ui_suspended = false;
    snprintf(stage_text, sizeof(stage_text), "Connecting...");
    cj.sc = &lj.sc;
    cj.cl = &cl;
    cj.dr = &dr;
    cj.ar = &ar;
    cj.ret = -1;
    snprintf(title, sizeof(title), ui_translate("Connecting to %s"), host_display_name());
#ifdef _XBOX
    launch_connecting=true;
    launch_set_status(LAUNCH_CONNECTING);
#endif
    task_interrupt_transport=true;task_limit_ms=HOST_NEGOTIATION_MS;
    run_task(connect_task, &cj, draw_connecting, title);
    task_interrupt_transport=false;
    if(task_was_cancelled || task_timed_out) {
        if(cj.ret==0)LiStopConnection();
        if(retro_240p_entered)plat_crt_240p_exit();
#ifdef _XBOX
        launch_end();
#endif
        ui_suspended=false;
        if(task_timed_out) {
            connection_note("STREAM_SETUP",connection_stage==STAGE_RTSP_HANDSHAKE?"RTSP_TIMEOUT":"STREAM_SETUP_TIMEOUT");
            connection_alert("Connection timed out","The app started, but the stream did not connect in time. Check the streaming software on your PC.",stage_text);
        }
        return false;
    }
#ifdef _XBOX
    if (cj.ret!=0 && !launch_cancelled() &&
        (lj.sc.supportedVideoFormats & VIDEO_FORMAT_MPEG2) &&
        (server.info.serverCodecModeSupport & SCM_MPEG2) &&
        (failed_connection_stage==STAGE_RTSP_HANDSHAKE || failed_connection_stage==STAGE_VIDEO_STREAM_START)) {
        cl_log("[NET] MPEG-2 attempt failed; retrying H.264\n");
        lj.sc.supportedVideoFormats=VIDEO_FORMAT_H264;
        ui_suspended=false;plat_atomic_store(&launch_handoff,0);
        launch_retry();
        launch_present();
        connection_terminated=false;termination_error=0;
        task_interrupt_transport=true;task_limit_ms=HOST_NEGOTIATION_MS;
        run_task(connect_task,&cj,draw_connecting,title);task_interrupt_transport=false;
    }
    if(cj.ret!=0 && !task_was_cancelled && !task_timed_out && !launch_cancelled() && lj.sc.audioConfiguration==AUDIO_CONFIGURATION_51_SURROUND) {
        /* LiStartConnection unwinds failed initialization before returning. Retry once
         * with stereo, keeping the user's saved surround preference for future sessions. */
        ui_suspended=false;plat_atomic_store(&launch_handoff,0);
        plat_atomic_store(&launch_handoff_failed,0);
        connection_stage=0;
        /* Keep the owned atlas/art and visual clock through the stereo retry. */
        launch_retry();
        launch_present();
        lj.sc.audioConfiguration=audio_select_configuration(false);
        connection_terminated=false;termination_error=0;
        snprintf(stage_text,sizeof(stage_text),"Connecting...");
        task_interrupt_transport=true;task_limit_ms=HOST_NEGOTIATION_MS;
        run_task(connect_task,&cj,draw_connecting,title);task_interrupt_transport=false;
    }
#endif

    if(task_was_cancelled || task_timed_out) {
        if(cj.ret==0)LiStopConnection();
        if(retro_240p_entered)plat_crt_240p_exit();
#ifdef _XBOX
        launch_end();
#endif
        ui_suspended=false;
        if(task_timed_out) {
            connection_note("STREAM_SETUP",connection_stage==STAGE_RTSP_HANDSHAKE?"RTSP_TIMEOUT":"STREAM_SETUP_TIMEOUT");
            connection_alert("Connection timed out","The app started, but the stream did not connect in time. Check the streaming software on your PC.",stage_text);
        }
        return false;
    }
    if (cj.ret != 0) {
        if(retro_240p_entered)plat_crt_240p_exit();
#ifdef _XBOX
        bool cancelled=launch_cancelled();launch_end();if(cancelled){ui_suspended=false;return false;}
#endif
        perf_flush();
        perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
        plat_connection_trace_flush();
        ui_suspended = false;
        cl_log("[RESOLUTION] stage=stream_connect requested=%dx%d@%d stage_text=%s\n",
               cfg.width, cfg.height, cfg.fps, stage_text);
        plat_diagnostics_flush();
        connection_note("STREAM_SETUP",connection_stage==STAGE_RTSP_HANDSHAKE?"RTSP_FAILED":"STREAM_SETUP_FAILED");
        connection_alert("Couldn't connect","The app started, but the stream could not connect. Check your PC's streaming software and firewall.",stage_text);
        return false;
    }

    plat_diagnostics_checkpoint("Releasing menu GPU textures for streaming\n");
#ifndef _XBOX
    plat_release_menu_textures();
#endif
    input_configure(cfg.quit_combo, cfg.stick_deadzone);
    input_calibrate(cfg.left_min,cfg.left_max,cfg.right_min,cfg.right_max);
#ifdef _XBOX
    input_configure_guide(cfg.pc_guide_enabled, 350u);
    input_configure_low_latency(config_overlay_mode(&cfg)==3 && cfg.stream_profile==0 && !cfg.user_profile[0]);
    ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);
    input_configure_pointer(cfg.mouse_speed,cfg.mouse_acceleration,cfg.mouse_scroll_ms,cfg.stats_overlay);
    input_configure_overlay(config_overlay_mode(&cfg));
    input_configure_desktop(&cfg.desktop,cfg.desktop_start || (cfg.desktop_app==app_id &&
        cfg.desktop_host[0] && server.uuid[0] && !strcmp(cfg.desktop_host,server.uuid)));
#endif
    started = plat_now_ms();
#ifdef _XBOX
    launch_watch_started=first_media_since=started;
    bool overlay_dirty = false;
#endif
    last_network_ms = started - 1000;
    adaptation.started=started;
    plat_diagnostics_checkpoint("Streaming active; no clean return recorded yet\n");
    plat_diagnostics_flush();
    input_stream_start();
#ifdef _XBOX
    if(cfg.diagnostic_log){
        video_get_stats(&capture_first);
        capture_first_complete=(uint32_t)perf_counter_read(PERF_C_VIDEO_FRAMES_COMPLETE);
        perf_capture_start(true);
    }
#endif
    while (!connection_terminated && !input_quit_requested()) {
#ifdef _XBOX
        if(cfg.diagnostic_log && perf_capture_tick()){video_get_stats(&capture_last);capture_closed=true;}
#endif
#ifdef _XBOX
        if(launch_active())art_launch_tick();else {launch_collect();art_drain();}
        if(launch_cancelled())break;
        if(!launch_has_video() && !plat_system_ui_active() && plat_now_ms()-first_media_since>=HOST_FIRST_MEDIA_MS){launch_timed_out=true;break;}
        if(plat_system_ui_active())first_media_since=plat_now_ms();
        if(launch_cover_timeout(&launch_watch_started,&launch_watch_video,plat_now_ms(),launch_active(),launch_has_video(),plat_system_ui_active())){launch_timed_out=true;break;}
#endif
        video_error=video_get_stream_error();
        if(video_error!=VIDEO_STREAM_OK)break;
        uint32_t now = plat_now_ms();
#ifdef _XBOX
        if(plat_system_ui_active() || launch_active()) {
            watchdog.armed=watchdog.warned=0;watchdog.level=0;
        } else if(now-last_watchdog_ms>=250) {
            last_watchdog_ms=now;
            video_get_progress(&progress);
            int was_warned=watchdog.warned;
            enum video_stall_kind old_kind=watchdog.kind;
            unsigned old_successes=watchdog.successes;
            unsigned old_level=watchdog.level;
            unsigned level=video_watchdog_tick(&watchdog,&progress,now);
            if(watchdog.warned && (!was_warned || old_kind!=watchdog.kind))
                cl_log("[VIDEO STALL] detected; stage=%s RX=%u assembled=%u submitted=%u decoded=%u queued=%u selected=%u uploaded=%u GPU=%u Present=%u/%u serial=%u slots=%u/%u\n",
                    video_stall_name(watchdog.kind),progress.count[VP_RX]-watchdog.baseline.count[VP_RX],
                    progress.count[VP_ASSEMBLED]-watchdog.baseline.count[VP_ASSEMBLED],
                    progress.count[VP_SUBMITTED]-watchdog.baseline.count[VP_SUBMITTED],
                    progress.count[VP_DECODED]-watchdog.baseline.count[VP_DECODED],
                    progress.count[VP_QUEUED]-watchdog.baseline.count[VP_QUEUED],
                    progress.count[VP_SELECTED]-watchdog.baseline.count[VP_SELECTED],
                    progress.count[VP_UPLOADED]-watchdog.baseline.count[VP_UPLOADED],
                    progress.count[VP_GPU_SUBMITTED]-watchdog.baseline.count[VP_GPU_SUBMITTED],
                    progress.count[VP_PRESENT_CALLED]-watchdog.baseline.count[VP_PRESENT_CALLED],
                    progress.count[VP_PRESENT_COMPLETED]-watchdog.baseline.count[VP_PRESENT_COMPLETED],
                    progress.frame_serial,progress.cached_ready,progress.cached_in_flight);
            if(watchdog.successes>old_successes)cl_log("[VIDEO STALL] recovered; level=%u\n",old_level);
            if(level) {
                if(old_level && old_level<4)watchdog.failures++;
                cl_log("[VIDEO STALL] recovery level=%u stage=%s age=%u ms\n",
                    level,video_stall_name(watchdog.kind),now-watchdog.last_present_ms);
                if(level==1)video_recover_frame_queue();
                else if(level==2 && (watchdog.kind==VS_RX || watchdog.kind==VS_ASSEMBLY || watchdog.kind==VS_DECODER)){
                    LiRequestIdrFrame();video_progress_note(VP_IDR_REQUESTED);
                }
                else if(level==3 && watchdog.kind==VS_DECODER)video_request_decoder_reset();
                else if(level==4 || level==5) {
                    /* There is no safe in-session GPU reset or public MCC video-only
                     * restart. Never release a texture with an outstanding fence. */
                    watchdog.failures++;
                    plat_log("[VIDEO STALL] recovery unavailable: GPU resources or MCC video lifecycle cannot be safely reset in place\n");
                } else if(level==6) {
                    bool safe=video_watchdog_reconnect_safe(&watchdog,&progress,now,video_reconnects)!=0;
                    if(safe){watchdog_reconnect=true;video_reconnects++;break;}
                    watchdog.failures++;
                    plat_log("[VIDEO STALL] final failure; automatic reconnect unsafe or already attempted\n");
                }
            }
        }
#endif
#ifdef _XBOX
        int live_overlay = input_overlay_mode();
        if (live_overlay != config_overlay_mode(&cfg)) {
            if (live_overlay != 0 && config_overlay_mode(&cfg) == 0)
                last_network_ms = now - 1000;
            cfg.overlay_mode = live_overlay;
            cfg.stats_overlay = live_overlay != 0;
            overlay_dirty = true;
        }
        if (overlay_dirty && auto_live_duration_ms == 0 && (input_quick_snapshot() & 1u) == 0) {
            config_save(&cfg);
            overlay_dirty = false;
        }
        bool need_net = live_overlay != 0 || vo.stats_overlay || cfg.history_enabled || cfg.adaptive_quality;
#else
        bool need_net = vo.stats_overlay || cfg.history_enabled || cfg.adaptive_quality;
#endif
        if (need_net && now - last_network_ms >= 1000) {
            uint32_t rtt = 0, variance = 0;
            bool valid = LiGetEstimatedRttInfo(&rtt, &variance);
            video_set_network_stats(rtt, variance, valid, LiGetPendingVideoFrames(), LiGetPendingAudioDuration());
            last_network_ms = now;
            if(cfg.adaptive_quality) {
                struct video_stats measured;video_get_stats(&measured);
                struct perf_pressure pressure;perf_pressure_read(&pressure);
                struct adaptive_evidence evidence={0};
                evidence.network_valid=pressure.valid && pressure_previous.valid;
                evidence.recovered=pressure.recovered-pressure_previous.recovered;
                evidence.missing=pressure.missing-pressure_previous.missing;
                evidence.lost=pressure.lost-pressure_previous.lost;
                evidence.overflows=pressure.overflows-pressure_previous.overflows;
                evidence.queue=(unsigned)LiGetPendingVideoFrames();evidence.decode_us=measured.avg_decode_us;
                evidence.fps=cfg.fps;evidence.refresh_ms=cfg.refresh_interval_ms;
                evidence.suspended=plat_system_ui_active();pressure_previous=pressure;
                int reason=adaptive_stream_observe(&adaptation,now,&evidence);
                if(reason) {adapt_reason=reason;plat_log(adaptive_stream_advice(reason));}
            }
        }
#ifdef _XBOX
        if (auto_live_duration_ms > 0 && now - started >= auto_live_duration_ms)
            break;
#endif
        plat_sleep_ms(8);
    }
    video_error=video_get_stream_error();
    bool remote_terminated=connection_terminated;
#ifdef _XBOX
    video_get_progress(&last_video_progress);
    last_video_watchdog=watchdog;
    last_video_progress_at_ms=plat_now_ms();
#endif
    local_exit = input_quit_requested() && !connection_terminated && video_error==VIDEO_STREAM_OK;
#ifdef _XBOX
    if(launch_cancelled() || (auto_live_duration_ms > 0 && !connection_terminated && video_error==VIDEO_STREAM_OK))local_exit=true;
#endif
    uint32_t teardown_started=plat_now_ms(),teardown_input_ms;
    plat_log("[STREAM] Disconnect requested\n");
    plat_shutdown_stage("Stopping controller forwarding\n");
    perf_mark(PERF_STOP_BEGIN);
#ifdef _XBOX
    if(cfg.diagnostic_log && !capture_closed){perf_capture_close();video_get_stats(&capture_last);capture_closed=true;}
#endif
    input_stream_stop();
#ifdef _XBOX
    if (overlay_dirty && auto_live_duration_ms == 0) {
        config_save(&cfg);
        overlay_dirty = false;
    }
#endif
    teardown_input_ms=plat_now_ms()-teardown_started;
    plat_log("[STREAM] Input forwarding stopped\n");
    elapsed = plat_now_ms() - started;
    plat_shutdown_stage("Stopping Moonlight transport\n");
    uint32_t transport_stop_started=plat_now_ms();
    LiStopConnection();
    if(retro_240p_entered)plat_crt_240p_exit();
    cl_log("[UX] teardown input_ms=%u transport_ms=%u total_ms=%u\n",teardown_input_ms,plat_now_ms()-transport_stop_started,plat_now_ms()-teardown_started);
    plat_log("[STREAM] Moonlight session terminated; video, audio and decoder stopped\n");plat_milestone_report("stream_end");
#ifdef _XBOX
    /* Final counters include work completed while transport workers drained.
     * Keep the earlier snapshot if teardown itself never returns. */
    video_get_progress(&last_video_progress);
    last_video_progress_at_ms=plat_now_ms();
    launch_end();
#endif
    cl_log("[UX] teardown resources_total_ms=%u\n",plat_now_ms()-teardown_started);
    perf_mark(PERF_RETURN_MENU);
    perf_flush();
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
    plat_connection_trace_flush();
    plat_shutdown_stage("Transport stopped; returning to Moonlight\n");
    ui_suspended = false;
    plat_diagnostics_checkpoint(local_exit ? "Clean local return to Moonlight\n" : "Stream ended; see termination error in log\n");
    if(cfg.diagnostic_log)plat_diagnostics_flush();

#ifdef _XBOX
    if(audio_fallback_reason())plat_log(audio_fallback_reason());
#endif
    save_session_report(elapsed);
    save_video_stall_report(video_error,watchdog_reconnect?"bounded_video_reconnect":
        local_exit?"local_exit":remote_terminated?"remote_termination":
        video_error?"video_error":"host_or_user_exit");
#ifdef _XBOX
    if(cfg.diagnostic_log)save_latency_capture(&capture_first,&capture_last,capture_first_complete);
#endif
    record_session(app_id,app_title,elapsed);
#ifdef _XBOX
    if(cfg.diagnostic_log && cfg.stats_overlay)plat_archive_session_reports();
    if(launch_timed_out){
        connection_note("WAITING_FIRST_FRAME","FIRST_FRAME_TIMEOUT");
        connection_alert("No usable video","The stream connected, but no picture arrived. Check the PC and reconnect.","FIRST_FRAME_TIMEOUT");
        stream_return_home=true;return false;
    }
#endif
    if(video_error!=VIDEO_STREAM_OK) {
        struct video_stats evs;video_get_stats(&evs);
        cl_log("[RESOLUTION] stage=video_decode error=%d requested=%dx%d received=%dx%d\n",
               video_error,cfg.width,cfg.height,evs.actual_w,evs.actual_h);
        message(ICON_ERROR,"Video stream stopped",video_error==VIDEO_STREAM_UNSUPPORTED_SIZE?
            "The host sent an unsupported stream size. Choose even dimensions up to 1920x1080, or up to 2560 wide for streams up to 256 lines.":
            "Not enough resources to display the video. The connection was closed safely; reconnect with a lower resolution.");
        stream_return_home=true;
        return false;
    }
    if(connection_terminated && termination_error!=ML_ERROR_GRACEFUL_TERMINATION)
        connection_note("STREAMING","NETWORK_INTERRUPTED");
    if(adapt_reason)message(ICON_INFO,"Next-session recommendation",adaptive_stream_advice(adapt_reason));
    if(watchdog_reconnect) {
        /* Teardown is complete. Reconnect only after explicit controller approval. */
        return confirm_action("Video stalled","The session stopped safely. Reconnect with the current settings?","Reconnect");
    }
    if (local_exit) {
        plat_log("[UI] Returning to MoonX360\n");
        /* Resume the calling Library/Home with its selection and warm cache. */
        stream_return_home = false;
        return false;
    }
    return show_stream_stats(elapsed);
}

/* One synchronous lifetime surrounds every exit, including preflight/cancel.
 * LiStopConnection drains transport/render and termination callbacks first. */
static bool stream_session(int app_id,const char *app_title)
{
    unsigned generation=++session_generation;
    plat_atomic_store(&task_cancel,0);task_was_cancelled=task_timed_out=false;
    task_interrupt_transport=false;gs_set_request_cancel(NULL);
    server.cancel=NULL;server.wake_cancel=NULL;
    connection_terminated=false;termination_error=0;plat_atomic_store(&connection_poor,0);
    cl_log("[SESSION] generation=%u host=%s app=%d state=begin cancel=0\n",generation,host_key(),app_id);
    char freeze_stage[128];
    snprintf(freeze_stage,sizeof(freeze_stage),"[FREEZE] session generation=%u app=%d start cancel=0\n",generation,app_id);
    plat_diagnostics_checkpoint(freeze_stage);
    bool retry=stream_once(app_id,app_title);
    cl_log("[SESSION] generation=%u host=%s app=%d state=stopped cancel=%d retry=%d error=%d\n",generation,host_key(),app_id,plat_atomic_load(&task_cancel),retry,termination_error);
    gs_stream_reset(&server);
    plat_log("[STREAM] Resources released\n");
    plat_atomic_store(&task_cancel,0);task_was_cancelled=task_timed_out=false;
    task_interrupt_transport=false;gs_set_request_cancel(NULL);ui_suspended=false;
    connection_terminated=false;termination_error=0;plat_atomic_store(&connection_poor,0);
#ifdef _XBOX
    launch_connecting=false;plat_atomic_store(&launch_handoff,0);
#endif
    return retry;
}

struct switch_job {
    struct gs_server host;
    int previous_app,target_app;
    bool confirmed,ok;
    char error[256];
};
static void *switch_task(void *arg)
{
    struct switch_job *j=(struct switch_job*)arg;
    static struct gs_app listed[MAX_APPS]; /* worker is joined before reuse */
    j->host.cancel=&task_cancel;
    task_state(HOST_FETCHING_APPS);
    int count=gs_applist(&j->host,listed,MAX_APPS);
    bool found=false;for(int i=0;i<count;i++)if(listed[i].id==j->target_app)found=true;
    if(!found){snprintf(j->error,sizeof(j->error),"%s",count<0?gs_error():"This app is no longer listed by the selected PC. Refresh the library.");return NULL;}
    if(j->confirmed) {
        task_state(HOST_SWITCHING);
        if(!gs_switch_app(&j->host,j->previous_app,j->target_app)) {
            snprintf(j->error,sizeof(j->error),"%s",gs_error());return NULL;
        }
        /* Revalidate after termination: a library entry can be removed on PC. */
        task_state(HOST_FETCHING_APPS);count=gs_applist(&j->host,listed,MAX_APPS);
        found=false;for(int i=0;i<count;i++)if(listed[i].id==j->target_app)found=true;
        if(!found){snprintf(j->error,sizeof(j->error),"%s",count<0?gs_error():"The selected app is no longer available. Refresh the library.");return NULL;}
    }
    j->ok=!plat_atomic_load(&task_cancel);return NULL;
}
static bool prepare_selected_app(int app_id)
{
    /* One synchronous menu operation, with HTTP owned by the existing worker.
     * No input from Library/Home/Aurora is dispatched until it has joined. */
    uint32_t validation_started=plat_now_ms();
    discovery_pause();refresh_server();
    if(task_was_cancelled || task_start_failed)return false;
    if(!server_ok){if(!aurora_direct_active)recover_host_ui();return false;}
    if(!server.paired) {
        if(aurora_direct_active)return false; /* preserve Direct Launch pairing chooser */
        do_pair();
        if(task_was_cancelled || !server.paired)return false;
        refresh_server();
        if(task_was_cancelled || !server_ok || !server.paired)return false;
    }
    bool switching=server.current_game && server.current_game!=app_id;
    if(!switching && !aurora_direct_active) {
        /* The selection already came from this host's Library/Home. gs_launch
         * rechecks the paired host and running app immediately before Play. */
        cl_log("[UX] preflight app=%d total_ms=%u switched=0 ok=1\n",
            app_id,plat_now_ms()-validation_started);
        return true;
    }
    if(switching) {
        int choice=0;
        for(;;) {
            ui_draw_switch_confirm(choice);ui_present();int key=wait_button();
            if(key&B_FLAG)return false;
            if(key&(LEFT_FLAG|UP_FLAG))choice=0;
            if(key&(RIGHT_FLAG|DOWN_FLAG))choice=1;
            if(key&A_FLAG){if(!choice)return false;break;}
        }
    }
    struct switch_job job;memset(&job,0,sizeof(job));job.host=server;
    job.previous_app=server.current_game;job.target_app=app_id;
    job.host.rtsp_session_url=NULL;job.host.info.rtspSessionUrl=NULL;
    job.host.info.address=job.host.address;job.host.info.serverInfoAppVersion=job.host.app_version;
    job.host.info.serverInfoGfeVersion=job.host.gfe_version;
    job.confirmed=switching;
    run_busy(job.confirmed?"Switching application":"Checking application",
        job.confirmed?"Waiting for the PC to end the previous session.":"Validating the app on the selected PC.",switch_task,&job);
    bool ok=job.ok && !task_was_cancelled && !task_timed_out && !task_start_failed &&
        !strcmp(server.uuid,job.host.uuid) && !strcmp(server.address,job.host.address);
    if(ok)server.current_game=job.host.current_game;
    if(!ok && !task_was_cancelled)message(ICON_ERROR,"Couldn't start app",job.error[0]?job.error:"The operation timed out or the selected PC changed. Refresh and try again.");
    cl_log("[UX] preflight app=%d total_ms=%u switched=%d ok=%d\n",app_id,plat_now_ms()-validation_started,job.confirmed,ok);
    gs_server_free(&job.host);return ok;
}
#ifdef _XBOX
static void log_stream_environment(void)
{
    int link=plat_network_link();char info[256],mode[160];
    plat_display_info(mode,sizeof(mode));
    snprintf(info,sizeof(info),"[ENV] console_link=%s; host_path=unknown; physical=%s; crt_output_status=%d\n",
        console_link_name(link),mode,plat_crt_output_status());plat_log(info);
}
#endif
static bool prepare_retro_240p_session(void)
{
    struct crt_output_status st;
    if(!config_is_crt_retro(&cfg))return true;
    plat_crt_output_query(&st);
    if(st.retro_240p_available)return true;
#ifdef _XBOX
    if(launch_active())launch_end();
#endif
    struct ui_setting rows[2]={
        {"Use CRT (640x480)","480i / 60 FPS / 3 Mbps","Continue with 640x480 standard CRT output (preserves saved settings)."},
        {"Cancel","Back",crt_output_reason_text(st.reason)}
    };
    const int kinds[2]={UI_OPTION_ACTION,UI_OPTION_ACTION};
    int choice=0;
    for(;;) {
        ui_draw_settings_options("CRT Retro (240p) unavailable",rows,kinds,2,choice);ui_present();
        int key=wait_button();
        if(key&B_FLAG)return false;
        if(key&(UP_FLAG|DOWN_FLAG))choice=!choice;
        if(key&A_FLAG){if(choice!=0)return false;break;}
    }
    config_select_factory(&cfg,CONFIG_PROFILE_CRT_DISPLAY);
    return true;
}

static void stream(int app_id, const char *app_title)
{
    plat_milestone(MS_STREAM_REQUESTED);
    /* Background pixels stay alive: queued/borrowed UI frames may still reference them. */
    stream_return_home=false;
    /* Reject an unavailable explicit backend before preflight can switch or
     * launch a host app. No partial decoder or GPU queue exists to unwind. */
    int decoder=video_decoder_resolve(cfg.decoder_backend);
    if(decoder<0) {
        message(ICON_ERROR,"Video decoder unavailable",video_decoder_unavailable_reason());
        return;
    }
    cl_log("[DECODER] requested=%s active=%s system_gpu_compiled=0\n",
           video_decoder_key(cfg.decoder_backend),video_decoder_key(decoder));
    if(!require_identity())return;
    char selected_title[64];history_text(selected_title,sizeof(selected_title),app_title);
#ifdef _XBOX
    launch_selected_begin(app_id,selected_title);
#endif
    if(!prepare_selected_app(app_id)) {
#ifdef _XBOX
        if(launch_active())launch_end();
#endif
        return;
    }
    struct config requested=cfg;
    int binding=aurora_direct_active && aurora_direct_data.profile_id[0]?-1:binding_find(&game_bindings,host_key(),app_id);
    if(binding>=0) {
        const char *name=game_bindings.items[binding].profile;
        if(!strncmp(name,"factory:",8))config_apply_preset(&cfg,atoi(name+8));
        else if(!strncmp(name,"user:",5)) {
            struct user_profiles profiles;memset(&profiles,0,sizeof(profiles));bool applied=false;
            if(config_profiles_load(&profiles))for(int i=0;i<profiles.count;i++)if(!strcmp(profiles.items[i].name,name+5))applied=config_profiles_apply(&profiles,i,&cfg);
            if(!applied)message(ICON_INFO,"Game profile unavailable","The assigned saved profile is missing or unreadable. Current stream settings will be used.");
        }
    }
#ifdef _XBOX
    log_stream_environment();
    if(launch_active() && strcmp(launch_identity,host_key()))launch_set_wait(launch_selected_delay(app_id,selected_title));
    /* Pairing may have upgraded the stable host key before profile lookup.
     * Update only the existing text atlas if the effective profile changed. */
    if(launch_active() && memcmp(&requested,&cfg,sizeof(cfg))) {
        ui_launch_session(selected_profile_name(),cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps);
        ui_launch_crt_note(config_crt_profile(&cfg) && plat_crt_output_status()!=1);
        launch_refresh_text();
    }
    launch_validated_app=app_id;launch_validated_operation=task_generation+1;
#endif
    if(!prepare_retro_240p_session()){cfg=requested;return;}
    adaptive_reconnects=0;
    video_reconnects=0;
#ifdef _XBOX
    update_service_set_streaming(true);
#endif
    char stable_title[64];history_text(stable_title,sizeof(stable_title),selected_title);
    while (stream_session(app_id, stable_title)) {
#ifdef _XBOX
        if(input_close_app_requested())break;
#endif
        /* Fully stopped transport; the next attempt owns its entire launch UI. */
    }
#ifdef _XBOX
    update_service_set_streaming(false);
    if(mpeg2_host_missing){mpeg2_host_missing=false;ui_toast_show(UI_TOAST_WARN,"This PC has no MPEG-2 support. H.264 was used.",plat_now_ms(),5000u);}
#endif
    cfg=requested; /* adaptation never overwrites the saved/manual preference */
    if(!aurora_direct_active)remember_played_art(app_id);
#ifdef _XBOX
    if(input_close_app_requested()) {
        if(server.current_game) {
            bool ok=false;
            run_busy("Stopping app",stable_title,quit_task,&ok);
            if(ok)server.current_game=0;
            else message(ICON_ERROR,"Couldn't stop app",gs_error());
        }
        stream_return_home=true;
    }
#endif
}

#ifdef _XBOX
static bool aurora_direct_choice(const char *reason)
{
    struct ui_setting rows[]={
        {"Open MoonX360","A","Open the normal Home and library."},
        {"Return to Dashboard","B","Disconnect and close MoonX360."}};
    int selected=0;
    for(;;) {
        ui_draw_settings_page(reason,rows,2,selected);ui_present();
        int key=wait_button();
        if(key&B_FLAG)return false;
        if(key&UP_FLAG || key&DOWN_FLAG)selected=!selected;
        if(key&A_FLAG)return selected==0;
    }
}
static bool aurora_direct_execute(void)
{
    plat_direct_launch_stage("direct execute begin");
    struct config before=cfg;
    bool found=false;
    char line[256];
    snprintf(line,sizeof(line),"[Aurora] DirectLaunch detected hostId=%s appId=%d profile=%s\n",
             aurora_direct_data.host_id,aurora_direct_data.app_id,
             aurora_direct_data.profile_id[0]?aurora_direct_data.profile_id:"game/current");plat_log(line);
    for(int i=0;i<hosts.count;i++)if(hosts.hosts[i].uuid[0] &&
        wake_identity(aurora_direct_data.host_id,hosts.hosts[i].uuid)) {
        snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[i].ip);
        snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[i].uuid);
        found=true;break;
    }
    if(!found){plat_direct_launch_stage("saved host not found");cfg=before;return aurora_direct_choice("Saved host not found");}
    plat_direct_launch_stage("saved host selected");
    if(aurora_direct_data.profile_id[0]) {
        bool applied=false;
        const char *token=aurora_direct_data.profile_id;
        if(!strncmp(token,"factory:",8)) {
            char *end=NULL;long preset=strtol(token+8,&end,10);
            if(end!=token+8 && !*end && preset>0 && preset<CONFIG_PROFILE_COUNT){config_select_factory(&cfg,(int)preset);applied=true;}
        } else if(!strncmp(token,"user:",5)) {
            struct user_profiles p;memset(&p,0,sizeof(p));
            if(config_profiles_load(&p))for(int i=0;i<p.count;i++)
                if(!strcmp(p.items[i].name,token+5))applied=config_profiles_apply(&p,i,&cfg);
        }
        if(!applied){plat_log("[Aurora] Shortcut profile missing; using Smooth\n");config_select_factory(&cfg,CONFIG_PROFILE_SMOOTH);}
    } else {
        errno=0;char *bindings=storage_read("game-bindings.tsv",NULL);
        bindings_decode(&game_bindings,bindings);free(bindings);
    }
    cfg.launch_cover_ms=0;cfg.launch_animation=false;
    char *history=storage_read("sessions.tsv",NULL);history_decode(&session_history,history);free(history);
    plat_diagnostics_configure(cfg.diagnostic_log);ui_set_exit_shortcut(cfg.quit_combo);
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
    ui_draw_splash("Connecting to Gaming PC...",plat_now_ms());ui_present();
    if(!require_identity()){
        cfg=before;
        return aurora_direct_choice(task_was_cancelled?"Direct Launch cancelled":"Client certificate unavailable");
    }
    plat_direct_launch_stage("client identity ready");
    plat_log("[Aurora] host selected; launching stream\n");
    plat_prepare_video();
    plat_direct_launch_stage("stream begin");
    stream(aurora_direct_data.app_id,aurora_direct_data.title);
    plat_direct_launch_stage("stream returned");
    cfg=before;
    if(app_exit_pending){plat_exit_to_dashboard();return false;}
    if(!server_ok)return aurora_direct_choice(server_error[0]?server_error:"Host offline");
    if(!server.paired)return aurora_direct_choice("This PC is not paired with MoonX360");
    return aurora_direct_choice("Direct Launch ended");
}
#endif

/* ------------------------------------------------------------ apps */

static volatile int art_cancel,art_request=-1,art_ready=-1,art_streaming,art_io_cancel;
static uint32_t *art_result;
static volatile int art_finished,art_persist,art_serial;
static const uint32_t *art_persist_pixels;
static bool art_aborted;
static bool art_network,art_disk_hit,art_resource_retry;
static uint32_t art_fetched;
static struct cover_disk_cache art_disk;
static bool art_persistent_enabled=true;
static bool art_host_online=true;
static int art_budget_mb=128;
static uint32_t art_memory_hits,art_disk_hits,art_downloads,art_failures,art_stale_used;
static int art_version;
static unsigned art_context;
static struct ui_cover_cache art_cache;
static struct ui_cover_key opening_art_key;
static bool opening_art_pin;
static int opening_art_id;
struct art_work {struct ui_cover_key key;char host_identity[96];struct gs_server host;unsigned context;int slot,protocol_app;bool disk,network,stale,persist,priority;};
static struct art_work art_job;
static void art_key(struct ui_cover_key *key,int app)
{
    memset(key,0,sizeof(*key));snprintf(key->host,sizeof(key->host),"%s",host_key());
    key->app=app;ui_art_size(&key->w,&key->h);
}
static const char *home_key(void)
{
    static char key[64];const char *host=host_key();
    if(strlen(host)<sizeof(key))snprintf(key,sizeof(key),"%s",host);
    else {unsigned a=2166136261u,b=0x9e3779b9u;for(const unsigned char *p=(const unsigned char*)host;*p;p++){a=(a^*p)*16777619u;b=(b^*p)*2246822519u;}snprintf(key,sizeof(key),"host:%08x:%08x",a,b);}
    return key;
}
static void art_sync_views(void)
{
    for(int i=0;i<MAX_APPS;i++) {
        uint32_t *pixels=NULL;uint32_t generation=0;
        if(i<app_count){struct ui_cover_key key;art_key(&key,apps[i].id);int slot=ui_cover_find(&art_cache,&key);
            if(slot>=0){pixels=art_cache.items[slot].pixels;generation=art_cache.items[slot].generation;}}
        if(app_art[i]!=pixels || art_generation[i]!=generation)art_version++;
        app_art[i]=pixels;art_generation[i]=generation;
    }
}
static void art_memory(void)
{
    unsigned count=0,bytes=0;
    for(int i=0;i<UI_COVER_LIMIT;i++)if(art_cache.items[i].pixels){count++;bytes+=art_cache.items[i].key.w*art_cache.items[i].key.h*4;}
    ui_draw_cover_memory(count,bytes);
}
static void art_drain(void)
{
    if(plat_atomic_load(&art_finished)) {
        if(art_job.slot>=0 && art_job.slot<UI_COVER_LIMIT && ui_cover_same(&art_cache.items[art_job.slot].key,&art_job.key))
            art_cache.items[art_job.slot].inflight=false;
        plat_atomic_store(&art_finished,0);plat_atomic_store(&art_request,-1);
    }
    int completed=plat_atomic_load(&art_ready);if(completed<0)return;
    struct art_work job=art_job;uint32_t *pixels=art_result;art_result=NULL;
    bool network=art_network,disk=art_disk_hit;uint32_t fetched=art_fetched,now=plat_now_ms();
    /* Snapshot request identity before releasing the worker's publication slot. */
    /* Keep the mailbox occupied until the worker has finished persistence. */
    /* Also remember failures for results made stale by a host switch. */
    if(network && !art_aborted)ui_cover_attempt(&art_cache,&job.key,now,pixels!=NULL);
    if(disk)art_disk_hits++;
    if(network && !art_aborted){if(pixels)art_downloads++;else {art_failures++;if(job.stale)art_stale_used++;}}
    if(job.context!=art_context || strcmp(job.host_identity,host_key())) {
        if(job.slot>=0 && ui_cover_same(&art_cache.items[job.slot].key,&job.key))art_cache.items[job.slot].inflight=false;
        if(perf_enabled())cl_log("[ART] app=%d stage=publish outcome=context-rejected context=%u\n",job.protocol_app,job.context);
        free(pixels);plat_atomic_store(&art_ready,-1);return;
    }
    bool has_result=pixels!=NULL;
    const uint32_t *old=art_cache.items[job.slot].pixels;
    if(pixels && (!old || memcmp(old,pixels,(size_t)job.key.w*job.key.h*4))) {ui_drop_main_cache();ui_draw_retire_image(old);}
    bool published=ui_cover_publish(&art_cache,job.slot,&job.key,pixels,now);
    if(published)art_version++;
    if(perf_enabled())cl_log("[ART] app=%d stage=publish changed=%d generation=%u stale=%d context=%u\n",job.protocol_app,published,art_cache.items[job.slot].generation,old!=NULL,job.context);
    /* Prevent eviction or refresh while the worker reads the published pixels.
     * No extra full-size allocation; UI owns them after publication. */
    art_cache.items[job.slot].inflight=true;
    if(art_aborted) {art_cache.items[job.slot].disk_checked=false;art_cache.items[job.slot].attempt=false;}
    if(art_resource_retry){struct ui_cover_entry *e=art_cache.items+job.slot;e->resource_retry=true;e->disk_checked=false;e->attempt=false;e->attempted=now;}
    art_persist_pixels=has_result?art_cache.items[job.slot].pixels:NULL;
    plat_atomic_store(&art_persist,has_result && network && job.persist && !art_aborted?1:0);
    if(disk && pixels)art_cache.items[job.slot].updated=fetched;
    art_sync_views();art_memory();
    plat_atomic_store(&art_ready,-1);
}
static void *art_loader(void *arg)
{
    (void)arg;int handled=-1;
    while(!plat_atomic_load(&art_cancel)) {
        int slot=plat_atomic_load(&art_request);int serial=plat_atomic_load(&art_serial);
        if(slot<0 || serial==handled || plat_atomic_load(&art_ready)>=0 || plat_atomic_load(&art_finished)){plat_sleep_ms(4);continue;}
        /* Immutable host/app/size/context, never an index into mutable apps[]. */
        struct art_work job=art_job;handled=serial;
        unsigned char *png=NULL;size_t len=0;uint32_t *scaled=NULL;
        bool network=false,disk=false,retry=false;uint32_t loaded=0;
        uint32_t job_started=plat_now_ms(),disk_ms=0,decode_ms=0;
        if(job.disk && !plat_atomic_load(&art_streaming) && !plat_atomic_load(&art_cancel)) {
            scaled=cover_disk_read(&art_disk,storage_dir(),&job.key,plat_now_ms(),&loaded);disk=scaled!=NULL;
            retry=art_disk.read_result==COVER_DISK_RETRY;disk_ms=plat_now_ms()-job_started;
        }
        if(retry || (job.disk && art_disk.read_result==COVER_DISK_CORRUPT))cl_log("[ART] app=%d stage=disk outcome=%s\n",job.protocol_app,retry?"retry":"corrupt");
        if(job.disk && perf_enabled())cl_log("[ART] app=%d disk_hit=%d\n",job.protocol_app,disk);
        if(!scaled && !retry && job.network && !plat_atomic_load(&art_cancel) && !plat_atomic_load(&art_streaming)) {
            network=true;uint64_t fetched=perf_enabled()?perf_clock():0;
            bool available=gs_app_art(&job.host,job.protocol_app,&png,&len);
            if(fetched)perf_record(PERF_COVER_HTTP,perf_clock()-fetched);
            bool allowed=available && cover_decode_allowed(png,len);
            if(allowed && !plat_atomic_load(&art_cancel) && !plat_atomic_load(&art_streaming)) {uint32_t decode_started=plat_now_ms();scaled=plat_decode_art(png,len,job.key.w,job.key.h);decode_ms=plat_now_ms()-decode_started;}
            if(!scaled && !plat_atomic_load(&art_io_cancel))cl_log("[ART] app=%d stage=%s outcome=failed\n",job.protocol_app,!available?"download":!allowed?"format":"decode");

            if(!scaled && job.stale)plat_log("[Artwork] refresh failed, keeping cached artwork\n");
            if(perf_enabled())cl_log("[ART] app=%d http=%d bytes=%u source=%d thumbnail=%d\n",job.protocol_app,available,(unsigned)len,allowed,scaled!=NULL);
        }
        free(png);
        if(plat_atomic_load(&art_cancel)){free(scaled);break;}
        art_aborted=plat_atomic_load(&art_io_cancel)!=0;
        if(art_aborted){free(scaled);scaled=NULL;}
        plat_atomic_store(&art_persist,0);
        art_network=network;art_disk_hit=disk;art_fetched=loaded;art_resource_retry=retry;
        if(perf_enabled())cl_log("[ART] app=%d stage=ready total_ms=%u disk_ms=%u decode_ms=%u disk_hit=%d network=%d cancelled=%d\n",job.protocol_app,plat_now_ms()-job_started,disk_ms,decode_ms,disk,network,art_aborted);
        art_result=scaled;plat_atomic_store(&art_ready,slot);
        while(plat_atomic_load(&art_ready)>=0 && !plat_atomic_load(&art_cancel))plat_sleep_ms(4);
        if(plat_atomic_load(&art_cancel))break; /* unclaimed pixels are released after join */
        if(plat_atomic_load(&art_persist) && !plat_atomic_load(&art_streaming) && !plat_atomic_load(&art_io_cancel)) {
            uint32_t persist_started=plat_now_ms();
            bool stored=cover_disk_write(&art_disk,storage_dir(),&job.key,art_persist_pixels,plat_now_ms());
            if(perf_enabled())cl_log("[ART] app=%d disk_persist=%d after_publish=1 persist_ms=%u\n",job.protocol_app,stored,plat_now_ms()-persist_started);
        }
        plat_atomic_store(&art_finished,1);
    }
    return NULL;
}
static void art_loader_start(void)
{
    if(art_worker)return;
    art_disk.budget_bytes=(size_t)art_budget_mb*1024u*1024u;
    plat_atomic_store(&art_cancel,0);art_worker=plat_thread_start(art_loader,NULL);
}
static void art_pause(bool pause){plat_atomic_store(&art_streaming,pause?1:0);if(pause)plat_atomic_store(&art_io_cancel,1);}
static bool art_request_app(int id,bool selected,bool evict)
{
    art_drain();
    if(selected && plat_atomic_load(&art_request)>=0 && art_job.protocol_app!=id) {
        struct ui_cover_key selected_key;art_key(&selected_key,id);
        int selected_slot=ui_cover_find(&art_cache,&selected_key);uint32_t now=plat_now_ms();
        bool needs_work=selected_slot<0 || (!art_cache.items[selected_slot].pixels && !art_cache.items[selected_slot].disk_checked) ||
            (art_host_online && ui_cover_retry(&art_cache,&selected_key,now) && ui_cover_due(&art_cache.items[selected_slot],now));
        /* A warm selection must not cancel every neighbor on each UI tick. */
        if(needs_work)plat_atomic_store(&art_io_cancel,1);
    }
    if(plat_atomic_load(&art_streaming) || plat_atomic_load(&art_request)>=0 || plat_atomic_load(&art_ready)>=0 || !art_worker)return false;
    struct ui_cover_key key;art_key(&key,id);int slot=ui_cover_find(&art_cache,&key);
    if(slot<0) {
        int victim=ui_cover_candidate(&art_cache,&key,evict);if(victim<0)return false;
        if(perf_enabled() && art_cache.items[victim].used)cl_log("[ART] app=%d stage=evict victim=%d generation=%u\n",id,art_cache.items[victim].key.app,art_cache.items[victim].generation);
        ui_drop_main_cache();ui_draw_retire_image(art_cache.items[victim].pixels);
        slot=ui_cover_slot(&art_cache,&key,evict);if(slot<0)return false;
        uint32_t generation=0;const uint32_t *home=home_art_get(&home_art,home_key(),id,&generation);
        if(home) {
            struct ui_cover_entry *e=art_cache.items+slot;size_t bytes=(size_t)key.w*key.h*4;
            e->pixels=(uint32_t*)malloc(bytes);if(e->pixels){memcpy(e->pixels,home,bytes);e->generation=++art_cache.generation;art_version++;}
        }
        art_sync_views();art_memory();
    }
    struct ui_cover_entry *e=art_cache.items+slot;e->pinned=e->visible || selected || (opening_art_pin && ui_cover_same(&key,&opening_art_key));if(selected || evict)e->lru=++art_cache.clock;
    if(e->pixels)art_memory_hits++;
    uint32_t now=plat_now_ms();
    if(e->resource_retry){if(now-e->attempted<1000u)return false;e->resource_retry=false;}
    bool disk=art_persistent_enabled && !strncmp(key.host,"uuid:",5) && !e->pixels && !e->disk_checked;
    bool network=art_host_online && ui_cover_retry(&art_cache,&key,now);
    if(!disk && (!network || !ui_cover_due(e,now)))return false;
    memset(&art_job,0,sizeof(art_job));art_job.key=key;snprintf(art_job.host_identity,sizeof(art_job.host_identity),"%s",host_key());art_job.slot=slot;art_job.context=art_context;
    art_job.protocol_app=id;art_job.priority=selected;
    art_job.host=server;art_job.host.cancel=&art_io_cancel;art_job.host.rtsp_session_url=NULL;art_job.host.info.rtspSessionUrl=NULL;
    art_job.disk=disk;
    art_job.network=network;art_job.stale=e->pixels!=NULL;
    art_job.persist=art_persistent_enabled && !strncmp(key.host,"uuid:",5);e->disk_checked=true;
    e->inflight=true;plat_atomic_store(&art_io_cancel,0);
    plat_atomic_store(&art_serial,(int)((unsigned)plat_atomic_load(&art_serial)+1));
    plat_atomic_store(&art_request,slot);return true;
}
static void art_update(const int *map,int count,int selected,int columns)
{
    art_drain();
    for(int i=0;i<UI_COVER_LIMIT;i++){art_cache.items[i].visible=false;art_cache.items[i].pinned=opening_art_pin && ui_cover_same(&art_cache.items[i].key,&opening_art_key);}
    if(count<=0 || selected<0 || selected>=count)return;
    struct ui_cover_key key;art_key(&key,apps[map[selected]].id);int pinned=ui_cover_find(&art_cache,&key);
    if(pinned>=0)art_cache.items[pinned].pinned=true;
    int first=0,end=count;if(columns>0)ui_library_art_window(count,selected,&first,&end);
    if(end-first>UI_COVER_LIMIT-2)end=first+UI_COVER_LIMIT-2;
    int n=end-first;
    for(int i=first;i<end;i++){art_key(&key,apps[map[i]].id);int slot=ui_cover_find(&art_cache,&key);if(slot>=0){art_cache.items[slot].lru=++art_cache.clock;art_cache.items[slot].visible=true;art_cache.items[slot].pinned=true;}}
    if(art_request_app(apps[map[selected]].id,true,true))return;
    for(int i=first;i<first+n;i++)if(i!=selected && art_request_app(apps[map[i]].id,false,true))return;
    /* Neighbor work only occupies free capacity; it never evicts useful images. */
    int start=first>0?first-1:0,near_end=end+2;if(near_end>count)near_end=count;
    for(int i=start;i<near_end;i++)if((i<first || i>=end) && art_request_app(apps[map[i]].id,false,false))return;
}
static void remember_played_art(int id)
{
    opening_art_pin=false;art_pause(false);art_drain();
    for(int i=0;i<HOME_ART_LIMIT;i++)home_art.entries[i].pinned=false;
#ifndef _XBOX
    art_loader_start();
#endif
    struct ui_cover_key key;art_key(&key,id);int slot=ui_cover_find(&art_cache,&key);
    if(slot>=0 && art_cache.items[slot].pixels)home_art_remember(&home_art,home_key(),id,art_cache.items[slot].pixels,key.w,key.h,art_cache.items[slot].generation);
}
struct artwork_metadata_job {struct gs_server host;struct gs_app apps[MAX_APPS];int count;};
static void *applist_task(void *arg)
{
    struct artwork_metadata_job *job=(struct artwork_metadata_job*)arg;
    uint32_t begun=plat_now_ms();plat_log("[NET] app list start\n");
    task_state(HOST_FETCHING_APPS);job->host.cancel=&task_cancel;
    job->count=gs_applist(&job->host,job->apps,MAX_APPS);
    if(job->count<0 && (gs_error_kind()==GS_ERROR_UNREACHABLE || gs_error_kind()==GS_ERROR_TIMEOUT)) {
        /* Only this read-only operation is retried. B interrupts the backoff. */
        for(int i=0;i<15 && !plat_atomic_load(&task_cancel);i++)plat_sleep_ms(10);
        if(!plat_atomic_load(&task_cancel))job->count=gs_applist(&job->host,job->apps,MAX_APPS);
    }
    cl_log("[NET] app list done %u ms (apps=%d)\n",plat_now_ms()-begun,job->count);return NULL;
}
/* History persists the optional UUID itself, so retries after storage errors
 * are idempotent even when two host numeric application IDs swap. */
static void reconcile_app_ids(struct gs_app *next,int count)
{
    struct app_identity_map before,after;memset(&before,0,sizeof(before));memset(&after,0,sizeof(after));
    const char *host=host_key();char path[64];app_identity_path(path,host);
    errno=0;char *old=storage_read(path,NULL);int read_error=errno;
    bool writable=old?app_identity_decode(&before,host,old):read_error==ENOENT;
    free(old);if(!writable)memset(&before,0,sizeof(before));
    for(int i=0;i<count && after.count<APP_IDENTITY_MAX;i++)if(next[i].uuid[0]) {
        struct app_identity_entry *e=after.items+after.count++;e->id=next[i].id;strcpy(e->uuid,next[i].uuid);
    }
    if(!after.count)return;
    bool changed=false;
    for(int i=0;i<session_history.count;i++)if(!strcmp(session_history.records[i].host,host)) {
        struct session_record *r=session_history.records+i;
        if(!writable && !r->app_uuid[0])continue;
        if(!r->app_uuid[0])for(int j=0;j<before.count;j++)if(before.items[j].id==r->app_id){strcpy(r->app_uuid,before.items[j].uuid);changed=true;break;}
        for(int j=0;j<count;j++)if(next[j].uuid[0] && (r->app_uuid[0]?wake_identity(r->app_uuid,next[j].uuid):r->app_id==next[j].id)) {
            if(!r->app_uuid[0]){strcpy(r->app_uuid,next[j].uuid);changed=true;}
            if(r->app_id!=next[j].id){r->app_id=next[j].id;changed=true;}break;
        }
    }
    bool saved=true;
    if(changed){char text[SESSION_HISTORY_BYTES];size_t n=history_encode(&session_history,text,sizeof(text));saved=n && storage_write("sessions.tsv",text,n);}
    if(saved && writable){char text[APP_IDENTITY_BYTES];size_t n=app_identity_encode(&after,host,text,sizeof(text));if(n)storage_write(path,text,n);}
}
static void artwork_refresh_apps(const char *title,int *count)
{
    struct artwork_metadata_job job;memset(&job,0,sizeof(job));job.host=server;job.count=-1;
    char key[96];snprintf(key,sizeof(key),"%s",host_key());unsigned context=art_context;
    run_busy(title,NULL,applist_task,&job);*count=-1;
    if(task_was_cancelled || task_timed_out || context!=art_context || strcmp(key,host_key()))return;
    if(job.count<0){app_cache.valid=false;return;}
    /* Only the menu publishes metadata/views. Same-host refresh retains artwork,
     * cooldowns and outstanding immutable requests; only host changes cancel them. */
    reconcile_app_ids(job.apps,job.count);
    server.metadata.caps.stable_app_uuid=job.host.metadata.caps.stable_app_uuid;
    memcpy(apps,job.apps,(size_t)job.count*sizeof(apps[0]));app_count=job.count;
#ifdef _XBOX
    if(!app_catalog_save(key,apps,app_count))plat_log("[Artwork] app catalog unavailable; library still works online\n");
#endif
    art_sync_views();art_version++;app_list_cache_store(&app_cache,key,plat_now_ms());*count=job.count;
}
#ifdef _XBOX
struct aurora_profile_option { char token[80],label[64]; };
static int aurora_profile_options(struct aurora_profile_option out[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX])
{
    int n=0,visible[CONFIG_PROFILE_COUNT],factories=config_visible_factory_profiles(visible,CONFIG_PROFILE_COUNT);
    memset(out,0,sizeof(*out)*(CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX));
    snprintf(out[n++].label,64,"Use game/current profile");
    for(int i=0;i<factories;i++) {
        int id=visible[i];
        snprintf(out[n].token,80,"factory:%d",id);
        snprintf(out[n++].label,64,"%s",config_preset_name(id));
    }
    struct user_profiles p;memset(&p,0,sizeof(p));
    if(config_profiles_load(&p))for(int i=0;i<p.count;i++) {
        snprintf(out[n].token,80,"user:%s",p.items[i].name);
        snprintf(out[n++].label,64,"%s",p.items[i].name);
    }
    return n;
}
static const char *aurora_profile_label(const char *token)
{
    static char label[64];
    struct aurora_profile_option options[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
    int n=aurora_profile_options(options);
    for(int i=0;i<n;i++)if(!strcmp(options[i].token,token)){
        snprintf(label,sizeof(label),"%s",options[i].label);return label;
    }
    if(!strncmp(token,"factory:",8)) {
        char *end=NULL;long preset=strtol(token+8,&end,10);
        if(end!=token+8 && !*end && preset>0 && preset<CONFIG_PROFILE_COUNT){
            snprintf(label,sizeof(label),"%s",config_preset_name((int)preset));return label;
        }
    }
    return token[0]?"Missing profile (Smooth fallback)":"Use game/current profile";
}
static void aurora_choose_profile(char token[80])
{
    struct aurora_profile_option options[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
    int n=aurora_profile_options(options),selected=0;
    for(int i=0;i<n;i++)if(!strcmp(options[i].token,token))selected=i;
    for(;;) {
        struct ui_setting rows[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
        int kinds[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
        for(int i=0;i<n;i++){rows[i].label=options[i].label;rows[i].value=!strcmp(options[i].token,token)?"Selected":"Use";rows[i].help="Store only the profile identifier; later edits are used at launch.";}
        for(int i=0;i<n;i++)kinds[i]=UI_OPTION_ACTION;
        ui_draw_settings_options("Shortcut profile",rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+n-1)%n;if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(key&A_FLAG){snprintf(token,80,"%s",options[selected].token);return;}
    }
}
static bool aurora_confirm(const char *title,const char *detail)
{
    struct ui_setting rows[]={{"No","Keep shortcuts",detail},{"Yes","Delete",detail}};
    int sel=0;
    for(;;){ui_draw_settings_page(title,rows,2,sel);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;if(key&UP_FLAG || key&DOWN_FLAG)sel=!sel;
        if(key&A_FLAG)return sel==1;}
}
static void artwork_cache_menu(void)
{
    stop_art_loader(&art_worker);cover_disk_init(&art_disk,storage_dir());
    int selected=0;
    for(;;) {
        char size[24],usage[48],stats[128];
        snprintf(size,sizeof(size),"%d MB",cfg.artwork_cache_mb);
        snprintf(usage,sizeof(usage),"%u KB / %d MB",(unsigned)(art_disk.bytes/1024),cfg.artwork_cache_mb);
        snprintf(stats,sizeof(stats),"RAM %u  Disk %u  Net %u  Fail %u  Stale %u",
            (unsigned)art_memory_hits,(unsigned)art_disk_hits,(unsigned)art_downloads,
            (unsigned)art_failures,(unsigned)art_stale_used);
        struct ui_setting rows[]={
            {"Persistent Artwork Cache",cfg.artwork_cache_enabled?"On":"Off","Keep validated Sunshine thumbnails on disk between launches."},
            {"Cache Size",size,"Disk limit; memory stays limited to visible and recent covers."},
            {"Refresh Artwork","Refresh","Recheck visible artwork in the background when the library opens."},
            {"Clear Artwork Cache","Confirm","Delete only moonlight/cache/artwork files. Pairing, profiles and shortcuts stay."},
            {"Cache Usage",usage,"Validated thumbnail cache on this storage device."},
            {"Diagnostics",stats,"Memory hits, disk hits, downloads, failures and stale artwork used."}};
        const int kinds[]={UI_OPTION_TOGGLE,UI_OPTION_CYCLE,UI_OPTION_ACTION,UI_OPTION_ACTION,UI_OPTION_INFO,UI_OPTION_INFO};
        ui_draw_settings_options("Artwork Cache",rows,kinds,6,selected);ui_present();int key=wait_button();
        if(key&B_FLAG){art_pause(false);art_loader_start();return;}
        if(key&UP_FLAG)selected=(selected+5)%6;if(key&DOWN_FLAG)selected=(selected+1)%6;
        if(!(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG)))continue;
        if(selected<=1){struct config next=cfg;
            if(selected==0)next.artwork_cache_enabled=!next.artwork_cache_enabled;
            else next.artwork_cache_mb=next.artwork_cache_mb==32?64:next.artwork_cache_mb==64?128:32;
            if(!config_save(&next)){message(ICON_ERROR,"Artwork settings not saved","Check MoonX360 storage permissions.");continue;}
            stop_art_loader(&art_worker);cfg=next;art_persistent_enabled=cfg.artwork_cache_enabled;art_budget_mb=cfg.artwork_cache_mb;
            if(art_persistent_enabled && !cover_disk_trim(&art_disk,storage_dir(),(size_t)art_budget_mb*1024u*1024u))
                plat_log("[Artwork] cache trim unavailable\n");
            for(int i=0;i<UI_COVER_LIMIT;i++)art_cache.items[i].disk_checked=false;
        } else if(selected==2){
            for(int i=0;i<UI_COVER_LIMIT;i++)if(art_cache.items[i].used)art_cache.items[i].refresh=true;
            message(ICON_INFO,"Artwork refresh queued","Visible covers will refresh when the library opens.");
        } else if(selected==3){
            struct ui_setting confirm[]={{"Cancel","Keep artwork","No files are removed."},
                {"Clear","Delete artwork cache","Only moonlight/cache/artwork is cleared."}};
            int choice=0;for(;;){ui_draw_settings_page("Clear Artwork Cache?",confirm,2,choice);ui_present();int answer=wait_button();
                if(answer&B_FLAG)break;if(answer&(UP_FLAG|DOWN_FLAG))choice=!choice;
                if(answer&A_FLAG){if(choice){stop_art_loader(&art_worker);
                    bool ok=cover_disk_clear(&art_disk,storage_dir());
                    ui_cover_dispose(&art_cache);art_sync_views();
                    message(ok?ICON_CHECK:ICON_ERROR,"Artwork cache",ok?"Cached artwork cleared.":"Some artwork files could not be removed.");}
                    break;}}
        }
    }
}
#ifdef _XBOX
static bool fe_bridge_edit_name(const char *title,const char *subtitle,char *buf,int cap)
{
    /* FATX names are ASCII: start on QWERTY even with a Russian interface. */
    return run_smart_keyboard_ex(SK_MODE_TEXT,buf,cap,title,subtitle,true);
}
static void fe_bridge_save_settings(const struct fe_settings *s)
{
    cfg.explorer=*s;
    config_save(&cfg);
}
static int fe_bridge_poll_raw_buttons(void)
{
    struct pad pads[MAX_PADS];
    int mask=input_poll(pads),now=0;
    for(int i=0;i<MAX_PADS;i++)if(mask&(1<<i))now|=pads[i].buttons;
    return now;
}
static int fe_bridge_wait_button(void)
{
    static uint32_t lt_last,rt_last;
    for(;;) {
        int b=input_menu_pressed();
        if(b)return b;
        struct pad pads[MAX_PADS];
        int mask=input_poll(pads);
        bool lt=false,rt=false;
        for(int i=0;i<MAX_PADS;i++)if(mask&(1<<i)) {
            if(pads[i].lt>=140)lt=true;
            if(pads[i].rt>=140)rt=true;
        }
        uint32_t now=plat_now_ms();
        int trig=0;
        if(!lt)lt_last=0;
        else if(!lt_last || (uint32_t)(now-lt_last)>=180u){trig|=FE_KEY_LT;lt_last=now?now:1;}
        if(!rt)rt_last=0;
        else if(!rt_last || (uint32_t)(now-rt_last)>=180u){trig|=FE_KEY_RT;rt_last=now?now:1;}
        if(trig)return trig;
#ifdef _XBOX
        if(ui_focus_tick(now) || gfx_ui_present_pending())ui_present();
#endif
        plat_sleep_ms(10);
    }
}
static const struct fe_ui_ops *fe_bridge_ops(void)
{
    static const struct fe_ui_ops ops={
        fe_bridge_wait_button,plat_now_ms,plat_sleep_ms,ui_present,message,confirm_action,
        fe_bridge_edit_name,fe_bridge_save_settings,fe_bridge_poll_raw_buttons,
        aurora_shortcut_valid_xex,aurora_shortcut_is_current_xex,aurora_shortcut_valid_aurora
    };
    return &ops;
}
static bool file_explorer_browse_path(const char *title,char out[160],int mode)
{
    int fe_mode=FE_MODE_PICK_FOLDER;
    if(mode==AURORA_BROWSER_XEX)fe_mode=FE_MODE_PICK_XEX;
    else if(mode==AURORA_BROWSER_AURORA_XEX)fe_mode=FE_MODE_PICK_AURORA_XEX;
    else if(mode==AURORA_BROWSER_IMAGE)fe_mode=FE_MODE_PICK_IMAGE;
    return fe_app_run(fe_bridge_ops(),&cfg.explorer,title,out,160,fe_mode);
}
static void file_explorer_hub_menu(void)
{
    int selected=0;
    int location=ui_location_enter("File Explorer");
    for(;;) {
        struct ui_setting rows[]={
            {"Open File Explorer","Open","Browse console drives, preview files and manage folders."},
            {"File Explorer Settings","Open","Configure default view, sorting, extensions, hidden files, preview pane and safety prompts."}
        };
        int kinds[]={UI_OPTION_OPEN,UI_OPTION_OPEN};
        ui_draw_settings_options("File Explorer",rows,kinds,2,selected);
        ui_present();
        int key=wait_button();
        if(key&B_FLAG)break;
        if(key&(UP_FLAG|DOWN_FLAG))selected=!selected;
        if(key&A_FLAG) {
            if(selected==0){char dummy[160]="";fe_app_run(fe_bridge_ops(),&cfg.explorer,"File Explorer",dummy,sizeof(dummy),FE_MODE_MANAGER);}
            else fe_app_settings_menu(fe_bridge_ops(),&cfg.explorer);
        }
    }
    ui_location_restore(location);
}
#endif
static bool aurora_browse_path(const char *title,char out[160],int mode)
{
#ifdef _XBOX
    return file_explorer_browse_path(title,out,mode);
#endif
    char folder[160]="";
    if(out[0]) {
        char initial[160];
        if(aurora_path_normalize(initial,sizeof(initial),out,mode==AURORA_BROWSER_XEX)) {
            if(mode==AURORA_BROWSER_XEX)aurora_path_parent(initial);
            if(aurora_shortcut_folder_ready(initial))snprintf(folder,sizeof(folder),"%s",initial);
        }
    }
    int selected=0;
    for(;;) {
        struct aurora_browser_entry entries[AURORA_BROWSER_MAX];
        int count=folder[0]?aurora_browser_list(folder,mode,entries,AURORA_BROWSER_MAX):
                            aurora_browser_roots(entries,AURORA_BROWSER_MAX);
        if(count<0) {
            message(ICON_ERROR,"Folder unavailable",count==-2?"Too many items in this folder. Use manual path entry.":"This device or folder is no longer accessible.");
            folder[0]=0;selected=0;continue;
        }
        int actions=folder[0] && mode==AURORA_BROWSER_FOLDER?2:0;
        int n=count+actions;
        if(!n){
            if(!folder[0]){message(ICON_ERROR,"No storage devices","No accessible file mounts were found.");return false;}
            struct ui_setting empty[]={{"Empty folder",folder,"B back | Y roots"}};
            ui_draw_settings_page(title,empty,1,0);ui_present();int key=wait_button();
            if(key&Y_FLAG){folder[0]=0;selected=0;}else if(key&B_FLAG){if(!aurora_path_parent(folder))return false;selected=0;}
            continue;
        }
        if(selected>=n)selected=n-1;
        struct ui_setting rows[AURORA_BROWSER_MAX+2];int kinds[AURORA_BROWSER_MAX+2];
        if(actions){rows[0].label=!strcmp(title,"Select Aurora Folder")?"Select Aurora folder":"Select this folder";
                    rows[0].value=!strcmp(title,"Select Aurora Folder")?(aurora_shortcut_valid_aurora(folder)?"Aurora.xex found":"Aurora.xex missing"):folder;
                    rows[0].help="A select | X select folder | B back | Y roots";kinds[0]=UI_OPTION_ACTION;
                    rows[1].label="Create Folder";rows[1].value="Create";rows[1].help="A enter the new folder name with the Xbox keyboard.";kinds[1]=UI_OPTION_ACTION;}
        for(int i=0;i<count;i++){
            rows[i+actions].label=entries[i].name;rows[i+actions].value=entries[i].folder?"Folder >":mode==AURORA_BROWSER_IMAGE?"Select image":"Select XEX";
            rows[i+actions].help=entries[i].folder?"A open | X select folder | B back | Y roots":mode==AURORA_BROWSER_IMAGE?"A select image | B back | Y roots":"A select XEX | B back | Y roots";
            kinds[i+actions]=entries[i].folder?UI_OPTION_OPEN:UI_OPTION_ACTION;
        }
        ui_draw_settings_options(title,rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&Y_FLAG){folder[0]=0;selected=0;continue;}
        if(key&B_FLAG){if(!folder[0])return false;if(!aurora_path_parent(folder))folder[0]=0;selected=0;continue;}
        if(key&UP_FLAG)selected=(selected+n-1)%n;
        if(key&DOWN_FLAG)selected=(selected+1)%n;
        if((key&X_FLAG) && mode==AURORA_BROWSER_FOLDER && folder[0]){
            if(!aurora_shortcut_folder_ready(folder)){message(ICON_ERROR,"Folder unavailable","The selected folder is no longer accessible.");continue;}
            if(!strcmp(title,"Select Aurora Folder") && !aurora_shortcut_valid_aurora(folder)){
                message(ICON_ERROR,"Aurora.xex missing","Select the folder containing a readable Aurora.xex with an XEX2 header.");continue;}
            snprintf(out,160,"%s",folder);return true;
        }
        if(!(key&A_FLAG))continue;
        if(actions && selected==0){
            if(!aurora_shortcut_folder_ready(folder)){message(ICON_ERROR,"Folder unavailable","The selected folder is no longer accessible.");continue;}
            if(!strcmp(title,"Select Aurora Folder") && !aurora_shortcut_valid_aurora(folder)){
                message(ICON_ERROR,"Aurora.xex missing","Select the folder containing a readable Aurora.xex with an XEX2 header.");continue;}
            snprintf(out,160,"%s",folder);return true;
        }
        if(actions && selected==1){
            char name[64]="",created[160];int rc=aurora_browser_edit_name(name,sizeof(name));
            if(rc>0){if(aurora_browser_create_folder(folder,name,created,sizeof(created))){snprintf(folder,sizeof(folder),"%s",created);selected=0;}
                else message(ICON_ERROR,"Folder not created","Check the name, path length and device availability.");}
            else if(rc<0)message(ICON_ERROR,"Keyboard unavailable","Could not enter a folder name.");
            continue;
        }
        int index=selected-actions;char candidate[160];
        if(index<0 || index>=count)continue;
        if(!folder[0])snprintf(candidate,sizeof(candidate),"%s:\\",entries[index].name);
        else if(!aurora_path_join(candidate,sizeof(candidate),folder,entries[index].name)){
            message(ICON_ERROR,"Path too long","This path exceeds the shortcut path limit.");continue;
        }
        if(entries[index].folder){
            if(!aurora_shortcut_folder_ready(candidate)){message(ICON_ERROR,"Folder unavailable","The device or folder is no longer accessible.");continue;}
            snprintf(folder,sizeof(folder),"%s",candidate);selected=0;continue;
        }
        if(mode==AURORA_BROWSER_IMAGE){snprintf(out,160,"%s",candidate);return true;}
        if(mode==AURORA_BROWSER_AURORA_XEX){
            if(_stricmp(entries[index].name,"Aurora.xex") || !aurora_shortcut_valid_aurora(folder)){
                message(ICON_ERROR,"Invalid Aurora XEX","Select Aurora.xex with a readable XEX2 header.");continue;}
            snprintf(out,160,"%s",folder);return true;
        }
        if(!aurora_path_xex_name(entries[index].name) || !moonx_launch_path(candidate,sizeof(candidate))){
            message(ICON_ERROR,"Select default.xex","The MoonX360 main XEX must be named default.xex.");continue;
        }
        if(!aurora_shortcut_valid_xex(candidate)){
            message(ICON_ERROR,"Invalid Xbox 360 XEX","Selected file could not be opened or has no XEX2 header.");continue;
        }
        if(!aurora_shortcut_is_current_xex(candidate)){
            message(ICON_ERROR,"Different XEX selected","Select the default.xex of this running MoonX360 installation.");continue;
        }
        snprintf(out,160,"%s",candidate);return true;
    }
}
static void choose_wallpaper(void)
{
    char path[160]="";
    if(!aurora_browse_path("Choose wallpaper",path,AURORA_BROWSER_IMAGE))return;
    size_t bytes=0;unsigned char *encoded=wallpaper_read_file(path,&bytes);
    int width=0,height=0;uint32_t *pixels=wallpaper_decode(encoded,bytes,&width,&height);
    if(!pixels){free(encoded);message(ICON_ERROR,"Wallpaper not loaded","Select a valid PNG or JPEG up to 2048 x 2048 and 8 MiB.");return;}
    /* Commit verified encoded bytes before replacing the visible wallpaper. */
    if(!storage_write("home-wallpaper.png",encoded,bytes)) {
        free(pixels);free(encoded);message(ICON_ERROR,"Wallpaper not saved","Previous wallpaper preserved. Check storage availability.");return;
    }
    wallpaper_load_discard();
    ui_home_set_user_wallpaper(pixels,width,height);free(pixels);free(encoded);
    cfg.ui_background=3;
    if(!config_save(&cfg))message(ICON_ERROR,"Settings not saved","Wallpaper saved; the background selection could not be saved.");
}
static void aurora_main_path_selected(const char *found)
{
    struct config defaults;config_defaults(&defaults);
    if(!strcmp(cfg.aurora_shortcuts_folder,defaults.aurora_shortcuts_folder)){
        char parent[160],sibling[160];snprintf(parent,sizeof(parent),"%s",found);
        if(aurora_path_parent(parent) && aurora_path_join(sibling,sizeof(sibling),parent,"Shortcuts"))
            snprintf(cfg.aurora_shortcuts_folder,sizeof(cfg.aurora_shortcuts_folder),"%s",sibling);
    }
    snprintf(cfg.aurora_main_xex,sizeof(cfg.aurora_main_xex),"%s",found);
    config_save(&cfg);
}
static bool aurora_detect_main(bool prompt)
{
    char found[160];
    if(aurora_shortcut_autodetect_main(found,sizeof(found),cfg.aurora_main_xex,cfg.aurora_shortcuts_folder)){
        char line[220];snprintf(line,sizeof(line),"[Aurora] Main XEX resolved: %s\n",found);plat_log(line);
        if(strcmp(found,cfg.aurora_main_xex))aurora_main_path_selected(found);
        return true;
    }
    {char line[220];snprintf(line,sizeof(line),"[Aurora] Main XEX auto-detect failed; saved=%s\n",cfg.aurora_main_xex);plat_log(line);}
    if(!prompt)return false;
    struct ui_setting rows[]={{"Select default.xex","Browse","Installation path could not be detected. A browse | B cancel"}};
    ui_draw_settings_page("MoonX360 path not detected",rows,1,0);ui_present();
    for(;;){int key=wait_button();if(key&B_FLAG)return false;
        if(key&A_FLAG){char path[160];snprintf(path,sizeof(path),"%s",cfg.aurora_main_xex);
            if(!aurora_browse_path("Select MoonX360 XEX",path,AURORA_BROWSER_XEX))return false;
            aurora_main_path_selected(path);return true;}}
}
static bool aurora_require_main(void)
{
    if(aurora_shortcut_valid_xex(cfg.aurora_main_xex) && aurora_shortcut_is_current_xex(cfg.aurora_main_xex))return true;
    if(aurora_detect_main(false))return true;
    char detail[320];snprintf(detail,sizeof(detail),"MoonX360 XEX %s:\n%s\nA - Select XEX     B - Cancel",
        aurora_shortcut_valid_xex(cfg.aurora_main_xex)?"does not match this installation":"not found or invalid",cfg.aurora_main_xex);
    struct ui_setting rows[]={{"Select XEX","Browse",detail},{"Cancel","Back",detail}};int selected=0;
    for(;;){ui_draw_settings_page("Shortcut not created",rows,2,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;if(key&(UP_FLAG|DOWN_FLAG))selected=!selected;
        if(key&A_FLAG){if(selected)return false;
            char path[160];snprintf(path,sizeof(path),"%s",cfg.aurora_main_xex);
            if(aurora_browse_path("Select MoonX360 XEX",path,AURORA_BROWSER_XEX)){aurora_main_path_selected(path);return true;}
            return false;}}
}
static void aurora_path_menu(int which)
{
    char *path=which==0?cfg.aurora_main_xex:which==1?cfg.aurora_shortcuts_folder:cfg.aurora_path;
    const char *title=which==0?"MoonX360 XEX Path":which==1?"Shortcuts Folder":"Aurora Path";
    int selected=0;
    for(;;){
        struct ui_setting rows[5];int count=0;
        rows[count].label="Browse";rows[count].value=path;rows[count++].help="Navigate with the controller. X selects the current folder.";
        if(which!=1){rows[count].label=which==0?"Auto-detect MoonX360 Path":"Auto-detect Aurora";
            rows[count].value="Detect";rows[count++].help="Known paths, then a bounded search. B cancels.";}
        if(which==2){rows[count].label="Select Aurora.xex";rows[count].value="Browse";
            rows[count++].help="Find Aurora.xex; its parent folder is saved.";}
        rows[count].label="Edit manually";rows[count].value="Keyboard";rows[count++].help="Advanced fallback for a drive path.";
        rows[count].label="Reset to default";rows[count].value="Reset";rows[count++].help="Restore the original configured path.";
        ui_draw_settings_page(title,rows,count,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)selected=(selected+count-1)%count;if(key&DOWN_FLAG)selected=(selected+1)%count;
        if(!(key&A_FLAG))continue;
        if(selected==0){if(which==0){char choice[160];snprintf(choice,sizeof(choice),"%s",path);
                if(aurora_browse_path("Select MoonX360 XEX",choice,AURORA_BROWSER_XEX))aurora_main_path_selected(choice);}
            else if(aurora_browse_path(which==1?"Select Shortcuts Folder":"Select Aurora Folder",path,AURORA_BROWSER_FOLDER))config_save(&cfg);}
        else if(selected==1 && which!=1){
            if(which==0){if(!aurora_detect_main(false))message(ICON_INFO,"Path not detected","Browse to this installation's default.xex.");}
            else {char found[160];snprintf(found,sizeof(found),"%s",path);
                int detected=aurora_shortcut_detect_aurora(found,sizeof(found));
                if(detected<0)message(ICON_INFO,"Aurora search cancelled","No path was changed.");
                else if(!detected)message(ICON_INFO,"Aurora not detected","No valid Aurora.xex found within the bounded search. Browse to its folder.");
                else {snprintf(path,160,"%s",found);config_save(&cfg);message(ICON_INFO,"Aurora candidate found",found);}}
        }else if(which==2 && selected==2){
            char found[160];snprintf(found,sizeof(found),"%s",path);
            if(aurora_browse_path("Select Aurora.xex",found,AURORA_BROWSER_AURORA_XEX)){
                snprintf(path,160,"%s",found);config_save(&cfg);}
        }else if(selected==count-2){
            char edit[160],normalized[160];snprintf(edit,sizeof(edit),"%s",path);
            int rc=aurora_shortcut_edit_path(edit,sizeof(edit),title);
            if(rc>0){if(!aurora_path_normalize(normalized,sizeof(normalized),edit,which==0) ||
                         (which==0 && (!aurora_shortcut_valid_xex(normalized) || !aurora_shortcut_is_current_xex(normalized))) ||
                         (which==1 && !aurora_shortcut_folder_ready(normalized)) ||
                         (which==2 && !aurora_shortcut_valid_aurora(normalized)))
                    message(ICON_ERROR,"Invalid path","Check the drive, folder and XEX. The XEX must match this MoonX360 installation.");
                else {snprintf(path,160,"%s",normalized);config_save(&cfg);}}
        }else{
            struct config defaults;config_defaults(&defaults);
            snprintf(path,160,"%s",which==0?defaults.aurora_main_xex:which==1?defaults.aurora_shortcuts_folder:defaults.aurora_path);
            config_save(&cfg);
        }
    }
}
static void aurora_game_menu(int id,const char *name,const char *chosen_host)
{
    if(!cfg.aurora_enabled){message(ICON_INFO,"Aurora Integration is off","Enable it under Settings > Advanced > Aurora Integration.");return;}
    const char *host=chosen_host?chosen_host:host_saved_identity();
    if(!host[0]){message(ICON_ERROR,"Saved PC required","Connect to a PC with a persistent host ID first.");return;}
    char token[80];int existing=aurora_shortcut_find(host,id);
    snprintf(token,sizeof(token),"%s",existing>=0?aurora_shortcut_at(existing)->link.profile_id:cfg.aurora_default_profile);
    int selected=0;
    for(;;) {
        existing=aurora_shortcut_find(host,id);
        struct moonx_aurora_metadata metadata;memset(&metadata,0,sizeof(metadata));
        if(existing>=0)aurora_shortcut_metadata(existing,&metadata);
        char metadata_id[16];if(metadata.metadata_title_id)snprintf(metadata_id,sizeof(metadata_id),"%08X",metadata.metadata_title_id);
        else snprintf(metadata_id,sizeof(metadata_id),"None");
        struct ui_setting rows[]={
            {"Profile",aurora_profile_label(token),"A selects a factory or saved profile."},
            {existing>=0?"Recreate Shortcut":"Create Shortcut",existing>=0?"Recreate":"Create","Writes the shortcut for this host and App ID."},
            {"Delete Shortcut",existing>=0?"Delete":"Unavailable","Only MoonX360 indexed files may be removed."},
            {"Xbox 360 Metadata",metadata_id,"Optional manual Title ID for metadata only. The shortcut XEX remains 4D583353."},
            {"Refresh Aurora Metadata",existing>=0?"Refresh":"Unavailable","Update display metadata without recreating Direct Launch."},
            {"Aurora Display Title",existing>=0?metadata.display_title:"Unavailable","Edit the Aurora name without changing the launch link."},
            {"Aurora Description",existing>=0?metadata.description:"Unavailable","A real description is preserved by the Aurora sync script."}};
        ui_draw_settings_page("Aurora Shortcut",rows,7,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+6)%7;if(key&DOWN_FLAG)selected=(selected+1)%7;
        if(!(key&A_FLAG))continue;
        if(selected==0){aurora_choose_profile(token);continue;}
        char result[200];
        if(selected==1) {
            if(!aurora_require_main())continue;
            if(existing>=0) {
                if(!aurora_require_main())continue;
                bool ok=aurora_shortcut_recreate(existing,&cfg,token,result,sizeof(result));
                message(ok?ICON_CHECK:ICON_ERROR,ok?"Shortcut recreated":"Shortcut not recreated",result);
                continue;
            }
            bool ok=aurora_shortcut_create(&cfg,host,id,name,token,result,sizeof(result));
            message(ok?ICON_CHECK:ICON_ERROR,ok?"Aurora shortcut created":"Shortcut not created",result);
        } else if(selected==2 && existing>=0 && aurora_confirm("Delete this Aurora shortcut?","Other files in its folder are preserved.")) {
            bool ok=aurora_shortcut_delete(existing,result,sizeof(result));
            message(ok?ICON_CHECK:ICON_ERROR,ok?"Shortcut deleted":"Shortcut not deleted",result);
        } else if(selected==3 && existing>=0) {
            char input[9]="";if(metadata.metadata_title_id)snprintf(input,sizeof(input),"%08X",metadata.metadata_title_id);
            int edited=aurora_shortcut_edit_metadata_id(input);
            if(edited>0) {
                uint32_t title_id=0;bool valid=!input[0] || strlen(input)==8;
                for(int i=0;valid && input[i];i++)if(!isxdigit((unsigned char)input[i]))valid=false;
                if(valid && input[0])title_id=(uint32_t)strtoul(input,NULL,16);
                if(!valid || (input[0] && !title_id))message(ICON_ERROR,"Invalid Title ID","Enter exactly 8 hex digits or leave empty for None.");
                else {bool ok=aurora_shortcut_refresh_metadata(existing,title_id,result,sizeof(result));message(ok?ICON_CHECK:ICON_ERROR,"Aurora metadata",result);}
            }
        } else if(selected==4 && existing>=0) {
            bool ok=aurora_shortcut_refresh_metadata(existing,metadata.metadata_title_id,result,sizeof(result));
            message(ok?ICON_CHECK:ICON_ERROR,"Aurora metadata",result);
        } else if((selected==5 || selected==6) && existing>=0) {
            char title[128],description[256];snprintf(title,sizeof(title),"%s",metadata.display_title);
            snprintf(description,sizeof(description),"%s",metadata.description);
            char *value=selected==5?title:description;size_t capacity=selected==5?sizeof(title):sizeof(description);
            if(aurora_shortcut_edit_metadata_text(value,capacity,selected==6)>0) {
                bool ok=aurora_shortcut_update_metadata(existing,title,description,metadata.metadata_title_id,result,sizeof(result));
                message(ok?ICON_CHECK:ICON_ERROR,"Aurora metadata",result);
            }
        }
    }
}
static void aurora_create_all(void)
{
    if(!cfg.aurora_enabled){message(ICON_INFO,"Aurora Integration is off","Enable it first.");return;}
    if(!aurora_require_main())return;
    if(!host_saved_identity()[0]){message(ICON_ERROR,"Saved PC required","Connect to a PC with a persistent host ID first.");return;}
    refresh_server();if(!server_ok || !server.paired){message(ICON_ERROR,"PC unavailable",server_error[0]?server_error:"Pair this PC first.");return;}
    struct artwork_metadata_job job;memset(&job,0,sizeof(job));job.host=server;job.count=-1;
    run_busy("Reading Sunshine apps",NULL,applist_task,&job);
    if(job.count<0 || task_was_cancelled){message(ICON_ERROR,"App list unavailable","Could not read apps from this PC.");return;}
    int made=0,skipped=0;char error[200];const char *host=host_saved_identity();
    for(int i=0;i<job.count;i++) {
        if(aurora_shortcut_find(host,job.apps[i].id)>=0){skipped++;continue;}
        if(aurora_shortcut_create(&cfg,host,job.apps[i].id,job.apps[i].name,cfg.aurora_default_profile,error,sizeof(error)))made++;
        else skipped++;
    }
    char result[200];snprintf(result,sizeof(result),"Created: %d. Skipped: %d. Rescan the Shortcuts folder in Aurora.",made,skipped);
    message(ICON_INFO,"Create All complete",result);
}
static void aurora_manage_shortcuts(void)
{
    int selected=0;
    for(;;) {
        int count=aurora_shortcut_count();
        struct ui_setting rows[AURORA_SHORTCUT_MAX+3];
        int kinds[AURORA_SHORTCUT_MAX+3];
        for(int i=0;i<count;i++) {
            const struct aurora_shortcut_info *r=aurora_shortcut_at(i);
            rows[i].label=r->link.title;rows[i].value=aurora_shortcut_exists(i)?"A Details | X Delete | Y Recreate":"Missing files";
            rows[i].help="Only indexed MoonX360 shortcuts are shown.";
            kinds[i]=UI_OPTION_OPEN;
        }
        rows[count].label="Create All";rows[count].value="Create";rows[count].help="Read the selected host's Sunshine app list.";
        rows[count+1].label="Delete All";rows[count+1].value="Confirm";rows[count+1].help="Remove only indexed MoonX360 shortcut files.";
        rows[count+2].label="Clean Missing Shortcuts";rows[count+2].value="Clean index";rows[count+2].help="Remove entries whose link and XEX are both missing. Aurora database is untouched.";
        kinds[count]=kinds[count+1]=kinds[count+2]=UI_OPTION_ACTION;
        int n=count+3;if(selected>=n)selected=n-1;
        ui_draw_settings_options("Aurora Shortcuts",rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+n-1)%n;if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(selected<count && (key&(A_FLAG|X_FLAG|Y_FLAG))) {
            const struct aurora_shortcut_info *r=aurora_shortcut_at(selected);
            char name[128],host[80],profile[80],result[200];int app=r->link.app_id;
            snprintf(name,sizeof(name),"%s",r->link.title);snprintf(host,sizeof(host),"%s",r->link.host_id);
            snprintf(profile,sizeof(profile),"%s",r->link.profile_id);
            if(key&A_FLAG){aurora_game_menu(app,name,host);continue;}
            if((key&X_FLAG) && aurora_confirm("Delete this Aurora shortcut?","Only its indexed files will be removed.")) {
                bool ok=aurora_shortcut_delete(selected,result,sizeof(result));message(ok?ICON_CHECK:ICON_ERROR,"Aurora shortcut",result);
            }
            if(key&Y_FLAG) {
                if(!aurora_require_main())continue;
                bool ok=aurora_shortcut_recreate(selected,&cfg,profile,result,sizeof(result));
                message(ok?ICON_CHECK:ICON_ERROR,"Recreate shortcut",result);
            }
            continue;
        }
        if(!(key&A_FLAG))continue;
        if(selected==count)aurora_create_all();
        else if(selected==count+1 && count && aurora_confirm("Delete all MoonX360 Aurora shortcuts?","Only shortcuts created by MoonX360 are removed.")) {
            int removed=0,failed=0;char result[200];
            for(int i=aurora_shortcut_count()-1;i>=0;i--)if(aurora_shortcut_delete(i,result,sizeof(result)))removed++;else failed++;
            snprintf(result,sizeof(result),"Removed: %d. Failed: %d. Aurora may cache removed entries; run Database Cleaner or rescan.",removed,failed);
            message(ICON_INFO,"Delete All complete",result);
        } else if(selected==count+2) {
            int removed=aurora_shortcut_clean_missing();char result[120];
            snprintf(result,sizeof(result),removed<0?"Index is read-only or could not be saved.":"Removed %d missing index entries. Aurora database was not changed.",removed);
            message(removed<0?ICON_ERROR:ICON_INFO,"Clean Missing Shortcuts",result);
        }
    }
}
static void aurora_integration_menu(void)
{
    int selected=0;
    for(;;) {
        char location[160],status[80];
        snprintf(location,sizeof(location),"%s",cfg.aurora_path);
        if(!location[0])snprintf(location,sizeof(location),"Not configured");
        int missing=0;for(int i=0;i<aurora_shortcut_count();i++)if(!aurora_shortcut_exists(i))missing++;
        snprintf(status,sizeof(status),"Generated: %d | Missing: %d",aurora_shortcut_count()-missing,missing);
        const char *main_status=aurora_shortcut_valid_xex(cfg.aurora_main_xex)?"Found":"Missing";
        const char *folder_status=aurora_shortcut_folder_ready(cfg.aurora_shortcuts_folder)?"Ready":"Missing";
        const char *aurora_status=cfg.aurora_path[0] && aurora_shortcut_valid_aurora(cfg.aurora_path)?"Detected candidate":"Not found";
        struct ui_setting rows[]={
            {"Enable Aurora Integration",cfg.aurora_enabled?"On":"Off","Off by default. Enables shortcut creation and direct launch."},
            {"Enable Direct Launch",cfg.aurora_direct_enabled?"On":"Off","On by default when integration is enabled."},
            {"Shortcuts Folder",cfg.aurora_shortcuts_folder,"A browse. Status is shown below."},
            {"MoonX360 XEX Path",cfg.aurora_main_xex,"A browse or auto-detect. Status is shown below."},
            {"Default Shortcut Profile",aurora_profile_label(cfg.aurora_default_profile),"Use game/current, factory or a saved profile."},
            {"Aurora Location",location,"Common locations are detected; edit if installed elsewhere."},
            {"Shortcut Status",status,"Only MoonX360 files are counted; Aurora cache state cannot be verified."},
            {"Manage Shortcuts","Open","A details, X delete, Y recreate."},
            {"Create All Shortcuts","Create","Read apps for the selected PC."},
            {"Clean Missing Shortcuts","Clean index","Never edits Aurora's database."},
            {"Aurora Cache Handling",cfg.aurora_cache_handling?"Manual":"Safe","Both modes leave Aurora's database intact; use its cleaner or rescan."},
            {"MoonX360 XEX Status",main_status,"Found means the file opens with an XEX2 header. Shortcut creation also verifies this installation."},
            {"Shortcuts Folder Status",folder_status,"Missing folders can be created through Browse > Create Folder."},
            {"Aurora Path Status",aurora_status,"A readable Aurora.xex with XEX2 header is required for detection; Direct Launch is independent."},
            {"Refresh All Aurora Metadata","Refresh","Rebuild display metadata sidecars without changing any shortcut XEX or launch link."},
            {"Install Aurora Metadata Sync","Install","Copy the MoonX360 utility to the configured Aurora installation. Run it from Aurora Scripts."}};
        const int n=(int)(sizeof(rows)/sizeof(rows[0]));
        const int kinds[]={UI_OPTION_TOGGLE,UI_OPTION_TOGGLE,UI_OPTION_OPEN,UI_OPTION_OPEN,UI_OPTION_OPEN,
                           UI_OPTION_OPEN,UI_OPTION_INFO,UI_OPTION_OPEN,UI_OPTION_ACTION,UI_OPTION_ACTION,UI_OPTION_CYCLE,
                           UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_ACTION,UI_OPTION_ACTION};
        ui_draw_settings_options("Aurora Integration",rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+n-1)%n;if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(!(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG)))continue;
        if(selected==0){cfg.aurora_enabled=!cfg.aurora_enabled;if(cfg.aurora_enabled)aurora_detect_main(true);}
        else if(selected==1)cfg.aurora_direct_enabled=!cfg.aurora_direct_enabled;
        else if(selected==2 || selected==3 || selected==5)aurora_path_menu(selected==3?0:selected==2?1:2);
        else if(selected==4)aurora_choose_profile(cfg.aurora_default_profile);
        else if(selected==7)aurora_manage_shortcuts();
        else if(selected==8)aurora_create_all();
        else if(selected==9){int removed=aurora_shortcut_clean_missing();char text[100];snprintf(text,sizeof(text),"Removed %d missing index entries.",removed);message(removed<0?ICON_ERROR:ICON_INFO,"Clean Missing Shortcuts",text);}
        else if(selected==10)cfg.aurora_cache_handling=!cfg.aurora_cache_handling;
        else if(selected==14){int done=0,failed=0;char detail[160];
            for(int i=0;i<aurora_shortcut_count();i++){
                struct moonx_aurora_metadata metadata;aurora_shortcut_metadata(i,&metadata);
                if(aurora_shortcut_refresh_metadata(i,metadata.metadata_title_id,detail,sizeof(detail)))done++;else failed++;
            }
            snprintf(detail,sizeof(detail),"Updated: %d. Failed: %d. Run MoonX360Sync in Aurora.",done,failed);
            message(failed?ICON_ERROR:ICON_CHECK,"Aurora metadata",detail);}
        else if(selected==15){char detail[160];
            bool installed=aurora_shortcut_install_sync(cfg.aurora_path,detail,sizeof(detail));
            message(installed?ICON_CHECK:ICON_ERROR,"Aurora metadata sync",detail);}
        if((selected<=5 || selected==10) && !config_save(&cfg))message(ICON_ERROR,"Aurora settings not saved","Check MoonX360 storage permissions.");
    }
}
#endif
#ifdef _XBOX
static void art_launch_begin(int id)
{
    art_pause(false);art_loader_start();art_drain();
    if(plat_atomic_load(&art_request)>=0 && art_job.protocol_app!=id)plat_atomic_store(&art_io_cancel,1);
    art_key(&opening_art_key,id);opening_art_id=id;opening_art_pin=true;
    int slot=ui_cover_find(&art_cache,&opening_art_key);if(slot>=0)art_cache.items[slot].pinned=true;
    art_request_app(id,true,true);
}
static void art_launch_tick(void)
{
    art_drain();
    int slot=ui_cover_find(&art_cache,&opening_art_key);
    if(slot>=0 && art_cache.items[slot].pixels) {
        const struct ui_cover_entry *e=art_cache.items+slot;
        launch_offer_art(e->pixels,e->key.w,e->key.h,e->generation);
    }
    if(!plat_atomic_load(&art_streaming))art_request_app(opening_art_id,true,true);
}
static void launch_drop_art(void)
{
    /* The stable RAM cache stays bounded to twelve entries. The dedicated GPU
     * launch textures own all presentation resources across this handoff. */
    ui_drop_main_cache();art_memory();
}
#endif
static void clear_apps(void)
{
    ui_drop_main_cache();art_context++;app_count=0;app_cache.valid=false;
    gs_server_free(&server);memset(&server,0,sizeof(server));server_ok=false;
    memset(app_art,0,sizeof(app_art));memset(art_generation,0,sizeof(art_generation));art_version++;art_memory();
}

static int library_map(int filter,int map[MAX_APPS])
{
    int n=0;
    if(filter==0) {
        for(int h=0;h<session_history.count;h++) {
            const struct session_record *r=session_history.records+h;if(strcmp(r->host,host_key()))continue;
            for(int i=0;i<app_count;i++)if(apps[i].id==r->app_id) {
                bool duplicate=false;for(int j=0;j<n;j++)if(map[j]==i)duplicate=true;
                if(!duplicate)map[n++]=i;break;
            }
        }
    } else for(int i=0;i<app_count;i++) {
        if(filter==1 && !library_favorite_has(&favorites,host_key(),apps[i].id))continue;
        if(filter==3 && !library_desktop(apps[i].name))continue;
        map[n++]=i;
    }
    if(library_query[0]){int kept=0;for(int j=0;j<n;j++)if(feature_search(apps[map[j]].name,library_query))map[kept++]=map[j];n=kept;}
    return n;
}
static void draw_apps(int sel,int filter,const int *map,const bool *favs,int count)
{
    static const char *filters[]={"Recent","Favorites","All Apps","Desktop"};
    struct ui_app views[MAX_APPS];struct ui_host h=host_view();
    for(int i=0;i<count;i++) {int index=map[i];views[i].name=apps[index].name;views[i].art=app_art[index];
        views[i].generation=art_generation[index];
        views[i].running=server.current_game==apps[index].id;
        views[i].favorite=favs?favs[i]:library_favorite_has(&favorites,host_key(),apps[index].id);
        views[i].detail=game_profile_label(apps[index].id);}
    char title[100];snprintf(title,sizeof(title),"%s%s%s",ui_translate(filters[filter]),library_query[0]?" / ":"",library_query);uint32_t d0=plat_now_ms();ui_draw_library(&h,views,count,sel,title);uint32_t d1=plat_now_ms();ui_focus_tick(d1);ui_present();
    {uint32_t d2=plat_now_ms();static unsigned frames;frames++;
     if(d2-d0>=40u || frames<=2){char l[112];snprintf(l,sizeof(l),"[LIBRARY] frame=%u draw=%u ms present=%u ms\n",frames,(unsigned)(d1-d0),(unsigned)(d2-d1));plat_log(l);}}
}

static void stop_art_loader(plat_thread **loader)
{
    if(*loader){plat_atomic_store(&art_streaming,1);plat_atomic_store(&art_io_cancel,1);plat_atomic_store(&art_cancel,1);plat_thread_join(*loader);*loader=NULL;}
    if(art_job.slot>=0 && art_job.slot<UI_COVER_LIMIT)art_cache.items[art_job.slot].inflight=false;
    free(art_result);art_result=NULL;plat_atomic_store(&art_request,-1);plat_atomic_store(&art_ready,-1);
    plat_atomic_store(&art_finished,0);plat_atomic_store(&art_persist,0);art_persist_pixels=NULL;
}
static void log_launch_settings_failure(const struct launch_settings *prefs)
{
    char line[200];snprintf(line,sizeof(line),"[STORAGE] Launch Coverage stage=%d errno=%d expected=%u verified=%u readonly=%d\n",
        prefs->error,prefs->system_error,(unsigned)prefs->expected,(unsigned)prefs->actual,prefs->read_only);plat_log(line);plat_diagnostics_flush();
}
static void launch_defaults_menu(void)
{
    struct config next=cfg;int sel=0;
    for(;;) {
        char value[32];snprintf(value,sizeof(value),"%d s",next.launch_cover_ms/1000);
        struct ui_setting rows[]={{"Launch coverage",value,"Cover time after first decoded frame. This timer does not detect game readiness."},
            {"Launch animation",next.launch_animation?"On":"Off","Animate application launch independently of focus animation."},
            {"Save","Save","Save global launch preferences."}};
        ui_draw_settings_page("Launch coverage",rows,3,sel);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)sel=(sel+2)%3;if(key&DOWN_FLAG)sel=(sel+1)%3;
        if(key&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)) {
            if(!sel)next.launch_cover_ms=((next.launch_cover_ms/1000+((key&LEFT_FLAG)?10:1))%11)*1000;
            else if(sel==1)next.launch_animation=!next.launch_animation;
            else if(key&A_FLAG) {
                errno=0;if(config_save(&next)){cfg=next;return;}int error=errno;
                char line[160];snprintf(line,sizeof(line),"[STORAGE] global Launch Coverage config_save failed errno=%d\n",error);plat_log(line);plat_diagnostics_flush();
                message(ICON_ERROR,"Settings not saved",error==ENOSPC?"The storage device reported insufficient space. Previous settings were preserved.":"Could not save moonlight.ini. See storage diagnostics for the failing operation.");
            }
        }
    }
}
static void launch_settings_menu(int id)
{
    struct launch_settings prefs;launch_settings_load(&prefs);int i=launch_setting_find(&prefs,host_key(),id);
    int seconds=i>=0?prefs.items[i].seconds:-1,desktop=i>=0?prefs.items[i].desktop:0,sel=0;
    for(;;) {
        char value[64];if(seconds<0)snprintf(value,sizeof(value),"%s (%d s)",ui_translate("Inherit"),cfg.launch_cover_ms/1000);else snprintf(value,sizeof(value),"%d s",seconds);
        struct ui_setting rows[]={{"Launch coverage",value,"Cover time after first decoded frame. This timer does not detect game readiness."},
            {"Desktop application",desktop?"On":"Off","Explicit host/app ID flag. Desktop and resumed sessions skip the extra wait."},
            {"Save","Save","Save only this host and application."}};
        ui_draw_settings_page("Launch coverage",rows,3,sel);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)sel=(sel+2)%3;if(key&DOWN_FLAG)sel=(sel+1)%3;
        if(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG)) {
            if(sel==0)seconds=(seconds+((key&LEFT_FLAG)?11:1)+1)%12-1;
            else if(sel==1)desktop=!desktop;
            else if(key&A_FLAG){if(launch_settings_save(&prefs,host_key(),id,seconds,desktop))return;log_launch_settings_failure(&prefs);message(ICON_ERROR,"Settings not saved",launch_settings_problem(&prefs));}
        }
    }
}
static bool app_details_for(int id,const char *name,int index) {
    int selected=0,location=ui_location_enter_raw(name);
    struct launch_settings prefs;launch_settings_load(&prefs);
    int pref=launch_setting_find(&prefs,host_key(),id);
    int seconds=pref>=0?prefs.items[pref].seconds:-1;
    char coverage[40];snprintf(coverage,sizeof(coverage),"%d s%s%s%s",seconds>=0?seconds:cfg.launch_cover_ms/1000,seconds<0?" (":"",seconds<0?ui_translate("Inherit"):"",seconds<0?")":"");
    bool aurora_exists=false;
#ifdef _XBOX
    aurora_exists=aurora_shortcut_find(host_saved_identity(),id)>=0;
#endif
    ui_app_details_aurora(cfg.aurora_enabled,aurora_exists);
    {
        char res_info[48],last_info[48];
        snprintf(res_info,sizeof(res_info),"%dx%d \xC2\xB7 %d FPS",cfg.width,cfg.height,cfg.fps);
        const struct session_record *last_rec=NULL;
        for(int i=0;i<session_history.count;i++)if(session_history.records[i].app_id==id &&
            !strcmp(session_history.records[i].host,host_key())){last_rec=session_history.records+i;break;}
        if(last_rec && last_rec->fps>0)
            snprintf(last_info,sizeof(last_info),"%dp \xC2\xB7 %.1f FPS",last_rec->height,last_rec->shown_milli/1000.0f);
        else
            snprintf(last_info,sizeof(last_info),"%s",ui_translate("Never played"));
        ui_app_details_meta(res_info,last_info);
    }
    struct ui_app init_a;init_a.name=name;init_a.art=index>=0?app_art[index]:NULL;
    init_a.generation=index>=0?art_generation[index]:0;
    if(init_a.art)ui_home_prepare_cover(host_key(),&init_a,plat_now_ms());
    ui_app_details_enter(name,plat_now_ms());
    for(;;) {
        struct ui_host h=host_view();struct ui_app a;
        a.name=name;a.art=index>=0?app_art[index]:NULL;a.running=server.current_game==id;
        a.favorite=library_favorite_has(&favorites,host_key(),id);a.generation=index>=0?art_generation[index]:0;
        int key=0;
        while(ui_app_details_tick(plat_now_ms())) {
            ui_home_tick(plat_now_ms());
            ui_draw_app_details(&h,&a,game_profile_label(id),coverage,selected);ui_present();
            key=input_menu_pressed();
            if(key){ui_app_details_finish();break;}
            plat_sleep_ms(8);
        }
        if(!key) {
            ui_draw_app_details(&h,&a,game_profile_label(id),coverage,selected);ui_present();
            key=wait_button();
        }
        if(key&B_FLAG)return (ui_location_restore(location),false);
        if(tab_key(key,UI_LIBRARY))return (ui_location_restore(location),false);
        int detail_count=cfg.aurora_enabled?7:6;
        if(key&UP_FLAG)selected=(selected+detail_count-1)%detail_count;if(key&DOWN_FLAG)selected=(selected+1)%detail_count;
        if(key&(LEFT_FLAG|RIGHT_FLAG)) {
            int d=(key&LEFT_FLAG)?-1:1;
            if(selected==1)cycle_game_profile(id,d);
            if(selected==5) {
                seconds=(seconds+d+13)%12-1;
                if(!launch_settings_save(&prefs,host_key(),id,seconds,pref>=0?prefs.items[pref].desktop:0))
                    message(ICON_ERROR,"Settings not saved",launch_settings_problem(&prefs));
                else {
                    pref=launch_setting_find(&prefs,host_key(),id);
                    snprintf(coverage,sizeof(coverage),"%d s%s%s%s",seconds>=0?seconds:cfg.launch_cover_ms/1000,seconds<0?" (":"",seconds<0?ui_translate("Inherit"):"",seconds<0?")":"");
                }
            }
        }
        if(key&A_FLAG) {
#ifdef _XBOX
            if(selected==6){aurora_game_menu(id,name,NULL);aurora_exists=aurora_shortcut_find(host_saved_identity(),id)>=0;ui_app_details_aurora(cfg.aurora_enabled,aurora_exists);continue;}
#endif
            if(!selected)return (ui_location_restore(location),true);
            if(selected==5){
                launch_settings_menu(id);
                launch_settings_load(&prefs);pref=launch_setting_find(&prefs,host_key(),id);
                seconds=pref>=0?prefs.items[pref].seconds:-1;
                snprintf(coverage,sizeof(coverage),"%d s%s%s%s",seconds>=0?seconds:cfg.launch_cover_ms/1000,seconds<0?" (":"",seconds<0?ui_translate("Inherit"):"",seconds<0?")":"");
                continue;
            }
            if(selected==1){game_profile_menu(id);if(navigation_pending>=0)return (ui_location_restore(location),false);}
            if(selected==2) {
                if(library_favorite_toggle(&favorites,host_key(),id)) {
                    char text[4096];size_t len=library_favorites_encode(&favorites,text,sizeof(text));
                    if(!len||!storage_write("favorites.tsv",text,len))message(ICON_INFO,"Favorite kept for this run","Couldn't save favorites.");
                } else message(ICON_INFO,"Favorites full","Remove a favorite first (limit 32).");
            }
            if(selected==3) {
                const struct session_record *last=NULL;
                for(int i=0;i<session_history.count;i++)if(session_history.records[i].app_id==id &&
                    !strcmp(session_history.records[i].host,host_key())){last=session_history.records+i;break;}
                if(last)session_details(last);
                else message(ICON_INFO,"No sessions for this app","Play this app with Session history enabled to see its measured performance.");
            }
            if(selected==4) {
                if(server.current_game!=id) {message(ICON_INFO,"App is not running","This app has no active session on the PC.");continue;}
                bool ok=false;run_busy("Stopping app",name,quit_task,&ok);
                if(ok){server.current_game=0;refresh_server();}
                else message(ICON_ERROR,"Couldn't stop app",gs_error());
            }
        }
    }
}

static bool app_details(int index) {return app_details_for(apps[index].id,apps[index].name,index);}

static void library_context(int *filter)
{
    int location=ui_location_enter("Menu");
    static const char *names[]={"Recent","Favorites","All Apps","Desktop"};
    int sel=0;
    for(;;) {
        struct ui_setting rows[]={{"View",names[*filter],"A cycles the library filter."},
            {"Host actions","Open","Refresh, pair, quit or unpair the current host."},
            {"Search library",library_query[0]?library_query:"All Apps","Edit the search text with the controller. Empty text shows all games."},
            {"Clear search","Reset","Keep the current library filter and clear the search."}};
        ui_draw_settings_page("Library menu",rows,4,sel);ui_present();
        int key=wait_button();if((key&B_FLAG)||tab_key(key,UI_LIBRARY)){ui_location_restore(location);return;}
        if(key&(UP_FLAG|DOWN_FLAG))sel=(sel+((key&UP_FLAG)?3:1))%4;
        if(!sel && (key&(LEFT_FLAG|RIGHT_FLAG)))*filter=(*filter+((key&LEFT_FLAG)?3:1))%4;
        if(key&A_FLAG) {if(!sel)*filter=(*filter+1)%4;else if(sel==1)host_options_menu();else if(sel==2){char query[64];snprintf(query,sizeof(query),"%s",library_query[0]?library_query:" ");if(edit_search_query(query)){if(!strcmp(query," "))query[0]=0;strcpy(library_query,query);}}else library_query[0]=0;}
    }
}
static void app_menu(void)
{
    int count=-1,sel=0,seen_version=-1,cols=ui_apps_columns(),filter=2,map[MAX_APPS],restore_id=0;
    bool fav_cache[MAX_APPS];
    int wall_focus=-1;uint32_t wall_focus_ms=plat_now_ms(),library_started=wall_focus_ms;bool first_art_logged=false;
    char title[96];snprintf(title,sizeof(title),ui_translate("Loading apps from %s"),host_display_name());
    art_host_online=server_ok && server.paired;
    if(app_list_cache_valid(&app_cache,host_key(),plat_now_ms()))count=app_count;
#ifdef _XBOX
    else if((count=app_catalog_load(host_key(),apps,MAX_APPS))>=0){
        app_count=count;app_list_cache_store(&app_cache,host_key(),plat_now_ms());art_sync_views();
    }
#endif
    else {artwork_refresh_apps(title,&count);}
    if(count<0) {
        if(!task_was_cancelled) {
            enum gs_error_code error=gs_error_kind();
            connection_note("LOADING_APPS",error==GS_ERROR_TIMEOUT?"APP_LIST_TIMEOUT":
                error==GS_ERROR_PERMISSION?"APP_LIST_PERMISSION":"APP_LIST_FAILED");
            connection_alert("Couldn't load the app list",error==GS_ERROR_PERMISSION?
                "Enable List Apps for this console on your PC.":"Check that the streaming software is running on your PC, then reopen Library.",gs_error());
        }
        return;
    }
    /* Initial focus: the running game, resolved through map[] once it is built. */
    app_count=count;restore_id=server.current_game;bool map_built=false;
    cl_log("[UX] library list_ms=%u count=%d ram_clock=%u disk_hits=%u\n",plat_now_ms()-library_started,count,art_cache.clock,art_disk_hits);
    cl_log("[LIBRARY] enter_ms=%u\n",plat_now_ms()-library_started);
    art_pause(false);art_loader_start();
    bool map_dirty=true,view_dirty=true;
    int art_last_sel=-1,art_last_count=-1,art_last_ver=-1;uint32_t art_last_ms=0;
    for(;;) {
        art_drain();
        if(map_dirty){
            /* map[] is uninitialised until the first library_map(): never read it before. */
            if(map_built && !restore_id && count>0 && sel>=0 && sel<count)restore_id=apps[map[sel]].id; /* keep focus on the same app */
            count=library_map(filter,map);map_built=true;
            if(restore_id){for(int i=0;i<count;i++)if(apps[map[i]].id==restore_id){sel=i;break;}restore_id=0;}
            if(sel>=count)sel=count?count-1:0;
            for(int i=0;i<count;i++)fav_cache[i]=library_favorite_has(&favorites,host_key(),apps[map[i]].id);
            map_dirty=false;view_dirty=true;
        }
        uint32_t now=plat_now_ms();bool backdrop_changed=false;
        if(art_worker && (sel!=art_last_sel || count!=art_last_count || art_last_ver!=art_version || (uint32_t)(now-art_last_ms)>=100u)) {
            art_update(map,count,sel,cols);
            art_last_sel=sel;art_last_count=count;art_last_ver=art_version;art_last_ms=now;
        }
        if(!first_art_logged && count>0){
            int first=0,end=count;ui_library_art_window(count,sel,&first,&end);
            for(int i=first;i<end;i++)if(app_art[map[i]]){first_art_logged=true;cl_log("[UX] library first_cover_ms=%u\n",now-library_started);break;}
        }
        if(cfg.ui_background==4 && count>0) {
            int index=map[sel];
            if(wall_focus!=apps[index].id){wall_focus=apps[index].id;wall_focus_ms=now;ui_home_cancel_prepare();}
            if(now-wall_focus_ms>=120) {
                struct ui_app focused;memset(&focused,0,sizeof(focused));
                focused.name=apps[index].name;focused.art=app_art[index];focused.generation=art_generation[index];
                backdrop_changed=ui_home_prepare_cover(home_key(),&focused,now);
            }
            if(ui_home_tick(now))backdrop_changed=true;
        }
        bool rail_moving=ui_library_tick(now),drew=false;
        if(view_dirty || seen_version!=art_version || rail_moving || backdrop_changed) {
            seen_version=art_version;view_dirty=false;drew=true;
            draw_apps(sel,filter,map,fav_cache,count);
        }
        int key=input_menu_pressed();if(!key) {
            bool idle_anim=!drew && (ui_focus_tick(now)
#ifdef _XBOX
                || gfx_ui_present_pending()
#endif
            );
            if(idle_anim)ui_present();
            plat_sleep_ms((idle_anim || rail_moving || backdrop_changed)?8:12);
            continue;
        }
        if(key&B_FLAG)break;
        if(tab_key(key,UI_LIBRARY))break;
        if(key&PLAY_FLAG) {if(count)restore_id=apps[map[sel]].id;library_context(&filter);
            if(navigation_pending>=0)break;
            art_pause(false);art_loader_start();map_dirty=true;view_dirty=true;continue;}
        if(key&Y_FLAG) {
            if(count)restore_id=apps[map[sel]].id;
            if(!server_ok)refresh_server();
            if(!server_ok || !server.paired){message(ICON_ERROR,"PC unavailable","Cached games and covers remain available offline.");map_dirty=true;view_dirty=true;continue;}
            art_host_online=true;int refreshed=-1;artwork_refresh_apps(title,&refreshed);
            if(refreshed<0){if(!task_was_cancelled)message(ICON_ERROR,gs_error_kind()==GS_ERROR_PERMISSION?"Permission required":"Couldn't refresh apps",gs_error());map_dirty=true;view_dirty=true;continue;}
            count=refreshed;
            app_count=count;art_pause(false);art_loader_start();map_dirty=true;view_dirty=true;continue;
        }
        unsigned acts=ui_library_actions(count); /* the footer reads the same mask */
        if(acts&UI_ACT_MOVE) {
            int prev_sel=sel;
            sel=ui_library_navigate(sel,count,(key&LEFT_FLAG)?-1:(key&RIGHT_FLAG)?1:0,(key&UP_FLAG)?-1:(key&DOWN_FLAG)?1:0);
            if(sel!=prev_sel)view_dirty=true;
            int index=map[sel];
            bool play=(acts&UI_ACT_PLAY) && (key&A_FLAG)!=0;
            if((acts&UI_ACT_DETAILS) && (key&X_FLAG)) {
                play=app_details(index);
                if(!play && navigation_pending<0) {
                    art_pause(false);art_loader_start();
                }
                map_dirty=true;view_dirty=true;
            }
            if(navigation_pending>=0)break;
            if(play) {
                stream(apps[index].id,apps[index].name);
                if(stream_return_home)break;
                /* Teardown has joined. Draw the warm gallery immediately; the
                 * next Play still validates authoritative host/app state. */
                art_host_online=server_ok && server.paired;art_pause(false);art_loader_start();
                map_dirty=true;view_dirty=true;
            }
        }
    }
    {uint32_t lookups=art_memory_hits+art_disk_hits+art_downloads+art_failures;
     struct ui_memory_info mem;ui_draw_memory(&mem);
     cl_log("[LIBRARY] layout=%d apps=%d art_hit_rate=%u%% (ram=%u disk=%u net=%u fail=%u) cover_gpu_kb=%u gpu_kb=%u draw_calls=%u\n",
         ui_get_library_layout(),app_count,lookups?(art_memory_hits+art_disk_hits)*100u/lookups:0u,art_memory_hits,art_disk_hits,art_downloads,art_failures,
         mem.cover_gpu_bytes/1024u,mem.gpu_bytes/1024u,mem.draw_calls);}
    log_present_stats("library");
    if(cfg.diagnostic_log){struct ui_memory_info memory;ui_draw_memory(&memory);
        cl_log("[ART] stage=gallery-exit ram_hits=%u disk_hits=%u downloads=%u failures=%u stale_used=%u fade_starts=%u fade_reuses=%u\n",art_memory_hits,art_disk_hits,art_downloads,art_failures,art_stale_used,memory.cover_fade_starts,memory.cover_fade_reuses);}
    art_pause(false);
}

/* ------------------------------------------------------------ main menu */

static void *quit_task(void *arg)
{
    bool *ok=(bool*)arg;unsigned operation=task_generation;
    /* A host control request owns its token; never borrow video/old discovery state. */
    struct gs_server control=server;control.cancel=&task_cancel;control.wake_cancel=NULL;
    control.rtsp_session_url=NULL;control.info.rtspSessionUrl=NULL;control.info_timeout_ms=0;
    control.info.address=control.address;control.info.serverInfoAppVersion=control.app_version;
    control.info.serverInfoGfeVersion=control.gfe_version;
    cl_log("[STOP] session=%u operation=%u host=%s app=%d cancel=%d state=request\n",session_generation,operation,control.uuid,control.current_game,plat_atomic_load(&task_cancel));
    *ok=gs_quit(&control);
    if(operation!=task_generation || strcmp(control.uuid,server.uuid) || strcmp(control.address,server.address))*ok=false;
    if(*ok)server.current_game=control.current_game;
    cl_log("[STOP] session=%u operation=%u host=%s app=%d cancel=%d state=response ok=%d protocol=%d error=%s\n",session_generation,operation,control.uuid,control.current_game,plat_atomic_load(&task_cancel),*ok,gs_error_kind(),*ok?"none":gs_error());
    gs_server_free(&control);return NULL;
}

static void *unpair_task(void *arg)
{
    bool *ok = (bool *)arg;
    *ok = gs_unpair(&server);
    return NULL;
}

static void set_item(struct ui_menu_item *it, const char *title, const char *subtitle, int icon, bool enabled)
{
    it->title = title;
    it->subtitle = subtitle;
    it->icon = icon;
    it->enabled = enabled;
}

static void ui_memory_menu(void)
{
    struct ui_memory_info info;ui_draw_memory(&info);struct ui_stat rows[8];
    rows[0].label="GPU UI textures (pixel payload)";snprintf(rows[0].value,64,"%u KiB",info.gpu_bytes/1024);
    rows[1].label="GPU glyph atlas";snprintf(rows[1].value,64,"%u KiB",info.glyph_bytes/1024);
    rows[2].label="Image cache CPU / GPU";snprintf(rows[2].value,64,"%u / %u KiB",info.cover_cpu_bytes/1024,info.cover_gpu_bytes/1024);
    rows[3].label="Loaded covers CPU / GPU";snprintf(rows[3].value,64,"%u / %u",info.loaded_covers,info.gpu_covers);
    rows[4].label="Button atlas CPU / GPU";snprintf(rows[4].value,64,"%u / %u bytes",info.button_cpu_bytes,info.button_gpu_bytes);
    rows[5].label="Commands / fixed command storage";snprintf(rows[5].value,64,"%u / %u KiB",info.commands,info.command_bytes/1024);
    rows[6].label="Software frame fallbacks";snprintf(rows[6].value,64,"%u",info.software_fallbacks);
    rows[7].label="Home wallpaper CPU (fixed)";snprintf(rows[7].value,64,"6075 KiB");
    ui_draw_stats(ui_translate("UI resources"),rows,8,"Logical texture payload excludes XDK allocation padding. Menu textures are released before video starts.");ui_present();wait_button();
}

static void network_diagnostics_menu(void)
{
    struct performance_sample sample;video_get_session_performance(&sample);
    struct ui_stat rows[8];
    rows[0].label="Incoming H.264 payload (last session)";
    if(sample.tail_valid)snprintf(rows[0].value,64,"%.2f Mbps",sample.payload_mbps);
    else snprintf(rows[0].value,64,"Unavailable (enable Detailed overlay)");
    rows[1].label="Packet loss";snprintf(rows[1].value,64,"Unavailable");
    rows[2].label="FEC recovered packets";snprintf(rows[2].value,64,"%u",sample.fec_recovered);
    rows[3].label="FEC failed data deficit";snprintf(rows[3].value,64,"%u",sample.fec_failed);
    rows[4].label="Queue age / peak (last session)";
    if(sample.frames)snprintf(rows[4].value,64,"%.2f / %.2f ms",sample.queue_us/1000.0,sample.queue_peak_us/1000.0);
    else snprintf(rows[4].value,64,"Unavailable");
    rows[5].label="Frames dropped";
    if(sample.frames)snprintf(rows[5].value,64,"%u",sample.drops);else snprintf(rows[5].value,64,"Unavailable");
    rows[6].label="Network RTT";
    if(sample.rtt_valid)snprintf(rows[6].value,64,"%u ms",sample.rtt_ms);else snprintf(rows[6].value,64,"Unavailable");
    rows[7].label="Network jitter";snprintf(rows[7].value,64,"Unavailable");
    ui_draw_stats(ui_translate("Network diagnostics"),rows,8,"Last stopped session. H.264 payload excludes network overhead. Frame gaps are not packet loss.");
    ui_present();int key=wait_button();tab_key(key,UI_SETTINGS);
}

static void latency_timing_row(struct ui_stat *row,const char *label,int metric)
{
    struct perf_summary p;perf_get_summary(metric,&p);
    row->label=label;
    if(!p.count)snprintf(row->value,64,"Unavailable");
    else snprintf(row->value,64,"p50 %.2f | p95 %.2f | p99 %.2f ms",
        p.p50/1000.0,p.p95/1000.0,p.p99/1000.0);
}
static void latency_count_row(struct ui_stat *row,const char *label,int metric,const char *unit)
{
    struct perf_summary p;perf_get_summary(metric,&p);
    row->label=label;
    if(!p.count)snprintf(row->value,64,"Unavailable");
    else snprintf(row->value,64,"now %u | p95 %u | max %u %s",p.current,p.p95,p.max,unit);
}
static void latency_diagnostics_menu(void)
{
    struct performance_sample s;video_get_session_performance(&s);
    int page=0;
    for(;;){
        struct ui_stat rows[10];int n=0;char note[192];
        if(page==0){
            latency_timing_row(&rows[n++],"Input poll interval",PERF_INPUT_INTERVAL);
            latency_timing_row(&rows[n++],"Poll and state work",PERF_INPUT_WORK);
            latency_timing_row(&rows[n++],"Sample to Moonlight enqueue",PERF_CONTROLLER_SAMPLE_ENQUEUE);
            latency_timing_row(&rows[n++],"Moonlight queue to send",PERF_CONTROLLER_QUEUE_SEND);
            latency_timing_row(&rows[n++],"Controller local latency",PERF_CONTROLLER_LOCAL);
            latency_count_row(&rows[n++],"Input queue depth (sampled)",PERF_INPUT_QUEUE_DEPTH,"packets");
            latency_timing_row(&rows[n++],"Holder age at dequeue",PERF_INPUT_QUEUE_AGE);
            latency_timing_row(&rows[n++],"Oldest queued holder age",PERF_INPUT_OLDEST_AGE);
            latency_timing_row(&rows[n++],"Input send work",PERF_INPUT_SEND_WORK);
            snprintf(note,sizeof(note),"1/5. Last session. Controller local latency ends at network handoff; it is not input-to-photon. LB/RB: page. B: back.");
        }else if(page==1){
            rows[n].label="UDP packets / bytes";
            if(s.video_packets || perf_capture_duration_us())snprintf(rows[n++].value,64,"%u / %u",s.video_packets,s.video_bytes);
            else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="RTP/FEC completed frames";
            if(s.complete_frames || perf_capture_duration_us())snprintf(rows[n++].value,64,"%u",s.complete_frames);
            else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="RTP data / FEC accepted";snprintf(rows[n++].value,64,"%u / %u",s.accepted_data_packets,s.accepted_fec_packets);
            latency_timing_row(&rows[n++],"Observed RTP gap wait",PERF_VIDEO_RTP_WAIT);
            latency_timing_row(&rows[n++],"First packet to FEC block",PERF_VIDEO_RTP_FRAME_SPAN);
            rows[n].label="FEC recovered / failed deficit";snprintf(rows[n++].value,64,"%u / %u",s.fec_recovered,s.fec_failed);
            rows[n].label="OOS / late / invalid packets";snprintf(rows[n++].value,64,"%u / %u / %u",s.oos,s.late_packets,s.invalid_packets);
            latency_timing_row(&rows[n++],"Host-reported processing",PERF_HOST_PROCESSING);
            rows[n].label="RTT / exact packet loss";if(s.rtt_valid)snprintf(rows[n++].value,64,"%u ms / unavailable",s.rtt_ms);else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="Last video packet age";if(s.last_video_packet_age_ms!=UINT32_MAX)snprintf(rows[n++].value,64,"%u ms at stop",s.last_video_packet_age_ms);else snprintf(rows[n++].value,64,"Unavailable");
            snprintf(note,sizeof(note),"2/5. RTP wait starts only after an observed sequence gap. No fixed 10 ms queue delay is active in this checkout. LB/RB: page.");
        }else if(page==2){
            double complete=s.complete_frame_fps,callback=s.callback_fps,decoded=s.decoded_fps,presented=s.presented_fps;
#ifdef _XBOX
            if(perf_capture_duration_us()){complete=last_capture_rates[0];callback=last_capture_rates[1];decoded=last_capture_rates[2];presented=last_capture_rates[3];}
#endif
            rows[n].label="Requested / negotiated FPS";snprintf(rows[n++].value,64,"%d / unavailable",s.requested_fps);
            rows[n].label="RTP complete FPS";
            if(s.complete_frames || perf_capture_duration_us())snprintf(rows[n++].value,64,"%.2f",complete);
            else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="Decoder callback FPS";snprintf(rows[n++].value,64,"%.2f",callback);
            rows[n].label="Successfully decoded FPS";snprintf(rows[n++].value,64,"%.2f",decoded);
            rows[n].label="Presented calls FPS";snprintf(rows[n++].value,64,"%.2f",presented);
            latency_count_row(&rows[n++],"Decode queue depth",PERF_VIDEO_DU_DEPTH,"units");
            latency_timing_row(&rows[n++],"Decode queue age",PERF_VIDEO_DU_AGE);
            struct perf_summary q;perf_get_summary(PERF_VIDEO_DU_AGE,&q);
            rows[n].label="Queue p95 in frame budgets";if(q.count && s.requested_fps>0)snprintf(rows[n++].value,64,"%.2f @ %d FPS",q.p95*s.requested_fps/1000000.0,s.requested_fps);else snprintf(rows[n++].value,64,"Unavailable");
            latency_timing_row(&rows[n++],"H.264 avcodec call",PERF_H264_DECODE);
            rows[n].label="Last decode / Present age";
            if(s.last_decoded_age_ms!=UINT32_MAX && s.last_presented_age_ms!=UINT32_MAX)
                snprintf(rows[n++].value,64,"%u / %u ms",s.last_decoded_age_ms,s.last_presented_age_ms);
            else snprintf(rows[n++].value,64,"Unavailable");
            snprintf(note,sizeof(note),"3/5. Each FPS stage is counted independently. Present calls do not prove scanout. LB/RB: page.");
        }else if(page==3){
            latency_timing_row(&rows[n++],"Y / texture transfer",PERF_Y_TRANSFER);
            latency_timing_row(&rows[n++],"U / texture transfer",PERF_U_TRANSFER);
            latency_timing_row(&rows[n++],"V / texture transfer",PERF_V_TRANSFER);
            latency_timing_row(&rows[n++],"Total YUV transfer",PERF_YUV_TRANSFER);
            latency_count_row(&rows[n++],"Cached texture slots free",PERF_CACHED_FREE_SLOTS,"slots");
            latency_timing_row(&rows[n++],"CPU GPU submit",PERF_CPU_SUBMIT);
            latency_timing_row(&rows[n++],"Ready to Present call",PERF_FRAME_READY_PRESENT);
            latency_timing_row(&rows[n++],"Present call CPU",PERF_PRESENT_CALL);
            latency_count_row(&rows[n++],"Audio queued",PERF_AUDIO_QUEUED_MS,"ms est.");
            latency_timing_row(&rows[n++],"Opus decode",PERF_AUDIO_DECODE);
            snprintf(note,sizeof(note),"4/5. CPU Present and fence age do not prove scanout. Audio queue ms is estimated. LB/RB: page. B: back.");
        }else{
            const struct video_progress_snapshot *p=&last_video_progress;
            rows[n].label="Last video stall";snprintf(rows[n++].value,64,"%s",video_stall_name(last_video_watchdog.last_kind));
            rows[n].label="Stall mask / max duration";snprintf(rows[n++].value,64,"%u / %u ms",last_video_watchdog.classifications,last_video_watchdog.maximum_stall_ms);
            rows[n].label="RX / assembled / FFmpeg submit";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_RX],p->count[VP_ASSEMBLED],p->count[VP_SUBMITTED]);
            rows[n].label="Decoded / queued / selected";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_DECODED],p->count[VP_QUEUED],p->count[VP_SELECTED]);
            rows[n].label="Uploaded / GPU submit / fence done";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_UPLOADED],p->count[VP_GPU_SUBMITTED],p->count[VP_FENCE_COMPLETED]);
            rows[n].label="Present called / returned / serial";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_PRESENT_CALLED],p->count[VP_PRESENT_COMPLETED],p->frame_serial);
            rows[n].label="Render iterations / queue age";snprintf(rows[n++].value,64,"%u / %u ms",p->count[VP_RENDER_ITERATION],p->max_queue_age_ms);
            rows[n].label="Maximum pending fence age";snprintf(rows[n++].value,64,"%u ms",p->max_gpu_wait_ms);
            rows[n].label="Recovery attempts L1-L6";snprintf(rows[n++].value,64,"%u,%u,%u,%u,%u,%u",last_video_watchdog.attempts[1],last_video_watchdog.attempts[2],last_video_watchdog.attempts[3],last_video_watchdog.attempts[4],last_video_watchdog.attempts[5],last_video_watchdog.attempts[6]);
            rows[n].label="Recovered / failed | IDR / reset";snprintf(rows[n++].value,64,"%u / %u | %u / %u",last_video_watchdog.successes,last_video_watchdog.failures,p->count[VP_IDR_REQUESTED],p->count[VP_DECODER_RESET]);
            snprintf(note,sizeof(note),"5/5. Last stopped session. See last-video-stall.txt for the event summary. Present return is CPU-side only. LB/RB: page.");
        }
        ui_draw_stats("Latency diagnostics",rows,n,note);ui_present();
        int key=wait_button();if(key&B_FLAG)return;
        if(key&(RB_FLAG|RIGHT_FLAG|A_FLAG))page=(page+1)%5;
        else if(key&(LB_FLAG|LEFT_FLAG))page=(page+4)%5;
    }
}

/* Wake operations use a private server object and never execute on the UI owner. */
struct wake_job {
    struct cached_host host;
    volatile int cancel,done,phase;
    bool replied;
};
static void *wake_task(void *arg)
{
    struct wake_job *j=(struct wake_job*)arg;
    if(!wake_send(j->host.mac)){plat_atomic_store(&j->phase,-1);plat_atomic_store(&j->done,1);return NULL;}
    plat_atomic_store(&j->phase,1);
    uint32_t start=plat_now_ms();
    while(!plat_atomic_load(&j->cancel) && plat_now_ms()-start<30000) {
        struct gs_server reply;memset(&reply,0,sizeof(reply));
        int remaining=30000-(int)(plat_now_ms()-start);
        if(remaining<=0)break;
        j->replied=gs_wake_probe(&reply,j->host.ip,j->host.port,remaining<1200?remaining:1200,&j->cancel);
        /* A response from a different UUID at a reused address is not this PC. */
        if(j->replied && !wake_identity(j->host.uuid,reply.uuid))j->replied=false;
        gs_server_free(&reply);
        if(j->replied)break;
        for(int i=0;i<10 && !plat_atomic_load(&j->cancel) && plat_now_ms()-start<30000;i++)plat_sleep_ms(50);
    }
    plat_atomic_store(&j->done,1);return NULL;
}
static bool wake_host(void)
{
    int index=selected_host_index();
    if(index<0)return false;
    struct wake_job job;memset(&job,0,sizeof(job));job.host=hosts.hosts[index];
    unsigned char mac[6];
    if(!wake_mac(job.host.mac,mac)){message(ICON_INFO,"Wake PC","Set a valid host MAC first.");return false;}
    if(!require_identity())return false;
    plat_thread *thread=plat_thread_start(wake_task,&job);
    if(!thread){message(ICON_ERROR,"Wake PC","Could not start the wake worker.");return false;}
    while(!plat_atomic_load(&job.done)) {
        if(input_menu_pressed()&B_FLAG)plat_atomic_store(&job.cancel,1);
        const char *status=plat_atomic_load(&job.cancel)?"Cancelling...":plat_atomic_load(&job.phase)==1?
            "Packet sent. Waiting up to 30 seconds for the server. B cancels.":"Sending wake packet...";
        ui_draw_busy("Wake PC",status,plat_now_ms());ui_present();plat_sleep_ms(16);
    }
    plat_thread_join(thread);
    if(plat_atomic_load(&job.cancel))return false;
    if(job.replied) {
        hosts.hosts[index].online=true;next_discovery=0;
        message(ICON_INFO,"PC responded","The selected GameStream server is available.");return true;
    }
    else message(ICON_INFO,"Wake PC",plat_atomic_load(&job.phase)<0?"Could not send the wake packet.":
        "Packet sent, but the PC did not respond. Check PC Wake-on-LAN support, power and network settings.");
    return false;
}
static void edit_host_mac(void)
{
    int index=selected_host_index();
    if(index<0)return;
    unsigned char bytes[6]={0};wake_mac(hosts.hosts[index].mac,bytes);int cursor=0;
    for(;;) {
        char text[64],mac[18];snprintf(mac,sizeof(mac),"%02X:%02X:%02X:%02X:%02X:%02X",bytes[0],bytes[1],bytes[2],bytes[3],bytes[4],bytes[5]);
        snprintf(text,sizeof(text),"%s  [%d/12]",mac,cursor+1);
        struct ui_setting rows[]={{"Host MAC",text,"Left/Right: digit. Up/Down: hex value. A saves; B cancels."},
            {"Wake-on-LAN","PC setup","Requires PC firmware, network adapter and power settings that support Wake-on-LAN."}};
        ui_draw_settings_page("Host MAC",rows,2,0);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&LEFT_FLAG)cursor=(cursor+11)%12;if(key&RIGHT_FLAG)cursor=(cursor+1)%12;
        if(key&(UP_FLAG|DOWN_FLAG)) {
            int shift=(cursor&1)?0:4, digit=(bytes[cursor/2]>>shift)&15;
            digit=(digit+((key&UP_FLAG)?1:15))&15;
            bytes[cursor/2]=(unsigned char)((bytes[cursor/2]&~(15<<shift))|(digit<<shift));
        }
        if(key&A_FLAG) {
            unsigned char valid[6];if(!wake_mac(mac,valid)){message(ICON_ERROR,"Host MAC","Enter a nonzero unicast MAC address.");continue;}
            strcpy(hosts.hosts[index].mac,mac);hosts.hosts[index].mac_manual=true;save_hosts();
            if(host_cache_save_failed)message(ICON_ERROR,"Host MAC","MAC kept for this run. Could not save hosts.tsv.");
            return;
        }
    }
}
static bool repair_selected_connection(void)
{
    if(!cfg.host_uuid[0])return false;
    const struct ui_setting choices[]={
        {"Cancel","Back",NULL},
        {"Trust this PC again","Confirm","Continue only if you recognize this PC and recently changed its streaming software or certificate."}
    };
    int choice=0;
    for(;;) {
        ui_draw_settings_page("Repair connection",choices,2,choice);ui_present();
        int key=wait_button();
        if(key&B_FLAG)return false;
        if(key&(UP_FLAG|DOWN_FLAG))choice=!choice;
        if(!(key&A_FLAG))continue;
        if(!choice)return false;
        discovery_pause();
        if(!gs_reset_saved_peer(cfg.host_uuid)) {
            message(ICON_ERROR,"Couldn't save changes","Check the console's storage and try again.");
            return false;
        }
        server_ok=false;server.peer_known=false;server.paired=false;
        return true;
    }
}

static void pairing_help(void)
{
    message(ICON_INFO,"Pairing help",
        "Open the PIN page on your PC. If the PC requires removing an old pairing, remove only the entry for this console.");
}

static void controller_diagnosis_menu(void)
{
    bool captured=false;
    int previous=-1,selected=1;
    bool redraw=true;
    const char *queued="Unknown";
#ifdef _XBOX
    if(input_gamepad_submission_seen())queued="Queued in last stream";
#endif
    for(;;) {
        struct pad pads[MAX_PADS]={0};
        int mask=input_poll(pads);
        bool active=false;
        for(int i=0;i<MAX_PADS;i++)if(mask&(1<<i)) {
            const struct pad *p=pads+i;
            if(p->buttons || p->lt>40 || p->rt>40 || abs(p->lx)>10000 ||
                abs(p->ly)>10000 || abs(p->rx)>10000 || abs(p->ry)>10000)active=true;
        }
        bool changed=previous!=mask || (active && !captured);
        captured=captured || active;
        previous=mask;
        if(changed || redraw) {
            redraw=false;
            const char *permission=!server_ok || !server.metadata.caps.permissions?"Unknown":
                server.metadata.caps.permission_mask&GS_PERM_CONTROLLER?"Allowed":"Denied";
            const struct ui_setting rows[]={
                {"Xbox controller",mask?"Detected":"Unknown","Connect a controller to the console."},
                {"Local input",captured?"Captured":"Waiting","Move a stick or press a button."},
                {"Gamepad messages",queued,"Queued messages show what MoonX360 submitted for transport."},
                {"Host permission",permission,"Check Controller Input permission for this console on the PC."},
                {"Host gamepad","Unknown","While streaming, open joy.cpl on the PC and check for input. Check the PC streaming software's controller settings."},
                {"Game recognition","Unknown","Test a controller-enabled game during a stream."},
                {"PC controller setup","Unknown","On Windows, check the host's troubleshooting page for the required virtual controller driver, such as ViGEmBus."}
            };
            const int info[]={UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_INFO,
                UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_INFO};
            ui_draw_settings_options("Controller diagnostics",rows,info,7,selected);ui_present();
        }
        int key=input_menu_pressed();
        if(key&B_FLAG)return;
        if(key&(UP_FLAG|DOWN_FLAG)){selected=(selected+((key&UP_FLAG)?6:1))%7;redraw=true;}
        plat_sleep_ms(16);
    }
}

static const char *diagnostic_link(void)
{
    int link=plat_network_link();
    return link==CONSOLE_LINK_WIRELESS?"Wi-Fi":link==CONSOLE_LINK_WIRED?"Ethernet":"Unknown";
}

static void connection_export(void)
{
    char report[2048];
    unsigned first=connection_event_next>8?connection_event_next-8:0;
    unsigned build=0;
#ifdef MOONX_BUILD_ID
    build=MOONX_BUILD_ID;
#endif
    char version[32]="unknown";
    const char *software=server_ok?server.metadata.software_version:"";
    size_t vn=strspn(software,"v0123456789.-");
    if(vn && !software[vn] && vn<sizeof(version))memcpy(version,software,vn+1);
    int n=snprintf(report,sizeof(report),
        "MoonX360 " MOONX_VERSION "\nbuild=%u\nlink=%s\nhost_software=%s\nhost_version=%s\n"
        "paired=%s\nhost_certificate=%s\ncodec_capability_mask=%d\nrecent_connection_events:\n",
        build,diagnostic_link(),server_ok?gs_host_type_name(server.metadata.type):"Unknown",version,
        server_ok?(server.paired?"yes":"no"):"unknown",
        server_ok?(server.peer_known?"matched":"unknown"):"unknown",
        server_ok?server.codec_mode_support:0);
    if(n<0 || (size_t)n>=sizeof(report))return;
    size_t used=(size_t)n;
    for(unsigned i=first;i!=connection_event_next;i++) {
        const struct connection_event *e=connection_events+(i%8);
        n=snprintf(report+used,sizeof(report)-used,"%s %s http=%d request_ms=%u\n",
            e->stage,e->code,e->http_status,e->request_ms);
        if(n<0 || (size_t)n>=sizeof(report)-used)break;
        used+=(size_t)n;
    }
    if(storage_write("connection-support.txt",report,used))
        message(ICON_CHECK,"Support report saved","Find connection-support.txt in the MoonX360 moonlight folder.");
    else message(ICON_ERROR,"Couldn't save the support report","Check the console's storage and try again.");
}

static void connection_diagnosis_menu(void)
{
    int selected=0;
    discovery_pause();
    for(;;) {
        char services[48],technical[128];
        if(server_ok)snprintf(services,sizeof(services),"%u / %u",(unsigned)server.http_port,(unsigned)server.https_port);
        else snprintf(services,sizeof(services),"%s",ui_translate("Unknown"));
        snprintf(technical,sizeof(technical),"%s",ui_translate("Unknown"));
        if(connection_event_next) {
            const struct connection_event *e=connection_events+((connection_event_next-1)%8);
            snprintf(technical,sizeof(technical),"%s / %s / HTTP %d / %u ms",
                e->stage,e->code,e->http_status,e->request_ms);
        }
        const char *ip=plat_console_ip();
        bool known=ip && strspn(ip,"0123456789.")==strlen(ip) && *ip && strcmp(ip,"0.0.0.0");
        const struct ui_setting rows[]={
            {"Check this PC","Run","Check the selected computer and its streaming service."},
            {"Console network",known?ip:"Unknown",plat_network_link()==CONSOLE_LINK_WIRELESS?
                "Wi-Fi. If the stream breaks up, try the Wireless Stable profile in Stream settings.":diagnostic_link()},
            {"Discovery",cfg.mdns_discovery?"Automatic":"Off","Use Computers to find PCs on your network."},
            {"Host availability",server_ok?"Online":"Unknown","Open the streaming software on your PC and check the network."},
            {"HTTP / HTTPS",services,"Ports used by the selected PC."},
            {"Pairing",server_ok?(server.paired?"Paired":"Pairing required"):"Unknown",
                connection_identity_failed?"This PC's saved certificate could not be verified.":"Pairing is checked by the streaming software on your PC."},
            {"Library",app_list_cache_valid(&app_cache,host_key(),plat_now_ms())?"Available":"Unknown","Reopen Library to check the current app list."},
            {"Controller diagnostics","Open","Check your controller and input on the console."},
            {"Technical details",technical,technical},
            {"Repair connection",connection_identity_failed?"Confirm":"Unknown","Use this after reinstalling the host or replacing its certificate."},
            {"Export support report","Save","Save a report to the MoonX360 moonlight folder."},
            {"Last stream network metrics","Open","View measured network latency and recovery from the last stream."}
        };
        const int actions[]={UI_OPTION_ACTION,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_INFO,
            UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_OPEN,UI_OPTION_INFO,
            UI_OPTION_ACTION,UI_OPTION_ACTION,UI_OPTION_OPEN};
        const int count=(int)(sizeof(rows)/sizeof(rows[0]));
        ui_draw_settings_options("Connection diagnostics",rows,actions,count,selected);ui_present();
        int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+count-1)%count;
        if(key&DOWN_FLAG)selected=(selected+1)%count;
        if(!(key&A_FLAG))continue;
        if(selected==0 && cfg.host[0]) {
            refresh_server();
            connection_note("CHECKING_HOST",server_ok?"OK":task_was_cancelled?"CANCELLED":
                connection_identity_failed || connection_uuid_changed?"HOST_IDENTITY_CHANGED":"HOST_UNREACHABLE");
        }
        if(selected==7)controller_diagnosis_menu();
        if(selected==9) {
            if(connection_identity_failed && repair_selected_connection())refresh_server();
            else if(connection_uuid_changed)
                message(ICON_INFO,"Repair connection","Choose the intended PC again in Computers after verifying its name and address.");
        }
        if(selected==10)connection_export();
        if(selected==11)network_diagnostics_menu();
    }
}

static void connection_alert(const char *title,const char *reason,const char *detail)
{
    char technical[256];snprintf(technical,sizeof(technical),"%s",detail?detail:"");
    const struct ui_setting rows[]={
        {"Back","Return",reason},
        {"Connection diagnostics","Open",reason},
        {"Technical details","View",reason}
    };
    int selected=0;
    for(;;) {
        ui_draw_settings_page(title,rows,3,selected);ui_present();
        int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+2)%3;
        if(key&DOWN_FLAG)selected=(selected+1)%3;
        if(!(key&A_FLAG))continue;
        if(selected==0)return;
        if(selected==1)connection_diagnosis_menu();
        if(selected==2)message(ICON_INFO,"Technical details",technical);
    }
}

static void manage_host(void)
{
    int index=selected_host_index();
    if(index<0)return;int selected=0;
    for(;;) {
        struct cached_host *h=hosts.hosts+index;
        struct ui_setting rows[]={
            {"Host nickname",h->alias[0]?h->alias:h->name,"A local display name. The server identity and pairing stay unchanged."},
            {"Default host",h->is_default?"On":"Off","Select this PC at application startup."},
            {"Wake when connecting",h->auto_wake?"On":"Off","Optional. An offline host is sent a wake packet before connecting. B cancels."},
            {"Host UUID",h->uuid[0]?h->uuid:"Unavailable","Stable identity received from this host."},
            {"IP address",h->ip,"Address used by discovery and connection."},
            {"Host MAC",h->mac[0]?h->mac:"Edit","Set the MAC for the network adapter that supports Wake-on-LAN."},
            {"Wake PC","Send packet","Packet sent and PC responded are different results."},
            {"Remove saved host","Confirm...","Removes this cache entry. Certificates are preserved; discovery may find the PC again."},
            {"Connection diagnosis","Open","Review availability, pairing and recommended checks."}};
        int kinds[]={UI_OPTION_ACTION,UI_OPTION_TOGGLE,UI_OPTION_TOGGLE,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_OPEN,UI_OPTION_ACTION,UI_OPTION_ACTION,UI_OPTION_OPEN};
        ui_draw_settings_options("Host settings",rows,kinds,9,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)selected=(selected+8)%9;if(key&DOWN_FLAG)selected=(selected+1)%9;
        if(!(key&A_FLAG))continue;
        if(selected==0){char name[64];snprintf(name,sizeof(name),"%s",h->alias[0]?h->alias:h->name[0]?h->name:"PC");if(edit_profile_name(name))strcpy(h->alias,name);}
        if(selected==1){bool next=!h->is_default;for(int i=0;i<hosts.count;i++)hosts.hosts[i].is_default=false;h->is_default=next;}
        if(selected==2)h->auto_wake=!h->auto_wake;
        if(selected==5)edit_host_mac();if(selected==6)wake_host();if(selected==8)connection_diagnosis_menu();
        if(selected==7) {
            int confirm=0;struct ui_setting options[]={{"Cancel","Back",NULL},{"Remove saved host",h->alias[0]?h->alias:h->ip,"Only this saved host entry is removed."}};
            for(;;){ui_draw_settings_page("Remove saved host?",options,2,confirm);ui_present();key=wait_button();if(key&B_FLAG){confirm=0;break;}if(key&(UP_FLAG|DOWN_FLAG))confirm=!confirm;if(key&A_FLAG)break;}
            if(confirm){memmove(h,h+1,(hosts.count-index-1)*sizeof(*h));hosts.count--;cfg.host[0]=0;cfg.host_uuid[0]=0;server_ok=false;clear_apps();save_hosts();bool saved=config_save(&cfg);if(host_cache_save_failed || !saved)message(ICON_ERROR,"Host settings","Host removed for this run. Could not persist the removal.");return;}
        }
        if(selected<=2){save_hosts();if(host_cache_save_failed)message(ICON_ERROR,"Host settings","Could not save hosts.tsv. Previous file is recoverable from backup.");}
    }
}
static bool apply_game_profile(int id,const struct user_profiles *profiles,int selected)
{
    char token[80]="";
    if(selected>0 && selected<CONFIG_PROFILE_COUNT)snprintf(token,sizeof(token),"factory:%d",selected);
    if(selected>=CONFIG_PROFILE_COUNT)snprintf(token,sizeof(token),"user:%s",profiles->items[selected-CONFIG_PROFILE_COUNT].name);
    struct game_bindings next=game_bindings;char text[8192];
    if(!binding_set(&next,host_key(),id,token))return false;
    size_t n=bindings_encode(&next,text,sizeof(text));
    if(!n || !storage_write("game-bindings.tsv",text,n))return false;
    game_bindings=next;return true;
}
static int game_profile_choices(const struct user_profiles *profiles,int *choices,int capacity)
{
    int visible[CONFIG_PROFILE_COUNT],factories=config_visible_factory_profiles(visible,CONFIG_PROFILE_COUNT),count=0;
    if(count<capacity)choices[count++]=0;
    for(int i=0;i<factories && count<capacity;i++)choices[count++]=visible[i];
    if(profiles)for(int i=0;i<profiles->count && count<capacity;i++)choices[count++]=CONFIG_PROFILE_COUNT+i;
    return count;
}
static int game_profile_current(int id,const struct user_profiles *profiles)
{
    int index=binding_find(&game_bindings,host_key(),id);
    if(index<0)return 0;
    const char *token=game_bindings.items[index].profile;
    if(!strncmp(token,"factory:",8)){int p=atoi(token+8);return (p>0 && p<CONFIG_PROFILE_COUNT)?p:0;}
    if(!strncmp(token,"user:",5) && profiles)for(int i=0;i<profiles->count;i++)if(!strcmp(token+5,profiles->items[i].name))return CONFIG_PROFILE_COUNT+i;
    return 0;
}
static void cycle_game_profile(int id,int direction)
{
    struct user_profiles profiles;memset(&profiles,0,sizeof(profiles));config_profiles_load(&profiles);
    if(profiles.read_only || profile_links_pending())return;
    int choices[1+CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
    int count=game_profile_choices(&profiles,choices,(int)(sizeof(choices)/sizeof(choices[0])));
    int current=game_profile_current(id,&profiles),pos=0;
    for(int i=0;i<count;i++)if(choices[i]==current){pos=i;break;}
    int next_choice=choices[(pos+(direction<0?count-1:1))%count];
    if(!apply_game_profile(id,&profiles,next_choice))message(ICON_ERROR,"Game profile not saved","Check available storage. The previous file was preserved.");
}
static void game_profile_menu(int id)
{
    struct user_profiles profiles;memset(&profiles,0,sizeof(profiles));config_profiles_load(&profiles);
    int choices[1+CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
    int count=game_profile_choices(&profiles,choices,(int)(sizeof(choices)/sizeof(choices[0])));
    int current=game_profile_current(id,&profiles),selected=0;
    if(config_profile_is_legacy(current)) {
        for(int i=count;i>1;i--)choices[i]=choices[i-1];
        choices[1]=current;count++;
    }
    for(int i=0;i<count;i++)if(choices[i]==current){selected=i;break;}
    for(;;) {
        struct ui_setting rows[1+CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
        for(int i=0;i<count;i++) {
            int ch=choices[i];
            if(ch==0){rows[i].label="Use current settings";rows[i].value="Inherit";rows[i].help="Remove the automatic profile for this game.";}
            else if(ch<CONFIG_PROFILE_COUNT){rows[i].label=ui_translate(config_preset_name(ch));rows[i].value="";rows[i].help="Apply this factory profile when launching this game.";}
            else {rows[i].label=profiles.items[ch-CONFIG_PROFILE_COUNT].name;rows[i].value="";rows[i].help="Apply this named profile when launching this game. Bindings follow renames and are removed on deletion.";}
        }
        int kinds[1+CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];for(int i=0;i<count;i++)kinds[i]=UI_OPTION_ACTION;
        ui_draw_settings_options("Game stream profile",rows,kinds,count,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)selected=(selected+count-1)%count;if(key&DOWN_FLAG)selected=(selected+1)%count;
        if(key&A_FLAG) {
            if(!apply_game_profile(id,&profiles,choices[selected])){message(ICON_ERROR,"Game profile not saved","Check available storage. The previous file was preserved.");continue;}
            message(ICON_CHECK,"Game profile saved","Applies when this game is launched. Global stream settings are preserved.");return;
        }
    }
}
static void host_options_menu(void)
{
    int location=ui_location_enter("Host actions");
    int sel=0;
    for(;;) {
        struct ui_setting rows[8]={
            {"Refresh host","Check",cfg.host},
            {"Pair with host",server_ok && server.paired?"Paired":"Pairing required","Enter the PIN in Vibepollo or Sunshine."},
            {"Stop app",server.current_game?"Stop on PC":"Not running","Stops the app on the selected PC."},
            {"Unpair",server_ok && server.paired?"Remove pairing":"Forget host",
                server_ok && server.paired?"Forget this console on this host.":"PC offline or unpaired: removes the saved PC from this console. Certificates are preserved."},
            {"Wake PC","Send packet","Requires PC firmware, network adapter and power settings that support Wake-on-LAN."},
            {"Host MAC","Edit","Set a valid host MAC first."},
            {"Host settings","Open","Nickname, default host, automatic wake and removal."},
            {"Connection diagnosis","Open","Review availability, pairing and recommended checks."}
        };
        ui_draw_settings_page("Host actions",rows,8,sel);ui_present();int key=wait_button();
        if((key&B_FLAG) || tab_key(key,UI_SETTINGS)){ui_location_restore(location);return;}
        if(key&UP_FLAG)sel=(sel+7)%8;if(key&DOWN_FLAG)sel=(sel+1)%8;
        if(!(key&(A_FLAG|PLAY_FLAG)))continue;
        if(!cfg.host[0]) {message(ICON_INFO,"Choose a host","Press Y on Home to choose or add a host.");continue;}
        if(sel==0)refresh_server();
        else if(sel==1) {if(server_ok && !server.paired){do_pair();if(task_was_cancelled)continue;}refresh_server();}
        else if(sel==4)wake_host();
        else if(sel==5)edit_host_mac();
        else if(sel==6)manage_host();
        else if(sel==7)connection_diagnosis_menu();
        else {
            bool ok=false;
            /* Discovery already knows an offline PC: forget it at once instead of waiting for a connect timeout. */
            int saved_index=selected_host_index();
            bool known_offline=saved_index>=0 && !hosts.hosts[saved_index].online && discovery_round>=2;
            if(sel==3 && !server_ok && !known_offline){refresh_server();if(task_was_cancelled)continue;}
            else if(server_ok && server.paired)refresh_server();
            if(!server_ok || !server.paired) {
                /* Unpair needs the PC; an offline/unpaired saved PC can still be forgotten locally. */
                if(sel==3){if(forget_selected_host()){ui_location_restore(location);return;}continue;}
                message(ICON_INFO,"Host unavailable","Connect and pair with this host first.");continue;
            }
            run_busy(sel==2?"Quitting app":"Unpairing",NULL,sel==2?quit_task:unpair_task,&ok);
            if(!ok)message(ICON_ERROR,"Host request failed",gs_error());
            refresh_server();
        }
    }
}
/* Details/context stays explicit; A on Home never opens it as an intermediate step. */
static bool host_details(void)
{
    int sel=0,location=ui_location_enter("Host details");
    for(;;) {
        int index=selected_host_index();const struct cached_host *saved=index>=0?hosts.hosts+index:NULL;
        bool current=server_ok && (!cfg.host_uuid[0] || wake_identity(cfg.host_uuid,server.uuid));
        char last_seen[48]="Unavailable";if(saved && saved->last_seen) {
            time_t t=saved->last_seen;struct tm *utc=gmtime(&t);if(utc)strftime(last_seen,sizeof(last_seen),"%Y-%m-%d %H:%M UTC",utc);
        }
        char permissions[96];
        if(current && server.metadata.caps.permissions)snprintf(permissions,sizeof(permissions),"%s / %s / %s",
            server.metadata.caps.app_list?"List Apps":"No List Apps",server.metadata.caps.app_launch?"Launch Apps":"No Launch Apps",
            server.metadata.caps.permission_mask&GS_PERM_CONTROLLER?"Controller":"No Controller");
        else snprintf(permissions,sizeof(permissions),"Not advertised");
        char limiter[96]="Not advertised";
        if(current && server.metadata.caps.frame_limiter) {
            const struct gs_capabilities *c=&server.metadata.caps;
            if(!c->frame_limiter_enabled)snprintf(limiter,sizeof(limiter),"Off");
            else if(c->frame_limit_millihz)snprintf(limiter,sizeof(limiter),"%.2f FPS cap (%d Hz class)",c->frame_limit_millihz/1000.0,gs_refresh_class(c->frame_limit_millihz/1000.0));
            else snprintf(limiter,sizeof(limiter),"Enabled / Automatic");
        }
        const char *software=current?gs_host_type_name(server.metadata.type):"Unavailable";
        if(current && server.metadata.type==GS_HOST_UNKNOWN && server.metadata.caps.permissions)software="Apollo-compatible host";
        struct ui_setting rows[]={
            {"Play / Connect",current?(server.paired?"Ready":"Pair first"):"Check host","Connect using the saved server identity."},
            {"Name",host_display_name(),NULL},
            {"Software",software,"Capability fields, rather than branding, select optional extensions."},
            {"Version",current && server.metadata.software_version[0]?server.metadata.software_version:"Not advertised","The protocol version is separate from the host software release."},
            {"Status",current?"Online":"Offline",NULL},
            {"Pairing",current?(server.paired?"Paired":"Pairing required"):saved && saved->pairing_saved?"Previously paired":"Unknown","Offline status does not remove this console's credentials."},
            {"Last known IP",cfg.host,"Advanced network endpoint. Automatic rediscovery is the normal path."},
            {"Last seen",last_seen,NULL},
            {"Server identity",cfg.host_uuid[0]?cfg.host_uuid:"Legacy / unavailable",NULL},
            {"Protocol",current?server.app_version:"Unavailable",NULL},
            {"Client permissions",permissions,"Enable Launch Apps or Controller Input for this client on the PC when denied."},
            {"Virtual display",current && server.metadata.caps.virtual_display?(server.metadata.caps.virtual_display_ready?"Ready":"Driver not ready"):"Not advertised","Uses the requested stream size/FPS. Host display configuration stays on the PC."},
            {"Host frame limiter",limiter,"Advertised host configuration; this is not a measured or negotiated stream rate."},
            {"Discovery",cfg.mdns_discovery?"Automatic":"Off",NULL},
            {"Connection test","Run","Bounded endpoint validation and same-identity LAN recovery."},
            {"Host actions","Open","Wake, rename, pair, forget or change advanced host settings."}};
        int kinds[16];for(int i=0;i<16;i++)kinds[i]=UI_OPTION_INFO;kinds[0]=kinds[14]=UI_OPTION_ACTION;kinds[15]=UI_OPTION_OPEN;
        ui_draw_settings_options("Host details",rows,kinds,16,sel);ui_present();
        int key=wait_button();if((key&B_FLAG)||tab_key(key,UI_HOME)){ui_location_restore(location);return false;}
        if(key&UP_FLAG)sel=(sel+15)%16;if(key&DOWN_FLAG)sel=(sel+1)%16;
        if(key&A_FLAG) {if(sel==0){ui_location_restore(location);return true;}if(sel==14)refresh_server();if(sel==15)host_options_menu();}
    }
}
static bool forget_selected_host(void)
{
    int index=selected_host_index();if(index<0)return false;
    int choice=0;struct ui_setting rows[]={{"Cancel","Back",NULL},{"Forget host",host_display_name(),"Removes the saved host. Client credentials and other paired PCs are preserved."}};
    for(;;){ui_draw_settings_page("Forget host?",rows,2,choice);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;if(key&(UP_FLAG|DOWN_FLAG))choice=!choice;
        if(key&A_FLAG){if(!choice)return false;break;}}
    memmove(hosts.hosts+index,hosts.hosts+index+1,(hosts.count-index-1)*sizeof(hosts.hosts[0]));hosts.count--;
    cfg.host[0]=cfg.host_uuid[0]=0;server_ok=false;gs_server_free(&server);memset(&server,0,sizeof(server));clear_apps();
    save_hosts();bool saved=config_save(&cfg);
    if(!saved || host_cache_save_failed)message(ICON_ERROR,"Host removed for this session","Could not persist the removal. Check storage.");
    return true;
}
static bool recover_host_ui(void)
{
    while(!server_ok && !task_was_cancelled && !task_start_failed && cfg.host[0]) {
        char title[128];snprintf(title,sizeof(title),ui_translate("%s unavailable"),host_display_name());
        connection_note("CHECKING_HOST",connection_identity_failed || connection_uuid_changed?
            "HOST_IDENTITY_CHANGED":"HOST_UNREACHABLE");
        ui_draw_host_failure(title,connection_identity_failed?
            "This PC's saved certificate could not be verified. Open diagnostics to repair the connection.":
            connection_uuid_changed?"This address belongs to a different PC. Check the PC in Computers.":
            "Check that your PC and console are on the same network and the streaming software is running.");ui_present();
        int key=wait_button();if(key&B_FLAG)return false;
        if(key&X_FLAG){connection_diagnosis_menu();continue;}
        if(key&Y_FLAG){if(forget_selected_host())return false;continue;}
        if(key&A_FLAG)refresh_server(); /* A new attempt requires an explicit user action. */
        if(server_ok)return true;
    }
    return server_ok;
}
static void home_connect(bool open_library)
{
    if(!cfg.host[0]) {easy_connect();return;}
#ifdef _XBOX
    if(open_library && !server_ok) {
        int saved=app_catalog_load(host_key(),apps,MAX_APPS);
        if(saved>0){app_count=saved;app_list_cache_store(&app_cache,host_key(),plat_now_ms());
            art_sync_views();app_menu();return;}
    }
#endif
    if(!require_identity())return;
    if(!server_ok){int i=selected_host_index();if(i>=0 && hosts.hosts[i].auto_wake && !wake_host())return;refresh_server();}
    if(!server_ok && !recover_host_ui())return;
    if(server_ok && !server.paired) {do_pair();if(task_was_cancelled || !server.paired)return;refresh_server();}
    if(server_ok && server.paired) {
        if(server.current_game && !open_library)stream(server.current_game,app_name(server.current_game)?app_name(server.current_game):"Running app");
        else app_menu();
    }
}
/* Easy Connect: when exactly one PC answered serverinfo during this search,
 * select it as if A were pressed on it. Waits briefly so a second PC that
 * answers moments later still produces a choice. Returns its host index or -1. */
static int easy_connect_auto_row(int advertised_count,bool searching,uint32_t now,uint32_t *single_since)
{
    int found=-1,count=0;
    for(int i=0;i<hosts.count;i++)if(hosts.hosts[i].online){count++;found=i;}
    if(count!=1 || (advertised_count && searching)){*single_since=0;return -1;}
    if(!*single_since)*single_since=now?now:1;
    if(searching && now-*single_since<1500u)return -1;
    return found;
}
static bool choose_pc(int page,bool guided)
{
    int location=ui_location_enter(guided?"Easy Connect":"Hosts");
    int sel=0;bool dirty=true;
    bool auto_pick=guided;uint32_t single_since=0;
    struct mdns_candidate advertised[MDNS_MAX];
    int advertised_count=0;
    uint32_t next_candidates=0,backdrop_frame=0;
    next_discovery=0;discovery_round=0;next_socket_retry=0;
    for(int i=0;i<32;i++)attempts[i].used=false;
    for(;;) {
        if(navigation_pending>=0){discovery_pause();ui_location_restore(location);return false;}
        if(wallpaper_load_poll())dirty=true;
        if(discovery_tick())dirty=true;
        uint32_t now=plat_now_ms();
        if(!next_candidates || (int32_t)(now-next_candidates)>=0) {
            struct mdns_candidate current[MDNS_MAX];
            int found=cfg.mdns_discovery?mdns_candidates(&dns,current,MDNS_MAX):0;
            for(int i=0;i<found;) {
                bool saved=false;
                for(int j=0;j<hosts.count;j++)if(!strcmp(current[i].ip,hosts.hosts[j].ip) &&
                    current[i].port==hosts.hosts[j].port)saved=true;
                if(saved)memmove(current+i,current+i+1,(--found-i)*sizeof(current[0]));
                else i++;
            }
            if(found!=advertised_count || memcmp(advertised,current,found*sizeof(current[0]))) {
                memcpy(advertised,current,found*sizeof(current[0]));
                advertised_count=found;
                dirty=true;
            }
            next_candidates=now+250;
        }
        if(dirty || (ui_effects_enabled() && hub_background_pending() && now-backdrop_frame>=16u)) {
            backdrop_frame=now;
            int total=hosts.count+advertised_count;
            if(sel>total+1)sel=total+1;
            struct ui_setting rows[HOST_CACHE_MAX+MDNS_MAX+2];char names[HOST_CACHE_MAX][96];
            char endpoints[MDNS_MAX][32];
            for(int i=0;i<hosts.count;i++) {
                const struct cached_host *h=hosts.hosts+i;
                snprintf(names[i],sizeof(names[i]),"%s%s",i==selected_host_index()?"*  ":"",h->alias[0]?h->alias:h->name[0]?h->name:h->ip);
                rows[i].label=names[i];rows[i].value=h->online?(h->paired?"Online / Paired":"Online / Unpaired"):"Offline";
                rows[i].help=h->ip;
            }
            for(int i=0;i<advertised_count;i++) {
                snprintf(endpoints[i],sizeof(endpoints[i]),"%s:%u",advertised[i].ip,(unsigned)advertised[i].port);
                rows[hosts.count+i].label=advertised[i].name[0]?advertised[i].name:endpoints[i];
                rows[hosts.count+i].value="Discovered";
                rows[hosts.count+i].help=endpoints[i];
            }
            rows[total].label="+ Add host manually";rows[total].value="Open";rows[total].help="A: IP address. X: computer name.";
            rows[total+1].label=guided?"Connection diagnostics":"Host actions";rows[total+1].value="Open";rows[total+1].help=NULL;
            ui_draw_hosts(rows,total+2,sel,page,cfg.mdns_discovery);ui_present();dirty=false;
        }
        int key=input_menu_pressed();
        if(key)auto_pick=false; /* any button: the user drives the list */
        else if(auto_pick) {
            bool searching=cfg.mdns_discovery && (discovery_round<3 || (int32_t)(now-next_discovery)<0);
            int only=easy_connect_auto_row(advertised_count,searching,now,&single_since);
            if(only>=0){auto_pick=false;sel=only;key=A_FLAG;plat_log("[EASY_CONNECT] auto-selected the only PC found\n");}
        }
        if(!key){
#ifdef _XBOX
            if(ui_focus_tick(plat_now_ms()) || gfx_ui_present_pending())ui_present();
#endif
            plat_sleep_ms(12);continue;
        }
        if((key&B_FLAG)||tab_key(key,UI_PAGE_COUNT)){discovery_pause();ui_location_restore(location);return false;}
        if(key&UP_FLAG)sel=sel>0?sel-1:0;
        if(key&DOWN_FLAG)sel=sel<hosts.count+advertised_count+1?sel+1:sel;
        if(key&Y_FLAG) {
            next_discovery=0;discovery_round=0;next_socket_retry=0;
            for(int i=0;i<32;i++)attempts[i].used=false;
        }
        dirty=true;
        if(!(key&(A_FLAG|X_FLAG)))continue;
        discovery_pause();
        if(sel<hosts.count) {
            if(!(key&X_FLAG) && !require_identity())continue;
            const char *ip=hosts.hosts[sel].ip;
            if(strcmp(cfg.host,ip) || strcmp(cfg.host_uuid,hosts.hosts[sel].uuid)){snprintf(cfg.host,sizeof(cfg.host),"%s",ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[sel].uuid);config_save(&cfg);clear_apps();server_ok=false;}
            if(key&X_FLAG){manage_host();dirty=true;continue;}
            refresh_server();
            bool proceed=guided && (server_ok || recover_host_ui());
            ui_location_restore(location);return guided?proceed:server_ok;
        }
        int discovered=sel-hosts.count;
        if(discovered<advertised_count) {
            if(!require_identity())continue;
            struct config before=cfg;
            snprintf(cfg.host,sizeof(cfg.host),"%s",advertised[discovered].ip);cfg.host_uuid[0]=0;
            server_ok=false;
            refresh_server_at(advertised[discovered].port,false);
            if(!server_ok) {
                cfg=before;
                if(!task_was_cancelled)connection_alert("PC unavailable",
                    "Check that your PC and console are on the same network and the streaming software is running.",server_error);
            }
            if(server_ok)clear_apps();
            ui_location_restore(location);return server_ok;
        }
        if(discovered==advertised_count) {
            char address[64];snprintf(address,sizeof(address),"%s",cfg.host);
            bool entered=false;
#ifdef _XBOX
            if(key&X_FLAG)entered=run_smart_keyboard(SK_MODE_TEXT,address,sizeof(address),
                "Computer name","Enter the PC name shown in Windows or your streaming software.");
            else
#endif
            entered=edit_ip(address,sizeof(address));
            if(entered && address[0] && require_identity()) {
                struct config before=cfg;
                snprintf(cfg.host,sizeof(cfg.host),"%s",address);cfg.host_uuid[0]=0;
                server_ok=false;
                refresh_server_at(host_port(address),false);
                if(!server_ok) {
                    cfg=before;
                    if(!task_was_cancelled)connection_alert("PC unavailable",
                        "Check the computer name or use its IP address.",server_error);
                } else clear_apps();
                ui_location_restore(location);return server_ok;
            }
        } else if(guided)connection_diagnosis_menu();else host_options_menu();
    }
}

static void hosts_menu(int page)
{
    choose_pc(page,false);
}

static void easy_connect(void)
{
    if(!choose_pc(UI_HOME,true))return;
    connection_note("CHECKING_HOST","OK");
    if(!server.paired) {
        do_pair();
        if(task_was_cancelled || !server.paired)return;
    }
    app_menu();
}
/* Cold network operation: only on host change, newly online host or return
 * from a session. Home never validates a game against another host's library. */
static void home_sync_apps(void)
{
    discovery_pause();
    refresh_server();
    if(server_ok && server.paired) {
        int count=-1;artwork_refresh_apps("Loading apps",&count);
        if(count>=0)app_count=count;
    }
}
/* Schedule only the small set actually shown on Home, through the same worker. */
static void art_home_update(int selected,int resume_id,const int *recent_ids,int count)
{
    art_pause(false);
    if(!server_ok || !server.paired || !app_count)return;
    static int map[9],previous[9],n,version=-1,library_count;
    static char host[96];int ids[9]={0},focus=0;
    ids[0]=resume_id;for(int i=0;i<count && i<8;i++)ids[i+1]=recent_ids[i];
    if(version!=art_version || library_count!=app_count || strcmp(host,host_key()) || memcmp(ids,previous,sizeof(ids))) {
        n=0;version=art_version;library_count=app_count;memcpy(previous,ids,sizeof(ids));snprintf(host,sizeof(host),"%s",host_key());
        for(int i=0;i<9;i++)if(ids[i]>0) {
            bool duplicate=false;for(int j=0;j<n;j++)if(apps[map[j]].id==ids[i])duplicate=true;
            if(duplicate)continue;
            for(int j=0;j<app_count;j++)if(apps[j].id==ids[i]){map[n++]=j;break;}
        }
    }
    for(int i=0;i<n;i++)if(apps[map[i]].id==selected)focus=i;
    if(n){art_loader_start();art_update(map,n,focus,0);}
}
static void home_search(void)
{
    char query[64];snprintf(query,sizeof(query),"%s",library_query[0]?library_query:" ");
    if(edit_search_query(query)){
        if(!strcmp(query," "))query[0]=0;
        snprintf(library_query,sizeof(library_query),"%s",query);
        home_connect(true);
    }
}
/* ------------------------------------------------------------ Host Hub */
static int hub_status_of(const struct cached_host *h)
{
    int net=plat_network_state();
    if(net==PLAT_NET_DISCONNECTED)return DS_STATUS_NO_NETWORK;
    if(net==PLAT_NET_INITIALIZING)return DS_STATUS_CONNECTING;
    if(probe_thread && !strcmp(probe.ip,h->ip))return DS_STATUS_CONNECTING;
    if(!h->online)return DS_STATUS_OFFLINE;
    return h->paired?DS_STATUS_ONLINE:DS_STATUS_PAIRING;
}
static const char *hub_host_name(const struct cached_host *h)
{
    return h->alias[0]?h->alias:h->name[0]?h->name:h->ip;
}
/* Builds hosts + pair card; returns a signature so unchanged lists skip work. */
static int hub_candidate_key(const struct mdns_candidate *pc)
{
    char endpoint[40];
    snprintf(endpoint,sizeof(endpoint),"mdns:%s:%u",pc->ip,(unsigned)pc->port);
    return hub_key(endpoint);
}

static uint32_t hub_build_cards(struct hub_card *cards,int *count,
                               struct mdns_candidate *advertised,int *advertised_count)
{
    uint32_t sig=2166136261u;int n=0;
    for(int i=0;i<hosts.count && n<HUB_MAX_CARDS-1;i++) {
        const struct cached_host *h=hosts.hosts+i;
        struct hub_card *c=cards+n++;
        c->key=hub_key(h->uuid[0]?h->uuid:h->ip);c->kind=HUB_CARD_HOST;c->status=hub_status_of(h);
        c->is_default=h->is_default;c->name=hub_host_name(h);c->detail=h->ip;
        sig=(sig^(uint32_t)c->key)*16777619u;sig=(sig^(uint32_t)(c->status+1))*16777619u;
        for(const char *p=c->name;*p;p++)sig=(sig^(unsigned char)*p)*16777619u;
    }
    *advertised_count=0;
    if(cfg.mdns_discovery && mdns_ready && plat_network_state()==PLAT_NET_CONNECTED) {
        struct mdns_candidate candidates[MDNS_MAX];
        int found=mdns_candidates(&dns,candidates,MDNS_MAX);
        for(int i=0;i<found && n<HUB_MAX_CARDS-1;i++) {
            const struct mdns_candidate *pc=candidates+i;
            bool cached=false;
            for(int j=0;j<hosts.count;j++)
                if(!strcmp(pc->ip,hosts.hosts[j].ip) && pc->port==hosts.hosts[j].port){cached=true;break;}
            if(cached)continue;
            struct mdns_candidate *entry=&advertised[(*advertised_count)++];
            *entry=*pc;
            struct hub_card *c=&cards[n++];
            c->key=hub_candidate_key(entry);c->kind=HUB_CARD_HOST;c->status=DS_STATUS_PAIRING;
            c->is_default=false;c->name=entry->name[0]?entry->name:entry->ip;c->detail=entry->ip;
            sig=(sig^(uint32_t)c->key)*16777619u;
            for(const char *p=c->name;*p;p++)sig=(sig^(unsigned char)*p)*16777619u;
        }
    }
    cards[n].key=HUB_PAIR_KEY;cards[n].kind=HUB_CARD_PAIR;cards[n].status=0;cards[n].is_default=false;cards[n].name=NULL;cards[n].detail=NULL;n++;
    *count=n;return sig^(uint32_t)n;
}
static int hub_host_for_key(int key)
{
    for(int i=0;i<hosts.count;i++)if(hub_key(hosts.hosts[i].uuid[0]?hosts.hosts[i].uuid:hosts.hosts[i].ip)==key)return i;
    return -1;
}
static void hub_select_host(int index)
{
    const struct cached_host *h=hosts.hosts+index;
    if(strcmp(cfg.host,h->ip) || strcmp(cfg.host_uuid,h->uuid)) {
        snprintf(cfg.host,sizeof(cfg.host),"%s",h->ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",h->uuid);
        config_save(&cfg);clear_apps();server_ok=false;
    }
}
static void hub_restart_discovery(void)
{
    next_discovery=0;discovery_round=0;next_socket_retry=0;
    for(int i=0;i<32;i++)attempts[i].used=false;
}
/* Per-visit UI performance summary (prep = CPU command recording). */
struct hub_perf {uint32_t frames,inputs,prep[256],present[256],cadence[256],latency[64];uint32_t last_present,started;bool reported;};
static uint32_t hub_pct(uint32_t *v,uint32_t n,int pct)
{
    if(!n)return 0;if(n>256)n=256;
    uint32_t tmp[256];memcpy(tmp,v,n*sizeof(uint32_t));
    for(uint32_t i=1;i<n;i++){uint32_t x=tmp[i];int j=(int)i-1;while(j>=0 && tmp[j]>x){tmp[j+1]=tmp[j];j--;}tmp[j+1]=x;}
    uint32_t k=(n*(uint32_t)pct+99)/100;return tmp[k?k-1:0];
}
static void hub_perf_report(struct hub_perf *p)
{
    if(p->reported || p->frames<30)return;p->reported=true;
    struct ui_memory_info mem;ui_draw_memory(&mem);
    uint32_t n=p->frames<256?p->frames:256,li=p->inputs<64?p->inputs:64;
    cl_log("[HUB] frames=%u prep_us p50=%u p95=%u p99=%u present_us p50=%u p95=%u p99=%u cadence_us p50=%u p95=%u p99=%u max=%u draw_calls=%u batched=%u gpu_kb=%u\n",
        p->frames,hub_pct(p->prep,n,50),hub_pct(p->prep,n,95),hub_pct(p->prep,n,99),
        hub_pct(p->present,n,50),hub_pct(p->present,n,95),hub_pct(p->present,n,99),
        hub_pct(p->cadence,n,50),hub_pct(p->cadence,n,95),hub_pct(p->cadence,n,99),hub_pct(p->cadence,n,100),
        mem.draw_calls,mem.batched_commands,mem.gpu_bytes/1024u);
    if(li)cl_log("[HUB] input_to_present_us p50=%u p95=%u max=%u n=%u\n",hub_pct(p->latency,li,50),hub_pct(p->latency,li,95),hub_pct(p->latency,li,100),li);
    log_present_stats("hub");
}
static bool hub_crt_output(void)
{
#ifdef _XBOX
    return plat_crt_output_status()==1;
#else
    return false;
#endif
}
static uint32_t hub_return_ms;
static void hub_connect_new_pc(const char *address,unsigned short port)
{
    if(!require_identity())return;
    struct config before=cfg;
    snprintf(cfg.host,sizeof(cfg.host),"%s",address);cfg.host_uuid[0]=0;
    refresh_server_at(port,false);
    if(!server_ok) {
        cfg=before;
        if(!task_was_cancelled)connection_alert("PC unavailable",
            "Check that your PC and console are on the same network and the streaming software is running.",server_error);
        return;
    }
    clear_apps();
    home_connect(true);
}

static void host_hub_menu(int layout)
{
    static struct host_hub hub;static bool hub_ready;
    struct hub_card cards[HUB_MAX_CARDS];int card_count=0;uint32_t card_sig=0;bool have_cards=false;
    struct mdns_candidate advertised[MDNS_MAX];int advertised_count=0;
    bool follow_first_pc=true;
    struct hub_view view;memset(&view,0,sizeof(view));
    struct hub_perf perf;memset(&perf,0,sizeof(perf));
    char clock_text[8]="";time_t last_minute=-1;uint32_t status_checked=0,pending_input_us=0;
#ifndef _XBOX
    uint32_t last_frame_ms=0;
#endif
    bool dirty=true;
#ifdef _XBOX
    uint32_t home_entered_ms=plat_now_ms();unsigned frames_rendered=0;bool boot_notified=false;
#endif
    if(!hub_ready){hub_init(&hub);hub_ready=true;
        /* First visit: focus the active host (never activates it). */
        int i=selected_host_index();if(i>=0){hub.focus.key=hub_key(hosts.hosts[i].uuid[0]?hosts.hosts[i].uuid:hosts.hosts[i].ip);}}
    ui_set_page(UI_HOME);
    perf.started=plat_now_ms();
    for(;;) {
        if(app_exit_pending || cfg.home_layout!=layout){hub_perf_report(&perf);return;}
        if(wallpaper_load_poll())dirty=true;
        uint32_t now=plat_now_ms();
        bool crt_out=hub_crt_output();ui_set_frame_crt(crt_out);
        struct ui_frame frame;ui_hub_frame(&frame,crt_out);
        struct ui_motion_policy policy=ui_motion_policy_make(ui_motion_enabled(),ui_effects_enabled());
        if(navigation_pending>=0) {
            int page=navigation_pending;navigation_pending=-1;cl_log("[HUB] navigate page=%d\n",page);discovery_pause();
            if(page==UI_LIBRARY)home_connect(true);
            else if(page==UI_STREAM){settings_initial_group=SETTINGS_STREAM;settings_menu();}
            else if(page==UI_SETTINGS)settings_menu();
            else if(page==UI_PAGE_COUNT){} /* merged: the Hub is the PCs screen */
            ui_set_page(UI_HOME);dirty=true;next_discovery=0;hub_return_ms=plat_now_ms();
            if(navigation_pending>=0)continue;
        }
        if(discovery_tick())dirty=true;
        int net=plat_network_state();
        bool searching=cfg.mdns_discovery && net!=PLAT_NET_DISCONNECTED &&
            (net==PLAT_NET_INITIALIZING || discovery_round<3 ||
             (int32_t)(now-next_discovery)<0 || probe_thread!=NULL);
        if(view.network_state!=net || view.discovering!=searching)dirty=true;
        if(!have_cards || now-status_checked>=100u) {
            status_checked=now;
            time_t minute=time(NULL)/60;
            if(minute!=last_minute){last_minute=minute;time_t t=time(NULL);struct tm *lt=localtime(&t);
                if(lt)snprintf(clock_text,sizeof(clock_text),"%02d:%02d",lt->tm_hour,lt->tm_min);dirty=true;}
            uint32_t sig=hub_build_cards(cards,&card_count,advertised,&advertised_count);
            if(!have_cards || sig!=card_sig) {
                if(follow_first_pc && card_count>1 && hub_selected_key(&hub)==HUB_PAIR_KEY)
                    hub.focus.key=cards[0].key;
                card_sig=sig;have_cards=true;hub_sync(&hub,cards,card_count,&frame,now,&policy);dirty=true;
            }
        }
#ifdef _XBOX
        if(ui_toast_tick(now))dirty=true;
        bool repaint=gfx_ui_present_pending();
#else
        bool repaint=(hub_background_animating(&policy) || hub_background_pending()) &&
            (uint32_t)(now-last_frame_ms)>=33u;
#endif
        bool animating=hub_tick(&hub,now,&policy);
        bool pulsing=false;
        {int s=hub_selected(&hub);if(s>=0 && s<card_count && cards[s].status==DS_STATUS_CONNECTING && policy.motion)pulsing=true;}
#ifdef _XBOX
        if(repaint && !dirty && !animating && !pulsing)ui_present();
#else
        if(repaint)dirty=true;
#endif
        if(dirty || animating || pulsing) {
#ifndef _XBOX
            last_frame_ms=now;
#endif
            view.cards=cards;view.count=card_count;view.network_state=net;
            view.network_text=plat_console_ip();view.clock=clock_text[0]?clock_text:NULL;
            view.discovering=searching;
            hub_background_attach(&view);
            uint64_t t0=perf_clock();
            plat_milestone(MS_MENU_DRAW);
            ui_draw_host_hub(&hub,&view,cfg.ui_theme,hub_crt_output(),now);
            uint64_t t1=perf_clock();
            ui_present();
            uint64_t t2=perf_clock();
            if(hub_return_ms){cl_log("[HUB] return_first_frame_ms=%u\n",plat_now_ms()-hub_return_ms);hub_return_ms=0;}
            plat_milestone(MS_MENU_PRESENTED);if(hosts.count)plat_milestone(MS_HOSTS_SHOWN);
            uint32_t slot=perf.frames%256u;
            perf.prep[slot]=(uint32_t)(t1-t0);perf.present[slot]=(uint32_t)(t2-t1);
            perf.cadence[slot]=perf.last_present?(uint32_t)(t2-perf.last_present):0;perf.last_present=(uint32_t)t2;
            if(pending_input_us){perf.latency[perf.inputs%64u]=(uint32_t)t2-pending_input_us;perf.inputs++;pending_input_us=0;}
            perf.frames++;dirty=false;
            if((uint32_t)(now-perf.started)>=15000u)hub_perf_report(&perf);
            if(stream_return_home){plat_shutdown_stage("Returned to Moonlight home screen\n");stream_return_home=false;}
#ifdef _XBOX
            if(frames_rendered++==0 && rng_ready && !have_identity && !identity_worker)
                identity_start(false);
#endif
        }
#ifdef _XBOX
        if(!boot_notified && frames_rendered>=1u && (uint32_t)(now-home_entered_ms)>=3000u){boot_notified=true;update_service_notify_healthy();}
#endif
        int key=input_menu_pressed();
        if(!key){plat_sleep_ms(animating||pulsing?2:8);continue;}
        follow_first_pc=false;
        pending_input_us=(uint32_t)perf_clock();
        if(tab_key(key,UI_HOME)){dirty=true;continue;}
        /* Y: stream quality (profile, resolution, FPS, bitrate). View: refresh. */
        if(key&Y_FLAG){discovery_pause();settings_initial_group=SETTINGS_STREAM;settings_menu();ui_set_page(UI_HOME);dirty=true;next_discovery=0;continue;}
        if(key&BACK_FLAG){hub_restart_discovery();dirty=true;continue;}
        struct hub_keys k;memset(&k,0,sizeof(k));
        k.dx=(key&LEFT_FLAG)?-1:(key&RIGHT_FLAG)?1:0;
        k.a=(key&A_FLAG)!=0;k.x=(key&X_FLAG)!=0;k.y=(key&Y_FLAG)!=0;k.b=(key&B_FLAG)!=0;
        int action=hub_input(&hub,k,&frame,now,&policy);
        dirty=true;
        if(action==HUB_REFRESH){hub_restart_discovery();continue;}
        if(action!=HUB_ACTIVATE && action!=HUB_OPTIONS)continue;
        int key_sel=hub_selected_key(&hub);
        discovery_pause();

        if(key_sel==HUB_PAIR_KEY) {
            /* Manual address entry is an explicit fallback from the carousel. */
            char ip[64];snprintf(ip,sizeof(ip),"%s",cfg.host);
            if(edit_ip(ip,sizeof(ip)))hub_connect_new_pc(ip,host_port(ip));
        } else {
            int index=hub_host_for_key(key_sel);
            if(index>=0) {
                hub_select_host(index);
                if(action==HUB_OPTIONS)host_options_menu();
                else home_connect(false);
            } else if(action==HUB_ACTIVATE) {
                for(int i=0;i<advertised_count;i++)if(hub_candidate_key(advertised+i)==key_sel) {
                    hub_connect_new_pc(advertised[i].ip,advertised[i].port);
                    break;
                }
            }
        }
        ui_set_page(UI_HOME);hub_restart_discovery();have_cards=false;status_checked=0;
    }
}

static void dashboard_menu(void)
{
    enum { DASH_NAV=4,DASH_RECENT=5,MAX_RECENT=8,MAX_ITEMS=DASH_RECENT+MAX_RECENT+4 };
    int sel=0,n=0,recent_count=0,shortcuts=DASH_NAV;
    int recent_ids[MAX_RECENT],recent_indices[MAX_RECENT];
    struct ui_app recent[MAX_RECENT],resume,featured;
    int resume_id=0,resume_index=-1,featured_id=0,featured_index=-1;
    char library_host[64]="";bool had_server=false;
    struct ui_menu_item items[MAX_ITEMS];
    bool data_dirty=true,anim_dirty=false,focus_seeded=false;int seen_art=-1;uint32_t focus_changed_ms=plat_now_ms();
    int art_last_sel=-2,art_last_recent=-1,art_last_feat=-1,art_last_ver=-1;uint32_t art_last_ms=0;
    struct ui_host h=host_view();char mode[100]="";struct ui_dashboard dashboard;memset(&dashboard,0,sizeof(dashboard));
#ifdef _XBOX
    int last_pads=-1;time_t last_minute=-1;uint32_t status_checked=0;char known_ip[16]="";
    uint32_t home_entered_ms=plat_now_ms();unsigned home_frames_rendered=0;bool boot_notified=false,first_home_input=false;
    uint32_t upd_rev=0;struct update_status upd_st;update_service_get_status(&upd_st);
    bool upd_toast_avail=false, upd_toast_restored=false;
    uint32_t upd_badge_until_ms=0;
    int upd_badge_seen_state=0, upd_badge_seen_build=-1;
#endif
    for(;;) {
        if(app_exit_pending || cfg.home_layout!=CONFIG_HOME_DASHBOARD)return;
        if(wallpaper_load_poll())data_dirty=true;
        art_drain();
        uint32_t now=plat_now_ms();
        if(!strcmp(library_host,cfg.host) && (sel!=art_last_sel || recent_count!=art_last_recent || featured_id!=art_last_feat || art_last_ver!=art_version || (uint32_t)(now-art_last_ms)>=100u)) {
            art_home_update(sel>=DASH_RECENT && sel<DASH_RECENT+recent_count?recent_ids[sel-DASH_RECENT]:featured_id,resume_id,recent_ids,recent_count);
            art_last_sel=sel;art_last_recent=recent_count;art_last_feat=featured_id;art_last_ver=art_version;art_last_ms=now;
        }
        if(seen_art!=art_version)data_dirty=true;
        if(navigation_pending>=0) {
            int page=navigation_pending;navigation_pending=-1;cl_log("[HUB] navigate page=%d\n",page);discovery_pause();
            if(page==UI_LIBRARY)home_connect(true);
            else if(page==UI_STREAM) {settings_initial_group=SETTINGS_STREAM;settings_menu();}
            else if(page==UI_SETTINGS)settings_menu();
            else if(page==UI_PAGE_COUNT)hosts_menu(UI_HOME);
            data_dirty=true;next_discovery=0;
            if(navigation_pending>=0)continue;
        }
        if(discovery_tick())data_dirty=true;
#ifdef _XBOX
        if(now-status_checked>=1000){status_checked=now;
            const char *current_ip=plat_console_ip();
            if(strcmp(known_ip,current_ip)) {
                snprintf(known_ip,sizeof(known_ip),"%s",current_ip);
                data_dirty=true;next_discovery=0;discovery_round=0;next_socket_retry=0;
            }
            int pads=input_connected_count();time_t minute=time(NULL)/60;
            if(pads!=last_pads || minute!=last_minute){last_pads=pads;last_minute=minute;data_dirty=true;}}
        if(update_service_poll(&upd_st,&upd_rev)) {
            const char *next_badge=upd_st.state==UPD_READY?"Update ready":
                                   upd_st.state==UPD_AVAILABLE?"Update available":NULL;
            if(!next_badge) {
                if(dashboard.update_badge){dashboard.update_badge=NULL;data_dirty=true;}
                upd_badge_until_ms=0;
            } else if((int)upd_st.state!=upd_badge_seen_state || upd_st.available_build!=upd_badge_seen_build) {
                upd_badge_seen_state=(int)upd_st.state;
                upd_badge_seen_build=upd_st.available_build;
                dashboard.update_badge=next_badge;
                upd_badge_until_ms=now+8000u;
                data_dirty=true;
            }
            if(upd_st.restored_notice && !upd_toast_restored) {
                upd_toast_restored=true;
                ui_toast_show(UI_TOAST_WARN,"Previous version restored.",now,4000u);
                update_service_clear_restored_notice();
                anim_dirty=true;
            } else if(upd_st.state==UPD_AVAILABLE && !upd_toast_avail) {
                upd_toast_avail=true;
                ui_toast_show(UI_TOAST_INFO,"Update available.",now,3200u);
                anim_dirty=true;
            }
        }
        if(dashboard.update_badge && upd_badge_until_ms && (int32_t)(now-upd_badge_until_ms)>=0) {
            dashboard.update_badge=NULL;
            upd_badge_until_ms=0;
            data_dirty=true;
        }
        if(ui_toast_tick(now))anim_dirty=true;
#endif
        if(ui_home_tick(now))anim_dirty=true;
        if(data_dirty) {
            int selected_shortcut=sel>=shortcuts?sel-shortcuts:-1;
            int selected_recent=sel>=DASH_RECENT && sel<DASH_RECENT+recent_count?recent_ids[sel-DASH_RECENT]:0;
            bool need_sync=strcmp(library_host,cfg.host)!=0 || (server_ok && !had_server) ||
                (stream_return_home && (!server_ok || app_count==0));
#ifdef _XBOX
            need_sync=need_sync && have_identity && (server_ok || stream_return_home);
#endif
            if(cfg.host[0] && need_sync) {
                home_sync_apps();snprintf(library_host,sizeof(library_host),"%s",cfg.host);
            } else if(cfg.host[0])snprintf(library_host,sizeof(library_host),"%s",cfg.host);
            had_server=server_ok;
            recent_count=0;
            int art_w,art_h;ui_art_size(&art_w,&art_h);
            if(!home_art.loaded) {
                uint64_t read_start=perf_enabled()?perf_clock():0;
                home_art_load(&home_art,art_w,art_h);
                if(read_start)perf_record(PERF_HOME_READ,perf_clock()-read_start);
            }
            int library_ids[MAX_APPS];for(int i=0;i<app_count;i++)library_ids[i]=apps[i].id;
            struct history_home_targets targets=history_home_select(&session_history,host_key(),library_ids,app_count,server_ok?server.current_game:0);
            resume_index=targets.resume;resume_id=resume_index>=0?apps[resume_index].id:0;
            memset(&resume,0,sizeof(resume));
            if(resume_index>=0) {
                resume.name=apps[resume_index].name;resume.art=app_art[resume_index];resume.generation=art_generation[resume_index];
                resume.running=server_ok && server.current_game==resume_id;
            }
            for(int i=0;i<targets.count;i++) {
                int index=targets.recent[i],id=apps[index].id;
                recent_ids[recent_count]=id;recent_indices[recent_count]=index;
                struct ui_app *a=recent+recent_count++;
                a->name=apps[index].name;a->art=app_art[index];a->generation=art_generation[index];
                a->running=server_ok && server.current_game==id;a->favorite=library_favorite_has(&favorites,host_key(),id);
            }
            /* Pin all current keys before replacing any thumbnail payload. */
            for(int i=0;i<HOME_ART_LIMIT;i++)home_art.entries[i].pinned=false;
            if(resume_id) {
                int slot=home_art_slot(&home_art,home_key(),resume_id);
                if(slot>=0)home_art.entries[slot].pinned=true;
            }
            for(int i=0;i<recent_count;i++) {
                int slot=home_art_slot(&home_art,home_key(),recent_ids[i]);
                if(slot>=0)home_art.entries[slot].pinned=true;
            }
            for(int i=0;i<recent_count;i++)if(!recent[i].art)
                recent[i].art=home_art_get(&home_art,home_key(),recent_ids[i],&recent[i].generation);
            if(resume_id) {
                if(!resume.art)resume.art=home_art_get(&home_art,home_key(),resume_id,&resume.generation);
            }
            memset(&featured,0,sizeof(featured));featured_id=0;featured_index=-1;
            if(server_ok && server.paired && server.current_game) {
                featured_id=server.current_game;featured_index=resume_index;
                if(resume_index>=0)featured=resume;
                else {featured.name=app_name(featured_id);if(!featured.name)featured.name=ui_translate("Running app");featured.running=true;}
            } else if(recent_count) {
                featured_id=recent_ids[0];featured_index=recent_indices[0];featured=recent[0];
            }
            static const char *navigation[]={"Home","Library","Computers","Settings"};
            for(int i=0;i<DASH_NAV;i++)set_item(items+i,navigation[i],NULL,ICON_INFO,true);
            set_item(items+DASH_NAV,featured_id && featured.running?"Continue stream":"Start playing",
                featured_id?featured.name:NULL,ICON_PLAY,true);
            for(int i=0;i<recent_count;i++)set_item(items+DASH_RECENT+i,recent[i].name,"Recent app",ICON_PLAY,true);
            shortcuts=DASH_RECENT+recent_count;
            if(!focus_seeded && featured_id){sel=DASH_NAV;focus_seeded=true;focus_changed_ms=now;}
            if(selected_shortcut>=0)sel=shortcuts+selected_shortcut;
            else if(selected_recent) {sel=DASH_RECENT;for(int i=0;i<recent_count;i++)if(recent_ids[i]==selected_recent)sel=DASH_RECENT+i;}
            h=host_view();
            set_item(items+shortcuts,"My Library",NULL,ICON_PLAY,true);
            set_item(items+shortcuts+1,"Stream Settings",NULL,ICON_MONITOR,true);
            if(session_history.count)set_item(items+shortcuts+2,"Recent Sessions",NULL,ICON_INFO,true);
            else if(server_ok && server.paired && server.current_game)
                set_item(items+shortcuts+2,"My Computers",NULL,ICON_MONITOR,true);
            else set_item(items+shortcuts+2,"Connect to PC",NULL,ICON_LINK,true);
            if(server_ok && server.paired && server.current_game) {
                set_item(items+shortcuts+3,"Stop app",h.running_app,ICON_STOP,true);
            } else {
                set_item(items+shortcuts+3,"My Computers",NULL,ICON_MONITOR,true);
            }
            n=shortcuts+4;
            if(sel>=n)sel=n-1;
            int selected_host=selected_host_index();if(selected_host>=0 && (hosts.hosts[selected_host].alias[0] || !h.name || !h.name[0]))h.name=hosts.hosts[selected_host].alias[0]?hosts.hosts[selected_host].alias:hosts.hosts[selected_host].name;
            bool std_16_9=(cfg.width==1920 && cfg.height==1080) || (cfg.width==1280 && cfg.height==720) ||
                (cfg.width==960 && cfg.height==540) || (cfg.width==854 && cfg.height==480);
            if(std_16_9)snprintf(mode,sizeof(mode),"%dp%d  \xE2\x80\xA2  %d Mbps",cfg.height,cfg.fps,cfg.bitrate_kbps/1000);
            else snprintf(mode,sizeof(mode),"%dx%d@%d  \xE2\x80\xA2  %d Mbps",cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps/1000);
            dashboard.profile=featured_id?game_profile_label(featured_id):selected_profile_name();
            dashboard.connection=mode;dashboard.recent=recent;dashboard.recent_count=recent_count;
            dashboard.resume=resume_id?&resume:NULL;dashboard.resume_id=resume_id;
            dashboard.featured=featured_id?&featured:NULL;dashboard.featured_id=featured_id;
#ifdef _XBOX
            ui_configure_layout(cfg.ui_layout,cfg.width,cfg.height);
#endif
        }
        bool drew=false;
        if(data_dirty || anim_dirty) {
            plat_milestone(MS_MENU_DRAW);ui_draw_dashboard(&h,items,n,sel,plat_console_ip(),&dashboard);ui_focus_tick(now);ui_present();
            plat_milestone(MS_MENU_PRESENTED);if(hosts.count)plat_milestone(MS_HOSTS_SHOWN);
            data_dirty=false;anim_dirty=false;seen_art=art_version;drew=true;
            if(stream_return_home) {plat_shutdown_stage("Returned to Moonlight home screen\n");stream_return_home=false;}
#ifdef _XBOX
            if(home_frames_rendered++==0) {
                startup_log("first Home frame submitted",plat_now_ms());
                if(rng_ready && !have_identity && !identity_worker)identity_start(false);
            }
            if(!boot_notified && home_frames_rendered>=1u && (uint32_t)(now-home_entered_ms)>=3000u) {
                boot_notified=true;
                update_service_notify_healthy();
            }
#endif
        }
#ifdef _XBOX
        else if(!boot_notified && home_frames_rendered>=1u && (uint32_t)(now-home_entered_ms)>=3000u) {
            boot_notified=true;
            update_service_notify_healthy();
        }
#endif
        if(cfg.ui_background==4 && (uint32_t)(now-focus_changed_ms)>=120u) {
            const struct ui_app *wall_app=sel>=DASH_RECENT && sel<DASH_RECENT+recent_count?
                recent+sel-DASH_RECENT:sel==DASH_NAV && featured_id?&featured:NULL;
            if(wall_app && ui_home_prepare_cover(home_key(),wall_app,now))anim_dirty=true;
            if(!wall_app)ui_home_cancel_prepare();
        }
        int key=input_menu_pressed();
        if(!key) {
            bool idle_anim=!drew && (ui_focus_tick(now)
#ifdef _XBOX
                || gfx_ui_present_pending()
#endif
            );
            if(idle_anim)ui_present();
            bool wall_settling=(cfg.ui_background==4 && (uint32_t)(now-focus_changed_ms)<200u);
            plat_sleep_ms((idle_anim || anim_dirty || wall_settling)?8:12);
            continue;
        }
        focus_seeded=true;
#ifdef _XBOX
        if(!first_home_input && home_frames_rendered) {
            first_home_input=true;
            plat_log("[STARTUP] Home first input received\n");
        }
#endif
        if(tab_key(key,UI_HOME)){data_dirty=true;continue;}
        int previous_sel=sel;
        if(key&UP_FLAG)sel=ui_dashboard_move_tiles(sel,0,-1,n,recent_count);
        if(key&DOWN_FLAG)sel=ui_dashboard_move_tiles(sel,0,1,n,recent_count);
        if(key&LEFT_FLAG)sel=ui_dashboard_move_tiles(sel,-1,0,n,recent_count);
        if(key&RIGHT_FLAG)sel=ui_dashboard_move_tiles(sel,1,0,n,recent_count);
        if(sel!=previous_sel){focus_changed_ms=now;ui_home_cancel_prepare();anim_dirty=true;}
        if(key&B_FLAG){if(sel!=0){sel=0;anim_dirty=true;}continue;}
        if(key&Y_FLAG) {home_search();data_dirty=true;continue;}
        if(!(key&(A_FLAG|X_FLAG|PLAY_FLAG)))continue;
        /* stream_once owns discovery drain and all launch preflight. */
        data_dirty=true;
        if(key&PLAY_FLAG){host_options_menu();continue;}
        bool play=(key&A_FLAG)!=0;
        if(sel<DASH_NAV) {
            if(!play)continue;
            if(sel==1)navigation_pending=UI_LIBRARY;
            else if(sel==2)hosts_menu(UI_HOME);
            else if(sel==3)navigation_pending=UI_SETTINGS;
        } else if(sel==DASH_NAV) {
            if(!featured_id){if(play)home_connect(true);continue;}
            char name[64];snprintf(name,sizeof(name),"%s",featured.name);
            if(key&X_FLAG)play=app_details_for(featured_id,name,featured_index);
            if(play)stream(featured_id,name);
        } else if(sel<shortcuts) {
            int i=sel-DASH_RECENT;
            int id=recent_ids[i],index=recent_indices[i];
            char name[64];snprintf(name,sizeof(name),"%s",recent[i].name);
            if(key&X_FLAG)play=app_details_for(id,name,index);
            if(play)stream(id,name);
        } else if(!play)continue;
        else if(sel==shortcuts)navigation_pending=UI_LIBRARY;
        else if(sel==shortcuts+1)navigation_pending=UI_STREAM;
        else if(sel==shortcuts+2) {
            if(session_history.count)history_menu();
            else if(server_ok && server.paired && server.current_game)hosts_menu(UI_HOME);
            else home_connect(false);
        }
        else if(sel==shortcuts+3) {
            if(server_ok && server.paired && server.current_game) {
                bool ok=false;
                run_busy("Stopping app",app_name(server.current_game),quit_task,&ok);
                if(ok){server.current_game=0;refresh_server();}
                else message(ICON_ERROR,"Couldn't stop app",gs_error());
            } else hosts_menu(UI_HOME);
        }
        if(host_cache_save_failed)message(ICON_INFO,"Host kept for this session","Could not save hosts.tsv. Check storage permissions.");
        next_discovery=0;
    }
}

/* Home: Dashboard or Host Hub. Re-enters only when the user switched layout. */
/* Let the menu use the themed background until the saved image is ready.
 * Only the UI thread publishes pixels and invalidates retained draw commands. */
struct wallpaper_job {
    uint32_t *pixels;
    int width,height;
    size_t bytes;
    uint32_t ms;
    bool scaled;
    volatile int done;
};
static struct wallpaper_job wallpaper_job;
static plat_thread *wallpaper_thread;
static bool wallpaper_discarded;

static void *wallpaper_task(void *arg)
{
    struct wallpaper_job *j=(struct wallpaper_job*)arg;
    uint32_t t0=plat_now_ms();
    char *encoded=storage_read("home-wallpaper.png",&j->bytes);
    if(encoded)j->pixels=wallpaper_decode((const unsigned char*)encoded,j->bytes,&j->width,&j->height);
    free(encoded);
    if(j->pixels) {
        uint32_t *prepared=ui_home_prepare_user_wallpaper(j->pixels,j->width,j->height);
        if(prepared){free(j->pixels);j->pixels=prepared;j->scaled=true;}
    }
    j->ms=plat_now_ms()-t0;
    plat_atomic_store(&j->done,1);
    return NULL;
}

static void wallpaper_load_start(void)
{
    memset(&wallpaper_job,0,sizeof(wallpaper_job));
    wallpaper_discarded=false;
    wallpaper_thread=plat_thread_start(wallpaper_task,&wallpaper_job);
    if(!wallpaper_thread)wallpaper_task(&wallpaper_job);
}

#ifdef _XBOX
static void wallpaper_load_discard(void)
{
    /* Keep an explicitly chosen image ahead of an older startup result. */
    wallpaper_discarded=true;
}
#endif

static bool wallpaper_load_poll(void)
{
    if(!plat_atomic_load(&wallpaper_job.done))return false;
    if(wallpaper_thread){plat_thread_join(wallpaper_thread);wallpaper_thread=NULL;}
    plat_atomic_store(&wallpaper_job.done,0);
    bool applied=wallpaper_job.pixels && !wallpaper_discarded;
    uint32_t t0=plat_now_ms();
    if(applied) {
        if(wallpaper_job.scaled)ui_home_apply_prepared_wallpaper(wallpaper_job.pixels);
        else ui_home_set_user_wallpaper(wallpaper_job.pixels,wallpaper_job.width,wallpaper_job.height);
    }
    if(wallpaper_job.bytes)cl_log("[STARTUP] wallpaper %u bytes %dx%d prepare=%u ms apply=%u ms loaded=%d\n",
        (unsigned)wallpaper_job.bytes,wallpaper_job.width,wallpaper_job.height,
        wallpaper_job.ms,plat_now_ms()-t0,applied);
    free(wallpaper_job.pixels);
    wallpaper_job.pixels=NULL;
    return applied;
}

static void wallpaper_load_stop(void)
{
    if(wallpaper_thread){plat_thread_join(wallpaper_thread);wallpaper_thread=NULL;}
    plat_atomic_store(&wallpaper_job.done,0);
    free(wallpaper_job.pixels);
    wallpaper_job.pixels=NULL;
}
static bool has_saved_pairing(void)
{
    for(int i=0;i<hosts.count;i++)if(hosts.hosts[i].pairing_saved)return true;
    return false;
}

static void main_menu(void)
{
    startup_hub=!has_saved_pairing();
    for(;;) {
        int layout=cfg.home_layout;
        bool use_hub=startup_hub || layout==CONFIG_HOME_HOST_HUB;
        ui_set_merged_hosts(use_hub);
        if(use_hub)host_hub_menu(layout);else dashboard_menu();
        startup_hub=false;
        if(app_exit_pending || cfg.home_layout==layout)return;
    }
}


/* ------------------------------------------------------------ startup */

void app_main(const struct config *startup_config)
{
    app_entered_ms=plat_now_ms();

#ifdef _XBOX
    aurora_direct_active=plat_direct_launch_read(&aurora_direct_data);
    if(aurora_direct_active)plat_direct_launch_stage("launch data delivered to app_main");
#endif
    if(startup_config)cfg=*startup_config;
    else config_load(&cfg);
    char *saved_hosts=storage_read("hosts.tsv",NULL);
    rng_ready=crypto_init();
    /* Fresh install (no saved PC): create the client certificate in the
     * background now so Easy Connect does not wait about a minute for RSA-2048. */
    if(rng_ready && !aurora_direct_active && !cfg.host[0] && !saved_hosts && !identity_worker)
        identity_start(true);
    {
        int rej_w=0,rej_h=0;const char *rej_reason=NULL;
        if(config_last_resolution_rejected(&rej_w,&rej_h,&rej_reason))
            cl_log("[RESOLUTION] stage=config_load rejected=%dx%d reason=%s\n",rej_w,rej_h,rej_reason?rej_reason:"unsupported");
    }
    art_persistent_enabled=cfg.artwork_cache_enabled;art_budget_mb=cfg.artwork_cache_mb;
#ifdef _XBOX
    if(!cfg.aurora_enabled || !cfg.aurora_direct_enabled)aurora_direct_active=false;
    plat_direct_launch_stage(aurora_direct_active?"direct launch enabled by settings":"normal mode after settings");
    if(!aurora_direct_active)plat_begin_video_prepare();
#endif
    {
        int effective=apply_ui_language();
        cl_log("[LANG] preference=%d effective=%d\n",cfg.language,effective);
    }
    ui_set_appearance(cfg.ui_background,cfg.ui_accent);ui_set_motion(cfg.ui_motion);ui_set_effects(cfg.ui_effects);ui_set_theme(cfg.ui_theme);ui_set_backdrop(cfg.ui_backdrop);ui_set_library_layout(cfg.library_layout);ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);
    gs_set_error_translator(ui_translate); /* host errors in the interface language */
    wallpaper_load_start(); /* decoded off the main thread during the splash */
    plat_fixup_config(&cfg);
    host_cache_decode(&hosts,saved_hosts);free(saved_hosts);
#ifdef _XBOX
    if(aurora_direct_active)plat_direct_launch_stage("saved hosts loaded");
#endif
    if(cfg.host_uuid[0])for(int i=0;i<hosts.count;i++)if(wake_identity(cfg.host_uuid,hosts.hosts[i].uuid)){snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[i].ip);break;}
    if(cfg.host[0]) {
        bool found=false;for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,cfg.host))found=true;
        if(!found) {struct cached_host h;memset(&h,0,sizeof(h));snprintf(h.ip,sizeof(h.ip),"%s",cfg.host);h.port=47989;host_cache_upsert(&hosts,&h);}
    } else if(hosts.count){snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[0].ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[0].uuid);}
#ifdef _XBOX
    if(aurora_direct_active) {
        bool open_home=aurora_direct_execute();
        aurora_direct_active=false;
        if(!open_home)plat_exit_to_dashboard();
    }
#endif
    char *saved_history=storage_read("sessions.tsv",NULL);history_decode(&session_history,saved_history);free(saved_history);
    char *saved_favorites=storage_read("favorites.tsv",NULL);library_favorites_decode(&favorites,saved_favorites);free(saved_favorites);
    errno=0;char *bindings_text=storage_read("game-bindings.tsv",NULL);int bindings_error=errno;bindings_decode(&game_bindings,bindings_text);if(!bindings_text && bindings_error!=ENOENT)game_bindings.read_only=true;free(bindings_text);
    if(profile_links_pending()) {
        struct user_profiles p;memset(&p,0,sizeof(p));config_profiles_load(&p);
        if(!profile_links_recover(&p,&game_bindings,&cfg))
            message(ICON_ERROR,"Profile not saved","Pending profile update could not be recovered. Check storage before managing profiles.");
    }
    for(int i=0;i<hosts.count;i++)if(hosts.hosts[i].is_default){snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[i].ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[i].uuid);break;}
    plat_diagnostics_configure(cfg.diagnostic_log);
    ui_set_exit_shortcut(cfg.quit_combo);
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);

#ifndef _XBOX
    require_identity();
#endif

#if defined(_XBOX) && defined(XDK_ENABLE_AUTO_LIVE_TEST) && XDK_ENABLE_AUTO_LIVE_TEST
    {
        char *bench_cfg = storage_read("auto-benchmark.once", NULL);
        if (bench_cfg != NULL) {
            free(bench_cfg);
            remove("game:\\moonlight\\auto-benchmark.once");
            plat_run_benchmark();
            plat_exit_to_dashboard();
            return;
        }
    }
    {
        char *auto_cfg = storage_read("auto-live-test.once", NULL);
        if (auto_cfg != NULL) {
            int duration_sec = 132;
            bool capture_arm = false;
            char *save = NULL, *line;
            remove("game:\\moonlight\\auto-live-test.once");
            cfg.diagnostic_log = true;
            cfg.session_report = true;
            cfg.stats_overlay = true;
            cfg.overlay_mode = 3;
            cfg.stream_profile = 0;
            cfg.user_profile[0] = 0;
            for (line = strtok_r(auto_cfg, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
                char *eq = strchr(line, '=');
                if (!eq) continue;
                *eq = '\0';
                {
                    char *k = line, *v = eq + 1;
                    size_t vl = strlen(v);
                    while (vl > 0 && (v[vl - 1] == '\r' || v[vl - 1] == ' ')) v[--vl] = '\0';
                    if (!strcmp(k, "duration_sec")) duration_sec = atoi(v);
                    else if (!strcmp(k, "width")) cfg.width = atoi(v);
                    else if (!strcmp(k, "height")) cfg.height = atoi(v);
                    else if (!strcmp(k, "fps")) cfg.fps = atoi(v);
                    else if (!strcmp(k, "bitrate_kbps")) cfg.bitrate_kbps = atoi(v);
                    else if (!strcmp(k, "vsync")) cfg.vsync = (atoi(v) != 0);
                    else if (!strcmp(k, "fast_decode")) cfg.fast_decode = (atoi(v) != 0);
                    else if (!strcmp(k, "gpu_post_deblock")) cfg.gpu_post_deblock = (atoi(v) != 0) ? 1 : 0;
                    else if (!strcmp(k, "diagnostic_log")) cfg.diagnostic_log = (atoi(v) != 0);
                    else if (!strcmp(k, "session_report")) cfg.session_report = (atoi(v) != 0);
                    else if (!strcmp(k, "stats_overlay")) cfg.stats_overlay = (atoi(v) != 0);
                    else if (!strcmp(k, "overlay_mode")) cfg.overlay_mode = atoi(v);
                    else if (!strcmp(k, "slice_count")) cfg.slice_count = atoi(v);
                    else if (!strcmp(k, "packet_size")) cfg.packet_size = atoi(v);
                    else if (!strcmp(k, "frame_pacing_mode")) cfg.frame_pacing_mode = atoi(v);
                    else if (!strcmp(k, "capture_arm")) capture_arm = (atoi(v) != 0);
                }
            }
            free(auto_cfg);
            if (capture_arm)
                storage_write("auto-capture.flag", "1\n", 2);
            plat_diagnostics_configure(cfg.diagnostic_log);
            perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
            auto_live_duration_ms = (uint32_t)(duration_sec > 0 ? duration_sec : 132) * 1000u;
            memset(&server, 0, sizeof(server));
            if (cfg.host[0] && require_identity() && gs_server_info(&server, cfg.host) && server.paired) {
                int count = gs_applist(&server, apps, MAX_APPS);
                int app_id = count > 0 ? apps[0].id : 0;
                const char *app_title = count > 0 ? apps[0].name : "Desktop";
                int i;
                for (i = 0; i < count; i++) {
                    if (_stricmp(apps[i].name, "Desktop") == 0) {
                        app_id = apps[i].id;
                        app_title = apps[i].name;
                        break;
                    }
                }
                if (app_id != 0) {
                    cl_log("[AUTO-LIVE] Starting Desktop stream (%dx%d@%d %dkbps fast=%d post=%d dur=%us)\n",
                           cfg.width, cfg.height, cfg.fps, cfg.bitrate_kbps,
                           cfg.fast_decode ? 1 : 0, cfg.gpu_post_deblock,
                           (unsigned)(auto_live_duration_ms / 1000u));
                    stream_session(app_id, app_title);
                    if (server.current_game != 0)
                        gs_quit(&server);
                    gs_server_free(&server);
                } else {
                    plat_log("[AUTO-LIVE] No apps returned by host\n");
                }
            } else {
                cl_log("[AUTO-LIVE] Host info/pairing failed (host=%s paired=%d)\n",
                       cfg.host, server.paired ? 1 : 0);
            }
            plat_exit_to_dashboard();
            return;
        }
    }
#endif

#ifdef _XBOX
    {uint32_t s0=plat_now_ms();update_service_init("game:\\",cfg.update_channel,cfg.auto_update_check);uint32_t s1=plat_now_ms();audio_menu_configure(cfg.menu_sounds,cfg.menu_volume);char tl[96];snprintf(tl,sizeof(tl),"[STARTUP] update_init=%u ms audio_init=%u ms\n",(unsigned)(s1-s0),(unsigned)(plat_now_ms()-s1));plat_log(tl);}
#endif
#ifdef _XBOX
    plat_finish_startup_splash();
#endif
    plat_log("[STARTUP] entering menu\n");main_menu();
    wallpaper_load_stop();
    if(identity_worker){plat_thread_join(identity_worker);identity_worker=NULL;}
    stop_art_loader(&art_worker);ui_cover_dispose(&art_cache);
#ifdef _XBOX
    update_service_shutdown();
    audio_menu_shutdown();
    if(app_exit_pending) {
        if(!config_save(&cfg))plat_log("[APP] Settings save failed before dashboard exit\n");
        plat_exit_to_dashboard();
    }
#endif
}
