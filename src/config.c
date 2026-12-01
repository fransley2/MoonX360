#include "config.h"
#include "crt_resolutions.h"
#include "frame_pacing.h"
#include "wake.h"
#include "aurora_launch.h"
#include "aurora_paths.h"

#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

void config_defaults(struct config *c)
{
    memset(c, 0, sizeof(*c));
    desktop_defaults(&c->desktop);
    fe_settings_defaults(&c->explorer);
    c->ui_motion = true;
    c->ui_effects = true;
    c->home_layout = CONFIG_HOME_HOST_HUB;
    c->ui_theme = 1; /* Aurora */
    c->ui_backdrop = 0; /* Contours */
    c->library_layout = 1; /* Grid */
    c->menu_sounds = true;c->menu_volume = 18;
    c->language = CONFIG_LANGUAGE_AUTO; /* new installs follow the Xbox language */
    c->width = 1280;
    c->height = 720;
    c->fps = CONFIG_FPS_DEFAULT;
    c->bitrate_kbps = 6000;
    c->packet_size = 1024;
    c->fast_decode = false;
    c->renderer = 0;
    c->decoder_backend = VIDEO_DECODER_FFMPEG;
    c->vsync = true;
    c->sops = true;
    c->history_enabled = true;
    c->local_audio = false;
    c->audio_mode = 0;
    c->mouse_speed=100;c->mouse_acceleration=0;c->mouse_scroll_ms=100;
    c->stream_profile = CONFIG_PROFILE_SMOOTH;
    c->launch_cover_ms = 0;
    c->launch_animation = true;
    c->mdns_discovery = true;
    c->thread_layout = 1;
    c->decode_workers = 4;
    c->mpeg2_threads = 4;
    c->mpeg2_vmx = 7;
    c->h264_cpu_opt = 1;
    c->aurora_direct_enabled=true;
    c->pc_guide_enabled=true;
    c->crt_size_x = 100;
    c->crt_size_y = 100;
    c->artwork_cache_enabled=true;c->artwork_cache_mb=128;
    snprintf(c->aurora_shortcuts_folder,sizeof(c->aurora_shortcuts_folder),"Hdd1:\\Apps\\MoonX360\\Shortcuts\\");
    snprintf(c->aurora_main_xex,sizeof(c->aurora_main_xex),"Hdd1:\\Apps\\MoonX360\\default.xex");
    c->left_max = c->right_max = 100;
    c->frame_pacing_mode = FRAME_PACING_LATEST_WINS;
    c->update_channel = 0;
    c->auto_update_check = true;
}

static void trim(char *s)
{
    char *e;

    while (*s == ' ' || *s == '\t')
        memmove(s, s + 1, strlen(s));
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = '\0';
}

static struct {
    bool rejected;
    int width, height;
    const char *reason;
} config_resolution_diag;

bool config_last_resolution_rejected(int *width,int *height,const char **reason)
{
    if(!config_resolution_diag.rejected)return false;
    if(width)*width=config_resolution_diag.width;
    if(height)*height=config_resolution_diag.height;
    if(reason)*reason=config_resolution_diag.reason;
    return true;
}

