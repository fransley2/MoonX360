#pragma once
/* Controller actions a screen accepts in its current state.
 *
 * The footer legend and the input handler read the same mask, so a hint is
 * drawn exactly when its button does something (no "Play" on an empty
 * library, no "Options" on the Pair card). Pure and allocation-free; the
 * host fixtures exercise it directly. */
#include <stdbool.h>

enum ui_action {
    UI_ACT_PLAY    = 1u << 0,   /* A: start or resume the focused game */
    UI_ACT_DETAILS = 1u << 1,   /* X: game details */
    UI_ACT_MOVE    = 1u << 2,   /* D-pad / stick moves the selection */
    UI_ACT_BACK    = 1u << 3,   /* B */
    UI_ACT_MENU    = 1u << 4,   /* Start: view, search and host menu */
    UI_ACT_REFRESH = 1u << 5,   /* Y: reload the list from the PC */
    UI_ACT_PAGES   = 1u << 6,   /* LB / RB: switch top-level page */
    UI_ACT_OPTIONS = 1u << 7    /* X on a PC card: PC options */
};

/* Library: Back, Menu, Refresh and page switching always work (an offline
 * PC answers Refresh with an explanation); Play, Details and movement need
 * at least one game in the current filter/search. */
static inline unsigned ui_library_actions(int count)
{
    unsigned m = UI_ACT_BACK | UI_ACT_MENU | UI_ACT_REFRESH | UI_ACT_PAGES;
    if (count > 0) m |= UI_ACT_PLAY | UI_ACT_DETAILS | UI_ACT_MOVE;
    return m;
}

/* Host Hub card: A always acts on a card (connect, wake, pair or add); X opens
 * options only on a saved PC, never on the "Pair new PC" card. */
static inline unsigned ui_hub_actions(int card_count, bool pair_card_selected)
{
    unsigned m = UI_ACT_REFRESH | UI_ACT_PAGES;
    if (card_count > 0) m |= UI_ACT_PLAY | UI_ACT_MOVE;
    if (card_count > 0 && !pair_card_selected) m |= UI_ACT_OPTIONS;
    return m;
}
