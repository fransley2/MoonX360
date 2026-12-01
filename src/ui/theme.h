#pragma once
/* UI Core: centralized theme tokens (colors, typography roles, spacing).
 *
 * design_system.h keeps the legacy DS_* macros that existing screens use;
 * new components read a struct ds_theme instead, so a whole palette can be
 * swapped at runtime (Classic = today's look, Aurora = UI Next identity)
 * without touching call sites. Header-only, allocation-free. */
#include <stdint.h>
#include "design_system.h"

enum ds_theme_id { DS_THEME_CLASSIC, DS_THEME_AURORA, DS_THEME_MIDNIGHT, DS_THEME_COUNT };

struct ds_theme {
    uint32_t bg_base, bg_top, surface, elevated, scrim;
    uint32_t border, border_strong;
    uint32_t text, text_secondary, text_muted;
    uint32_t accent, accent_text, focus, glow;
    uint32_t ok, warn, error, idle;
};

/* Palette accents shared with ui_set_appearance() (green, blue, amber, violet). */
static const uint32_t ds_accent_palette[4]={0xFF72C840,0xFF70B8FF,0xFFE1B458,0xFFB69CF0};

static inline const char *ds_theme_name(int id)
{
    static const char *const names[DS_THEME_COUNT]={"Classic","Aurora","Midnight"};
    return names[id>=0 && id<DS_THEME_COUNT?id:0];
}
static inline struct ds_theme ds_theme_make(int id,int accent_id)
{
    struct ds_theme t;
    uint32_t accent=ds_accent_palette[accent_id>=0 && accent_id<4?accent_id:0];
    if(id==DS_THEME_AURORA) {
        t.bg_base=HEX(0x07110E);t.bg_top=HEX(0x0C1A15);t.surface=HEX(0x142B23);t.elevated=HEX(0x1B3A2F);
        t.scrim=ARGB(170,0,0,0);t.border=HEX(0x24463A);t.border_strong=HEX(0x3C6B59);
        t.text=HEX(0xF0FFF5);t.text_secondary=HEX(0x8CA99A);t.text_muted=HEX(0x66806F);
        /* Aurora's own accent unless the user picked a non-default one. */
        t.accent=accent_id>0?accent:HEX(0x82F9A2);
    } else if(id==DS_THEME_MIDNIGHT) {
        t.bg_base=HEX(0x060A14);t.bg_top=HEX(0x0B1324);t.surface=HEX(0x121C30);t.elevated=HEX(0x1A2843);
        t.scrim=ARGB(170,0,0,0);t.border=HEX(0x22324F);t.border_strong=HEX(0x37507A);
        t.text=HEX(0xEEF4FF);t.text_secondary=HEX(0x93A6C6);t.text_muted=HEX(0x65779A);
        t.accent=accent_id>0?accent:HEX(0x5AA8FF);
    } else {
        t.bg_base=DS_BG_BASE;t.bg_top=DS_BG_TOP;t.surface=DS_BG_SURFACE;t.elevated=DS_BG_ELEVATED;
        t.scrim=DS_BG_SCRIM;t.border=DS_BORDER_SUBTLE;t.border_strong=DS_BORDER_STRONG;
        t.text=DS_TEXT_PRIMARY;t.text_secondary=DS_TEXT_SECONDARY;t.text_muted=DS_TEXT_MUTED;
        t.accent=accent;
    }
    t.accent_text=t.bg_base;t.focus=t.accent;t.glow=WITH_ALPHA(t.accent,96);
    t.ok=DS_STATUS_OK;t.warn=DS_STATUS_WARN;t.error=DS_STATUS_ERROR;t.idle=t.text_muted;
    return t;
}

/* ---- Typography roles: one place decides size, face and color. ---- */
enum ds_type_role { DS_T_DISPLAY, DS_T_TITLE, DS_T_SECTION, DS_T_BODY, DS_T_SUB, DS_T_CAPTION, DS_T_BADGE, DS_T_COUNT };
struct ds_type_style { float px, line_h; int bold; /* FONT_BOLD/FONT_REGULAR */ int tone; /* 0 primary 1 secondary 2 muted */ };

static inline struct ds_type_style ds_type(int role,int large_text)
{
    static const struct ds_type_style base[DS_T_COUNT]={
        {DS_TYPE_DISPLAY,64,1,0},{DS_TYPE_TITLE,38,1,0},{DS_TYPE_SECTION,30,1,0},{DS_TYPE_BODY,28,0,0},
        {DS_TYPE_SUB,24,0,1},{DS_TYPE_CAPTION,20,0,2},{DS_TYPE_BADGE,16,1,0}};
    struct ds_type_style s=base[role>=0 && role<DS_T_COUNT?role:DS_T_BODY];
    /* CRT / 4:3 readability: ~18% larger, rounded to whole pixels. */
    if(large_text){s.px=(float)(int)(s.px*1.18f+0.5f);s.line_h=(float)(int)(s.line_h*1.18f+0.5f);}
    return s;
}
static inline uint32_t ds_type_color(const struct ds_theme *t,const struct ds_type_style *s)
{
    return s->tone==2?t->text_muted:s->tone==1?t->text_secondary:t->text;
}

/* ---- Spacing: 4 px grid. ds_space(4) == 16 == DS_SPACE_MD. ---- */
static inline int ds_space(int steps){return steps*DS_SPACE_XS;}
/* Snap a logical coordinate to the grid (keeps edges of sibling elements aligned). */
static inline int ds_snap(float v){int s=DS_SPACE_XS;int i=(int)(v>=0?v+s*0.5f:v-s*0.5f);return i/s*s;}
