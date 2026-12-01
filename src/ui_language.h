/* Interface language: the saved preference and the effective language are
 * separate. The preference is persisted as "language=" in moonlight.ini; the
 * effective language is resolved at startup and whenever the preference
 * changes, and is never written back.
 *
 * Values 0..2 keep their legacy meaning (English, Spanish, Brazilian
 * Portuguese), including an explicit English choice. New languages take the
 * next stable values. Auto has its own stable value outside the language range,
 * so an older build that cannot read it falls back to English. */
#pragma once
#include <stdbool.h>
#include <stddef.h>

enum config_language {
    CONFIG_LANGUAGE_ENGLISH = 0,
    CONFIG_LANGUAGE_SPANISH = 1,
    CONFIG_LANGUAGE_PT_BR = 2,
    CONFIG_LANGUAGE_FRENCH = 3,
    CONFIG_LANGUAGE_ITALIAN = 4,
    CONFIG_LANGUAGE_GERMAN = 5,
    CONFIG_LANGUAGE_POLISH = 6,
    CONFIG_LANGUAGE_RUSSIAN = 7,
    CONFIG_LANGUAGE_COUNT = 8,
    CONFIG_LANGUAGE_AUTO = 100
};

/* Values returned by XGetLanguage(), mirrored from XC_LANGUAGE_* in the
 * installed SDK's xconfig.h. The SDK build checks each one at compile time
 * (xdk/src/main_xdk.cpp), so this table cannot drift from the headers. */
enum {
    UI_XC_LANGUAGE_ENGLISH = 0x01, UI_XC_LANGUAGE_JAPANESE = 0x02,
    UI_XC_LANGUAGE_GERMAN = 0x03, UI_XC_LANGUAGE_FRENCH = 0x04,
    UI_XC_LANGUAGE_SPANISH = 0x05, UI_XC_LANGUAGE_ITALIAN = 0x06,
    UI_XC_LANGUAGE_KOREAN = 0x07, UI_XC_LANGUAGE_TCHINESE = 0x08,
    UI_XC_LANGUAGE_PORTUGUESE = 0x09, UI_XC_LANGUAGE_SCHINESE_DEPRECATED = 0x0A,
    UI_XC_LANGUAGE_POLISH = 0x0B, UI_XC_LANGUAGE_RUSSIAN = 0x0C,
    UI_XC_LANGUAGE_SWEDISH = 0x0D, UI_XC_LANGUAGE_TURKISH = 0x0E,
    UI_XC_LANGUAGE_BNORWEGIAN = 0x0F, UI_XC_LANGUAGE_DUTCH = 0x10,
    UI_XC_LANGUAGE_SCHINESE = 0x11
};
/* plat_console_language() returns this when the query is unavailable. */
#define UI_XC_LANGUAGE_UNAVAILABLE 0

static inline bool ui_language_is_manual(int value)
{ return value >= 0 && value < CONFIG_LANGUAGE_COUNT; }
static inline bool ui_language_preference_valid(int value)
{ return value == CONFIG_LANGUAGE_AUTO || ui_language_is_manual(value); }

/* Console language -> catalog. Only the console language decides; the
 * console country never picks a language on its own. Portuguese uses the
 * Brazilian catalog while it is the only Portuguese one. Unknown,
 * unsupported or unavailable resolves to English. */
static inline int ui_language_from_console(long xc_language)
{
    switch (xc_language) {
    case UI_XC_LANGUAGE_SPANISH: return CONFIG_LANGUAGE_SPANISH;
    case UI_XC_LANGUAGE_PORTUGUESE: return CONFIG_LANGUAGE_PT_BR;
    case UI_XC_LANGUAGE_FRENCH: return CONFIG_LANGUAGE_FRENCH;
    case UI_XC_LANGUAGE_ITALIAN: return CONFIG_LANGUAGE_ITALIAN;
    case UI_XC_LANGUAGE_GERMAN: return CONFIG_LANGUAGE_GERMAN;
    case UI_XC_LANGUAGE_POLISH: return CONFIG_LANGUAGE_POLISH;
    case UI_XC_LANGUAGE_RUSSIAN: return CONFIG_LANGUAGE_RUSSIAN;
    default: return CONFIG_LANGUAGE_ENGLISH;
    }
}

/* A manual preference always wins. Auto (or a preference this build cannot
 * read) follows the console. */
static inline int ui_language_resolve(int preference, long xc_language)
{
    if (ui_language_is_manual(preference)) return preference;
    return ui_language_from_console(xc_language);
}

/* Settings order: Auto first, then the catalogs. */
static inline int ui_language_cycle(int preference, int direction)
{
    static const int order[] = {
        CONFIG_LANGUAGE_AUTO, CONFIG_LANGUAGE_ENGLISH, CONFIG_LANGUAGE_SPANISH,
        CONFIG_LANGUAGE_PT_BR, CONFIG_LANGUAGE_FRENCH, CONFIG_LANGUAGE_ITALIAN,
        CONFIG_LANGUAGE_GERMAN, CONFIG_LANGUAGE_POLISH, CONFIG_LANGUAGE_RUSSIAN
    };
    const int n = (int)(sizeof(order) / sizeof(order[0]));
    int i, at = 0;
    for (i = 0; i < n; i++) if (order[i] == preference) { at = i; break; }
    return order[(at + (direction < 0 ? n - 1 : 1)) % n];
}

/* Each language in its own name and script, never translated. */
static inline const char *ui_language_native_name(int language)
{
    switch (language) {
    case CONFIG_LANGUAGE_SPANISH: return "Espa\xC3\xB1ol";
    case CONFIG_LANGUAGE_PT_BR: return "Portugu\xC3\xAAs (Brasil)";
    case CONFIG_LANGUAGE_FRENCH: return "Fran\xC3\xA7" "ais";
    case CONFIG_LANGUAGE_ITALIAN: return "Italiano";
    case CONFIG_LANGUAGE_GERMAN: return "Deutsch";
    case CONFIG_LANGUAGE_POLISH: return "Polski";
    case CONFIG_LANGUAGE_RUSSIAN: return "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9";
    default: return "English";
    }
}

/* Release notes are served only in EN, ES and PT-BR. */
static inline int ui_language_release_notes(int effective)
{
    return effective == CONFIG_LANGUAGE_SPANISH || effective == CONFIG_LANGUAGE_PT_BR
        ? effective : CONFIG_LANGUAGE_ENGLISH;
}
