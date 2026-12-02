#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "e200_v3.h"
#include "gnss_ps_stream.h"
#include "static_scene.h"

#define VERIFY_RATE 7680000u
#define VERIFY_DURATION_MS 1800000u
#define VERIFY_WINDOW (VERIFY_RATE/10)
#define VERIFY_LOW 2u
#define VERIFY_HIGH 6u

/* One operation per logical frame; this sink does not run a sample clock. */
struct verify_sink {
    unsigned pending,peak,channels,finals;
    int32_t svid[GNSS_WIRE_CHANNELS];
    uint64_t next,end,frames,bytes,checkpoint,max_frame_ns;
};

static int read_clock(uint64_t *ns)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    *ns=(uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;
    return 0;
}

static int submit(void *opaque,const uint8_t *bytes,size_t size,int final,gnss_error *e)
{
    struct verify_sink *s=opaque;
    gnss_wire_frame f;
    int rc=gnss_wire_decode(bytes,size,&f,e);
    if(rc) return rc;
    uint64_t window=s->end-s->next;
    if(window>VERIFY_WINDOW) window=VERIFY_WINDOW;
    if(s->pending>=VERIFY_HIGH || s->finals || f.generation!=1 || f.sample_rate_hz!=VERIFY_RATE
       || f.kind!=(s->frames?GNSS_FRAME_UPDATE:GNSS_FRAME_INIT) || f.channel_count!=s->channels
       || f.apply_sample!=s->next || f.end_sample!=s->next+window || final!=(f.end_sample==s->end)) {
        *e=(gnss_error){.code=GNSS_E_FORMAT,.message="Unexpected frame sequence, capacity or final marker"};
        return e->code;
    }
    for(unsigned i=0;i<s->channels;++i) if(f.channel[i].slot!=i || f.channel[i].svid!=s->svid[i]) {
        *e=(gnss_error){.code=GNSS_E_FORMAT,.message="Unexpected slot/SVID mapping"};
        return e->code;
    }
    uint64_t now;
    if(read_clock(&now)) {
        *e=(gnss_error){.code=GNSS_E_IO,.message="Cannot read monotonic clock"};
        return e->code;
    }
    uint64_t elapsed=now-s->checkpoint;
    if(elapsed>s->max_frame_ns) s->max_frame_ns=elapsed;
    s->checkpoint=now;
    ++s->pending;
    if(s->pending>s->peak) s->peak=s->pending;
    s->next=f.end_sample;++s->frames;s->bytes+=size;s->finals+=(unsigned)final;
    return 0;
}

static int open_history(const char *path,uint32_t duration,unsigned channels,gnss_scene **scene,gnss_error *e)
{
    gnss_rinex_table table={0};
    int rc=gnss_rinex_read(path,&table,e);
    if(rc) return rc;
    gnss_almanac_set alm={.epoch={2190,516096}};
    gnss_iono_utc utc=table.header.iono_utc;
    utc.leap_week=2191;utc.dn=1;utc.delta_tlsf=18;
    gnss_interval valid={{2190,500000},{2191,100000}};
    gnss_page_bank bank;
    rc=gnss_nav_build_pages(&alm,&utc,&valid,&bank,NULL,NULL,e);
    if(!rc) rc=gnss_nav_complete_simulation_pages(&bank,"GPS SIM TEST",e);
    gnss_scene_config cfg={.start={2190,518400},.duration_ms=duration,.sample_rate_hz=VERIFY_RATE,
        .receiver_m={6378137,0,0},.allowed_prns=UINT32_MAX,.max_channels=channels,
        .elevation_mask_rad=0.08726646259971647,.navigation_epoch={2190,518400},
        .first_page=1,.navigation={.aodo=31}};
    if(!rc) rc=gnss_scene_open(&table,&bank,&cfg,scene,e);
    gnss_rinex_free(&table);
    return rc;
}

