/*
 * GameStream HTTP protocol: server info, pairing, app list, launch, quit.
 * Ported from moonlight-embedded's libgamestream (GPLv3) to mbedTLS and a
 * tiny tag-extracting XML reader.
 */
#include "gamestream.h"
#include "performance.h"
#include "http.h"
#include "wake.h"
#include "performance.h"
#include "platform.h"
#include "config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mbedtls/aes.h>
#include <mbedtls/md.h>
#include <mbedtls/sha1.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>

/* mbedTLS 2.x (Xbox 360 SDK build) has public struct members and a
 * pk_sign without the output size. */
#ifndef MBEDTLS_PRIVATE
#  define MBEDTLS_PRIVATE(member) member
#endif
#ifndef MBEDTLS_PK_SIGNATURE_MAX_SIZE
#  define MBEDTLS_PK_SIGNATURE_MAX_SIZE MBEDTLS_MPI_MAX_SIZE
#endif

#define UNIQUE_ID "0123456789ABCDEF"
#define DEVICE_NAME "xbox360"
#define TIMEOUT_MS 10000
#define PAIR_TIMEOUT_MS 60000   /* waits for the PIN to be typed on the PC */

static const struct client_identity *ident;
static char cert_hex[8192];
static char pairing_client_id[17];
static char last_error[256];
static enum gs_error_code last_error_kind;
static const char *pairing_stage;
const char *gs_pairing_stage(void){return pairing_stage?pairing_stage:"PAIRING";}
static int last_http_status;
static uint32_t last_request_ms;
void gs_request_diagnostics(int *status,uint32_t *elapsed)
{
    *status=last_http_status;
    *elapsed=last_request_ms;
}
static volatile int *request_cancel;
void gs_set_request_cancel(volatile int *cancel){request_cancel=cancel;}
enum gs_error_code gs_error_kind(void){return last_error_kind;}


static const char *(*error_translate)(const char *english);
void gs_set_error_translator(const char *(*translate)(const char *english)){error_translate=translate;}
/* The English format is the catalog key; the host's own text (arg) is kept. */
static void set_error(const char *fmt, const char *arg)
{
    snprintf(last_error, sizeof(last_error), error_translate ? error_translate(fmt) : fmt, arg ? arg : "");
}

const char *gs_error(void)
{
    return last_error;
}

/* ---------------------------------------------------------------- helpers */

