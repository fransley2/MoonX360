#pragma once

struct AVCodecContext;
struct AVFrame;
struct shared_video_frame;

void shared_video_configure(AVCodecContext *codec);
/* Why a picture is not shown in place (it is copied instead), for the session counters. */
enum { SHARED_FALLBACK_NOT_USER, SHARED_FALLBACK_NOT_PHYSICAL, SHARED_FALLBACK_SIZE, SHARED_FALLBACK_LAYOUT,
       SHARED_FALLBACK_REASONS };
shared_video_frame *shared_video_candidate(const AVFrame *frame,int *why=NULL);
void shared_video_retain(shared_video_frame *frame);
void shared_video_release(shared_video_frame *frame);
void shared_video_writeback(shared_video_frame *frame);
void shared_video_invalidate(D3DDevice *device,shared_video_frame *frame);
D3DTexture *shared_video_texture(shared_video_frame *frame,int plane);
void shared_video_trim(void);
