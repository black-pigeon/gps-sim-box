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
#define E200_CLOCK_SOCKET E200_TX_SOCKET ".clock"
#define TX_REQUEST_SIZE 1600
#define TX_MAX_POINTS 16
#define TX_REPLY_SIZE 2048 /* Status plus all 16 waypoint triples at full double precision. */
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
struct tx_scene { unsigned points, seconds, attenuation, clock_mode, clock_dac; bool continuous, auto_track; enum tx_nav nav; struct tx_point point[TX_MAX_POINTS]; };
enum tx_command { TX_INVALID, TX_STATUS, TX_START, TX_STOP, TX_ATTEN, TX_CLOCK };

static inline bool tx_wgs84(double lat, double lon, double height, double out[3])
{
    if (!isfinite(lat) || fabs(lat) > 90 || !isfinite(lon) || fabs(lon) > 180 ||
        !isfinite(height) || height < -500 || height > 100000) return false;
    const double rad = 3.14159265358979323846 / 180.0;
    const double eccentricity_sq = 6.6943799901413165e-3;
    const double slat = sin(lat * rad), clat = cos(lat * rad);
    const double n = 6378137.0 / sqrt(1 - eccentricity_sq * slat * slat);
    out[0] = (n + height) * clat * cos(lon * rad);
    out[1] = (n + height) * clat * sin(lon * rad);
    out[2] = (n * (1 - eccentricity_sq) + height) * slat;
    return true;
}

#ifdef E200_WEB12
struct tx_track_plan {
    double position[TX_MAX_POINTS][3];
    unsigned arrival[TX_MAX_POINTS], points, seconds;
};

static inline bool tx_plan_track(const struct tx_point *points, unsigned count, struct tx_track_plan *plan)
{
    if (count < 2 || count > TX_MAX_POINTS) return false;
    plan->points = 0;
    unsigned arrival = 45;
    for (unsigned i = 0; i < count; ++i) {
        double *position = plan->position[plan->points];
        if (!tx_wgs84(points[i].lat, points[i].lon, points[i].height, position)) return false;
        if (plan->points) {
            const double *previous = plan->position[plan->points - 1];
            const double metres = hypot(hypot(position[0] - previous[0], position[1] - previous[1]),
                                        position[2] - previous[2]);
            if (metres < .01) continue;
            /* Motion validation uses 55 m/s and 15 m/s². Leave margin for
             * the continuous minimum-jerk profile and round whole seconds up. */
            arrival += (unsigned)ceil(fmax(1.0, fmax(1.875 * metres / 50.0, sqrt(6.0 * metres / 12.0))));
        }
        plan->arrival[plan->points++] = arrival;
    }
    plan->seconds = arrival + 5;
    return plan->points >= 2;
}
#endif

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
    if (!strcmp(text, "clock,10mhz")) { s->clock_mode = 1; return TX_CLOCK; }
    if (!strcmp(text, "clock,pps")) { s->clock_mode = 2; return TX_CLOCK; }
    if (!strncmp(text, "clock,manual,", 13) && tx_uint(text + 13, 65535u, &s->clock_dac)) {
        s->clock_mode = 0;
        return TX_CLOCK;
    }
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
    s->auto_track = false;
#ifdef E200_WEB12
    s->auto_track = s->continuous && track && !strcmp(parts[0], "auto");
#endif
    if (!s->auto_track && (track || !s->continuous) &&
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
#ifdef E200_WEB12
    if (s->auto_track) {
        struct tx_track_plan plan;
        if (!tx_plan_track(s->point, s->points, &plan)) return TX_INVALID;
        s->seconds = plan.seconds;
    }
#endif
    return TX_START;
}

static inline struct sockaddr_un tx_address(void)
{
    return (struct sockaddr_un){.sun_family = AF_UNIX, .sun_path = E200_TX_SOCKET};
}
#endif
