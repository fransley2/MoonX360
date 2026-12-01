"""Unpaired first contact: real request()/load_serverinfo()/gs_server_info_port().

Sunshine and Apollo answer an unpaired client's HTTPS /serverinfo with HTTP 200
and <root status_code="401">. That must fall back to plain HTTP (pairing
required) instead of being reported as a changed certificate, while a real
serverinfo with an unknown pin must still be rejected.
"""
from pathlib import Path
import sys
root=Path(__file__).resolve().parents[2]
gs=(root/'src/gamestream.c').read_text(encoding='utf-8')
def function(source,sig):
    a=source.index(sig);b=source.index('{',a)+1;d=1
    while d:d+=(source[b]=='{')-(source[b]=='}');b+=1
    return source[a:b]
fixture=r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Limelight.h>
#include "../src/host_compat.h"
struct client_identity {int unused;};
/* SERVER */
#include "../src/wake.h"
#define UNIQUE_ID "fixture-client"
#define TIMEOUT_MS 10000
static const client_identity *ident;
static volatile int *request_cancel;
static char last_error[256];static gs_error_code last_error_kind;
static uint32_t last_request_ms;static int last_http_status;static unsigned tick;
struct http_response {int status;char *body;size_t len;bool peer_known,identity_changed;unsigned char peer[32];};
enum {HOST_SUNSHINE_UNPAIRED,HOST_PAIRED_UNKNOWN_PIN,HOST_PAIRED_KNOWN_PIN};
static int mode;static int https_calls,http_calls,pin_checks;
static const char *INFO="<root status_code=\"200\"><uniqueid>712D1E01-1957-BD07-9200-999E782339AF</uniqueid><hostname>MoonX360 MPEG-2 Test</hostname>"
 "<appversion>7.1.431.-1</appversion><GfeVersion>3.23.0.74</GfeVersion><HttpsPort>48984</HttpsPort><state>SUNSHINE_SERVER_FREE</state>"
 "<currentgame>0</currentgame><PairStatus>%d</PairStatus></root>";
static bool peer_matches_record(const char*,const unsigned char*){pin_checks++;return mode==HOST_PAIRED_KNOWN_PIN;}
static int plat_atomic_load(volatile int *p){return *p;}
static uint32_t plat_now_ms(){return tick++;}
static void plat_log(const char*){}
static void set_error(const char *format,const char *arg){snprintf(last_error,sizeof(last_error),format,arg?arg:"");}
static void make_uuid(char uuid[37]){strcpy(uuid,"fixture-request");}
void LiInitializeServerInformation(PSERVER_INFORMATION p){memset(p,0,sizeof(*p));}
static void http_response_free(http_response *r){free(r->body);r->body=NULL;}
static void reply(http_response *r,const char *body){r->status=200;r->body=_strdup(body);r->len=strlen(body);}
static bool http_get_cancel(const char*,int port,bool tls,const char *path,const client_identity*,int,volatile int*,http_response *r){
    assert(!tls && port==48989 && !strncmp(path,"/serverinfo?",12));http_calls++;
    char body[1024];snprintf(body,sizeof(body),INFO,0);reply(r,body);return true;
}
static bool http_get_peer(const char*,int port,const char *path,const client_identity*,int,volatile int*,const unsigned char*,http_response *r){
    memset(r,0,sizeof(*r));assert(port==48984 && !strncmp(path,"/serverinfo?",12));https_calls++;
    r->peer_known=true;memset(r->peer,0x5a,sizeof(r->peer));
    if(mode==HOST_SUNSHINE_UNPAIRED){
        reply(r,"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<root status_code=\"401\" query=\"\" status_message=\"The client is not authorized. Certificate verification failed.\"/>");
        return true;
    }
    char body[1024];snprintf(body,sizeof(body),INFO,1);reply(r,body);return true;
}
static bool http_get_plain_probe(const char *a,int b,const char *c,int d,volatile int *e,http_response *f){return http_get_cancel(a,b,false,c,ident,d,e,f);}
/* GS */
static void reset(gs_server *s){memset(s,0,sizeof(*s));https_calls=http_calls=pin_checks=0;last_error_kind=GS_ERROR_NONE;}
int main(){
    gs_server s;
    mode=HOST_SUNSHINE_UNPAIRED;reset(&s);
    assert(gs_server_info_port(&s,"192.168.15.7",48989,4800));
    assert(!s.paired && s.http_port==48989 && s.https_port==48984 && https_calls==1 && http_calls==1);
    assert(!pin_checks && last_error_kind!=GS_ERROR_IDENTITY && !s.peer_known);
    assert(!strcmp(s.uuid,"712D1E01-1957-BD07-9200-999E782339AF") && !strcmp(s.hostname,"MoonX360 MPEG-2 Test"));

    mode=HOST_PAIRED_UNKNOWN_PIN;reset(&s);
    assert(!gs_server_info_port(&s,"192.168.15.7",48989,4800));
    assert(last_error_kind==GS_ERROR_IDENTITY && pin_checks==1 && http_calls==0);

    mode=HOST_PAIRED_KNOWN_PIN;reset(&s);
    assert(gs_server_info_port(&s,"192.168.15.7",48989,4800) && s.paired && s.peer_known && http_calls==0);
    puts("PASS: unpaired Sunshine HTTPS 401 falls back to HTTP for pairing; unknown pins on a real serverinfo are still rejected.");
}
'''
signatures=['static char *xml_get_from(', 'static char *xml_get(', 'static const char *xml_span_find(',
 'static const char *xml_span_text(', 'static bool xml_span_copy(', 'static bool xml_span_identity(',
 'static int xml_root_status(', 'static bool xml_status_ok(', 'static bool request(',
 'static bool load_serverinfo(', 'bool gs_server_info_port(']
code='\n'.join(function(gs,s) for s in signatures)
server=(root/'src/gamestream.h').read_text(encoding='utf-8').split('struct gs_server {',1)[1].split('};',1)[0].join(['struct gs_server {','};'])
Path(sys.argv[1]).write_text(fixture.replace('/* SERVER */',server).replace('/* GS */',code),encoding='utf-8')
