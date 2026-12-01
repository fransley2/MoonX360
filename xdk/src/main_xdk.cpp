/*
 * Moonlight for Xbox 360, Xbox 360 SDK build: a regular title (.xex) that
 * starts from the dashboard or Aurora. Brings up graphics and the network,
 * provides the platform layer for the shared app (src/app.c) and keeps the
 * settings and client certificate next to the .xex (game:\moonlight).
 */
#include "xdk.h"
#include "crt_output_bridge.h"
#include "../../src/performance.h"

#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/config.h"
#include "../../src/ui_layout_geometry.h"
#include "../../src/aurora_launch.h"
#define STORAGE_OS_ERROR() ((unsigned)GetLastError())
#include "../../src/safe_storage.h"
#include "../../src/platform.h"
#include "../../src/ui/canvas.h"
#include "../../src/ui/image.h"
#include "../../src/ui/ui.h"
#include "../../src/ui/draw.h"
#include "../../src/ui/present_stats.h"
#include "../../src/diagnostic_ring.h"

static struct diagnostic_ring diagnostic_log;
static CRITICAL_SECTION diagnostic_lock;
static volatile LONG diagnostic_enabled;
static bool diagnostic_initialized;
static volatile bool diagnostic_save_failed;
static char previous_log[DIAG_SNAPSHOT_BYTES];
static char previous_shutdown[256], previous_phase[256];
static struct diagnostic_ring connection_trace;
static CRITICAL_SECTION connection_trace_lock;
static bool connection_trace_ready;

#ifdef MOONX_XCLOUD_VIDEO
void xcloud_video_run(const char *path);
#endif

static void diagnostic_add(const char *line)
{
    if (!diagnostic_enabled) return;
    EnterCriticalSection(&diagnostic_lock);
    diagnostic_ring_add(&diagnostic_log, GetTickCount(), line);
    LeaveCriticalSection(&diagnostic_lock);
}

static void diagnostic_store(const char *name, const char *text, size_t length)
{
    if (!storage_write(name, text, length)) diagnostic_save_failed = true;
}

/* ------------------------------------------------------------ platform layer */

/* Cold path only: observes affinity/priority without changing scheduling. */
extern "C" void xdk_audit_thread(const char *name)
{
    char line[192];DWORD hw=GetCurrentProcessorNumber();
    snprintf(line,sizeof(line),"thread %s id=%u hw=%u core=%u priority=%d\n",name,
        GetCurrentThreadId(),hw,hw/2,GetThreadPriority(GetCurrentThread()));
    plat_log(line);
}

uint32_t plat_now_ms(void)
{
    return (uint32_t)GetTickCount();
}

void plat_sleep_ms(unsigned int ms)
{
    Sleep(ms);
}
int plat_atomic_load(volatile int *value) {return (int)InterlockedCompareExchange((volatile LONG*)value,0,0);}
void plat_atomic_store(volatile int *value,int next) {InterlockedExchange((volatile LONG*)value,(LONG)next);}

struct plat_thread {
    HANDLE handle;
    void *(*fn)(void *);
    void *arg;
};

static DWORD WINAPI thread_entry(LPVOID p)
{
    plat_thread *t = (plat_thread *)p;
    t->fn(t->arg);
    return 0;
}

plat_thread *plat_thread_start(void *(*fn)(void *), void *arg)
{
    plat_thread *t = (plat_thread *)calloc(1, sizeof(*t));

    if (t == NULL)
        return NULL;
    t->fn = fn;
    t->arg = arg;
    t->handle = CreateThread(NULL, 512 * 1024, thread_entry, t, 0, NULL);
    if (t->handle == NULL) {
        free(t);
        return NULL;
    }
    return t;
}

void plat_thread_join(plat_thread *t)
{
    WaitForSingleObject(t->handle, INFINITE);
    CloseHandle(t->handle);
    free(t);
}

/* Decodes on another core so the menu stays smooth while covers load. */
uint32_t *plat_decode_art(const unsigned char *data, size_t len, int tw, int th)
{
    PerfScope timing(PERF_COVER_DECODE);
    DWORD prev = XSetThreadProcessor(GetCurrentThread(), HW_THREAD_ART);
    uint32_t *full, *scaled = NULL;
    int w, h;

    full = image_decode_argb(data, len, &w, &h);
    if (full)
        scaled = image_scale_cover(full, w, h, tw, th);
    free(full);
    if (prev != (DWORD)-1)
        XSetThreadProcessor(GetCurrentThread(), prev);
    return scaled;
}

static const char *network_ip_text(void);
const char *plat_console_ip(void)
{
    return network_ip_text();
}

void plat_fixup_config(struct config *cfg)
{
    cfg->renderer = 0;   /* always the GPU here */
    if (cfg->decoder_backend == VIDEO_DECODER_SYSTEM_GPU)
        cfg->decoder_backend = VIDEO_DECODER_FFMPEG;
}

bool plat_has_renderer_choice(void)
{
    return false;
}

/* Debug log: each line is broadcast as one UDP datagram to port 47555 on the
 * LAN, so xdk/scripts/log_listener.py on the PC can show it live. */
#define LOG_PORT 47555
static SOCKET log_sock = INVALID_SOCKET;

static void log_init(void)
{
    BOOL on = TRUE;
    u_long nonblocking=1;

    /* May run on the network worker: publish the socket only once ready. */
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s != INVALID_SOCKET) {
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof(on));
        if(ioctlsocket(s,FIONBIO,&nonblocking)!=0){closesocket(s);return;}
        MemoryBarrier();
        log_sock = s;
    }
}

void plat_log(const char *line)
{
    struct sockaddr_in to;
    char buf[600];
    int n;

    diagnostic_add(line);
    if(!strncmp(line,"[NET]",5)||!strncmp(line,"[SYSUI]",7)) {
        OutputDebugStringA(line);
        if(connection_trace_ready) {
            EnterCriticalSection(&connection_trace_lock);
            diagnostic_ring_add(&connection_trace,GetTickCount(),line);
            LeaveCriticalSection(&connection_trace_lock);
        }
    }
    if (log_sock == INVALID_SOCKET || video_xdk_is_streaming())
        return;
    n = snprintf(buf, sizeof(buf), "%8lu %s", GetTickCount(), line);
    if (n < 0)
        return;
    if (n > (int)sizeof(buf) - 1)
        n = (int)sizeof(buf) - 1;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(LOG_PORT);
    to.sin_addr.s_addr = INADDR_BROADCAST;
    sendto(log_sock, buf, n, 0, (const struct sockaddr *)&to, sizeof(to));
}

