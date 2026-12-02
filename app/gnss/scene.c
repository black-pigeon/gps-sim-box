#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "scene_internal.h"
#include "navigation_internal.h"
static double length(const double v[3]) {return hypot(hypot(v[0],v[1]),v[2]);}
static double elevation(const double rx[3],const double satellite[3])
{
    const double ecc2=6.6943799901413165e-3;
    double radius=hypot(rx[0],rx[1]),lat=atan2(rx[2],radius*(1-ecc2)),lon=atan2(rx[1],rx[0]);
    for(int k=0;k<12;++k) {
        double sinlat=sin(lat),n=6378137./sqrt(1-ecc2*sinlat*sinlat);
        lat=atan2(rx[2]+ecc2*n*sinlat,radius);
    }
    double v[3];for(int k=0;k<3;++k) v[k]=satellite[k]-rx[k];
    double dot=v[0]*cos(lat)*cos(lon)+v[1]*cos(lat)*sin(lon)+v[2]*sin(lat);
    return asin(fmax(-1,fmin(1,dot/length(v))));
}
void gnss_scene_free(gnss_scene *s)
{
    if(s) {for(unsigned k=0;k<12;++k) free(s->words[k]);free(s->extension);free(s);}
}
static void receiver_at(const gnss_scene_config *cfg,const gnss_scene_waypoint *path,unsigned points,
    double seconds,double rx[3],double velocity[3])
{
    if(!points) {
        for(unsigned k=0;k<3;++k) {
            velocity[k]=cfg->velocity_mps[k];
            rx[k]=cfg->receiver_m[k]+velocity[k]*seconds;
        }
        return;
    }
    unsigned end=1;
    while(end<points && seconds>=path[end].time_s) ++end;
    if(seconds<=path[0].time_s || end==points) {
        memcpy(rx,path[end==points?points-1:0].position_m,3*sizeof(*rx));
        memset(velocity,0,3*sizeof(*velocity));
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
        velocity[k]=rate*d;
    }
}

