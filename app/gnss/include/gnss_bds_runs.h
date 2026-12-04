#ifndef GNSS_BDS_RUNS_H
#define GNSS_BDS_RUNS_H

#include "gnss_bds_d1.h"
#include "gnss_bds_orbit.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t first_sample, end_sample; /* Absolute scene samples, end exclusive. */
    uint8_t negative;
} gnss_bds_nh_run;

enum { GNSS_BDS_B1I_BLOCK_RATE = 7680000, GNSS_BDS_B1I_BLOCK_RUNS = 103 };

typedef struct {
    uint64_t chip_q32, chip_step_q32;  /* Q32 chips; phase wraps at 2046 chips. */
    uint32_t carrier_q32, carrier_step_q32; /* Q32 turns; unsigned modular arithmetic. */
    uint8_t prn, run_count;
    gnss_bds_nh_run runs[GNSS_BDS_B1I_BLOCK_RUNS];
} gnss_bds_b1i_lane;

typedef struct {
    uint64_t first_sample, end_sample;
    unsigned count;
    gnss_bds_b1i_lane lanes[GNSS_BDS_STATIC_MAX_CHANNELS];
} gnss_bds_b1i_block;

/* Offline sample-exact reference for one fixed channel, up to 100 ms per
 * call, 1000..100000000 complex samples/s. Each signal-ms boundary is tagged
 * even when its sign equals the preceding sign. Window edges clip the runs.
 * Output and count are unchanged on error; not a hard real-time scheduler. */
int gnss_bds_static_nh_runs(const gnss_bds_static_scene *scene, unsigned channel,
                            const gnss_bds_iono *iono, const gnss_bds_d1_pages *pages,
                            uint32_t rate, uint64_t first, uint64_t end,
                            gnss_bds_nh_run *out, size_t capacity, size_t *count);

/* Prepare all channels for a single [first,end) window of up to 100 ms at
 * 7.68 MS/s. Phase anchors use the scene at first; steps interpolate to end.
 * Preserve lane order and leave out unchanged if any channel fails. This is
 * a host structure, not a wire format or a real-time submission contract. */
int gnss_bds_b1i_build_block(const gnss_bds_static_scene *scene, const gnss_bds_iono *iono,
                            const gnss_bds_d1_pages *pages, uint64_t first, uint64_t end,
                            gnss_bds_b1i_block *out);

#ifdef __cplusplus
}
#endif
#endif
