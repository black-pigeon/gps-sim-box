#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "gnss_ps_stream.h"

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

static int open_history(const char *path,uint32_t duration,gnss_scene **scene,gnss_error *e)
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
        .receiver_m={6378137,0,0},.allowed_prns=UINT32_MAX,.max_channels=8,
        .elevation_mask_rad=0.08726646259971647,.navigation_epoch={2190,518400},
        .first_page=1,.navigation={.aodo=31}};
    if(!rc) rc=gnss_scene_open(&table,&bank,&cfg,scene,e);
    gnss_rinex_free(&table);
    return rc;
}

static int verify(const char *path,uint32_t duration)
{
    gnss_error e={0};gnss_scene *scene=NULL;gnss_ps_stream *stream=NULL;
    int rc=open_history(path,duration,&scene,&e);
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

int main(int argc,char **argv)
{
    const char *usage="Usage: gnss-ps verify RINEX [duration_ms (1..1800000)]\n";
    if(argc==2 && !strcmp(argv[1],"--help")) {fputs(usage,stdout);return 0;}
    uint32_t duration=VERIFY_DURATION_MS;
    if(argc<3 || argc>4 || strcmp(argv[1],"verify") || (argc==4 && !parse_duration(argv[3],&duration))) {
        fputs(usage,stderr);return 2;
    }
    return verify(argv[2],duration);
}
