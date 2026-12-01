#include "http.h"
#include "performance.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _XBOX
#  include <winsock2.h>
#  define sock_close closesocket
#  define sock_again() (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAETIMEDOUT)
#else
#  include <errno.h>
#  include <strings.h>
#  include <unistd.h>
#  include <fcntl.h>
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <arpa/inet.h>
#  define sock_close close
#  define sock_again() (errno == EAGAIN)
#endif

#include <mbedtls/ssl.h>
#include <mbedtls/sha256.h>
#include <mbedtls/rsa.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>   /* only for the MBEDTLS_ERR_NET_* codes */

#define MAX_RESPONSE (4 * 1024 * 1024)

static void format_ipv4(char address[64],struct in_addr ip)
{
    unsigned long value=ntohl(ip.s_addr);
    snprintf(address,64,"%lu.%lu.%lu.%lu",(value>>24)&255ul,
        (value>>16)&255ul,(value>>8)&255ul,value&255ul);
}

bool http_resolve_host(const char *name,char address[64],volatile int *cancel)
{
    size_t len=strlen(name);
    if(!len || len>=64 || strspn(name,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-.")!=len)
        return false;
    if(cancel && plat_atomic_load(cancel))return false;
    struct in_addr ip;
    ip.s_addr=inet_addr(name);
    if(ip.s_addr!=INADDR_NONE && ip.s_addr!=0){
        format_ipv4(address,ip);
        return true;
    }
#ifdef _XBOX
    XNDNS *dns=NULL;
    if(XNetDnsLookup(name,NULL,&dns)!=0 || !dns)return false;
    uint32_t start=plat_now_ms();
    while(((volatile XNDNS*)dns)->iStatus==WSAEINPROGRESS && plat_now_ms()-start<2000u &&
          (!cancel || !plat_atomic_load(cancel)))
        plat_sleep_ms(10);
    bool ok=dns->iStatus==0 && dns->cina>0 && (!cancel || !plat_atomic_load(cancel));
    if(ok)format_ipv4(address,dns->aina[0]);
    XNetDnsRelease(dns);
    return ok;
#else
    return false;
#endif
}

struct conn {
    int fd;
    bool tls;
    bool trace;
    bool probe;
    uint32_t deadline;
    volatile int *cancel;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_pk_context client_key;
};

static bool probe_live(const struct conn *c)
{
    return (int32_t)(c->deadline-plat_now_ms())>0 && (!c->cancel || !plat_atomic_load(c->cancel));
}
static bool probe_wait(struct conn *c,bool writing)
{
    while(probe_live(c)) {
        int32_t rem=(int32_t)(c->deadline-plat_now_ms());
        if(rem<=0)return false;
        int wait_ms=rem<10?rem:10;
        fd_set ready,errors;FD_ZERO(&ready);FD_ZERO(&errors);FD_SET(c->fd,&ready);FD_SET(c->fd,&errors);
        struct timeval tv;tv.tv_sec=0;tv.tv_usec=wait_ms*1000;
        int n=select(c->fd+1,writing?NULL:&ready,writing?&ready:NULL,&errors,&tv);
        if(n<0 || FD_ISSET(c->fd,&errors))return false;
        if(n>0)return true;
    }
    return false;
}
static bool probe_open(struct conn *c,const char *host,int port,int timeout_ms,volatile int *cancel)
{
    memset(c,0,sizeof(*c));c->fd=-1;c->probe=true;c->cancel=cancel;
    c->deadline=plat_now_ms()+(uint32_t)timeout_ms;
    if(timeout_ms<=0 || !probe_live(c))return false;
    struct sockaddr_in sa;memset(&sa,0,sizeof(sa));sa.sin_family=AF_INET;sa.sin_port=htons((unsigned short)port);
    sa.sin_addr.s_addr=inet_addr(host);if(sa.sin_addr.s_addr==INADDR_NONE)return false;
    c->fd=(int)socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(c->fd<0)return false;
    {int nodelay=1;setsockopt(c->fd,IPPROTO_TCP,TCP_NODELAY,(const char*)&nodelay,sizeof(nodelay));}
#ifdef _XBOX
    u_long nonblocking=1;if(ioctlsocket(c->fd,FIONBIO,&nonblocking))return false;
#else
    if(fcntl(c->fd,F_SETFL,O_NONBLOCK)<0)return false;
#endif
    int result=connect(c->fd,(struct sockaddr*)&sa,sizeof(sa));
    if(result<0) {
#ifdef _XBOX
        if(WSAGetLastError()!=WSAEWOULDBLOCK && WSAGetLastError()!=WSAEINPROGRESS)return false;
#else
        if(errno!=EINPROGRESS && errno!=EWOULDBLOCK)return false;
#endif
        if(!probe_wait(c,true))return false;
    }
    return probe_live(c);
}

static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    struct conn *c=(struct conn*)ctx;int fd=c->fd;
    int n = (int)send(fd, (const char *)buf, (int)len, 0);

    if (n < 0)
        return sock_again() ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
    return n;
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    struct conn *c=(struct conn*)ctx;int fd=c->fd;
    int n = (int)recv(fd, (char *)buf, (int)len, 0);

    if (n < 0)
        /* Appasset sockets are nonblocking. An empty receive buffer is normal
         * during TLS negotiation; TIMEOUT here aborts the handshake before
         * probe_wait can enforce its bounded readiness/deadline policy. */
        return sock_again() ? (c->probe?MBEDTLS_ERR_SSL_WANT_READ:MBEDTLS_ERR_SSL_TIMEOUT) : MBEDTLS_ERR_NET_RECV_FAILED;
    return n;
}

static bool conn_open(struct conn *c, const char *host, int port, bool https,
                      const struct client_identity *id, int timeout_ms,bool trace,volatile int *cancel)
{
    int ret;
    uint32_t begun=plat_now_ms();char timing[128];

    /* Use the same absolute deadline for every request, including TLS and
     * pairing. SO_RCVTIMEO does not bound blocking connect on Winsock. */
    bool opened=probe_open(c,host,port,timeout_ms,cancel);c->trace=trace;
    if(!opened)return false;
    if(trace && perf_enabled())perf_record(PERF_TCP,(uint64_t)(plat_now_ms()-begun)*1000);
    if(trace){snprintf(timing,sizeof(timing),"[NET] TCP %s:%d: %u ms (ok=%d)\n",host,port,plat_now_ms()-begun,c->fd>=0);plat_log(timing);}
    if (c->fd < 0)
        return false;
    if (!https)
        return true;

    c->tls = true;
    begun=plat_now_ms();
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_pk_init(&c->client_key);
    if (mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0)
        return false;
    /*
     * GameStream hosts use self-signed certificates. Verify the paired DER
     * fingerprint in http_get_impl before sending an authenticated request.
     */
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&c->conf, crypto_rng_callback, crypto_drbg());
    /* Cover HTTP may overlap launch HTTP. Each connection owns RSA blinding
     * state; the paired identity is read-only and the shared DRBG is locked. */
    if(id) {
        if(mbedtls_pk_get_type(&id->key)!=MBEDTLS_PK_RSA ||
           mbedtls_pk_setup(&c->client_key,mbedtls_pk_info_from_type(MBEDTLS_PK_RSA))!=0 ||
           mbedtls_rsa_copy(mbedtls_pk_rsa(c->client_key),mbedtls_pk_rsa(id->key))!=0 ||
           mbedtls_ssl_conf_own_cert(&c->conf,(mbedtls_x509_crt*)&id->cert,&c->client_key)!=0)return false;
    }
    if (mbedtls_ssl_setup(&c->ssl, &c->conf) != 0)
        return false;
    mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, NULL);

    while ((ret = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if(!probe_live(c))return false;
        if(c->probe && (ret==MBEDTLS_ERR_SSL_WANT_READ || ret==MBEDTLS_ERR_SSL_WANT_WRITE) &&
           !probe_wait(c,ret==MBEDTLS_ERR_SSL_WANT_WRITE))return false;
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            char err[128];
            mbedtls_strerror(ret, err, sizeof(err));
            if(trace || perf_enabled())printf("TLS handshake with %s:%d failed: %s\n", host, port, err);
            return false;
        }
    }
    if(trace){perf_record(PERF_TLS,(uint64_t)(plat_now_ms()-begun)*1000);snprintf(timing,sizeof(timing),"[NET] TLS handshake: %u ms\n",plat_now_ms()-begun);plat_log(timing);}
    return true;
}

