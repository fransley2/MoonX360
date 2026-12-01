#pragma once
/* Host Hub: controller-first Home layout with a horizontal carousel of
 * registered computers plus a "Pair new PC" card.
 *
 * The model (selection, per-card tweens, input mapping) is pure and host
 * testable. Cards are identified by a stable key (hash of the host UUID or
 * IP), so selection and in-flight animations follow the computer when the
 * list is reordered or grows/shrinks during asynchronous discovery.
 *
 * Focus changes never produce an activation: only HUB_ACTIVATE (A) does,
 * and the caller decides what that means for the card's state. */
#include <stdbool.h>
#include <stdint.h>
#include "components.h"
#include "focus.h"

#define HUB_MAX_CARDS 33        /* HOST_CACHE_MAX hosts + pair card */
#define HUB_PAIR_KEY  0x7FFFFFFF

/* Tunable defaults. */
#define HUB_MOVE_MS        200u
#define HUB_SELECTED_SCALE 1.25f
#define HUB_NEIGHBOR_OPACITY 0.78f
#define HUB_FAR_OPACITY    0.48f
#define HUB_FAR_SCALE      0.86f

enum hub_card_kind { HUB_CARD_HOST, HUB_CARD_PAIR };
struct hub_card {
    int key, kind, status;      /* status: enum ds_status (hosts only) */
    bool is_default;
    const char *name;           /* borrowed for the duration of a draw */
    const char *detail;         /* optional, e.g. IP address (selected card) */
};

enum hub_action { HUB_NONE, HUB_MOVED, HUB_ACTIVATE, HUB_OPTIONS, HUB_REFRESH, HUB_BACK };
struct hub_keys { int dx; bool a, x, y, b; };

struct host_hub {
    struct ui_focus focus;
    int count, keys[HUB_MAX_CARDS];
    struct ui_tween card[HUB_MAX_CARDS];   /* x = centre offset, scale, opacity */
    struct ui_tween glow;                  /* follows the selected card */
    bool seeded;
};

enum hub_tab { HUB_TAB_HOSTS, HUB_TAB_LIBRARY, HUB_TAB_SETTINGS, HUB_TAB_COUNT };
struct hub_view {
    const struct hub_card *cards;
    int count;
    int network_state;          /* PLAT_NET_* (0 initializing, 1 connected, 2 disconnected) */
    const char *network_text;   /* IP or status text */
    const char *clock;          /* "HH:MM" or NULL */
    const uint32_t *brand;      /* optional square ARGB icon */
    int brand_size; uint32_t brand_generation;
    bool discovering;
    /* Optional background hook (Phase 4); NULL draws the theme gradient. */
    void (*background)(const struct ds_ctx *d,float glow_x,float glow_y,float glow_r,void *user);
    void *user;
};

/* Stable 31-bit key from a host identity string (UUID preferred, else IP). */
int hub_key(const char *identity);

void hub_init(struct host_hub *h);
/* Applies a new card list (hosts first, pair card last). Selection follows
 * keys; new cards fade in, removed cards disappear, survivors keep their
 * in-flight animation and retarget smoothly. */
void hub_sync(struct host_hub *h,const struct hub_card *cards,int count,const struct ui_frame *f,
              uint32_t now,const struct ui_motion_policy *p);
/* Maps a debounced menu press to an action. Movement retargets from the
 * current animated state, so rapid input never jumps or queues. */
int hub_input(struct host_hub *h,struct hub_keys k,const struct ui_frame *f,uint32_t now,const struct ui_motion_policy *p);
/* Advances animations; true while anything is still moving (caller presents). */
bool hub_tick(struct host_hub *h,uint32_t now,const struct ui_motion_policy *p);
bool hub_animating(const struct host_hub *h);
int hub_selected(const struct host_hub *h);
int hub_selected_key(const struct host_hub *h);
/* Resting layout of card i for the current selection (logical units). */
struct ui_visual hub_target(const struct host_hub *h,const struct ui_frame *f,int index);
/* Geometry shared by draw and tests. */
float hub_card_diameter(const struct ui_frame *f);
float hub_carousel_y(const struct ui_frame *f);

void hub_draw(const struct host_hub *h,const struct hub_view *v,const struct ds_ctx *d);
