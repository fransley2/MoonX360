#pragma once

#include <string.h>

enum stream_codec { STREAM_CODEC_H264, STREAM_CODEC_MPEG2, STREAM_CODEC_AUTO, STREAM_CODEC_COUNT };

static inline int stream_codec_parse(const char *key)
{
    if (!strcmp(key,"mpeg2")) return STREAM_CODEC_MPEG2;
    if (!strcmp(key,"auto")) return STREAM_CODEC_AUTO;
    return STREAM_CODEC_H264;
}

static inline const char *stream_codec_key(int codec)
{
    return codec == STREAM_CODEC_MPEG2 ? "mpeg2" : codec == STREAM_CODEC_AUTO ? "auto" : "h264";
}

static inline const char *stream_codec_name(int codec)
{
    return codec == STREAM_CODEC_MPEG2 ? "MPEG-2" : codec == STREAM_CODEC_AUTO ? "Auto" : "H.264";
}
