#ifndef GNSS_E200_V3_H
#define GNSS_E200_V3_H
#include <stdio.h>
#include "gnss_ps_stream.h"
#include "gnss_bds_runs.h"

struct e200_b1i_scene {
    gnss_bds_static_scene scene;
    gnss_bds_iono iono;
    gnss_bds_d1_pages pages;
};
int gnss_e200_b1i_web_tx(const struct e200_b1i_scene *bds, int cancel_fd,
    int (*control_poll)(void *), void *context, gnss_error *error);

int gnss_e200_v3_run(const gnss_scene *scene, uint32_t duration_ms, gnss_error *error);
int gnss_e200_v4_run(const gnss_scene *scene, uint32_t duration_ms, unsigned channels, gnss_error *error);
int gnss_e200_v4_diagnose(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,int starve,int crc_probe,gnss_error *error);
int gnss_e200_v4_trace(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,FILE *trace,gnss_error *error);
int gnss_e200_v4_nav_run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,gnss_error *error);
int gnss_e200_tx_cancelled(int fd);
int gnss_e200_v4_web_tx_run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,int cancel_fd,gnss_error *error);
/* The callback runs in the stream owner and returns nonzero to end the session. */
int gnss_e200_v4_web_tx_controlled(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,
    int cancel_fd,int (*control_poll)(void *),void *context,gnss_error *error);
int gnss_e200_v4_nav_trace(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,FILE *trace,gnss_error *error);
int gnss_e200_v4_nav_capture(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,FILE *frames,FILE *capture,gnss_error *error);
/* Read only the always-present shell GPIO; never touch optional AXI slaves. */
uint32_t gnss_e200_ab_nav_shell(void);
unsigned gnss_e200_ab_nav_capacity(void);
int gnss_e200_v4_nav_profile(gnss_error *error);
enum gnss_e200_digital_block {
    E200_DIGITAL_NOT_BLOCKED=0, E200_DIGITAL_WRONG_SHELL,
    E200_DIGITAL_MAILBOX_UNAVAILABLE, E200_DIGITAL_NOT_IDLE,
};
typedef struct {
    enum gnss_e200_digital_block blocked;
    uint32_t frames, clipped;
    uint64_t samples;
    int armed, saw_iq, counters_valid, terminal, cleanup;
} gnss_e200_digital_result;

/* Requires the digital-only shell; never arms the navigation TX path. */
int gnss_e200_v4_digital_profile(gnss_error *error);
int gnss_e200_v4_digital_run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,
                            gnss_e200_digital_result *result,gnss_error *error);
int gnss_e200_v4_status(gnss_error *error);
#endif
