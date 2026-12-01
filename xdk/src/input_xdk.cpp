#include <stdlib.h>
#include <stdio.h>
/*
 * Controllers through XInput: wired and wireless pads, up to four.
 * Disconnected ports are re-probed at most every 100 ms (polling empty XInput
 * ports at 250 Hz stalls the bus on Xbox 360), and the streaming input thread
 * uses hardware thread 0 in Balanced mode or thread 5 in Legacy mode.
 */
#include "xdk.h"
#include "../../src/launch_cover.h"
#include "../../src/performance.h"

#include <string.h>

#include "../../src/input.h"
#include "../../src/platform.h"
#include "../../src/ui/ui.h"
#include "../../src/ui/draw.h"

#include <Limelight.h>

#include "../../src/input_session.h"
#include "../../src/input_shortcut.h"
#include "../../src/input_guide.h"
#include "../../src/input_hotplug.h"
#include "../../src/desktop_input.h"
#include "../../src/ui/smart_keyboard_remote.h"
#include "../../src/config.h"
#include "../../src/quick_menu.h"
#include "../../src/audio.h"
#include "../../src/video.h"
static volatile LONG desktop_snapshot,desktop_available=1;
static volatile LONG pc_guide_enabled=1,pc_guide_hold_ms=INPUT_GUIDE_HOLD_MS;
static struct desktop_options desktop_settings;
static bool desktop_initial;
static CRITICAL_SECTION remote_kb_lock;
static bool remote_kb_lock_ready;
static struct sk_remote_session remote_kb_shared;
static int remote_kb_send_utf8(const char *text,unsigned len){return LiSendUtf8TextEvent(text,len);}
static void remote_kb_send_vk(short vk,char action,char mods){LiSendKeyboardEvent(vk,action,mods);}
static void remote_kb_publish(const struct sk_remote_session *src)
{
    if(!remote_kb_lock_ready)return;
    EnterCriticalSection(&remote_kb_lock);
    remote_kb_shared=*src;
    LeaveCriticalSection(&remote_kb_lock);
}
bool input_smart_keyboard_snapshot(struct sk_remote_session *out,unsigned *revision)
{
    if(!out || !remote_kb_lock_ready)return false;
    EnterCriticalSection(&remote_kb_lock);
    bool active=remote_kb_shared.active;
    if(active){*out=remote_kb_shared;if(revision)*revision=remote_kb_shared.revision;}
    LeaveCriticalSection(&remote_kb_lock);
    return active;
}
void input_configure_desktop(const struct desktop_options *options,bool enabled){desktop_settings=*options;desktop_initial=enabled;}
void input_configure_guide(bool enabled,uint32_t hold_ms){InterlockedExchange(&pc_guide_enabled,enabled?1:0);InterlockedExchange(&pc_guide_hold_ms,(LONG)(hold_ms?hold_ms:INPUT_GUIDE_HOLD_MS));}
unsigned input_desktop_snapshot(void){return (unsigned)InterlockedCompareExchange(&desktop_snapshot,0,0);}
void input_desktop_ui_unavailable(void){InterlockedExchange(&desktop_available,0);}
static volatile LONG mouse_mode;
bool input_mouse_active(void) {return InterlockedCompareExchange(&mouse_mode,0,0)!=0;}

static struct input_settings stream_settings;
#ifndef LOW_LATENCY_INPUT
#define LOW_LATENCY_INPUT 0
#endif
#ifndef XDK_INPUT_HW_THREAD
#define XDK_INPUT_HW_THREAD 5
#endif
#ifndef XDK_INPUT_FAST_KB_SKIP
#define XDK_INPUT_FAST_KB_SKIP 0
#endif
#if LOW_LATENCY_INPUT
static DWORD stream_interval_ms=1;
void input_configure_low_latency(bool enabled)
{
    /* R46 validated low-latency polling: 1 ms target on HW3, above-normal priority. */
    (void)enabled;
    stream_interval_ms=1;
}
#else
static DWORD stream_interval_ms=4;
void input_configure_low_latency(bool enabled)
{
    /* The build flag alone is inert for Smooth and normal user sessions. */
    stream_interval_ms=LOW_LATENCY_INPUT && enabled ? 2 : 4;
}
#endif
static int pointer_speed=100,pointer_acceleration,pointer_scroll_ms=100;
static bool initial_stats;
static int initial_overlay_mode;
static volatile LONG quick_snapshot,mouse_available=1,quick_available=1;
void input_quick_ui_unavailable(void){InterlockedExchange(&quick_available,0);}
unsigned input_quick_snapshot(void){return (unsigned)InterlockedCompareExchange(&quick_snapshot,0,0);}
int input_overlay_mode(void){return quick_overlay_mode(input_quick_snapshot());}
int input_overlay_dev_page(void){return quick_dev_page(input_quick_snapshot());}
bool input_stats_visible(void){return input_overlay_mode()!=0;}
void input_mouse_indicator_available(bool available){InterlockedExchange(&mouse_available,available?1:0);}
void input_configure_pointer(int speed,int acceleration,int scroll_ms,bool stats)
{pointer_speed=speed<25?25:speed>200?200:speed;pointer_acceleration=acceleration;pointer_scroll_ms=scroll_ms<50?50:scroll_ms>400?400:scroll_ms;initial_stats=stats;}
void input_configure_overlay(int mode)
{initial_overlay_mode=mode>=0 && mode<=3?mode:0;initial_stats=initial_overlay_mode!=0;}


