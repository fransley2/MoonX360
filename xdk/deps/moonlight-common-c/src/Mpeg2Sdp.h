#pragma once

/* Sunshine wire negotiation based on Moonlight360 v0.4.1, GPL-3.0.
 * Check complete RTP declarations. Vibepollo uses the same capability bit
 * and bitStreamFormat value for a different codec. */
#include <stdbool.h>
#include <string.h>

static inline bool hasMpeg2RtpDeclaration(const char *payload)
{
    static const char prefix[] = "a=rtpmap:";
    static const char * const codecs[] = {"MPV/90000", "MPEG2/90000", "MPEG-2/90000"};

    for (const char *line = payload; line && *line;) {
        const char *end = strchr(line, '\n');
        const char *limit = end ? end : line + strlen(line);
        if (limit > line && limit[-1] == '\r')
            limit--;

        if ((size_t)(limit - line) > sizeof(prefix) - 1 &&
            !memcmp(line, prefix, sizeof(prefix) - 1)) {
            const char *p = line + sizeof(prefix) - 1;
            const char *number = p;
            unsigned payloadType = 0;
            while (p < limit && *p >= '0' && *p <= '9' && p - number < 3)
                payloadType = payloadType * 10 + *p++ - '0';
            if (p > number && p < limit && payloadType <= 127 && (*p == ' ' || *p == '\t')) {
                while (p < limit && (*p == ' ' || *p == '\t'))
                    p++;
                while (limit > p && (limit[-1] == ' ' || limit[-1] == '\t'))
                    limit--;
                for (unsigned i = 0; i < sizeof(codecs) / sizeof(codecs[0]); i++) {
                    const char *codec = codecs[i];
                    if ((size_t)(limit - p) != strlen(codec))
                        continue;
                    const char *q = p;
                    for (; q < limit; q++, codec++) {
                        char ch = *q;
                        if (ch >= 'a' && ch <= 'z')
                            ch -= 'a' - 'A';
                        if (ch != *codec)
                            break;
                    }
                    if (q == limit)
                        return true;
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
    return false;
}