static void conn_close(struct conn *c)
{
    uint32_t begun=plat_now_ms();
    if (c->tls) {
        /* Best effort only: never wait on a peer to acknowledge cancellation. */
        if(probe_live(c))mbedtls_ssl_close_notify(&c->ssl);
        mbedtls_ssl_free(&c->ssl);
        mbedtls_ssl_config_free(&c->conf);
        mbedtls_pk_free(&c->client_key);
    }
    if (c->fd >= 0)
        sock_close(c->fd);
    c->fd = -1;
    if(c->trace){char timing[80];snprintf(timing,sizeof(timing),"[NET] HTTP close: %u ms\n",plat_now_ms()-begun);plat_log(timing);}
}

static int conn_write(struct conn *c, const char *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        if(c->probe && (!probe_live(c) || (!c->tls && !probe_wait(c,true))))return -1;
        int n = c->tls ? mbedtls_ssl_write(&c->ssl, (const unsigned char *)buf + off, len - off)
                       : (int)send(c->fd, buf + off, (int)(len - off), 0);
        if (c->tls && (n == MBEDTLS_ERR_SSL_WANT_WRITE || n == MBEDTLS_ERR_SSL_WANT_READ)) {
            if(c->probe && !probe_wait(c,n==MBEDTLS_ERR_SSL_WANT_WRITE))return -1;
            continue;
        }
        if(c->probe && !c->tls && n<0 && sock_again())continue;
        if (n <= 0)
            return -1;
        off += (size_t)n;
    }
    return (int)len;
}

