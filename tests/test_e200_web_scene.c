#include <assert.h>
#include <math.h>
#include "static_scene.h"
#include "gnss_scene_wire.h"

int main(int argc,char **argv)
{
    assert(argc==2);
#ifdef E200_WEB12
    const unsigned tx_limit=12,shenzhen_channels=11,week_channels=10,max_duration_seconds=300;
#else
    const unsigned tx_limit=8,shenzhen_channels=8,week_channels=8,max_duration_seconds=120;
#endif
    gnss_scene *scene=NULL;
    gnss_scene_config settings;
    gnss_scene_info info;
    gnss_error error={0};
    assert(!gnss_e200_web_scene_open(argv[1],31.23,121.47,12,1,&scene,&settings,&error));
    assert(settings.start.week==2190 && settings.start.tow==518418);
    assert(settings.duration_ms==1000 && settings.max_channels==4);
    assert(fabs(settings.receiver_m[0]-(-2849790.212))<0.01);
    assert(fabs(settings.receiver_m[1]-4655905.284)<0.01);
    assert(fabs(settings.receiver_m[2]-3287731.455)<0.01);
    assert(!gnss_scene_get_info(scene,&info,&error) && info.sample_count==7680000);
    gnss_scene_free(scene);
    assert(gnss_e200_web_scene_open(argv[1],91,0,0,1,&scene,&settings,&error));
    assert(gnss_e200_web_scene_open(argv[1],0,0,0,61,&scene,&settings,&error));
    assert(!gnss_e200_web_tx_scene_open(argv[1],-33.8688,151.2093,25,120,&scene,&settings,&error));
    assert(settings.start.week==2190 && settings.start.tow==519240);
    assert(settings.duration_ms==120000 && settings.max_channels>=4 && settings.max_channels<=tx_limit);
    assert(!gnss_scene_get_info(scene,&info,&error) && info.sample_count==921600000);
    gnss_scene_epoch nominal;
    assert(!gnss_scene_epoch_at(scene,0,&nominal,&error));
    gnss_range_result vacuum;
    assert(!gnss_range_at(&info.ephemerides[0],nominal.receive_time,settings.receiver_m,settings.velocity_mps,&vacuum,&error));
    /* Physical delays enter code and carrier with the proper L1 signs. */
    const gnss_range_result *corrected=&nominal.channel[0].range;
    assert(corrected->troposphere_m>2.0 && corrected->ionosphere_m>0.5);
    double group=corrected->troposphere_m+corrected->ionosphere_m;
    assert(fabs(corrected->pseudorange_m-vacuum.pseudorange_m-group)<1e-7);
    assert(fabs(corrected->carrier_range_m-vacuum.pseudorange_m-corrected->troposphere_m+corrected->ionosphere_m)<1e-7);
    assert(corrected->signal_time.week==vacuum.signal_time.week);
    assert(fabs((vacuum.signal_time.tow-corrected->signal_time.tow)*299792458.-group)<0.04);
    gnss_scene_free(scene);
    const gnss_e200_web_waypoint site={-30,30,20};
    assert(!gnss_e200_web_tx_open_profile(argv[1],&site,1,120,GNSS_PROPAGATION_NOMINAL,&scene,&settings,&error));
    assert(!gnss_scene_epoch_at(scene,60ULL*7680000,&nominal,&error));
    assert(nominal.channel[0].svid==26 && nominal.channel[7].svid==27);
    // Independent reference at 2022-01-01 00:14:42 UTC, using the matching RINEX.
    assert(fabs(nominal.channel[0].range.ionosphere_m-1.533)<0.004);
    assert(fabs(nominal.channel[0].range.troposphere_m-2.507)<0.004);
    assert(fabs(nominal.channel[7].range.ionosphere_m-3.948)<0.004);
    assert(fabs(nominal.channel[7].range.troposphere_m-12.404)<0.004);
    gnss_scene_epoch earlier,later;
    assert(!gnss_scene_epoch_at(scene,60ULL*7680000-768000,&earlier,&error));
    assert(!gnss_scene_epoch_at(scene,60ULL*7680000+768000,&later,&error));
    const double c=299792458.,ca=1.023e6,l1=1575.42e6;
    for(unsigned i=0;i<nominal.channels;++i) {
        const gnss_range_result *r0=&earlier.channel[i].range,*r1=&later.channel[i].range,*rn=&nominal.channel[i].range;
        const double code_rate=ca-(r1->pseudorange_m-r0->pseudorange_m)*ca/(0.2*c);
        const double doppler=-(r1->carrier_range_m-r0->carrier_range_m)*l1/(0.2*c);
        assert(fabs(rn->code_hz-code_rate)<0.0001 && fabs(rn->doppler_hz-doppler)<0.001);
    }
    gnss_scene_free(scene);
    assert(!gnss_e200_web_tx_open_profile(argv[1],&site,1,120,GNSS_PROPAGATION_VACUUM,&scene,&settings,&error));
    assert(!gnss_scene_epoch_at(scene,60ULL*7680000,&nominal,&error));
    assert(nominal.channel[0].range.ionosphere_m==0 && nominal.channel[0].range.troposphere_m==0);
    gnss_scene_free(scene);
    assert(gnss_e200_web_tx_open_profile(argv[1],&site,1,120,4,&scene,&settings,&error));
    assert(gnss_e200_web_tx_scene_open(argv[1],-33.8688,151.2093,25,max_duration_seconds+1,&scene,&settings,&error));

    const gnss_e200_web_waypoint shenzhen={22.54,114.06,20};
    gnss_scene_info legacy,early;
    assert(!gnss_e200_web_tx_open_profile(argv[1],&shenzhen,1,120,GNSS_PROPAGATION_NOMINAL,&scene,&settings,&error));
    assert(!gnss_scene_get_info(scene,&legacy,&error));
    gnss_scene_free(scene);
    assert(!gnss_e200_web_tx_open_with_start(argv[1],&shenzhen,1,120,GNSS_PROPAGATION_NOMINAL,
        GNSS_WEB_GPS_START_LNAV_LEAD12,&scene,&settings,&error));
    assert(settings.start.week==2190 && settings.start.tow==519228);
    assert(!gnss_scene_get_info(scene,&early,&error) && early.sample_count==legacy.sample_count);
    assert(early.channels==legacy.channels && early.channels==shenzhen_channels);
    assert(!gnss_scene_epoch_at(scene,13ULL*7680000,&nominal,&error));
    assert(nominal.receive_time.tow==519241);
    for(unsigned i=0;i<early.channels;++i) {
        assert(early.svid[i]==legacy.svid[i]);
        assert(nominal.channel[i].range.signal_time.tow>519240);
        assert(nominal.channel[i].range.signal_time.tow<519241);
        assert(nominal.channel[i].range.troposphere_m>0);
    }
    gnss_scene_free(scene);
    assert(gnss_e200_web_tx_open_with_start(argv[1],&shenzhen,1,120,GNSS_PROPAGATION_NOMINAL,
        17,&scene,&settings,&error));

    const gnss_web_gps_start week_profiles[]={GNSS_WEB_GPS_START_WEEK_PAGE30,GNSS_WEB_GPS_START_WEEK_PAGE60};
    const unsigned week_tows[]={519498,519468};
    const unsigned page_first[]={17,16};
    const unsigned min_duration[]={37,67};
    for(unsigned j=0;j<2;++j) {
        assert(gnss_e200_web_tx_open_with_start(argv[1],&shenzhen,1,min_duration[j]-1,
            GNSS_PROPAGATION_NOMINAL,week_profiles[j],&scene,&settings,&error));
        assert(!gnss_e200_web_tx_open_with_start(argv[1],&shenzhen,1,min_duration[j],
            GNSS_PROPAGATION_NOMINAL,week_profiles[j],&scene,&settings,&error));
        assert(settings.start.week==2190 && settings.start.tow==week_tows[j]);
        assert(settings.navigation.page_policy==GNSS_LNAV_PAGES_WEEK_ALIGNED);
        assert(!gnss_scene_get_info(scene,&info,&error) && info.channels==week_channels);
        for(unsigned k=0;k<info.channels;++k) assert(info.first_page[k]==page_first[j]);
        gnss_scene_free(scene);
    }

    gnss_e200_web_waypoint path[]={{-33.8688,151.2093,25},{-33.8681,151.2100,25},{-33.8674,151.2094,25}};
    assert(gnss_e200_web_tx_open_with_start(argv[1],path,3,120,GNSS_PROPAGATION_NOMINAL,
        GNSS_WEB_GPS_START_LNAV_LEAD12,&scene,&settings,&error));
    assert(gnss_e200_web_tx_track_open(argv[1],path,3,49,&scene,&settings,&error));
    assert(!gnss_e200_web_tx_track_open(argv[1],path,3,120,&scene,&settings,&error));
    assert(!gnss_scene_get_info(scene,&info,&error));
    gnss_scene_epoch start, hold, moving, end;
    assert(!gnss_scene_epoch_at(scene,0,&start,&error));
    assert(!gnss_scene_epoch_at(scene,45ULL*7680000,&hold,&error));
    assert(!gnss_scene_epoch_at(scene,65ULL*7680000,&moving,&error));
    assert(!gnss_scene_epoch_at(scene,119ULL*7680000,&end,&error));
    assert(start.channels==end.channels && start.channel[0].svid==moving.channel[0].svid);
    gnss_scene_wire_config config={.generation=1};
    for(unsigned i=0;i<info.channels;++i) config.amplitudes[i]=.1;
    gnss_wire_frame f;
    for (uint64_t first=0; first<info.sample_count; first+=768000) {
        assert(!gnss_scene_wire_frame(scene,&config,first,768000,&f,&error));
        assert(f.kind==(first?GNSS_FRAME_UPDATE:GNSS_FRAME_INIT));
        assert(f.apply_sample==first && f.end_sample==first+768000 && f.channel_count==start.channels);
        if(first) for(unsigned i=0;i<f.channel_count;++i) {
            assert(!f.channel[i].value.code_phase && !f.channel[i].value.carrier_phase);
        }
    }
    gnss_scene_free(scene);
    assert(!gnss_e200_web_tx_scene_open(argv[1],path[0].lat,path[0].lon,path[0].height_m,120,&scene,&settings,&error));
    gnss_scene_epoch a,b;
    assert(!gnss_scene_epoch_at(scene,45ULL*7680000,&a,&error));
    assert(!gnss_scene_epoch_at(scene,65ULL*7680000,&b,&error));
    assert(fabs(a.channel[0].range.pseudorange_m-hold.channel[0].range.pseudorange_m)<.01);
    assert(fabs(b.channel[0].range.pseudorange_m-moving.channel[0].range.pseudorange_m)>1);
    gnss_scene_free(scene);
    path[1]=path[0];
    assert(gnss_e200_web_tx_track_open(argv[1],path,3,120,&scene,&settings,&error));
    path[1].lon=145;
    assert(gnss_e200_web_tx_track_open(argv[1],path,3,120,&scene,&settings,&error));
}