void config_load(struct config *c)
{
    char *text, *line, *save=NULL;
    bool have_overlay_mode=false, have_profile=false, have_left_min=false, have_right_min=false;
    bool have_refresh_ms=false,have_desktop_speed=false,have_desktop_acceleration=false;
    bool have_mouse_speed=false,have_mouse_acceleration=false;

    memset(&config_resolution_diag, 0, sizeof(config_resolution_diag));
    config_defaults(c);
    text = storage_read("moonlight.ini", NULL);
    if (text == NULL)
        return;

    for (line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *eq = strchr(line, '=');

        if (line[0] == '#' || line[0] == ';' || eq == NULL)
            continue;
        *eq = '\0';
        trim(line);
        trim(eq + 1);

        if (!strcmp(line, "host"))
            snprintf(c->host, sizeof(c->host), "%s", eq + 1);
        else if (!strcmp(line,"host_uuid")){if(wake_identity_valid(eq+1))snprintf(c->host_uuid,sizeof(c->host_uuid),"%s",eq+1);else c->host_uuid[0]=0;}
        else if(!strcmp(line,"aurora_enabled"))c->aurora_enabled=!strcmp(eq+1,"1");
        else if(!strcmp(line,"aurora_direct_enabled"))c->aurora_direct_enabled=!strcmp(eq+1,"1");
        else if(!strcmp(line,"artwork_cache_enabled"))c->artwork_cache_enabled=!strcmp(eq+1,"1");
        else if(!strcmp(line,"artwork_cache_mb")){int n=atoi(eq+1);if(n==32 || n==64 || n==128)c->artwork_cache_mb=n;}
        else if(!strcmp(line,"aurora_cache_handling"))c->aurora_cache_handling=!strcmp(eq+1,"1")?1:0;
        else if(!strcmp(line,"aurora_shortcuts_folder")){char path[160];if(aurora_path_normalize(path,sizeof(path),eq+1,0))snprintf(c->aurora_shortcuts_folder,sizeof(c->aurora_shortcuts_folder),"%s",path);}
        else if(!strcmp(line,"aurora_main_xex")){char path[160];if(aurora_path_normalize(path,sizeof(path),eq+1,1))snprintf(c->aurora_main_xex,sizeof(c->aurora_main_xex),"%s",path);}
        else if(!strcmp(line,"aurora_path")){char path[160];if(aurora_path_normalize(path,sizeof(path),eq+1,0))snprintf(c->aurora_path,sizeof(c->aurora_path),"%s",path);}
        else if(!strcmp(line,"aurora_default_profile") && strlen(eq+1)<sizeof(c->aurora_default_profile) && moonx_launch_text(eq+1,sizeof(c->aurora_default_profile),0))snprintf(c->aurora_default_profile,sizeof(c->aurora_default_profile),"%s",eq+1);
        else if (!strcmp(line,"ui_safe_area")){int n=atoi(eq+1);c->ui_safe_area=n>=0 && n<=10?n:0;}
        else if (!strcmp(line,"refresh_smoothing"))c->refresh_smoothing=!strcmp(eq+1,"1")?1:0;
        else if (!strcmp(line,"smoothing_strength"))c->smoothing_strength=!strcmp(eq+1,"1")?1:0;
        else if (!strcmp(line,"gpu_post_deblock"))c->gpu_post_deblock=!strcmp(eq+1,"1")?1:0;
        else if (!strcmp(line,"crt_clarity"))c->crt_clarity=!strcmp(eq+1,"1");
        else if (!strcmp(line,"crt_scaling")){int n=atoi(eq+1);c->crt_scaling=n>=0 && n<CRT_SCALE_COUNT?n:CRT_SCALE_AUTO;}
        else if (!strcmp(line,"crt_aspect")){int n=atoi(eq+1);c->crt_aspect=n>=0 && n<CRT_ASPECT_COUNT?n:CRT_ASPECT_4_3;}
        else if (!strcmp(line,"crt_integer_scale"))c->crt_integer_scale=!strcmp(eq+1,"1")?1:0;
        else if (!strcmp(line,"crt_size_x")){int n=atoi(eq+1);c->crt_size_x=n<80?80:n>110?110:n;}
        else if (!strcmp(line,"crt_size_y")){int n=atoi(eq+1);c->crt_size_y=n<80?80:n>110?110:n;}
        else if (!strcmp(line,"crt_overscan")){int n=atoi(eq+1);c->crt_overscan=n<0?0:n>10?10:n;}
        else if (!strcmp(line,"frame_pacing_mode")){int n=atoi(eq+1);c->frame_pacing_mode=n>=0 && n<FRAME_PACING_COUNT?n:0;}
        else if (!strcmp(line,"crt_pos_x")){int n=atoi(eq+1);c->crt_pos_x=n<-20?-20:n>20?20:n;}
        else if (!strcmp(line,"crt_pos_y")){int n=atoi(eq+1);c->crt_pos_y=n<-20?-20:n>20?20:n;}
        else if (!strcmp(line,"crt_origin_preset")){int n=atoi(eq+1);c->crt_origin_preset=config_is_crt_factory(n)?n:0;}
        else if (!strcmp(line,"crt_display_backup"))c->crt_display_backup=!strcmp(eq+1,"1");
        else if (!strcmp(line,"previous_display_mode")){int n=atoi(eq+1);c->previous_display_mode=n>=0 && n<=4?n:0;}
        else if (!strcmp(line,"previous_ui_layout"))c->previous_ui_layout=atoi(eq+1);
        else if (!strcmp(line,"previous_safe_area")){int n=atoi(eq+1);c->previous_safe_area=n>=0 && n<=10?n:0;}
        else if (!strcmp(line, "mdns_discovery"))
            c->mdns_discovery = !strcmp(eq+1,"true") || atoi(eq+1)!=0;
        else if (!strcmp(line,"user_profile")) {if(config_profile_name_valid(eq+1))snprintf(c->user_profile,sizeof(c->user_profile),"%s",eq+1);}
        else if (!strcmp(line,"launch_animation"))c->launch_animation=!strcmp(eq+1,"1") || !strcmp(eq+1,"true");
        else if (!strcmp(line,"launch_cover_ms")) {int v=atoi(eq+1);c->launch_cover_ms=v<0?0:v>10000?10000:v;}
        else if (!strcmp(line, "stream_profile")) {
            c->stream_profile=0;have_profile=true;
            for(int i=0;i<CONFIG_PROFILE_COUNT;i++)
                if(!strcmp(eq+1,config_profile_key(i)))c->stream_profile=i;
            if(!strcmp(eq+1,"high_quality"))c->stream_profile=CONFIG_PROFILE_QUALITY;
        }
        else if (!strcmp(line,"performance_overlay")) {
            static const char *names[]={"off","basic","detailed","developer"};
            c->overlay_mode=0;have_overlay_mode=true;
            if(!strcmp(eq+1,"simple"))c->overlay_mode=1;
            else for(int i=0;i<4;i++)if(!strcmp(eq+1,names[i]))c->overlay_mode=i;
        }
        else if (!strcmp(line, "adaptive_quality")) c->adaptive_quality=atoi(eq+1)==1;
        else if (!strcmp(line, "video_refresh_interval") && !have_refresh_ms) {
            int seconds=atoi(eq+1);
            int milliseconds=seconds>=0 && seconds<=60?seconds*1000:0;
            c->refresh_interval_ms=config_refresh_interval_supported(milliseconds)?milliseconds:0;
        }
        else if (!strcmp(line, "video_refresh_interval_ms")) {
            int milliseconds=atoi(eq+1);
            c->refresh_interval_ms=config_refresh_interval_supported(milliseconds)?milliseconds:0;
            have_refresh_ms=true;
        }
        else if (!strcmp(line, "display_mode")) c->display_mode=atoi(eq+1);
        else if (!strcmp(line, "ui_layout")) c->ui_layout=atoi(eq+1);
        else if (!strcmp(line,"mouse_hud")) {int v=atoi(eq+1);c->mouse_hud=v>=0 && v<3?v:0;}
        else if (!strcmp(line,"stream_menu_style")) {int v=atoi(eq+1);c->stream_menu_style=v==1?1:0;}
        else if (!strcmp(line,"ui_motion"))c->ui_motion=!strcmp(eq+1,"1");
        else if (!strcmp(line,"ui_effects"))c->ui_effects=!strcmp(eq+1,"1");
        else if (!strcmp(line,"home_layout")) {int v=atoi(eq+1);c->home_layout=v>=0 && v<CONFIG_HOME_LAYOUT_COUNT?v:c->home_layout;}
        else if (!strcmp(line,"ui_theme")) {int v=atoi(eq+1);c->ui_theme=v>=0 && v<CONFIG_THEME_COUNT?v:c->ui_theme;}
        else if (!strcmp(line,"ui_backdrop")) {int v=atoi(eq+1);c->ui_backdrop=v>=0 && v<=3?v:c->ui_backdrop;}
        else if (!strcmp(line,"library_layout")) {int v=atoi(eq+1);c->library_layout=v>=0 && v<3?v:c->library_layout;}
        else if (!strcmp(line,"menu_sounds"))c->menu_sounds=!strcmp(eq+1,"1");
        else if (!strcmp(line,"menu_volume")) {int v=atoi(eq+1);c->menu_volume=v>=0 && v<=100?v:18;}
        else if (!strcmp(line,"ui_background")) {int v=atoi(eq+1);c->ui_background=v>=0 && v<5?v:0;}
        else if (!strcmp(line,"ui_accent")) {int v=atoi(eq+1);c->ui_accent=v>=0 && v<4?v:0;}
        else if (!strcmp(line, "language")) {
            /* Legacy 0/1/2 and explicit choices load as saved; Auto stays Auto.
             * An unreadable value keeps the old fallback, English. */
            int language=atoi(eq+1);
            c->language=ui_language_preference_valid(language)?language:CONFIG_LANGUAGE_ENGLISH;
        }
        else if (!strcmp(line, "thread_layout")) c->thread_layout=atoi(eq+1)==1;
        else if (!strcmp(line, "decode_workers")) c->decode_workers=atoi(eq+1)==3?3:4;
        else if (!strcmp(line, "left_min")) {c->left_min=atoi(eq+1);have_left_min=true;}
        else if (!strcmp(line, "left_max")) c->left_max=atoi(eq+1);
        else if (!strcmp(line, "right_min")) {c->right_min=atoi(eq+1);have_right_min=true;}
        else if (!strcmp(line, "right_max")) c->right_max=atoi(eq+1);
        else if (!strcmp(line, "width"))
            c->width = atoi(eq + 1);
        else if (!strcmp(line, "height"))
            c->height = atoi(eq + 1);
        else if (!strcmp(line, "fps"))
            c->fps = atoi(eq + 1);
        else if (!strcmp(line, "bitrate")) {
            long rate = strtol(eq + 1, NULL, 10);
            c->bitrate_kbps = rate < CONFIG_BITRATE_MIN ? CONFIG_BITRATE_MIN :
                              rate > CONFIG_BITRATE_MAX ? CONFIG_BITRATE_MAX : (int)rate;
        }
        else if (!strcmp(line, "slices")) {
            long slices = strtol(eq + 1, NULL, 10);
            c->slice_count = slices == 8 || slices == 12 || slices == 16 ? (int)slices : 0;
        }
        else if (!strcmp(line, "packet_size"))
            c->packet_size = atoi(eq + 1);
        else if (!strcmp(line, "fast_decode"))
            c->fast_decode = fast_decode_parse(eq + 1);
        else if (!strcmp(line, "video_codec"))
            c->stream_codec = stream_codec_parse(eq + 1);
        else if (!strcmp(line, "h264_cpu_opt")) {
            long m = strtol(eq + 1, NULL, 10);
            c->h264_cpu_opt = m >= 0 && m <= 2 ? (int)m : 1;
        }
        else if (!strcmp(line, "mpeg2_vmx"))
            c->mpeg2_vmx = (int)(strtoul(eq + 1, NULL, 10) & 7u);
        else if (!strcmp(line, "mpeg2_threads"))
            c->mpeg2_threads = atoi(eq + 1) == 6 ? 6 : 4;
        else if (!strcmp(line, "mpeg2_jobs")) {
            long jobs = strtol(eq + 1, NULL, 10);
            c->mpeg2_jobs = jobs >= 4 && jobs <= 16 ? (int)jobs : 0;
        }
        else if (!strcmp(line, "shared_video_frames"))
            c->shared_video_frames = atoi(eq + 1) != 0;
        else if (!strcmp(line, "decoder_backend"))
            c->decoder_backend = video_decoder_parse(eq + 1);
        else if (!strcmp(line, "renderer")) {
            if (!strcmp(eq + 1, "cpu"))
                c->renderer = 1;
            else if (!strcmp(eq + 1, "cpu_hwcolor"))
                c->renderer = 2;
            else
                c->renderer = 0;
        }
        else if (!strcmp(line, "vsync"))
            c->vsync = atoi(eq + 1) != 0;
        else if (!strcmp(line, "sops"))
            c->sops = atoi(eq + 1) != 0;
        else if (!strcmp(line, "quit_combo"))
            c->quit_combo = atoi(eq + 1) == 1 ? 1 : 0;
        else if (!strcmp(line, "pc_guide_enabled"))
            c->pc_guide_enabled = atoi(eq + 1) != 0;
        else if (!strcmp(line, "stick_deadzone")) {
            int v = atoi(eq + 1);
            c->stick_deadzone = v < 0 ? 0 : v > 30 ? 30 : v;
        }
        else if (!strcmp(line, "session_report"))
            c->session_report = atoi(eq + 1) != 0;
        else if (!strcmp(line, "stats_overlay"))
            c->stats_overlay = atoi(eq + 1) != 0;
        else if (!strcmp(line, "overlay_mode")) {
            int mode=atoi(eq+1);c->overlay_mode=mode>=0 && mode<=3?mode:0;have_overlay_mode=true;
        }
        else if (!strcmp(line, "image_quality")) {
            int mode=atoi(eq+1);c->image_quality=mode>=0 && mode<=2?mode:0;
        }
        else if (!strcmp(line, "history_enabled"))
            c->history_enabled=atoi(eq+1)!=0;
        else if (!strcmp(line, "diagnostic_log"))
            c->diagnostic_log = atoi(eq + 1) != 0;
        else if(!strcmp(line,"desktop_start"))c->desktop_start=!strcmp(eq+1,"1");
        else if(!strcmp(line,"desktop_host")){if(wake_identity_valid(eq+1))snprintf(c->desktop_host,sizeof(c->desktop_host),"%s",eq+1);}
        else if(!strcmp(line,"desktop_app")){int v=atoi(eq+1);c->desktop_app=v>0?v:0;}
        else if(!strcmp(line,"desktop_speed")){have_desktop_speed=true;int v=atoi(eq+1);c->desktop.speed=v<25?25:v>200?200:v;}
        else if(!strcmp(line,"desktop_deadzone")){int v=atoi(eq+1);c->desktop.deadzone=v<0?0:v>30?30:v;}
        else if(!strcmp(line,"desktop_acceleration")){have_desktop_acceleration=true;c->desktop.acceleration=!strcmp(eq+1,"1");}
        else if(!strcmp(line,"desktop_precision")){int v=atoi(eq+1);c->desktop.precision=v<10?10:v>75?75:v;}
        else if(!strcmp(line,"desktop_scroll")){int v=atoi(eq+1);c->desktop.scroll_speed=v<25?25:v>200?200:v;}
        else if(!strcmp(line,"desktop_keyboard")){int v=atoi(eq+1);c->desktop.keyboard=v>=0 && v<=2?v:0;}
        else if(!strcmp(line,"desktop_kb_style")){int v=atoi(eq+1);c->desktop.kb_style=v==1?1:0;}
        else if(!strcmp(line,"desktop_kb_mode")){int v=atoi(eq+1);c->desktop.kb_mode=v==1?1:0;}
        else if(!strncmp(line,"desktop_map_",12)){char *end;long slot=strtol(line+12,&end,10);if(end!=line+12 && !*end && slot>=0 && slot<DESKTOP_BINDINGS){char *tail;long v=strtol(eq+1,&tail,10);if(tail!=eq+1 && !*tail && v>=0 && v<DA_COUNT)desktop_remap(&c->desktop,(int)slot,(int)v);}}
        else if (!strcmp(line,"mouse_speed")){have_mouse_speed=true;int v=atoi(eq+1);c->mouse_speed=v<25?25:v>200?200:v;}
        else if (!strcmp(line,"mouse_acceleration")){have_mouse_acceleration=true;c->mouse_acceleration=atoi(eq+1)!=0;}
        else if (!strcmp(line,"mouse_scroll_ms")){int v=atoi(eq+1);c->mouse_scroll_ms=v<50?50:v>400?400:v;}
        else if (!strcmp(line, "audio_mode")) c->audio_mode=atoi(eq+1)==1?1:0;
        else if (!strcmp(line, "local_audio"))
            c->local_audio = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_view")) c->explorer.view_mode = atoi(eq + 1);
        else if (!strcmp(line, "fe_sort_by")) c->explorer.sort_by = atoi(eq + 1);
        else if (!strcmp(line, "fe_sort_dir")) c->explorer.sort_dir = atoi(eq + 1);
        else if (!strcmp(line, "fe_folders_first")) c->explorer.folders_first = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_show_extensions")) c->explorer.show_extensions = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_show_hidden")) c->explorer.show_hidden = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_show_sizes")) c->explorer.show_sizes = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_show_preview")) c->explorer.show_preview_pane = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_confirm_delete")) c->explorer.confirm_delete = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_remember_last_dir")) c->explorer.remember_last_dir = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_thumbnail_cache")) c->explorer.thumbnail_cache = atoi(eq + 1) != 0;
        else if (!strcmp(line, "update_channel")) c->update_channel = !strcmp(eq + 1, "beta") ? 1 : 0;
        else if (!strcmp(line, "auto_update_check")) c->auto_update_check = atoi(eq + 1) != 0;
        else if (!strcmp(line, "fe_last_dir")) {
            char d[160];
            if (aurora_path_normalize(d, sizeof(d), eq + 1, 0))
                snprintf(c->explorer.last_dir, sizeof(c->explorer.last_dir), "%s", d);
            else
                snprintf(c->explorer.last_dir, sizeof(c->explorer.last_dir), "%s", eq + 1);
        }
    }
    free(text);
    fe_settings_sanitize(&c->explorer);
    /* Read-only migration; saved Desktop values win regardless of INI order. */
    if(!have_desktop_speed && have_mouse_speed)c->desktop.speed=c->mouse_speed;
    if(!have_desktop_acceleration && have_mouse_acceleration)c->desktop.acceleration=c->mouse_acceleration;
    if(!have_left_min)c->left_min=c->stick_deadzone;
    if(!have_right_min)c->right_min=c->stick_deadzone;
    if(c->display_mode<0 || c->display_mode>4)c->display_mode=0;
    if(c->ui_layout<0 || c->ui_layout>=UI_LAYOUT_COUNT)c->ui_layout=UI_LAYOUT_AUTO;
    if(c->previous_ui_layout<0 || c->previous_ui_layout>=UI_LAYOUT_COUNT)
        c->previous_ui_layout=UI_LAYOUT_AUTO;
    c->left_min=c->left_min<0?0:c->left_min>30?30:c->left_min;
    c->right_min=c->right_min<0?0:c->right_min>30?30:c->right_min;
    c->left_max=c->left_max<50?50:c->left_max>100?100:c->left_max;
    c->right_max=c->right_max<50?50:c->right_max>100?100:c->right_max;
    if(!have_overlay_mode)c->overlay_mode=c->stats_overlay?3:0;
    c->stats_overlay=c->overlay_mode!=0;
    if (!crt_stream_resolution_supported(c->width, c->height)) {
        config_resolution_diag.rejected = true;
        config_resolution_diag.width = c->width;
        config_resolution_diag.height = c->height;
        config_resolution_diag.reason = crt_stream_resolution_rejection_reason(c->width, c->height);
        c->width=1280;
        c->height=720;
    }
    if(c->packet_size<512 || c->packet_size>1400)c->packet_size=1024;
    if (!config_fps_supported(c->fps)) c->fps = CONFIG_FPS_DEFAULT;
    if (!config_slices_supported(c->slice_count)) c->slice_count = 0;
    if(!have_profile && !c->user_profile[0]) {
        c->stream_profile=0;
        for(int i=1;i<CONFIG_PROFILE_WIRELESS;i++) {
            struct config test=*c;config_apply_preset(&test,i);
            if(test.width==c->width && test.height==c->height && test.fps==c->fps &&
               test.bitrate_kbps==c->bitrate_kbps)c->stream_profile=i;
        }

    }
    /* Existing selections of the ancient 35 Mbps factory preset adopt its current bitrate.
     * Leave v0.2.5 and custom/user-created profiles untouched. */
    if(have_profile && !c->user_profile[0] &&
       c->stream_profile==CONFIG_PROFILE_QUALITY &&
       c->width==1280 && c->height==720 && c->fps==60 && c->bitrate_kbps==35000)
        c->bitrate_kbps=12000;
    c->stream_profile=config_video_preset(c);
    if(have_profile && c->stream_profile==CONFIG_PROFILE_WIRELESS && c->refresh_interval_ms==5000)
        c->refresh_interval_ms=0;
}