/* ------------------------------------------------------------ milestones */
static volatile LONG milestone_tick[MS_COUNT];   /* 0 = not reached; tick+1 */
static DWORD milestone_base;
static const char *const milestone_names[MS_COUNT]={
    "entry","gfx_ready","menu_draw","menu_presented","first_input","hosts_shown",
    "network_ready","host_online","decoder_ready","stream_requested","first_decoded",
    "first_stream_presented"};
void plat_milestone(int id)
{
    if(id<0 || id>=MS_COUNT)return;
    if(InterlockedCompareExchange(&milestone_tick[id],(LONG)(GetTickCount()+1),0)!=0)return;
    if(id==MS_ENTRY)milestone_base=GetTickCount();
    if(id==MS_FIRST_DECODED || id==MS_FIRST_STREAM_PRESENTED)return; /* streaming: no I/O */
    char line[96];
    snprintf(line,sizeof(line),"[MILESTONE] %s +%u ms\n",milestone_names[id],(unsigned)(GetTickCount()-milestone_base));
    OutputDebugStringA(line);plat_log(line);
}
void plat_milestone_report(const char *reason)
{
    char line[600];int n=snprintf(line,sizeof(line),"[MILESTONES] %s:",reason?reason:"report");
    for(int i=0;i<MS_COUNT && n>0 && n<(int)sizeof(line)-40;i++) {
        LONG t=InterlockedCompareExchange(&milestone_tick[i],0,0);
        if(t)n+=snprintf(line+n,sizeof(line)-n," %s=%u",milestone_names[i],(unsigned)((DWORD)(t-1)-milestone_base));
        else n+=snprintf(line+n,sizeof(line)-n," %s=-",milestone_names[i]);
    }
    if(n>0 && n<(int)sizeof(line)-2){line[n++]='\n';line[n]=0;}
    OutputDebugStringA(line);plat_log(line);
}

/* ------------------------------------------------------------ cadence */
/* Startup cadence probe (first 12 s after the first menu frame, then off).
 * Series 0 = UI presents, series 1 = menu input polls (the loop that
 * accepts commands; the home screen only presents when something changes,
 * so poll cadence is the responsiveness metric). Microsecond QPC timing. */
struct cadence { LONGLONG last; unsigned n; unsigned short ms10[2048]; };
static struct cadence cad[2];
static LONGLONG cad_first, cad_freq;
static bool cad_done;
static void cadence_report(void)
{
    for(int k=0;k<2;k++) {
        struct cadence *c=&cad[k];unsigned n=c->n<2048?c->n:2048;
        static unsigned hist[4096];memset(hist,0,sizeof(hist));
        unsigned worst=0,miss17=0,miss33=0;double sum=0;
        for(unsigned i=0;i<n;i++){unsigned v=c->ms10[i];hist[v<4095?v:4095]++;sum+=v;if(v>worst)worst=v;if(v>167)miss17++;if(v>333)miss33++;}
        unsigned p[3]={0,0,0};const unsigned pct[3]={50,95,99};
        for(int q=0;q<3;q++){unsigned acc=0;for(unsigned v=0;v<4096;v++){acc+=hist[v];if(n && acc*100>=n*pct[q]){p[q]=v;break;}}}
        char line[220];
        snprintf(line,sizeof(line),"[CADENCE] %s n=%u p50=%.1f p95=%.1f p99=%.1f max=%.1f ms rate=%.1f/s >16.7ms=%u >33ms=%u\n",
            k?"menu_poll":"ui_present",n,p[0]/10.0,p[1]/10.0,p[2]/10.0,worst/10.0,n?10000.0*n/sum:0.0,miss17,miss33);
        plat_log(line);
    }
}
void startup_cadence_note(int series)
{
    if(cad_done || series<0 || series>1)return;
    LARGE_INTEGER now;QueryPerformanceCounter(&now);
    if(!cad_freq){LARGE_INTEGER f;QueryPerformanceFrequency(&f);cad_freq=f.QuadPart;}
    if(!cad_first){if(series!=0)return;cad_first=now.QuadPart;}
    struct cadence *c=&cad[series];
    if(c->last) {
        LONGLONG d=(now.QuadPart-c->last)*10000/cad_freq;   /* 0.1 ms units */
        if(c->n<2048)c->ms10[c->n]=(unsigned short)(d>65535?65535:d);
        if(d>=1000){char g[96];snprintf(g,sizeof(g),"[CADENCE] gap series=%d %u ms at +%u ms\n",series,(unsigned)(d/10),(unsigned)((now.QuadPart-cad_first)*1000/cad_freq));plat_log(g);}
        c->n++;
    }
    c->last=now.QuadPart;
    if((now.QuadPart-cad_first)>=12*cad_freq){cad_done=true;cadence_report();plat_milestone_report("startup");}
}

/* ------------------------------------------------------------ storage */

/* game: is the folder the .xex was started from. */
static const char storage_root[] = "game:\\moonlight";
static bool storage_ok;
static struct moonx_launch_data direct_launch_data;
static bool direct_launch_ready;
typedef char moonx_main_abi_check[(sizeof(moonx_launch_data)==468 &&
    offsetof(moonx_launch_data,checksum)==464)?1:-1];
static DWORD direct_trace_started;
static bool direct_trace_writable;
static const char direct_trace_path[]="game:\\moonlight\\direct-launch.log";

static void direct_trace_stage(const char *format,...)
{
    char detail[256],line[320];va_list args;
    va_start(args,format);vsnprintf(detail,sizeof(detail),format,args);va_end(args);
    snprintf(line,sizeof(line),"[%u ms] %s\n",(unsigned)(GetTickCount()-direct_trace_started),detail);
    OutputDebugStringA(line);
    if(direct_trace_writable){
        FILE *f=fopen(direct_trace_path,"ab");
        if(f){fputs(line,f);fflush(f);fclose(f);}
        else direct_trace_writable=false;
    }
}
static void direct_trace_begin(void)
{
    /* First action at entry: truncate stale evidence, then close after every stage. */
    FILE *f=fopen(direct_trace_path,"wb");
    if(!f){CreateDirectoryA("game:\\moonlight",NULL);f=fopen(direct_trace_path,"wb");}
    direct_trace_writable=f!=NULL;
    if(f){fflush(f);fclose(f);}
    direct_trace_started=GetTickCount();
    direct_trace_stage("[MAIN 01] MoonX360 entry build=%s %s ABI=%u log=%s",
        __DATE__,__TIME__,(unsigned)sizeof(moonx_launch_data),direct_trace_writable?"open":"unavailable");
}
void plat_direct_launch_stage(const char *stage)
{if(stage)direct_trace_stage("[MAIN] %s",stage);}

bool plat_direct_launch_read(struct moonx_launch_data *out)
{
    if(!out || !direct_launch_ready)return false;
    *out=direct_launch_data;direct_launch_ready=false;
    return true;
}

