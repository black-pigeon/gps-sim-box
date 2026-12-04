#ifndef E200_TX_B1I_H
#define E200_TX_B1I_H

#include "builtin-replay.h"
#include "tx-common.h"
#include "tx-nav.h"
#include "gnss_bds_d1.h"
#include "gnss_bds_runs.h"

#ifndef E200_TX_B1I_BUILTIN_FILE
#define E200_TX_B1I_BUILTIN_FILE "/usr/share/e200-gnss-data/b1i-default.nav"
#endif

enum tx_b1i_result { TX_B1I_OK, TX_B1I_NAV, TX_B1I_TIME, TX_B1I_COVERAGE, TX_B1I_CHANGED, TX_B1I_DURATION };
struct tx_b1i_plan {
    gnss_bds_static_scene scene;
    gnss_bds_iono iono;
    gnss_bds_d1_pages pages;
    char revision[TX_B1I_REV_LEN + 1];
    unsigned seconds, coverage_s;
};

static inline int tx_b1i_read(const char *file, gnss_bds_rinex_table *out, char *revision)
{
    int fd = tx_nav_open_path(file);
    if (fd < 0) return GNSS_E_IO;
    if (revision) {
        /* Upload installs a new inode by rename. Identify the pinned open
         * file, not whatever later happens to be at the upload pathname. */
        struct stat st;
        if (fstat(fd, &st)) { close(fd); return GNSS_E_IO; }
        uint64_t stamp = (uint64_t)st.st_mtim.tv_sec * UINT64_C(1000000000) + (uint64_t)st.st_mtim.tv_nsec;
        snprintf(revision, TX_B1I_REV_LEN + 1, "%016llx%016llx",
                 (unsigned long long)st.st_ino, (unsigned long long)stamp);
    }
    char path[48];
    snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
    int rc = gnss_bds_rinex_read(path, out, NULL);
    close(fd);
    return rc;
}

static inline bool tx_b1i_auto_header(const gnss_bds_rinex_table *t)
{
    return t->has_utc_correction && t->has_leap_event;
}

static inline bool tx_b1i_auto_time(const gnss_bds_rinex_table *t, struct tx_b1i_time *start)
{
    const double dt = (start->week - (double)t->utc_reference.week) * GNSS_BDT_WEEK_SECONDS
        - t->utc_reference.sow;
    /* A daily file's UTC model must refer to the candidate's time window.
     * The unchanged runtime emits the same UTC coefficients throughout a run;
     * avoid carrying them across a week or leap transition. */
    const double event = (t->leap_week - (double)start->week) * GNSS_BDT_WEEK_SECONDS
        + (t->leap_day + 1) * 86400.0;
    if (fabs(dt + start->sow) > 86400 || start->sow < 1 ||
        start->sow + GNSS_BDS_REFERENCE_AGE_S + 1 >= GNSS_BDT_WEEK_SECONDS ||
        abs(t->leap_week - (int)start->week) > 126 ||
        (t->leap_before != t->leap_after && event < start->sow + GNSS_BDS_REFERENCE_AGE_S + 128)) return false;
    /* RINEX: a0+a1*(t-tref). B1I D1: A0UTC+A1UTC*t for the start week. */
    start->a0 = t->utc_a0_s + t->utc_a1_sps * dt;
    start->a1 = t->utc_a1_sps;
    start->leap = t->leap_before;
    start->next_leap = t->leap_after;
    start->leap_week = (unsigned)t->leap_week;
    start->leap_day = (unsigned)t->leap_day;
    return true;
}

static inline bool tx_b1i_pages(const struct tx_b1i_time *time, gnss_bds_d1_pages *pages)
{
    *pages = (gnss_bds_d1_pages){
        .almanac_epoch = {(int32_t)time->week, floor(time->sow / 4096) * 4096},
        .utc = {true, time->a0, time->a1, (int8_t)time->leap, (int8_t)time->next_leap,
                (int32_t)time->leap_week, (uint8_t)time->leap_day}
    };
    uint8_t wire[2][GNSS_BDS_D1_WIRE_BITS];
    return gnss_bds_d1_side_pages(pages, (gnss_bdt_time){(int32_t)time->week, 270}, wire) == GNSS_OK;
}

static inline void tx_b1i_attach_track(gnss_bds_static_scene *scene, const struct tx_track_plan *track)
{
    scene->path_points = track->points;
    for (unsigned i = 0; i < track->points; ++i) {
        scene->path[i].time_s = track->arrival[i];
        memcpy(scene->path[i].position_m, track->position[i], sizeof(scene->path[i].position_m));
    }
}

struct tx_b1i_filter {
    const gnss_bds_iono *iono;
    const struct tx_track_plan *track;
    gnss_bdt_time frame;
    double mask;
    unsigned reserve;
    unsigned *survived; /* Longest four uninterrupted coverage times. */
};

