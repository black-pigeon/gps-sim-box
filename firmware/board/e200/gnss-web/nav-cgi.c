#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <sys/file.h>
#include "cgi-json.h"
#include "tx-common.h"
#include "tx-nav.h"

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

int main(void)
{
    gnss_gps_time epoch;
    if (strcmp(env("SCRIPT_NAME"), "/cgi-bin/nav") || *env("PATH_INFO") || *env("QUERY_STRING"))
        return cgi_json("404 Not Found", "{\"state\":\"invalid_endpoint\"}");
    if (strcmp(env("HTTP_HOST"), E200_WEB_HOST))
        return cgi_json("403 Forbidden", "{\"state\":\"forbidden\"}");
    if (!strcmp(env("REQUEST_METHOD"), "GET")) {
        int fd = tx_nav_open();
        if (fd >= 0) {
            char path[48];
            snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
            int valid = tx_nav_epoch(path, &epoch);
            close(fd);
            if (valid) return show(epoch);
        }
        return cgi_json("200 OK", "{\"state\":\"empty\"}");
    }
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
    int valid = !length && tx_nav_epoch(temp, &epoch);
    int installed = valid && rename(temp, E200_TX_NAV_FILE) == 0;
    if (!installed) unlink(temp);
    close(lock);
    if (installed) return show(epoch);
    return valid ? cgi_json("503 Service Unavailable", "{\"state\":\"unavailable\"}") :
        cgi_json("422 Unprocessable Content", "{\"state\":\"invalid_nav\"}");
}
