#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <sys/time.h>
#include <unistd.h>
#include "tx-common.h"
#include "cgi-json.h"

#ifndef E200_WEB_HOST
#define E200_WEB_HOST "192.168.3.122:8080"
#endif

static const char *env(const char *key)
{
    const char *value = getenv(key);
    return value ? value : "";
}

int main(void)
{
    char request[TX_REQUEST_SIZE] = "status", reply[TX_REPLY_SIZE];
    unsigned length = 6;
    bool clock_request = false;
#ifdef E200_WEB12
    clock_request = !strcmp(env("QUERY_STRING"), "clock");
#endif
    if (strcmp(env("SCRIPT_NAME"), "/cgi-bin/tx") || *env("PATH_INFO") ||
        (*env("QUERY_STRING") && !clock_request))
        return cgi_json("404 Not Found", "{\"state\":\"invalid_endpoint\"}");
    if (strcmp(env("HTTP_HOST"), E200_WEB_HOST))
        return cgi_json("403 Forbidden", "{\"state\":\"forbidden\"}");
    if (!strcmp(env("REQUEST_METHOD"), "POST")) {
        if (strcmp(env("HTTP_ORIGIN"), "http://" E200_WEB_HOST))
            return cgi_json("403 Forbidden", "{\"state\":\"forbidden\"}");
        if (strcmp(env("CONTENT_TYPE"), "application/vnd.e200.tx"))
            return cgi_json("415 Unsupported Media Type", "{\"state\":\"invalid_content_type\"}");
        if (!tx_uint(env("CONTENT_LENGTH"), sizeof(request) - 1, &length) || !length)
            goto bad;
        alarm(3);
        size_t got = fread(request, 1, length, stdin);
        alarm(0);
        if (got != length || memchr(request, 0, length)) goto bad;
        request[length] = 0;
        char copy[TX_REQUEST_SIZE];
        memcpy(copy, request, length + 1);
        struct tx_scene scene;
        const char *id;
        enum tx_command command = tx_parse(copy, &scene, &id);
        if (clock_request ? command != TX_CLOCK :
            (command != TX_START && command != TX_STOP && command != TX_ATTEN)) goto bad;
    } else if (strcmp(env("REQUEST_METHOD"), "GET")) {
        return cgi_json("405 Method Not Allowed", "{\"state\":\"invalid_method\"}");
    }

    struct sockaddr_un address = tx_address();
    if (clock_request)
        address = (struct sockaddr_un){.sun_family = AF_UNIX, .sun_path = E200_CLOCK_SOCKET};
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) goto unavailable;
    const struct timeval timeout = {.tv_sec = 2};
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) ||
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
        connect(fd, (struct sockaddr *)&address, sizeof(address)) ||
        send(fd, request, length, MSG_NOSIGNAL) != (ssize_t)length) {
        close(fd);
        goto unavailable;
    }
    ssize_t n = recv(fd, reply, sizeof(reply) - 1, MSG_TRUNC);
    close(fd);
    if (n <= 1 || (size_t)n >= sizeof(reply)) goto unavailable;
    reply[n] = 0;
    switch (reply[0]) {
    case 'o': return cgi_json("200 OK", reply + 1);
    case 'a': return cgi_json("202 Accepted", reply + 1);
    case 'c': return cgi_json("409 Conflict", reply + 1);
    case 'b': goto bad;
    }
unavailable:
    return cgi_json("503 Service Unavailable", "{\"state\":\"unavailable\"}");
bad:
    return cgi_json("400 Bad Request", "{\"state\":\"invalid_request\"}");
}