/* Returns bytes read, 0 on orderly close, -1 on error/timeout. */
static int conn_read(struct conn *c, char *buf, size_t len)
{
    for (;;) {
        if(c->probe && (!probe_live(c) || (!c->tls && !probe_wait(c,false))))return -1;
        int n = c->tls ? mbedtls_ssl_read(&c->ssl, (unsigned char *)buf, len)
                       : (int)recv(c->fd, buf, (int)len, 0);
        if(c->probe && !c->tls && n<0 && sock_again())continue;
        if (!c->tls)
            return n;
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if(c->probe && !probe_wait(c,n==MBEDTLS_ERR_SSL_WANT_WRITE))return -1;
            continue;
        }
        if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || n == 0)
            return 0;
        return n < 0 ? -1 : n;
    }
}

/* strcasestr, which not every C library has. */
static const char *find_nocase(const char *haystack, const char *needle)
{
    size_t n = strlen(needle);

    for (; *haystack; haystack++)
        if (strncasecmp(haystack, needle, n) == 0)
            return haystack;
    return NULL;
}

/* Decodes a chunked body in place. Returns the new length or -1. */
static long dechunk(char *body, size_t len)
{
    char *in = body, *out = body, *end = body + len;

    while (in < end) {
        char *eol;
        unsigned long size = strtoul(in, &eol, 16);

        eol = strstr(in, "\r\n");
        if (eol == NULL)
            return -1;
        in = eol + 2;
        if (size == 0)
            break;
        if (in + size > end)
            return -1;
        memmove(out, in, size);
        out += size;
        in += size + 2;
    }
    *out = '\0';
    return out - body;
}