size_t config_serialize(const struct config *c,char *buf,size_t capacity)
{
    int n = snprintf(buf, capacity,
        "# Moonlight for Xbox 360\n"
        "host=%s\nhost_uuid=%s\n"
        "width=%d\n"
        "height=%d\n"
        "fps=%d\n"
        "# kbps\n"
        "bitrate=%d\n"
        "packet_size=%d\n"
        "# slices: 0 Auto, 8, 12, 16 (next connection only)\n"
        "slices=%d\n"
        "# 1 = Fast Decode On (legacy FAST + skip H.264 deblocking)\n"
        "fast_decode=%d\n"
        "# gpu (default), cpu, or cpu_hwcolor (experimental)\n"
        "renderer=%s\n"
        "# next-session decoder: ffmpeg (default), system_gpu (unavailable), auto\n"
        "decoder_backend=%s\nvideo_codec=%s\nmpeg2_vmx=%d\nmpeg2_threads=%d\nmpeg2_jobs=%d\nshared_video_frames=%d\n"
        "# H.264 CPU decoder: 0 Legacy, 1 Optimized (bit-exact, default), 2 Experimental\n"
        "h264_cpu_opt=%d\n"
        "# GPU renderer: wait for vertical blank before showing a frame (no tearing)\n"
        "vsync=%d\n"
        "sops=%d\n"
        "local_audio=%d\naudio_mode=%d\nmouse_speed=%d\nmouse_acceleration=%d\nmouse_scroll_ms=%d\n"
        "quit_combo=%d\n"
        "stick_deadzone=%d\n"
        "session_report=%d\n"
        "stats_overlay=%d\n"
        "diagnostic_log=%d\n"
        "overlay_mode=%d\nimage_quality=%d\nhistory_enabled=%d\n"
        "user_profile=%s\nlaunch_cover_ms=%d\nlaunch_animation=%d\nstream_profile=%s\nmdns_discovery=%s\nperformance_overlay=%s\n"
        "ui_safe_area=%d\nrefresh_smoothing=%d\nsmoothing_strength=%d\ncrt_clarity=%d\ncrt_scaling=%d\ncrt_aspect=%d\ncrt_pos_x=%d\ncrt_pos_y=%d\ncrt_origin_preset=%d\ncrt_display_backup=%d\nprevious_display_mode=%d\nprevious_ui_layout=%d\nprevious_safe_area=%d\nadaptive_quality=%d\nvideo_refresh_interval_ms=%d\ndisplay_mode=%d\nui_layout=%d\nlanguage=%d\nthread_layout=%d\ndecode_workers=%d\n"
        "left_min=%d\nleft_max=%d\nright_min=%d\nright_max=%d\nui_background=%d\nui_accent=%d\nui_motion=%d\nmenu_sounds=%d\nmenu_volume=%d\nmouse_hud=%d\nstream_menu_style=%d\n"
        "aurora_enabled=%d\naurora_direct_enabled=%d\nartwork_cache_enabled=%d\nartwork_cache_mb=%d\naurora_cache_handling=%d\naurora_shortcuts_folder=%s\naurora_main_xex=%s\naurora_path=%s\naurora_default_profile=%s\n",
        c->host,c->host_uuid, c->width, c->height, c->fps, c->bitrate_kbps, c->packet_size, c->slice_count,
        c->fast_decode, c->renderer == 1 ? "cpu" : c->renderer == 2 ? "cpu_hwcolor" : "gpu",
        video_decoder_key(c->decoder_backend),stream_codec_key(c->stream_codec),
        c->mpeg2_vmx,c->mpeg2_threads,c->mpeg2_jobs,c->shared_video_frames,c->h264_cpu_opt,
        c->vsync, c->sops, c->local_audio, c->audio_mode,c->mouse_speed,c->mouse_acceleration,c->mouse_scroll_ms, c->quit_combo, c->stick_deadzone, c->session_report,
        config_overlay_mode(c)!=0, c->diagnostic_log,config_overlay_mode(c),c->image_quality,c->history_enabled,
        c->user_profile,c->launch_cover_ms,c->launch_animation,config_profile_key(config_video_preset(c)),c->mdns_discovery?"true":"false",
        config_overlay_mode(c)==0?"off":config_overlay_mode(c)==1?"basic":config_overlay_mode(c)==2?"detailed":"developer",
        c->ui_safe_area,c->refresh_smoothing,c->smoothing_strength,c->crt_clarity,c->crt_scaling,c->crt_aspect,c->crt_pos_x,c->crt_pos_y,c->crt_origin_preset,c->crt_display_backup,c->previous_display_mode,c->previous_ui_layout,c->previous_safe_area,c->adaptive_quality,c->refresh_interval_ms,c->display_mode,c->ui_layout,c->language,c->thread_layout,c->decode_workers,
        c->left_min,c->left_max,c->right_min,c->right_max,c->ui_background,c->ui_accent,c->ui_motion,c->menu_sounds,c->menu_volume,c->mouse_hud,c->stream_menu_style,
        c->aurora_enabled,c->aurora_direct_enabled,c->artwork_cache_enabled,c->artwork_cache_mb,c->aurora_cache_handling,c->aurora_shortcuts_folder,c->aurora_main_xex,c->aurora_path,c->aurora_default_profile);
    if(n<0 || (size_t)n>=capacity)return 0;
    int added=snprintf(buf+n,capacity-n,
        "desktop_start=%d\ndesktop_host=%s\ndesktop_app=%d\ndesktop_speed=%d\ndesktop_deadzone=%d\ndesktop_acceleration=%d\ndesktop_precision=%d\ndesktop_scroll=%d\ndesktop_keyboard=%d\ndesktop_kb_style=%d\ndesktop_kb_mode=%d\ngpu_post_deblock=%d\npc_guide_enabled=%d\n",
        c->desktop_start,c->desktop_host,c->desktop_app,c->desktop.speed,c->desktop.deadzone,c->desktop.acceleration,c->desktop.precision,c->desktop.scroll_speed,c->desktop.keyboard,c->desktop.kb_style,c->desktop.kb_mode,c->gpu_post_deblock,c->pc_guide_enabled?1:0);
    if(added<0 || (size_t)added>=capacity-n)return 0;n+=added;
    for(int i=0;i<DESKTOP_BINDINGS;i++){
        added=snprintf(buf+n,capacity-n,"desktop_map_%d=%d\n",i,c->desktop.mapping[i]);
        if(added<0 || (size_t)added>=capacity-n)return 0;n+=added;
    }
    added=snprintf(buf+n,capacity-n,
        "crt_integer_scale=%d\ncrt_size_x=%d\ncrt_size_y=%d\ncrt_overscan=%d\nframe_pacing_mode=%d\n"
        "fe_view=%d\nfe_sort_by=%d\nfe_sort_dir=%d\nfe_folders_first=%d\nfe_show_extensions=%d\n"
        "fe_show_hidden=%d\nfe_show_sizes=%d\nfe_show_preview=%d\nfe_confirm_delete=%d\n"
        "fe_remember_last_dir=%d\nfe_thumbnail_cache=%d\nfe_last_dir=%s\n"
        "update_channel=%s\nauto_update_check=%d\nui_effects=%d\nhome_layout=%d\nui_theme=%d\nlibrary_layout=%d\nui_backdrop=%d\n",
        c->crt_integer_scale,c->crt_size_x,c->crt_size_y,c->crt_overscan,c->frame_pacing_mode,
        c->explorer.view_mode,c->explorer.sort_by,c->explorer.sort_dir,
        c->explorer.folders_first?1:0,c->explorer.show_extensions?1:0,
        c->explorer.show_hidden?1:0,c->explorer.show_sizes?1:0,
        c->explorer.show_preview_pane?1:0,c->explorer.confirm_delete?1:0,
        c->explorer.remember_last_dir?1:0,c->explorer.thumbnail_cache?1:0,c->explorer.last_dir,
        c->update_channel==1?"beta":"stable",c->auto_update_check?1:0,c->ui_effects?1:0,c->home_layout,c->ui_theme,c->library_layout,c->ui_backdrop);
    if(added<0 || (size_t)added>=capacity-n)return 0;n+=added;
    return (size_t)n;
}
/* Read-only loading never rewrites settings. Before a legacy format-5 value 2
 * is saved as Boolean On/Off, keep the original bytes and verify the backup.
 * Backups are never replaced; failure leaves the original file untouched. */
