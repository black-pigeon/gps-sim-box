#ifndef GNSS_ORBIT_H
#define GNSS_ORBIT_H
#include "gnss_ephemeris.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { GNSS_RINEX_ALPHA=1,GNSS_RINEX_BETA=2,GNSS_RINEX_UTC=4,GNSS_RINEX_LEAP=8 };
typedef struct { unsigned present;double version;gnss_iono_utc iono_utc; } gnss_rinex_header;
typedef struct { gnss_ephemeris *records;size_t count;gnss_rinex_header header; } gnss_rinex_table;
typedef struct { double position_m[3],velocity_mps[3],clock_s,clock_drift_sps; } gnss_satellite_state;
enum { GNSS_PROPAGATION_VACUUM=0, GNSS_PROPAGATION_TROPOSPHERE=1, GNSS_PROPAGATION_IONOSPHERE=2,
       GNSS_PROPAGATION_NOMINAL=3 };
typedef struct { unsigned models; double gps_alpha[4],gps_beta[4]; } gnss_atmosphere;
typedef struct {
    double geometric_m,pseudorange_m,pseudorange_rate_mps,doppler_hz,code_hz;
    double carrier_range_m,ionosphere_m,troposphere_m;
    double satellite_rx_frame_m[3],satellite_clock_s;
    gnss_gps_time transmit_time,signal_time;
} gnss_range_result;
/* RINEX2 GPS-only local file. Successful result owns records; free it before
 * replacing it. Failure leaves out unchanged. Optional header masks preserve
 * missing fields; future leap settings must be provided separately. */
int gnss_rinex_read(const char *path,gnss_rinex_table *out,gnss_error *error);
void gnss_rinex_free(gnss_rinex_table *table);
int gnss_gps_time_add(gnss_gps_time start,double seconds,gnss_gps_time *out,gnss_error *error);
/* Use broadcast-quantized readback for coherent navigation/propagation. These
 * functions do not quantize implicitly. Initial age policy is +/-7200s. */
int gnss_satellite_state_at(const gnss_ephemeris *e,gnss_gps_time time,gnss_satellite_state *out,gnss_error *error);
int gnss_range_at(const gnss_ephemeris *e,gnss_gps_time receive_time,
    const double receiver_m[3],const double velocity_mps[3],gnss_range_result *out,gnss_error *error);
/* Atmosphere is optional. The group delay (code/bit time) and phase delay (carrier)
 * share the neutral term but use opposite signs for the GPS L1 ionosphere. */
int gnss_range_at_with_atmosphere(const gnss_ephemeris *e,gnss_gps_time receive_time,
    const double receiver_m[3],const double velocity_mps[3],const gnss_atmosphere *atmosphere,
    gnss_range_result *out,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
