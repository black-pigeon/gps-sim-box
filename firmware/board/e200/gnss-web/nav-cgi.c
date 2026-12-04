#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <sys/file.h>
#include "cgi-json.h"
#include "tx-common.h"
#include "tx-nav.h"
#include "tx-b1i.h"

#ifndef E200_WEB_HOST
#define E200_WEB_HOST "192.168.3.122:8080"
#endif

static const char *env(const char *key)
{
    const char *value = getenv(key);
    return value ? value : "";
}

static int show(gnss_gps_time epoch)
{
    char json[128];
    snprintf(json, sizeof(json), "{\"state\":\"ready\",\"gps_week\":%d,\"gps_tow\":%.0f}", epoch.week, epoch.tow);
    return cgi_json("200 OK", json);
}

static bool b1i_valid(const char *file, bool *auto_time)
{
    gnss_bds_rinex_table table={0};
    if (tx_b1i_read(file, &table, NULL)) return false;
    uint64_t mask=0;
    for (size_t i=0;i<table.count;++i) {
        const gnss_bds_ephemeris *e=table.records+i;
        if (gnss_bds_d1_eligible(e) && e->has_transmission_time) mask|=UINT64_C(1)<<e->prn;
    }
    const bool valid=table.has_global_iono && __builtin_popcountll(mask)>=4;
    *auto_time = tx_b1i_auto_header(&table);
    gnss_bds_rinex_free(&table);
    return valid;
}

static int show_b1i(bool auto_time)
{
    return cgi_json("200 OK", auto_time ? "{\"state\":\"ready\",\"signal\":\"b1i\",\"auto_time\":true}" :
        "{\"state\":\"ready\",\"signal\":\"b1i\",\"auto_time\":false}");
}

static int recommend_b1i(const char *query)
{
    const bool builtin = !strncmp(query, "builtin,", 8);
    if (builtin) query += 8;
    const bool track = !strncmp(query, "track,", 6);
    if (track) query += 6;
    char text[TX_REQUEST_SIZE];
    struct tx_point points[TX_MAX_POINTS];
    struct tx_track_plan route;
    unsigned count = strlen(query) < sizeof(text) ? tx_parse_points(strcpy(text, query), points) : 0;
    if (track ? !tx_plan_track(points, count, &route) : count != 1)
        return cgi_json("400 Bad Request", track ? "{\"state\":\"invalid_track\"}" : "{\"state\":\"invalid_point\"}");
    struct tx_b1i_plan plan;
    if (track) alarm(10);
    const enum tx_b1i_result result = tx_b1i_plan_track(builtin ? "builtin" : "auto", points, count, &plan);
    if (track) alarm(0);
    char json[240];
    if (result != TX_B1I_OK) {
        const char *state = result == TX_B1I_TIME ? "b1i_time" : result == TX_B1I_COVERAGE ? "b1i_coverage" :
            result == TX_B1I_DURATION ? "b1i_duration" : "b1i_nav";
        if (track)
            snprintf(json, sizeof(json), "{\"state\":\"%s\",\"track_duration_s\":%u,\"coverage_s\":%u}",
                state, plan.seconds, plan.coverage_s);
        else snprintf(json, sizeof(json), "{\"state\":\"%s\"}", state);
        return cgi_json("422 Unprocessable Content", json);
    }
    snprintf(json, sizeof(json), "{\"state\":\"ready\",\"bdt_week\":%d,\"bdt_sow\":%.1f,\"channels\":%u,"
        "\"revision\":\"%s\",\"track_duration_s\":%u}",
        plan.scene.start.week, plan.scene.start.sow, plan.scene.count, plan.revision, plan.seconds);
    return cgi_json("200 OK", json);
}

int main(void)
{
    gnss_gps_time epoch;
    bool auto_time = false;
    const char *query = env("QUERY_STRING");
    const bool b1i = !strcmp(query, "b1i");
    const bool recommendation = !strncmp(query, "b1i,", 4);
    const char *dest = b1i ? E200_TX_B1I_FILE : E200_TX_NAV_FILE;
    if (strcmp(env("SCRIPT_NAME"), "/cgi-bin/nav") || *env("PATH_INFO") || (*query && !b1i && !recommendation))
        return cgi_json("404 Not Found", "{\"state\":\"invalid_endpoint\"}");
    if (strcmp(env("HTTP_HOST"), E200_WEB_HOST))
        return cgi_json("403 Forbidden", "{\"state\":\"forbidden\"}");
    if (!strcmp(env("REQUEST_METHOD"), "GET")) {
        if (recommendation) return recommend_b1i(query + 4);
        if (b1i) {
            if (b1i_valid(dest, &auto_time)) return show_b1i(auto_time);
        } else {
            int fd = tx_nav_open_path(dest);
            if (fd >= 0) {
                char path[48];
                snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
                int valid = tx_nav_epoch(path, &epoch);
                close(fd);
                if (valid) return show(epoch);
            }
        }
        return cgi_json("200 OK", "{\"state\":\"empty\"}");
    }
    if (recommendation) return cgi_json("405 Method Not Allowed", "{\"state\":\"invalid_method\"}");
    if (strcmp(env("REQUEST_METHOD"), "POST"))
        return cgi_json("405 Method Not Allowed", "{\"state\":\"invalid_method\"}");
    if (strcmp(env("HTTP_ORIGIN"), "http://" E200_WEB_HOST))
        return cgi_json("403 Forbidden", "{\"state\":\"forbidden\"}");
    if (strcmp(env("CONTENT_TYPE"), "application/vnd.e200.rinex"))
        return cgi_json("415 Unsupported Media Type", "{\"state\":\"invalid_content_type\"}");
    unsigned length;
    if (!tx_uint(env("CONTENT_LENGTH"), E200_TX_NAV_LIMIT, &length) || !length)
        return cgi_json("413 Payload Too Large", "{\"state\":\"invalid_size\"}");
    int lock = open(E200_TX_NAV_DIR "/upload.lock", O_CREAT | O_RDWR | O_NOFOLLOW, 0600);
    if (lock < 0) return cgi_json("503 Service Unavailable", "{\"state\":\"unavailable\"}");
    if (flock(lock, LOCK_EX | LOCK_NB)) {
        close(lock);
        return cgi_json("409 Conflict", "{\"state\":\"busy\"}");
    }
    const char *temp = E200_TX_NAV_DIR "/upload.tmp";
    int fd = open(temp, O_CREAT | O_WRONLY | O_TRUNC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0) {
        close(lock);
        return cgi_json("503 Service Unavailable", "{\"state\":\"unavailable\"}");
    }
    char buffer[4096];
    alarm(8);
    while (length) {
        size_t chunk = length < sizeof(buffer) ? length : sizeof(buffer);
        if (fread(buffer, 1, chunk, stdin) != chunk || memchr(buffer, 0, chunk) ||
            write(fd, buffer, chunk) != (ssize_t)chunk) break;
        length -= (unsigned)chunk;
    }
    alarm(0);
    if (close(fd)) length = 1;
    int valid = !length && (b1i ? b1i_valid(temp, &auto_time) : tx_nav_epoch(temp, &epoch));
    int installed = valid && rename(temp, dest) == 0;
    if (!installed) unlink(temp);
    close(lock);
    if (installed) return b1i ? show_b1i(auto_time) : show(epoch);
    return valid ? cgi_json("503 Service Unavailable", "{\"state\":\"unavailable\"}") :
        cgi_json("422 Unprocessable Content", "{\"state\":\"invalid_nav\"}");
}