static bool http_get_impl(const char *host, int port, bool https, const char *path,
              const struct client_identity *id, int timeout_ms, struct http_response *out,
              bool probe,volatile int *cancel,const unsigned char *expected_peer)
{
    struct conn c;
    char *req, *buf, *hdr_end, *body;
    size_t cap = 16384, len = 0, req_len;
    size_t response_limit=probe?16384:(!strncmp(path,"/appasset",9)?2*1024*1024+16384:MAX_RESPONSE);
    long content_length = -1;
    bool chunked = false;
    bool trace = !probe && strncmp(path,"/appasset",9)!=0;
    int n;

    memset(&c, 0, sizeof(c));
    c.fd = -1;
    memset(out, 0, sizeof(*out));

    req_len = strlen(path) + strlen(host) + 128;
    req = (char *)malloc(req_len);
    buf = (char *)malloc(cap + 1);
    if (req == NULL || buf == NULL) {
        free(req);free(buf);
        return false;
    }
    snprintf(req, req_len,
             "GET %s HTTP/1.1\r\nHost: %s:%d\r\nUser-Agent: Moonlight-Xbox360\r\nConnection: close\r\n\r\n",
             path, host, port);

    if (probe?!probe_open(&c,host,port,timeout_ms,cancel):!conn_open(&c, host, port, https, id, timeout_ms,trace,cancel))
        goto fail;
    if (https) {
        const mbedtls_x509_crt *peer=mbedtls_ssl_get_peer_cert(&c.ssl);
        out->peer_known=peer && mbedtls_sha256_ret(peer->raw.p,peer->raw.len,out->peer,0)==0;
        if(!out->peer_known || (expected_peer && memcmp(expected_peer,out->peer,sizeof(out->peer)))) {
            out->identity_changed=true;
            goto fail;
        }
    }

    if (conn_write(&c, req, strlen(req)) < 0)
        goto fail;

    for (;;) {
        if (len == cap) {
            char *nb;
            if(cap>=response_limit)goto fail;
            cap *= 2;
            if(cap>response_limit)cap=response_limit;
            nb = (char *)realloc(buf, cap + 1);
            if (nb == NULL)
                goto fail;
            buf = nb;
        }
        n = conn_read(&c, buf + len, cap - len);
        if (n < 0)
            goto fail;
        if (n == 0)
            break;
        len += (size_t)n;
        buf[len] = '\0';

        hdr_end = strstr(buf, "\r\n\r\n");
        if (hdr_end && content_length < 0 && !chunked) {
            const char *cl = find_nocase(buf, "\r\nContent-Length:");
            if (cl && cl < hdr_end)
                content_length = strtol(cl + 17, NULL, 10);
            chunked = find_nocase(buf, "\r\nTransfer-Encoding: chunked") != NULL;
        }
        if (hdr_end && content_length >= 0 && (size_t)(hdr_end + 4 - buf) + (size_t)content_length <= len)
            break;
    }
    buf[len] = '\0';

    if (sscanf(buf, "HTTP/%*d.%*d %d", &out->status) != 1)
        goto fail;
    hdr_end = strstr(buf, "\r\n\r\n");
    if (hdr_end == NULL)
        goto fail;
    body = hdr_end + 4;
    out->len = len - (size_t)(body - buf);
    if (content_length >= 0 && (size_t)content_length < out->len)
        out->len = (size_t)content_length;
    memmove(buf, body, out->len);
    buf[out->len] = '\0';
    if (chunked) {
        long l = dechunk(buf, out->len);
        if (l < 0)
            goto fail;
        out->len = (size_t)l;
    }
    out->body = buf;

    free(req);
    conn_close(&c);
    return true;

fail:
    free(req);
    free(buf);
    conn_close(&c);
    return false;
}

bool http_get(const char *host,int port,bool https,const char *path,const struct client_identity *id,int timeout_ms,struct http_response *out)
{
    return http_get_cancel(host,port,https,path,id,timeout_ms,NULL,out);
}

bool http_get_cancel(const char *host,int port,bool https,const char *path,const struct client_identity *id,int timeout_ms,volatile int *cancel,struct http_response *out)
{
    bool trace=strncmp(path,"/appasset",9)!=0;uint32_t begun=plat_now_ms();
    bool ok=http_get_impl(host,port,https,path,id,timeout_ms,out,false,cancel,NULL);
    if(trace){char endpoint[48],line[144];size_t n=strcspn(path,"?");if(n>=sizeof(endpoint))n=sizeof(endpoint)-1;
        memcpy(endpoint,path,n);endpoint[n]=0;
        snprintf(line,sizeof(line),"[NET] HTTP %s done %u ms (ok=%d)\n",endpoint,plat_now_ms()-begun,ok);plat_log(line);}
    return ok;
}

bool http_get_peer(const char *host,int port,const char *path,const struct client_identity *id,
                   int timeout_ms,volatile int *cancel,const unsigned char *expected_peer,
                   struct http_response *out)
{
    return http_get_impl(host,port,true,path,id,timeout_ms,out,false,cancel,expected_peer);
}

bool http_get_plain_probe(const char *host,int port,const char *path,int timeout_ms,
                          volatile int *cancel,struct http_response *out)
{
    return http_get_impl(host,port,false,path,NULL,timeout_ms,out,true,cancel,NULL);
}

void http_response_free(struct http_response *r)
{
    free(r->body);
    r->body = NULL;
    r->len = 0;
}
