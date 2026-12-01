#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <string>
#include "../../src/config.h"
#include "../../src/display_policy.h"
#include "../../src/video_viewport.h"
#include "../../src/ui_layout_geometry.h"

static std::string ini;
static int writes;static bool allow_write=true;
char *storage_read(const char *, size_t *)
{
    if (ini.empty()) return NULL;
    char *p = (char *)malloc(ini.size()+1);
    memcpy(p, ini.c_str(), ini.size()+1);
    return p;
}
bool storage_write(const char *, const void *data, size_t n)
{
    if(!allow_write)return false;
    writes++;
    ini.assign((const char *)data, n);
    return true;
}

int main(void)
{
    config c, loaded;
    config_load(&c);
    assert(c.width == 1280 && c.height == 720 && c.fps == 60 && c.bitrate_kbps == 6000 && c.ui_layout==0);
    assert(c.artwork_cache_enabled && c.artwork_cache_mb==128);
    assert(c.decoder_backend==VIDEO_DECODER_FFMPEG);
    assert(writes == 0 && c.ui_motion && c.menu_sounds && c.menu_volume==18);
    assert(!c.desktop_start && !c.desktop_app && !c.desktop_host[0] && c.desktop.speed==100 && c.desktop.deadzone==18);
    c.desktop_start=true;strcpy(c.desktop_host,"desktop-test-pc");c.desktop_app=42;c.desktop.speed=175;c.desktop.deadzone=24;c.desktop.precision=15;c.desktop.scroll_speed=150;c.desktop.keyboard=1;
    desktop_remap(&c.desktop,0,DA_KEYBOARD);desktop_remap(&c.desktop,11,DA_RIGHT_CLICK);
    assert(config_save(&c));config_load(&loaded);assert(loaded.desktop_start && loaded.desktop_app==42 && !strcmp(loaded.desktop_host,"desktop-test-pc"));
    assert(loaded.desktop.speed==175 && loaded.desktop.deadzone==24 && loaded.desktop.precision==15 && loaded.desktop.scroll_speed==150 && loaded.desktop.keyboard==1);
    for(int i=0;i<DESKTOP_BINDINGS;i++)assert(loaded.desktop.mapping[i]==c.desktop.mapping[i]);
    ini="desktop_map_-1=2\ndesktop_map_99=1\ndesktop_map_0=99\ndesktop_map_1=bad\ndesktop_speed=999\ndesktop_deadzone=-7\ndesktop_precision=0\n";
    config_load(&loaded);assert(loaded.desktop.speed==200 && loaded.desktop.deadzone==0 && loaded.desktop.precision==10);
    for(int i=0;i<DESKTOP_BINDINGS;i++)assert(loaded.desktop.mapping[i]==i);
    ini.clear();writes=0;config_defaults(&c);
    const char *decoder_keys[]={"ffmpeg","system_gpu","auto","invalid","1","system_gpu-extra"};
    for(int decoder=0;decoder<6;decoder++) {
        ini=std::string("decoder_backend=")+decoder_keys[decoder]+"\n";
        config_load(&loaded);
        assert(loaded.decoder_backend==(decoder<3?decoder:VIDEO_DECODER_FFMPEG));
        assert(config_save(&loaded));config_load(&c);
        assert(c.decoder_backend==loaded.decoder_backend);
        assert(video_decoder_resolve(c.decoder_backend)==(decoder==1?-1:VIDEO_DECODER_FFMPEG));
    }
    ini.clear();config_load(&c);assert(c.decoder_backend==VIDEO_DECODER_FFMPEG);
    assert(video_decoder_validate(-1)==VIDEO_DECODER_FFMPEG && video_decoder_validate(99)==VIDEO_DECODER_FFMPEG);
    assert(video_decoder_parse(NULL)==VIDEO_DECODER_FFMPEG);
    struct user_profiles decoder_profiles={};decoder_profiles.count=1;
    strcpy(decoder_profiles.items[0].name,"Decoder stays global");
    config_profile_capture(&decoder_profiles.items[0].options,&c);
    c.decoder_backend=VIDEO_DECODER_AUTO;
    assert(config_profiles_apply(&decoder_profiles,0,&c));assert(c.decoder_backend==VIDEO_DECODER_AUTO);
    config_select_factory(&c,CONFIG_PRESET_720_60);assert(c.decoder_backend==VIDEO_DECODER_AUTO);
    config_defaults(&c);writes=0;
    const int refresh_values[]={0,125,250,1000,2000,3000,4000,5000,6000,7000,8000,9000,10000,15000,20000,30000,45000,60000};
    for(int i=0;i<18;i++){
        assert(config_refresh_interval_supported(refresh_values[i]));
        assert(config_cycle_refresh_interval(refresh_values[i],1)==refresh_values[(i+1)%18]);
        assert(config_cycle_refresh_interval(refresh_values[i],-1)==refresh_values[(i+17)%18]);
        ini="video_refresh_interval_ms="+std::to_string(refresh_values[i])+"\n";
        config_load(&loaded);assert(loaded.refresh_interval_ms==refresh_values[i]);
    }
    ini="video_refresh_interval=5\n";config_load(&loaded);assert(loaded.refresh_interval_ms==5000);
    ini="video_refresh_interval_ms=125\nvideo_refresh_interval=5\n";
    config_load(&loaded);assert(loaded.refresh_interval_ms==125);
    ini="video_refresh_interval=11\n";config_load(&loaded);assert(loaded.refresh_interval_ms==0);
    ini.clear();
    ini="width=640\nheight=480\nfps=60\nbitrate=8000\ndisplay_mode=4\nui_layout=1\n";
    config_load(&c);
    assert(c.width==640 && c.height==480 && c.display_mode==4 && c.ui_layout==1);
    assert(config_save(&c));config_load(&loaded);
    assert(loaded.width==640 && loaded.height==480 && loaded.display_mode==4 && loaded.ui_layout==1);
    assert(config_test_bitrate(&loaded,1)==10000);
    loaded.bitrate_kbps=10000;
    assert(config_test_bitrate(&loaded,1)==4000);
    struct user_profiles four_three_profiles={};
    four_three_profiles.count=1;
    strcpy(four_three_profiles.items[0].name,"4:3");
    config_profile_capture(&four_three_profiles.items[0].options,&c);
    char serialized_4_3[CONFIG_PROFILES_BYTES];
    assert(config_profiles_serialize(&four_three_profiles,serialized_4_3,sizeof(serialized_4_3))>0);
    struct config four_three_applied=c;
    four_three_applied.width=1280;four_three_applied.height=720;
    assert(config_profiles_apply(&four_three_profiles,0,&four_three_applied));
    assert(four_three_applied.width==640 && four_three_applied.height==480);
    int out_w=0,out_h=0,left=0,top=0,right=0,bottom=0;
    display_render_size(c.display_mode,1920,1080,&out_w,&out_h);
    assert(out_w==640 && out_h==480);
    video_fit_rect(640,480,1280,720,&left,&top,&right,&bottom);
    assert(left==160 && top==0 && right==1120 && bottom==720);
    video_fit_rect(640,480,640,480,&left,&top,&right,&bottom);
    assert(left==0 && top==0 && right==640 && bottom==480);
    video_fit_rect(1280,720,640,480,&left,&top,&right,&bottom);
    assert(left==0 && top==60 && right==640 && bottom==420);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,800,600)==UI_LAYOUT_4_3);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,1024,768)==UI_LAYOUT_4_3);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,2560,240)==UI_LAYOUT_4_3);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,1280,720)==UI_LAYOUT_16_9);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,720,720)==UI_LAYOUT_1_1);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,1280,1024)==UI_LAYOUT_5_4);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,960,640)==UI_LAYOUT_3_2);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,1280,800)==UI_LAYOUT_16_10);
    assert(ui_layout_resolve(UI_LAYOUT_AUTO,1680,720)==UI_LAYOUT_21_9);
    assert(ui_layout_resolve(UI_LAYOUT_16_9,800,600)==UI_LAYOUT_16_9);
    // Display-driven Auto UI layout must NEVER follow stream resolution.
    assert(ui_layout_resolve_display(UI_LAYOUT_AUTO,0,1920,1080,true,1920,1080)==UI_LAYOUT_16_9);
    assert(ui_layout_resolve_display(UI_LAYOUT_AUTO,0,640,480,false,640,480)==UI_LAYOUT_4_3);
    assert(ui_layout_resolve_display(UI_LAYOUT_AUTO,0,720,480,false,640,480)==UI_LAYOUT_4_3);
    assert(ui_layout_resolve_display(UI_LAYOUT_AUTO,4,1920,1080,true,640,480)==UI_LAYOUT_4_3);
    assert(ui_layout_resolve_display(UI_LAYOUT_AUTO,2,640,480,false,1280,720)==UI_LAYOUT_16_9);
    assert(ui_layout_resolve_display(UI_LAYOUT_AUTO,0,1280,1024,false,1280,720)==UI_LAYOUT_5_4);
    assert(ui_layout_resolve_display(UI_LAYOUT_1_1,0,1920,1080,true,1920,1080)==UI_LAYOUT_1_1);
    ui_layout_canvas_size(UI_LAYOUT_4_3,&out_w,&out_h);
    assert(out_w==960 && out_h==720);
    ui_layout_viewport(out_w,out_h,640,480,&left,&top,&right,&bottom);
    assert(left==0 && top==0 && right==640 && bottom==480);
    ui_layout_viewport(out_w,out_h,1280,720,&left,&top,&right,&bottom);
    assert(left==160 && top==0 && right==1120 && bottom==720);
    ui_layout_canvas_size(UI_LAYOUT_1_1,&out_w,&out_h);
    ui_layout_viewport(out_w,out_h,640,240,&left,&top,&right,&bottom);
    assert(left==80 && top==0 && right==560 && bottom==240);
    ui_layout_canvas_size(UI_LAYOUT_16_9,&out_w,&out_h);
    assert(out_w==1280 && out_h==720);
    ui_layout_viewport(out_w,out_h,640,480,&left,&top,&right,&bottom);
    assert(left==0 && top==60 && right==640 && bottom==420);
    ini.clear();
    config_load(&c);
    assert(c.quit_combo == 0 && c.stick_deadzone == 0 && !c.session_report);
    ini = "host=192.168.1.3\nwidth=1920\nheight=1080\nfps=60\nbitrate=14000\npacket_size=1392\nfast_decode=0\nrenderer=cpu\nvsync=0\nsops=0\nlocal_audio=1\n";
    config_load(&c);
    assert(c.width == 1920 && c.bitrate_kbps == 14000 && c.packet_size == 1392);
    assert(c.quit_combo == 0 && c.stick_deadzone == 0 && !c.session_report);
    assert(!c.fast_decode && !c.vsync && !c.sops && c.local_audio && c.renderer == 1);
    c.quit_combo = 1; c.stick_deadzone = 13; c.session_report = true;
    c.stats_overlay = true; c.overlay_mode=3; c.diagnostic_log = true;
    assert(config_save(&c));
    config_load(&loaded);
    assert(memcmp(&c, &loaded, sizeof(c)) == 0);
    c.artwork_cache_enabled=false;c.artwork_cache_mb=32;
    assert(config_save(&c));config_load(&loaded);
    assert(!loaded.artwork_cache_enabled && loaded.artwork_cache_mb==32);
    c.artwork_cache_enabled=true;c.artwork_cache_mb=128;
    ini="artwork_cache_mb=999\n";config_load(&loaded);assert(loaded.artwork_cache_mb==128);
    for(int bg=0;bg<5;bg++)for(int accent=0;accent<4;accent++){
        c.ui_background=bg;c.ui_accent=accent;assert(config_save(&c));config_load(&loaded);
        assert(loaded.ui_background==bg && loaded.ui_accent==accent);
        config_apply_preset(&loaded,1);assert(loaded.ui_background==bg && loaded.ui_accent==accent);
    }
    ini="ui_background=-1\nui_accent=999\n";config_load(&loaded);assert(!loaded.ui_background && !loaded.ui_accent);
    ini="host=192.168.1.3\n";config_load(&loaded);assert(!loaded.ui_background && !loaded.ui_accent);
    for(int motion=0;motion<2;motion++){
        c.ui_motion=motion!=0;assert(config_save(&c));config_load(&loaded);assert(loaded.ui_motion==c.ui_motion);
    }
    ini="ui_motion=invalid\n";config_load(&loaded);assert(!loaded.ui_motion);
    ini="host=192.168.1.3\n";config_load(&loaded);assert(loaded.ui_motion);
    c.menu_sounds=false;c.menu_volume=47;assert(config_save(&c));config_load(&loaded);
    assert(!loaded.menu_sounds && loaded.menu_volume==47);
    config reset=c;strcpy(reset.host_uuid,"stable-uuid");reset.mouse_hud=2;reset.stream_menu_style=1;reset.ui_motion=true;
    config before_reset=reset;std::string before_ini=ini;allow_write=false;
    assert(!config_reset_preferences(&reset) && !memcmp(&reset,&before_reset,sizeof(reset)) && ini==before_ini);allow_write=true;
    assert(config_reset_preferences(&reset) && reset.bitrate_kbps==6000 && !reset.mouse_hud && !reset.stream_menu_style && reset.ui_motion && reset.menu_sounds && reset.menu_volume==18 && !reset.gpu_post_deblock);
    assert(!strcmp(reset.host,before_reset.host) && !strcmp(reset.host_uuid,"stable-uuid"));
    for(int hud=0;hud<3;hud++)for(int style=0;style<2;style++){
        reset.mouse_hud=hud;reset.stream_menu_style=style;assert(config_save(&reset));config_load(&loaded);
        assert(loaded.mouse_hud==hud && loaded.stream_menu_style==style);
    }
    int packet = c.packet_size;
    for (int i=1; i<CONFIG_PROFILE_WIRELESS; i++) {
        config_apply_preset(&c, i);
        assert(config_video_preset(&c) == i);
        assert(c.quit_combo == 1 && c.stick_deadzone == 13 && c.session_report);
        assert(c.stats_overlay && c.diagnostic_log);
        assert(c.packet_size == packet && c.renderer == 1 && !c.vsync && !c.sops && c.local_audio);
        assert(strcmp(c.host, "192.168.1.3") == 0);
    }
    c.bitrate_kbps++;
    assert(config_video_preset(&c) == 0);
    config old = c;
    config_apply_preset(&c, -1);
    assert(memcmp(&old, &c, sizeof(c)) == 0);
    ini = "quit_combo=99\nstick_deadzone=99\n";
    config_load(&c);
    assert(c.quit_combo == 0 && c.stick_deadzone == 30);
    ini = "quit_combo=1\nstick_deadzone=-5\n";
    config_load(&c);
    assert(c.quit_combo == 1 && c.stick_deadzone == 0);
    static const int fps[] = {24, 30, 40, 50, 60};
    for (int i=0; i<5; i++) {
        assert(config_fps_supported(fps[i]));
        assert(config_cycle_fps(fps[i], 1) == fps[(i+1)%5]);
        assert(config_cycle_fps(fps[i], -1) == fps[(i+4)%5]);
        config_defaults(&c); c.fps = fps[i];
        assert(config_save(&c)); config_load(&loaded);
        assert(loaded.fps == fps[i] && loaded.bitrate_kbps == 6000);
        assert(!loaded.stats_overlay && !loaded.diagnostic_log);
    }
    for(const char *bad:{"fps=0\n","fps=90\n","fps=invalid\n"}) {
        ini=bad;int before=writes;config_load(&c);assert(c.fps==60 && writes==before);
        assert(config_save(&c));config_load(&loaded);assert(loaded.fps==60);
    }
    for(const char *bad:{"width=0\nheight=720\n", "width=1921\nheight=720\n",
                         "width=2560\nheight=480\n",
                         "width=2147483647\nheight=1080\n", "width=3840\nheight=2160\n"}) {
        ini=bad;config_load(&c);
        assert(c.width==1280 && c.height==720);
    }
    for(const char *resolution:{"320x240","800x600","1024x768","1920x720","2560x240"}) {
        int w=0,h=0;
        assert(crt_parse_stream_resolution(resolution,&w,&h));
        config_select_factory(&c,CONFIG_PROFILE_SMOOTH);
        config_customize_stream(&c);
        c.width=w;c.height=h;
        c.display_mode=3;
        assert(config_save(&c));config_load(&loaded);
        assert(loaded.width==w && loaded.height==h && loaded.display_mode==3);
        assert(loaded.fps==60 && loaded.bitrate_kbps==6000 && config_video_preset(&loaded)==0);
        struct user_profiles profiles={0};
        profiles.count=1;
        strcpy(profiles.items[0].name,"Custom stream");
        config_profile_capture(&profiles.items[0].options,&loaded);
        char serialized[4096];
        assert(config_profiles_serialize(&profiles,serialized,sizeof(serialized))>0);
        config_defaults(&loaded);
        assert(config_profiles_apply(&profiles,0,&loaded));
        assert(loaded.width==w && loaded.height==h && loaded.display_mode==0);
    }
    for(const char *bad:{"1025x768","2560x720","1024x768x","99999x240","1x1","1024x","1024"}) {
        int w=7,h=9;
        assert(!crt_parse_stream_resolution(bad,&w,&h) && w==7 && h==9);
    }
    for(const char *bad:{"packet_size=0\n", "packet_size=2147483647\n", "packet_size=invalid\n"}) {
        ini=bad;config_load(&c);assert(c.packet_size==1024);
    }
    assert(!config_fps_supported(25) && config_cycle_fps(25,1) == 60 && config_cycle_fps(25,-1)==60);
    ini="host=old-pc\n";config_load(&c);assert(c.fps==60 && config_video_preset(&c)==CONFIG_PROFILE_SMOOTH);
    assert(config_save(&c));config_load(&loaded);assert(loaded.fps==60 && loaded.stream_profile==CONFIG_PROFILE_SMOOTH);
    ini.clear(); config_load(&c);
    assert(config_video_preset(&c) == CONFIG_PROFILE_SMOOTH);
    ini="width=1280\nheight=720\nfps=60\nbitrate=35000\nstream_profile=maximum_quality\n";
    config_load(&c);
    assert(c.bitrate_kbps==12000 && config_video_preset(&c)==CONFIG_PROFILE_QUALITY);
    assert(config_save(&c));config_load(&loaded);
    assert(loaded.bitrate_kbps==12000 && config_video_preset(&loaded)==CONFIG_PROFILE_QUALITY);
    ini="width=1280\nheight=720\nfps=60\nbitrate=35000\nstream_profile=custom\n";
    config_load(&c);
    assert(c.bitrate_kbps==35000 && config_video_preset(&c)==0);
    ini.clear();config_load(&c);
    assert(!c.fast_decode && c.renderer == 0 && c.vsync && c.slice_count == 0);
    static const int modes[6][4]={{0,0,0,0},{1280,720,60,6000},{960,540,60,5000},{1280,720,60,12000},{1280,720,30,6000},{1920,1080,30,10000}};
    for (int preset=1;preset<CONFIG_PROFILE_WIRELESS;preset++) {
        c.fast_decode=false;c.renderer=2;c.vsync=false;c.image_quality=2;c.slice_count=16;
        config expected=c;
        config_apply_preset(&c,preset);
        expected.width=modes[preset][0];expected.height=modes[preset][1];
        expected.fps=modes[preset][2];expected.bitrate_kbps=modes[preset][3];expected.stream_profile=preset;
        assert(!memcmp(&c,&expected,sizeof(c))); // all advanced/input/network options preserved
        assert(config_video_preset(&c)==preset);
        assert(config_save(&c));config_load(&loaded);
        assert(!memcmp(&c,&loaded,sizeof(c)));
        c.vsync=true;assert(config_video_preset(&c)==preset);c.vsync=false;
        c.renderer=0;assert(config_video_preset(&c)==preset);c.renderer=2;
        c.fast_decode=true;assert(config_video_preset(&c)==preset);c.fast_decode=false;
        c.bitrate_kbps++;assert(config_video_preset(&c)==0);c.bitrate_kbps--;
        config_apply_preset(&c,0);assert(config_video_preset(&c)==0);
        assert(c.width==modes[preset][0] && c.bitrate_kbps==modes[preset][3]);
        assert(config_save(&c));config_load(&loaded);assert(!memcmp(&c,&loaded,sizeof(c)));
    }
    // Editing a preset must keep its effective decoder and GPU settings.
    // Global input/appearance/diagnostics and all other options stay byte-identical.
    for(int preset=0;preset<CONFIG_PROFILE_COUNT;preset++)for(int fast=0;fast<2;fast++)for(int image=0;image<3;image++) {
        config_defaults(&c);c.fast_decode=fast!=0;c.image_quality=image;
        c.language=2;c.mouse_hud=1;c.diagnostic_log=true;strcpy(c.host,"preserved-pc");
        config_apply_preset(&c,preset);config before=c;
        stream_options effective,custom;config_profile_capture(&effective,&c);
        config_customize_stream(&c);config_profile_capture(&custom,&c);
        assert(!memcmp(&effective,&custom,sizeof(effective)) && c.stream_profile==0);
        before.stream_profile=0;before.fast_decode=effective.fast_decode!=0;before.image_quality=effective.image_quality;
        assert(!memcmp(&before,&c,sizeof(c)));
        c.bitrate_kbps=config_step_bitrate(c.bitrate_kbps,1);
        assert(c.fast_decode==before.fast_decode && c.image_quality==before.image_quality);
        assert(config_save(&c));config_load(&loaded);assert(!memcmp(&c,&loaded,sizeof(c)));
    }
    assert(!strcmp(config_preset_name(1),"Smooth"));
    assert(!strcmp(config_preset_name(2),"Performance"));
    assert(!strcmp(config_preset_name(4),"Standard"));
    assert(!strcmp(config_preset_name(0),"Custom"));
    static const int slices[]={0,8,12,16};
    for (int i=0;i<4;i++) {
        c.slice_count=slices[i];c.bitrate_kbps=70000;
        assert(config_save(&c));config_load(&loaded);
        assert(loaded.slice_count==slices[i] && loaded.bitrate_kbps==70000);
        assert(config_cycle_slices(slices[i],1)==slices[(i+1)%4]);
        assert(config_cycle_slices(slices[i],-1)==slices[(i+3)%4]);
    }
    ini="width=854\nheight=480\nfps=60\nbitrate=5000\nfast_decode=0\n";
    int before=writes;config_load(&c);
    assert(c.width==854 && c.height==480 && c.bitrate_kbps==5000 && !c.fast_decode);
    assert(writes==before && config_video_preset(&c)==0 && c.slice_count==0);
    ini="width=1920\nheight=1080\nfps=40\nbitrate=37654\nslices=16\n";
    config_load(&c);assert(c.fps==40 && c.bitrate_kbps==37654 && c.slice_count==16);
    assert(config_video_preset(&c)==0 && config_save(&c));config_load(&loaded);
    assert(memcmp(&c,&loaded,sizeof(c))==0);
    const char *invalid[]={"bitrate=70001\nslices=7\n","bitrate=100000\nslices=4294967304\n","bitrate=99999999999999999999999999\n"};
    for(int i=0;i<3;i++) { ini=invalid[i];config_load(&c);assert(c.bitrate_kbps==70000 && c.slice_count==0); }
    ini="bitrate=-100\n";config_load(&c);assert(c.bitrate_kbps==1000);
    assert(config_step_bitrate(29000,1)==30000);
    assert(config_step_bitrate(30000,1)==35000);
    assert(config_step_bitrate(35000,-1)==30000);
    assert(config_step_bitrate(30000,-1)==29000);
    assert(config_step_bitrate(70000,1)==70000);
    assert(config_step_bitrate(1000,-1)==1000);
    assert(config_step_bitrate(32000,-1)==30000);
    for(int rate=1000;rate<=70000;rate+=1000) {
        assert(config_step_bitrate(rate,1)>=1000 && config_step_bitrate(rate,1)<=70000);
        assert(config_step_bitrate(rate,-1)>=1000 && config_step_bitrate(rate,-1)<=70000);
    }
    config_defaults(&c);assert(!c.stats_overlay && c.fps==60 && c.bitrate_kbps==6000);
    static const int hd_rates[]={10000,15000,18000,25000},max_rates[]={12000,16000,20000,25000};
    for(int family=0;family<2;family++) {
        config_apply_preset(&c,1);if(family){c.width=1920;c.height=1080;}
        const int *rates=family?max_rates:hd_rates;
        for(int i=0;i<4;i++) {
            c.bitrate_kbps=rates[i];config original=c;
            assert(config_test_bitrate(&c,1)==rates[(i+1)%4]);
            assert(config_test_bitrate(&c,-1)==rates[(i+3)%4]);
            assert(!memcmp(&original,&c,sizeof(c))); // selector does not connect or mutate config
        }
    }
    ini="stats_overlay=1\n";config_load(&loaded);assert(config_overlay_mode(&loaded)==3);
    for(int mode=0;mode<4;mode++) {
        loaded.overlay_mode=mode;loaded.stats_overlay=mode!=0;loaded.image_quality=2;loaded.history_enabled=false;
        assert(config_save(&loaded));config_load(&c);
        assert(config_overlay_mode(&c)==mode && c.image_quality==2 && !c.history_enabled);
    }
    ini="overlay_mode=99\nimage_quality=99\n";config_load(&loaded);
    assert(!loaded.stats_overlay && loaded.image_quality==0 && loaded.history_enabled);
    config_defaults(&c);assert(c.history_enabled && config_overlay_mode(&c)==0 && c.image_quality==0);
    c.image_quality=1;assert(config_video_preset(&c)==CONFIG_PROFILE_SMOOTH);config_apply_preset(&c,CONFIG_PRESET_720_60);
    assert(c.image_quality==1 && config_video_preset(&c)==CONFIG_PRESET_720_60);
    assert(c.mdns_discovery && !strcmp(config_profile_key(c.stream_profile),"smooth"));
    ini="width=1280\nheight=720\nfps=30\nbitrate=30000\nfast_decode=0\n";config_load(&c);
    assert(c.fps==30 && c.bitrate_kbps==30000 && !c.fast_decode && c.stream_profile==0 && c.mdns_discovery);
    ini="stream_profile=balanced\nwidth=854\nheight=480\nfps=60\nbitrate=40000\nmdns_discovery=false\nperformance_overlay=off\n";
    config_load(&c);assert(c.width==854 && c.height==480 && c.bitrate_kbps==40000 && c.stream_profile==0 && !c.mdns_discovery && !c.stats_overlay);
    ini="stream_profile=performance\nwidth=960\nheight=540\nfps=60\nbitrate=5000\nperformance_overlay=detailed\n";
    config_load(&c);assert(c.stream_profile==2 && config_overlay_mode(&c)==2);
    assert(config_save(&c));assert(ini.find("stream_profile=performance")!=std::string::npos);
    assert(ini.find("mdns_discovery=true")!=std::string::npos && ini.find("performance_overlay=detailed")!=std::string::npos);
    config_load(&loaded);assert(!memcmp(&c,&loaded,sizeof(c)));
    ini="stick_deadzone=12\nwidth=1280\nheight=720\nfps=60\nbitrate=25000\nstream_profile=smooth\n";
    config_load(&c);assert(c.left_min==12 && c.right_min==12 && c.left_max==100);
    assert(c.bitrate_kbps==25000 && c.stream_profile==0); // old saved settings never overwritten
    ini="stick_deadzone=12\nleft_min=3\nleft_max=95\n";
    config_load(&c);assert(c.left_min==3 && c.right_min==12 && c.left_max==95 && c.right_max==100);
    ini="stick_deadzone=14\nright_min=0\nright_max=90\n";
    config_load(&c);assert(c.left_min==14 && c.right_min==0 && c.left_max==100 && c.right_max==90);
    ini="stick_deadzone=9\nleft_max=80\nright_max=75\n";
    config_load(&c);assert(c.left_min==9 && c.right_min==9 && c.left_max==80 && c.right_max==75);
    ini="left_min=-1\nright_min=80\nleft_max=0\nright_max=200\ndisplay_mode=99\nui_layout=99\ndecode_workers=99\n";
    config_load(&c);assert(c.left_min==0 && c.right_min==30 && c.left_max==50 && c.right_max==100);
    assert(c.display_mode==0 && c.ui_layout==0 && c.decode_workers==4);
    c.language=1;c.adaptive_quality=1;c.decode_workers=3;c.display_mode=2;c.thread_layout=0;
    c.left_min=8;c.left_max=93;c.right_min=14;c.right_max=88;
    assert(config_save(&c));config_load(&loaded);assert(!memcmp(&c,&loaded,sizeof(c)));
    /* Interface language: preference round trip, Auto included. */
    for(int language=0;language<CONFIG_LANGUAGE_COUNT;language++) {
        c.language=language;assert(config_save(&c));config_load(&loaded);
        assert(loaded.language==language && !memcmp(&c,&loaded,sizeof(c)));
    }
    c.language=CONFIG_LANGUAGE_AUTO;assert(config_save(&c));assert(strstr(ini.c_str(),"\nlanguage=100\n"));
    config_load(&loaded);assert(loaded.language==CONFIG_LANGUAGE_AUTO && !memcmp(&c,&loaded,sizeof(c)));
    /* Saving Auto never stores the detected language; a second load agrees. */
    config_load(&c);assert(c.language==CONFIG_LANGUAGE_AUTO);assert(config_save(&c));config_load(&loaded);assert(loaded.language==CONFIG_LANGUAGE_AUTO);
    /* Legacy values keep their meaning, explicit English included. */
    ini="language=0\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_ENGLISH);
    ini="language=1\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_SPANISH);
    ini="language=2\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_PT_BR);
    ini="language=3\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_FRENCH);
    ini="language=7\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_RUSSIAN);
    ini="language=100\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_AUTO);
    /* Unreadable values keep the old English fallback. */
    ini="language=-1\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_ENGLISH);
    ini="language=8\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_ENGLISH);
    ini="language=99\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_ENGLISH);
    /* A config file without the key (fresh or older format) is Auto. */
    ini="width=1280\nheight=720\n";config_load(&c);assert(c.language==CONFIG_LANGUAGE_AUTO);
    ini.clear();config_load(&c);assert(c.language==CONFIG_LANGUAGE_AUTO);
    {
        /* Every XC_LANGUAGE_* the catalogs cover, the rest, and no answer. */
        static const struct {long xc;int want;} cases[]={
            {UI_XC_LANGUAGE_ENGLISH,CONFIG_LANGUAGE_ENGLISH},{UI_XC_LANGUAGE_SPANISH,CONFIG_LANGUAGE_SPANISH},
            {UI_XC_LANGUAGE_PORTUGUESE,CONFIG_LANGUAGE_PT_BR},{UI_XC_LANGUAGE_FRENCH,CONFIG_LANGUAGE_FRENCH},
            {UI_XC_LANGUAGE_ITALIAN,CONFIG_LANGUAGE_ITALIAN},{UI_XC_LANGUAGE_GERMAN,CONFIG_LANGUAGE_GERMAN},
            {UI_XC_LANGUAGE_POLISH,CONFIG_LANGUAGE_POLISH},{UI_XC_LANGUAGE_RUSSIAN,CONFIG_LANGUAGE_RUSSIAN},
            {UI_XC_LANGUAGE_JAPANESE,CONFIG_LANGUAGE_ENGLISH},{UI_XC_LANGUAGE_KOREAN,CONFIG_LANGUAGE_ENGLISH},
            {UI_XC_LANGUAGE_TCHINESE,CONFIG_LANGUAGE_ENGLISH},{UI_XC_LANGUAGE_SCHINESE,CONFIG_LANGUAGE_ENGLISH},
            {UI_XC_LANGUAGE_SCHINESE_DEPRECATED,CONFIG_LANGUAGE_ENGLISH},{UI_XC_LANGUAGE_SWEDISH,CONFIG_LANGUAGE_ENGLISH},
            {UI_XC_LANGUAGE_TURKISH,CONFIG_LANGUAGE_ENGLISH},{UI_XC_LANGUAGE_BNORWEGIAN,CONFIG_LANGUAGE_ENGLISH},
            {UI_XC_LANGUAGE_DUTCH,CONFIG_LANGUAGE_ENGLISH},{0x12,CONFIG_LANGUAGE_ENGLISH},{0xFF,CONFIG_LANGUAGE_ENGLISH},
            {-1,CONFIG_LANGUAGE_ENGLISH},{UI_XC_LANGUAGE_UNAVAILABLE,CONFIG_LANGUAGE_ENGLISH}};
        for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
            assert(ui_language_resolve(CONFIG_LANGUAGE_AUTO,cases[i].xc)==cases[i].want);
            /* A manual choice wins over every console language. */
            for(int manual=0;manual<CONFIG_LANGUAGE_COUNT;manual++)assert(ui_language_resolve(manual,cases[i].xc)==manual);
        }
        /* Settings cycle: Auto, then the eight catalogs, both directions. */
        int p=CONFIG_LANGUAGE_AUTO,seen=0;
        for(int i=0;i<9;i++){p=ui_language_cycle(p,1);seen|=1<<(p==CONFIG_LANGUAGE_AUTO?8:p);}
        assert(p==CONFIG_LANGUAGE_AUTO && seen==0x1FF);
        assert(ui_language_cycle(CONFIG_LANGUAGE_AUTO,-1)==CONFIG_LANGUAGE_RUSSIAN);
        assert(ui_language_cycle(CONFIG_LANGUAGE_AUTO,1)==CONFIG_LANGUAGE_ENGLISH);
        assert(ui_language_cycle(CONFIG_LANGUAGE_ENGLISH,-1)==CONFIG_LANGUAGE_AUTO);
        assert(!strcmp(ui_language_native_name(CONFIG_LANGUAGE_GERMAN),"Deutsch"));
        assert(!strcmp(ui_language_native_name(CONFIG_LANGUAGE_RUSSIAN),"\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9"));
        /* Release notes exist only in EN, ES and PT-BR. */
        assert(ui_language_release_notes(CONFIG_LANGUAGE_GERMAN)==CONFIG_LANGUAGE_ENGLISH);
        assert(ui_language_release_notes(CONFIG_LANGUAGE_SPANISH)==CONFIG_LANGUAGE_SPANISH);
        assert(ui_language_release_notes(CONFIG_LANGUAGE_PT_BR)==CONFIG_LANGUAGE_PT_BR);
    }
    ini="stream_profile=1080_smooth\nwidth=1920\nheight=1080\nfps=60\nbitrate=20000\nfast_decode=0\nimage_quality=2\n";
    config_load(&c);assert(c.fps==60 && c.bitrate_kbps==20000 && !c.fast_decode && c.image_quality==2 && config_video_preset(&c)==0);
    config_apply_preset(&c,CONFIG_PROFILE_1080_SMOOTH);assert(c.fps==30 && c.bitrate_kbps==10000);
    assert(!strcmp(config_profile_key(CONFIG_PROFILE_1080_SMOOTH),"1080_smooth"));
    assert(!strcmp(config_preset_name(CONFIG_PROFILE_1080_SMOOTH),"1080p30 (Experimental)"));
    assert(config_save(&c));config_load(&loaded);assert(config_video_preset(&loaded)==CONFIG_PROFILE_1080_SMOOTH);
    struct config lean=c;
    lean.fast_decode=true;lean.decode_workers=3;lean.stream_codec=STREAM_CODEC_MPEG2;
    lean.display_mode=2;
    config_select_factory(&lean,CONFIG_PROFILE_H264_LEAN_1080);
    assert(lean.width==1920 && lean.height==1080 && lean.fps==60 && lean.bitrate_kbps==30000);
    assert(lean.stream_codec==STREAM_CODEC_H264 && !lean.fast_decode && !lean.gpu_post_deblock);
    assert(lean.decode_workers==4 && lean.slice_count==0 && lean.vsync && lean.display_mode==2);
    assert(!strcmp(config_profile_key(CONFIG_PROFILE_H264_LEAN_1080),"1080_h264_lean"));
    assert(config_save(&lean));config_load(&loaded);
    assert(config_video_preset(&loaded)==CONFIG_PROFILE_H264_LEAN_1080);
    ini="stream_profile=smooth\nwidth=1280\nheight=720\nfps=60\nbitrate=18000\n";config_load(&c);assert(c.bitrate_kbps==18000 && config_video_preset(&c)==0);
    config_apply_preset(&c,CONFIG_PROFILE_SMOOTH);assert(c.bitrate_kbps==6000 && c.fps==60);
    ini="stream_profile=smooth\nwidth=1280\nheight=720\nfps=60\nbitrate=10000\n";config_load(&c);assert(c.bitrate_kbps==10000 && config_video_preset(&c)==0);
    ini="stream_profile=maximum_quality\nwidth=1280\nheight=720\nfps=60\nbitrate=10000\n";config_load(&c);assert(c.bitrate_kbps==10000 && config_video_preset(&c)==0);
    ini="stream_profile=1080_smooth\nwidth=1920\nheight=1080\nfps=30\nbitrate=8000\n";config_load(&c);assert(c.bitrate_kbps==8000 && config_video_preset(&c)==0);
    assert(config_profile_is_legacy(CONFIG_PROFILE_LOW_LATENCY) && !config_profile_is_visible(CONFIG_PROFILE_LOW_LATENCY));
    assert(!config_is_crt_factory(CONFIG_PROFILE_LOW_LATENCY));
    ini="width=1280\nheight=720\nfps=60\nbitrate=6000\nvsync=0\n";config_load(&c);
    assert(c.stream_profile==CONFIG_PROFILE_SMOOTH && config_match_factory(&c)==0 && !c.vsync);
    ini="stream_profile=low_latency\nwidth=1280\nheight=720\nfps=60\nbitrate=6000\nvsync=0\n";config_load(&c);
    assert(c.width==1280 && c.height==720 && c.fps==60 && c.bitrate_kbps==6000 && !c.vsync && config_video_preset(&c)==0);
    config_select_factory(&c,CONFIG_PROFILE_QUALITY);assert(c.bitrate_kbps==12000 && !strcmp(config_preset_name(CONFIG_PROFILE_QUALITY),"High Quality (Experimental)"));
    c.gpu_post_deblock=1;config_customize_stream(&c);assert(config_match_factory(&c)==0 && config_video_preset(&c)==0);
    assert(config_save(&c));config_load(&loaded);assert(loaded.gpu_post_deblock==1);
    config_select_factory(&loaded,CONFIG_PROFILE_SMOOTH);assert(loaded.gpu_post_deblock==0 && config_match_factory(&loaded)==CONFIG_PROFILE_SMOOTH);
    ini="mouse_speed=175\nmouse_acceleration=0\n";config_load(&c);
    assert(c.desktop.speed==175 && !c.desktop.acceleration && !c.desktop_start && c.desktop.keyboard==0);
    ini="desktop_speed=50\nmouse_speed=175\ndesktop_acceleration=1\nmouse_acceleration=0\n";config_load(&c);
    assert(c.desktop.speed==50 && c.desktop.acceleration);
    ini="mouse_speed=175\nmouse_acceleration=0\ndesktop_speed=75\ndesktop_acceleration=1\n";config_load(&c);
    assert(c.desktop.speed==75 && c.desktop.acceleration);
    assert(c.pc_guide_enabled);
    c.pc_guide_enabled=false;assert(config_save(&c));config_load(&loaded);assert(!loaded.pc_guide_enabled);
    assert(c.explorer.view_mode==FE_VIEW_DETAILS && c.explorer.sort_by==FE_SORT_NAME && c.explorer.folders_first);
    assert(c.explorer.confirm_delete && c.explorer.show_preview_pane && c.explorer.remember_last_dir);
    c.explorer.view_mode=FE_VIEW_ICONS;c.explorer.sort_by=FE_SORT_SIZE;c.explorer.sort_dir=FE_SORT_DESC;
    c.explorer.folders_first=false;c.explorer.show_extensions=false;c.explorer.show_hidden=true;
    c.explorer.show_sizes=false;c.explorer.show_preview_pane=false;c.explorer.confirm_delete=false;
    c.explorer.remember_last_dir=false;c.explorer.thumbnail_cache=false;
    strcpy(c.explorer.last_dir,"Hdd1:\\Apps\\");
    assert(config_save(&c));config_load(&loaded);
    assert(loaded.explorer.view_mode==FE_VIEW_ICONS && loaded.explorer.sort_by==FE_SORT_SIZE && loaded.explorer.sort_dir==FE_SORT_DESC);
    assert(!loaded.explorer.folders_first && !loaded.explorer.show_extensions && loaded.explorer.show_hidden);
    assert(!loaded.explorer.show_sizes && !loaded.explorer.show_preview_pane && !loaded.explorer.confirm_delete);
    assert(!loaded.explorer.remember_last_dir && !loaded.explorer.thumbnail_cache && !strcmp(loaded.explorer.last_dir,"Hdd1:\\Apps\\"));
    ini="fe_view=99\nfe_sort_by=-5\nfe_sort_dir=8\n";config_load(&loaded);
    assert(loaded.explorer.view_mode==FE_VIEW_DETAILS && loaded.explorer.sort_by==FE_SORT_NAME && loaded.explorer.sort_dir==FE_SORT_ASC);
    assert(config_reset_preferences(&loaded) && loaded.pc_guide_enabled && loaded.explorer.view_mode==FE_VIEW_DETAILS && loaded.explorer.confirm_delete);
    puts("PASS: old INI preservation, new defaults, save/load, bounds, preset isolation and custom values.");
}