void plat_shutdown_stage(const char *stage)
{
    diagnostic_store("shutdown-stage.txt", stage, strlen(stage));
    diagnostic_add(stage);
}

bool plat_has_diagnostics(void) { return true; }
void plat_connection_trace_flush(void) {
    if(!connection_trace_ready)return;
    char text[DIAG_SNAPSHOT_BYTES];size_t n;
    EnterCriticalSection(&connection_trace_lock);n=diagnostic_ring_read(&connection_trace,text,sizeof(text));LeaveCriticalSection(&connection_trace_lock);
    storage_write("connection-timing.txt",text,n);
}
void plat_release_menu_textures(void) { gfx_release_ui_textures(); }

static void read_previous(const char *name, char *out, size_t capacity)
{
    if (!capacity) return;
    char *text = storage_read(name, NULL);
    snprintf(out, capacity, "%s", text ? text : "No saved record.\n");
    out[capacity - 1] = '\0';
    free(text);
}

void plat_diagnostics_configure(bool enabled)
{
    if (!diagnostic_initialized) {
        InitializeCriticalSection(&diagnostic_lock);
        read_previous("last-log.txt", previous_log, sizeof(previous_log));
        read_previous("shutdown-stage.txt", previous_shutdown, sizeof(previous_shutdown));
        read_previous("diagnostic-stage.txt", previous_phase, sizeof(previous_phase));
        diagnostic_initialized = true;
    }
    if (enabled && !diagnostic_enabled) {
        diagnostic_save_failed = false;
        InterlockedExchange(&diagnostic_enabled, 1);
        plat_diagnostics_checkpoint("Diagnostic capture enabled\n");
    } else if (!enabled && diagnostic_enabled) {
        plat_diagnostics_flush();
        InterlockedExchange(&diagnostic_enabled, 0);
    }
}

void plat_diagnostics_checkpoint(const char *phase)
{
    if (!diagnostic_enabled) return;
    diagnostic_add(phase);
    diagnostic_store("diagnostic-stage.txt", phase, strlen(phase));
}

void plat_diagnostics_flush(void)
{
    char text[DIAG_SNAPSHOT_BYTES];
    size_t n;
    if (!diagnostic_enabled) return;
    EnterCriticalSection(&diagnostic_lock);
    n = diagnostic_ring_read(&diagnostic_log, text, sizeof(text));
    LeaveCriticalSection(&diagnostic_lock);
    diagnostic_store("last-log.txt", text, n);
}

void plat_diagnostics_read(char *out, size_t capacity, bool previous)
{
    int n;
    if (!capacity) return;
    if (previous) {
        snprintf(out, capacity, "Previous run: last shutdown phase:\n%s\nLast diagnostic checkpoint:\n%s\nLast saved log (may predate a sudden crash):\n%s",
                 previous_shutdown, previous_phase, previous_log);
        out[capacity - 1] = '\0';
        return;
    }
    n = snprintf(out, capacity, "Current run - capture %s; RAM ring, last %d lines.%s\n",
                 diagnostic_enabled ? "ON" : "OFF", DIAG_LOG_LINES,
                 diagnostic_save_failed ? " Save failed: check writable folder." : "");
    if (n < 0 || (size_t)n >= capacity) { out[capacity - 1] = '\0'; return; }
    if (diagnostic_initialized) {
        EnterCriticalSection(&diagnostic_lock);
        diagnostic_ring_read(&diagnostic_log, out + n, capacity - n);
        LeaveCriticalSection(&diagnostic_lock);
    }
}

bool storage_init(void)
{
    DWORD attr;

    CreateDirectoryA(storage_root, NULL);
    attr = GetFileAttributesA(storage_root);
    storage_ok = attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
    return storage_ok;
}

const char *storage_dir(void)
{
    return storage_ok ? storage_root : NULL;
}

char *storage_read(const char *name, size_t *len)
{
    char path[128];
    FILE *f;
    char *buf;
    long size;

    if (!storage_ok) {errno=EIO;return NULL;}
    snprintf(path, sizeof(path), "%s\\%s", storage_root, name);
    f = fopen(path, "rb");
    if(!f && errno==ENOENT && storage_recoverable_name(name)){char backup[160];snprintf(backup,sizeof(backup),"%s.bak",path);f=fopen(backup,"rb");}
    if (f == NULL)
        return NULL;
    if(fseek(f,0,SEEK_END)!=0){fclose(f);errno=EIO;return NULL;}
    size = ftell(f);
    if(size<0 || ((!strcmp(name,"profiles-a.tsv") || !strcmp(name,"profiles-b.tsv")) && size>=CONFIG_PROFILES_BYTES) ||
       (!strcmp(name,"home-wallpaper.png") && size>8*1024*1024) ||
       (!strcmp(name,"sessions.tsv") && size>16384) ||
       ((!strcmp(name,"launch-settings.tsv") || !strcmp(name,"launch-settings.tsv.bak")) && size>8192) ||
       (!strcmp(name,"game-bindings.tsv") && size>8192) ||
       (!strcmp(name,"profile-link-pending.tsv") && size>34816) ||
       ((!strcmp(name,"aurora-shortcuts.dat") || !strcmp(name,"aurora-shortcuts.dat.bak")) && size>65536) ||
       (!strncmp(name,"app-catalog-",12) && size>12288) ||
       (!strncmp(name,"hp-",3) && size>32)) {fclose(f);errno=ERANGE;return NULL;}
    if(fseek(f,0,SEEK_SET)!=0){fclose(f);errno=EIO;return NULL;}
    buf = (char *)malloc(size + 1);
    if (buf && fread(buf, 1, size, f) != (size_t)size) {
        free(buf);
        buf = NULL;errno=EIO;
    }
    fclose(f);
    if (buf) {
        buf[size] = '\0';
        if (len)
            *len = (size_t)size;
    }
    return buf;
}

static void storage_log_failure(const char *path)
{
    const struct storage_write_diagnostic *d=&storage_write_diagnostic;
    char line[320];snprintf(line,sizeof(line),"[STORAGE] path=%s stage=%s errno=%d os=%u expected=%u written/read=%u\n",
        path,d->stage?d->stage:"unknown",d->error,d->os_error,(unsigned)d->expected,(unsigned)d->actual);
    plat_log(line);errno=d->error;
}
bool storage_write(const char *name, const void *data, size_t len)
{
    char path[128];bool ok=false;
    int n=snprintf(path,sizeof(path),"%s\\%s",storage_root,name);
    if(n<0 || (size_t)n>=sizeof(path)) {
        storage_write_failed("path",EINVAL,0,len,0);storage_log_failure(name);return false;
    }
    DWORD attr=GetFileAttributesA(storage_root);DWORD os=GetLastError();
    if(!storage_ok || attr==INVALID_FILE_ATTRIBUTES || !(attr&FILE_ATTRIBUTE_DIRECTORY)) {
        storage_write_failed("storage-directory",EIO,os,len,0);storage_log_failure(path);return false;
    }
    if(storage_recoverable_name(name))ok=storage_replace_file(path,data,len);
    else {
        errno=0;FILE *f=fopen(path,"wb");int e=errno;unsigned error=GetLastError();
        if(!f)storage_write_failed("open",e,error,len,0);
        else {
            errno=0;size_t written=fwrite(data,1,len,f);e=errno;error=GetLastError();
            if(written!=len){fclose(f);storage_write_failed("write",e,error,len,written);}
            else {errno=0;int rc=fclose(f);e=errno;error=GetLastError();ok=rc==0;if(!ok)storage_write_failed("close",e,error,len,written);}
        }
    }
    if(!ok)storage_log_failure(path);
    return ok;
}

