#ifndef GNSS_BDS_ORBIT_H
#define GNSS_BDS_ORBIT_H

#include "gnss_bds_rinex.h"
#include "gnss_scene.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GNSS_BDS_B1I_CARRIER_HZ 1561098000.0
/* Offline reference policy, not a broadcast fit-interval field. */
enum { GNSS_BDS_REFERENCE_AGE_S = 7200, GNSS_BDS_STATIC_MAX_CHANNELS = 12 };

typedef struct {
    double position_m[3], velocity_mps[3]; /* BDCS Earth-fixed */
    double clock_s, clock_drift_sps;       /* Includes the -TGD1 correction. */
} gnss_bds_satellite_state;

typedef struct {
    gnss_bdt_time transmit_time, signal_time;
    double satellite_rx_frame_m[3];
    double geometric_m, satellite_clock_s, pseudorange_m, pseudorange_rate_mps, doppler_hz;
} gnss_bds_range;

int gnss_bds_satellite_state_at(const gnss_bds_ephemeris *eph, gnss_bdt_time time,
                               gnss_bds_satellite_state *out);

/* Stationary BDCS receiver in metres, vacuum, ideal receiver clock. Positive
 * Doppler means the observed carrier is above nominal. Outputs are unchanged on error. */
int gnss_bds_range_at(const gnss_bds_ephemeris *eph, gnss_bdt_time receive_time,
                      const double receiver_m[3], gnss_bds_range *out);

/* Same light-time solution with instantaneous receiver velocity in BDCS. */
int gnss_bds_range_moving_at(const gnss_bds_ephemeris *eph, gnss_bdt_time receive_time,
                             const double receiver_m[3], const double velocity_mps[3], gnss_bds_range *out);

typedef struct {
    gnss_bdt_time start;
    double latitude_rad, longitude_rad, height_m, min_elevation_rad;
    unsigned max_channels;
} gnss_bds_static_config;

typedef struct {
    gnss_bdt_time start;
    double receiver_m[3], up[3];
    unsigned count;
    gnss_bds_ephemeris ephemerides[GNSS_BDS_STATIC_MAX_CHANNELS];
    /* Optional trajectory in metres, sorted by seconds from start; zero means static. */
    unsigned path_points;
    gnss_scene_waypoint path[GNSS_SCENE_MAX_WAYPOINTS];
} gnss_bds_static_scene;

typedef struct {
    gnss_bdt_time receive_time;
    unsigned count;
    struct {
        uint8_t prn;
        double elevation_rad;
        gnss_bds_range range;
    } channels[GNSS_BDS_STATIC_MAX_CHANNELS];
} gnss_bds_static_epoch;

/* For each eligible PRN pick the most recent usable transmission at start
 * (ties keep file order), then apply the elevation mask and channel limit.
 * Owns copies of ephemerides. Later epochs keep channel order and report
 * stale data rather than implicitly changing a channel or record. No minimum
 * channel count beyond one; the caller decides if geometry permits a fix. */
int gnss_bds_static_open(const gnss_bds_rinex_table *table, const gnss_bds_static_config *config,
                         gnss_bds_static_scene *out);
/* Optional predicate on a visible PRN's selected ephemeris, before ranking
 * and applying the channel limit. receiver has its geometry and start set. */
typedef bool (*gnss_bds_static_filter)(const gnss_bds_static_scene *receiver,
                                       const gnss_bds_ephemeris *eph, const void *context);
int gnss_bds_static_open_filtered(const gnss_bds_rinex_table *table, const gnss_bds_static_config *config,
                                  gnss_bds_static_scene *out, gnss_bds_static_filter filter, const void *context);
int gnss_bds_static_at(const gnss_bds_static_scene *scene, gnss_bdt_time time,
                       gnss_bds_static_epoch *out);

#ifdef __cplusplus
}
#endif
#endif
