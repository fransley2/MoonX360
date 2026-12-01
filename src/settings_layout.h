#pragma once
#include <stdbool.h>
#include "ui/navigation.h"

enum { SET_RES, SET_FPS, SET_BITRATE, SET_FAST, SET_RENDERER, SET_VSYNC, SET_SOPS, SET_AUDIO, SET_BENCH,
       SET_PRESET, SET_EXIT, SET_DEADZONE, SET_REPORT, SET_PACKET, SET_OVERLAY,
       SET_LOG_CAPTURE, SET_LOG_VIEW, SET_SLICES, SET_TEST_BITRATE, SET_IMAGE_QUALITY, SET_HISTORY, SET_HISTORY_VIEW, SET_ADVISOR, SET_MDNS, SET_MEMORY, SET_RECOVERY_INFO, SET_NETWORK_INFO, SET_ADAPTIVE, SET_DISPLAY_INFO, SET_DISPLAY_MODE, SET_UI_LAYOUT, SET_LANGUAGE, SET_CPU_LAYOUT, SET_WORKERS, SET_RESTART, SET_SHUTDOWN, SET_USER_PROFILES, SET_AUDIO_MODE, SET_REMOTE_INPUT, SET_SAVE_PROFILE, SET_LAUNCH_COVER, SET_LATENCY_INFO, SET_REFRESH_INTERVAL, SET_UI_SAFE_AREA, SET_CRT_CLARITY, SET_CRT_SETUP, SET_CRT_RESTORE, SET_REFRESH_SMOOTHING, SET_SMOOTHING_STRENGTH, SET_DECODER_BACKEND, SET_CRT_SCALING, SET_CRT_ASPECT, SET_CRT_SCREEN_ADJ, SET_CRT_OUTPUT_STATUS, SET_CRT_RESET, SET_GPU_POST_DEBLOCK, SET_PC_GUIDE, SET_CRT_PRESET, SET_CRT_INTEGER_SCALE, SET_FRAME_PACING, SET_VIDEO_CODEC, SET_SHARED_VIDEO, SET_CPU_OPT, SET_COUNT };
/* Category IDs are internal context; Home/Library/Stream/Settings own navigation. */
enum { SETTINGS_PCS, SETTINGS_CONTROLS, SETTINGS_APPEARANCE, SETTINGS_HISTORY,
       SETTINGS_SYSTEM, SETTINGS_DIAGNOSTICS, SETTINGS_STREAM, SETTINGS_VIDEO, SETTINGS_AUDIO, SETTINGS_ABOUT, SETTINGS_GENERAL, SETTINGS_GROUP_COUNT };
enum { MENU_STREAM, MENU_SETTINGS, MENU_PCS, MENU_CONTROLS, MENU_APPEARANCE_SCREEN,
       MENU_HISTORY, MENU_SYSTEM, MENU_ADVANCED, MENU_STREAM_ADJUST, MENU_AUDIO,
       MENU_HOSTS, MENU_APPEARANCE, MENU_STREAM_UI, MENU_DISPLAY, MENU_POWER,
       MENU_DECODER, MENU_NETWORK, MENU_TECHNICAL, MENU_LOGGING,
       MENU_RESTART_APP, MENU_RESET_APP, MENU_HOST_DETAILS, MENU_CONNECTION_TEST, MENU_ABOUT_INFO, MENU_AURORA, MENU_ARTWORK_CACHE, MENU_VIDEO_REFRESH, MENU_DECODER_BACKEND, MENU_CRT_PICTURE, MENU_CONTROLLER_SHORTCUTS, MENU_FILE_EXPLORER, MENU_GENERAL, MENU_APP_UPDATES, MENU_COUNT };
