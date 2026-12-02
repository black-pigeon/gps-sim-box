#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "static_scene.h"
#include "../../firmware/board/e200/gnss-web/tx-common.h"

struct scenario {
    gnss_scene_config config;
    gnss_interval validity;
    gnss_gps_time almanac;
    int leap_week,leap_day,leap_count;
};

enum { PROFILE,START,DURATION,RECEIVER,PRNS,CHANNELS,ELEVATION,NAV_EPOCH,NAV_PAGE,
       NAV_FROM,NAV_UNTIL,ALMANAC,LEAP,NUM_KEYS };
static const char *const keys[NUM_KEYS]={"profile","start","duration_ms","receiver_m","prn_mask","channels",
    "elevation_deg","navigation_epoch","navigation_first_page","navigation_from","navigation_until","almanac_epoch","leap"};

static int fail(gnss_error *error,int code,size_t line,const char *message,const char *field)
{
    if(error) {
        *error=(gnss_error){.code=code,.line=line};
        snprintf(error->message,sizeof(error->message),"%s%s%s",message,*field?": ":"",field);
    }
    return code;
}

static char *trim(char *s)
{
    while(isspace((unsigned char)*s)) ++s;
    char *end=s+strlen(s);
    while(end>s && isspace((unsigned char)end[-1])) --end;
    *end='\0';
    return s;
}

static int numbers(const char *s,double *values,unsigned n)
{
    for(unsigned i=0;i<n;++i) {
        char *end;
        errno=0;
        values[i]=strtod(s,&end);
        if(end==s || errno || !isfinite(values[i])) return 0;
        while(isspace((unsigned char)*end)) ++end;
        if(*end!=(i+1==n?'\0':',')) return 0;
        s=end+1;
    }
    return 1;
}

static int epoch(const char *s,gnss_gps_time *time)
{
    double v[2];
    if(!numbers(s,v,2) || v[0]<0 || v[0]>1000000 || v[0]!=floor(v[0]) || v[1]<0 || v[1]>=604800)
        return 0;
    *time=(gnss_gps_time){.week=(int32_t)v[0],.tow=v[1]};
    return 1;
}

static int integer(const char *s,int base,uint32_t min,uint32_t max,uint32_t *out)
{
    if(!isdigit((unsigned char)*s)) return 0;
    char *end;
    errno=0;
    unsigned long long v=strtoull(s,&end,base);
    if(errno || *end || v<min || v>max) return 0;
    *out=(uint32_t)v;
    return 1;
}

static int value(struct scenario *s,unsigned key,const char *text)
{
    gnss_scene_config *c=&s->config;
    double v[3];
    uint32_t n;
    switch(key) {
    case PROFILE:
#ifdef E200_WEB12
        return !strcmp(text,"gps-rf-ab-1");
#else
        return !strcmp(text,"gps-v4-static-1");
#endif
    case START: return epoch(text,&c->start);
    case DURATION: return integer(text,10,1,1800000,&c->duration_ms);
    case RECEIVER: return numbers(text,c->receiver_m,3);
    case PRNS: return integer(text,0,1,UINT32_MAX,&c->allowed_prns);
    case CHANNELS:
#ifdef E200_WEB12
        if(!integer(text,10,8,12,&n) || (n&1u)) return 0;
#else
        if(!integer(text,10,1,8,&n)) return 0;
#endif
        c->max_channels=n;return 1;
    case ELEVATION:
        if(!numbers(text,v,1) || v[0]<-90 || v[0]>90) return 0;
        c->elevation_mask_rad=v[0]*(3.14159265358979323846/180.0);return 1;
    case NAV_EPOCH: return epoch(text,&c->navigation_epoch);
    case NAV_PAGE:
        if(!integer(text,10,1,25,&n)) return 0;
        c->first_page=n;return 1;
    case NAV_FROM: return epoch(text,&s->validity.start_time);
    case NAV_UNTIL: return epoch(text,&s->validity.end_time);
    case ALMANAC: return epoch(text,&s->almanac);
    case LEAP:
        if(!numbers(text,v,3) || v[0]<0 || v[0]>1000000 || v[1]<1 || v[1]>7 || v[2]<-128 || v[2]>127 ||
           v[0]!=floor(v[0]) || v[1]!=floor(v[1]) || v[2]!=floor(v[2])) return 0;
        s->leap_week=(int)v[0];s->leap_day=(int)v[1];s->leap_count=(int)v[2];return 1;
    default: return 0;
    }
}