void input_calibrate(int left_min,int left_max,int right_min,int right_max)
{
    stream_settings.calibrated=true;
    stream_settings.left_min=left_min;stream_settings.left_max=left_max;
    stream_settings.right_min=right_min;stream_settings.right_max=right_max;
}
void input_configure(int quit_combo, int deadzone)
{
    stream_settings.calibrated=false;
    stream_settings.quit_combo = quit_combo == 1 ? 1 : 0;
    stream_settings.deadzone = deadzone < 0 ? 0 : deadzone > 30 ? 30 : deadzone;
}
#define REPROBE_DISCONNECTED_MS 100

/* Starts "all held": a button already down when the menu first polls (e.g.
 * held through launch) must be released before it can activate anything. */
static int menu_prev = ~0;
static volatile LONG stream_active,quit_requested,close_app_requested,rumble_enabled,rumble_generation,rumble_connected_mask;
/* XInputSetState results other than success and "not connected", per session: evidence for a retry policy
 * (Moonlight360 v0.5.1 retries three times); none is retried here. */
static volatile LONG rumble_refused,rumble_refused_stop;
static HANDLE stream_thread;
static DWORD next_probe_ms[MAX_PADS];
static bool physical_connected[MAX_PADS];
int input_connected_count(void){int n=0;for(int i=0;i<MAX_PADS;i++)if(physical_connected[i])n++;return n;}
static bool port_connected[MAX_PADS] = { true, true, true, true };
static bool port_staggered[MAX_PADS];
static struct input_hotplug hotplug[MAX_PADS];
static XINPUT_STATE last_stream_xinput[MAX_PADS];
static bool have_stream_xinput[MAX_PADS];

static const struct {
    WORD xinput;
    int flag;
} button_map[] = {
    { XINPUT_GAMEPAD_A, A_FLAG },
    { XINPUT_GAMEPAD_B, B_FLAG },
    { XINPUT_GAMEPAD_X, X_FLAG },
    { XINPUT_GAMEPAD_Y, Y_FLAG },
    { XINPUT_GAMEPAD_DPAD_UP, UP_FLAG },
    { XINPUT_GAMEPAD_DPAD_DOWN, DOWN_FLAG },
    { XINPUT_GAMEPAD_DPAD_LEFT, LEFT_FLAG },
    { XINPUT_GAMEPAD_DPAD_RIGHT, RIGHT_FLAG },
    { XINPUT_GAMEPAD_LEFT_SHOULDER, LB_FLAG },
    { XINPUT_GAMEPAD_RIGHT_SHOULDER, RB_FLAG },
    { XINPUT_GAMEPAD_START, PLAY_FLAG },
    { XINPUT_GAMEPAD_BACK, BACK_FLAG },
    { XINPUT_GAMEPAD_LEFT_THUMB, LS_CLK_FLAG },
    { XINPUT_GAMEPAD_RIGHT_THUMB, RS_CLK_FLAG },
};