static bool config_has_compat_fast(const char *text)
{
    /* Saving versions 1-4 also upgrades the profile container to version 5. */
    if(!strncmp(text,"XENON_PROFILES ",15) && text[15]>='1' && text[15]<='4' && text[16]==' ')return true;
    if(!strncmp(text,"XENON_PROFILES 5 ",17)) {
        const char *line=strchr(text,'\n');
        while(line && *++line && strncmp(line,"CHECKSUM ",9)) {
            const char *end=strchr(line,'\n'),*field=line;
            if(!end)break;
            for(int i=0;i<7 && field;i++) {
                const char *tab=strchr(field,'\t');field=tab && tab<end?tab+1:NULL;
            }
            if(field && field+1<end && field[0]=='2' && field[1]=='\t')return true;
            line=end;
        }
        return false;
    }
    for(const char *line=text;line && *line;) {
        const char *end=strchr(line,'\n');if(!end)end=line+strlen(line);
        while(line<end && (*line==' ' || *line=='\t'))line++;
        if(end-line>=11 && !strncmp(line,"fast_decode",11)) {
            const char *value=line+11;
            while(value<end && (*value==' ' || *value=='\t'))value++;
            if(value<end && *value++=='=') {
                while(value<end && (*value==' ' || *value=='\t'))value++;
                if(value<end && *value++=='2') {
                    while(value<end && (*value==' ' || *value=='\t' || *value=='\r'))value++;
                    if(value==end)return true;
                }
            }
        }
        line=*end?end+1:NULL;
    }
    return false;
}
static bool config_backup_compat_fast(const char *name)
{
    size_t bytes=0;errno=0;char *original=storage_read(name,&bytes);
    if(!original)return errno==0 || errno==ENOENT;
    if(!config_has_compat_fast(original)){free(original);return true;}
    bytes=strlen(original);
    char backup[80];snprintf(backup,sizeof(backup),"%s.fastdecode.bak",name);
    size_t check_bytes=0;errno=0;char *check=storage_read(backup,&check_bytes);
    if(check){bool ok=strlen(check)>0;free(check);free(original);return ok;}
    if(errno && errno!=ENOENT){free(original);return false;}
    bool ok=storage_write(backup,original,bytes);
    if(ok) {
        check=storage_read(backup,&check_bytes);
        ok=check && strlen(check)==bytes && !memcmp(check,original,bytes);
        free(check);
    }
    free(original);return ok;
}
bool config_save(const struct config *c)
{
    char buf[8192];size_t n=config_serialize(c,buf,sizeof(buf));
    return n && config_backup_compat_fast("moonlight.ini") && storage_write("moonlight.ini",buf,n);
}

bool config_reset_preferences(struct config *c)
{
    struct config next;config_defaults(&next);
    memcpy(next.host,c->host,sizeof(next.host));memcpy(next.host_uuid,c->host_uuid,sizeof(next.host_uuid));
    if(!config_save(&next))return false;
    *c=next;return true;
}