/* Session reports are otherwise overwritten by the next stream. Keep five
 * bounded, per-installation snapshots, committed only after all copies work.
 * This runs after transport and decoder teardown, never on a video worker. */
void plat_archive_session_reports(void)
{
    static const struct {const char *name;bool required;} reports[] = {
        {"last-session.txt",true}, {"decoder-session.txt",true},
        {"seamless-session.txt",false}, {"smoothing-session.txt",false}, {"network-session.txt",false}, {"refresh-frame-trace.txt",false},
        {"performance-session.txt",true}, {"present-trace.txt",true},
        {"last-log.txt",true}, {"h264-parallel-session.txt",true},
        {"h264-parallel-trace.txt",true}, {"h264-stage-session.txt",false},
        {"latency-capture.txt",false}, {"frame-cadence.txt",false}, {"frame-pacing-session.txt",false},
    };
    char *state;size_t state_len=0;
    unsigned slot=1,next=2,count=0;
    char manifest_name[64],manifest[2048],entries[1536];size_t used=0;
    SYSTEMTIME utc;
    int n;
    if(!storage_dir())return;
    state=storage_read("session-archive-next.txt",&state_len);
    if(state) {
        unsigned parsed=0;
        if(state_len<16 && sscanf(state,"%u",&parsed)==1 && parsed>=1 && parsed<=5)
            slot=parsed;
        free(state);
    }
    next=slot==5?1:slot+1;
    GetSystemTime(&utc);
    snprintf(manifest_name,sizeof(manifest_name),"session-archive-%u-index.txt",slot);
    n=snprintf(manifest,sizeof(manifest),
        "schema=1\nstatus=writing\nslot=%u\nutc=%04u-%02u-%02uT%02u:%02u:%02uZ\n",
        slot,utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond);
    if(n<=0 || (size_t)n>=sizeof(manifest) ||
       !storage_write(manifest_name,manifest,(size_t)n))return;
    for(unsigned i=0;i<sizeof(reports)/sizeof(reports[0]);i++) {
        char source[128],archive[96];FILE *f;long size;char *bytes;
        n=snprintf(source,sizeof(source),"%s\\%s",storage_root,reports[i].name);
        if(n<=0 || (size_t)n>=sizeof(source))return;
        f=fopen(source,"rb");
        if(!f) {
            if(!reports[i].required && errno==ENOENT)continue;
            plat_log("[DIAGNOSTIC] session archive source unavailable\n");
            return;
        }
        if(fseek(f,0,SEEK_END)!=0 || (size=ftell(f))<0 || size>65536 ||
           fseek(f,0,SEEK_SET)!=0) {
            fclose(f);plat_log("[DIAGNOSTIC] session archive source invalid\n");return;
        }
        bytes=(char*)malloc((size_t)size+1);
        if(!bytes) {fclose(f);return;}
        bool read_ok=fread(bytes,1,(size_t)size,f)==(size_t)size;
        if(fclose(f)!=0)read_ok=false;
        if(!read_ok) {free(bytes);plat_log("[DIAGNOSTIC] session archive read failed\n");return;}
        n=snprintf(archive,sizeof(archive),"session-archive-%u-%s",slot,reports[i].name);
        if(n<=0 || (size_t)n>=sizeof(archive) ||
           !storage_write(archive,bytes,(size_t)size)) {free(bytes);return;}
        free(bytes);
        n=snprintf(entries+used,sizeof(entries)-used,"file=%s,bytes=%u\n",archive,(unsigned)size);
        if(n<=0 || (size_t)n>=sizeof(entries)-used)return;
        used+=(size_t)n;count++;
    }
    if(count<7)return;
    n=snprintf(manifest,sizeof(manifest),
        "schema=1\nstatus=complete\nslot=%u\nutc=%04u-%02u-%02uT%02u:%02u:%02uZ\nreports=%u\n%.*s",
        slot,utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,count,(int)used,entries);
    if(n<=0 || (size_t)n>=sizeof(manifest))return;
    /* The slot manifest commits the snapshot; individual copied reports remain
     * directly inspectable even if this final write fails. */
    if(!storage_write(manifest_name,manifest,(size_t)n))return;
    char next_text[8];n=snprintf(next_text,sizeof(next_text),"%u\n",next);
    if(n>0 && (size_t)n<sizeof(next_text))
        storage_write("session-archive-next.txt",next_text,(size_t)n);
}

/* ------------------------------------------------------------ startup */

extern "C" void gfx_ui_present_stats(struct ui_present_stats *out);

static bool startup_splash_active, startup_splash_submitted;
static uint32_t startup_splash_visible_ms;

static void splash(const char *status)
{
    if(!startup_splash_active) {
        ui_draw_splash(status,plat_now_ms());
        ui_present();
        return;
    }
    struct ui_present_stats before,after;
    if(!startup_splash_submitted)gfx_ui_present_stats(&before);
    ui_draw_startup_splash(status,plat_now_ms());
    ui_present();
    if(!startup_splash_submitted) {
        gfx_ui_present_stats(&after);
        if(after.outcome[UI_PRESENT_SUBMITTED]!=before.outcome[UI_PRESENT_SUBMITTED]) {
            startup_splash_visible_ms=plat_now_ms();
            startup_splash_submitted=true;
        }
    }
}

void plat_finish_startup_splash(void)
{
    if(!startup_splash_active)return;
    const uint32_t visible_ms=ui_motion_enabled()?450u:300u;
    const uint32_t started=plat_now_ms();
    /* Boot work counts toward visibility. Bound retries if the Guide or a
     * presentation failure prevents the splash from reaching the TV. */
    while(plat_now_ms()-started<650u &&
          (!startup_splash_submitted || plat_now_ms()-startup_splash_visible_ms<visible_ms)) {
        splash("Starting MoonX360...");
        plat_sleep_ms(16);
    }
    char line[96];
    snprintf(line,sizeof(line),"[STARTUP] splash submitted=%d finish_wait_ms=%u\n",
        startup_splash_submitted,plat_now_ms()-started);
    plat_log(line);
    startup_splash_active=false;
}

