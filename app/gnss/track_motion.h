#ifndef GNSS_TRACK_MOTION_H
#define GNSS_TRACK_MOTION_H

#include <string.h>
#include "gnss_scene.h"

/* Shared GPS/B1I geometry: sorted ECEF waypoints, with endpoint holds. */
static inline void gnss_track_at(const gnss_scene_waypoint *path,unsigned points,
    double seconds,double rx[3],double velocity[3])
{
    unsigned lo=1,end=points;
    while(lo<end) {
        unsigned mid=lo+(end-lo)/2;
        if(seconds>=path[mid].time_s) lo=mid+1;
        else end=mid;
    }
    if(seconds<=path[0].time_s || end==points) {
        memcpy(rx,path[end==points?points-1:0].position_m,3*sizeof(*rx));
        if(velocity) memset(velocity,0,3*sizeof(*velocity));
        return;
    }
    const double duration=path[end].time_s-path[end-1].time_s;
    const double u=(seconds-path[end-1].time_s)/duration;
    // Minimum-jerk interpolation keeps range rate continuous at turns.
    const double fraction=u*u*u*(10+u*(-15+6*u));
    const double rate=30*u*u*(1-u)*(1-u)/duration;
    for(unsigned k=0;k<3;++k) {
        double d=path[end].position_m[k]-path[end-1].position_m[k];
        rx[k]=path[end-1].position_m[k]+fraction*d;
        if(velocity) velocity[k]=rate*d;
    }
}

#endif
