#ifndef E200_CGI_JSON_H
#define E200_CGI_JSON_H

#include <stdio.h>
#include <string.h>

static inline int cgi_json(const char *status, const char *json)
{
    printf("Status: %s\r\nContent-Type: application/json\r\n"
           "Content-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n"
           "X-Content-Type-Options: nosniff\r\n\r\n%s\n", status, strlen(json) + 1, json);
    return 0;
}

#endif