/* All fields are prepared before publication by the menu thread. No live session reads cfg. */
void config_apply_preset(struct config *c, int preset)
{
    static const int modes[CONFIG_PROFILE_COUNT][4]={
        {0,0,0,0},
        {1280,720,60,6000},   /* 1: Smooth (720p60 6 Mbps, compatible VSync On default) */
        {960,540,60,5000},    /* 2: Performance (540p60 -> 720p Catmull-Rom, 5 Mbps) */
        {1280,720,60,12000},  /* 3: High Quality (Experimental) (720p60 12 Mbps) */
        {1280,720,30,6000},   /* 4: Standard (720p30 6 Mbps, max headroom) */
        {1920,1080,30,10000}, /* 5: 1080p30 (Experimental) (1080p30 10 Mbps) */
        {854,480,60,4000},    /* 6: Wireless Stable (480p60 4 Mbps, 768 B RTP, VSync Off, no periodic IDR, full deblocking) */
        {640,480,60,9000},{640,480,60,10000},{640,480,30,8000},{640,480,60,12000}, /* 7..10: hidden legacy CRT */
        {640,480,60,3000},    /* 11: CRT */
        {640,240,60,3000},    /* 12: CRT Retro (240p) */
        {1280,720,60,6000},   /* 13: Low Latency */
        {1920,1080,60,30000}, /* 14: MPEG-2 1080p60 */
        {1920,1080,60,30000}  /* 15: H.264 Lean 1080p60 */
    };
    if(preset<0 || preset>=CONFIG_PROFILE_COUNT)return;
    if(!preset){config_customize_stream(c);return;}
    struct config next=*c;
    next.stream_profile=preset;next.user_profile[0]=0;
    next.width=modes[preset][0];next.height=modes[preset][1];
    next.fps=modes[preset][2];next.bitrate_kbps=modes[preset][3];
    next.crt_scaling=CRT_SCALE_AUTO;next.crt_aspect=CRT_ASPECT_4_3;
    next.crt_integer_scale=0;next.crt_size_x=100;next.crt_size_y=100;next.crt_overscan=0;
    next.crt_pos_x=0;next.crt_pos_y=0;
    next.frame_pacing_mode=FRAME_PACING_LATEST_WINS;
    next.crt_origin_preset=config_is_crt_factory(preset)?preset:0;
    next.stream_codec=STREAM_CODEC_H264;
    if(preset==CONFIG_PROFILE_MPEG2_1080) {
        next.stream_codec=STREAM_CODEC_MPEG2;
        next.fast_decode=false;next.gpu_post_deblock=0;next.renderer=0;next.vsync=true;
        next.image_quality=0;next.adaptive_quality=0;next.slice_count=0;
        next.refresh_interval_ms=0;next.refresh_smoothing=0;
    } else if(preset==CONFIG_PROFILE_H264_LEAN_1080) {
        next.fast_decode=false;
        next.gpu_post_deblock=0;
        next.renderer=0;
        next.vsync=true;
        next.packet_size=1024;
        next.slice_count=0; /* Auto requests 12 slices at 1080p60. */
        next.decode_workers=4;
        next.image_quality=0;
        next.adaptive_quality=0;
        next.refresh_interval_ms=0;
        next.refresh_smoothing=0;
    } else if(preset==CONFIG_PROFILE_LOW_LATENCY) {
        next.fast_decode=false;next.gpu_post_deblock=0;next.renderer=0;next.vsync=false;next.packet_size=1024;next.slice_count=0;
        next.image_quality=0;next.adaptive_quality=0;next.audio_mode=0;
        next.refresh_interval_ms=0;next.refresh_smoothing=0;next.smoothing_strength=0;
    } else if(preset==CONFIG_PROFILE_WIRELESS) {
        next.fast_decode=false;next.gpu_post_deblock=0;next.renderer=0;next.vsync=false;next.packet_size=768;next.slice_count=0;
        next.image_quality=0;next.adaptive_quality=0;next.audio_mode=0;
        next.refresh_interval_ms=0;next.refresh_smoothing=0;next.smoothing_strength=0;
    } else if(preset>=CONFIG_PROFILE_CRT && preset<=CONFIG_PROFILE_CRT_QUALITY) {
        next.fast_decode=false;next.gpu_post_deblock=0;next.renderer=0;next.vsync=true;next.packet_size=1024;next.slice_count=0;
        next.image_quality=0;next.adaptive_quality=0;
        next.audio_mode=0;next.sops=false;next.crt_clarity=false; /* host changes require explicit consent */
    } else if(preset==CONFIG_PROFILE_CRT_DISPLAY || preset==CONFIG_PROFILE_CRT_RETRO_240P) {
        next.fast_decode=false;next.gpu_post_deblock=0;next.renderer=0;
        next.vsync=(preset==CONFIG_PROFILE_CRT_RETRO_240P);
        next.packet_size=1024;next.slice_count=0;
        next.image_quality=0;next.adaptive_quality=0;
        next.audio_mode=0;next.sops=false;next.crt_clarity=false;
        next.refresh_interval_ms=0;next.refresh_smoothing=0;next.smoothing_strength=0;
        next.crt_scaling=(preset==CONFIG_PROFILE_CRT_RETRO_240P)?CRT_SCALE_POINT:CRT_SCALE_AUTO;
    }
    *c=next;
}
bool config_profile_is_legacy(int preset)
{
    return (preset>=CONFIG_PROFILE_CRT && preset<=CONFIG_PROFILE_CRT_QUALITY) ||
           preset==CONFIG_PROFILE_LOW_LATENCY;
}
bool config_profile_is_visible(int preset)
{
    return preset>0 && preset<CONFIG_PROFILE_COUNT && !config_profile_is_legacy(preset);
}
bool config_profile_is_primary(int preset)
{
    return preset==CONFIG_PROFILE_SMOOTH || preset==CONFIG_PROFILE_PERFORMANCE ||
           preset==CONFIG_PROFILE_STANDARD || preset==CONFIG_PROFILE_WIRELESS ||
           preset==CONFIG_PROFILE_CRT_DISPLAY;
}
int config_visible_factory_profiles(int *out,int capacity)
{
    static const int order[]={
        CONFIG_PROFILE_SMOOTH, CONFIG_PROFILE_PERFORMANCE,
        CONFIG_PROFILE_QUALITY, CONFIG_PROFILE_STANDARD, CONFIG_PROFILE_1080_SMOOTH, CONFIG_PROFILE_H264_LEAN_1080,
        CONFIG_PROFILE_WIRELESS, CONFIG_PROFILE_CRT_DISPLAY, CONFIG_PROFILE_CRT_RETRO_240P,
        CONFIG_PROFILE_MPEG2_1080
    };
    int n=0;
    for(size_t i=0;i<sizeof(order)/sizeof(order[0]);i++)if(config_profile_is_visible(order[i])){
        if(out && n<capacity)out[n]=order[i];
        n++;
    }
    return n;
}
bool config_is_crt_factory(int preset)
{
    return (preset>=CONFIG_PROFILE_CRT && preset<=CONFIG_PROFILE_CRT_QUALITY) ||
           preset==CONFIG_PROFILE_CRT_DISPLAY || preset==CONFIG_PROFILE_CRT_RETRO_240P;
}
bool config_is_crt_retro(const struct config *c)
{
    if(!c)return false;
    if(c->width==2560 && c->height==240)return false;
    return c->stream_profile==CONFIG_PROFILE_CRT_RETRO_240P ||
           c->crt_origin_preset==CONFIG_PROFILE_CRT_RETRO_240P;
}
bool config_crt_profile(const struct config *c)
{
    if(!c)return false;
    return config_is_crt_factory(c->stream_profile) ||
           config_is_crt_factory(c->crt_origin_preset) ||
           c->height==240 || (c->width==640 && c->height==480);
}
void config_crt_reset_settings(struct config *c)
{
    if(!c)return;
    c->crt_scaling=config_is_crt_retro(c)?CRT_SCALE_POINT:CRT_SCALE_AUTO;
    c->crt_clarity=false;
    c->crt_aspect=CRT_ASPECT_FIT;
    c->crt_integer_scale=0;
    c->crt_size_x=100;
    c->crt_size_y=100;
    c->crt_overscan=0;
    c->crt_pos_x=0;
    c->crt_pos_y=0;
    c->ui_safe_area=0;
}
const char *config_crt_scaling_name(int mode)
{
    static const char *names[CRT_SCALE_COUNT]={"Auto","Point / Nearest","Bilinear","Sharp-Bilinear"};
    return names[mode>=0 && mode<CRT_SCALE_COUNT?mode:0];
}
const char *config_crt_aspect_name(int mode)
{
    static const char *names[CRT_ASPECT_COUNT]={
        "Fit to screen","Original","16:9","Stretch","Custom","Pixel-to-pixel (1:1)","Crop to 4:3"
    };
    return names[mode>=0 && mode<CRT_ASPECT_COUNT?mode:0];
}
const char *config_crt_preset_name(int preset)
{
    static const char *names[CRT_PRESET_COUNT]={
        "CRT Custom","CRT Standard 480","CRT Retro 4:3","CRT Integer Sharp","CRT Low Latency"
    };
    return names[preset>=0 && preset<CRT_PRESET_COUNT?preset:0];
}
int config_cycle_crt_scaling(int mode,int direction)
{
    int cur=(mode>=0 && mode<CRT_SCALE_COUNT)?mode:0;
    return (cur+(direction<0?CRT_SCALE_COUNT-1:1))%CRT_SCALE_COUNT;
}
int config_cycle_crt_aspect(int mode,int direction)
{
    static const int order[]={
        CRT_ASPECT_FIT, CRT_ASPECT_PIXEL_1_1, CRT_ASPECT_CROP_4_3,
        CRT_ASPECT_16_9, CRT_ASPECT_STRETCH, CRT_ASPECT_CUSTOM
    };
    const int count=(int)(sizeof(order)/sizeof(order[0]));
    int pos=0;
    for(int i=0;i<count;i++)if(order[i]==mode){pos=i;break;}
    return order[(pos+(direction<0?count-1:1))%count];
}
void config_apply_crt_preset(struct config *c,int preset)
{
    if(!c || preset<=CRT_PRESET_CUSTOM || preset>=CRT_PRESET_COUNT)return;
    c->crt_clarity=false;
    c->crt_aspect=CRT_ASPECT_4_3;
    c->crt_size_x=100;
    c->crt_size_y=100;
    c->crt_overscan=0;
    c->crt_pos_x=0;
    c->crt_pos_y=0;
    if(preset==CRT_PRESET_STANDARD_480){
        c->crt_scaling=CRT_SCALE_AUTO;c->crt_integer_scale=0;c->vsync=false;
    } else if(preset==CRT_PRESET_RETRO_4_3){
        c->crt_scaling=CRT_SCALE_SHARP_BILINEAR;c->crt_integer_scale=0;c->vsync=true;
    } else if(preset==CRT_PRESET_INTEGER_SHARP){
        c->crt_scaling=CRT_SCALE_POINT;c->crt_integer_scale=1;c->vsync=true;
    } else if(preset==CRT_PRESET_LOW_LATENCY){
        c->crt_scaling=CRT_SCALE_POINT;c->crt_integer_scale=0;c->vsync=false;
    }
}
int config_match_crt_preset(const struct config *c)
{
    if(!c || c->crt_clarity || c->crt_aspect!=CRT_ASPECT_4_3 ||
       c->crt_size_x!=100 || c->crt_size_y!=100 || c->crt_overscan!=0 ||
       c->crt_pos_x!=0 || c->crt_pos_y!=0)
        return CRT_PRESET_CUSTOM;
    if(c->crt_scaling==CRT_SCALE_AUTO && !c->crt_integer_scale && !c->vsync)
        return CRT_PRESET_STANDARD_480;
    if(c->crt_scaling==CRT_SCALE_SHARP_BILINEAR && !c->crt_integer_scale && c->vsync)
        return CRT_PRESET_RETRO_4_3;
    if(c->crt_scaling==CRT_SCALE_POINT && c->crt_integer_scale && c->vsync)
        return CRT_PRESET_INTEGER_SHARP;
    if(c->crt_scaling==CRT_SCALE_POINT && !c->crt_integer_scale && !c->vsync)
        return CRT_PRESET_LOW_LATENCY;
    return CRT_PRESET_CUSTOM;
}
int config_cycle_crt_preset(int preset,int direction)
{
    int cur=(preset>CRT_PRESET_CUSTOM && preset<CRT_PRESET_COUNT)?preset:0;
    if(cur==0)return direction<0?CRT_PRESET_LOW_LATENCY:CRT_PRESET_STANDARD_480;
    int next=cur+(direction<0?-1:1);
    if(next<1)next=CRT_PRESET_COUNT-1;
    if(next>=CRT_PRESET_COUNT)next=1;
    return next;
}
void config_crt_display_enable(struct config *c)
{
    if(!c->crt_display_backup) {
        c->previous_display_mode=c->display_mode;c->previous_ui_layout=c->ui_layout;c->previous_safe_area=c->ui_safe_area;
        c->crt_display_backup=true;
    }
    c->display_mode=4;c->ui_layout=UI_LAYOUT_4_3;c->ui_safe_area=5;
}
bool config_crt_display_restore(struct config *c)
{
    if(!c->crt_display_backup)return false;
    c->display_mode=c->previous_display_mode;c->ui_layout=c->previous_ui_layout;c->ui_safe_area=c->previous_safe_area;
    c->crt_display_backup=false;return true;
}
int config_video_preset(const struct config *c)
{
    if(c->user_profile[0] || c->stream_profile<=0 || c->stream_profile>=CONFIG_PROFILE_COUNT ||
       c->stream_profile==CONFIG_PROFILE_LOW_LATENCY)return 0;
    struct config test=*c;config_apply_preset(&test,c->stream_profile);
    return c->width==test.width && c->height==test.height && c->fps==test.fps &&
        c->bitrate_kbps==test.bitrate_kbps && c->stream_codec==test.stream_codec?c->stream_profile:0;
}
bool config_crt_display_commit(struct config *c,bool enable)
{
    struct config next=*c;
    if(enable)config_crt_display_enable(&next);else if(!config_crt_display_restore(&next))return false;
    if(!config_save(&next))return false;
    *c=next;return true;
}
const char *config_preset_name(int preset)
{
    static const char *names[]={"Custom","Smooth","Performance","High Quality (Experimental)","Standard","1080p30 (Experimental)","Wireless Stable","TV CRT (4:3)","CRT Smooth","CRT Stable","CRT Quality Experimental","CRT","CRT Retro (240p)","Low Latency","1080p60 MPEG-2 (Experimental)","1080p60 H.264 Lean (Experimental)"};
    return names[preset>=0 && preset<CONFIG_PROFILE_COUNT?preset:0];
}
const char *config_profile_key(int preset)
{
    static const char *names[]={"custom","smooth","performance","maximum_quality","standard","1080_smooth","wireless_stable","tv_crt_4_3","crt_smooth","crt_stable","crt_quality_experimental","crt","crt_retro_240p","low_latency","1080_mpeg2","1080_h264_lean"};
    return names[preset>=0 && preset<CONFIG_PROFILE_COUNT?preset:0];
}