static int navigation_window(const gnss_ephemeris *q,const gnss_scene_config *cfg,
    const gnss_scene_waypoint *path,unsigned points,gnss_gps_time *start,unsigned *frames,double *el,gnss_error *error)
{
    gnss_range_result first,last;gnss_gps_time end;double rx[3];int rc;
    double duration=cfg->duration_ms/1000.;
    double rx0[3],v0[3],v1[3];
    receiver_at(cfg,path,points,0,rx0,v0);
    receiver_at(cfg,path,points,duration,rx,v1);
    if((rc=gnss_gps_time_add(cfg->start,duration,&end,error))
       || (rc=gnss_range_at_with_atmosphere(q,cfg->start,rx0,v0,&cfg->atmosphere,&first,error))
       || (rc=gnss_range_at(q,end,rx,v1,&last,error))) return rc;
    *start=first.signal_time;start->tow=floor(start->tow/30)*30;
    double span=gnss_time_delta(last.signal_time,*start);
    if(gnss_time_delta(last.signal_time,first.signal_time)<=0 || span<0 || span>=7200)
        return gnss_fail(error,GNSS_E_RANGE,0,"Invalid navigation window");
    *frames=(unsigned)floor(span/30)+1;
    gnss_gps_time nav_end;
    if(*frames<1 || *frames>240) return gnss_fail(error,GNSS_E_RANGE,0,"Navigation window too long");
    if((rc=gnss_gps_time_add(*start,*frames*30,&nav_end,error))
       || (rc=gnss_eph_age(q,*start,error)) || (rc=gnss_eph_age(q,nav_end,error))) return rc;
    *el=elevation(rx0,first.satellite_rx_frame_m);return 0;
}
static int open(const gnss_rinex_table *table,const gnss_page_bank *pages,
    const gnss_scene_config *cfg,const gnss_scene_waypoint *path,unsigned points,gnss_scene **out,gnss_error *error)
{
    if(!table || !pages || !cfg || !out || !table->records || !table->count || table->count>100000
       || !gnss_time_valid(cfg->start) || cfg->navigation.page_policy>GNSS_LNAV_PAGES_WEEK_ALIGNED
       || (cfg->navigation.page_policy==GNSS_LNAV_PAGES_EXPLICIT &&
           (!gnss_time_valid(cfg->navigation_epoch) || fmod(cfg->navigation_epoch.tow,30) ||
            cfg->first_page<1 || cfg->first_page>25))
       || cfg->continuous>1 || !cfg->duration_ms || cfg->duration_ms>3600000
       || cfg->sample_rate_hz<1000 || cfg->sample_rate_hz>100000000
       || ((uint64_t)cfg->duration_ms*cfg->sample_rate_hz)%1000 || !cfg->allowed_prns
       || cfg->max_channels<1 || cfg->max_channels>12 || !isfinite(cfg->elevation_mask_rad)
       || cfg->elevation_mask_rad < -GNSS_PI/2 || cfg->elevation_mask_rad>GNSS_PI/2
       || cfg->navigation.fit_flag>1 || cfg->navigation.aodo>31 || cfg->navigation.alert>1
       || cfg->navigation.anti_spoof>1 || cfg->navigation.integrity>1)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid fixed GPS scene configuration");
    for(int k=0;k<3;++k) if(!isfinite(cfg->receiver_m[k]) || !isfinite(cfg->velocity_mps[k]))
        return gnss_fail(error,GNSS_E_RANGE,0,"Nonfinite receiver trajectory");
    if(length(cfg->receiver_m)<1e6 || length(cfg->receiver_m)>1e8 || length(cfg->velocity_mps)>1000)
        return gnss_fail(error,GNSS_E_RANGE,0,"Receiver trajectory outside supported envelope");
    if(points && (!path || points<2 || points>GNSS_SCENE_MAX_WAYPOINTS))
        return gnss_fail(error,GNSS_E_RANGE,0,"Wrong waypoint count");
    for(unsigned i=0;i<points;++i) {
        const double time=path[i].time_s, r=length(path[i].position_m);
        if(!isfinite(time) || time<0 || (!cfg->continuous && time>cfg->duration_ms/1000.) ||
           !isfinite(r) || r<1e6 || r>1e8)
            return gnss_fail(error,GNSS_E_RANGE,0,"Waypoint outside supported time or position");
        if(i) {
            double d[3];for(unsigned k=0;k<3;++k) d[k]=path[i].position_m[k]-path[i-1].position_m[k];
            double duration=time-path[i-1].time_s, metres=length(d);
            if(duration<1 || metres<.01 || 1.875*metres/duration>55 || 6*metres/(duration*duration)>15)
                return gnss_fail(error,GNSS_E_RANGE,0,"Waypoint segments exceed motion limits or repeat a position");
        }
    }
    /* Continuous tracks may extend past the initial LNAV frames. Keep
     * only records that can cover the route and its final navigation frame. */
    const int extended_track=points && cfg->continuous && path[points-1].time_s>cfg->duration_ms/1000.;
    gnss_gps_time track_end={0};
    if(extended_track && gnss_gps_time_add(cfg->start,path[points-1].time_s+35,&track_end,error))
        return gnss_fail(error,GNSS_E_RANGE,0,"Invalid track end time");
    typedef struct {gnss_ephemeris e;gnss_gps_time start;unsigned frames;double el,age;int valid;} candidate;
    candidate c[32]={0};
    for(size_t k=0;k<table->count;++k) {
        const gnss_ephemeris *raw=&table->records[k];
        if(raw->svid<1 || raw->svid>32 || !(cfg->allowed_prns&(1u<<(raw->svid-1))) || raw->health) continue;
        gnss_ephemeris q;gnss_gps_time start={0};unsigned frames=0;double el=0;
        if(gnss_eph_quantize(raw,&q,NULL) || (q.iode>=240 && !cfg->navigation.fit_flag)
           || navigation_window(&q,cfg,path,points,&start,&frames,&el,NULL)
           || (extended_track && gnss_eph_age(&q,track_end,NULL))) continue;
        double age=fabs(gnss_time_delta(cfg->start,(gnss_gps_time){q.week,q.toe}));candidate *slot=&c[q.svid-1];
        if(!slot->valid || age<slot->age) *slot=(candidate){q,start,frames,el,age,1};
    }
    gnss_scene *s=calloc(1,sizeof(*s));if(!s) return gnss_fail(error,GNSS_E_MEMORY,0,"Cannot allocate scene");
    s->points=points;
    if(points) memcpy(s->path,path,points*sizeof(*path));
    s->config=*cfg;s->info.sample_count=(uint64_t)cfg->duration_ms*cfg->sample_rate_hz/1000;
    int rc=0;
    if(cfg->continuous) {
        s->extension=calloc(1,sizeof(*s->extension));
        if(!s->extension) {rc=gnss_fail(error,GNSS_E_MEMORY,0,"Cannot allocate continuous scene navigation");goto fail;}
        s->extension->pages=*pages;
        s->info.sample_count=UINT64_MAX;
    }
    for(unsigned ch=0;ch<cfg->max_channels;++ch) {
        candidate *best=NULL;
        for(int k=0;k<32;++k) if(c[k].valid && c[k].el>=cfg->elevation_mask_rad
            && (!best || c[k].el>best->el)) best=&c[k];
        if(!best) break;
        size_t count=best->frames*50;
        s->words[ch]=malloc(count*sizeof(uint32_t));
        if(!s->words[ch]) {rc=gnss_fail(error,GNSS_E_MEMORY,0,"Cannot allocate scene navigation");goto fail;}
        unsigned first_page=0;
        if(cfg->navigation.page_policy==GNSS_LNAV_PAGES_EXPLICIT) {
            int64_t offset=(int64_t)llround(gnss_time_delta(best->start,cfg->navigation_epoch)/30);
            int page=(int)((cfg->first_page-1+offset)%25);if(page<0) page+=25;
            first_page=(unsigned)page+1;
        }
        if((rc=gnss_lnav_build_stream(&best->e,pages,best->start,&cfg->navigation,first_page,best->frames,
              0,s->words[ch],count,&s->navigation[ch],NULL,error))) goto fail;
        s->info.svid[ch]=best->e.svid;s->info.initial_elevation_rad[ch]=best->el;
        s->info.ephemerides[ch]=best->e;
        s->info.navigation_start[ch]=s->navigation[ch].start_time;
        s->info.navigation_end[ch]=s->navigation[ch].end_time;
        s->info.first_page[ch]=s->navigation[ch].first_page;
        ++s->info.channels;best->valid=0;
    }
    if(!s->info.channels) {
        rc=gnss_fail(error,extended_track?GNSS_E_STALE:GNSS_E_MISSING,0,
                     "No healthy GPS record covers scene and navigation window");
        goto fail;
    }
    *out=s;return gnss_fail(error,0,0,"");
fail:
    gnss_scene_free(s);return rc;
}
int gnss_scene_open(const gnss_rinex_table *table,const gnss_page_bank *pages,
    const gnss_scene_config *cfg,gnss_scene **out,gnss_error *error)
{
    return open(table,pages,cfg,NULL,0,out,error);
}
int gnss_scene_open_track(const gnss_rinex_table *table,const gnss_page_bank *pages,
    const gnss_scene_config *cfg,const gnss_scene_waypoint *path,unsigned points,gnss_scene **out,gnss_error *error)
{
    if(points<2) return gnss_fail(error,GNSS_E_RANGE,0,"Track needs at least two waypoints");
    return open(table,pages,cfg,path,points,out,error);
}
int gnss_scene_get_info(const gnss_scene *s,gnss_scene_info *out,gnss_error *error)
{
    if(!s || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing scene/info output");
    *out=s->info;return gnss_fail(error,0,0,"");
}
static int scene_lnav(const gnss_scene *s,unsigned ch,gnss_gps_time time,
    gnss_lnav_sample *out,gnss_error *error)
{
    const gnss_lnav_stream *initial=&s->navigation[ch];
    if(!s->extension || gnss_time_delta(time,initial->end_time)<0)
        return gnss_lnav_lookup(initial,time,out,error);
    gnss_gps_time start={time.week,floor(time.tow/30)*30};
    uint64_t frame=(uint64_t)llround(gnss_time_delta(start,initial->start_time)/30);
    unsigned slot=(unsigned)(frame%2);
    struct gnss_scene_extension *extension=s->extension;
    gnss_lnav_stream *cache=&extension->cache[ch][slot];
    if(!cache->words || gnss_time_delta(cache->start_time,start)!=0) {
        unsigned page=(unsigned)((initial->first_page-1+frame)%25)+1;
        /* Word 10 terminates each subframe with D29/D30 zero. */
        int rc=gnss_lnav_build_stream(&s->info.ephemerides[ch],&extension->pages,start,
            &s->config.navigation,page,1,0,extension->words[ch][slot],50,cache,NULL,error);
        if(rc) return rc;
    }
    int rc=gnss_lnav_lookup(cache,time,out,error);
    if(!rc) {out->bit_index+=1500*frame;out->code_epoch+=30000*frame;}
    return rc;
}
int gnss_scene_channel_at(const gnss_scene *s,unsigned ch,uint64_t sample,gnss_channel_epoch *out,gnss_error *error)
{
    if(sample>=s->info.sample_count) return gnss_fail(error,GNSS_E_STALE,0,"Sample outside scene horizon");
    double delta=(double)sample/s->config.sample_rate_hz;gnss_gps_time t;int rc;
    double rx[3],velocity[3];
    receiver_at(&s->config,s->path,s->points,delta,rx,velocity);
    gnss_channel_epoch ep={.svid=s->info.svid[ch]};
    if((rc=gnss_gps_time_add(s->config.start,delta,&t,error))
       || (rc=gnss_range_at_with_atmosphere(&s->info.ephemerides[ch],t,rx,velocity,&s->config.atmosphere,&ep.range,error))
       || (rc=scene_lnav(s,ch,ep.range.signal_time,&ep.phase,error))) return rc;
    double phase=-ep.range.carrier_range_m*1575.42e6/299792458.;ep.carrier_phase_cycles=phase-floor(phase);
    *out=ep;return 0;
}
int gnss_scene_symbol_at(const gnss_scene *s,unsigned ch,uint64_t sample,gnss_lnav_sample *out,gnss_error *error)
{
    /* The event search only needs code time, so omit the two rate probes. */
    double delta=(double)sample/s->config.sample_rate_hz;
    double rx[3],velocity[3];gnss_gps_time t,signal;int rc;
    receiver_at(&s->config,s->path,s->points,delta,rx,velocity);
    if((rc=gnss_gps_time_add(s->config.start,delta,&t,error))
       || (rc=gnss_signal_time_at(&s->info.ephemerides[ch],t,rx,&s->config.atmosphere,&signal,error))) return rc;
    return scene_lnav(s,ch,signal,out,error);
}
int gnss_scene_epoch_at(const gnss_scene *s,uint64_t sample,gnss_scene_epoch *out,gnss_error *error)
{
    if(!s || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing scene/epoch output");
    gnss_scene_epoch ep={.sample=sample,.channels=s->info.channels};int rc;
    if(sample>=s->info.sample_count) return gnss_fail(error,GNSS_E_STALE,0,"Sample outside scene horizon");
    if((rc=gnss_gps_time_add(s->config.start,(double)sample/s->config.sample_rate_hz,&ep.receive_time,error))) return rc;
    for(unsigned k=0;k<ep.channels;++k) if((rc=gnss_scene_channel_at(s,k,sample,&ep.channel[k],error))) return rc;
    *out=ep;return gnss_fail(error,0,0,"");
}