struct settings_page_spec { int parent, category; const char *title, *help; };
static const char *settings_categories[]={
    "Network", "Controller", "Interface", "Advanced", "About", "Advanced",
    "Stream", "Video", "Audio", "About", "General"
};
static const struct settings_page_spec settings_pages[MENU_COUNT]={
    {-1,SETTINGS_STREAM,"Stream","Prepare the next session: profile, video and audio."},
    {-1,-1,"Settings","Choose an app settings category."},
    {MENU_SETTINGS,SETTINGS_PCS,"Network","Saved PCs, host actions and automatic discovery."},
    {MENU_SETTINGS,SETTINGS_CONTROLS,"Controller","Calibration, disconnect shortcut and Desktop Mode."},
    {MENU_SETTINGS,SETTINGS_APPEARANCE,"Interface","Appearance, streaming interface, app display and interface language."},
    {MENU_ADVANCED,SETTINGS_HISTORY,"History and performance","Recent sessions, recording, performance analysis and on-screen statistics."},
    {MENU_SETTINGS,SETTINGS_SYSTEM,"About","Restart the app, reset preferences or manage Xbox power."},
    {MENU_SETTINGS,SETTINGS_DIAGNOSTICS,"Advanced","Session history, performance, technical diagnostics and Aurora Integration."},
    {MENU_STREAM,SETTINGS_VIDEO,"Video","Video resolution, frame rate, bitrate, adaptation, V-Sync and image quality. Applies next connection."},
    {MENU_STREAM,SETTINGS_AUDIO,"Audio","Requested Xbox audio output and simultaneous playback on the PC."},
    {MENU_PCS,SETTINGS_PCS,"Saved and discovered PCs","Choose a saved/discovered PC, add an IP or open host actions."},
    {MENU_APPEARANCE_SCREEN,SETTINGS_APPEARANCE,"Customize Home","Background, accent color, focus motion and menu sounds."},
    {MENU_APPEARANCE_SCREEN,SETTINGS_APPEARANCE,"Streaming interface","Desktop indicator and quick menu style. Applies next session."},
    {MENU_APPEARANCE_SCREEN,SETTINGS_APPEARANCE,"App display","Interface resolution, layout and safe area. The detected Xbox video output is shown separately."},
    {MENU_SYSTEM,SETTINGS_SYSTEM,"Console power","Restart or shut down the Xbox after confirmation."},
    {MENU_STREAM_ADJUST,SETTINGS_VIDEO,"Decoding","Video codec, shared video frames and decoder settings for the next stream."},
    {MENU_STREAM_ADJUST,SETTINGS_VIDEO,"Stream compatibility","RTP packet size, PC game optimization and bitrate comparisons."},
    {MENU_ADVANCED,SETTINGS_DIAGNOSTICS,"Technical diagnostics","Network metrics, logs, decoder test, UI resources and recovery information."},
    {MENU_TECHNICAL,SETTINGS_DIAGNOSTICS,"Logs and report","Diagnostic capture, log viewer and post-session report."},
    {MENU_SYSTEM,SETTINGS_SYSTEM,"Restart app","Save preferences and reopen this app. Does not restart the Xbox."},
    {MENU_SYSTEM,SETTINGS_SYSTEM,"Reset app settings","Reset preferences; keep saved PCs, pairing and named profiles."},
    {MENU_PCS,SETTINGS_PCS,"Host details","Name, software, endpoint, pairing and advertised capabilities."},
    {MENU_PCS,SETTINGS_PCS,"Connection diagnostics","Check your console network, PC, pairing and controller."},
    {MENU_SYSTEM,SETTINGS_ABOUT,"Credits and licenses","MoonX360, upstream credits and bundled open-source components."},
    {MENU_ADVANCED,SETTINGS_DIAGNOSTICS,"Aurora Integration","Create and manage direct game shortcuts for Aurora."},
    {MENU_ADVANCED,SETTINGS_DIAGNOSTICS,"Artwork Cache","Persistent Sunshine artwork, refresh and disk usage."},
    {MENU_STREAM_ADJUST,SETTINGS_VIDEO,"Video Refresh & Recovery","Optional periodic full-picture requests. Automatic error recovery stays enabled."},
    {MENU_ADVANCED,SETTINGS_DIAGNOSTICS,"Decoder","Choose the decoder before connecting. System GPU is unavailable in this build; Auto uses FFmpeg."},
    {MENU_STREAM_ADJUST,SETTINGS_VIDEO,"CRT Picture","Scaling filter, clarity, aspect ratio, screen adjustment and output status for CRT displays."},
    {MENU_CONTROLS,SETTINGS_CONTROLS,"Shortcuts","Controller shortcuts for session disconnect and PC Guide emulation."},
    {MENU_ADVANCED,SETTINGS_DIAGNOSTICS,"File Explorer","Browse console storage, preview files and configure File Explorer."},
    {MENU_SETTINGS,SETTINGS_GENERAL,"General","Application updates and general MoonX360 preferences."},
    {MENU_GENERAL,SETTINGS_GENERAL,"App Updates","Check for signed MoonX360 updates, choose release channel or restore the previous version."}
};
/* SET_USER_PROFILES is retired. IDs/formats remain compatible. */
struct settings_menu_entry { int page, setting, child; };
static const struct settings_menu_entry settings_entries[]={
    {MENU_STREAM,SET_PRESET,-1}, {MENU_STREAM,-1,MENU_STREAM_ADJUST},
    {MENU_STREAM,-1,MENU_AUDIO},
    {MENU_SETTINGS,-1,MENU_PCS}, {MENU_SETTINGS,-1,MENU_CONTROLS},
    {MENU_SETTINGS,-1,MENU_APPEARANCE_SCREEN}, {MENU_ADVANCED,-1,MENU_HISTORY},
    {MENU_SETTINGS,-1,MENU_ADVANCED}, {MENU_SETTINGS,-1,MENU_SYSTEM}, {MENU_SETTINGS,-1,MENU_GENERAL},
    {MENU_GENERAL,-1,MENU_APP_UPDATES},
    {MENU_STREAM_ADJUST,SET_RES,-1}, {MENU_STREAM_ADJUST,SET_FPS,-1},
    {MENU_STREAM_ADJUST,SET_BITRATE,-1}, {MENU_STREAM_ADJUST,SET_ADAPTIVE,-1},
    {MENU_STREAM_ADJUST,SET_VSYNC,-1}, {MENU_STREAM_ADJUST,SET_IMAGE_QUALITY,-1},
    {MENU_STREAM_ADJUST,SET_GPU_POST_DEBLOCK,-1},
    {MENU_STREAM_ADJUST,SET_RENDERER,-1}, /* Hidden when backend has no renderer choice. */
    {MENU_STREAM_ADJUST,SET_SAVE_PROFILE,-1}, {MENU_STREAM,SET_LAUNCH_COVER,-1},
    {MENU_AUDIO,SET_AUDIO_MODE,-1}, {MENU_AUDIO,SET_AUDIO,-1},
    {MENU_PCS,-1,MENU_HOST_DETAILS}, {MENU_PCS,-1,MENU_CONNECTION_TEST},
    {MENU_PCS,-1,MENU_HOSTS}, {MENU_PCS,SET_MDNS,-1},
    {MENU_CONTROLS,SET_DEADZONE,-1}, {MENU_CONTROLS,SET_EXIT,-1}, {MENU_CONTROLS,SET_REMOTE_INPUT,-1}, {MENU_CONTROLS,-1,MENU_CONTROLLER_SHORTCUTS},
    {MENU_CONTROLLER_SHORTCUTS,SET_PC_GUIDE,-1},
    {MENU_APPEARANCE_SCREEN,-1,MENU_APPEARANCE}, {MENU_APPEARANCE_SCREEN,-1,MENU_STREAM_UI},
    {MENU_APPEARANCE_SCREEN,-1,MENU_DISPLAY}, {MENU_APPEARANCE_SCREEN,SET_LANGUAGE,-1},
    {MENU_DISPLAY,SET_DISPLAY_MODE,-1}, {MENU_DISPLAY,SET_UI_LAYOUT,-1}, {MENU_DISPLAY,SET_DISPLAY_INFO,-1},
    {MENU_HISTORY,SET_HISTORY_VIEW,-1}, {MENU_HISTORY,SET_HISTORY,-1},
    {MENU_HISTORY,SET_ADVISOR,-1}, {MENU_HISTORY,SET_OVERLAY,-1},
    {MENU_SYSTEM,-1,MENU_ABOUT_INFO}, {MENU_SYSTEM,-1,MENU_RESTART_APP}, {MENU_SYSTEM,-1,MENU_RESET_APP}, {MENU_SYSTEM,-1,MENU_POWER},
    {MENU_POWER,SET_RESTART,-1}, {MENU_POWER,SET_SHUTDOWN,-1},
    {MENU_STREAM_ADJUST,-1,MENU_DECODER}, {MENU_STREAM_ADJUST,-1,MENU_NETWORK}, {MENU_STREAM_ADJUST,-1,MENU_VIDEO_REFRESH}, {MENU_ADVANCED,-1,MENU_TECHNICAL},
    {MENU_ADVANCED,-1,MENU_AURORA}, {MENU_ADVANCED,-1,MENU_ARTWORK_CACHE}, {MENU_ADVANCED,-1,MENU_FILE_EXPLORER},
    {MENU_DECODER,SET_VIDEO_CODEC,-1}, {MENU_DECODER,SET_SHARED_VIDEO,-1},
    {MENU_DECODER,SET_FAST,-1}, {MENU_DECODER,SET_SLICES,-1}, {MENU_DECODER,SET_CPU_LAYOUT,-1}, {MENU_DECODER,SET_WORKERS,-1}, {MENU_DECODER,SET_CPU_OPT,-1},
    {MENU_NETWORK,SET_PACKET,-1}, {MENU_NETWORK,SET_SOPS,-1}, {MENU_NETWORK,SET_TEST_BITRATE,-1},
    {MENU_TECHNICAL,SET_NETWORK_INFO,-1}, {MENU_TECHNICAL,SET_LATENCY_INFO,-1}, {MENU_TECHNICAL,-1,MENU_LOGGING},
    {MENU_TECHNICAL,SET_BENCH,-1}, {MENU_TECHNICAL,SET_MEMORY,-1}, {MENU_TECHNICAL,SET_RECOVERY_INFO,-1}, {MENU_TECHNICAL,SET_FRAME_PACING,-1},
    {MENU_LOGGING,SET_LOG_CAPTURE,-1}, {MENU_LOGGING,SET_LOG_VIEW,-1}, {MENU_LOGGING,SET_REPORT,-1},
    {MENU_VIDEO_REFRESH,SET_REFRESH_INTERVAL,-1}, {MENU_VIDEO_REFRESH,SET_REFRESH_SMOOTHING,-1}, {MENU_VIDEO_REFRESH,SET_SMOOTHING_STRENGTH,-1},
    {MENU_DISPLAY,SET_UI_SAFE_AREA,-1}, {MENU_DISPLAY,SET_CRT_SETUP,-1}, {MENU_DISPLAY,SET_CRT_RESTORE,-1},
    {MENU_STREAM_ADJUST,-1,MENU_CRT_PICTURE},
    {MENU_CRT_PICTURE,SET_CRT_SCALING,-1},
    {MENU_CRT_PICTURE,SET_CRT_CLARITY,-1},
    {MENU_CRT_PICTURE,SET_CRT_ASPECT,-1},
    {MENU_CRT_PICTURE,SET_CRT_SCREEN_ADJ,-1},
    {MENU_CRT_PICTURE,SET_CRT_OUTPUT_STATUS,-1},
    {MENU_CRT_PICTURE,SET_CRT_RESET,-1},
    {MENU_CRT_PICTURE,SET_CRT_INTEGER_SCALE,-1},
    {MENU_CRT_PICTURE,SET_CRT_PRESET,-1},
    {MENU_ADVANCED,-1,MENU_DECODER_BACKEND}, {MENU_DECODER_BACKEND,SET_DECODER_BACKEND,-1}
};
static bool settings_child_hidden_for_platform(int child,bool xbox)
{
    return child==MENU_DECODER_BACKEND || child==MENU_VIDEO_REFRESH ||
           (child==MENU_DECODER && !xbox);
}

