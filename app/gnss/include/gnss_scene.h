#ifndef GNSS_SCENE_H
#define GNSS_SCENE_H
#include "gnss_lnav.h"
#include "gnss_orbit.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct gnss_scene gnss_scene;
typedef struct {
    gnss_gps_time start;
    uint32_t duration_ms,sample_rate_hz;
    double receiver_m[3],velocity_mps[3],elevation_mask_rad;
    uint32_t allowed_prns;unsigned max_channels;
    /* Anchor for explicit paging only. */
    gnss_gps_time navigation_epoch;unsigned first_page;
    gnss_lnav_options navigation;
    gnss_atmosphere atmosphere; /* zero selects the vacuum reference */
    unsigned continuous; /* duration_ms defines the initial scene/route, not a playback limit */
} gnss_scene_config;
typedef struct {
    unsigned channels;uint64_t sample_count;
    int32_t svid[12];double initial_elevation_rad[12];
    gnss_ephemeris ephemerides[12];
    gnss_gps_time navigation_start[12],navigation_end[12];
    unsigned first_page[12];
} gnss_scene_info;
typedef struct {
    int32_t svid;gnss_range_result range;gnss_lnav_sample phase;
    /* Diagnostic phase convention: frac(-carrier_range/lambda_L1). This is an
     * initial truth value, never an instruction to reset phase on UPDATE. */
    double carrier_phase_cycles;
} gnss_channel_epoch;
typedef struct {
    uint64_t sample;gnss_gps_time receive_time;unsigned channels;
    gnss_channel_epoch channel[12];
} gnss_scene_epoch;
typedef struct { uint64_t sample,bit_index;int8_t sign; } gnss_symbol_event;
/* Fixed GPS channels, closest healthy valid quantized CEI per PRN (equal
 * age keeps the first input record), then mask and decreasing
 * initial WGS84 elevation (PRN ascending for exact ties). Constant ECEF velocity.
 * Duration<=1 hour; sample rate1000..100000000Hz, integral sample count.
 * Owns a copy of all selected data/navigation; caller may free source tables.
 * No wall clock, hardware or automatic record/channel switching. */
int gnss_scene_open(const gnss_rinex_table *table,const gnss_page_bank *pages,
    const gnss_scene_config *config,gnss_scene **out,gnss_error *error);
/* Waypoints in ECEF meters at increasing times, with zero speed and
 * acceleration at each waypoint. Before/after the moves, hold the endpoints.
 * A continuous route may extend beyond duration_ms if its ephemerides
 * cover the route through arrival at the final waypoint. */
#define GNSS_SCENE_MAX_WAYPOINTS 16u
typedef struct { double time_s, position_m[3]; } gnss_scene_waypoint;
int gnss_scene_open_track(const gnss_rinex_table *table,const gnss_page_bank *pages,
    const gnss_scene_config *config,const gnss_scene_waypoint *path,unsigned points,
    gnss_scene **out,gnss_error *error);
void gnss_scene_free(gnss_scene *scene);
int gnss_scene_get_info(const gnss_scene *scene,gnss_scene_info *out,gnss_error *error);
int gnss_scene_epoch_at(const gnss_scene *scene,uint64_t sample,gnss_scene_epoch *out,gnss_error *error);
/* [first,first+samples), <=10 seconds. First event states the symbol at first;
 * subsequent events include EVERY navigation bit boundary (even equal signs),
 * at its first output sample. Concatenation discards each later block's initial
 * state if it is not a new boundary. Events/count unchanged on failure. */
int gnss_scene_symbol_events(const gnss_scene *scene,unsigned channel,uint64_t first,uint64_t samples,
    gnss_symbol_event *events,size_t capacity,size_t *count,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
