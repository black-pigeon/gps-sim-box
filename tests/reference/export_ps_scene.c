/* Deterministic historical verification export, never a hardware entry point. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "gnss_scene.h"
static void check(int rc,gnss_error e) {if(rc) {fprintf(stderr,"%s\n",e.message);exit(1);}}
static void vector(const double v[3]) {printf("[%.17g,%.17g,%.17g]",v[0],v[1],v[2]);}
static void time_json(gnss_gps_time t) {printf("{\"week\":%d,\"tow\":%.17g}",t.week,t.tow);}
static void eph_json(const gnss_ephemeris *e)
{
#define I(name) printf("\"" #name "\":%d,",e->name)
#define D(name) printf("\"" #name "\":%.17g,",e->name)
    putchar('{');I(svid);I(week);I(toc_week);I(iode);I(iodc);I(code_l2);I(l2_pflag);I(health);
    D(toe);D(toc);D(tgd);D(af0);D(af1);D(af2);D(crs);D(deltan);D(m0);D(cuc);D(ecc);D(cus);D(sqrta);
    D(cic);D(omg0);D(cis);D(inc0);D(crc);D(aop);D(omgdot);D(idot);printf("\"ura\":%.17g}",e->ura);
#undef I
#undef D
}
int main(int argc,char **argv)
{
    if(argc!=2) return 1;
    gnss_error e={0};int rc;gnss_rinex_table table={0};
    rc=gnss_rinex_read(argv[1],&table,&e);check(rc,e);
    gnss_almanac_set alm={.epoch={2190,516096}};gnss_iono_utc utc=table.header.iono_utc;
    utc.leap_week=2191;utc.dn=1;utc.delta_tlsf=18;
    gnss_interval validity={{2190,500000},{2191,100000}};gnss_page_bank bank;
    rc=gnss_nav_build_pages(&alm,&utc,&validity,&bank,NULL,NULL,&e);check(rc,e);
    rc=gnss_nav_complete_simulation_pages(&bank,"GPS SIM TEST",&e);check(rc,e);
    printf("{\"schema\":1,\"cases\":[");
    for(int which=0;which<3;++which) {
        gnss_scene_config cfg={.start={2190,518400},.duration_ms=1800000,.sample_rate_hz=7680000,
            .receiver_m={6378137,0,0},.allowed_prns=UINT32_MAX,.max_channels=8,
            .elevation_mask_rad=5*3.14159265358979323846/180,
            .navigation_epoch={2190,518400},.first_page=1,.navigation={.aodo=31}};
        if(which==1) {cfg.duration_ms=60000;cfg.velocity_mps[0]=20;cfg.velocity_mps[1]=-15;cfg.velocity_mps[2]=3;}
        if(which==2) {
            cfg.start.tow=604799.5;cfg.navigation_epoch.tow=604770;cfg.duration_ms=60000;
            for(size_t k=0;k<table.count;++k) table.records[k].toe=table.records[k].toc=604768;
        }
        gnss_scene *scene=NULL;gnss_scene_info info;
        rc=gnss_scene_open(&table,&bank,&cfg,&scene,&e);check(rc,e);
        rc=gnss_scene_get_info(scene,&info,&e);check(rc,e);
        printf("%s{\"name\":\"%s\",\"start\":",which?",":"",which==0?"static_30min":which==1?"moving_60s":"week_crossing_60s");
        time_json(cfg.start);printf(",\"navigation_epoch\":");time_json(cfg.navigation_epoch);
        printf(",\"duration_ms\":%u,\"sample_rate_hz\":%u,\"sample_count\":%llu,\"receiver_m\":",cfg.duration_ms,cfg.sample_rate_hz,(unsigned long long)info.sample_count);
        vector(cfg.receiver_m);printf(",\"velocity_mps\":");vector(cfg.velocity_mps);
        printf(",\"channels\":[");
        for(unsigned ch=0;ch<info.channels;++ch) {
            printf("%s{\"ephemeris\":",ch?",":"");eph_json(&info.ephemerides[ch]);
            printf(",\"elevation\":%.17g,\"navigation_start\":",info.initial_elevation_rad[ch]);time_json(info.navigation_start[ch]);
            printf(",\"navigation_end\":");time_json(info.navigation_end[ch]);printf(",\"first_page\":%u}",info.first_page[ch]);
        }
        printf("],\"epochs\":[");
        uint64_t step=(uint64_t)cfg.sample_rate_hz*(which==0?10:5),sample=0;
        for(unsigned index=0;;++index) {
            gnss_scene_epoch ep;rc=gnss_scene_epoch_at(scene,sample,&ep,&e);check(rc,e);
            printf("%s{\"sample\":%llu,\"receive_time\":",index?",":"",(unsigned long long)sample);time_json(ep.receive_time);printf(",\"channels\":[");
            for(unsigned ch=0;ch<ep.channels;++ch) {
                gnss_channel_epoch *v=&ep.channel[ch];
                printf("%s{\"svid\":%d,\"pseudorange_m\":%.17g,\"rate_mps\":%.17g,\"doppler_hz\":%.17g,\"code_hz\":%.17g,\"carrier_phase\":%.17g,\"signal_time\":",ch?",":"",v->svid,v->range.pseudorange_m,v->range.pseudorange_rate_mps,v->range.doppler_hz,v->range.code_hz,v->carrier_phase_cycles);
                time_json(v->range.signal_time);printf(",\"bit_index\":%llu,\"code_epoch\":%llu,\"sign\":%d,\"code_phase\":%.17g}",(unsigned long long)v->phase.bit_index,(unsigned long long)v->phase.code_epoch,v->phase.sign,v->phase.code_phase_chips);
            }
            printf("]}");if(sample==info.sample_count-1) break;
            sample+=step;if(sample>=info.sample_count) sample=info.sample_count-1;
        }
        printf("],\"event_blocks\":[");
        for(unsigned ch=0;ch<info.channels;++ch) {
            gnss_symbol_event events[64];size_t count;
            uint64_t first=which==2?0:(info.sample_count-(uint64_t)cfg.sample_rate_hz);
            rc=gnss_scene_symbol_events(scene,ch,first,cfg.sample_rate_hz,events,64,&count,&e);check(rc,e);
            printf("%s{\"channel\":%u,\"first\":%llu,\"events\":[",ch?",":"",ch+1,(unsigned long long)first);
            for(size_t k=0;k<count;++k) printf("%s[%llu,%llu,%d]",k?",":"",(unsigned long long)events[k].sample,(unsigned long long)events[k].bit_index,events[k].sign);
            printf("]}");
        }
        printf("]}");gnss_scene_free(scene);
    }
    printf("]}\n");gnss_rinex_free(&table);return ferror(stdout)?1:0;
}
