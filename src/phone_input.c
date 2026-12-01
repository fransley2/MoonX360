#include "phone_input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
void crypto_random(void *out, size_t len); /* crypto.c; not crypto.h, which pulls in mbedtls */

#ifdef _XBOX
#include <winsock2.h>
#define PI_SOCKET SOCKET
#define PI_INVALID INVALID_SOCKET
#define pi_close closesocket
#elif defined(_WIN32)
#include <winsock2.h>
#define PI_SOCKET SOCKET
#define PI_INVALID INVALID_SOCKET
#define pi_close closesocket
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#define PI_SOCKET int
#define PI_INVALID (-1)
#define pi_close close
#endif

/* ------------------------------------------------------------ helpers */

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool phone_input_form_value(const char *body, size_t len, const char *name, char *out, size_t cap)
{
    size_t nlen = strlen(name), i = 0;
    if (!cap) return false;
    while (i < len) {
        size_t end = i;
        while (end < len && body[end] != '&') end++;
        if (end - i > nlen && !memcmp(body + i, name, nlen) && body[i + nlen] == '=') {
            size_t o = 0, j = i + nlen + 1;
            while (j < end && o + 1 < cap) {
                int c = (unsigned char)body[j];
                if (c == '+') c = ' ';
                else if (c == '%' && j + 2 < end && hexval(body[j + 1]) >= 0 && hexval(body[j + 2]) >= 0) {
                    c = hexval(body[j + 1]) * 16 + hexval(body[j + 2]);
                    j += 2;
                }
                out[o++] = (char)c;
                j++;
            }
            out[o] = 0;
            return true;
        }
        i = end + 1;
    }
    return false;
}

/* Drops control characters and cuts at a UTF-8 boundary to fit capacity. */
static void clean_text(const char *in, char *out, size_t capacity)
{
    size_t o = 0, i = 0;
    if (!capacity) return;
    while (in[i]) {
        unsigned char c = (unsigned char)in[i];
        size_t seq = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        size_t k;
        if (!seq) { i++; continue; }                       /* stray continuation byte */
        for (k = 1; k < seq; k++)
            if (((unsigned char)in[i + k] >> 6) != 2) break;
        if (k < seq) { i++; continue; }                     /* truncated sequence */
        if (seq == 1 && (c < 0x20 || c == 0x7F)) { i++; continue; }
        if (o + seq >= capacity) break;
        memcpy(out + o, in + i, seq);
        o += seq;
        i += seq;
    }
    out[o] = 0;
}

static size_t html_escape(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (; *in && o + 7 < cap; in++) {
        const char *rep = NULL;
        switch (*in) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        case '\'': rep = "&#39;"; break;
        }
        if (rep) { size_t n = strlen(rep); memcpy(out + o, rep, n); o += n; }
        else out[o++] = *in;
    }
    out[o] = 0;
    return o;
}