int input_poll(struct pad pads[MAX_PADS])
{
    DWORD now_ms = GetTickCount();
    int i, mask = 0;
    for(i=0;i<MAX_PADS;i++)perf_input_sample(i,0);

    for (i = 0; i < MAX_PADS; i++) {
        struct pad *p = &pads[i];
        XINPUT_STATE s;
        unsigned b;

        memset(p, 0, sizeof(*p));
        if (!port_connected[i] && (int)(now_ms - next_probe_ms[i]) < 0)
            continue;
        if (XInputGetState(i, &s) != ERROR_SUCCESS) {
            physical_connected[i]=false;
            if(input_hotplug_sample(hotplug+i,p,false,now_ms)){mask|=1<<i;continue;}
            if(port_connected[i])input_rumble((unsigned short)i,0,0);
            port_connected[i]=false;
            if(!port_staggered[i]){port_staggered[i]=true;next_probe_ms[i]=now_ms+REPROBE_DISCONNECTED_MS-(DWORD)(i*20u);}
            else next_probe_ms[i]=now_ms+REPROBE_DISCONNECTED_MS;
            continue;
        }
        physical_connected[i]=true;
        if(perf_enabled() && (!have_stream_xinput[i] ||
           memcmp(&last_stream_xinput[i].Gamepad,&s.Gamepad,sizeof(s.Gamepad))!=0)) {
            uint64_t detected=perf_clock();
            perf_input_sample(i,detected);
        }
        last_stream_xinput[i]=s;have_stream_xinput[i]=true;
        port_connected[i] = true;
        p->present = true;
        mask |= 1 << i;
        for (b = 0; b < sizeof(button_map) / sizeof(button_map[0]); b++)
            if (s.Gamepad.wButtons & button_map[b].xinput)
                p->buttons |= button_map[b].flag;
        p->lt = s.Gamepad.bLeftTrigger;
        p->rt = s.Gamepad.bRightTrigger;
        p->lx = s.Gamepad.sThumbLX;
        p->ly = s.Gamepad.sThumbLY;
        p->rx = s.Gamepad.sThumbRX;
        p->ry = s.Gamepad.sThumbRY;
        input_hotplug_sample(hotplug+i,p,true,now_ms);
    }
    return mask;
}

int input_menu_pressed(void)
{
    const int repeatable = UP_FLAG | DOWN_FLAG | LEFT_FLAG | RIGHT_FLAG | LB_FLAG | RB_FLAG;
    static DWORD held_since, last_repeat, last_poll;
    static int held;
    static bool guide_seen;
    struct pad pads[MAX_PADS];
    int i, now = 0, pressed, dir;
    DWORD t = GetTickCount();
    bool gap;

    if(gfx_system_ui_active()) {
        guide_seen=true;menu_prev=~0;held=0;last_poll=t;
        return 0; /* Guide navigation must never select/quit a Moonlight menu. */
    }
    if(guide_seen) {
        guide_seen=false;
        ui_present(); /* Restore a static menu after the Guide's black backdrop. */
    }

    startup_cadence_note(CADENCE_MENU_POLL);
    static int stick_dir_latch = 0;
    input_poll(pads);
    int best_lx = 0, best_ly = 0;
    for (i = 0; i < MAX_PADS; i++) {
        if (!pads[i].present)
            continue;
        now |= pads[i].buttons;
        if (abs(pads[i].lx) > abs(best_lx)) best_lx = pads[i].lx;
        if (abs(pads[i].ly) > abs(best_ly)) best_ly = pads[i].ly;
    }
    /* Treat stick flicks as single-axis d-pad presses with hysteresis (prevents diagonal jumps & chatter). */
    {
        int ax = abs(best_lx), ay = abs(best_ly);
        int thresh = stick_dir_latch ? 10500 : 15000;
        if (ax < thresh && ay < thresh) {
            stick_dir_latch = 0;
        } else if (ax >= ay) {
            stick_dir_latch = best_lx < 0 ? LEFT_FLAG : RIGHT_FLAG;
        } else {
            stick_dir_latch = best_ly > 0 ? UP_FLAG : DOWN_FLAG;
        }
        now |= stick_dir_latch;
    }
    pressed = now & ~menu_prev;

    /*
     * Holding a direction (or LB/RB) repeats it. If the previous poll was
     * long ago (the screen was busy), restart the hold timer instead, so a
     * slow redraw can't turn one press into endless scrolling.
     */
    dir = now & repeatable;
    gap = t - last_poll > 100;
    last_poll = t;
    if (dir != held || gap) {
        held = dir;
        held_since = last_repeat = t;
    } else if (dir && t - held_since > 220 && t - last_repeat > 65) {
        pressed |= dir;
        last_repeat = t;
    }

    menu_prev = now;
    if(pressed) {
        plat_milestone(MS_FIRST_INPUT);
        /* Activation keys are rare; logging them lets every pairing or
         * launch request be traced back to a real button press. */
        if(pressed&(A_FLAG|X_FLAG|Y_FLAG|PLAY_FLAG)) {
            char line[80];snprintf(line,sizeof(line),"[INPUT] activate mask=0x%x raw=0x%x\n",(unsigned)pressed,(unsigned)now);plat_log(line);
        }
    }
    if(pressed&B_FLAG)audio_menu_play(2);
    else if(pressed&(A_FLAG|X_FLAG|Y_FLAG|PLAY_FLAG))audio_menu_play(1);
    else if(pressed&repeatable)audio_menu_play(0);
    return pressed;
}

static volatile LONG last_gamepad_submission;
bool input_gamepad_submission_seen(void)
{
    return InterlockedCompareExchange(&last_gamepad_submission,0,0)!=0;
}

