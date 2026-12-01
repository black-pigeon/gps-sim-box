#ifndef GNSS_E200_NAV_PROTOCOL_H
#define GNSS_E200_NAV_PROTOCOL_H
#include "gnss_ps_stream.h"
#define E200_NAV_SIGNATURE UINT32_C(0x4e540000)
enum e200_nav_phase { E200_NAV_READY, E200_NAV_ACCEPTED, E200_NAV_DONE };
/* MMIO/monotonic-clock boundary. pause_poll returns nonzero on interruption. */
struct e200_nav_transport {
    void *context;
    uint32_t (*status)(void *context);
    void (*arm)(void *context,int enabled);
    int64_t (*clock_ms)(void *context);
    int (*pause_poll)(void *context);
};
int gnss_e200_nav_check(struct e200_nav_transport *t,int *done,gnss_error *e);
int gnss_e200_nav_disarm(struct e200_nav_transport *t,gnss_error *e);
int gnss_e200_nav_arm(struct e200_nav_transport *t,int64_t deadline_ms,gnss_error *e);
int gnss_e200_nav_wait(struct e200_nav_transport *t,enum e200_nav_phase phase,int64_t deadline_ms,gnss_error *e);
#endif