static int verify(const char *path,uint32_t duration)
{
    gnss_error e={0};gnss_scene *scene=NULL;gnss_ps_stream *stream=NULL;
    int rc=open_history(path,duration,8,&scene,&e);
    if(rc) goto done;
    gnss_scene_info info;
    rc=gnss_scene_get_info(scene,&info,&e);
    if(rc) goto done;
    gnss_ps_stream_config config={.wire={.generation=1,.amplitudes={.125,.125,.125,.125,.125,.125,.125,.125}},
        .frame_samples=VERIFY_WINDOW,.low_water=VERIFY_LOW,.high_water=VERIFY_HIGH};
    rc=gnss_ps_stream_open(scene,&config,&stream,&e);
    if(rc) goto done;
    struct verify_sink sink={.end=info.sample_count,.channels=info.channels};
    memcpy(sink.svid,info.svid,sizeof(sink.svid));
    uint64_t max_refill_ns=0,total_refill_ns=0,refills=0;
    for(;;) {
        if(sink.pending<=VERIFY_LOW && !sink.finals) {
            uint64_t begin,end;
            if(read_clock(&begin)) goto clock_error;
            sink.checkpoint=begin;
            rc=gnss_ps_stream_service(stream,sink.pending,submit,&sink,&e);
            if(rc) goto done;
            if(read_clock(&end)) goto clock_error;
            uint64_t elapsed=end-begin;
            if(elapsed>max_refill_ns) max_refill_ns=elapsed;
            total_refill_ns+=elapsed;++refills;
            if(sink.pending<VERIFY_HIGH && !sink.finals) {
                rc=GNSS_E_STALE;e=(gnss_error){.code=rc,.message="Prefetch did not reach high watermark"};
                goto done;
            }
        }
        if(!sink.pending) break;
        --sink.pending;
    }
    gnss_ps_stream_info status;
    rc=gnss_ps_stream_get_info(stream,&status,&e);
    if(rc) goto done;
    if(sink.finals!=1 || sink.next!=sink.end || sink.frames!=(sink.end+VERIFY_WINDOW-1)/VERIFY_WINDOW
       || status.next_sample!=sink.end || status.end_sample!=sink.end || status.frames_submitted!=sink.frames) {
        rc=GNSS_E_FORMAT;e=(gnss_error){.code=rc,.message="Stream did not drain at the expected end"};
        goto done;
    }
    printf("GPS1 verify: duration_ms=%" PRIu32 " rate_hz=%u channels=%u frames=%" PRIu64
           " samples=%" PRIu64 " bytes=%" PRIu64 " final=%u peak_pending=%u refills=%" PRIu64 "\n",
           duration,VERIFY_RATE,sink.channels,sink.frames,sink.end,sink.bytes,sink.finals,sink.peak,refills);
    printf("Software sink timing (includes decoding): max_frame_us=%.1f max_refill_us=%.1f total_refill_ms=%.1f\n",
           sink.max_frame_ns/1000.,max_refill_ns/1000.,total_refill_ns/1000000.);
    goto done;
clock_error:
    rc=GNSS_E_IO;e=(gnss_error){.code=rc,.message="Cannot read monotonic clock"};
done:
    gnss_ps_stream_free(stream);gnss_scene_free(scene);
    if(rc) fprintf(stderr,"gnss-ps: %s (code=%d, line=%zu)\n",e.message,rc,e.line);
    return rc?1:0;
}

static int parse_duration(const char *text,uint32_t *out)
{
    uint32_t n=0;
    for(;*text;++text) {
        if(*text<'0' || *text>'9') return 0;
        unsigned digit=(unsigned)(*text-'0');
        if(n>(VERIFY_DURATION_MS-digit)/10) return 0;
        n=n*10+digit;
    }
    if(!n) return 0;
    *out=n;return 1;
}

static int static_scene(const char *rinex,const char *config,int execute,const char *trace_path,const char *iq_path)
{
    gnss_error error={0};
    gnss_scene *scene=NULL;
    gnss_scene_config settings;
    int rc=gnss_e200_static_scene_open(rinex,config,&scene,&settings,&error);
    gnss_scene_info info;
    if(!rc) rc=gnss_scene_get_info(scene,&info,&error);
    if(!rc && iq_path && settings.duration_ms!=1) {
        error=(gnss_error){.message="Navigation capture requires duration_ms=1"};
        rc=GNSS_E_ARGUMENT;
    }
    if(!rc) {
        printf("GPS v4 scene: channels=%u samples=%" PRIu64 " prns=",info.channels,info.sample_count);
        for(unsigned i=0;i<info.channels;++i) printf("%s%" PRId32,i?",":"",info.svid[i]);
        putchar('\n');
        if(trace_path) {
            FILE *trace=fopen(trace_path,"wbx");
            if(!trace) {
                error=(gnss_error){.message="Cannot create GPS1 trace (the file must not exist)"};
                rc=GNSS_E_IO;
            } else {
                if(iq_path) {
                    FILE *capture=fopen(iq_path,"wbx");
                    if(!capture) {
                        error=(gnss_error){.message="Cannot create DAC IQ trace (the file must not exist)"};
                        rc=GNSS_E_IO;
                    } else {
                        rc=gnss_e200_v4_nav_capture(scene,settings.duration_ms,settings.max_channels,trace,capture,&error);
                        if(fclose(capture) && !rc) {
                            error=(gnss_error){.message="Cannot close DAC IQ trace"};
                            rc=GNSS_E_IO;
                        }
                    }
                } else rc=execute==2
                    ? gnss_e200_v4_nav_trace(scene,settings.duration_ms,settings.max_channels,trace,&error)
                    : gnss_e200_v4_trace(scene,settings.duration_ms,settings.max_channels,trace,&error);
                if(fclose(trace) && !rc) {
                    error=(gnss_error){.message="Cannot close GPS1 trace"};
                    rc=GNSS_E_IO;
                }
            }
        } else if(execute==2) rc=gnss_e200_v4_nav_run(scene,settings.duration_ms,settings.max_channels,&error);
        else if(execute) rc=gnss_e200_v4_diagnose(scene,settings.duration_ms,settings.max_channels,0,0,&error);
    }
    if(rc) fprintf(stderr,"gnss-ps: %s (code=%d, line=%zu)\n",error.message,rc,error.line);
    gnss_scene_free(scene);
    return rc?1:0;
}