static DWORD WINAPI input_stream_main(LPVOID arg)
{
    struct pad pads[MAX_PADS];
    struct input_session session;
    struct input_guide_state pc_guide;input_guide_reset(&pc_guide);
    struct desktop_input desktop;memset(&desktop,0,sizeof(desktop));desktop.options=desktop_settings;desktop.enabled=desktop_initial;desktop.neutral=true;desktop.owner=-1;
    struct input_shortcut shortcut;memset(&shortcut,0,sizeof(shortcut));
    struct remote_input remote;memset(&remote,0,sizeof(remote));
    remote.desktop_only=true;
    remote.speed=pointer_speed;remote.acceleration=pointer_acceleration;remote.scroll_ms=pointer_scroll_ms;
    struct quick_menu quick;memset(&quick,0,sizeof(quick));quick.volume=100;quick.overlay_mode=initial_overlay_mode;quick.stats=initial_overlay_mode!=0 || initial_stats;
    struct sk_remote_session remote_kb;memset(&remote_kb,0,sizeof(remote_kb));
    bool remote_kb_was_view=false;
    XINPUT_KEYBOARDSTATE keyboards[MAX_PADS];memset(keyboards,0,sizeof(keyboards));
    DWORD keyboard_probe[MAX_PADS]={0};
    bool keyboard_present[MAX_PADS]={false};
    for(int i=0;i<MAX_PADS;i++)keyboard_probe[i]=GetTickCount()+12u+(DWORD)(i*25u);
    int desktop_pending=0;
    bool guide_seen=false,launch_neutral=true,kb_session_init=false,kb_had_active=false; /* also swallow the menu Play button if a zero-delay cover already ended */
    uint64_t previous_poll=0;
    (void)arg;
    xdk_audit_thread("InputPoll");
    memset(&session, 0, sizeof(session));
    while (stream_active) {
        uint64_t poll=perf_enabled()?perf_clock():0;
        if(poll && previous_poll)perf_record(PERF_INPUT_INTERVAL,poll-previous_poll);
        previous_poll=poll;
        bool desktop_was_enabled=desktop.enabled;
        DWORD started = GetTickCount();
        int mask = input_poll(pads);
        int raw_buttons[MAX_PADS];bool raw_present[MAX_PADS];
        for(int i=0;i<MAX_PADS;i++){raw_buttons[i]=pads[i].buttons;raw_present[i]=physical_connected[i];}
        video_progress_note(VP_INPUT);
        bool guide=gfx_system_ui_active();
        bool shortcut_consumed[MAX_PADS]={false};
        if(guide)memset(&shortcut,0,sizeof(shortcut));
        bool shortcut_fired=!guide && input_shortcut_step(&shortcut,pads,input_exit_mask(stream_settings.quit_combo),started,shortcut_consumed);
        if(shortcut_fired){InterlockedExchange(&quit_requested,1);plat_log("[INPUT] Exit combo detected and consumed\n");}
        InterlockedExchange(&rumble_connected_mask,mask);
        bool cover_input=launch_active();
        bool any=false,cancel=false,reveal=false;
        for(int i=0;i<MAX_PADS;i++)if(pads[i].present) {
            any=any || pads[i].buttons || pads[i].lt>30 || pads[i].rt>30 || abs(pads[i].lx)>8000 || abs(pads[i].ly)>8000 || abs(pads[i].rx)>8000 || abs(pads[i].ry)>8000;
            cancel=cancel || (pads[i].buttons&B_FLAG)!=0;reveal=reveal || (pads[i].buttons&X_FLAG)!=0;
        }
        if(cover_input){launch_command(cancel,reveal);launch_neutral=true;}
        bool block_launch=cover_input || launch_neutral;
        if(guide && !guide_seen)for(int i=0;i<MAX_PADS;i++)input_rumble((unsigned short)i,0,0);
        struct pad quick_pads[MAX_PADS];memcpy(quick_pads,pads,sizeof(pads));
        for(int i=0;i<MAX_PADS;i++)if(!physical_connected[i])quick_pads[i].present=false;
        if(desktop.enabled)desktop_select_owner(&desktop,quick_pads);
        bool quick_quit=false,quick_close_app=false;int mouse_action=-1;
        bool quick_was_open=quick.open;
        const int overlay_combo=BACK_FLAG|LB_FLAG|RB_FLAG|X_FLAG;
        bool overlay=false;for(int i=0;i<MAX_PADS;i++)if(quick_pads[i].present && (quick_pads[i].buttons&overlay_combo)==overlay_combo)overlay=true;
        if(!guide && !block_launch && overlay && !desktop.overlay_latch){quick.overlay_mode=(quick.overlay_mode+1)&3;quick.stats=quick.overlay_mode!=0;}
        desktop.overlay_latch=overlay;
        if(!InterlockedCompareExchange(&quick_available,0,0)){if(quick.open){quick.open=false;quick.neutral=true;}quick.latch=true;}
        bool local=block_launch;
        if(!block_launch && !shortcut_fired)local=quick_step(&quick,quick_pads,guide,input_exit_mask(stream_settings.quit_combo),&quick_quit,&quick_close_app,&mouse_action,started);
        if(quick.desktop_request){
            remote_release(&remote);desktop.owner=quick.owner;desktop_pending=quick.desktop_request;
        }
        if(quick.refresh_request)video_request_picture_refresh();
        video_refresh_tick(started);
        if(!quick_was_open && quick.open)plat_log("[INPUT] Quick Menu combo detected\n");
        if(quick_quit)InterlockedExchange(&quit_requested,1);
        if(quick_close_app)InterlockedExchange(&close_app_requested,1);
        if(quick_quit)plat_log("[INPUT] Quick Menu action consumed\n");
        for(int i=0;i<MAX_PADS;i++)if(shortcut_consumed[i]){remote_mouse_release(&remote,i);bool present=pads[i].present;memset(pads+i,0,sizeof(pads[i]));pads[i].present=present;}
        if(guide || local || overlay || shortcut_fired){desktop_suspend(&desktop);for(int i=0;i<MAX_PADS;i++)remote_mouse_release(&remote,i);}
        if(!InterlockedCompareExchange(&desktop_available,0,0) && desktop.view){desktop_suspend(&desktop);}
        if(desktop_pending && !local && !guide && !overlay){desktop_command(&desktop,desktop_pending);desktop_pending=0;}
        /* One state for the Quick Menu and Back+R3. The exit chord wins. */
        bool mouse_chord=false;
        int mouse_owner=-1;
        for(int i=0;i<MAX_PADS;i++)if(quick_pads[i].present &&
            (quick_pads[i].buttons&(BACK_FLAG|RS_CLK_FLAG))==(BACK_FLAG|RS_CLK_FLAG) &&
            (quick_pads[i].buttons&input_exit_mask(stream_settings.quit_combo))!=input_exit_mask(stream_settings.quit_combo)){mouse_chord=true;mouse_owner=i;break;}
        if(mouse_chord && !desktop.mouse_latch && !local && !guide && !overlay && !shortcut_fired){
            remote_release(&remote);desktop.owner=mouse_owner;desktop_command(&desktop,DESK_TOGGLE);
            for(int i=0;i<MAX_PADS;i++)remote.suppress[i]=true;
        }
        desktop.mouse_latch=mouse_chord;
        if(guide){for(int i=0;i<MAX_PADS;i++)if(remote.mouse[i])remote.suppress[i]=true;remote_release(&remote);}
        audio_set_volume(quick.muted?0:quick.volume);
        unsigned packed=quick_pack(&quick);
        if(InterlockedCompareExchange(&quit_requested,0,0))packed|=QUICK_STOPPING;
        unsigned previous=(unsigned)InterlockedExchange(&quick_snapshot,(LONG)packed);
        if(packed!=previous && ((packed|previous)&(QUICK_OPEN|QUICK_STOPPING)) && perf_enabled()) {
            char trace[128];snprintf(trace,sizeof(trace),"[UX] quick input_ms=%u state=%u\n",started,packed);plat_log(trace);
        }
        bool any_kb_present=false;
        for(DWORD user=0;user<MAX_PADS;user++) {
            if((int)(started-keyboard_probe[user])>=0) {
                keyboard_present[user]=XInputGetKeyboardState(user,&keyboards[user])==ERROR_SUCCESS;
                keyboard_probe[user]=started+(keyboard_present[user]?16:100);
            }
            if(keyboard_present[user])any_kb_present=true;
        }
        bool process_kb = !XDK_INPUT_FAST_KB_SKIP || any_kb_present || kb_had_active;
        bool keys[256];
        if(process_kb) {
            memset(keys,0,sizeof(keys));
            /* Snapshot avoids repeat duplication and releases vanished devices. Bound: four
             * users, six keys each. State is aggregated before sending to handle shared keys. */
            for(DWORD user=0;user<MAX_PADS;user++) {
                if(!keyboard_present[user])continue;
                const XINPUT_KEYBOARDSTATE &keyboard=keyboards[user];
                for(int k=0;k<XINPUT_MAX_KEYBOARD_STATE;k++) {
                    WORD vk=keyboard.VKCodes[k];
                    /* Sided modifier bits below are authoritative; avoid duplicate generic VKs. */
                    if(vk>0 && vk<256 && vk!=0x10 && vk!=0x11 && vk!=0x12)keys[vk]=true;
                }
                const BYTE bits[]={XINPUT_MODIFIER_LSHIFT,XINPUT_MODIFIER_RSHIFT,XINPUT_MODIFIER_LCONTROL,XINPUT_MODIFIER_RCONTROL,XINPUT_MODIFIER_LALT,XINPUT_MODIFIER_RALT,XINPUT_MODIFIER_LGUI,XINPUT_MODIFIER_RGUI};
                const BYTE vk[]={0xa0,0xa1,0xa2,0xa3,0xa4,0xa5,0x5b,0x5c};
                for(int k=0;k<8;k++)if(keyboard.bModifiers&bits[k])keys[vk[k]]=true;
            }
            for(int k=0;k<256;k++)any=any || keys[k];
            kb_had_active=any_kb_present;
        }
        if(launch_neutral && !cover_input && !any)launch_neutral=false;
        if(overlay)for(int i=0;i<MAX_PADS;i++)if((pads[i].buttons&overlay_combo)==overlay_combo){remote.suppress[i]=true;bool present=pads[i].present;memset(pads+i,0,sizeof(pads[i]));pads[i].present=present;}
        bool guide_enabled_now=InterlockedCompareExchange(&pc_guide_enabled,0,0)!=0;
        uint32_t guide_hold_now=(uint32_t)InterlockedCompareExchange(&pc_guide_hold_ms,0,0);
        for(int i=0;i<MAX_PADS;i++) {
            bool desktop_blocks_guide=desktop.enabled && (desktop.view || desktop.neutral || desktop.owner!=i);
            bool guide_blocked=guide || local || block_launch || overlay || shortcut_fired ||
                InterlockedCompareExchange(&quit_requested,0,0)!=0 || shortcut_consumed[i] ||
                desktop_blocks_guide || mouse_chord ||
                (!desktop.enabled && (remote.mouse[i] || remote.suppress[i]));
            input_guide_step(&pc_guide,&pads[i].buttons,i,raw_buttons[i],raw_present[i],
                guide_blocked,started,guide_enabled_now,guide_hold_now);
        }
        if(desktop.enabled && !local && !guide){
            if(desktop.view==DESK_KEYBOARD && !remote_kb_was_view) {
                /* The effective interface language picks the first layout and
                 * the dictionary; ЙЦУКЕН <-> QWERTY stays one RT press away. */
                struct sk_remote_ops ops={remote_kb_send_utf8,remote_kb_send_vk,NULL};
                if(!kb_session_init) {
                    sk_remote_apply_prefs(&remote_kb,desktop_settings.kb_style,desktop_settings.kb_mode);
                    kb_session_init=true;
                }
                sk_remote_open(&remote_kb,SK_TARGET_REMOTE_DESKTOP,ui_get_language(),&ops);
                remote_kb_publish(&remote_kb);
            } else if(desktop.view!=DESK_KEYBOARD && remote_kb_was_view) {
                sk_remote_close(&remote_kb);
                remote_kb_publish(&remote_kb);
                /* Queue acceptance only: GameStream does not acknowledge text events. */
                char kb_line[160];snprintf(kb_line,sizeof(kb_line),
                    "[KB] text utf8_queued=%u utf8_rejected=%u ascii_queued=%u ascii_refused=%u pc_confirmed=unavailable\n",
                    remote_kb.utf8_queued,remote_kb.utf8_rejected,remote_kb.ascii_queued,remote_kb.ascii_refused);
                plat_log(kb_line);
            }
            remote_kb_was_view=(desktop.view==DESK_KEYBOARD);
            if(desktop.owner>=0){
                struct pad owner=pads[desktop.owner];if(!physical_connected[desktop.owner])owner.present=false;
                owner.buttons&=~SPECIAL_FLAG;
                if(process_kb && (owner.buttons || desktop.view || desktop.neutral || !owner.present))remote_keys(&remote,keys,false);
                if(desktop.view==DESK_KEYBOARD && remote_kb.active) {
                    if(!owner.present) {
                        sk_remote_close(&remote_kb);desktop.view=0;desktop.neutral=true;remote_kb_was_view=false;
                    } else {
                        struct sk_pad sp;memset(&sp,0,sizeof(sp));
                        int b=owner.buttons;
                        sp.up=(b&UP_FLAG)!=0; sp.down=(b&DOWN_FLAG)!=0;
                        sp.left=(b&LEFT_FLAG)!=0; sp.right=(b&RIGHT_FLAG)!=0;
                        sp.a=(b&A_FLAG)!=0; sp.b=(b&B_FLAG)!=0;
                        sp.x=(b&X_FLAG)!=0; sp.y=(b&Y_FLAG)!=0;
                        sp.lb=(b&LB_FLAG)!=0; sp.rb=(b&RB_FLAG)!=0;
                        sp.lt=owner.lt>=140; sp.rt=owner.rt>=140;
                        sp.start=(b&PLAY_FLAG)!=0; sp.back=(b&BACK_FLAG)!=0;
                        sp.ls_click=(b&LS_CLK_FLAG)!=0; sp.rs_click=(b&RS_CLK_FLAG)!=0;
                        sp.lx=owner.lx; sp.ly=owner.ly; sp.rx=owner.rx; sp.ry=owner.ry;
                        unsigned prev_rev=remote_kb.revision;
                        if(!sk_remote_step(&remote_kb,&sp,started)) {
                            desktop.view=0;desktop.neutral=true;remote_kb_was_view=false;
                        }
                        if(remote_kb.revision!=prev_rev || !remote_kb.active)remote_kb_publish(&remote_kb);
                    }
                } else {
                    desktop_step(&desktop,&owner,started,input_exit_mask(stream_settings.quit_combo));
                }
            }
            /* Forward only an explicit PC Guide from the Desktop owner. */
            for(int i=0;i<MAX_PADS;i++) {
                bool present=pads[i].present;
                int pc_guide_button=i==desktop.owner && !desktop.view && !desktop.neutral
                    ? pads[i].buttons&SPECIAL_FLAG : 0;
                memset(pads+i,0,sizeof(pads[i]));
                pads[i].present=present;pads[i].buttons=pc_guide_button;
            }
        } else if(remote_kb_shared.active) {
            struct sk_remote_session closed;memset(&closed,0,sizeof(closed));
            remote_kb_publish(&closed);
        }
        if(process_kb)remote_keys(&remote,keys,!guide && !local && !desktop.view && (!desktop.enabled || (desktop.owner>=0 && !desktop.neutral && !quick_pads[desktop.owner].buttons && physical_connected[desktop.owner])) && !overlay);
        if(desktop_was_enabled && !desktop.enabled)for(int i=0;i<MAX_PADS;i++)remote.suppress[i]=true;
        if(local)for(int i=0;i<MAX_PADS;i++){remote_mouse_release(&remote,i);bool present=pads[i].present;memset(pads+i,0,sizeof(pads[i]));pads[i].present=present;}
        for(int i=0;i<MAX_PADS;i++) {
            bool present=pads[i].present;
            if(!physical_connected[i])pads[i].present=false;
            if(!desktop.enabled && !overlay && !local && !shortcut_consumed[i])remote_pad(&remote,pads+i,i,started,guide,input_exit_mask(stream_settings.quit_combo));
            if(!InterlockedCompareExchange(&mouse_available,0,0) && remote.mouse[i]){remote_mouse_release(&remote,i);remote.mouse[i]=false;remote.suppress[i]=true;}
            pads[i].present=present;
        }
        InterlockedExchange(&desktop_snapshot,(LONG)desktop_pack(&desktop));
        InterlockedExchange(&mouse_mode,desktop.enabled?1:0);
        guide_seen=guide;
        if(guide)for(int i=0;i<MAX_PADS;i++) {
            bool present=pads[i].present;memset(pads+i,0,sizeof(pads[i]));pads[i].present=present;
        }
        uint64_t send=perf_enabled()?perf_clock():0;
        input_session_step(&session, pads, mask, GetTickCount(), &stream_settings);
        if(send)perf_record(PERF_INPUT_SEND,perf_clock()-send);
        if(poll)perf_record(PERF_INPUT_WORK,perf_clock()-poll);
        /* Include polling/sending in the selected period instead of adding it
         * to every sleep. After an overrun yield for 1 ms; never burst polls
         * or busy-spin on the hardware thread shared with presentation. */
        DWORD elapsed = GetTickCount() - started;
        Sleep(elapsed < stream_interval_ms ? stream_interval_ms - elapsed : 1);
    }
    input_guide_reset(&pc_guide);
    desktop_release(&desktop);remote_release(&remote);
    {struct sk_remote_session closed;memset(&closed,0,sizeof(closed));remote_kb_publish(&closed);}
    InterlockedExchange(&desktop_snapshot,0);
    InterlockedExchange(&mouse_mode,0);
    InterlockedExchange(&quick_snapshot,InterlockedCompareExchange(&quit_requested,0,0)?QUICK_STOPPING:0);
    InterlockedExchange(&last_gamepad_submission,session.gamepad_submission_seen?1:0);
    input_session_release(&session);
    return 0;
}