static void fatal(const char *title, const char *text)
{
    for (;;) {
        ui_draw_message(ICON_ERROR, title, text);
        ui_present();
        Sleep(500);
    }
}

/* Fast startup: the decoder (codec registration + DSP selftest) is prepared
 * on a worker while the home screen is already interactive. Only a caller
 * that actually needs the decoder (stream start) waits for it. The worker
 * never touches the D3D device. */
static volatile int video_prepare_done;
static plat_thread *video_prepare_thread;
static bool video_prepared, video_prepare_started;
static void *prepare_video_worker(void *unused)
{
    (void)unused;
    /* Keep the UI's hardware thread (core 0) free: run the one-shot DSP
     * selftest on core 2 at below-normal priority. No decoder threads exist
     * yet, so this cannot collide with the streaming worker map. */
    XSetThreadProcessor(GetCurrentThread(),5);
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    DWORD t0=GetTickCount();
    video_xdk_init();
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_NORMAL);
    plat_milestone(MS_DECODER_READY);
    char line[80];snprintf(line,sizeof(line),"[STARTUP] video decoder ready in %u ms (background)\n",(unsigned)(GetTickCount()-t0));plat_log(line);
    plat_atomic_store(&video_prepare_done,1);
    return NULL;
}
void plat_begin_video_prepare(void)
{
    if(video_prepared || video_prepare_started)return;
    video_prepare_started=true;
    video_prepare_thread=plat_thread_start(prepare_video_worker,NULL);
    if(!video_prepare_thread){video_xdk_init();video_prepared=true;}
}
void plat_prepare_video(void)
{
    if(video_prepared)return;
    plat_begin_video_prepare();
    if(video_prepared)return;
    while(!plat_atomic_load(&video_prepare_done)) {
        splash("Preparing video decoder...");
        plat_sleep_ms(16);
    }
    plat_thread_join(video_prepare_thread);video_prepare_thread=NULL;
    video_prepared=true;
}

/* Network state published to the UI thread (PLAT_NET_*). The address text
 * is written once, before the state flips to CONNECTED, and never again. */
static volatile int network_state=PLAT_NET_INITIALIZING;
static char console_ip_ready[20];
int plat_network_state(void){return plat_atomic_load(&network_state);}
static const char *network_ip_text(void)
{
    switch(plat_network_state()){
    case PLAT_NET_CONNECTED:return console_ip_ready;
    case PLAT_NET_INITIALIZING:return "Connecting...";
    default:return "Offline";
    }
}

/* Starts XNet (fast). Returns false if the stack itself is unavailable. */
static bool network_start(void)
{
    XNetStartupParams xnsp;
    WSADATA wsa;
    plat_log("[NET] network_init start\n");
    ZeroMemory(&xnsp, sizeof(xnsp));
    xnsp.cfgSizeOfStruct = sizeof(xnsp);
    /* Plain TCP/UDP to the PC instead of Xbox Live's secure protocol. */
    xnsp.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
    /* The video stream arrives in bursts of up to a frame (~100 KB). */
    xnsp.cfgSockDefaultRecvBufsizeInK = 255;
    xnsp.cfgSockDefaultSendBufsizeInK = 64;
    return XNetStartup(&xnsp) == 0 && WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}

/* One non-blocking address poll; on success publishes the IP and log socket. */
static bool network_poll_address(DWORD started)
{
    XNADDR addr;
    DWORD status = XNetGetTitleXnAddr(&addr);
    if (status == XNET_GET_XNADDR_PENDING || !(status & (XNET_GET_XNADDR_DHCP | XNET_GET_XNADDR_STATIC)))
        return false;
    snprintf(console_ip_ready, sizeof(console_ip_ready), "%u.%u.%u.%u", addr.ina.S_un.S_un_b.s_b1, addr.ina.S_un.S_un_b.s_b2,
             addr.ina.S_un.S_un_b.s_b3, addr.ina.S_un.S_un_b.s_b4);
    log_init();
    MemoryBarrier();
    plat_atomic_store(&network_state, PLAT_NET_CONNECTED);
    plat_milestone(MS_NETWORK_READY);
    char timing[160];snprintf(timing,sizeof(timing),"[NET] XNet ready: %u ms (flags=%lx)\n",(unsigned)(GetTickCount()-started),status);plat_log(timing);
    return true;
}

/* Background DHCP wait: the menu never blocks on the network. After the
 * initial window it keeps retrying slowly so a late cable/DHCP still connects. */
static void *network_worker(void *unused)
{
    (void)unused;
    DWORD start=GetTickCount();
    for(;;) {
        if(network_poll_address(start))return NULL;
        DWORD link=XNetGetEthernetLinkStatus();
        DWORD window=(link & XNET_ETHERNET_LINK_ACTIVE)?15000u:2000u;
        DWORD elapsed=GetTickCount()-start;
        if(elapsed>=window && plat_atomic_load(&network_state)==PLAT_NET_INITIALIZING) {
            plat_atomic_store(&network_state, PLAT_NET_DISCONNECTED);
            plat_log("[NET] No DHCP/Static IP yet; continuing in offline mode (retrying)\n");
        }
        Sleep(elapsed<window?20:500);
    }
}

/* Synchronous wait, kept for Aurora direct launch which streams at once. */
static bool network_wait_blocking(void)
{
    DWORD start=GetTickCount(), last_splash=start;
    DWORD wait_limit=(XNetGetEthernetLinkStatus() & XNET_ETHERNET_LINK_ACTIVE)?15000u:2000u;
    while (GetTickCount() - start < wait_limit) {
        if (network_poll_address(start)) return true;
        DWORD now=GetTickCount();
        if (now-last_splash>=16) {last_splash=now;splash("Obtaining network address...");}
        Sleep(4);
    }
    plat_atomic_store(&network_state, PLAT_NET_DISCONNECTED);
    plat_log("[NET] No DHCP/Static IP yet; continuing in offline mode\n");
    return false;
}

static void startup_stage(const char *stage)
{
    OutputDebugStringA(stage);
    if (storage_dir()) storage_write("startup-stage.txt", stage, strlen(stage));
}