static inline bool tx_b1i_lane_visible(const gnss_bds_static_scene *lane, unsigned seconds, double mask)
{
    gnss_bdt_time time = {lane->start.week, lane->start.sow + seconds};
    if (time.sow >= GNSS_BDT_WEEK_SECONDS) { ++time.week; time.sow -= GNSS_BDT_WEEK_SECONDS; }
    gnss_bds_static_epoch epoch;
    return !gnss_bds_static_at(lane, time, &epoch) && epoch.channels[0].elevation_rad >= mask;
}

static inline bool tx_b1i_usable(const gnss_bds_static_scene *receiver, const gnss_bds_ephemeris *eph,
                                 const void *opaque)
{
    const struct tx_b1i_filter *filter = opaque;
    uint8_t wire[3][GNSS_BDS_D1_WIRE_BITS];
    if (gnss_bds_d1_ephemeris(eph, filter->iono, filter->frame, wire)) return false;
    if (!filter->reserve) return true;
    gnss_bds_static_scene lane = *receiver;
    lane.count = 1;
    lane.ephemerides[0] = *eph;
    if (!filter->track) return tx_b1i_lane_visible(&lane, filter->reserve, filter->mask);

    const struct tx_track_plan *track = filter->track;
    tx_b1i_attach_track(&lane, track);
    /* Check the same PRN/record on the whole route, including every waypoint
     * and the final hold. Interleave waypoint times with a 15 s grid. */
    unsigned at = 0, grid = 15, point = 0;
    while (at < filter->reserve) {
        at = grid < filter->reserve ? grid : filter->reserve;
        if (point < track->points && track->arrival[point] <= at) at = track->arrival[point++];
        if (at == grid) grid += 15;
        if (!tx_b1i_lane_visible(&lane, at, filter->mask)) break;
        if (at == filter->reserve) { ++at; break; }
    }
    const bool usable = at > filter->reserve;
    for (unsigned i = 0; i < 4; ++i) {
        if (at > filter->survived[i]) {
            unsigned swap = filter->survived[i]; filter->survived[i] = at; at = swap;
        }
    }
    return usable;
}

static inline bool tx_b1i_coverage(const gnss_bds_rinex_table *table, const struct tx_point *point,
                                   const struct tx_b1i_time *time, unsigned reserve,
                                   const struct tx_track_plan *track, struct tx_b1i_plan *plan)
{
    const double rad = 3.14159265358979323846 / 180.0;
    const gnss_bds_static_config cfg = {{(int32_t)time->week, time->sow},
        point->lat * rad, point->lon * rad, point->height, 5 * rad, 8};
    unsigned survived[4] = {0};
    struct tx_b1i_filter filter = {.iono = &table->global_iono, .track = track,
        .frame = {cfg.start.week, floor(cfg.start.sow / 30) * 30},
        .mask = cfg.min_elevation_rad, .reserve = reserve, .survived = survived};
    const bool ok = !gnss_bds_static_open_filtered(table, &cfg, &plan->scene, tx_b1i_usable, &filter) && plan->scene.count >= 4;
    if (track) {
        plan->coverage_s = survived[3] > reserve ? reserve : survived[3];
        if (ok) tx_b1i_attach_track(&plan->scene, track);
    }
    return ok;
}

static inline enum tx_b1i_result tx_b1i_recommend(const gnss_bds_rinex_table *t, const struct tx_point *point,
                                                const struct tx_track_plan *track, struct tx_b1i_plan *out)
{
    if (!tx_b1i_auto_header(t)) return TX_B1I_TIME;
    /* Unique five-minute transmission bins, with up to 32 evenly spaced
     * bins across the file and at most four offsets per bin. For long
     * tracks also try an epoch close to transmission to leave more runway. */
    int64_t *bins = malloc(t->count * sizeof(*bins));
    if (!bins) return TX_B1I_NAV;
    size_t count = 0;
    for (size_t i = 0; i < t->count; ++i) {
        const gnss_bds_ephemeris *e = &t->records[i];
        if (!gnss_bds_d1_eligible(e) || !e->has_transmission_time) continue;
        if (fabs((e->transmission.week - (double)t->utc_reference.week) * GNSS_BDT_WEEK_SECONDS
                 + e->transmission.sow - t->utc_reference.sow) > 86400 + GNSS_BDS_REFERENCE_AGE_S) continue;
        bins[count++] = (int64_t)e->transmission.week * GNSS_BDT_WEEK_SECONDS +
                        (int64_t)(ceil(e->transmission.sow / 300) * 300);
    }
    qsort(bins, count, sizeof(*bins), tx_nav_compare);
    size_t unique = 0;
    for (size_t i = 0; i < count; ++i)
        if (!unique || bins[i] != bins[unique - 1]) bins[unique++] = bins[i];
    const size_t steps = unique > 32 ? 32 : unique;
    const unsigned offsets[] = {300, 1200, 3600, 1};
    const unsigned n_offsets = track ? 4 : 3;
    bool time_ok = false;
    out->scene.count = 0;
    for (unsigned i = 0; i < n_offsets && out->scene.count < 8; ++i) {
        for (size_t j = 0; j < steps && out->scene.count < 8; ++j) {
            int64_t epoch = bins[steps == 1 ? 0 : j * (unique - 1) / (steps - 1)] + offsets[i];
            struct tx_b1i_time time = {.week = (unsigned)(epoch / GNSS_BDT_WEEK_SECONDS),
                                       .sow = epoch % GNSS_BDT_WEEK_SECONDS + .5};
            struct tx_b1i_plan candidate;
            if (time.week > 8191 || !tx_b1i_auto_time(t, &time) || !tx_b1i_pages(&time, &candidate.pages)) continue;
            time_ok = true;
            const bool ok = tx_b1i_coverage(t, point, &time, track ? track->seconds : 120, track, &candidate);
            if (track && candidate.coverage_s > out->coverage_s) out->coverage_s = candidate.coverage_s;
            if (ok && candidate.scene.count > out->scene.count) {
                out->scene = candidate.scene;
                out->pages = candidate.pages;
            }
        }
    }
    free(bins);
    return out->scene.count >= 4 ? TX_B1I_OK : time_ok ? TX_B1I_COVERAGE : TX_B1I_TIME;
}