static size_t reply(char *out, size_t cap, int status, const char *reason, const char *body)
{
    int n = snprintf(out, cap,
        "HTTP/1.0 %d %s\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
        "Connection: close\r\nContent-Length: %u\r\n\r\n%s",
        status, reason, (unsigned)strlen(body), body);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static const char *find_bytes(const char *hay, size_t len, const char *needle)
{
    size_t n = strlen(needle), i;
    for (i = 0; i + n <= len; i++)
        if (!memcmp(hay + i, needle, n)) return hay + i;
    return NULL;
}

static size_t content_length(const char *headers, size_t len)
{
    size_t i;
    for (i = 0; i + 16 <= len; i++) {
        if ((i == 0 || headers[i - 1] == '\n') &&
            (headers[i] == 'C' || headers[i] == 'c')) {
            static const char key[] = "content-length:";
            size_t k;
            for (k = 0; k < sizeof(key) - 1 && i + k < len; k++) {
                char c = headers[i + k];
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                if (c != key[k]) break;
            }
            if (k == sizeof(key) - 1) return (size_t)strtoul(headers + i + k, NULL, 10);
        }
    }
    return 0;
}

/* ------------------------------------------------------------ request */

size_t phone_input_respond(const char *request, size_t len, const char *token, const char *current,
                           size_t capacity, const struct phone_input_page *page, char *text, bool *got_text,
                           char *out, size_t out_cap)
{
    const char *end = find_bytes(request, len, "\r\n\r\n");
    char path[64], esc_value[PHONE_INPUT_TEXT_MAX * 6 + 1], esc_title[256], body[PHONE_INPUT_TEXT_MAX * 7 + 1600];
    size_t header_len, path_len;
    bool post;
    const char *sp, *p;
    *got_text = false;
    if (!end) return len >= PHONE_INPUT_REQUEST_MAX ? reply(out, out_cap, 413, "Too Large", "Too large") : 0;
    header_len = (size_t)(end - request) + 4;
    post = len >= 5 && !memcmp(request, "POST ", 5);
    if (!post && !(len >= 4 && !memcmp(request, "GET ", 4)))
        return reply(out, out_cap, 405, "Method Not Allowed", "Method not allowed");
    p = request + (post ? 5 : 4);
    sp = (const char *)memchr(p, ' ', (size_t)(end - p));
    if (!sp) return reply(out, out_cap, 400, "Bad Request", "Bad request");
    path_len = (size_t)(sp - p);
    if (path_len >= sizeof(path)) return reply(out, out_cap, 404, "Not Found", "Not found");
    memcpy(path, p, path_len);
    path[path_len] = 0;
    if (path[0] != '/' || strcmp(path + 1, token) != 0)
        return reply(out, out_cap, 404, "Not Found", "Not found");

    if (post) {
        size_t want = content_length(request, header_len);
        char raw[PHONE_INPUT_TEXT_MAX * 4];
        if (want > PHONE_INPUT_REQUEST_MAX) return reply(out, out_cap, 413, "Too Large", "Too large");
        if (len - header_len < want) return 0;   /* body still arriving */
        if (!phone_input_form_value(request + header_len, want, "t", raw, sizeof(raw)))
            return reply(out, out_cap, 400, "Bad Request", "Bad request");
        clean_text(raw, text, capacity < PHONE_INPUT_TEXT_MAX ? capacity : PHONE_INPUT_TEXT_MAX);
        *got_text = true;
        html_escape(page->done, esc_title, sizeof(esc_title));
        snprintf(body, sizeof(body),
            "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
            "<title>MoonX360</title><body style='font-family:sans-serif;background:#0c1418;color:#e8f0f2;"
            "display:flex;align-items:center;justify-content:center;height:90vh;text-align:center'>"
            "<h2>%s</h2>", esc_title);
        return reply(out, out_cap, 200, "OK", body);
    }

    html_escape(current ? current : "", esc_value, sizeof(esc_value));
    html_escape(page->title, esc_title, sizeof(esc_title));
    {
        char esc_button[128], esc_warn[512];
        html_escape(page->button, esc_button, sizeof(esc_button));
        html_escape(page->warning, esc_warn, sizeof(esc_warn));
        snprintf(body, sizeof(body),
            "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
            "<title>MoonX360</title>"
            "<body style='font-family:sans-serif;background:#0c1418;color:#e8f0f2;margin:0;padding:24px'>"
            "<h2 style='font-weight:600'>%s</h2>"
            "<form method=post action='/%s'>"
            "<input name=t value=\"%s\" maxlength=%u autofocus autocomplete=off "
            "style='width:100%%;box-sizing:border-box;font-size:20px;padding:12px;border-radius:10px;"
            "border:1px solid #3a5560;background:#132027;color:#fff'>"
            "<button style='margin-top:16px;width:100%%;font-size:20px;padding:14px;border:0;border-radius:10px;"
            "background:#6cc24a;color:#08110c;font-weight:700'>%s</button></form>"
            "<p style='color:#8aa3ab;font-size:14px'>%s</p>",
            esc_title, token, esc_value, (unsigned)(capacity > 0 ? capacity - 1 : 0), esc_button, esc_warn);
    }
    return reply(out, out_cap, 200, "OK", body);
}

/* ------------------------------------------------------------ server */

struct phone_input_server {
    PI_SOCKET listener, client;
    char token[PHONE_INPUT_TOKEN_CHARS + 1];
    char request[PHONE_INPUT_REQUEST_MAX];
    size_t used;
    uint32_t client_started;
};

static bool set_nonblocking(PI_SOCKET s)
{
#if defined(_XBOX) || defined(_WIN32)
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
#else
    int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

struct phone_input_server *phone_input_start(const char *console_ip, char *url, size_t url_cap)
{
    static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
    struct phone_input_server *s;
    unsigned char random[PHONE_INPUT_TOKEN_CHARS];
    int port, i;
    if (!console_ip || !console_ip[0]) return NULL;
    s = (struct phone_input_server *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->client = PI_INVALID;
    crypto_random(random, sizeof(random));
    for (i = 0; i < PHONE_INPUT_TOKEN_CHARS; i++) s->token[i] = alphabet[random[i] % (sizeof(alphabet) - 1)];
    s->token[PHONE_INPUT_TOKEN_CHARS] = 0;
    for (port = 8360; port < 8370; port++) {
        struct sockaddr_in a;
        PI_SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (l == PI_INVALID) break;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_port = htons((unsigned short)port);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(l, (struct sockaddr *)&a, sizeof(a)) == 0 && listen(l, 2) == 0 && set_nonblocking(l)) {
            s->listener = l;
            snprintf(url, url_cap, "http://%s:%d/%s", console_ip, port, s->token);
            {char line[96];snprintf(line,sizeof(line),"[PHONE] text form on port %d\n",port);plat_log(line);}
            return s;
        }
        pi_close(l);
    }
    free(s);
    return NULL;
}

static void drop_client(struct phone_input_server *s)
{
    if (s->client != PI_INVALID) pi_close(s->client);
    s->client = PI_INVALID;
    s->used = 0;
}

bool phone_input_poll(struct phone_input_server *s, const char *current, size_t capacity,
                      const struct phone_input_page *page, char *text)
{
    static char response[PHONE_INPUT_TEXT_MAX * 7 + 2048];
    bool got = false;
    if (!s) return false;
    if (s->client == PI_INVALID) {
        PI_SOCKET c = accept(s->listener, NULL, NULL);
        if (c == PI_INVALID) return false;
        if (!set_nonblocking(c)) { pi_close(c); return false; }
        s->client = c;
        s->used = 0;
        s->client_started = plat_now_ms();
    }
    for (;;) {
        int n;
        if (s->used >= sizeof(s->request)) break;
        n = recv(s->client, s->request + s->used, (int)(sizeof(s->request) - s->used), 0);
        if (n <= 0) break;
        s->used += (size_t)n;
    }
    {
        size_t rlen = phone_input_respond(s->request, s->used, s->token, current, capacity, page, text, &got,
                                          response, sizeof(response));
        if (rlen) {
            size_t sent = 0;
            uint32_t start = plat_now_ms();
            while (sent < rlen && plat_now_ms() - start < 500u) {
                int n = send(s->client, response + sent, (int)(rlen - sent), 0);
                if (n > 0) sent += (size_t)n;
                else plat_sleep_ms(2);
            }
            drop_client(s);
        } else if (plat_now_ms() - s->client_started > 3000u) {
            drop_client(s);   /* slow or idle client */
        }
    }
    return got;
}

void phone_input_stop(struct phone_input_server *s)
{
    if (!s) return;
    drop_client(s);
    if (s->listener != PI_INVALID) pi_close(s->listener);
    free(s);
}