static int read_scenario(const char *path,struct scenario *s,gnss_error *e)
{
    FILE *f=fopen(path,"rb");
    if(!f) return fail(e,GNSS_E_IO,0,"Cannot open static scenario",path);
    unsigned seen=0;
    size_t line=0;
    int rc=0;
    char buf[256];
    for(;;) {
        size_t n=0;
        int ch;
        while((ch=fgetc(f))!=EOF && ch!='\n') {
            if(!ch || n+1==sizeof(buf)) {
                rc=fail(e,GNSS_E_FORMAT,line+1,"Invalid or oversized scenario line","");
                goto end;
            }
            buf[n++]=(char)ch;
        }
        if(ch==EOF && !n) break;
        buf[n]='\0';
        ++line;
        char *key=trim(buf);
        if(!*key || *key=='#') continue;
        char *sep=strchr(key,'=');
        if(!sep) {rc=fail(e,GNSS_E_FORMAT,line,"Expected key=value",key);goto end;}
        *sep='\0';key=trim(key);
        unsigned id=0;
        while(id<NUM_KEYS && strcmp(keys[id],key)) ++id;
        if(id==NUM_KEYS) {rc=fail(e,GNSS_E_FORMAT,line,"Unknown scenario field",key);goto end;}
        if(seen&(1u<<id)) {rc=fail(e,GNSS_E_FORMAT,line,"Found duplicate scenario field",key);goto end;}
        if(!value(s,id,trim(sep+1))) {rc=fail(e,GNSS_E_FORMAT,line,"Invalid scenario field",key);goto end;}
        seen|=1u<<id;
    }
    if(ferror(f)) rc=fail(e,GNSS_E_IO,line,"Cannot read static scenario",path);
    for(unsigned id=0;!rc && id<NUM_KEYS;++id)
        if(!(seen&(1u<<id))) rc=fail(e,GNSS_E_MISSING,line,"Missing scenario field",keys[id]);
end:
    fclose(f);
    return rc;
}

static int open_scene(const char *rinex,const struct scenario *s,gnss_scene **out,
                      gnss_scene_config *settings,unsigned minimum_channels,const gnss_scene_waypoint *path,unsigned points,gnss_error *e)
{
    gnss_rinex_table table={0};
    int rc=gnss_rinex_read(rinex,&table,e);
    if(rc) return rc;
    const unsigned required=GNSS_RINEX_ALPHA|GNSS_RINEX_BETA|GNSS_RINEX_UTC|GNSS_RINEX_LEAP;
    if((table.header.present & required)!=required) {
        gnss_rinex_free(&table);
        return fail(e,GNSS_E_MISSING,0,"Static scene needs RINEX ionosphere, UTC and leap fields",rinex);
    }
    gnss_almanac_set alm={.epoch=s->almanac};
    gnss_iono_utc utc=table.header.iono_utc;
    utc.leap_week=s->leap_week;utc.dn=s->leap_day;utc.delta_tlsf=s->leap_count;
    gnss_page_bank pages;
    gnss_scene *scene=NULL;
    gnss_scene_config cfg=s->config;
    gnss_iono_utc broadcast;
    rc=gnss_nav_build_pages(&alm,&utc,&s->validity,&pages,NULL,&broadcast,e);
    if(!rc) rc=gnss_nav_complete_simulation_pages(&pages,"GPS SIM TEST",e);
    if(!rc) {
        memcpy(cfg.atmosphere.gps_alpha,broadcast.alpha,sizeof(broadcast.alpha));
        memcpy(cfg.atmosphere.gps_beta,broadcast.beta,sizeof(broadcast.beta));
        rc=points?gnss_scene_open_track(&table,&pages,&cfg,path,points,&scene,e):
            gnss_scene_open(&table,&pages,&cfg,&scene,e);
    }
    gnss_rinex_free(&table);
    gnss_scene_info info;
    if(!rc) rc=gnss_scene_get_info(scene,&info,e);
    if(!rc && info.channels<minimum_channels) {
        const int extended_track=points && cfg.continuous && path[points-1].time_s>cfg.duration_ms/1000.;
        rc=fail(e,extended_track?GNSS_E_STALE:GNSS_E_RANGE,0,"Scene does not contain the requested channels","");
    }
    if(!rc) {
        gnss_scene_epoch checked;
        rc=gnss_scene_epoch_at(scene,0,&checked,e);
        if(!rc) rc=gnss_scene_epoch_at(scene,(uint64_t)cfg.duration_ms*cfg.sample_rate_hz/1000-1,&checked,e);
    }
    if(rc) {gnss_scene_free(scene);return rc;}
    *out=scene;*settings=cfg;settings->max_channels=info.channels;
    return 0;
}

