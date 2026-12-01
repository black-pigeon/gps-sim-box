#ifndef E200_WEB_TX_COMMON_H
#define E200_WEB_TX_COMMON_H
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>

#ifndef E200_TX_SOCKET
#define E200_TX_SOCKET "/run/e200-gnss-tx/control"
#endif
#define TX_REQUEST_SIZE 1600
#define TX_MAX_POINTS 16
#define TX_REPLY_SIZE 768
#ifdef E200_WEB12
#define E200_TX_ATTEN_MIN 30000u
#define E200_TX_MAX_SECONDS 300u
#define E200_TX_ATTEN_LIMIT 89750u
static inline bool e200_web12_attenuation(unsigned value)
{
    return value >= E200_TX_ATTEN_MIN && value <= E200_TX_ATTEN_LIMIT && value % 250u == 0;
}
#else
#define E200_TX_ATTEN_LIMIT 78000u
#define E200_TX_MAX_SECONDS 120u
#endif


struct tx_point { double lat, lon, height; };
enum tx_nav { TX_NAV_LEGACY, TX_NAV_RECENT, TX_NAV_UPLOADED };
struct tx_scene { unsigned points, seconds, attenuation; bool continuous; enum tx_nav nav; struct tx_point point[TX_MAX_POINTS]; };
enum tx_command { TX_INVALID, TX_STATUS, TX_START, TX_STOP, TX_ATTEN };

static inline int tx_uint(const char *s, unsigned max, unsigned *value)
{
    unsigned v = 0;
    if (!*s) return 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return 0;
        unsigned digit = (unsigned)(*s - '0');
        if (digit > max || v > (max - digit) / 10) return 0;
        v = v * 10 + digit;
    }
    *value = v;
    return 1;
}

static inline int tx_double(const char *s, double min, double max, double *value)
{
    if (!*s || s[strspn(s, "0123456789.eE-+")]) return 0;
    char *end;
    errno = 0;
    double v = strtod(s, &end);
    if (errno || end == s || *end || !isfinite(v) || v < min || v > max) return 0;
    *value = v;
    return 1;
}

static inline enum tx_command tx_parse(char *text, struct tx_scene *s, const char **id)
{
    if (!strcmp(text, "status")) return TX_STATUS;
    if (!strncmp(text, "stop,", 5) && strlen(text + 5) == 16 &&
        strspn(text + 5, "0123456789abcdef") == 16) {
        *id = text + 5;
        return TX_STOP;
    }
#ifdef E200_WEB12
    if (!strncmp(text, "atten,", 6)) {
        char *run = text + 6;
        if (strspn(run, "0123456789abcdef") != 16 || run[16] != ',' ||
            !tx_uint(run + 17, E200_TX_ATTEN_LIMIT, &s->attenuation) ||
            !e200_web12_attenuation(s->attenuation)) return TX_INVALID;
        run[16] = 0;
        *id = run;
        return TX_ATTEN;
    }
#endif
    bool track = !strncmp(text, "track,", 6);
    char *cursor = text;
    s->continuous = false;
#ifdef E200_WEB12
    if (!strncmp(text, "track-cont,", 11) || !strncmp(text, "start-cont,", 11)) {
        s->continuous = true;
        track = text[0] == 't';
        cursor = text + 11;
    }
#endif
    if (!s->continuous && !track && strncmp(text, "start,", 6)) return TX_INVALID;
    if (!s->continuous) cursor = text + 6;
    char *parts[3 + 3 * TX_MAX_POINTS];
    unsigned count = 0;
    while (cursor && count < sizeof(parts) / sizeof(*parts)) {
        parts[count++] = cursor;
        char *comma = strchr(cursor, ',');
        if (comma) *comma = 0;
        cursor = comma ? comma + 1 : NULL;
    }
    s->nav = TX_NAV_LEGACY;
    if (s->continuous && count) {
        if (!strcmp(parts[count-1], "recent")) { s->nav = TX_NAV_RECENT; --count; }
        else if (!strcmp(parts[count-1], "uploaded")) { s->nav = TX_NAV_UPLOADED; --count; }
        else if (!strcmp(parts[count-1], "legacy")) --count;
    }
    if (cursor || (!track && count != (s->continuous ? 4u : 5u)) ||
        (track && (count < 8 || (count - 2) % 3))) return TX_INVALID;
    s->seconds = 0;
    if ((track || !s->continuous) &&
        (!tx_uint(parts[track ? 0 : 3], E200_TX_MAX_SECONDS, &s->seconds) || s->seconds < (track ? 60u : 1u))) return TX_INVALID;
    if (!tx_uint(parts[track ? 1 : count - 1], E200_TX_ATTEN_LIMIT, &s->attenuation) || s->attenuation % 250) return TX_INVALID;
#ifdef E200_WEB12
    if (!e200_web12_attenuation(s->attenuation)) return TX_INVALID;
#endif
    s->points = track ? (count - 2) / 3 : 1;
    if (s->points > TX_MAX_POINTS) return TX_INVALID;
    for (unsigned i = 0; i < s->points; ++i) {
        char **p = parts + (track ? 2 + 3 * i : 0);
        if (!tx_double(p[0], -90, 90, &s->point[i].lat) || !tx_double(p[1], -180, 180, &s->point[i].lon) ||
            !tx_double(p[2], -500, 100000, &s->point[i].height)) return TX_INVALID;
    }
    return TX_START;
}

static inline struct sockaddr_un tx_address(void)
{
    return (struct sockaddr_un){.sun_family = AF_UNIX, .sun_path = E200_TX_SOCKET};
}
#endif
