#pragma once

#include <stdbool.h>
#include "canvas.h"

enum { FONT_REGULAR, FONT_BOLD };

bool font_init(void);
typedef void (*font_glyph_sink)(canvas_t*,int,int,const uint8_t*,int,int,int,uint32_t);
void font_set_sink(canvas_t *canvas,font_glyph_sink sink);

/* Sizes are pixel heights (ascent - descent). Text is UTF-8. */
int font_text_width(int face, float px, const char *text);
float font_ascent(int face, float px);
/* True when the face has its own glyph for the code point (no '?' fallback). */
bool font_has_glyph(int face, uint32_t cp);

/* Draws text with its baseline at y. Returns the pen x after the text. */
int font_draw(canvas_t *c, int face, float px, int x, int y, uint32_t argb, const char *text);
/* Tabular-digit measurement and drawing: digits '0'-'9' share one fixed cell width. */
int font_text_width_tabular(int face, float px, const char *text);
int font_draw_tabular(canvas_t *c, int face, float px, int x, int y, uint32_t argb, const char *text);
/* Like font_draw but truncates with "..." to fit max_w. */
int font_draw_fit(canvas_t *c, int face, float px, int x, int y, int max_w, uint32_t argb, const char *text);
/* Word-wraps into a box of width w starting at baseline y; returns lines drawn.
 * With c == NULL it only counts lines. */
int font_draw_wrapped(canvas_t *c, int face, float px, int x, int y, int w, float line_h, uint32_t argb,
                      const char *text);
