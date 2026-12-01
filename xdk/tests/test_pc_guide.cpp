#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <vector>
#include "../../src/input_session.h"
#include "../../src/input_shortcut.h"
#include "../../src/input_guide.h"

struct sent_event {
    short port;
    short mask;
    int buttons;
    unsigned char lt, rt;
    short lx, ly, rx, ry;
};

static std::vector<sent_event> events;
static int arrivals[MAX_PADS];

int LiSendControllerArrivalEvent(uint8_t port, uint16_t capabilities, uint8_t, uint32_t supported, uint16_t)
{
    assert((capabilities & 0x01) != 0 || capabilities != 0);
    assert((supported & SPECIAL_FLAG) != 0);
    arrivals[port]++;
    return 0;
}

int LiSendMultiControllerEvent(short port, short mask, int buttons, unsigned char lt,
                               unsigned char rt, short lx, short ly, short rx, short ry)
{
    sent_event e = { port, mask, buttons, lt, rt, lx, ly, rx, ry };
    events.push_back(e);
    return 0;
}

static bool has_special(const sent_event &e) { return (e.buttons & SPECIAL_FLAG) != 0; }

int main(void)
{
    const int COMBO = PLAY_FLAG | RB_FLAG;
    assert(INPUT_GUIDE_COMBO==COMBO && INPUT_GUIDE_HOLD_MS==250u);
    struct input_guide_state g;
    struct input_session s;
    struct input_settings opts = {};
    struct pad pads[MAX_PADS] = {};

    /* 1. Hold threshold and immediate release. */
    input_guide_reset(&g);
    memset(&s, 0, sizeof(s));
    events.clear();
    pads[0].present = true;

    for (uint32_t t = 0; t <= 249; t += 1) {
        pads[0].buttons = COMBO;
        input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, t, true, INPUT_GUIDE_HOLD_MS);
        assert(!(pads[0].buttons & SPECIAL_FLAG));
        assert(!(pads[0].buttons & COMBO));
        input_session_step(&s, pads, 1, t, &opts);
    }
    assert(g.ports[0].phase == INPUT_GUIDE_CANDIDATE);
    for (size_t i = 0; i < events.size(); i++)
        assert(!has_special(events[i]) && !(events[i].buttons & COMBO));

    /* Exact 250 ms threshold -> SPECIAL_FLAG asserted without stick movement. */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 250u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_GUIDE_HELD && g.ports[0].guide_active);
    assert((pads[0].buttons & SPECIAL_FLAG) && !(pads[0].buttons & COMBO));
    input_session_step(&s, pads, 1, 250u, &opts);
    assert(!events.empty() && events.back().buttons == SPECIAL_FLAG);

    /* Hold to 500 ms -> stays active, no duplicate packets when state unchanged. */
    size_t count_before = events.size();
    for (uint32_t t = 254; t <= 500; t += 4) {
        pads[0].buttons = COMBO;
        input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, t, true, INPUT_GUIDE_HOLD_MS);
        assert((pads[0].buttons & SPECIAL_FLAG) && !(pads[0].buttons & COMBO));
        input_session_step(&s, pads, 1, t, &opts);
    }
    assert(events.size() == count_before);

    /* Release Start first while RB stays pressed -> immediate SPECIAL_FLAG release, RB suppressed. */
    pads[0].buttons = RB_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, RB_FLAG, true, false, 504u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_SUPPRESS_UNTIL_RELEASE && !g.ports[0].guide_active);
    assert(pads[0].buttons == 0);
    input_session_step(&s, pads, 1, 504u, &opts);
    assert(events.size() == count_before + 1 && events.back().buttons == 0);

    /* Holding RB alone briefly stays suppressed until full release. */
    pads[0].buttons = RB_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, RB_FLAG, true, false, 520u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == 0);
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 524u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_IDLE);

    /* Now pressing standalone RB forwards immediately with 0 ms added latency. */
    pads[0].buttons = RB_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, RB_FLAG, true, false, 530u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == RB_FLAG && g.ports[0].phase == INPUT_GUIDE_IDLE);
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 540u, true, INPUT_GUIDE_HOLD_MS);
    input_session_step(&s, pads, 1, 540u, &opts);

    /* Re-hold Start+RB >= 250 ms, then release RB first -> immediate release & clean re-arm. */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 600u, true, INPUT_GUIDE_HOLD_MS);
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 950u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == SPECIAL_FLAG);
    input_session_step(&s, pads, 1, 950u, &opts);
    assert(events.back().buttons == SPECIAL_FLAG);
    pads[0].buttons = PLAY_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, PLAY_FLAG, true, false, 954u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == 0 && g.ports[0].phase == INPUT_GUIDE_SUPPRESS_UNTIL_RELEASE);
    input_session_step(&s, pads, 1, 954u, &opts);
    assert(events.back().buttons == 0);
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 960u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_IDLE);

    /* 2. A short chord sends exactly one 100 ms Guide tap. */
    events.clear();
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 1000u, true, INPUT_GUIDE_HOLD_MS);
    input_session_step(&s, pads, 1, 1000u, &opts);
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 1100u, true, INPUT_GUIDE_HOLD_MS);
    input_session_step(&s, pads, 1, 1100u, &opts);
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 1250u, true, INPUT_GUIDE_HOLD_MS);
    input_session_step(&s, pads, 1, 1250u, &opts);
    assert(events.size()==1 && events.back().buttons==SPECIAL_FLAG);
    pads[0].buttons=0;
    input_guide_step(&g,&pads[0].buttons,0,0,true,false,1349u,true,INPUT_GUIDE_HOLD_MS);
    input_session_step(&s,pads,1,1349u,&opts);
    assert(events.size()==1 && pads[0].buttons==SPECIAL_FLAG);
    pads[0].buttons=0;
    input_guide_step(&g,&pads[0].buttons,0,0,true,false,1350u,true,INPUT_GUIDE_HOLD_MS);
    input_session_step(&s,pads,1,1350u,&opts);
    assert(events.size()==2 && events.back().buttons==0 && g.ports[0].phase==INPUT_GUIDE_IDLE);

    /* Releasing RB before the threshold taps Guide and keeps Start suppressed. */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 2000u, true, INPUT_GUIDE_HOLD_MS);
    pads[0].buttons = PLAY_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, PLAY_FLAG, true, false, 2200u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == SPECIAL_FLAG && g.ports[0].phase == INPUT_GUIDE_TAP);
    pads[0].buttons=PLAY_FLAG;
    input_guide_step(&g,&pads[0].buttons,0,PLAY_FLAG,true,false,2300u,true,INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == 0 && g.ports[0].phase == INPUT_GUIDE_SUPPRESS_UNTIL_RELEASE);
    pads[0].buttons = COMBO; /* re-pressing RB while Start remained suppressed must stay suppressed */
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 2600u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == 0 && !(pads[0].buttons & SPECIAL_FLAG));
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 2610u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_IDLE);

    /* 3. Standalone Start & RB zero-latency forwarding + sequential (> 80 ms) pass-through. */
    pads[0].buttons = PLAY_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, PLAY_FLAG, true, false, 3000u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == PLAY_FLAG);
    input_session_step(&s, pads, 1, 3000u, &opts);
    assert(events.back().buttons == PLAY_FLAG);
    /* Wait 120 ms (> 80 ms simultaneity window) then press RB -> normal pass-through, no Guide. */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 3120u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_CANCELLED && pads[0].buttons == COMBO);
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 3600u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == COMBO && !(pads[0].buttons & SPECIAL_FLAG));
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 3610u, true, INPUT_GUIDE_HOLD_MS);
    input_session_step(&s, pads, 1, 3610u, &opts);
    assert(g.ports[0].phase == INPUT_GUIDE_IDLE);

    /* Near-simultaneous press (Start at t=4000, RB at t=4012 <= 80 ms) coherently releases Start and triggers Guide at 4362 ms. */
    events.clear();
    pads[0].buttons = PLAY_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, PLAY_FLAG, true, false, 4000u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == PLAY_FLAG);
    input_session_step(&s, pads, 1, 4000u, &opts);
    assert(events.back().buttons == PLAY_FLAG);
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 4012u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_CANDIDATE && pads[0].buttons == 0);
    input_session_step(&s, pads, 1, 4012u, &opts);
    assert(events.back().buttons == 0); /* coherent release of Start! */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 4362u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == SPECIAL_FLAG);
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 4370u, true, INPUT_GUIDE_HOLD_MS);

    /* 4. Unrelated buttons/triggers/axes stay intact during CANDIDATE and GUIDE_HELD. */
    pads[0].buttons = COMBO | A_FLAG | X_FLAG;
    pads[0].lt = 200; pads[0].lx = -18000;
    input_guide_step(&g, &pads[0].buttons, 0, pads[0].buttons, true, false, 5000u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == (A_FLAG | X_FLAG) && pads[0].lt == 200 && pads[0].lx == -18000);
    pads[0].buttons = COMBO | A_FLAG | X_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, pads[0].buttons, true, false, 5350u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == (SPECIAL_FLAG | A_FLAG | X_FLAG));
    pads[0].buttons = A_FLAG; pads[0].lt = 0; pads[0].lx = 0;
    input_guide_step(&g, &pads[0].buttons, 0, pads[0].buttons, true, false, 5360u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == A_FLAG && g.ports[0].phase == INPUT_GUIDE_IDLE);

    /* 5. Counter wraparound (UINT32_MAX - 100 -> 150) and jumped/irregular polling interval. */
    input_guide_reset(&g);
    uint32_t t_wrap = UINT32_MAX - 100u;
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, t_wrap, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_CANDIDATE && !(pads[0].buttons & SPECIAL_FLAG));
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 148u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_CANDIDATE && !(pads[0].buttons & SPECIAL_FLAG));
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 150u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_GUIDE_HELD && (pads[0].buttons & SPECIAL_FLAG));
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 260u, true, INPUT_GUIDE_HOLD_MS);

    /* 6. Higher-priority shortcut conflicts: Back+Start+RB+RB, Quick Menu, Desktop menus, native Guide. */
    /* 6a. Holding Back+Start+RB(+RB) conflicts immediately and never triggers Guide even if Back released early. */
    pads[0].buttons = LB_FLAG | RB_FLAG;
    input_guide_step(&g,&pads[0].buttons,0,pads[0].buttons,true,false,5990u,true,INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons==(LB_FLAG | RB_FLAG) && g.ports[0].phase==INPUT_GUIDE_IDLE);
    pads[0].buttons = BACK_FLAG | COMBO | LB_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, pads[0].buttons, true, false, 6000u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_SUPPRESS_UNTIL_RELEASE && !(pads[0].buttons & SPECIAL_FLAG));
    pads[0].buttons = COMBO; /* Back released while Start+RB stay held */
    input_guide_step(&g, &pads[0].buttons, 0, pads[0].buttons, true, false, 6500u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_SUPPRESS_UNTIL_RELEASE && pads[0].buttons == 0);
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 6510u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_IDLE);

    /* 6b. Blocked while GUIDE_HELD (native Guide / Quick Menu / Desktop menus) clears SPECIAL_FLAG and suppresses until release. */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 7000u, true, INPUT_GUIDE_HOLD_MS);
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 7350u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons & SPECIAL_FLAG);
    pads[0].buttons = 0; /* native Guide zeroed pad */
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, true, 7360u, true, INPUT_GUIDE_HOLD_MS);
    assert(!(pads[0].buttons & SPECIAL_FLAG) && !g.ports[0].guide_active);
    assert(g.ports[0].phase == INPUT_GUIDE_SUPPRESS_UNTIL_RELEASE);
    /* Guide closes while Start+RB still physically held -> NO residual SPECIAL_FLAG. */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 7800u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == 0 && !(pads[0].buttons & SPECIAL_FLAG));
    pads[0].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 7810u, true, INPUT_GUIDE_HOLD_MS);
    assert(g.ports[0].phase == INPUT_GUIDE_IDLE);

    /* 7. Hot-unplug mid-hold resets state and clears SPECIAL_FLAG cleanly. */
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 8000u, true, INPUT_GUIDE_HOLD_MS);
    pads[0].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 8350u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons & SPECIAL_FLAG);
    /* Physically disconnected mid-hold (raw_present = false) */
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, false, false, 8354u, true, INPUT_GUIDE_HOLD_MS);
    assert(!(pads[0].buttons & SPECIAL_FLAG) && g.ports[0].phase == INPUT_GUIDE_IDLE);
    pads[0].present = false; pads[0].buttons = 0;
    input_session_step(&s, pads, 0, 8354u, &opts);
    assert(events.back().buttons == 0);

    /* 8. Multi-controller isolation: cross-pad Start + RB never triggers; independent ports work concurrently. */
    input_guide_reset(&g);
    pads[0].present = true; pads[1].present = true;
    pads[0].buttons = PLAY_FLAG; pads[1].buttons = RB_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, pads[0].buttons, true, false, 9000u, true, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[1].buttons, 1, pads[1].buttons, true, false, 9000u, true, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[0].buttons, 0, PLAY_FLAG, true, false, 9500u, true, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[1].buttons, 1, RB_FLAG, true, false, 9500u, true, INPUT_GUIDE_HOLD_MS);
    assert(pads[0].buttons == PLAY_FLAG && pads[1].buttons == RB_FLAG);
    pads[0].buttons = 0; pads[1].buttons = 0;
    input_guide_step(&g, &pads[0].buttons, 0, 0, true, false, 9510u, true, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[1].buttons, 1, 0, true, false, 9510u, true, INPUT_GUIDE_HOLD_MS);

    pads[0].buttons = COMBO; pads[1].buttons = A_FLAG;
    input_guide_step(&g, &pads[0].buttons, 0, pads[0].buttons, true, false, 10000u, true, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[1].buttons, 1, pads[1].buttons, true, false, 10000u, true, INPUT_GUIDE_HOLD_MS);
    pads[0].buttons = COMBO; pads[1].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 10350u, true, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[1].buttons, 1, COMBO, true, false, 10350u, true, INPUT_GUIDE_HOLD_MS);
    assert((pads[0].buttons & SPECIAL_FLAG) && !(pads[1].buttons & SPECIAL_FLAG));
    pads[0].buttons = COMBO; pads[1].buttons = COMBO;
    input_guide_step(&g, &pads[0].buttons, 0, COMBO, true, false, 10700u, true, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[1].buttons, 1, COMBO, true, false, 10700u, true, INPUT_GUIDE_HOLD_MS);
    assert((pads[0].buttons & SPECIAL_FLAG) && (pads[1].buttons & SPECIAL_FLAG));

    /* 9. Feature disabled -> raw pass-through, no SPECIAL_FLAG; teardown zeroes everything. */
    pads[2].present = true; pads[2].buttons = COMBO;
    input_guide_step(&g, &pads[2].buttons, 2, COMBO, true, false, 11000u, false, INPUT_GUIDE_HOLD_MS);
    input_guide_step(&g, &pads[2].buttons, 2, COMBO, true, false, 11500u, false, INPUT_GUIDE_HOLD_MS);
    assert(pads[2].buttons == COMBO && g.ports[2].phase == INPUT_GUIDE_IDLE);

    input_session_release(&s);
    assert(events.back().mask == 0 && events.back().buttons == 0);

    puts("PASS: PC Guide Button (Start+RB 250ms hold, 100ms tap, coherent leading release, wraparound, conflicts, hotplug, 4-pad isolation, teardown).");
    return 0;
}