int gnss_e200_static_scene_open(const char *rinex,const char *path,gnss_scene **out,
    gnss_scene_config *settings,gnss_error *e)
{
    struct scenario s={.config={.sample_rate_hz=7680000,.navigation={.aodo=31}}};
#ifdef E200_WEB12
    s.config.navigation.page_policy=GNSS_LNAV_PAGES_WEEK_ALIGNED;
    s.config.atmosphere.models=GNSS_PROPAGATION_NOMINAL;
#endif
    int rc=read_scenario(path,&s,e);
    return rc?rc:open_scene(rinex,&s,out,settings,s.config.max_channels,NULL,0,e);
}

static int wgs84(double lat,double lon,double height,double out[3])
{
    return tx_wgs84(lat,lon,height,out);
}

static int web_scene_open(const char *rinex,double lat,double lon,double height,unsigned seconds,int tx,
    unsigned models,gnss_web_gps_start start,const gnss_gps_time *recent,const gnss_scene_waypoint *path,unsigned points,unsigned continuous,
    gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    const double rad=3.14159265358979323846/180.0;
    double tow=tx?519240:518418;
    unsigned page_policy=GNSS_LNAV_PAGES_EXPLICIT,min_seconds=1;
    switch(start) {
    case GNSS_WEB_GPS_START_LEGACY: break;
    case GNSS_WEB_GPS_START_LNAV_LEAD12: tow=519228;break;
    /* The unshifted page occupies 519528..519534 in satellite signal time.
     * Allow a further second to cover signal transit to the receiver. */
    case GNSS_WEB_GPS_START_WEEK_PAGE30:
        tow=519498;page_policy=GNSS_LNAV_PAGES_WEEK_ALIGNED;min_seconds=37;break;
    case GNSS_WEB_GPS_START_WEEK_PAGE60:
        tow=519468;page_policy=GNSS_LNAV_PAGES_WEEK_ALIGNED;min_seconds=67;break;
    default: return fail(e,GNSS_E_RANGE,0,"Invalid static GPS start profile","");
    }
    struct scenario s={.config={.sample_rate_hz=7680000,.navigation={.aodo=31},
        .start={2190,tow},.duration_ms=seconds*1000,.allowed_prns=UINT32_MAX,.continuous=continuous,
        .atmosphere={.models=models},
        .max_channels=tx?8u:4u,.elevation_mask_rad=5*rad,.navigation_epoch={2190,518400},.first_page=1},
        .validity={.start_time={2190,500000},.end_time={2191,100000}},
        .almanac={2190,516096},.leap_week=2191,.leap_day=1,.leap_count=18};
    s.config.navigation.page_policy=(uint8_t)page_policy;
    if(recent) {
        if(!tx || recent->week<1 || recent->week>999999 || !isfinite(recent->tow) ||
           recent->tow<0 || recent->tow>=604800 || fmod(recent->tow,6)!=0)
            return fail(e,GNSS_E_RANGE,0,"Invalid recent GPS epoch","");
        int32_t week=recent->week;
        s.config.start=*recent;
        s.config.max_channels=12;
        s.config.navigation.page_policy=GNSS_LNAV_PAGES_WEEK_ALIGNED;
        s.validity=(gnss_interval){{week-1,0},{week+1,0}};
        s.almanac=(gnss_gps_time){week,floor(recent->tow/4096)*4096};
        s.leap_week=week+1;
        s.leap_day=1;
    }
    if(seconds<min_seconds) return fail(e,GNSS_E_RANGE,0,"Duration does not cover selected GPS start profile","");
#ifdef E200_WEB12
    if(tx) s.config.max_channels=12;
#endif
    if(models>GNSS_PROPAGATION_NOMINAL || seconds>(tx?E200_TX_MAX_SECONDS:60u) || !wgs84(lat,lon,height,s.config.receiver_m))
        return fail(e,GNSS_E_RANGE,0,"Invalid static web scene","");
    return open_scene(rinex,&s,out,settings,4,path,points,e);
}

int gnss_e200_web_scene_open(const char *rinex,double lat,double lon,double height,unsigned seconds,
    gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    return web_scene_open(rinex,lat,lon,height,seconds,0,GNSS_PROPAGATION_VACUUM,GNSS_WEB_GPS_START_LEGACY,NULL,NULL,0,0,out,settings,e);
}

int gnss_e200_web_tx_scene_open(const char *rinex,double lat,double lon,double height,unsigned seconds,
    gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    gnss_e200_web_waypoint point={lat,lon,height};
    return gnss_e200_web_tx_open_profile(rinex,&point,1,seconds,GNSS_PROPAGATION_NOMINAL,out,settings,e);
}

int gnss_e200_web_tx_track_open(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    if(count<2) return fail(e,GNSS_E_RANGE,0,"Invalid track count or duration","");
    return gnss_e200_web_tx_open_profile(rinex,waypoints,count,seconds,GNSS_PROPAGATION_NOMINAL,out,settings,e);
}