static void bytes_to_hex(const unsigned char *in, char *out, size_t len)
{
    static const char hex[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < len; i++) {
        out[i * 2] = hex[in[i] >> 4];
        out[i * 2 + 1] = hex[in[i] & 15];
    }
    out[len * 2] = '\0';
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static size_t hex_to_bytes(const char *in, unsigned char *out, size_t max)
{
    size_t n = strlen(in) / 2, i;

    if (n > max)
        n = max;
    for (i = 0; i < n; i++)
        out[i] = (unsigned char)((hex_val(in[i * 2]) << 4) | hex_val(in[i * 2 + 1]));
    return n;
}

static void make_uuid(char out[37])
{
    unsigned char b[16];
    char hex[33];

    crypto_random(b, sizeof(b));
    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    bytes_to_hex(b, hex, sizeof(b));
    snprintf(out, 37, "%.8s-%.4s-%.4s-%.4s-%.12s", hex, hex + 8, hex + 12, hex + 16, hex + 20);
}

/* Returns a malloc'd copy of the text of the first <tag>...</tag> at or after from. */
static char *xml_get_from(const char *from, const char *tag, const char **after)
{
    char open[64], close[64];
    const char *s, *e;
    char *r;

    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    s = strstr(from, open);
    if (s == NULL)
        return NULL;
    s += strlen(open);
    e = strstr(s, close);
    if (e == NULL)
        return NULL;
    r = (char *)malloc((size_t)(e - s) + 1);
    if (r == NULL)
        return NULL;
    memcpy(r, s, (size_t)(e - s));
    r[e - s] = '\0';
    if (after)
        *after = e + strlen(close);
    return r;
}

static char *xml_get(const char *doc, const char *tag)
{
    return xml_get_from(doc, tag, NULL);
}

/* Borrowed spans are bounded by one App element; no temporary heap strings. */
static const char *xml_span_find(const char *from,const char *end,const char *tag)
{
    size_t length=strlen(tag);
    while(from<end && (size_t)(end-from)>=length) {
        if(*from==*tag && !memcmp(from,tag,length))return from;
        from++;
    }
    return NULL;
}
static const char *xml_span_text(const char *from,const char *end,const char *open,const char *close)
{
    const char *begin=xml_span_find(from,end,open);if(!begin)return NULL;begin+=strlen(open);
    return xml_span_find(begin,end,close)?begin:NULL;
}
static bool xml_span_copy(const char *from,const char *end,const char *open,const char *close,char *out,size_t capacity)
{
    const char *begin=xml_span_find(from,end,open);if(!begin || !capacity)return false;
    begin+=strlen(open);const char *finish=xml_span_find(begin,end,close);if(!finish)return false;
    size_t length=(size_t)(finish-begin);if(length>=capacity)length=capacity-1;
    memcpy(out,begin,length);out[length]=0;return true;
}

static bool xml_span_identity(const char *begin,const char *end,char out[80])
{
    const char *s=xml_span_text(begin,end,"<UUID>","</UUID>");if(!s)return false;
    const char *finish=xml_span_find(s,end,"</UUID>");size_t n=(size_t)(finish-s);
    if(!n || n>=80)return false;memcpy(out,s,n);out[n]=0;return wake_identity_valid(out);
}

/* status_code of the XML root, or -1 when absent. */
static int xml_root_status(const char *doc)
{
    const char *p = doc ? strstr(doc, "status_code=\"") : NULL;
    return p ? atoi(p + 13) : -1;
}

/* Checks <root status_code="200" ...>; records status_message otherwise. */
static bool xml_status_ok(const char *doc)
{
    const char *p = strstr(doc, "status_code=\"");
    int code;

    if (p == NULL) {
        set_error("Malformed response from host", NULL);
        return false;
    }
    code = atoi(p + 13);
    if (code != 200) {
        last_error_kind=code==408?GS_ERROR_TIMEOUT:code==403?GS_ERROR_PERMISSION:code==401?GS_ERROR_PAIRING:code==404?GS_ERROR_APP_MISSING:GS_ERROR_PROTOCOL;
        const char *m = strstr(doc, "status_message=\"");
        char msg[160] = "unknown error";

        if (m) {
            const char *end = strchr(m + 16, '"');
            size_t n = end ? (size_t)(end - (m + 16)) : 0;
            if (n >= sizeof(msg))
                n = sizeof(msg) - 1;
            memcpy(msg, m + 16, n);
            msg[n] = '\0';
        }
        if(code==409 && !strcmp(msg,"A pairing session with this uniqueid already exists"))
            last_error_kind=GS_ERROR_PAIRING_PENDING;
        /* Keep host policy intact; present a stable, translatable explanation.
         * Vibepollo XML-escapes its permission labels (for example &quot;).
         * Avoid displaying that technical status_message verbatim. */
        if (code == 403 || strstr(msg, "Permission denied") || strstr(msg, "permission denied")) {
            if (strstr(msg, "certificate") || strstr(msg, "TLS client identity") || strstr(msg, "revoked"))
                set_error("The host no longer authorizes this device. Check its pairing and permissions on the PC.", NULL);
            else
                set_error("Permission required. Open Sunshine, Apollo or Vibepollo on the PC and enable the required permission for this client (Launch Apps for Play, List Apps for the library, Controller Input for gamepads).", NULL);
        } else
            set_error("Host returned an error: %s", msg);
        return false;
    }
    return true;
}

static bool peer_path(const char *uuid,char path[36])
{
    if(!wake_identity_valid(uuid))return false;
    char key[80];size_t size=strlen(uuid);
    for(size_t i=0;i<size;i++)key[i]=(uuid[i]>='A' && uuid[i]<='Z')?uuid[i]+'a'-'A':uuid[i];
    unsigned char digest[32];
    if(mbedtls_sha256_ret((const unsigned char*)key,size,digest,0)!=0)return false;
    /* Keep the filename, including the recovery suffix, within FATX limits. */
    memcpy(path,"hp-",3);bytes_to_hex(digest,path+3,16);
    return true;
}

/* A one-byte record is an explicit, recoverable reset for just this UUID. */
static int read_peer_record(const char *path,unsigned char peer[32])
{
    size_t len=0;
    errno=0;char *stored=storage_read(path,&len);
    if(!stored)return errno==ENOENT?0:-1;
    int result=(len==32)?1:(len==1 && !stored[0])?0:-1;
    if(result==1)memcpy(peer,stored,32);
    free(stored);
    return result;
}

static bool peer_matches_record(const char *uuid,const unsigned char *peer)
{
    char path[36];unsigned char stored[32];
    if(!peer_path(uuid,path))return false;
    int status=read_peer_record(path,stored);
    return status==0 || (status==1 && !memcmp(stored,peer,32));
}

bool gs_remember_peer(const struct gs_server *srv)
{
    char path[36];unsigned char stored[32];
    if(!srv->peer_known || !peer_path(srv->uuid,path))return false;
    int status=read_peer_record(path,stored);
    if(status!=0)return status==1 && !memcmp(stored,srv->peer,32);
    return storage_write(path,srv->peer,sizeof(srv->peer));
}

bool gs_reset_saved_peer(const char *uuid)
{
    char path[36];const unsigned char reset=0;
    return peer_path(uuid,path) && storage_write(path,&reset,sizeof(reset));
}

bool gs_use_saved_peer(struct gs_server *srv,const char *uuid)
{
    char path[36];
    srv->peer_known=false;
    if(!uuid || !*uuid)return true;
    if(!peer_path(uuid,path))return false;
    int status=read_peer_record(path,srv->peer);
    srv->peer_known=status==1;
    return status>=0;
}

static bool request(struct gs_server *srv, bool https, const char *path_and_query, int timeout_ms,
                    struct http_response *resp)
{
    volatile int *cancel=srv->cancel?srv->cancel:request_cancel;
    last_error_kind=GS_ERROR_NONE;last_error[0]=0;
    char request_log[256];size_t endpoint=strcspn(path_and_query,"?");if(endpoint>40)endpoint=40;
    snprintf(request_log,sizeof(request_log),"[HOST] request endpoint=%.*s host=%s app=%d cancel=%d\n",(int)endpoint,path_and_query,srv->uuid,srv->current_game,cancel?plat_atomic_load(cancel):0);plat_log(request_log);
    uint32_t begun=plat_now_ms();
    bool ok=https?http_get_peer(srv->address,srv->https_port,path_and_query,ident,timeout_ms,cancel,srv->peer_known?srv->peer:NULL,resp):
                  http_get_cancel(srv->address,srv->http_port,false,path_and_query,ident,timeout_ms,cancel,resp);
    last_request_ms=plat_now_ms()-begun;
    last_http_status=ok?resp->status:0;
    if (!ok) {
        if(https && resp->identity_changed){
            last_error_kind=GS_ERROR_IDENTITY;
            set_error("This PC's certificate changed.",NULL);
            return false;
        }
        last_error_kind=cancel && plat_atomic_load(cancel)?GS_ERROR_CANCELLED:GS_ERROR_UNREACHABLE;
        if(last_error_kind!=GS_ERROR_CANCELLED && plat_now_ms()-begun>=(uint32_t)timeout_ms)
            last_error_kind=GS_ERROR_TIMEOUT;
        set_error(last_error_kind==GS_ERROR_CANCELLED?"Connection cancelled":"Could not reach this PC on the local network.", NULL);
        return false;
    }
    /* Sunshine/Apollo answer an unpaired client's HTTPS serverinfo with HTTP 200
     * and <root status_code="401">, without a uniqueid. That is "pairing
     * required", not a changed certificate: leave it to load_serverinfo so the
     * plain-HTTP fallback runs. Pin only a successful XML response. */
    if(https && resp->status==200 && !srv->peer_known && !strncmp(path_and_query,"/serverinfo?",12) &&
       xml_root_status(resp->body)==200) {
        char *uuid=xml_get(resp->body,"uniqueid");
        bool match=resp->peer_known && uuid && peer_matches_record(uuid,resp->peer);
        free(uuid);
        if(!match){
            http_response_free(resp);
            last_error_kind=GS_ERROR_IDENTITY;
            set_error("This PC's certificate changed.",NULL);
            return false;
        }
        memcpy(srv->peer,resp->peer,sizeof(srv->peer));srv->peer_known=true;
    }
    snprintf(request_log,sizeof(request_log),"[HOST] response endpoint=%.*s host=%s status=%d\n",(int)endpoint,path_and_query,srv->uuid,resp->status);plat_log(request_log);
    if (resp->status != 200) {
        last_error_kind=resp->status==408?GS_ERROR_TIMEOUT:resp->status==403?GS_ERROR_PERMISSION:resp->status==401?GS_ERROR_PAIRING:resp->status==404?GS_ERROR_APP_MISSING:GS_ERROR_PROTOCOL;
        if (resp->status == 403) {
            set_error("Permission required. Open Sunshine, Apollo or Vibepollo on the PC and enable the required permission for this client (Launch Apps for Play, List Apps for the library, Controller Input for gamepads).", NULL);
            http_response_free(resp);
            return false;
        }
        char code[16];
        snprintf(code, sizeof(code), "%d", resp->status);
        set_error("Host replied with HTTP %s", code);
        http_response_free(resp);
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------- API */

bool gs_init(const struct client_identity *id)
{
    size_t len = strlen(id->cert_pem);
    unsigned char digest[32];

    if (len > (sizeof(cert_hex)-1)/2 ||
        mbedtls_sha256_ret(id->cert.raw.p,id->cert.raw.len,digest,0)!=0)
        return false;
    bytes_to_hex((const unsigned char *)id->cert_pem, cert_hex, len);
    /* A host keys pending PIN requests by uniqueid. Different console
     * certificates need distinct slots, and retries must reuse their own. */
    bytes_to_hex(digest,pairing_client_id,8);
    ident=id;
    return true;
}

static bool load_serverinfo(struct gs_server *srv, bool https)
{
    struct http_response r;
    char path[256], uuid[37];
    char *paired, *current, *appver, *state, *codec, *https_port, *gfever;
    bool ok = false;

    make_uuid(uuid);
    snprintf(path, sizeof(path), "/serverinfo?uniqueid=%s&uuid=%s", UNIQUE_ID, uuid);
    if(srv->wake_cancel && !https) {
        if(!http_get_plain_probe(srv->address,srv->http_port,path,srv->info_timeout_ms,srv->wake_cancel,&r))return false;
        if(r.status!=200){http_response_free(&r);return false;}
    } else if (!request(srv, https, path, srv->info_timeout_ms?srv->info_timeout_ms:TIMEOUT_MS, &r))
        return false;
    if (!xml_status_ok(r.body)) {
        http_response_free(&r);
        return false;
    }

    gs_host_parse(&srv->metadata,r.body,https);
    /* Clear identity before parsing: omitted UUID is never the previous UUID. */
    srv->uuid[0]=0;srv->hostname[0]=0;srv->mac[0]=0;
    paired = xml_get(r.body, "PairStatus");
    current = xml_get(r.body, "currentgame");
    appver = xml_get(r.body, "appversion");
    state = xml_get(r.body, "state");
    codec = xml_get(r.body, "ServerCodecModeSupport");
    https_port = xml_get(r.body, "HttpsPort");
    gfever = xml_get(r.body, "GfeVersion");
    {
        char *mac=xml_get(r.body,"mac");
        if(mac){unsigned char bytes[6];if(wake_mac(mac,bytes))strcpy(srv->mac,mac);free(mac);}
        char *uid=xml_get(r.body,"uniqueid");
        if(uid) {if(wake_identity_valid(uid))snprintf(srv->uuid,sizeof(srv->uuid),"%s",uid);free(uid);}
        char *name = xml_get(r.body, "hostname");
        if (name) {
            snprintf(srv->hostname, sizeof(srv->hostname), "%s", name);
            free(name);
        }
    }

    uint32_t current_id=0;
    bool current_valid=current && gs_u32_text(current,&current_id) && current_id<=2147483647u;
    if (appver && state && current_valid &&
        ((strstr(state,"_SERVER_BUSY") && current_id>0) || (strstr(state,"_SERVER_FREE") && current_id==0))) {
        srv->paired = paired && strcmp(paired, "1") == 0;
        snprintf(srv->app_version, sizeof(srv->app_version), "%s", appver);
        snprintf(srv->gfe_version, sizeof(srv->gfe_version), "%s", gfever ? gfever : "");
        srv->server_major_version = atoi(appver);
        srv->is_nvidia = strstr(state, "MJOLNIR") != NULL;
        srv->codec_mode_support = codec ? atoi(codec) : SCM_H264;
        srv->current_game = (int)current_id;
        {
            char line[160];
            snprintf(line,sizeof(line),"[HOST] serverinfo state=%.48s currentgame=%d active_app=%d\n",
                     state,atoi(current),srv->current_game);
            plat_log(line);
        }
        uint32_t secure_port=0;
        if(https_port && gs_u32_text(https_port,&secure_port) && secure_port>0 && secure_port<=65535)
            srv->https_port=(unsigned short)secure_port;
        ok = true;
    } else {
        srv->current_game=-1;
        last_error_kind=GS_ERROR_PROTOCOL;
        set_error("Host sent incomplete or invalid server info", NULL);
    }

    free(paired);
    free(current);
    free(appver);
    free(state);
    free(codec);
    free(https_port);
    free(gfever);
    http_response_free(&r);
    return ok;
}

bool gs_server_info(struct gs_server *srv, const char *address)
{
    return gs_server_info_port(srv,address,47989,0);
}
bool gs_server_info_port(struct gs_server *srv,const char *address,unsigned short port,int timeout_ms)
{
    srv->wake_cancel=NULL;
    srv->info_timeout_ms=timeout_ms>0?timeout_ms:4800;
    snprintf(srv->address, sizeof(srv->address), "%s", address);
    srv->http_port = port?port:47989;
    if (!srv->https_port)
        srv->https_port = srv->http_port>5?(unsigned short)(srv->http_port-5):47984;

    /*
     * Sunshine always reports PairStatus 0 over plain HTTP; only the HTTPS
     * endpoint (which checks our client certificate) says we're paired. So
     * try HTTPS first and fall back to HTTP when the host refuses us there,
     * which is what happens before pairing.
     */
    uint32_t info_deadline=plat_now_ms()+(uint32_t)(timeout_ms>0?timeout_ms:4800);
    unsigned short attempted_https_port=srv->https_port;
    if (!load_serverinfo(srv, true)) {
        if(last_error_kind==GS_ERROR_IDENTITY)return false;
        if((srv->cancel && plat_atomic_load(srv->cancel)) || (request_cancel && plat_atomic_load(request_cancel)))return false;
        int32_t remaining=(int32_t)(info_deadline-plat_now_ms());if(remaining<=0)return false;
        srv->info_timeout_ms=remaining;
        if (!load_serverinfo(srv, false))
            return false;
        srv->paired = false;
        /* A compatible host may advertise a TLS port unrelated to HTTP-5.
         * Retry only that newly advertised port, within the original budget. */
        remaining=(int32_t)(info_deadline-plat_now_ms());
        if(srv->https_port!=attempted_https_port && remaining>0 &&
           (!srv->cancel || !plat_atomic_load(srv->cancel)) && (!request_cancel || !plat_atomic_load(request_cancel))) {
            struct gs_server plain=*srv;srv->info_timeout_ms=remaining;
            if(!load_serverinfo(srv,true)){
                if(last_error_kind==GS_ERROR_IDENTITY)return false;
                *srv=plain;
            }
        }
    }

    LiInitializeServerInformation(&srv->info);
    srv->info.address = srv->address;
    srv->info.serverInfoAppVersion = srv->app_version;
    srv->info.serverInfoGfeVersion = srv->gfe_version;
    srv->info.serverCodecModeSupport = srv->codec_mode_support;

    if (srv->server_major_version < 3) {
        set_error("Host software is too old", NULL);
        return false;
    }
    return true;
}

/* Availability only; pairing remains on the existing authenticated path. */
bool gs_wake_probe(struct gs_server *srv,const char *address,unsigned short port,int timeout_ms,volatile int *cancel)
{
    snprintf(srv->address,sizeof(srv->address),"%s",address);srv->http_port=port;
    srv->info_timeout_ms=timeout_ms;srv->wake_cancel=cancel;
    return load_serverinfo(srv,false) && srv->server_major_version>=3;
}

static void hash_for_version(int major, const unsigned char *in, size_t len, unsigned char out[32])
{
    if (major >= 7)
        mbedtls_sha256(in, len, out, 0);
    else
        mbedtls_sha1(in, len, out);
}

static void aes_ecb(const unsigned char key[16], bool encrypt, const unsigned char *in, unsigned char *out, size_t len)
{
    mbedtls_aes_context aes;
    size_t i;

    mbedtls_aes_init(&aes);
    if (encrypt)
        mbedtls_aes_setkey_enc(&aes, key, 128);
    else
        mbedtls_aes_setkey_dec(&aes, key, 128);
    for (i = 0; i + 16 <= len; i += 16)
        mbedtls_aes_crypt_ecb(&aes, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, in + i, out + i);
    mbedtls_aes_free(&aes);
}

/* Sends one /pair step and checks <paired>1</paired>. Keeps r on success. */
static bool pair_step(struct gs_server *srv, bool https, const char *query, int timeout_ms, struct http_response *r)
{
    char *paired;
    bool ok;

    if (!request(srv, https, query, timeout_ms, r))
        return false;
    if (!xml_status_ok(r->body)) {
        http_response_free(r);
        return false;
    }
    paired = xml_get(r->body, "paired");
    ok = paired && strcmp(paired, "1") == 0;
    free(paired);
    if (!ok) {
        last_error_kind=GS_ERROR_PAIRING;
        set_error("Pairing was rejected.", NULL);
        http_response_free(r);
    }
    return ok;
}

static bool start_pairing(struct gs_server *srv,char *url,size_t url_max,
                          char pair_id[17],unsigned char salt[16],struct http_response *response)
{
    char uuid[37],salt_hex[33];
    snprintf(pair_id,17,"%s",srv->is_nvidia?UNIQUE_ID:pairing_client_id);
    for(int attempt=0;attempt<2;attempt++) {
        crypto_random(salt,16);
        bytes_to_hex(salt,salt_hex,16);
        make_uuid(uuid);
        snprintf(url,url_max,"/pair?uniqueid=%s&uuid=%s&devicename=%s&updateState=1&phrase=getservercert&salt=%s&clientcert=%s",
                 pair_id,uuid,DEVICE_NAME,salt_hex,cert_hex);
        if(pair_step(srv,false,url,PAIR_TIMEOUT_MS,response))return true;
        volatile int *cancel=srv->cancel?srv->cancel:request_cancel;
        if(attempt || srv->is_nvidia || last_error_kind!=GS_ERROR_PAIRING_PENDING ||
           (cancel && plat_atomic_load(cancel)))return false;
        /* Sunshine can keep the old request after the console stops waiting.
         * Change the session ID only on its explicit duplicate response. */
        unsigned char next_id[8];
        crypto_random(next_id,sizeof(next_id));
        bytes_to_hex(next_id,pair_id,sizeof(next_id));
        if(!strcmp(pair_id,pairing_client_id))pair_id[15]=pair_id[15]=='0'?'1':'0';
    }
    return false;
}

bool gs_pair(struct gs_server *srv, const char *pin)
{
    const size_t url_max = 16384;
    char *url = (char *)malloc(url_max);
    char uuid[37], *s;
    unsigned char candidate_peer[32];
    unsigned char salt[16], aes_key[32], salt_pin[20];
    unsigned char challenge[16], challenge_enc[16];
    unsigned char resp_enc[64], resp_dec[64];
    unsigned char client_secret[16];
    unsigned char hash[32], hash_enc[32];
    unsigned char *pairing_secret = NULL, *plaincert = NULL, *cr_buf = NULL, *signature = NULL;
    char hex[512];
    struct http_response r = { 0 };
    mbedtls_x509_crt server_cert;
    size_t sig_len, plaincert_len, ps_len, cr_len, response_bytes;
    int hash_len = srv->server_major_version >= 7 ? 32 : 20;
    bool ok = false;

    pairing_stage="PAIRING_PREPARE";
    if(!url || !ident || !pin || strlen(pin)!=4 || strspn(pin,"0123456789")!=4 ||
       !wake_identity_valid(srv->uuid)){
        free(url);
        last_error_kind=GS_ERROR_PAIRING;
        set_error("Pairing could not start. Check the selected PC and client certificate.",NULL);
        return false;
    }
    mbedtls_x509_crt_init(&server_cert);

    if (srv->paired) {
        /* A repeated action must not revoke a working certificate. */
        free(url);
        mbedtls_x509_crt_free(&server_cert);
        return true;
    }

    char pair_id[17];
    pairing_stage="PAIRING_WAIT_PIN";
    /* 1. Send our cert with a salt; the host shows a PIN prompt. */
    if (!start_pairing(srv,url,url_max,pair_id,salt,&r))
        goto out;
    s = xml_get(r.body, "plaincert");
    http_response_free(&r);
    if (s == NULL) {
        set_error("Host did not send its certificate (another pairing in progress?)", NULL);
        goto out;
    }
    plaincert = (unsigned char *)malloc(strlen(s) / 2 + 1);
    if (plaincert == NULL) {
        free(s);
        goto out;
    }
    plaincert_len = hex_to_bytes(s, plaincert, strlen(s) / 2);
    plaincert[plaincert_len] = '\0';
    free(s);
    if (mbedtls_x509_crt_parse(&server_cert, plaincert, plaincert_len + 1) != 0) {
        set_error("Could not parse the host's certificate", NULL);
        goto out;
    }
    if(mbedtls_sha256_ret(server_cert.raw.p,server_cert.raw.len,candidate_peer,0)!=0 ||
       !peer_matches_record(srv->uuid,candidate_peer) ||
       (srv->peer_known && memcmp(srv->peer,candidate_peer,sizeof(candidate_peer)))) {
        last_error_kind=GS_ERROR_IDENTITY;
        set_error("This PC's certificate changed.",NULL);
        goto out;
    }

    /* AES key = first 16 bytes of hash(salt || PIN). */
    memcpy(salt_pin, salt, 16);
    memcpy(salt_pin + 16, pin, 4);
    hash_for_version(srv->server_major_version, salt_pin, sizeof(salt_pin), aes_key);

    pairing_stage="PAIRING_VERIFY_PIN";
    /* 2. Encrypted random challenge. */
    crypto_random(challenge, sizeof(challenge));
    aes_ecb(aes_key, true, challenge, challenge_enc, sizeof(challenge));
    bytes_to_hex(challenge_enc, hex, sizeof(challenge_enc));
    make_uuid(uuid);
    snprintf(url, url_max, "/pair?uniqueid=%s&uuid=%s&devicename=%s&updateState=1&clientchallenge=%s",
             pair_id, uuid, DEVICE_NAME, hex);
    if (!pair_step(srv, false, url, TIMEOUT_MS, &r))
        goto out;
    s = xml_get(r.body, "challengeresponse");
    http_response_free(&r);
    response_bytes=((size_t)hash_len+16u+15u)&~15u;
    if (s == NULL || strlen(s) != response_bytes*2 || strspn(s,"0123456789abcdefABCDEF")!=response_bytes*2) {
        free(s);
        set_error("Bad challenge response from host", NULL);
        goto out;
    }
    memset(resp_enc, 0, sizeof(resp_enc));
    hex_to_bytes(s, resp_enc, sizeof(resp_enc));
    free(s);
    aes_ecb(aes_key, false, resp_enc, resp_dec, response_bytes);

    /* 3. hash(server challenge || our cert signature || client secret). */
    crypto_random(client_secret, sizeof(client_secret));
    sig_len = ident->cert.MBEDTLS_PRIVATE(sig).len;
    cr_len = 16 + sig_len + sizeof(client_secret);
    cr_buf = (unsigned char *)malloc(cr_len);
    if (cr_buf == NULL)
        goto out;
    memcpy(cr_buf, resp_dec + hash_len, 16);
    memcpy(cr_buf + 16, ident->cert.MBEDTLS_PRIVATE(sig).p, sig_len);
    memcpy(cr_buf + 16 + sig_len, client_secret, sizeof(client_secret));
    memset(hash, 0, sizeof(hash));
    hash_for_version(srv->server_major_version, cr_buf, cr_len, hash);
    aes_ecb(aes_key, true, hash, hash_enc, sizeof(hash));
    bytes_to_hex(hash_enc, hex, sizeof(hash_enc));
    make_uuid(uuid);
    snprintf(url, url_max, "/pair?uniqueid=%s&uuid=%s&devicename=%s&updateState=1&serverchallengeresp=%s",
             pair_id, uuid, DEVICE_NAME, hex);
    if (!pair_step(srv, false, url, TIMEOUT_MS, &r))
        goto out;
    s = xml_get(r.body, "pairingsecret");
    http_response_free(&r);
    if (s == NULL || strlen(s) / 2 <= 16 || (strlen(s)&1) ||
        strspn(s,"0123456789abcdefABCDEF")!=strlen(s)) {
        free(s);
        set_error("Bad pairing secret from host", NULL);
        goto out;
    }
    ps_len = strlen(s) / 2;
    pairing_secret = (unsigned char *)malloc(ps_len);
    if (pairing_secret == NULL) {
        free(s);
        goto out;
    }
    hex_to_bytes(s, pairing_secret, ps_len);
    free(s);

    /* The host signed its secret with the cert it sent us: verify (MITM check). */
    {
        unsigned char h[32];
        mbedtls_sha256(pairing_secret, 16, h, 0);
        if (mbedtls_pk_verify(&server_cert.pk, MBEDTLS_MD_SHA256, h, 32,
                              pairing_secret + 16, ps_len - 16) != 0) {
            set_error("Host signature check failed (possible MITM, or wrong PIN)", NULL);
            goto out;
        }
    }

    /* The signed secret must also prove knowledge of the PIN-derived key.
     * Moonlight Qt nvpairingmanager.cpp uses this same challenge binding. */
    free(cr_buf);cr_buf=NULL;
    sig_len=server_cert.MBEDTLS_PRIVATE(sig).len;
    cr_len=sizeof(challenge)+sig_len+16;
    cr_buf=(unsigned char *)malloc(cr_len);
    if(!cr_buf)goto out;
    memcpy(cr_buf,challenge,sizeof(challenge));
    memcpy(cr_buf+sizeof(challenge),server_cert.MBEDTLS_PRIVATE(sig).p,sig_len);
    memcpy(cr_buf+sizeof(challenge)+sig_len,pairing_secret,16);
    hash_for_version(srv->server_major_version,cr_buf,cr_len,hash);
    if(memcmp(resp_dec,hash,hash_len)){
        last_error_kind=GS_ERROR_PAIRING;
        set_error("The PC did not accept this PIN.",NULL);
        goto out;
    }

    pairing_stage="PAIRING_AUTHORIZE";
    /* 4. Send our secret signed with our key. */
    {
        unsigned char h[32];
        size_t olen = 0;
        unsigned char *cps;

        signature = (unsigned char *)malloc(MBEDTLS_PK_SIGNATURE_MAX_SIZE);
        if (signature == NULL)
            goto out;
        mbedtls_sha256(client_secret, sizeof(client_secret), h, 0);
#if MBEDTLS_VERSION_MAJOR >= 3
        if (mbedtls_pk_sign((mbedtls_pk_context *)&ident->key, MBEDTLS_MD_SHA256, h, 32, signature,
                            MBEDTLS_PK_SIGNATURE_MAX_SIZE, &olen, crypto_rng_callback, crypto_drbg()) != 0) {
#else
        if (mbedtls_pk_sign((mbedtls_pk_context *)&ident->key, MBEDTLS_MD_SHA256, h, 32, signature,
                            &olen, crypto_rng_callback, crypto_drbg()) != 0) {
#endif
            set_error("Signing failed", NULL);
            goto out;
        }
        cps = (unsigned char *)malloc(sizeof(client_secret) + olen);
        if (cps == NULL)
            goto out;
        memcpy(cps, client_secret, sizeof(client_secret));
        memcpy(cps + sizeof(client_secret), signature, olen);
        {
            char *cps_hex = (char *)malloc((sizeof(client_secret) + olen) * 2 + 1);
            if (cps_hex == NULL) {
                free(cps);
                goto out;
            }
            bytes_to_hex(cps, cps_hex, sizeof(client_secret) + olen);
            make_uuid(uuid);
            snprintf(url, url_max, "/pair?uniqueid=%s&uuid=%s&devicename=%s&updateState=1&clientpairingsecret=%s",
                     pair_id, uuid, DEVICE_NAME, cps_hex);
            free(cps_hex);
        }
        free(cps);
    }
    if (!pair_step(srv, false, url, TIMEOUT_MS, &r))
        goto out;
    http_response_free(&r);

    pairing_stage="PAIRING_VERIFY_TLS";
    /* 5. Confirm over HTTPS with our client certificate. */
    memcpy(srv->peer,candidate_peer,sizeof(candidate_peer));srv->peer_known=true;
    make_uuid(uuid);
    snprintf(url, url_max, "/pair?uniqueid=%s&uuid=%s&devicename=%s&updateState=1&phrase=pairchallenge",
             pair_id, uuid, DEVICE_NAME);
    if (!pair_step(srv, true, url, TIMEOUT_MS, &r))
        goto out;
    http_response_free(&r);
    if((srv->cancel && plat_atomic_load(srv->cancel)) ||
       (request_cancel && plat_atomic_load(request_cancel))) {
        last_error_kind=GS_ERROR_CANCELLED;
        goto out;
    }
    pairing_stage="PAIRING_SAVE";
    if(!gs_remember_peer(srv)){
        last_error_kind=GS_ERROR_PAIRING;
        set_error("The PC approved pairing, but its certificate could not be saved.",NULL);
        goto out;
    }

    srv->paired = true;
    ok = true;

out:
    mbedtls_x509_crt_free(&server_cert);
    free(url);
    free(plaincert);
    free(cr_buf);
    free(pairing_secret);
    free(signature);
    return ok;
}

bool gs_unpair(struct gs_server *srv)
{
    struct http_response r;
    char path[256], uuid[37];

    make_uuid(uuid);
    snprintf(path, sizeof(path), "/unpair?uniqueid=%s&uuid=%s", UNIQUE_ID, uuid);
    if (!request(srv, false, path, TIMEOUT_MS, &r))
        return false;
    http_response_free(&r);
    srv->paired = false;
    return true;
}

int gs_applist(struct gs_server *srv, struct gs_app *apps, int max_apps)
{
    struct http_response r;
    char path[256], uuid[37];
    const char *p;
    int n = 0;

    if(srv->metadata.caps.permissions && !srv->metadata.caps.app_list) {
        last_error_kind=GS_ERROR_PERMISSION;set_error("Permission required. Enable List Apps for this client on the PC.",NULL);return -1;
    }
    make_uuid(uuid);
    snprintf(path, sizeof(path), "/applist?uniqueid=%s&uuid=%s", UNIQUE_ID, uuid);
    if (!request(srv, true, path, TIMEOUT_MS, &r))
        return -1;
    if (!xml_status_ok(r.body)) {
        http_response_free(&r);
        return -1;
    }

    if(!strstr(r.body,"<root") || !strstr(r.body,"</root>")) {
        last_error_kind=GS_ERROR_PROTOCOL;
        set_error("The PC sent an invalid application list.",NULL);
        http_response_free(&r);
        return -1;
    }
    p = r.body;
    while(n<max_apps) {
        const char *begin=strstr(p,"<App>");if(!begin)break;begin+=5;
        const char *end=strstr(begin,"</App>");if(!end)break;
        char title[sizeof(apps[0].name)];
        const char *id=xml_span_text(begin,end,"<ID>","</ID>");
        if(xml_span_copy(begin,end,"<AppTitle>","</AppTitle>",title,sizeof(title)) &&
           id) {
            const char *id_end=xml_span_find(id,end,"</ID>");char numeric[16];uint32_t number=0;
            size_t digits=id_end?(size_t)(id_end-id):0;
            if(!digits || digits>=sizeof(numeric)){p=end+6;continue;}
            memcpy(numeric,id,digits);numeric[digits]=0;
            if(!gs_u32_text(numeric,&number) || !number || number>2147483647u){p=end+6;continue;}
            int appid=(int)number;bool duplicate=false;
            for(int i=0;i<n;i++)if(apps[i].id==appid)duplicate=true;
            if(duplicate){p=end+6;continue;}
            memset(apps+n,0,sizeof(apps[n]));apps[n].id=appid;memcpy(apps[n].name,title,strlen(title)+1);
            char stable[80];if(xml_span_identity(begin,end,stable)) {
                snprintf(apps[n].uuid,sizeof(apps[n].uuid),"%s",stable);srv->metadata.caps.stable_app_uuid=true;
            }
            n++;
        }
        p=end+6;
    }
    /* An ambiguous extension must fall back to numeric IDs, never merge two
     * distinct apps into one cover/history identity. */
    for(int i=0;i<n;i++)if(apps[i].uuid[0]) {
        bool duplicate=false;for(int j=i+1;j<n;j++)if(apps[j].uuid[0] && wake_identity(apps[i].uuid,apps[j].uuid))duplicate=true;
        if(duplicate){char uuid[80];strcpy(uuid,apps[i].uuid);for(int j=i;j<n;j++)if(apps[j].uuid[0] && wake_identity(uuid,apps[j].uuid))apps[j].uuid[0]=0;}
    }
    if(n==0 && strstr(r.body,"<App>")) {
        last_error_kind=GS_ERROR_PROTOCOL;
        set_error("The PC sent an invalid application list.",NULL);
        http_response_free(&r);
        return -1;
    }
    srv->metadata.caps.stable_app_uuid=false;
    for(int i=0;i<n;i++)if(apps[i].uuid[0])srv->metadata.caps.stable_app_uuid=true;
    http_response_free(&r);
    return n;
}

bool gs_launch(struct gs_server *srv, STREAM_CONFIGURATION *cfg, int app_id, bool sops, bool local_audio)
{
    struct http_response r;
    char path[1024], uuid[37], rikey[33];
    char *result, *session;
    uint32_t rikeyid;
    int fps;
    bool resume;

    if(app_id<=0){last_error_kind=GS_ERROR_APP_MISSING;set_error("Invalid app ID",NULL);return false;}
    char expected_host[80];snprintf(expected_host,sizeof(expected_host),"%s",srv->uuid);
    /* Cached state can outlive a crash, host restart or a game closed on PC.
     * Never resume another app and relabel it as the requested one. */
    if (!load_serverinfo(srv,true))
        return false;
    if(!wake_identity_valid(expected_host) || !wake_identity_valid(srv->uuid) || !wake_identity(expected_host,srv->uuid)){last_error_kind=GS_ERROR_IDENTITY;set_error("The PC at this IP has a different identity. Choose the intended PC again in Hosts.",NULL);return false;}
    if(!srv->paired) {
        last_error_kind=GS_ERROR_PAIRING;
        set_error("Pair this console on the PC before starting an app.",NULL);
        return false;
    }
    if (srv->current_game && srv->current_game != app_id) {
        last_error_kind=GS_ERROR_APP_MISSING;
        set_error("Another app is running on the PC. Return to the app list to select or close it.",NULL);
        return false;
    }
    resume = srv->current_game != 0;
    srv->launch_resumed=resume;

    crypto_random(cfg->remoteInputAesKey, sizeof(cfg->remoteInputAesKey));
    memset(cfg->remoteInputAesIv, 0, sizeof(cfg->remoteInputAesIv));
    crypto_random(cfg->remoteInputAesIv, sizeof(rikeyid));
    memcpy(&rikeyid, cfg->remoteInputAesIv, sizeof(rikeyid));   /* big-endian = network order */
    bytes_to_hex((const unsigned char *)cfg->remoteInputAesKey, rikey, sizeof(cfg->remoteInputAesKey));

    /* GFE misbehaves with fps > 60 when SOPS is on. */
    fps = (srv->is_nvidia && cfg->fps > 60) ? 0 : cfg->fps;

    char negotiation[240];snprintf(negotiation,sizeof(negotiation),
        "[HOST] launch mode=%dx%dx%d refresh_x100=%d permissions=%d virtual_display_capable=%d (host software: %s)\n",
        cfg->width,cfg->height,fps,cfg->clientRefreshRateX100,srv->metadata.caps.permissions,
        srv->metadata.caps.virtual_display,gs_host_type_name(srv->metadata.type));plat_log(negotiation);
    make_uuid(uuid);
    snprintf(path, sizeof(path),
             "/%s?uniqueid=%s&uuid=%s&appid=%d&mode=%dx%dx%d&additionalStates=1&sops=%d&rikey=%s&rikeyid=%d"
             "&localAudioPlayMode=%d&surroundAudioInfo=%d&remoteControllersBitmap=%d&gcmap=%d%s",
             resume ? "resume" : "launch", UNIQUE_ID, uuid, app_id, cfg->width, cfg->height, fps,
             sops ? 1 : 0, rikey, (int)rikeyid, local_audio ? 1 : 0,
             SURROUNDAUDIOINFO_FROM_AUDIO_CONFIGURATION(cfg->audioConfiguration), 0xF, 0xF,
             LiGetLaunchUrlQueryParameters());
    perf_request_fps(PERF_FPS_LAUNCH_REQUEST,fps,cfg->clientRefreshRateX100);

    /* One bounded launch request. Do not retry permission/protocol failures. */
    if (!request(srv, true, path, 15000, &r))
        return false;
    if (!xml_status_ok(r.body)) {
        http_response_free(&r);
        return false;
    }

    result = xml_get(r.body, "gamesession");
    if (result == NULL)
        result = xml_get(r.body, "resume");
    if (result == NULL || strcmp(result, "0") == 0) {
        free(result);
        set_error("Host refused to start the app", NULL);
        http_response_free(&r);
        return false;
    }
    free(result);

    session = xml_get(r.body, "sessionUrl0");
    free(srv->rtsp_session_url);
    srv->rtsp_session_url = session;
    srv->info.rtspSessionUrl = session;
    srv->current_game = app_id;


    http_response_free(&r);
    return true;
}

bool gs_quit(struct gs_server *srv)
{
    struct http_response r;
    char path[256], uuid[37];
    char *result;
    bool ok;

    int requested_app=srv->current_game;char expected_host[80];snprintf(expected_host,sizeof(expected_host),"%s",srv->uuid);
    /* Refresh the authenticated control state, independently from video RTSP. */
    if(!load_serverinfo(srv,true))return false;
    if(!wake_identity_valid(expected_host) || !wake_identity_valid(srv->uuid) || !wake_identity(expected_host,srv->uuid)){last_error_kind=GS_ERROR_IDENTITY;set_error("The PC at this IP has a different identity. Choose the intended PC again in Hosts.",NULL);return false;}
    if(!srv->current_game)return true;
    if(!srv->paired) {
        last_error_kind=GS_ERROR_PAIRING;
        set_error("Pair this console on the PC before stopping an app.",NULL);
        return false;
    }
    if(requested_app && srv->current_game!=requested_app){last_error_kind=GS_ERROR_APP_MISSING;set_error("The running app changed. Refresh the library before stopping it.",NULL);return false;}
    make_uuid(uuid);
    snprintf(path, sizeof(path), "/cancel?uniqueid=%s&uuid=%s", UNIQUE_ID, uuid);
    if (!request(srv, true, path, 30000, &r))
        return false;
    ok = xml_status_ok(r.body);
    result = ok ? xml_get(r.body, "cancel") : NULL;
    ok = ok && result && strcmp(result, "1") == 0;
    free(result);
    http_response_free(&r);
    if (ok) {
        srv->current_game = 0;
    }
    else {
        if(last_error_kind==GS_ERROR_NONE)last_error_kind=GS_ERROR_PROTOCOL;
        if(!last_error[0])set_error("Host refused to quit the app or does not support cancel", NULL);
    }
    return ok;
}

/* Only stop the confirmed previous session. The caller launches separately,
 * after refreshing its app list; a cancel acknowledgement alone is not idle. */
bool gs_switch_app(struct gs_server *srv, int expected_previous_app, int target_app)
{
    char expected_host[80];
    int saved_timeout=srv->info_timeout_ms;
    bool ok=false;
    uint32_t deadline;
    if(target_app<=0 || expected_previous_app<0){
        last_error_kind=GS_ERROR_APP_MISSING;set_error("Invalid app ID",NULL);return false;
    }
    snprintf(expected_host,sizeof(expected_host),"%s",srv->uuid);
    srv->info_timeout_ms=500;
    if(!load_serverinfo(srv,true))goto done;
    if(!wake_identity_valid(expected_host) || !wake_identity_valid(srv->uuid) ||
       !wake_identity(expected_host,srv->uuid))goto identity_changed;
    if(!srv->current_game || srv->current_game==target_app){ok=true;goto done;}
    if(srv->current_game!=expected_previous_app)goto app_changed;
    /* gs_quit refreshes again and guards the confirmed app before /cancel. */
    if(!gs_quit(srv))goto done;
    deadline=plat_now_ms()+5000;
    for(;;){
        int32_t remaining=(int32_t)(deadline-plat_now_ms());
        volatile int *cancel=srv->cancel?srv->cancel:request_cancel;
        if(cancel && plat_atomic_load(cancel)){
            last_error_kind=GS_ERROR_CANCELLED;set_error("Connection cancelled",NULL);goto done;
        }
        if(remaining<=0){
            last_error_kind=GS_ERROR_PROTOCOL;set_error("The PC did not confirm that the app stopped in time.",NULL);goto done;
        }
        srv->info_timeout_ms=remaining<500?remaining:500;
        if(!load_serverinfo(srv,true))goto done;
        if(!wake_identity_valid(srv->uuid) || !wake_identity(expected_host,srv->uuid))goto identity_changed;
        if(!srv->current_game){ok=true;goto done;}
        if(srv->current_game!=expected_previous_app)goto app_changed;
        remaining=(int32_t)(deadline-plat_now_ms());
        if(remaining>0)plat_sleep_ms((unsigned int)(remaining<100?remaining:100));
    }
identity_changed:
    last_error_kind=GS_ERROR_IDENTITY;
    set_error("The PC at this IP has a different identity. Choose the intended PC again in Hosts.",NULL);
    goto done;
app_changed:
    last_error_kind=GS_ERROR_APP_MISSING;
    set_error("The running app changed. Refresh the library before stopping it.",NULL);
done:
    srv->info_timeout_ms=saved_timeout;
    return ok;
}

bool gs_app_art(struct gs_server *srv, int app_id, unsigned char **data, size_t *len)
{
    struct http_response r;
    char path[256], uuid[37];

    make_uuid(uuid);
    snprintf(path, sizeof(path), "/appasset?uniqueid=%s&uuid=%s&appid=%d&AssetType=2&AssetIdx=0",
             UNIQUE_ID, uuid, app_id);
    /* Independent response/error storage: never overwrite a simultaneous launch error. */
    if (!http_get_peer(srv->address,srv->https_port,path,ident,2000,srv->cancel,srv->peer_known?srv->peer:NULL,&r)) {
        if(perf_enabled()){char line[128];snprintf(line,sizeof(line),"[ART] app=%d HTTPS request failed port=%d\n",app_id,srv->https_port);plat_log(line);}
        return false;
    }
    if(perf_enabled()){char line[128];snprintf(line,sizeof(line),"[ART] app=%d HTTP status=%d bytes=%u\n",app_id,r.status,(unsigned)r.len);plat_log(line);}
    if (r.status!=200 || r.len == 0) {
        http_response_free(&r);
        return false;
    }
    *data = (unsigned char *)r.body;
    *len = r.len;
    return true;
}

void gs_server_free(struct gs_server *srv)
{
    free(srv->rtsp_session_url);
    srv->rtsp_session_url = NULL;
    srv->info.rtspSessionUrl = NULL;
}

void gs_stream_reset(struct gs_server *srv)
{
    free(srv->rtsp_session_url);srv->rtsp_session_url=NULL;srv->info.rtspSessionUrl=NULL;
    srv->launch_resumed=false;srv->cancel=NULL;srv->wake_cancel=NULL;srv->info_timeout_ms=0;
}
