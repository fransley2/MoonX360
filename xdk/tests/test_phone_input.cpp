/* Host test: phone text form request handling (src/phone_input.c). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include "../../src/phone_input.c"   /* compiled as C++, like the console build */
#pragma comment(lib, "ws2_32.lib")

/* The server half is not exercised here; these satisfy its references. */
void crypto_random(void *out, size_t len) { memset(out, 7, len); }
extern "C" uint32_t plat_now_ms(void) { return 0; }
extern "C" void plat_sleep_ms(unsigned int) {}
extern "C" void plat_log(const char *) {}

static const phone_input_page page = {"Host IP <address>", "Send", "Sent!", "No passwords"};
static char out[8192], text[256];

static size_t respond(const char *req, const char *current, size_t cap, bool *got)
{
    memset(text, 'Z', sizeof(text));
    return phone_input_respond(req, strlen(req), "tok12345", current, cap, &page, text, got, out, sizeof(out));
}

int main()
{
    bool got;
    /* incomplete headers: wait */
    assert(respond("GET /tok12345 HTTP/1.1\r\nHost: x\r\n", "", 64, &got) == 0 && !got);
    /* wrong token and other paths: 404 */
    assert(respond("GET /nope HTTP/1.1\r\n\r\n", "", 64, &got) && strstr(out, " 404 ") && !got);
    assert(respond("GET / HTTP/1.1\r\n\r\n", "", 64, &got) && strstr(out, " 404 "));
    assert(respond("GET /tok12345x HTTP/1.1\r\n\r\n", "", 64, &got) && strstr(out, " 404 "));
    assert(respond("PUT /tok12345 HTTP/1.1\r\n\r\n", "", 64, &got) && strstr(out, " 405 "));
    /* form page: current value and title escaped, maxlength from capacity */
    assert(respond("GET /tok12345 HTTP/1.1\r\n\r\n", "\"><script>x</script>", 64, &got) && strstr(out, " 200 "));
    assert(!strstr(out, "<script>") && strstr(out, "&quot;&gt;&lt;script&gt;") && strstr(out, "Host IP &lt;address&gt;"));
    assert(strstr(out, "maxlength=63") && strstr(out, "action='/tok12345'") && !got);
    /* post: body still arriving */
    assert(respond("POST /tok12345 HTTP/1.1\r\nContent-Length: 20\r\n\r\nt=abc", "", 64, &got) == 0 && !got);
    /* post: decoded, control characters dropped, other fields ignored */
    assert(respond("POST /tok12345 HTTP/1.1\r\ncontent-length: 32\r\n\r\nx=1&t=Ol%C3%A1+mundo%0A%01%7F!&y", "", 64, &got));
    assert(got && !strcmp(text, "Ol\xC3\xA1 mundo!") && strstr(out, "Sent!"));
    /* capacity: cut before a multi-byte character, never inside it */
    assert(respond("POST /tok12345 HTTP/1.1\r\nContent-Length: 11\r\n\r\nt=ab%C3%A1c", "", 4, &got) && got);
    assert(!strcmp(text, "ab"));
    /* invalid UTF-8 bytes are dropped */
    assert(respond("POST /tok12345 HTTP/1.1\r\nContent-Length: 10\r\n\r\nt=a%C3b%FF", "", 64, &got) && got && !strcmp(text, "ab"));
    /* missing field and oversized bodies */
    assert(respond("POST /tok12345 HTTP/1.1\r\nContent-Length: 3\r\n\r\nq=1", "", 64, &got) && strstr(out, " 400 ") && !got);
    assert(respond("POST /tok12345 HTTP/1.1\r\nContent-Length: 999999\r\n\r\nt=", "", 64, &got) && strstr(out, " 413 ") && !got);
    puts("PASS: phone form: token-only access, escaping, partial bodies, UTF-8 cleaning and limits");
    return 0;
}