int config_step_bitrate(int bitrate, int direction)
{
    int step;
    if (bitrate < CONFIG_BITRATE_MIN) bitrate = CONFIG_BITRATE_MIN;
    if (bitrate > CONFIG_BITRATE_MAX) bitrate = CONFIG_BITRATE_MAX;
    step = (direction < 0 ? bitrate > 30000 : bitrate >= 30000) ? 5000 : 1000;
    bitrate += direction < 0 ? -step : step;
    if (direction < 0 && step == 5000 && bitrate < 30000) bitrate = 30000;
    return bitrate < CONFIG_BITRATE_MIN ? CONFIG_BITRATE_MIN :
           bitrate > CONFIG_BITRATE_MAX ? CONFIG_BITRATE_MAX : bitrate;
}

bool config_slices_supported(int slices)
{
    return slices == 0 || slices == 8 || slices == 12 || slices == 16;
}
int config_cycle_slices(int slices, int direction)
{
    static const int values[] = { 0, 8, 12, 16 };
    int i;
    for (i = 0; i < 4; i++)
        if (values[i] == slices) return values[(i + (direction < 0 ? 3 : 1)) % 4];
    return 0;
}

static const int refresh_intervals[] = {0,125,250,1000,2000,3000,4000,5000,6000,7000,8000,9000,10000,15000,20000,30000,45000,60000};
bool config_refresh_interval_supported(int milliseconds)
{
    for(size_t i=0;i<sizeof(refresh_intervals)/sizeof(refresh_intervals[0]);i++)
        if(refresh_intervals[i]==milliseconds)return true;
    return false;
}
int config_cycle_refresh_interval(int milliseconds,int direction)
{
    const int count=(int)(sizeof(refresh_intervals)/sizeof(refresh_intervals[0]));
    for(int i=0;i<count;i++)if(refresh_intervals[i]==milliseconds)
        return refresh_intervals[(i+(direction<0?count-1:1))%count];
    return 0;
}

static const int frame_rates[] = { 24, 30, 40, 50, 60 };
bool config_fps_supported(int fps)
{
    int i;
    for (i = 0; i < 5; i++) if (frame_rates[i] == fps) return true;
    return false;
}
int config_cycle_fps(int fps, int direction)
{
    int i;
    for (i = 0; i < 5; i++)
        if (frame_rates[i] == fps)
            return frame_rates[(i + (direction < 0 ? -1 : 1) + 5) % 5];
    return CONFIG_FPS_DEFAULT;
}

int config_test_bitrate(const struct config *c,int direction)
{
    static const int sd[]={4000,6000,8000,10000};
    static const int hd[]={10000,15000,18000,25000};
    static const int fullhd[]={12000,16000,20000,25000};
    const int *rates=(c->width==640 && (c->height==480 || c->height==240))?sd:
        c->width>=1920 && c->height>=1080?fullhd:hd;
    int i;
    for(i=0;i<4;i++) if(rates[i]==c->bitrate_kbps) return rates[(i+(direction<0?3:1))%4];
    return rates[direction<0?3:0];
}

int config_overlay_mode(const struct config *c)
{
    if(!c->stats_overlay)return 0;
    return c->overlay_mode>=1 && c->overlay_mode<=3?c->overlay_mode:3;
}


/* Alternating, checksummed snapshots: a failed/short write never destroys the
 * other generation. Each file is bounded to 8 KiB, eight profiles, 63 UTF-8 bytes
 * per name. Unknown versions are read-only; moonlight.ini is never migrated. */
