#include <stdio.h>
#include "digital.h"
#include "e200_v3.h"
#include "static_scene.h"

#ifndef E200_WEB_RINEX
#define E200_WEB_RINEX "/usr/share/e200-gnss-data/brdc0010.22n"
#endif

int web_digital_profile(void)
{
    return gnss_e200_v4_digital_profile(NULL)==0;
}

int web_digital_run(double lat,double lon,double height,unsigned seconds,struct web_result *r)
{
    gnss_scene *scene=NULL;
    gnss_scene_config settings;
    gnss_error error={0};
    int rc=gnss_e200_web_scene_open(E200_WEB_RINEX,lat,lon,height,seconds,&scene,&settings,&error);
    if(rc) {
        fprintf(stderr,"E200 web scene: %s\n",error.message);
        r->reason=rc==GNSS_E_RANGE?"scene_outside_coverage":"scene_data_unavailable";
        return rc==GNSS_E_RANGE?2:1;
    }
    gnss_e200_digital_result d;
    rc=gnss_e200_v4_digital_run(scene,settings.duration_ms,settings.max_channels,&d,&error);
    gnss_scene_free(scene);
    *r=(struct web_result){.armed=d.armed,.saw_iq=d.saw_iq,.counters_valid=d.counters_valid,
        .terminal=d.terminal,.cleanup=d.cleanup,.frames=d.frames,.samples=d.samples,.clipped=d.clipped};
    if(!rc) return 0;
    fprintf(stderr,"E200 web digital: %s\n",error.message);
    if(d.blocked==E200_DIGITAL_WRONG_SHELL) return 4;
    if(d.blocked==E200_DIGITAL_NOT_IDLE) {
        r->reason="mailbox_not_idle";
        return 3;
    }
    if(d.blocked==E200_DIGITAL_MAILBOX_UNAVAILABLE) {
        r->reason="mailbox_unavailable";
        return 3;
    }
    r->reason=d.cleanup<0?"cleanup_unconfirmed":d.terminal==3?"fpga_fault":
        d.armed?"run_unconfirmed":"arm_unconfirmed";
    return 1;
}