static inline enum tx_b1i_result tx_b1i_plan_track(const char *metadata, const struct tx_point *point,
                                                  unsigned count, struct tx_b1i_plan *out)
{
    const bool builtin = !strcmp(metadata, "builtin") || !strncmp(metadata, "builtin,", 8);
    const char *expected = !strncmp(metadata, "builtin,", 8) ? metadata + 8 :
                           !strncmp(metadata, "auto,", 5) ? metadata + 5 : NULL;
    const bool automatic = builtin || expected || !strcmp(metadata, "auto");
    const char *file = builtin ? E200_TX_B1I_BUILTIN_FILE : E200_TX_B1I_FILE;
    out->seconds = out->coverage_s = 0;
#ifdef E200_TX_B1I_PRESET_FILE
    const bool preset = !strcmp(metadata, "preset");
    if (preset) file = E200_TX_B1I_PRESET_FILE;
#else
    if (!automatic) return TX_B1I_TIME;
#endif
    struct tx_track_plan route;
    const struct tx_track_plan *track = count > 1 ? &route : NULL;
    if (!count || (track && (!automatic || !tx_plan_track(point, count, &route)))) return TX_B1I_COVERAGE;
    if (track) {
        out->seconds = route.seconds;
        if (route.seconds > GNSS_BDS_REFERENCE_AGE_S) return TX_B1I_DURATION;
    }
    gnss_bds_rinex_table table = {0};
    if (tx_b1i_read(file, &table, out->revision)) return TX_B1I_NAV;
    enum tx_b1i_result result = TX_B1I_NAV;
    if (expected && strcmp(expected, out->revision)) result = TX_B1I_CHANGED;
    else if (table.has_global_iono) {
        out->iono = table.global_iono;
        if (builtin) {
            struct tx_b1i_time time = {.week = E200_REPLAY_BDS_WEEK, .sow = E200_REPLAY_BDS_SOW};
            if (!tx_b1i_auto_header(&table) || !tx_b1i_auto_time(&table, &time) ||
                !tx_b1i_pages(&time, &out->pages)) result = TX_B1I_TIME;
            else result = tx_b1i_coverage(&table, point, &time, track ? track->seconds : 120, track, out)
                ? TX_B1I_OK : TX_B1I_COVERAGE;
        } else if (automatic) result = tx_b1i_recommend(&table, point, track, out);
#ifdef E200_TX_B1I_PRESET_FILE
        else {
            /* Historical replay fixture for offline regression only. */
            struct tx_b1i_time time = {.week = 1090, .sow = 335429.5, .leap = 4, .next_leap = 4, .leap_week = 1090};
            char text[192];
            if (!preset && (strlen(metadata) >= sizeof(text) || !tx_b1i_time_parse(strcpy(text, metadata), &time)))
                result = TX_B1I_TIME;
            else if (!tx_b1i_pages(&time, &out->pages)) result = TX_B1I_TIME;
            else result = tx_b1i_coverage(&table, point, &time, preset ? 120 : 0, NULL, out) ? TX_B1I_OK : TX_B1I_COVERAGE;
        }
#endif
    }
    if (result == TX_B1I_OK) {
        gnss_bds_b1i_block first;
        if (gnss_bds_b1i_build_block(&out->scene, &out->iono, &out->pages, 0,
                                     GNSS_BDS_B1I_BLOCK_RATE / 10, &first)) result = TX_B1I_COVERAGE;
    }
    gnss_bds_rinex_free(&table);
    return result;
}
static inline enum tx_b1i_result tx_b1i_plan(const char *metadata, const struct tx_point *point,
                                            struct tx_b1i_plan *out)
{
    return tx_b1i_plan_track(metadata, point, 1, out);
}
#endif