#define SETTINGS_ENTRY_COUNT ((int)(sizeof(settings_entries)/sizeof(settings_entries[0])))
static int settings_kind(int id)
{
    switch(id) {
    case SET_PRESET:case SET_LAUNCH_COVER:return UI_OPTION_CYCLE;
    case SET_USER_PROFILES:case SET_HISTORY_VIEW:case SET_ADVISOR:case SET_LOG_VIEW:case SET_MEMORY:case SET_NETWORK_INFO:case SET_LATENCY_INFO:case SET_CRT_SCREEN_ADJ:case SET_CRT_OUTPUT_STATUS:return UI_OPTION_OPEN;
    case SET_CRT_SETUP:case SET_CRT_RESTORE:case SET_CRT_RESET:case SET_SAVE_PROFILE:case SET_BENCH:case SET_RESTART:case SET_SHUTDOWN:return UI_OPTION_ACTION;
    case SET_REMOTE_INPUT:case SET_DEADZONE:return UI_OPTION_OPEN;
    case SET_RECOVERY_INFO:case SET_DISPLAY_INFO:return UI_OPTION_INFO;
    case SET_FAST:case SET_SHARED_VIDEO:case SET_VSYNC:case SET_SOPS:case SET_AUDIO:case SET_REPORT:
    case SET_CRT_CLARITY:case SET_CRT_INTEGER_SCALE:case SET_LOG_CAPTURE:case SET_HISTORY:case SET_MDNS:case SET_GPU_POST_DEBLOCK:case SET_PC_GUIDE:return UI_OPTION_TOGGLE;
    default:return UI_OPTION_CYCLE;
    }
}

static int settings_node(int id)
{
    for(int i=0;i<SETTINGS_ENTRY_COUNT;i++)if(settings_entries[i].setting==id)return settings_entries[i].page;
    return -1;
}
static int settings_group(int id)
{
    int node=settings_node(id);
    return node<0?-1:settings_pages[node].category<0?SETTINGS_STREAM:settings_pages[node].category;
}