bool config_profile_name_valid(const char *name)
{
    if(!name || !*name)return false;
    size_t n=strlen(name);if(n>=CONFIG_PROFILE_NAME_BYTES || name[0]==' ' || name[n-1]==' ')return false;
    const unsigned char *p=(const unsigned char*)name;
    while(*p) {
        unsigned c=*p++;if(c<32 || c==127)return false;
        if(c<128)continue;
        int extra;unsigned cp;
        if(c>=0xC2 && c<=0xDF){extra=1;cp=c&31;}
        else if(c>=0xE0 && c<=0xEF){extra=2;cp=c&15;}
        else if(c>=0xF0 && c<=0xF4){extra=3;cp=c&7;}else return false;
        for(int i=0;i<extra;i++){if((*p&0xC0)!=0x80)return false;cp=(cp<<6)|(*p++&63);}
        if((extra==2 && cp<0x800)||(extra==3 && cp<0x10000)||cp>0x10FFFF || (cp>=0xD800 && cp<=0xDFFF) || cp==0x85 || cp==0x2028 || cp==0x2029)return false;
    }
    return true;
}
static bool profile_options_valid(const struct stream_options *o)
{
    return crt_stream_resolution_supported(o->width, o->height) &&
        config_fps_supported(o->fps) && o->bitrate_kbps>=CONFIG_BITRATE_MIN && o->bitrate_kbps<=CONFIG_BITRATE_MAX &&
        o->packet_size>=512 && o->packet_size<=1400 && config_slices_supported(o->slice_count) &&
        o->stream_codec>=0 && o->stream_codec<STREAM_CODEC_COUNT && o->fast_decode>=0 && o->fast_decode<=FAST_DECODE_COMPAT_VALUE && o->renderer>=0 && o->renderer<=2 &&
        o->vsync>=0 && o->vsync<=1 && o->sops>=0 && o->sops<=1 && o->local_audio>=0 && o->local_audio<=1 &&
        o->image_quality>=0 && o->image_quality<=2 && o->adaptive_quality>=0 && o->adaptive_quality<=1 &&
        o->thread_layout>=0 && o->thread_layout<=1 && (o->decode_workers==3 || o->decode_workers==4) && o->audio_mode>=0 && o->audio_mode<=1 && config_refresh_interval_supported(o->refresh_interval_ms) && o->crt_clarity>=0 && o->crt_clarity<=1 && o->new_options_owned>=0 && o->new_options_owned<=1 &&
        o->refresh_smoothing>=0 && o->refresh_smoothing<=1 && o->smoothing_strength>=0 && o->smoothing_strength<=1 &&
        o->smoothing_options_owned>=0 && o->smoothing_options_owned<=1 &&
        o->crt_scaling>=0 && o->crt_scaling<CRT_SCALE_COUNT && o->crt_aspect>=0 && o->crt_aspect<CRT_ASPECT_COUNT &&
        o->crt_pos_x>=-20 && o->crt_pos_x<=20 && o->crt_pos_y>=-20 && o->crt_pos_y<=20 &&
        o->crt_options_owned>=0 && o->crt_options_owned<=1 &&
        o->gpu_post_deblock>=0 && o->gpu_post_deblock<=1 &&
        o->post_deblock_options_owned>=0 && o->post_deblock_options_owned<=1 &&
        (!o->crt_v2_options_owned || (o->crt_integer_scale>=0 && o->crt_integer_scale<=1 &&
         o->crt_size_x>=80 && o->crt_size_x<=110 && o->crt_size_y>=80 && o->crt_size_y<=110 &&
         o->crt_overscan>=0 && o->crt_overscan<=10 && o->frame_pacing_mode>=0 && o->frame_pacing_mode<FRAME_PACING_COUNT)) &&
        o->crt_v2_options_owned>=0 && o->crt_v2_options_owned<=1;
}
void config_profile_capture(struct stream_options *o,const struct config *c)
{
    o->width=c->width;o->height=c->height;o->fps=c->fps;o->bitrate_kbps=c->bitrate_kbps;
    o->packet_size=c->packet_size;o->slice_count=c->slice_count;
    o->fast_decode=c->fast_decode;o->renderer=c->renderer;o->vsync=c->vsync;o->stream_codec=c->stream_codec;
    o->sops=c->sops;o->local_audio=c->local_audio;o->image_quality=c->image_quality;
    o->adaptive_quality=c->adaptive_quality;o->thread_layout=c->thread_layout;o->decode_workers=c->decode_workers;o->audio_mode=c->audio_mode;
    o->refresh_interval_ms=c->refresh_interval_ms;o->crt_clarity=c->crt_clarity;o->new_options_owned=1;
    o->refresh_smoothing=c->refresh_smoothing;o->smoothing_strength=c->smoothing_strength;o->smoothing_options_owned=1;
    o->crt_scaling=c->crt_scaling;o->crt_aspect=c->crt_aspect;o->crt_pos_x=c->crt_pos_x;o->crt_pos_y=c->crt_pos_y;o->crt_options_owned=1;
    o->gpu_post_deblock=c->gpu_post_deblock?1:0;o->post_deblock_options_owned=1;
    o->crt_integer_scale=c->crt_integer_scale?1:0;
    o->crt_size_x=c->crt_size_x>=80 && c->crt_size_x<=110?c->crt_size_x:100;
    o->crt_size_y=c->crt_size_y>=80 && c->crt_size_y<=110?c->crt_size_y:100;
    o->crt_overscan=c->crt_overscan>=0 && c->crt_overscan<=10?c->crt_overscan:0;
    o->frame_pacing_mode=c->frame_pacing_mode>=0 && c->frame_pacing_mode<FRAME_PACING_COUNT?c->frame_pacing_mode:0;
    o->crt_v2_options_owned=1;
}
void config_customize_stream(struct config *c)
{
    struct stream_options effective;
    config_profile_capture(&effective,c);
    c->fast_decode=effective.fast_decode;
    c->image_quality=effective.image_quality;
    c->stream_profile=0;c->user_profile[0]=0;
}
static unsigned profiles_checksum(const char *p,size_t n)
{
    unsigned h=2166136261u;for(size_t i=0;i<n;i++)h=(h^(unsigned char)p[i])*16777619u;return h;
}
static bool profiles_valid(const struct user_profiles *p)
{
    if(p->count<0 || p->count>CONFIG_USER_PROFILE_MAX)return false;
    for(int i=0;i<p->count;i++) {
        if(!memchr(p->items[i].name,0,CONFIG_PROFILE_NAME_BYTES) || !config_profile_name_valid(p->items[i].name) || !profile_options_valid(&p->items[i].options))return false;
        for(int j=0;j<i;j++)if(!strcmp(p->items[i].name,p->items[j].name))return false;
    }return true;
}
size_t config_profiles_serialize(const struct user_profiles *p,char *text,size_t cap)
{
    if(!profiles_valid(p))return 0;
    bool codec_field=false;
    for(int i=0;i<p->count;i++)if(p->items[i].options.stream_codec!=STREAM_CODEC_H264)codec_field=true;
    int n=snprintf(text,cap,"XENON_PROFILES %d %u %d\n",codec_field?9:8,p->generation,p->count);
    if(n<0 || (size_t)n>=cap)return 0;size_t used=(size_t)n;
    for(int i=0;i<p->count;i++) {
        const struct user_stream_profile *r=p->items+i;const struct stream_options *o=&r->options;
        n=snprintf(text+used,cap-used,"%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d",r->name,
            o->width,o->height,o->fps,o->bitrate_kbps,o->packet_size,o->slice_count,o->fast_decode,o->renderer,o->vsync,o->sops,o->local_audio,o->image_quality,o->adaptive_quality,o->thread_layout,o->decode_workers,o->audio_mode,o->refresh_interval_ms,o->crt_clarity,o->new_options_owned,o->refresh_smoothing,o->smoothing_strength,o->smoothing_options_owned,o->crt_scaling,o->crt_aspect,o->crt_pos_x+20,o->crt_pos_y+20,o->crt_options_owned,o->gpu_post_deblock,o->post_deblock_options_owned,o->crt_integer_scale,o->crt_size_x,o->crt_size_y,o->crt_overscan,o->frame_pacing_mode,o->crt_v2_options_owned);
        if(n<0 || (size_t)n>=cap-used)return 0;used+=(size_t)n;
        n=codec_field?snprintf(text+used,cap-used,"\t%d\n",o->stream_codec):snprintf(text+used,cap-used,"\n");
        if(n<0 || (size_t)n>=cap-used)return 0;used+=(size_t)n;
    }
    n=snprintf(text+used,cap-used,"CHECKSUM %08x\n",profiles_checksum(text,used));
    return n>0 && (size_t)n<cap-used?used+(size_t)n:0;
}
/* Strict decimal parsing avoids scanf integer overflow on damaged files. */
static bool profiles_number(const char **cursor,unsigned limit,char delimiter,unsigned *out)
{
    const char *p=*cursor;unsigned n=0;if(*p<'0' || *p>'9')return false;
    while(*p>='0' && *p<='9') {unsigned digit=(unsigned)(*p++-'0');if(n>limit/10 || (n==limit/10 && digit>limit%10))return false;n=n*10+digit;}
    if(*p!=delimiter)return false;*cursor=p+1;*out=n;return true;
}
static bool profiles_version_supported(const char *text)
{
    return !strncmp(text,"XENON_PROFILES ",15) && text[15]>='1' && text[15]<='9' && text[16]==' ';
}
static bool profiles_decode(struct user_profiles *out,const char *text,size_t bytes)
{
    if(!text || !bytes || bytes>=CONFIG_PROFILES_BYTES || memchr(text,0,bytes) || !profiles_version_supported(text))return false;
    int fields_count=text[15]>='9'?36:text[15]>='8'?35:text[15]>='7'?29:text[15]>='6'?27:text[15]>='4'?22:text[15]=='3'?19:text[15]=='2'?16:15;
    struct user_profiles p;memset(&p,0,sizeof(p));const char *line=text+17;unsigned count;
    if(!profiles_number(&line,0xffffffffu,' ',&p.generation) || !profiles_number(&line,CONFIG_USER_PROFILE_MAX,'\n',&count))return false;
    p.count=(int)count;
    for(int i=0;i<p.count;i++) {
        const char *tab=strchr(line,'\t');if(!tab || tab==line || tab-line>=CONFIG_PROFILE_NAME_BYTES)return false;
        struct user_stream_profile *r=p.items+i;memcpy(r->name,line,tab-line);r->name[tab-line]=0;line=tab+1;
        struct stream_options *o=&r->options;
        int *fields[]={&o->width,&o->height,&o->fps,&o->bitrate_kbps,&o->packet_size,&o->slice_count,&o->fast_decode,&o->renderer,&o->vsync,&o->sops,&o->local_audio,&o->image_quality,&o->adaptive_quality,&o->thread_layout,&o->decode_workers,&o->audio_mode,&o->refresh_interval_ms,&o->crt_clarity,&o->new_options_owned,&o->refresh_smoothing,&o->smoothing_strength,&o->smoothing_options_owned,&o->crt_scaling,&o->crt_aspect,&o->crt_pos_x,&o->crt_pos_y,&o->crt_options_owned,&o->gpu_post_deblock,&o->post_deblock_options_owned,&o->crt_integer_scale,&o->crt_size_x,&o->crt_size_y,&o->crt_overscan,&o->frame_pacing_mode,&o->crt_v2_options_owned,&o->stream_codec};
        for(int j=0;j<fields_count;j++) {unsigned n;if(!profiles_number(&line,0x7fffffffu,j==fields_count-1?'\n':'\t',&n))return false;*fields[j]=(int)n;}
        if(text[15]>='6'){
            if(o->crt_pos_x<0 || o->crt_pos_x>40 || o->crt_pos_y<0 || o->crt_pos_y>40)return false;
            o->crt_pos_x-=20;o->crt_pos_y-=20;
        }
        if(text[15]<'5' && o->fast_decode>1)return false;
    }
    if(strncmp(line,"CHECKSUM ",9) || (size_t)(line-text)+18!=bytes)return false;
    unsigned checksum=0;
    for(int i=0;i<8;i++) {char c=line[9+i];unsigned digit;
        if(c>='0' && c<='9')digit=c-'0';else if(c>='a' && c<='f')digit=c-'a'+10;else return false;
        checksum=(checksum<<4)|digit;
    }
    if(line[17]!='\n' || checksum!=profiles_checksum(text,line-text) || !profiles_valid(&p))return false;
    for(int i=0;i<p.count;i++)p.items[i].options.fast_decode=fast_decode_validate(p.items[i].options.fast_decode);
    *out=p;return true;
}
bool config_profiles_load(struct user_profiles *p)
{
    const char *names[]={"profiles-a.tsv","profiles-b.tsv"};struct user_profiles candidate,best;
    bool found=false,unknown=false;memset(&best,0,sizeof(best));best.slot=-1;
    for(int i=0;i<2;i++) {
        size_t n=0;errno=0;char *text=storage_read(names[i],&n);
        if(!text && errno!=ENOENT)unknown=true;
        if(text && !strncmp(text,"XENON_PROFILES ",15) && !profiles_version_supported(text))unknown=true;
        if(profiles_decode(&candidate,text,n) && (!found || candidate.generation>best.generation)) {best=candidate;best.slot=i;found=true;}
        free(text);
    }
    if(found){best.read_only=unknown;*p=best;}else if(unknown)p->read_only=true;
    return found && !unknown;
}
bool config_profiles_save(struct user_profiles *current,const struct user_profiles *next)
{
    if(current->read_only || current->generation==0xffffffffu)return false;
    struct user_profiles copy=*next;copy.generation=current->generation+1;copy.slot=current->slot==0?1:0;copy.read_only=false;
    char text[CONFIG_PROFILES_BYTES];size_t n=config_profiles_serialize(&copy,text,sizeof(text));if(!n)return false;
    const char *name=copy.slot?"profiles-b.tsv":"profiles-a.tsv";
    if(!config_backup_compat_fast("profiles-a.tsv") || !config_backup_compat_fast("profiles-b.tsv"))return false;
    if(!storage_write(name,text,n))return false;
    size_t read_n=0;char *check=storage_read(name,&read_n);
    bool ok=check && read_n==n && !memcmp(check,text,n);free(check);
    if(ok)*current=copy;return ok;
}
bool config_profiles_create(struct user_profiles *p,const struct config *c,const char *name)
{
    if(!config_profile_name_valid(name) || p->count<0 || p->count>=CONFIG_USER_PROFILE_MAX)return false;
    struct user_profiles next=*p;struct user_stream_profile *r=next.items+next.count++;
    strcpy(r->name,name);config_profile_capture(&r->options,c);return config_profiles_save(p,&next);
}
bool config_profiles_rename(struct user_profiles *p,int index,const char *name)
{
    if(index<0 || index>=p->count || p->count>CONFIG_USER_PROFILE_MAX || !config_profile_name_valid(name))return false;
    struct user_profiles next=*p;strcpy(next.items[index].name,name);return config_profiles_save(p,&next);
}
bool config_profiles_delete(struct user_profiles *p,int index)
{
    if(index<0 || index>=p->count || p->count>CONFIG_USER_PROFILE_MAX)return false;struct user_profiles next=*p;
    memmove(next.items+index,next.items+index+1,(next.count-index-1)*sizeof(next.items[0]));next.count--;
    return config_profiles_save(p,&next);
}
static bool profile_entry_valid(const struct user_profiles *p,int index)
{
    return p && p->count>=0 && p->count<=CONFIG_USER_PROFILE_MAX && index>=0 && index<p->count &&
        memchr(p->items[index].name,0,CONFIG_PROFILE_NAME_BYTES) &&
        config_profile_name_valid(p->items[index].name) && profile_options_valid(&p->items[index].options);
}
bool config_profiles_apply(const struct user_profiles *p,int index,struct config *c)
{
    if(!profile_entry_valid(p,index))return false;
    const struct stream_options *o=&p->items[index].options;
    c->width=o->width;c->height=o->height;c->fps=o->fps;c->bitrate_kbps=o->bitrate_kbps;
    c->packet_size=o->packet_size;c->slice_count=o->slice_count;c->fast_decode=o->fast_decode;
    c->stream_codec=o->stream_codec;
    c->renderer=o->renderer;c->vsync=o->vsync!=0;c->sops=o->sops!=0;c->local_audio=o->local_audio!=0;
    c->image_quality=o->image_quality;c->adaptive_quality=o->adaptive_quality;
    c->thread_layout=o->thread_layout;c->decode_workers=o->decode_workers;c->audio_mode=o->audio_mode;if(o->new_options_owned){c->refresh_interval_ms=o->refresh_interval_ms;c->crt_clarity=o->crt_clarity!=0;}if(o->smoothing_options_owned){c->refresh_smoothing=o->refresh_smoothing;c->smoothing_strength=o->smoothing_strength;}
    if(o->crt_options_owned){c->crt_scaling=o->crt_scaling;c->crt_aspect=o->crt_aspect;c->crt_pos_x=o->crt_pos_x;c->crt_pos_y=o->crt_pos_y;}
    if(o->post_deblock_options_owned)c->gpu_post_deblock=o->gpu_post_deblock!=0;
    if(o->crt_v2_options_owned){c->crt_integer_scale=o->crt_integer_scale!=0;c->crt_size_x=o->crt_size_x;c->crt_size_y=o->crt_size_y;c->crt_overscan=o->crt_overscan;c->frame_pacing_mode=o->frame_pacing_mode;}
    c->crt_origin_preset=0;
    c->stream_profile=0;strcpy(c->user_profile,p->items[index].name);return true;
}