extern "C" VOID HalReturnToFirmware(DWORD mode);
int plat_network_link(void)
{
    return console_link_classify(XNetGetEthernetLinkStatus(),XNET_ETHERNET_LINK_ACTIVE,XNET_ETHERNET_LINK_WIRELESS);
}
int plat_crt_output_status(void)
{
    struct crt_output_status st;
    crt_bridge_query(&st);
    if (st.console_output_kind == CRT_OUTPUT_480I && !st.active_240p &&
        st.display_height == 480 && st.refresh_hz_x100 >= 5900 && st.refresh_hz_x100 <= 6100) {
        return 1;
    }
    if (!st.display_width || !st.display_height || st.refresh_hz_x100 < 2000) return 0;
    return -1;
}
void plat_crt_output_query(struct crt_output_status *out) { crt_bridge_query(out); }
bool plat_crt_240p_enter(int width, int height) { return crt_bridge_enter_240p(width, height); }
bool plat_crt_240p_exit(void) { return crt_bridge_exit_240p(); }
bool plat_crt_240p_active(void) { return crt_bridge_is_240p_active(); }
static void write_console_environment(void)
{
    XVIDEO_MODE mode;ZeroMemory(&mode,sizeof(mode));XGetVideoMode(&mode);
    DWORD link=XNetGetEthernetLinkStatus();int w,h;gfx_backbuffer_size(&w,&h);
    struct crt_output_status crt;crt_bridge_query(&crt);
    char crt_ver[24];crt_output_format_version(crt.plugin_ver,crt_ver,sizeof(crt_ver));
    const volatile struct crt_s240_beacon *beacon=crt_bridge_beacon_ptr();
    char text[1536];int n=snprintf(text,sizeof(text),
        "schema=1\nlink_flags=0x%08x\nactive_mask=0x%08x\nwireless_mask=0x%08x\nconsole_link=%s\nhost_path=unknown\n"
        "physical_mode_known=%d\nphysical_width=%u\nphysical_height=%u\nphysical_reported_hz=%.5f\ninterlaced=%d\n"
        "app_backbuffer=%dx%d\nui_canvas=%dx%d\nauto_ui_layout=%s\nphysical_widescreen=%d\n"
        "crt_output_status=%d\ncrt_shader_created=%d\ncrt_shader_output_eligible=%d\n"
        "t240_detected=%d\nt240_version=%s\nt240_mode=%d\ncrt_240p_available=%d\ncrt_240p_reason=%s\ns240_beacon_magic=0x%08x\n"
        "component_cable_and_TV_model=unverified\n"
        "refresh_scope=XGetVideoMode_report_not_measured_field_cadence\n",
        (unsigned)link,(unsigned)XNET_ETHERNET_LINK_ACTIVE,(unsigned)XNET_ETHERNET_LINK_WIRELESS,
        console_link_name(console_link_classify(link,XNET_ETHERNET_LINK_ACTIVE,XNET_ETHERNET_LINK_WIRELESS)),
        gfx_display_known(),(unsigned)mode.dwDisplayWidth,(unsigned)mode.dwDisplayHeight,mode.RefreshRate,mode.fIsInterlaced!=FALSE,
        w,h,gfx_layout_width(),UI_LOGICAL_HEIGHT,ui_layout_name(gfx_resolved_ui_layout(UI_LAYOUT_AUTO)),mode.fIsWideScreen!=FALSE,
        plat_crt_output_status(),gfx_crt_shader_compiled(),gfx_crt_clarity_available(),
        crt.plugin_detected,crt_ver,crt.plugin_mode,crt.retro_240p_available,crt_output_reason_text(crt.reason),
        (unsigned)(beacon?beacon->magic:0u));
    if(n>0 && (size_t)n<sizeof(text))storage_write("console-environment.txt",text,(size_t)n);
}
void plat_display_info(char *out,size_t capacity)
{
    int w,h,rw,rh;gfx_display_size(&w,&h);gfx_backbuffer_size(&rw,&rh);
    if(!gfx_display_known()){snprintf(out,capacity,"Physical output UNKNOWN | App %dx%d",rw,rh);return;}
    snprintf(out,capacity,ui_translate("Output %dx%d%s %.2f Hz | App %dx%d"),w,h,gfx_display_interlaced()?"i":"p",gfx_display_hz(),rw,rh);
}
int plat_display_refresh_x100(void) {float hz=gfx_display_hz();return hz>=20 && hz<=240?(int)(hz*100+0.5f):6000;}
int plat_resolve_ui_layout(int layout) {return gfx_resolved_ui_layout(layout);}
bool plat_system_ui_active(void) {return gfx_system_ui_active();}
bool plat_power_available(void) {return !video_xdk_is_streaming();}
/* ui_language.h mirrors the SDK's XC_LANGUAGE_* values; fail the build if the
 * installed headers ever disagree. */
typedef char xc_language_english_matches[XC_LANGUAGE_ENGLISH==UI_XC_LANGUAGE_ENGLISH?1:-1];
typedef char xc_language_german_matches[XC_LANGUAGE_GERMAN==UI_XC_LANGUAGE_GERMAN?1:-1];
typedef char xc_language_french_matches[XC_LANGUAGE_FRENCH==UI_XC_LANGUAGE_FRENCH?1:-1];
typedef char xc_language_spanish_matches[XC_LANGUAGE_SPANISH==UI_XC_LANGUAGE_SPANISH?1:-1];
typedef char xc_language_italian_matches[XC_LANGUAGE_ITALIAN==UI_XC_LANGUAGE_ITALIAN?1:-1];
typedef char xc_language_portuguese_matches[XC_LANGUAGE_PORTUGUESE==UI_XC_LANGUAGE_PORTUGUESE?1:-1];
typedef char xc_language_polish_matches[XC_LANGUAGE_POLISH==UI_XC_LANGUAGE_POLISH?1:-1];
typedef char xc_language_russian_matches[XC_LANGUAGE_RUSSIAN==UI_XC_LANGUAGE_RUSSIAN?1:-1];
/* XGetLanguage() reads the console's own setting: offline, no sign-in.
 * Only the language decides; XGetLocale() (country) is not needed while each
 * language has a single catalog (Portuguese uses PT-BR). */
int plat_console_language(void)
{
    DWORD language=XGetLanguage();
    return language>0 && language<0x100?(int)language:UI_XC_LANGUAGE_UNAVAILABLE;
}
bool plat_power_action(bool restart)
{
    if(video_xdk_is_streaming())return false;
    crt_bridge_exit_240p();
    plat_diagnostics_flush();
    HalReturnToFirmware(restart?6:5);
    return false; /* reports failure if firmware unexpectedly returns */
}
bool plat_restart_available(void)
{
    if(video_xdk_is_streaming())return false;
    DWORD attributes=GetFileAttributesA("game:\\default.xex");
    return attributes!=INVALID_FILE_ATTRIBUTES && !(attributes&FILE_ATTRIBUTE_DIRECTORY);
}
bool plat_restart_app(void)
{
    if(!plat_restart_available())return false;
    crt_bridge_exit_240p();
    plat_log("[APP] Restart: waiting for GPU idle\n");
    plat_diagnostics_flush();
    gfx_quiesce_for_launch();
    XLaunchNewImage("game:\\default.xex",0);
    return false;
}
void plat_exit_to_dashboard(void)
{
    plat_log("[APP] Exiting to dashboard\n");
    crt_bridge_exit_240p();
    plat_diagnostics_flush();
    gfx_quiesce_for_launch();
    XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP,0);
}
static int balanced_threads=1;
void xdk_set_thread_layout(int balanced) {balanced_threads=balanced!=0;}
int xdk_aux_processor(void) {return balanced_threads?0:HW_THREAD_RENDER;}

