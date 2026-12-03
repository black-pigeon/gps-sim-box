#ifndef E200_BUILTIN_REPLAY_H
#define E200_BUILTIN_REPLAY_H

#define E200_TX_GPS_BUILTIN_FILE "/usr/share/e200-gnss-data/gps-default.nav"

/* Fixed dataset epoch: 2026-12-02 01:05:00 UTC, not the E200 wall clock. */
enum {
    E200_REPLAY_UTC_WEEK = 2447, /* Weeks since GPS epoch, without leap seconds. */
    E200_REPLAY_UTC_SOW = 263100,
    E200_REPLAY_GPS_WEEK = E200_REPLAY_UTC_WEEK,
    E200_REPLAY_GPS_TOW = E200_REPLAY_UTC_SOW + 18,
    E200_REPLAY_BDS_WEEK = E200_REPLAY_UTC_WEEK - 1356,
    E200_REPLAY_BDS_SOW = E200_REPLAY_UTC_SOW + 4,
};

#endif