int gnss_e200_web_tx_open_profile(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,unsigned models,gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    return gnss_e200_web_tx_open_with_start(rinex,waypoints,count,seconds,models,GNSS_WEB_GPS_START_LEGACY,
        out,settings,e);
}

static int web_tx_open(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,unsigned models,gnss_web_gps_start start,const gnss_gps_time *recent,unsigned continuous,
    gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    bool auto_track=false;
#ifdef E200_WEB12
    auto_track=count>1 && continuous && !seconds;
#endif
    if(!waypoints || !count || count>GNSS_SCENE_MAX_WAYPOINTS ||
       (count>1 && seconds<60 && !auto_track) || seconds>E200_TX_MAX_SECONDS)
        return fail(e,GNSS_E_RANGE,0,"Invalid route count or duration","");
    if(start!=GNSS_WEB_GPS_START_LEGACY && count!=1)
        return fail(e,GNSS_E_RANGE,0,"Invalid start profile for web TX scene","");
    if(count==1) {
        if(continuous) seconds=1; /* Validate startup coverage and extend LNAV as needed. */
        return web_scene_open(rinex,waypoints[0].lat,waypoints[0].lon,waypoints[0].height_m,seconds,1,
            models,start,recent,NULL,0,continuous,out,settings,e);
    }
    gnss_scene_waypoint path[GNSS_SCENE_MAX_WAYPOINTS];
#ifdef E200_WEB12
    if(auto_track) {
        struct tx_point points[TX_MAX_POINTS];
        struct tx_track_plan plan;
        _Static_assert(TX_MAX_POINTS == GNSS_SCENE_MAX_WAYPOINTS,"Web and scene track bounds must match");
        for(unsigned i=0;i<count;++i)
            points[i]=(struct tx_point){waypoints[i].lat,waypoints[i].lon,waypoints[i].height_m};
        if(!tx_plan_track(points,count,&plan))
            return fail(e,GNSS_E_RANGE,0,"Track needs distinct valid waypoints","");
        for(unsigned i=0;i<plan.points;++i) {
            path[i].time_s=plan.arrival[i];
            memcpy(path[i].position_m,plan.position[i],sizeof(path[i].position_m));
        }
        /* Only bootstrap LNAV here. The scene checks coverage through the
         * route end and builds navigation frames as playback advances. */
        return web_scene_open(rinex,waypoints[0].lat,waypoints[0].lon,waypoints[0].height_m,1,1,
            models,start,recent,path,plan.points,continuous,out,settings,e);
    }
#endif
    double weights[GNSS_SCENE_MAX_WAYPOINTS]={0}, total=0;
    for(unsigned i=0;i<count;++i) {
        if(!wgs84(waypoints[i].lat,waypoints[i].lon,waypoints[i].height_m,path[i].position_m))
            return fail(e,GNSS_E_RANGE,0,"Invalid track coordinate","");
        if(i) {
            double *a=path[i-1].position_m,*b=path[i].position_m;
            weights[i]=sqrt(hypot(hypot(b[0]-a[0],b[1]-a[1]),b[2]-a[2]));
            total+=weights[i];
        }
    }
    if(total<.1) return fail(e,GNSS_E_RANGE,0,"Track does not move","");
    path[0].time_s=45;
    for(unsigned i=1;i<count;++i) path[i].time_s=path[i-1].time_s+(seconds-50)*weights[i]/total;
    return web_scene_open(rinex,waypoints[0].lat,waypoints[0].lon,waypoints[0].height_m,seconds,1,
        models,start,recent,path,count,continuous,out,settings,e);
}

int gnss_e200_web_tx_open_with_start(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,unsigned models,gnss_web_gps_start start,gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    return web_tx_open(rinex,waypoints,count,seconds,models,start,NULL,0,out,settings,e);
}

int gnss_e200_web_tx_open_recent(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned seconds,gnss_gps_time epoch,gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    return web_tx_open(rinex,waypoints,count,seconds,GNSS_PROPAGATION_NOMINAL,
        GNSS_WEB_GPS_START_LEGACY,&epoch,0,out,settings,e);
}

int gnss_e200_web_tx_open_continuous(const char *rinex,const gnss_e200_web_waypoint *waypoints,unsigned count,
    unsigned route_seconds,const gnss_gps_time *epoch,gnss_scene **out,gnss_scene_config *settings,gnss_error *e)
{
    return web_tx_open(rinex,waypoints,count,route_seconds,GNSS_PROPAGATION_NOMINAL,
        GNSS_WEB_GPS_START_LEGACY,epoch,1,out,settings,e);
}