struct xdk_kstr { USHORT Length, MaximumLength; CHAR *Buffer; };
struct xdk_obj_attr { HANDLE RootDirectory; struct xdk_kstr *ObjectName; ULONG Attributes; };
extern "C" LONG ObCreateSymbolicLink(struct xdk_kstr *link, struct xdk_kstr *device);
extern "C" LONG ObDeleteSymbolicLink(struct xdk_kstr *link);
extern "C" LONG NtOpenSymbolicLinkObject(HANDLE *Handle, struct xdk_obj_attr *ObjAttr);
extern "C" LONG NtQuerySymbolicLinkObject(HANDLE Handle, struct xdk_kstr *LinkTarget, ULONG *ReturnedLength);
extern "C" LONG NtClose(HANDLE Handle);

static void ensure_install_root_game_mount(void)
{
    /* When moonx360.xex executes from game:\updates\runtime\, XLaunchNewImage
     * mounts game: at updates\runtime\. Rebind \??\game: back to the install root
     * so game:\moonlight\, game:\updates\, and game:\default.xex resolve identically. */
    DWORD root_attr = GetFileAttributesA("game:\\default.xex");
    if (root_attr != INVALID_FILE_ATTRIBUTES && !(root_attr & FILE_ATTRIBUTE_DIRECTORY))
        return;

    char root_dev[320];
    char cur_dev[320];
    root_dev[0] = '\0';
    cur_dev[0] = '\0';

    char link_buf[] = "\\??\\game:";
    struct xdk_kstr link = { (USHORT)strlen(link_buf), (USHORT)(strlen(link_buf) + 1), link_buf };
    struct xdk_obj_attr oa = { NULL, &link, 0x40u };
    HANDLE h = NULL;
    if (NtOpenSymbolicLinkObject(&h, &oa) == 0 && h) {
        struct xdk_kstr cur = { 0, (USHORT)(sizeof(cur_dev) - 1), cur_dev };
        ULONG ret_len = 0;
        LONG q_st = NtQuerySymbolicLinkObject(h, &cur, &ret_len);
        NtClose(h);
        if (q_st == 0 && cur.Length > 0 && cur.Length < sizeof(cur_dev)) {
            cur_dev[cur.Length] = '\0';
            size_t clen = strlen(cur_dev);
            while (clen > 0 && cur_dev[clen - 1] == '\\')
                cur_dev[--clen] = '\0';
            if (_strnicmp(cur_dev, "\\Device\\", 8) == 0) {
                const char suffix[] = "\\updates\\runtime";
                size_t slen = sizeof(suffix) - 1;
                if (clen > slen && _stricmp(cur_dev + clen - slen, suffix) == 0) {
                    size_t rlen = clen - slen;
                    memcpy(root_dev, cur_dev, rlen);
                    root_dev[rlen] = '\0';
                }
            } else {
                cur_dev[0] = '\0';
            }
        }
    }

    if (!root_dev[0]) {
        FILE *rf = fopen("game:\\root.path", "rb");
        if (rf) {
            size_t nr = fread(root_dev, 1, sizeof(root_dev) - 1, rf);
            root_dev[nr] = '\0';
            fclose(rf);
            while (nr > 0 && (root_dev[nr - 1] == '\r' || root_dev[nr - 1] == '\n' ||
                              root_dev[nr - 1] == ' ' || root_dev[nr - 1] == '\\')) {
                root_dev[--nr] = '\0';
            }
            if (_strnicmp(root_dev, "\\Device\\", 8) != 0)
                root_dev[0] = '\0';
            else if (!cur_dev[0])
                snprintf(cur_dev, sizeof(cur_dev), "%s\\updates\\runtime", root_dev);
        }
    }

    if (!root_dev[0])
        return;

    struct xdk_kstr target = { (USHORT)strlen(root_dev), (USHORT)(strlen(root_dev) + 1), root_dev };
    ObDeleteSymbolicLink(&link);
    ObCreateSymbolicLink(&link, &target);
    root_attr = GetFileAttributesA("game:\\default.xex");
    if ((root_attr == INVALID_FILE_ATTRIBUTES || (root_attr & FILE_ATTRIBUTE_DIRECTORY)) && cur_dev[0]) {
        struct xdk_kstr orig = { (USHORT)strlen(cur_dev), (USHORT)(strlen(cur_dev) + 1), cur_dev };
        ObDeleteSymbolicLink(&link);
        ObCreateSymbolicLink(&link, &orig);
    }
}