void input_stream_start(void)
{
    if (stream_thread) return;
    if(!remote_kb_lock_ready){InitializeCriticalSection(&remote_kb_lock);remote_kb_lock_ready=true;}
    {struct sk_remote_session closed;memset(&closed,0,sizeof(closed));remote_kb_publish(&closed);}
#if LOW_LATENCY_INPUT
#if XDK_INPUT_HW_THREAD == 5
    plat_log("[INPUT] polling target 1 ms (HW5, prio+1); disconnected reprobe 100 ms\n");
#elif XDK_INPUT_HW_THREAD == 0
    plat_log("[INPUT] polling target 1 ms (HW0, prio+1); disconnected reprobe 100 ms\n");
#else
    plat_log("[INPUT] polling target 1 ms (HW3, prio+1); disconnected reprobe 100 ms\n");
#endif
#else
    plat_log(stream_interval_ms==2 ? "[INPUT] polling target 2 ms; disconnected reprobe 100 ms\n" :
             "[INPUT] polling target 4 ms; disconnected reprobe 100 ms\n");
#endif
    InterlockedExchange(&desktop_available,1);
    InterlockedExchange(&desktop_snapshot,0);
    InterlockedExchange(&mouse_available,1);
    InterlockedExchange(&quick_available,1);
    InterlockedExchange(&quick_snapshot,0);
    InterlockedExchange(&quit_requested,0);
    InterlockedExchange(&close_app_requested,0);
    InterlockedExchange(&stream_active,1);
    InterlockedIncrement(&rumble_generation);
    InterlockedExchange(&rumble_connected_mask,0);
    InterlockedExchange(&rumble_enabled,1);
    InterlockedExchange(&rumble_refused,0);
    InterlockedExchange(&rumble_refused_stop,0);
    stream_thread = CreateThread(NULL, 64 * 1024, input_stream_main, NULL, CREATE_SUSPENDED, NULL);
    if (stream_thread) {
#if LOW_LATENCY_INPUT
        XSetThreadProcessor(stream_thread, XDK_INPUT_HW_THREAD);
        SetThreadPriority(stream_thread, THREAD_PRIORITY_ABOVE_NORMAL);
#else
        XSetThreadProcessor(stream_thread, xdk_aux_processor());
#endif
        ResumeThread(stream_thread);
    } else {
        InterlockedExchange(&rumble_enabled,0);
        InterlockedExchange(&stream_active,0);
        InterlockedExchange(&quit_requested,1);
    }
}

