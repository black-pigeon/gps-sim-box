#ifndef GNSS_E200_TRACE_PROTOCOL_H
#define GNSS_E200_TRACE_PROTOCOL_H
#include <stdio.h>
#include "gnss_ps_stream.h"
/* Capture control/readout boundary; only use after the shell profile guard. */
struct e200_trace_transport {
    void *context;
    void (*command)(void *context,uint32_t value);
    uint32_t (*status)(void *context);
    void (*words)(void *context,uint32_t *lo,uint32_t *hi);
    int64_t (*clock_ms)(void *context);
    int (*pause_poll)(void *context);
};
int gnss_e200_trace_arm(struct e200_trace_transport *t,int64_t deadline,gnss_error *e);
int gnss_e200_trace_dump(struct e200_trace_transport *t,FILE *file,int64_t deadline,unsigned *rows,gnss_error *e);
int gnss_e200_trace_disarm(struct e200_trace_transport *t,int64_t deadline,gnss_error *e);
#endif