void __cdecl main()
{
    plat_milestone(MS_ENTRY);
    ensure_install_root_game_mount();
    direct_trace_begin();
    XSetThreadProcessor(GetCurrentThread(),0);
    DWORD launch_bytes=0;
    direct_trace_stage("[MAIN 02] checking launch data");
    DWORD size_status=XGetLaunchDataSize(&launch_bytes);
    direct_trace_stage("[MAIN 03] XGetLaunchDataSize status=0x%08lX bytes=%lu",
        (unsigned long)size_status,(unsigned long)launch_bytes);
    if(size_status==ERROR_SUCCESS && launch_bytes==sizeof(direct_launch_data)){
        DWORD read_status=XGetLaunchData(&direct_launch_data,launch_bytes);
        direct_trace_stage("[MAIN 04] XGetLaunchData status=0x%08lX",(unsigned long)read_status);
        if(read_status==ERROR_SUCCESS){
            direct_launch_ready=moonx_launch_valid(&direct_launch_data,launch_bytes)!=0;
            direct_trace_stage("[MAIN 05] MX36 valid=%s magic=%02X%02X%02X%02X version=%u checksum=%s",
                direct_launch_ready?"YES":"NO",(unsigned char)direct_launch_data.magic[0],
                (unsigned char)direct_launch_data.magic[1],(unsigned char)direct_launch_data.magic[2],
                (unsigned char)direct_launch_data.magic[3],(unsigned)direct_launch_data.version,
                direct_launch_data.checksum==moonx_launch_checksum(&direct_launch_data)?"OK":"BAD");
        }
    }
    direct_trace_stage("[MAIN 06] mode=%s",direct_launch_ready?"DIRECT":"NORMAL");
    bool storage_ready=storage_init();
    direct_trace_stage("[MAIN 07] storage_init=%s",storage_ready?"OK":"FAIL");
    InitializeCriticalSection(&connection_trace_lock);connection_trace_ready=true;
    startup_stage("gfx_init begin\n");
    direct_trace_stage("[MAIN 08] gfx_init begin");
    if (!gfx_init()) {
        direct_trace_stage("[MAIN FATAL] gfx_init failed");
        startup_stage("gfx_init failed\n");
        return;   /* nothing to show an error on */
    }
    {
        int bb_w=640,bb_h=480;
        gfx_backbuffer_size(&bb_w,&bb_h);
        crt_bridge_init(bb_w,bb_h);
    }
    plat_milestone(MS_GFX_READY);
    /* Optional recovery switch affects menus only; video remains untouched. */
    gfx_system_ui_init();
    ui_draw_enable(GetFileAttributesA("game:\\moonlight\\ui-legacy.flag")==INVALID_FILE_ATTRIBUTES);
    startup_stage("ui_init begin\n");
    direct_trace_stage("[MAIN 09] ui_init begin");
    struct config startup_config;config_load(&startup_config);
    int startup_layout=gfx_resolved_ui_layout(startup_config.ui_layout);
    if (!ui_init_layout(gfx_layout_width(), UI_LOGICAL_HEIGHT, startup_layout)) {
        direct_trace_stage("[MAIN FATAL] ui_init failed");
        startup_stage("ui_init failed\n");
        return;
    }

    /* Before the first visible text (splash, network failure, Aurora Direct
     * Launch). Reuse the same configuration when entering app_main(). */
    {
        int console_language=startup_config.language==CONFIG_LANGUAGE_AUTO?plat_console_language():UI_XC_LANGUAGE_UNAVAILABLE;
        int effective=ui_language_resolve(startup_config.language,console_language);
        ui_set_language(effective);
        char line[112];snprintf(line,sizeof(line),"[LANG] preference=%d console=0x%02X effective=%d\n",
            startup_config.language,(unsigned)console_language,effective);plat_log(line);
    }
    ui_set_appearance(startup_config.ui_background, startup_config.ui_accent);
    ui_set_motion(startup_config.ui_motion);
    ui_set_effects(startup_config.ui_effects);
    ui_set_theme(startup_config.ui_theme);
    ui_set_backdrop(startup_config.ui_backdrop);
    startup_stage("network splash begin\n");
    startup_splash_active=!direct_launch_ready;
    ui_splash_restart();
    splash(startup_splash_active?"Starting MoonX360...":"Connecting to the network...");
    write_console_environment();
    startup_stage("network_init begin\n");
    direct_trace_stage("[MAIN 10] network_init begin");
    if (!network_start()) {
        plat_atomic_store(&network_state, PLAT_NET_DISCONNECTED);
        plat_log("[NET] XNet startup failed; offline mode\n");
    } else if (direct_launch_ready) {
        if (!network_wait_blocking())
            plat_log("[NET] Starting without active LAN/internet connectivity\n");
    } else if (!network_poll_address(GetTickCount())) {
        plat_thread *net=plat_thread_start(network_worker,NULL);
        if(!net) network_wait_blocking();   /* no thread: old behaviour */
        /* detached: polls only XNet, exits once an address is published */
    }
    if(direct_launch_ready){char line[96];snprintf(line,sizeof(line),"[Aurora] LaunchData parsed at %u ms\n",(unsigned)GetTickCount());plat_log(line);}
    xdk_audit_thread("main");
    startup_stage("video_xdk_init begin\n");
    plat_log("Moonlight (Xbox 360 SDK build) started\n");
    if (!storage_ready)
        plat_log("Storage: game:\\moonlight isn't writable; settings won't be saved\n");
    if(!direct_launch_ready)plat_begin_video_prepare();
#ifdef MOONX_XCLOUD_VIDEO
    const char *xcloud_config = "game:\\xcloud-video.ini";
    if (!direct_launch_ready && GetFileAttributesA(xcloud_config) != INVALID_FILE_ATTRIBUTES)
        {plat_prepare_video();xcloud_video_run(xcloud_config);}
#endif
    /* One-shot native replay for XBDM monitors without controller automation.
     * Only an explicitly deployed marker enables it; ordinary startup is
     * unchanged. Consume the marker before running to prevent restart loops. */
    if (!direct_launch_ready && GetFileAttributesA("game:\\moonlight\\run-benchmark.once") != INVALID_FILE_ATTRIBUTES) {
        if (DeleteFileA("game:\\moonlight\\run-benchmark.once")) {
            startup_stage("native offline benchmark begin\n");
            plat_prepare_video();plat_run_benchmark();
            startup_stage("native offline benchmark returned\n");
        }
    }
    startup_stage("app_main begin\n");
    direct_trace_stage("[MAIN 11] app_main begin");
    app_main(&startup_config);
}


int plat_edit_text(char *name,size_t capacity,const char *prompt)
{
    WCHAR initial[64],result[64],title[96],description[160];
    if(video_xdk_is_streaming() || !name || capacity<2 || capacity>64)return -1;
    if(!MultiByteToWideChar(CP_UTF8,0,name,-1,initial,64))return -1;
    MultiByteToWideChar(CP_UTF8,0,ui_translate(prompt?prompt:"Rename profile"),-1,title,96);
    const char *help=prompt && !strcmp(prompt,"Search library")?
        "Enter a game or app name. B cancels.":"Choose a short name. B cancels.";
    MultiByteToWideChar(CP_UTF8,0,ui_translate(help),-1,description,160);
    DWORD user=0;XINPUT_STATE state;
    for(DWORD i=0;i<4;i++)if(XInputGetState(i,&state)==ERROR_SUCCESS){user=i;break;}
    XOVERLAPPED pending;ZeroMemory(&pending,sizeof(pending));ZeroMemory(result,sizeof(result));
    DWORD status=XShowKeyboardUI(user,VKBD_DEFAULT,initial,title,description,result,64,&pending);
    if(status==ERROR_IO_PENDING) {
        while(!XHasOverlappedIoCompleted(&pending)) {
            if(gfx_system_ui_active())gfx_present_system_ui();else ui_present();
            Sleep(16);
        }
        status=XGetOverlappedResult(&pending,NULL,FALSE);
        if(status==ERROR_FUNCTION_FAILED)status=XGetOverlappedExtendedError(&pending);
    }
    if(status==ERROR_CANCELLED)return 0;
    if(status!=ERROR_SUCCESS)return -1;
    char utf8[CONFIG_PROFILE_NAME_BYTES];
    if(!WideCharToMultiByte(CP_UTF8,0,result,-1,utf8,(int)capacity,NULL,NULL) || !config_profile_name_valid(utf8))return -1;
    strcpy(name,utf8);return 1;
}
int plat_edit_profile_name(char *name,size_t capacity)
{return plat_edit_text(name,capacity,"Rename profile");}
