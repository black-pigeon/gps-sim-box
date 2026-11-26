#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gnss_scene_wire.h"
#include "gnss_queue.h"

int main(int argc,char **argv)
{
    assert(argc==2);
    gnss_rinex_table table={0};gnss_page_bank bank;
    assert(!gnss_rinex_read(argv[1],&table,NULL));
    gnss_almanac_set alm={.epoch={2190,516096}};
    gnss_iono_utc utc=table.header.iono_utc;utc.leap_week=2191;utc.dn=1;utc.delta_tlsf=18;
    gnss_interval valid={{2190,500000},{2191,100000}};
    assert(!gnss_nav_build_pages(&alm,&utc,&valid,&bank,NULL,NULL,NULL));
    assert(!gnss_nav_complete_simulation_pages(&bank,"GPS SIM TEST",NULL));
    gnss_scene_config cfg={.start={2190,518400},.duration_ms=205,.sample_rate_hz=4000000,
        .receiver_m={6378137,0,0},.velocity_mps={20,-15,3},.allowed_prns=UINT32_MAX,.max_channels=8,
        .elevation_mask_rad=0.08726646259971647,.navigation_epoch={2190,518400},.first_page=1,.navigation={.aodo=31}};
    gnss_scene *scene=NULL;assert(!gnss_scene_open(&table,&bank,&cfg,&scene,NULL));
    gnss_scene_info info;assert(!gnss_scene_get_info(scene,&info,NULL));assert(info.channels>=2);
    const uint64_t t0=(UINT64_C(1)<<32)-1;
    gnss_queue *queue=NULL;assert(!gnss_queue_create(t0,&queue,NULL));
    gnss_scene_wire_config link={.sample_origin=t0,.generation=71,.amplitudes={.5,.25,.125,.125,.125,.125,.125,.125}};
    uint64_t boundaries[]={0,400000,800000,820000};
    gnss_wire_frame frames[3];uint8_t wire[GNSS_WIRE_MAX_BYTES];size_t length;
    for(unsigned k=0;k<3;++k) {
        uint64_t first=boundaries[k],count=boundaries[k+1]-first;
        gnss_wire_frame *f=&frames[k];
        assert(!gnss_scene_wire_frame(scene,&link,first,count,f,NULL));
        assert(f->kind==(k?GNSS_FRAME_UPDATE:GNSS_FRAME_INIT) && f->generation==71);
        assert(f->channel_count==info.channels && f->apply_sample==t0+first && f->end_sample==t0+first+count);
        for(unsigned ch=0;ch<info.channels;++ch) {
            assert(f->channel[ch].slot==ch && f->channel[ch].svid==info.svid[ch]);
            if(k) assert(!f->channel[ch].value.code_phase && !f->channel[ch].value.carrier_phase && !f->channel[ch].value.code_epoch);
            gnss_symbol_event events[8];size_t n;
            assert(!gnss_scene_symbol_events(scene,ch,first,count,events,8,&n,NULL));
            size_t j=0;
            for(unsigned i=0;i<f->event_count;++i) if(f->event[i].slot==ch) {
                assert(j<n && f->event[i].sample==t0+events[j].sample && f->event[i].sign==events[j].sign);++j;
            }
            assert(j==n);
        }
        assert(!gnss_wire_encode(f,wire,sizeof(wire),&length,NULL));
        assert(!gnss_queue_push(queue,wire,length,NULL));
    }
    gnss_wire_frame copy=frames[0];link.amplitudes[0]=NAN;
    assert(gnss_scene_wire_frame(scene,&link,0,400000,&copy,NULL) && !memcmp(&copy,&frames[0],sizeof(copy)));
    link.amplitudes[0]=.5;link.sample_origin=UINT64_MAX;
    assert(gnss_scene_wire_frame(scene,&link,0,1,&copy,NULL) && !memcmp(&copy,&frames[0],sizeof(copy)));
    link.sample_origin=t0;
    assert(gnss_scene_wire_frame(scene,&link,820000,1,&copy,NULL)==GNSS_E_STALE);
    gnss_queue_sample sample={0};unsigned frame=0,event=0;int8_t signs[8]={0};
    double max_carrier=0,max_code=0;
    for(uint64_t n=0;n<info.sample_count;++n) {
        if(n==boundaries[frame+1]) {++frame;event=0;}
        while(event<frames[frame].event_count && frames[frame].event[event].sample==t0+n) {
            const gnss_wire_event *v=&frames[frame].event[event++];signs[v->slot]=v->sign;
        }
        uint64_t next_phase=sample.channel[0].carrier_phase+(uint64_t)sample.channel[0].carrier_step;
        assert(!gnss_queue_tick(queue,&sample,NULL) && !sample.silent && sample.sample==t0+n);
        assert(!memcmp(sample.sign,signs,sizeof(signs)));
        if(n) assert(sample.channel[0].carrier_phase==next_phase);
        if(n%20000==0 || n==info.sample_count-1) {
            gnss_scene_epoch epoch;assert(!gnss_scene_epoch_at(scene,n,&epoch,NULL));
            for(unsigned ch=0;ch<info.channels;++ch) {
                double carrier=ldexp((double)sample.channel[ch].carrier_phase,-64);
                double code=ldexp((double)sample.channel[ch].code_phase,-32);
                max_carrier=fmax(max_carrier,fabs(remainder(carrier-epoch.channel[ch].carrier_phase_cycles,1.)));
                max_code=fmax(max_code,fabs(remainder(code-epoch.channel[ch].phase.code_phase_chips,1023.)));
            }
        }
    }
    assert(gnss_queue_tick(queue,&sample,NULL)==GNSS_E_STALE && sample.silent);
    assert(max_carrier<.01 && max_code<.002);
    printf("GPS scene-to-wire: %u SV, %llu samples, max phase errors %.8g cycles / %.8g chips\n",
        info.channels,(unsigned long long)info.sample_count,max_carrier,max_code);
    gnss_queue_free(queue);gnss_scene_free(scene);gnss_rinex_free(&table);return 0;
}
