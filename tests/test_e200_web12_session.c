#include <assert.h>
#include <stdio.h>
#include "gnss_ps_stream.h"
#include "static_scene.h"

struct run { uint64_t next; unsigned frames; };

static int submit(void *context,const uint8_t *bytes,size_t length,int final,gnss_error *error)
{
    struct run *run=context;
    gnss_wire_frame frame;
    assert(!final);
    int rc=gnss_wire_decode(bytes,length,&frame,error);
    if(rc) return rc;
    assert(frame.apply_sample==run->next);
    assert(frame.kind==(run->frames?GNSS_FRAME_UPDATE:GNSS_FRAME_INIT));
    assert(frame.end_sample==run->next+768000);
    ++run->frames;
    run->next=frame.end_sample;
    return 0;
}

static void check(const char *file,const gnss_gps_time *epoch,unsigned count)
{
    gnss_e200_web_waypoint points[2]={{-34,151,20},{-34.0001,151.0001,20}};
    gnss_scene *scene=NULL,*finite=NULL;
    gnss_scene_config settings,reference;
    gnss_error e={0};
    int rc=gnss_e200_web_tx_open_continuous(file,points,count,count==1?0:60,epoch,&scene,&settings,&e);
    if(rc) fprintf(stderr,"continuous scene: %s\n",e.message);
    assert(!rc && settings.continuous);
    rc=epoch ? gnss_e200_web_tx_open_recent(file,points,count,count==1?300:60,*epoch,&finite,&reference,&e) :
        gnss_e200_web_tx_open_profile(file,points,count,count==1?300:60,GNSS_PROPAGATION_NOMINAL,
            &finite,&reference,&e);
    assert(!rc);
    assert(settings.max_channels==reference.max_channels);
    unsigned checks=count==1?299:59;
    for(unsigned sec=0;sec<=checks;++sec) {
        gnss_scene_epoch a,b;
        uint64_t sample=(uint64_t)sec*7680000+7130021;
        assert(!gnss_scene_epoch_at(scene,sample,&a,&e));
        assert(!gnss_scene_epoch_at(finite,sample,&b,&e));
        for(unsigned ch=0;ch<a.channels;++ch) {
            assert(a.channel[ch].svid==b.channel[ch].svid);
            assert(a.channel[ch].phase.bit==b.channel[ch].phase.bit);
            assert(a.channel[ch].phase.code_epoch==b.channel[ch].phase.code_epoch);
        }
    }
    gnss_ps_stream_config cfg={.wire={.generation=1},.frame_samples=768000,.low_water=0,.high_water=1};
    gnss_ps_stream *stream=NULL;
    assert(!gnss_ps_stream_open(scene,&cfg,&stream,&e));
    struct run run={0};
    while(run.frames<3100) {
        rc=gnss_ps_stream_service(stream,0,submit,&run,&e);
        if(rc) fprintf(stderr,"frame %u: %s\n",run.frames,e.message);
        assert(!rc);
    }
    assert(run.next==310*UINT64_C(7680000));
    printf("%s (%u points): %u frames, 310 s, continuous samples, no final marker\n",file,count,run.frames);
    gnss_ps_stream_free(stream);
    gnss_scene_free(finite);
    gnss_scene_free(scene);
}

int main(int argc,char **argv)
{
    assert(argc==3);
    const gnss_gps_time recent={2447,63000};
    check(argv[1],NULL,1);
    check(argv[2],&recent,1);
    check(argv[2],&recent,2);
}