int main(int argc,char **argv)
{
    const char *usage="Usage: gnss-ps {verify|run-v3} RINEX [duration_ms (1..1800000)]\n"
        "       gnss-ps {run-v4|run-v4-diag|run-v4-starve|run-v4-crc} RINEX duration_ms channels (1..8)\n"
        "       gnss-ps {status-v4|check-nav-profile}\n"
        "       gnss-ps {validate-scene-v4|run-scene-v4} RINEX CONFIG\n"
        "       gnss-ps run-scene-v4-nav RINEX CONFIG\n"
        "       gnss-ps run-scene-v4-trace RINEX CONFIG TRACE.gps1\n"
        "       gnss-ps run-scene-v4-nav-trace RINEX CONFIG TRACE.gps1\n"
        "       gnss-ps run-scene-v4-nav-capture RINEX CONFIG FRAMES.gps1 IQ.trace\n";
    if(argc==2 && !strcmp(argv[1],"--help")) {fputs(usage,stdout);return 0;}
    if(argc==2 && !strcmp(argv[1],"check-nav-profile")) {
#ifdef E200_WEB12
        const uint32_t shell=gnss_e200_ab_nav_shell();
        if(!shell) {
            fputs("gnss-ps: A/B navigation requires a supported GPIO or unified register shell\n",stderr);
            return 1;
        }
        printf("A/B navigation shell verified: 0x%08" PRIx32 ", capacity=%u\n",shell,(unsigned)(shell&0xffu));
        return 0;
#else
        gnss_error error={0};
        int rc=gnss_e200_v4_nav_profile(&error);
        if(rc) fprintf(stderr,"gnss-ps: %s\n",error.message);
        else puts("Navigation shell verified: 0x474e0002");
        return rc?1:0;
#endif
    }
    if(argc==6 && !strcmp(argv[1],"run-scene-v4-nav-capture"))
        return static_scene(argv[2],argv[3],2,argv[4],argv[5]);
    if(argc==4 && !strcmp(argv[1],"run-scene-v4-nav"))
        return static_scene(argv[2],argv[3],2,NULL,NULL);
    if(argc==4 && (!strcmp(argv[1],"validate-scene-v4") || !strcmp(argv[1],"run-scene-v4")))
        return static_scene(argv[2],argv[3],!strcmp(argv[1],"run-scene-v4"),NULL,NULL);
    if(argc==5 && !strcmp(argv[1],"run-scene-v4-nav-trace"))
        return static_scene(argv[2],argv[3],2,argv[4],NULL);
    if(argc==5 && !strcmp(argv[1],"run-scene-v4-trace"))
        return static_scene(argv[2],argv[3],1,argv[4],NULL);
    if(argc==2 && !strcmp(argv[1],"status-v4")) {
        gnss_error error={0};
        int rc=gnss_e200_v4_status(&error);
        if(rc) fprintf(stderr,"gnss-ps: %s\n",error.message);
        return rc?1:0;
    }
    int crc_probe=argc>1 && !strcmp(argv[1],"run-v4-crc");
    int starve=argc>1 && !strcmp(argv[1],"run-v4-starve");
    int diag=starve || crc_probe || (argc>1 && !strcmp(argv[1],"run-v4-diag"));
    int v4=diag || (argc>1 && !strcmp(argv[1],"run-v4"));
    uint32_t duration=VERIFY_DURATION_MS,channels=1;
    if(v4 ? (argc!=5 || !parse_duration(argv[3],&duration) ||
              !parse_duration(argv[4],&channels) || channels>8 || (starve && duration<=600)) :
            (argc<3 || argc>4 || (strcmp(argv[1],"verify") && strcmp(argv[1],"run-v3")) ||
              (argc==4 && !parse_duration(argv[3],&duration)))) {
        fputs(usage,stderr);return 2;
    }
    if(!strcmp(argv[1],"verify")) return verify(argv[2],duration);
    gnss_error e={0};gnss_scene *scene=NULL;
    int rc=open_history(argv[2],duration,channels,&scene,&e);
    if(!rc) {
        if(diag) rc=gnss_e200_v4_diagnose(scene,duration,channels,starve,crc_probe,&e);
        else if(v4) rc=gnss_e200_v4_run(scene,duration,channels,&e);
        else rc=gnss_e200_v3_run(scene,duration,&e);
    }
    gnss_scene_free(scene);
    if(rc) fprintf(stderr,"gnss-ps: %s (code=%d, line=%zu)\n",e.message,rc,e.line);
    return rc?1:0;
}
