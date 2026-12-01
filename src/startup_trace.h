#ifndef MOONX_STARTUP_TRACE_H
#define MOONX_STARTUP_TRACE_H
/* Startup/stream milestones, network readiness and menu cadence probes.
 * Implemented by the Xbox 360 SDK platform (xdk/src/main_xdk.cpp). Every
 * other build (libxenon, host fixtures that extract code) gets inline no-ops,
 * so instrumented call sites compile unchanged everywhere. */

/* Console network readiness; the menu never waits for it. */
enum {PLAT_NET_INITIALIZING=0,PLAT_NET_CONNECTED=1,PLAT_NET_DISCONNECTED=2};

/* First occurrence of each is timestamped from the application entry. */
enum plat_milestone_id {
    MS_ENTRY,MS_GFX_READY,MS_MENU_DRAW,MS_MENU_PRESENTED,MS_FIRST_INPUT,MS_HOSTS_SHOWN,
    MS_NETWORK_READY,MS_HOST_ONLINE,MS_DECODER_READY,MS_STREAM_REQUESTED,MS_FIRST_DECODED,
    MS_FIRST_STREAM_PRESENTED,MS_COUNT
};

/* Series for startup_cadence_note(). */
enum {CADENCE_UI_PRESENT=0,CADENCE_MENU_POLL=1};

#if defined(_XBOX) && defined(XBOX)
#ifdef __cplusplus
extern "C" {
#endif
int plat_network_state(void);
void plat_milestone(int id);
void plat_milestone_report(const char *reason);
void startup_cadence_note(int series);
#ifdef __cplusplus
}
#endif
#else
static inline int plat_network_state(void){return PLAT_NET_CONNECTED;}
static inline void plat_milestone(int id){(void)id;}
static inline void plat_milestone_report(const char *reason){(void)reason;}
static inline void startup_cadence_note(int series){(void)series;}
#endif
#endif
