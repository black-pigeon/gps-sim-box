#ifndef GNSS_E200_STATIC_SCENE_H
#define GNSS_E200_STATIC_SCENE_H
#include "gnss_scene.h"

int gnss_e200_static_scene_open(const char *rinex,const char *config,gnss_scene **out,
    gnss_scene_config *settings,gnss_error *error);
int gnss_e200_web_scene_open(const char *rinex,double lat,double lon,double height,unsigned seconds,
    gnss_scene **out,gnss_scene_config *settings,gnss_error *e);
int gnss_e200_web_tx_scene_open(const char *rinex,double lat,double lon,double height,unsigned seconds,
    gnss_scene **out,gnss_scene_config *settings,gnss_error *e);
typedef struct { double lat, lon, height_m; } gnss_e200_web_waypoint;
/* Web12 route_seconds=0 derives segment times for a multi-point track. */
int gnss_e200_web_tx_open_continuous(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned route_seconds,const gnss_gps_time *epoch,gnss_scene **out,gnss_scene_config *settings,gnss_error *e);
typedef enum {
    GNSS_WEB_GPS_START_LEGACY=0,
    GNSS_WEB_GPS_START_LNAV_LEAD12=1,
    GNSS_WEB_GPS_START_WEEK_PAGE30=2,
    GNSS_WEB_GPS_START_WEEK_PAGE60=3
} gnss_web_gps_start;
/* Nondefault starts are only available for the fixed historical static RF scene. */
int gnss_e200_web_tx_open_with_start(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,unsigned models,gnss_web_gps_start start,gnss_scene **out,gnss_scene_config *settings,gnss_error *e);
int gnss_e200_web_tx_open_recent(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,gnss_gps_time epoch,gnss_scene **out,gnss_scene_config *settings,gnss_error *e);
int gnss_e200_web_tx_track_open(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,gnss_scene **out,gnss_scene_config *settings,gnss_error *e);
int gnss_e200_web_tx_open_profile(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,unsigned models,gnss_scene **out,gnss_scene_config *settings,gnss_error *e);
#endif
