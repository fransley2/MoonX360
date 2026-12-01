"""Exercise actual startup splash and background decoder preparation without SDK calls."""
from pathlib import Path
import sys
r=Path(__file__).resolve().parents[2]
s=(r/'xdk/src/main_xdk.cpp').read_text()
def fn(sig):
 a=s.index(sig);b=s.index('{',a)+1;depth=1
 while depth:depth+=(s[b]=='{')-(s[b]=='}');b+=1
 return s[a:b]
def block(start,end):
 a=s.index(start);return s[a:s.index(end,a)]
fixture=r'''
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include "../src/ui/present_stats.h"
typedef unsigned long DWORD;
static int frames,sleeps,inits,joins,starts,milestones,finish_after;static bool fail_start;static DWORD ticks;
struct plat_thread {void *(*fn)(void*);void *arg;};static plat_thread task;
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_NORMAL 0
static void *GetCurrentThread(){return NULL;}
static void XSetThreadProcessor(void*,int hw){assert(hw==5);}
static void SetThreadPriority(void*,int){}
static DWORD GetTickCount(){return ticks;}
static void plat_log(const char*){}
static void count_milestone(int id){assert(id==MS_DECODER_READY);milestones++;}
#define plat_milestone count_milestone
static void video_xdk_init(){inits++;}
static void plat_atomic_store(volatile int *p,int v){*p=v;}
static int plat_atomic_load(volatile int *p){return *p;}
static plat_thread *plat_thread_start(void *(*f)(void*),void *arg){
 starts++;if(fail_start)return NULL;task.fn=f;task.arg=arg;
 if(!finish_after){f(arg);task.fn=NULL;}return &task;
}
static void plat_thread_join(plat_thread*){assert(!task.fn);joins++;}
static struct ui_present_stats presenter;
static unsigned startup_frames, skipped_presents;
static bool motion_enabled = true, block_presents;
static uint32_t plat_now_ms(){return (uint32_t)ticks;}
static bool ui_motion_enabled(){return motion_enabled;}
static void gfx_ui_present_stats(ui_present_stats *out){*out=presenter;}
static void ui_draw_splash(const char*,uint32_t){frames++;}
static void ui_draw_startup_splash(const char*,uint32_t){startup_frames++;}
static void ui_present()
{
    bool skip = block_presents || skipped_presents;
    if(skipped_presents)skipped_presents--;
    ui_present_note(&presenter,skip?UI_PRESENT_SKIP_NOT_READY:UI_PRESENT_SUBMITTED,plat_now_ms());
}
static void plat_sleep_ms(unsigned ms)
{
    assert(ms==16);
    ticks+=ms;
    sleeps++;
    if(task.fn && sleeps==finish_after){task.fn(task.arg);task.fn=NULL;}
}
/* CODE */
static void reset(){video_prepare_done=0;video_prepare_thread=NULL;video_prepared=false;video_prepare_started=false;task.fn=NULL;}
static void start_intro()
{
    startup_frames=0;
    startup_splash_active=true;
    startup_splash_submitted=false;
    splash("Starting MoonX360...");
}
int main(){
 /* begin never blocks; a later wait joins exactly once and never re-inits */
 finish_after=3;plat_begin_video_prepare();assert(starts==1 && inits==0 && !frames);
 plat_begin_video_prepare();assert(starts==1);              /* idempotent */
 plat_prepare_video();assert(inits==1 && joins==1 && frames==3 && sleeps==3 && milestones==1);
 plat_prepare_video();plat_begin_video_prepare();assert(inits==1 && joins==1 && starts==1);
 /* already finished in background: no splash, no delay */
 reset();finish_after=0;plat_begin_video_prepare();plat_prepare_video();assert(inits==2 && joins==2 && frames==3);
 /* wait without begin (benchmark/xCloud/stream paths) */
 reset();finish_after=2;sleeps=0;plat_prepare_video();assert(inits==3 && joins==3 && frames==5);
 /* thread creation failure: runs inline once, no join, no splash */
 reset();fail_start=true;plat_begin_video_prepare();assert(inits==4 && joins==3);
 plat_prepare_video();assert(inits==4 && joins==3 && frames==5);
 puts("PASS: decoder prep starts once in background, wait animates only while pending, joins once, thread failure runs inline.");

 start_intro();
 assert(startup_frames==1 && startup_splash_submitted && startup_splash_visible_ms==ticks);
 ticks+=100; /* Initializations run while the first splash frame is visible. */
 plat_finish_startup_splash();
 assert(ticks-startup_splash_visible_ms>=450 && ticks-startup_splash_visible_ms<466);

 start_intro();
 ticks+=600;
 plat_finish_startup_splash();
 assert(startup_frames==1 && ticks-startup_splash_visible_ms==600);

 motion_enabled=false;
 skipped_presents=2;
 start_intro();
 assert(!startup_splash_submitted);
 const DWORD recovery_start=ticks;
 plat_finish_startup_splash();
 assert(startup_splash_submitted && startup_splash_visible_ms==recovery_start+16);
 assert(ticks-startup_splash_visible_ms>=300 && ticks-startup_splash_visible_ms<316);

 block_presents=true;
 start_intro();
 const DWORD blocked_start=ticks;
 plat_finish_startup_splash();
 assert(!startup_splash_submitted && !startup_splash_active);
 assert(ticks-blocked_start>=650 && ticks-blocked_start<666);

 splash("Connecting to the network..."); /* Direct Launch uses the existing splash. */
 const DWORD direct_start=ticks;
 plat_finish_startup_splash();
 assert(frames==6 && ticks==direct_start);
 puts("PASS: startup keeps a submitted splash visible, counts boot time, bounds retries, and skips the wait for Direct Launch.");
}
'''
code=block('static bool startup_splash_active, startup_splash_submitted;', 'static void fatal(')
code+=block('static volatile int video_prepare_done;','/* Network state published')
Path(sys.argv[1]).write_text(fixture.replace('/* CODE */',code))
