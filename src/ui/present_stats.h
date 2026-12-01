#pragma once
/* Menu presentation accounting.
 *
 * ui_present() is an *attempt*. It ends either in a frame submitted to the
 * display (Present issued) or in a skip with a reason. A skip leaves the redraw
 * pending: menu loops keep calling ui_present() without blocking until one
 * submits. Without that, a Guide that opens between drawing and Present loses
 * the frame, and the menu stays on the Guide's black clear after it closes.
 *
 * Pure and allocation-free; the host fixtures drive it directly and the XDK
 * presenter (gfx_xdk.cpp) records every outcome here. */
#include <stdbool.h>
#include <stdint.h>

enum ui_present_outcome {
    UI_PRESENT_SUBMITTED = 0,  /* drawn, fenced and Present issued */
    UI_PRESENT_SKIP_SYSTEM_UI, /* Guide / system UI owns the screen */
    UI_PRESENT_SKIP_NOT_READY, /* device or UI resources not ready */
    UI_PRESENT_SKIP_FENCE,     /* target texture still read by the GPU */
    UI_PRESENT_SKIP_ALLOC,     /* texture allocation failed */
    UI_PRESENT_SKIP_UPLOAD,    /* texture upload failed */
    UI_PRESENT_DRAWN_HIDDEN,   /* drawn, but the Guide opened before Present */
    UI_PRESENT_OUTCOME_COUNT
};

struct ui_present_stats {
    uint32_t attempts;
    uint32_t outcome[UI_PRESENT_OUTCOME_COUNT];
    bool pending;              /* last attempt did not reach the display */
    uint32_t pending_since_ms; /* first skipped attempt of the current run */
    uint32_t last_recovery_ms; /* pending -> submitted time of the last recovery */
    uint32_t max_recovery_ms;
    uint32_t recoveries;
};

static inline const char *ui_present_outcome_name(int outcome)
{
    static const char *const names[UI_PRESENT_OUTCOME_COUNT] = {
        "submitted", "system_ui", "not_ready", "fence", "alloc", "upload", "drawn_hidden"};
    return outcome >= 0 && outcome < UI_PRESENT_OUTCOME_COUNT ? names[outcome] : "unknown";
}

/* Records one attempt; returns true when the attempt reached the display. */
static inline bool ui_present_note(struct ui_present_stats *s, int outcome, uint32_t now_ms)
{
    if (outcome < 0 || outcome >= UI_PRESENT_OUTCOME_COUNT) outcome = UI_PRESENT_SKIP_NOT_READY;
    s->attempts++;
    s->outcome[outcome]++;
    if (outcome == UI_PRESENT_SUBMITTED) {
        if (s->pending) {
            s->last_recovery_ms = now_ms - s->pending_since_ms;
            if (s->last_recovery_ms > s->max_recovery_ms) s->max_recovery_ms = s->last_recovery_ms;
            s->recoveries++;
        }
        s->pending = false;
        return true;
    }
    if (!s->pending) { s->pending = true; s->pending_since_ms = now_ms; }
    return false;
}

static inline uint32_t ui_present_skipped_total(const struct ui_present_stats *s)
{
    return s->attempts - s->outcome[UI_PRESENT_SUBMITTED];
}
