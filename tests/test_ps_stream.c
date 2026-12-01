#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gnss_ps_stream.h"
#include "gnss_queue.h"

struct sink {
    gnss_queue *queue;
    unsigned accepted,attempts,finals,reject_attempt;
    uint8_t rejected[GNSS_WIRE_MAX_BYTES];
    size_t rejected_length;
    int rejected_final;
};

static int submit(void *opaque,const uint8_t *data,size_t length,int final,gnss_error *error)
{
    struct sink *s=opaque;
    if(++s->attempts==s->reject_attempt) {
        memcpy(s->rejected,data,length);s->rejected_length=length;s->rejected_final=final;
        return GNSS_E_CAPACITY;
    }
    if(s->rejected_length) {
        assert(length==s->rejected_length && final==s->rejected_final && !memcmp(data,s->rejected,length));
        s->rejected_length=0;
    }
    int rc=final?gnss_queue_push_final(s->queue,data,length,error):gnss_queue_push(s->queue,data,length,error);
    if(!rc) {++s->accepted;s->finals+=(unsigned)final;}
    return rc;
}

struct trace {
    gnss_ps_stage stage[32];
    int status[32];
    unsigned count;
};

static void observe(void *opaque,gnss_ps_stage stage,int status)
{
    struct trace *trace=opaque;
    assert(trace->count<32);
    trace->stage[trace->count]=stage;
    trace->status[trace->count++]=status;
}

static gnss_scene *open_scene(const char *path)
{
    gnss_rinex_table table={0};gnss_page_bank bank;
    assert(!gnss_rinex_read(path,&table,NULL));
    gnss_almanac_set alm={.epoch={2190,516096}};
    gnss_iono_utc utc=table.header.iono_utc;utc.leap_week=2191;utc.dn=1;utc.delta_tlsf=18;
    gnss_interval valid={{2190,500000},{2191,100000}};
    assert(!gnss_nav_build_pages(&alm,&utc,&valid,&bank,NULL,NULL,NULL));
    assert(!gnss_nav_complete_simulation_pages(&bank,"GPS SIM TEST",NULL));
    gnss_scene_config cfg={.start={2190,518400},.duration_ms=405,.sample_rate_hz=4000000,
        .receiver_m={6378137,0,0},.allowed_prns=UINT32_MAX,.max_channels=8,
        .elevation_mask_rad=0.08726646259971647,.navigation_epoch={2190,518400},.first_page=1,.navigation={.aodo=31}};
    gnss_scene *scene=NULL;assert(!gnss_scene_open(&table,&bank,&cfg,&scene,NULL));
    gnss_rinex_free(&table);
    return scene;
}

int main(int argc,char **argv)
{
    assert(argc==2);
    gnss_scene *scene=open_scene(argv[1]);
    const uint64_t origin=UINT64_C(1)<<32,frame=400000,end=origin+1620000;
    gnss_ps_stream_config cfg={.wire={.sample_origin=origin,.generation=3,.amplitudes={.5,.25}},
        .frame_samples=frame,.low_water=1,.high_water=3};
    gnss_ps_stream *ps=NULL;
    gnss_ps_stream_config bad=cfg;bad.wire.sample_origin=UINT64_MAX;
    assert(gnss_ps_stream_open(scene,&bad,&ps,NULL)==GNSS_E_RANGE && !ps);
    bad=cfg;bad.high_water=bad.low_water;
    assert(gnss_ps_stream_open(scene,&bad,&ps,NULL)==GNSS_E_RANGE && !ps);
    bad=cfg;bad.wire.amplitudes[0]=NAN;
    assert(gnss_ps_stream_open(scene,&bad,&ps,NULL)==GNSS_E_RANGE && !ps);
    assert(!gnss_ps_stream_open(scene,&cfg,&ps,NULL));
    struct sink s={.reject_attempt=2};
    struct trace trace={0};
    gnss_ps_stream_set_observer(ps,observe,&trace);
    assert(!gnss_queue_create(origin,&s.queue,NULL));
    gnss_queue_info qi;
    gnss_ps_stream_info pi;
    gnss_queue_sample sample;
    assert(gnss_ps_stream_service(ps,GNSS_QUEUE_DEPTH+1,submit,&s,NULL)==GNSS_E_RANGE && !s.attempts);
    assert(gnss_ps_stream_service(ps,0,submit,&s,NULL)==GNSS_E_CAPACITY);
    assert(!gnss_ps_stream_get_info(ps,&pi,NULL) && pi.next_sample==origin+frame && pi.end_sample==end && pi.frames_submitted==1);
    assert(!gnss_queue_get_info(s.queue,&qi,NULL) && qi.pending==1);
    const gnss_ps_stage fresh[]={GNSS_PS_GENERATE,GNSS_PS_ENCODE,GNSS_PS_SUBMIT,GNSS_PS_FRAME_RESULT};
    assert(trace.count==8);
    for(unsigned i=0;i<8;++i) assert(trace.stage[i]==fresh[i%4]);
    assert(trace.status[3]==0 && trace.status[7]==GNSS_E_CAPACITY);
    assert(!gnss_ps_stream_service(ps,qi.pending,submit,&s,NULL) && s.accepted==3 && s.attempts==4);
    assert(trace.count==14 && trace.stage[8]==GNSS_PS_SUBMIT && trace.stage[9]==GNSS_PS_FRAME_RESULT);
    assert(trace.status[9]==0);
    for(unsigned i=0;i<4;++i) assert(trace.stage[10+i]==fresh[i]);
    assert(!gnss_ps_stream_service(ps,2,submit,&s,NULL) && s.attempts==4 && trace.count==14);
    s.reject_attempt=6; /* Reject the final marker along with its frame. */
    for(uint64_t n=origin;n<end;++n) {
        assert(!gnss_queue_tick(s.queue,&sample,NULL) && sample.sample==n && !sample.silent);
        if((n-origin)%frame==0) {
            assert(!gnss_queue_get_info(s.queue,&qi,NULL));
            int rc=gnss_ps_stream_service(ps,qi.pending,submit,&s,NULL);
            if(n==origin+frame) {
                assert(rc==GNSS_E_CAPACITY && s.accepted==4 && !s.finals);
                assert(!gnss_ps_stream_get_info(ps,&pi,NULL) && pi.next_sample==origin+4*frame);
            } else assert(!rc);
        }
    }
    assert(s.accepted==5 && s.finals==1);
    assert(!gnss_ps_stream_get_info(ps,&pi,NULL) && pi.next_sample==end && pi.frames_submitted==5);
    assert(!gnss_ps_stream_service(ps,0,submit,&s,NULL) && s.attempts==7);
    assert(!gnss_queue_tick(s.queue,&sample,NULL) && sample.sample==end && sample.silent && !sample.fault);
    assert(!gnss_queue_get_info(s.queue,&qi,NULL) && qi.state==GNSS_QUEUE_DONE);
    gnss_queue_free(s.queue);gnss_ps_stream_free(ps);gnss_scene_free(scene);
    puts("PS stream: backpressure retry, watermarks, short final frame and clean drain passed");
    return 0;
}