void input_stream_stop(void)
{
    int i;

    InterlockedExchange(&rumble_enabled,0);
    InterlockedIncrement(&rumble_generation);
    InterlockedExchange(&stream_active,0);
    if (stream_thread) {
        WaitForSingleObject(stream_thread, INFINITE);
        CloseHandle(stream_thread);
        stream_thread = NULL;
    }
    for (i = 0; i < MAX_PADS; i++)
        input_rumble((unsigned short)i, 0, 0);
    if (InterlockedCompareExchange(&rumble_refused,0,0)) {
        char line[96];
        snprintf(line,sizeof(line),"[INPUT] rumble refused=%ld (stops refused=%ld)\n",
                 InterlockedCompareExchange(&rumble_refused,0,0),InterlockedCompareExchange(&rumble_refused_stop,0,0));
        plat_log(line);
    }
    /* Swallow buttons still held from the quit combo. */
    menu_prev = ~0;
}

bool input_quit_requested(void)
{
    return InterlockedCompareExchange(&quit_requested,0,0)!=0;
}
bool input_close_app_requested(void){return InterlockedCompareExchange(&close_app_requested,0,0)!=0;}

void input_rumble(unsigned short controller, unsigned short low, unsigned short high)
{
    XINPUT_VIBRATION v;
    LONG generation=InterlockedCompareExchange(&rumble_generation,0,0);

    if (controller >= MAX_PADS)
        return;
    v.wLeftMotorSpeed = low;
    v.wRightMotorSpeed = high;
    if((low||high) && (!InterlockedCompareExchange(&rumble_enabled,0,0)||
        !(InterlockedCompareExchange(&rumble_connected_mask,0,0)&(1<<controller))||gfx_system_ui_active()))return;
    DWORD result=XInputSetState(controller,&v);
    if(result==ERROR_DEVICE_NOT_CONNECTED)return; /* normal hot-unplug, never terminate transport */
    if(result!=ERROR_SUCCESS) {
        InterlockedIncrement(&rumble_refused);
        if(!low && !high)InterlockedIncrement(&rumble_refused_stop);
    }
    /* A callback may have passed the gate immediately before stop/Guide open. */
    if((low||high) && (generation!=InterlockedCompareExchange(&rumble_generation,0,0)||
        !InterlockedCompareExchange(&rumble_enabled,0,0)||gfx_system_ui_active())) {
        v.wLeftMotorSpeed=v.wRightMotorSpeed=0;XInputSetState(controller,&v);
    }
}