static bool profile_options_match(const struct stream_options *effective,const struct stream_options *saved)
{
    struct stream_options known=*saved;
    if(!known.new_options_owned){known.refresh_interval_ms=effective->refresh_interval_ms;known.crt_clarity=effective->crt_clarity;known.new_options_owned=1;}
    if(!known.smoothing_options_owned){known.refresh_smoothing=effective->refresh_smoothing;known.smoothing_strength=effective->smoothing_strength;known.smoothing_options_owned=1;}
    if(!known.crt_options_owned){known.crt_scaling=effective->crt_scaling;known.crt_aspect=effective->crt_aspect;known.crt_pos_x=effective->crt_pos_x;known.crt_pos_y=effective->crt_pos_y;known.crt_options_owned=1;}
    if(!known.post_deblock_options_owned){known.gpu_post_deblock=effective->gpu_post_deblock;known.post_deblock_options_owned=1;}
    if(!known.crt_v2_options_owned){known.crt_integer_scale=effective->crt_integer_scale;known.crt_size_x=effective->crt_size_x;known.crt_size_y=effective->crt_size_y;known.crt_overscan=effective->crt_overscan;known.frame_pacing_mode=effective->frame_pacing_mode;known.crt_v2_options_owned=1;}
    return !memcmp(effective,&known,sizeof(known));
}
int config_profiles_selected(const struct user_profiles *p,const struct config *c)
{
    if(!p || p->count<0 || p->count>CONFIG_USER_PROFILE_MAX)return -1;
    struct stream_options effective;config_profile_capture(&effective,c);
    for(int i=0;i<p->count;i++)if(profile_entry_valid(p,i) && !strcmp(c->user_profile,p->items[i].name) &&
        profile_options_match(&effective,&p->items[i].options))return i;
    for(int i=0;i<p->count;i++)if(profile_entry_valid(p,i) &&
        profile_options_match(&effective,&p->items[i].options))return i;
    return -1;
}

int config_match_factory(const struct config *c)
{
    struct stream_options active;config_profile_capture(&active,c);
    for(int i=1;i<CONFIG_PROFILE_COUNT;i++) {
        if(i==CONFIG_PROFILE_LOW_LATENCY)continue;
        struct config factory;struct stream_options known;config_defaults(&factory);
        config_apply_preset(&factory,i);config_profile_capture(&known,&factory);
        if(i!=CONFIG_PROFILE_WIRELESS)known.refresh_interval_ms=active.refresh_interval_ms;
        if(!memcmp(&active,&known,sizeof(active)))return i;
    }
    return 0;
}
void config_select_factory(struct config *c,int preset)
{
    if(preset<=0 || preset>=CONFIG_PROFILE_COUNT)return;
    struct config factory;config_defaults(&factory);config_apply_preset(&factory,preset);
    struct user_profiles p;memset(&p,0,sizeof(p));p.count=1;strcpy(p.items[0].name,"Factory");
    config_profile_capture(&p.items[0].options,&factory);
    int refresh=c->refresh_interval_ms;
    config_profiles_apply(&p,0,c);
    if(config_profile_is_legacy(preset))
        c->refresh_interval_ms=refresh;
    else
        c->refresh_interval_ms=0;
    c->crt_origin_preset=config_is_crt_factory(preset)?preset:0;
    c->user_profile[0]=0;c->stream_profile=preset;
}

bool config_cycle_profile(const struct user_profiles *p,struct config *c,int direction)
{
    int choices[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX],count=0;
    int visible=config_visible_factory_profiles(choices,CONFIG_PROFILE_COUNT);
    for(int i=0;i<visible;i++)if(config_profile_is_primary(choices[i]))choices[count++]=choices[i];
    if(p && !p->read_only && p->count>=0 && p->count<=CONFIG_USER_PROFILE_MAX)
        for(int i=0;i<p->count;i++)if(profile_entry_valid(p,i))choices[count++]=CONFIG_PROFILE_COUNT+i;
    int factory=config_match_factory(c);
    int personal=(c->user_profile[0] || !factory || c->stream_profile!=factory)?config_profiles_selected(p,c):-1;
    int current=personal>=0?CONFIG_PROFILE_COUNT+personal:factory,position=direction<0?0:count-1;
    for(int i=0;i<count;i++)if(choices[i]==current){position=i;break;}
    int choice=choices[(position+(direction<0?count-1:1))%count];
    if(choice<CONFIG_PROFILE_COUNT){config_select_factory(c,choice);return true;}
    return config_profiles_apply(p,choice-CONFIG_PROFILE_COUNT,c);
}
