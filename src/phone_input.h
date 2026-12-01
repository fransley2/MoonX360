#pragma once
/* Type on your phone: while a text field is open, the console serves one
 * small form on the LAN; a QR code on screen carries its address and a
 * random token. The phone posts the text, the field receives it.
 *
 * Bounded and short-lived: one client at a time, 8 KiB per request, the
 * listening socket exists only while the phone screen is shown, and any
 * path without the token gets 404. Plain HTTP on the local network, so the
 * page says not to type passwords there. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PHONE_INPUT_TOKEN_CHARS 8
#define PHONE_INPUT_TEXT_MAX 256
#define PHONE_INPUT_REQUEST_MAX 8192

struct phone_input_page {
    const char *title;    /* field title, already translated */
    const char *button;   /* "Send to Xbox" */
    const char *done;     /* "Sent. Check your TV." */
    const char *warning;  /* "Do not type passwords here..." */
};

/* ---- pure request handling (host-testable) ---- */

/* Parses one complete HTTP request. Returns the response length written to
 * out (always a complete HTTP/1.0 response), or 0 if the request is not
 * complete yet. When the form was posted with the right token, *got_text
 * becomes true and text (capacity bytes) holds it, NUL-terminated, cut at a
 * UTF-8 boundary, control characters removed. */
size_t phone_input_respond(const char *request, size_t len, const char *token, const char *current,
                           size_t capacity, const struct phone_input_page *page, char *text, bool *got_text,
                           char *out, size_t out_cap);
/* x-www-form-urlencoded value of `name` in body into out; false if absent. */
bool phone_input_form_value(const char *body, size_t len, const char *name, char *out, size_t cap);

/* ---- server (console) ---- */
struct phone_input_server;
/* Starts listening on the first free port in 8360..8369 with a new random
 * token; url gets the address to encode in the QR (needs the console IP). */
struct phone_input_server *phone_input_start(const char *console_ip, char *url, size_t url_cap);
/* Non-blocking: serves any pending request. True once text was received. */
bool phone_input_poll(struct phone_input_server *s, const char *current, size_t capacity,
                      const struct phone_input_page *page, char *text);
void phone_input_stop(struct phone_input_server *s);
