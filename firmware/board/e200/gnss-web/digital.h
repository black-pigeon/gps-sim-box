#ifndef E200_WEB_DIGITAL_H
#define E200_WEB_DIGITAL_H
#include <stdint.h>

struct web_result {
    uint32_t frames, clipped;
    uint64_t samples;
    int armed, saw_iq, counters_valid, terminal, cleanup;
    const char *reason;
};

int web_digital_profile(void);
int web_digital_run(double lat, double lon, double height, unsigned seconds, struct web_result *r);
#endif
