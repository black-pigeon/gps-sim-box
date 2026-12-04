#ifndef E200_TX_NAV_H
#define E200_TX_NAV_H
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "gnss_orbit.h"

#ifndef E200_TX_NAV_DIR
#define E200_TX_NAV_DIR "/run/e200-gnss-ephemeris"
#endif
#define E200_TX_NAV_FILE E200_TX_NAV_DIR "/uploaded.nav"
#define E200_TX_B1I_FILE E200_TX_NAV_DIR "/uploaded-b1i.nav"
#define E200_TX_NAV_LIMIT 1048576u

static inline int tx_nav_open_path(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat st;
    if (fd >= 0 && (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || (uint64_t)st.st_size > E200_TX_NAV_LIMIT)) {
        close(fd);
        return -1;
    }
    return fd;
}

static inline int tx_nav_open(void) { return tx_nav_open_path(E200_TX_NAV_FILE); }

static inline int tx_nav_compare(const void *a, const void *b)
{
    const int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

static inline int tx_nav_epoch(const char *path, gnss_gps_time *epoch)
{
    gnss_rinex_table table = {0};
    if (gnss_rinex_read(path, &table, NULL)) return 0;
    int ok = 0;
    const unsigned required = GNSS_RINEX_ALPHA | GNSS_RINEX_BETA | GNSS_RINEX_UTC | GNSS_RINEX_LEAP;
    if ((table.header.present & required) != required || !table.count) goto out;
    int64_t *times = malloc(table.count * sizeof(*times));
    if (!times) goto out;
    size_t n = 0;
    for (size_t i = 0; i < table.count; ++i) {
        const gnss_ephemeris *record = &table.records[i];
        if (!record->health) times[n++] = (int64_t)record->toc_week * 604800 + (int64_t)record->toc;
    }
    if (n) {
        qsort(times, n, sizeof(*times), tx_nav_compare);
        int64_t middle = times[n / 2];
        int32_t week = (int32_t)(middle / 604800);
        double tow = (double)(middle % 604800 / 30 * 30);
        uint32_t prns = 0;
        for (size_t i = 0; i < table.count; ++i) {
            const gnss_ephemeris *record = &table.records[i];
            double dt = (record->week - (double)week) * 604800 + record->toe - tow;
            double dc = (record->toc_week - (double)week) * 604800 + record->toc - tow;
            if (!record->health && record->svid >= 1 && record->svid <= 32 && fabs(dt) < 7100 && fabs(dc) < 7100)
                prns |= UINT32_C(1) << (record->svid - 1);
        }
        int utc_week = table.header.iono_utc.utc_week;
        if (week >= 1 && utc_week >= week - 1 && utc_week <= week + 1 && __builtin_popcount(prns) >= 4) {
            *epoch = (gnss_gps_time){week, tow};
            ok = 1;
        }
    }
    free(times);
out:
    gnss_rinex_free(&table);
    return ok;
}
#endif
