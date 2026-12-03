#include <math.h>
#include "gnss_bds_orbit.h"
#include "bds_time_internal.h"
#include "navigation_internal.h"
#include "track_motion.h"

static double elevation(const double receiver[3], const double up[3], const gnss_bds_range *range)
{
    double dot = 0;
    for (unsigned i = 0; i < 3; ++i)
        dot += up[i] * (range->satellite_rx_frame_m[i] - receiver[i]);
    return asin(fmax(-1, fmin(1, dot / range->geometric_m)));
}

int gnss_bds_static_open_filtered(const gnss_bds_rinex_table *table, const gnss_bds_static_config *cfg,
                                  gnss_bds_static_scene *out, gnss_bds_static_filter filter, const void *context)
{
    if (!table || !cfg || !out || (table->count && !table->records)) return GNSS_E_ARGUMENT;
    if (!bdt_valid(cfg->start) || !(fabs(cfg->latitude_rad) <= GNSS_PI / 2)
        || !(fabs(cfg->longitude_rad) <= GNSS_PI) || !(fabs(cfg->height_m) <= 1e6)
        || !(cfg->min_elevation_rad >= 0 && cfg->min_elevation_rad <= GNSS_PI / 2)
        || cfg->max_channels == 0 || cfg->max_channels > GNSS_BDS_STATIC_MAX_CHANNELS) return GNSS_E_RANGE;

    gnss_bds_static_scene scene = { .start = cfg->start };
    const double f = 1 / 298.257222101, e2 = f * (2 - f);
    double cp = cos(cfg->latitude_rad), sp = sin(cfg->latitude_rad);
    double n = 6378137.0 / sqrt(1 - e2 * sp * sp);
    scene.up[0] = cp * cos(cfg->longitude_rad);
    scene.up[1] = cp * sin(cfg->longitude_rad);
    scene.up[2] = sp;
    scene.receiver_m[0] = (n + cfg->height_m) * scene.up[0];
    scene.receiver_m[1] = (n + cfg->height_m) * scene.up[1];
    scene.receiver_m[2] = (n * (1 - e2) + cfg->height_m) * sp;

    const gnss_bds_ephemeris *best[64] = {0};
    double best_elevation[64] = {0};
    for (size_t i = 0; i < table->count; ++i) {
        const gnss_bds_ephemeris *e = &table->records[i];
        if (!gnss_bds_d1_eligible(e) || !(e->accuracy_m > 0 && e->accuracy_m <= 6144)
            || !e->has_transmission_time || !bdt_valid(e->transmission)
            || bdt_delta(e->transmission, cfg->start) > 0) continue;
        unsigned prn = e->prn;
        if (best[prn] && bdt_delta(e->transmission, best[prn]->transmission) <= 0) continue;
        gnss_bds_range range;
        if (gnss_bds_range_at(e, cfg->start, scene.receiver_m, &range) != GNSS_OK) continue;
        double age = bdt_delta(range.transmit_time, e->transmission);
        if (age < 0 || age > GNSS_BDS_REFERENCE_AGE_S) continue;
        best[prn] = e;
        best_elevation[prn] = elevation(scene.receiver_m, scene.up, &range);
    }

    for (unsigned prn = 6; prn <= 58; ++prn)
        if (best[prn] && (best_elevation[prn] < cfg->min_elevation_rad ||
                         (filter && !filter(&scene, best[prn], context)))) best[prn] = NULL;

    for (unsigned slot = 0; slot < cfg->max_channels; ++slot) {
        unsigned selected = 0;
        for (unsigned prn = 6; prn <= 58; ++prn)
            if (best[prn] && (!selected || best_elevation[prn] > best_elevation[selected])) selected = prn;
        if (!selected) break;
        scene.ephemerides[scene.count++] = *best[selected];
        best[selected] = NULL;
    }
    if (!scene.count) return GNSS_E_MISSING;
    *out = scene;
    return GNSS_OK;
}

int gnss_bds_static_open(const gnss_bds_rinex_table *table, const gnss_bds_static_config *cfg,
                         gnss_bds_static_scene *out)
{
    return gnss_bds_static_open_filtered(table, cfg, out, NULL, NULL);
}

static void receiver_up(const double rx[3], double up[3])
{
    const double f = 1 / 298.257222101, e2 = f * (2 - f);
    const double rho = hypot(rx[0], rx[1]);
    double phi = atan2(rx[2], rho * (1 - e2));
    for (unsigned i = 0; i < 4; ++i) {
        const double sp = sin(phi), n = 6378137.0 / sqrt(1 - e2 * sp * sp);
        phi = atan2(rx[2] + e2 * n * sp, rho);
    }
    const double lon = atan2(rx[1], rx[0]);
    up[0] = cos(phi) * cos(lon);
    up[1] = cos(phi) * sin(lon);
    up[2] = sin(phi);
}

int gnss_bds_static_at(const gnss_bds_static_scene *scene, gnss_bdt_time time, gnss_bds_static_epoch *out)
{
    if (!scene || !out) return GNSS_E_ARGUMENT;
    if (!scene->count || scene->count > GNSS_BDS_STATIC_MAX_CHANNELS || !bdt_valid(scene->start)
        || scene->path_points > GNSS_SCENE_MAX_WAYPOINTS || scene->path_points == 1
        || !bdt_valid(time) || bdt_delta(time, scene->start) < 0) return GNSS_E_RANGE;
    const double *rx = scene->receiver_m, *up = scene->up, *velocity = NULL;
    double xyz[3], local_up[3], vel[3];
    if (scene->path_points) {
        gnss_track_at(scene->path, scene->path_points, bdt_delta(time, scene->start), xyz, vel);
        receiver_up(xyz, local_up);
        rx = xyz;
        up = local_up;
        velocity = vel;
    }
    gnss_bds_static_epoch next = { .receive_time = time, .count = scene->count };
    for (unsigned i = 0; i < scene->count; ++i) {
        const gnss_bds_ephemeris *e = &scene->ephemerides[i];
        gnss_bds_range *range = &next.channels[i].range;
        int rc = gnss_bds_range_moving_at(e, time, rx, velocity, range);
        if (rc) return rc;
        if (bdt_delta(range->transmit_time, e->transmission) > GNSS_BDS_REFERENCE_AGE_S) return GNSS_E_STALE;
        next.channels[i].prn = e->prn;
        next.channels[i].elevation_rad = elevation(rx, up, range);
    }
    *out = next;
    return GNSS_OK;
}
