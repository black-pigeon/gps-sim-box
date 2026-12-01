#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gnss_scene.h"
int main(int argc,char **argv)
{
    assert(argc==2);gnss_error error;gnss_rinex_table table={0};
    assert(!gnss_rinex_read(argv[1],&table,&error));
    gnss_page_bank bank;gnss_almanac_set alm={.epoch={2190,516096}};
    gnss_iono_utc utc=table.header.iono_utc;utc.leap_week=2191;utc.dn=1;utc.delta_tlsf=18;
    gnss_interval valid={{2190,500000},{2191,100000}};
    assert(!gnss_nav_build_pages(&alm,&utc,&valid,&bank,NULL,NULL,&error));
    assert(!gnss_nav_complete_simulation_pages(&bank,"GPS SIM TEST",&error));
    gnss_scene_config cfg={.start={2190,518400},.duration_ms=1800000,.sample_rate_hz=7680000,
        .receiver_m={6378137,0,0},.allowed_prns=UINT32_MAX,.max_channels=8,
        .elevation_mask_rad=5*3.14159265358979323846/180,
        .navigation_epoch={2190,518400},.first_page=1,.navigation={.aodo=31}};
    gnss_scene *scene=NULL;
    assert(!gnss_scene_open(&table,&bank,&cfg,&scene,&error));
    gnss_scene_info info;assert(!gnss_scene_get_info(scene,&info,&error));
    assert(info.channels>0 && info.channels<=8 && info.sample_count==13824000000ULL);
    for(unsigned k=1;k<info.channels;++k) assert(info.initial_elevation_rad[k]<=info.initial_elevation_rad[k-1]);
    gnss_scene_epoch ep;
    for(uint64_t n=0;n<info.sample_count;n+=768000) {
        assert(!gnss_scene_epoch_at(scene,n,&ep,&error));
        assert(ep.sample==n && ep.channels==info.channels);
        for(unsigned k=0;k<ep.channels;++k) {
            assert(ep.channel[k].svid==info.svid[k]);
            assert(ep.channel[k].phase.code_phase_chips>=0 && ep.channel[k].phase.code_phase_chips<1023);
            assert(ep.channel[k].carrier_phase_cycles>=0 && ep.channel[k].carrier_phase_cycles<1);
        }
    }
    assert(!gnss_scene_epoch_at(scene,info.sample_count-1,&ep,&error));
    gnss_scene_epoch before=ep;
    assert(gnss_scene_epoch_at(scene,info.sample_count,&ep,&error)==GNSS_E_STALE);
    assert(!memcmp(&before,&ep,sizeof(ep)));
    gnss_symbol_event events[64];size_t count=0;
    assert(!gnss_scene_symbol_events(scene,0,0,7680000,events,64,&count,&error));
    assert(count>=50 && count<=52 && events[0].sample==0);
    for(size_t k=1;k<count;++k) {
        assert(events[k].sample>events[k-1].sample);
        assert(!gnss_scene_epoch_at(scene,events[k].sample,&ep,&error));
        assert(ep.channel[0].phase.bit_index==events[k].bit_index && ep.channel[0].phase.sign==events[k].sign);
        assert(!gnss_scene_epoch_at(scene,events[k].sample-1,&ep,&error));
        assert(ep.channel[0].phase.bit_index+1==events[k].bit_index);
    }
    size_t saved_count=count;gnss_symbol_event saved=events[0];
    assert(gnss_scene_symbol_events(scene,0,0,7680000,events,1,&count,&error)==GNSS_E_CAPACITY);
    assert(count==saved_count && !memcmp(&saved,events,sizeof(saved)));
    gnss_symbol_event left[32],right[32];size_t nl,nr;
    assert(!gnss_scene_symbol_events(scene,0,0,3840000,left,32,&nl,&error));
    assert(!gnss_scene_symbol_events(scene,0,3840000,3840000,right,32,&nr,&error));
    for(size_t k=1;k<nl;++k) assert(left[k].sample==events[k].sample);
    for(size_t k=1;k<nr;++k) {
        int found=0;for(size_t j=1;j<count;++j) if(right[k].sample==events[j].sample) found=1;
        assert(found);
    }
    gnss_scene_free(scene);scene=NULL;
    cfg.start.week+=1;cfg.navigation_epoch.week+=1;
    assert(gnss_scene_open(&table,&bank,&cfg,&scene,&error)==GNSS_E_MISSING && !scene);
    gnss_ephemeris crossing=info.ephemerides[0];crossing.toe=crossing.toc=604768;
    gnss_rinex_table cross_table={.records=&crossing,.count=1};
    cfg.start=(gnss_gps_time){2190,604799.99};cfg.navigation_epoch=(gnss_gps_time){2190,604770};
    cfg.first_page=24;cfg.duration_ms=40;cfg.sample_rate_hz=100000000;
    cfg.elevation_mask_rad=-3.14159265358979323846/2;
    assert(!gnss_scene_open(&cross_table,&bank,&cfg,&scene,&error));
    assert(!gnss_scene_epoch_at(scene,3999999,&ep,&error) && ep.receive_time.week==2191);
    assert(!gnss_scene_symbol_events(scene,0,0,4000000,events,64,&count,&error));
    assert(count==3);
    for(size_t k=1;k<count;++k) {
        assert(!gnss_scene_epoch_at(scene,events[k].sample,&ep,&error));
        assert(ep.channel[0].phase.bit_index==events[k].bit_index);
        assert(!gnss_scene_epoch_at(scene,events[k].sample-1,&ep,&error));
        assert(ep.channel[0].phase.bit_index+1==events[k].bit_index);
    }
    gnss_scene_free(scene);scene=NULL;
    /* A long, high-rate moving window can put the interpolated probe outside
     * the useful bracket. Every event must still be the first exact sample. */
    cfg.duration_ms=10000;cfg.velocity_mps[1]=900;
    cfg.atmosphere.models=GNSS_PROPAGATION_NOMINAL;
    memcpy(cfg.atmosphere.gps_alpha,utc.alpha,sizeof(utc.alpha));
    memcpy(cfg.atmosphere.gps_beta,utc.beta,sizeof(utc.beta));
    assert(!gnss_scene_open(&cross_table,&bank,&cfg,&scene,&error));
    gnss_symbol_event long_events[512];
    assert(!gnss_scene_symbol_events(scene,0,0,1000000000,long_events,512,&count,&error));
    assert(count>=500 && count<=502 && long_events[0].sample==0);
    for(size_t k=1;k<count;++k) {
        uint64_t at=long_events[k].sample;
        assert(at>long_events[k-1].sample && at<1000000000);
        assert(long_events[k].bit_index==long_events[k-1].bit_index+1);
        assert(!gnss_scene_epoch_at(scene,at,&ep,&error));
        assert(ep.channel[0].phase.bit_index==long_events[k].bit_index
            && ep.channel[0].phase.sign==long_events[k].sign);
        assert(!gnss_scene_epoch_at(scene,at-1,&ep,&error));
        assert(ep.channel[0].phase.bit_index+1==long_events[k].bit_index);
    }
    gnss_scene_free(scene);scene=NULL;
    cfg.velocity_mps[1]=0;cfg.atmosphere=(gnss_atmosphere){0};
    /* Select the closest healthy record before applying the elevation mask.
     * Do not fall back to an older orbit just because it is above the mask. */
    gnss_ephemeris pair[2]={
        {.svid=1,.week=2190,.toc_week=2190,.toe=576,.toc=576,.code_l2=1,
         .ura=2.4,.sqrta=5153.5,.omg0=7.2921151467e-5*608},
        {.svid=1,.week=2190,.toc_week=2190,.toe=608,.toc=608,.code_l2=1,
         .ura=2.4,.sqrta=5153.5,.omg0=7.2921151467e-5*608,.m0=-3.14}};
    gnss_rinex_table synthetic={.records=pair,.count=2};
    cfg.start=(gnss_gps_time){2190,608};cfg.navigation_epoch=(gnss_gps_time){2190,600};cfg.duration_ms=1000;
    cfg.sample_rate_hz=7680000;cfg.elevation_mask_rad=5*3.14159265358979323846/180;
    bank.validity.start_time=(gnss_gps_time){2190,0};
    int selection=gnss_scene_open(&synthetic,&bank,&cfg,&scene,&error);
    if(selection!=GNSS_E_MISSING) fprintf(stderr,"selection=%d %s\n",selection,error.message);
    assert(selection==GNSS_E_MISSING && !scene);
    gnss_rinex_free(&table);
    puts("PS scene, 30-minute epochs, exclusive horizon and symbol events passed");return 0;
}
