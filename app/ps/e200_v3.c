#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <inttypes.h>
#include <linux/gpio.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "e200_v3.h"
#include "e200_nav_protocol.h"
#include "e200_trace_protocol.h"
#include "e200_v3_protocol.h"
#include "e200_b1i_protocol.h"
#include "gnss_queue.h"
#include "e200_stats.h"
#include "e200_ab_profile.h"
#include "e200_unified_regs.h"

enum { MAP_SIZE=65536, RATE=7680000, LOW_WATER=2, HIGH_WATER=6 };
struct endpoint { int fd; volatile uint32_t *regs; void *mapping; };
struct mailbox { struct endpoint tx,rx,unified; uint32_t seq,abi; int uncertain; };
static volatile sig_atomic_t stopped;

static int fail(gnss_error *error,int code,const char *message)
{
    if(error) {
        *error=(gnss_error){.code=code};
        snprintf(error->message,sizeof(error->message),"%s",message);
    }
    return code;
}

static int read_map(const char *entry,const char *field,uint64_t expected)
{
    char path[160];
    if(snprintf(path,sizeof(path),"%s/maps/map0/%s",entry,field)>=(int)sizeof(path)) return 0;
    FILE *file=fopen(path,"r");
    if(!file) return 0;
    uint64_t value;
    int ok=fscanf(file,"%" SCNx64,&value)==1 && value==expected;
    fclose(file);
    return ok;
}

static int open_endpoint_access(struct endpoint *ep,const char *name,uint64_t addr,int writable,int exclusive)
{
    glob_t entries={0};
    int ok=0;
    if(!glob("/sys/class/uio/uio[0-9]*/name",0,NULL,&entries)) {
        for(size_t i=0;i<entries.gl_pathc;++i) {
            const char *path=entries.gl_pathv[i];
            FILE *file=fopen(path,"r");
            if(!file) continue;
            char label[64],entry[96],device[32];
            int matched=fscanf(file,"%63s",label);
            fclose(file);
            if(matched!=1 || strcmp(label,name)) continue;
            size_t prefix=strlen(path)-strlen("/name");
            if(prefix>=sizeof(entry)) break;
            memcpy(entry,path,prefix);
            entry[prefix]='\0';
            if(!read_map(entry,"addr",addr) || !read_map(entry,"size",MAP_SIZE) || !read_map(entry,"offset",0)) break;
            if(snprintf(device,sizeof(device),"/dev/%s",strrchr(entry,'/')+1)>=(int)sizeof(device)) break;
            ep->fd=open(device,(writable?O_RDWR:O_RDONLY)|O_CLOEXEC);
            if(ep->fd<0 || (exclusive && flock(ep->fd,LOCK_EX|LOCK_NB))) break;
            void *map=mmap(NULL,MAP_SIZE,PROT_READ|(writable?PROT_WRITE:0),MAP_SHARED,ep->fd,0);
            if(map==MAP_FAILED) break;
            ep->regs=map;
            ep->mapping=map;
            ok=1;
            break;
        }
    }
    globfree(&entries);
    return ok;
}

static int open_endpoint(struct endpoint *ep,const char *name,uint64_t addr,int writable)
{
    return open_endpoint_access(ep,name,addr,writable,writable);
}

static void close_endpoint(struct endpoint *ep)
{
    if(ep->mapping) munmap(ep->mapping,MAP_SIZE);
    if(ep->fd>=0) close(ep->fd);
}

static void mmio_sync(void)
{
    __sync_synchronize();
}

static int64_t monotonic_ms(void)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}

/* Check a known, always-present shell GPIO before touching optional AXI
 * slaves. A DT overlay alone does not prove that their bitstream is loaded. */
static int has_shell(uint32_t expected)
{
    glob_t chips={0};
    int matched=0;
    if(!glob("/dev/gpiochip*",0,NULL,&chips)) {
        for(size_t i=0;i<chips.gl_pathc && !matched;++i) {
            int fd=open(chips.gl_pathv[i],O_RDONLY|O_CLOEXEC);
            struct gpiochip_info chip={0};
            struct gpioline_info line={0};
            if(fd<0) continue;
            if(!ioctl(fd,GPIO_GET_CHIPINFO_IOCTL,&chip) && chip.lines==32 &&
               !ioctl(fd,GPIO_GET_LINEINFO_IOCTL,&line) && !strcmp(line.name,"gnss-shell-id")) {
                struct gpiohandle_request req={.flags=GPIOHANDLE_REQUEST_INPUT,.lines=32};
                snprintf(req.consumer_label,sizeof(req.consumer_label),"gnss-shell-profile");
                for(unsigned n=0;n<32;++n) req.lineoffsets[n]=n;
                if(!ioctl(fd,GPIO_GET_LINEHANDLE_IOCTL,&req)) {
                    struct gpiohandle_data data={0};
                    if(!ioctl(req.fd,GPIOHANDLE_GET_LINE_VALUES_IOCTL,&data)) {
                        uint32_t id=0;
                        for(unsigned n=0;n<32;++n) id|=(uint32_t)(data.values[n]!=0)<<n;
                        matched=id==expected;
                    }
                    close(req.fd);
                }
            }
            close(fd);
        }
    }
    globfree(&chips);
    return matched;
}
static int unified_id(const struct endpoint *ep)
{
    /* The ID offset is safe on both legacy and unified shells. Only a
     * positive ID match allows access to any of the newer offsets. */
    return ep->regs[E200_REGS_ID/4]==E200_REGS_SHELL_ID &&
           ep->regs[E200_REGS_VERSION/4]==E200_REGS_ABI &&
           ep->regs[E200_REGS_CLOCK_PROFILE/4]==E200_REGS_CLOCK_CAP &&
           (ep->regs[E200_REGS_FEATURES/4]&E200_REGS_CAPS)==E200_REGS_CAPS;
}

static int has_unified_shell(void)
{
    struct endpoint ep={.fd=-1};
    int ok=open_endpoint(&ep,"e200-gnss-regs",E200_REGS_BASE,0) && unified_id(&ep);
    close_endpoint(&ep);
    return ok;
}

static int endpoint_has_b1i(const struct endpoint *ep)
{
    return ep->regs && unified_id(ep) && (ep->regs[E200_REGS_FEATURES/4]&E200_REGS_B1I);
}

int e200_web_has_b1i(void)
{
    struct endpoint ep={.fd=-1};
    int ok=open_endpoint(&ep,"e200-gnss-regs",E200_REGS_BASE,0) && endpoint_has_b1i(&ep);
    close_endpoint(&ep);
    return ok;
}

enum e200_web_probe e200_web_read_registers(struct e200_web_registers *out)
{
    struct endpoint ep={.fd=-1};
    enum e200_web_probe result=E200_WEB_NO_MAP;
    if (open_endpoint(&ep,"e200-gnss-regs",E200_REGS_BASE,0)) {
        result=E200_WEB_BAD_PROFILE;
        if (unified_id(&ep)) {
            out->session=ep.regs[E200_REGS_SESSION_STATUS/4];
            out->features=ep.regs[E200_REGS_FEATURES/4];
            result=E200_WEB_CHANGING;
            /* Bracket the live cycle count with the flags (including the window sequence).
             * Verify the count and DAC again without writing the shared snapshot latch. */
            for (unsigned i=0;i<4;++i) {
                uint32_t flags=ep.regs[E200_REGS_CLOCK_FLAGS/4];
                uint32_t cycles=ep.regs[E200_REGS_CLOCK_CYCLES/4];
                uint32_t dac=ep.regs[E200_REGS_CLOCK_DAC/4];
                uint32_t control=(out->features & E200_REGS_CLOCK_CONTROL) ?
                    ep.regs[E200_REGS_CLOCK_MODE_STATUS/4] : 0;
                if (cycles!=ep.regs[E200_REGS_CLOCK_CYCLES/4] ||
                    dac!=ep.regs[E200_REGS_CLOCK_DAC/4] || flags!=ep.regs[E200_REGS_CLOCK_FLAGS/4])
                    continue;
                out->flags=flags;
                out->cycles=cycles;
                out->dac=dac;
                out->clock_control=control;
                result=E200_WEB_VERIFIED;
                break;
            }
        }
    }
    close_endpoint(&ep);
    return result;
}

enum e200_clock_apply e200_web_configure_clock(unsigned mode, unsigned code,
    const char *session_lock, const char *tx_dirty)
{
    struct endpoint ep={.fd=-1};
    int lock = -1;
    enum e200_clock_apply result=E200_CLOCK_UNSUPPORTED;
    if (mode>2 || code>65535) return result;
    if (!open_endpoint_access(&ep,"e200-gnss-regs",E200_REGS_BASE,1,0)) {
        result=E200_CLOCK_BUSY;
        goto done;
    }
    if (!unified_id(&ep) || !(ep.regs[E200_REGS_FEATURES/4]&E200_REGS_CLOCK_CONTROL)) goto done;
    result=E200_CLOCK_BUSY;
    lock = open(session_lock, O_RDONLY | O_CREAT | O_CLOEXEC, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) ||
        access(tx_dirty, F_OK) == 0 || errno != ENOENT || flock(ep.fd, LOCK_EX | LOCK_NB)) goto done;
    if ((ep.regs[E200_REGS_SESSION_STATUS/4]&0xffff044fu)!=0x4e540040u) goto done;
    uint32_t status=ep.regs[E200_REGS_CLOCK_MODE_STATUS/4];
    if ((ep.regs[E200_REGS_CLOCK_MODE/4]^status)&4u) goto done;
    const uint32_t command=(code<<16)|((status^4u)&4u)|mode;
    ep.regs[E200_REGS_CLOCK_MODE/4]=command;
    mmio_sync();
    /* The command is now issued. TX does not wait for the controller or DAC. */
    (void)flock(ep.fd, LOCK_UN);
    close(lock);
    lock = -1;
    result=E200_CLOCK_UNCONFIRMED;
    for (unsigned i=0;i<20;++i) {
        status=ep.regs[E200_REGS_CLOCK_MODE_STATUS/4];
        if ((status&7u)==(command&7u) &&
            (mode || (ep.regs[E200_REGS_CLOCK_DAC/4]&0x3ffffu)==(0x20000u|code))) {
            result=E200_CLOCK_APPLIED;
            break;
        }
        nanosleep(&(struct timespec){.tv_nsec=1000000},NULL);
    }
done:
    close_endpoint(&ep);
    if (lock >= 0) close(lock);
    return result;
}

static void view_endpoint(struct endpoint *ep,const struct endpoint *owner,unsigned offset)
{
    ep->regs=owner->regs+offset/4;
}

uint32_t gnss_e200_ab_nav_shell(void)
{
    if(has_unified_shell()) return E200_REGS_SHELL_ID;
    if(has_shell(UINT32_C(0x474e000c))) return UINT32_C(0x474e000c);
    if(has_shell(UINT32_C(0x474e000a))) return UINT32_C(0x474e000a);
    return 0;
}
unsigned gnss_e200_ab_nav_capacity(void)
{
    return gnss_e200_ab_nav_shell()&0xffu;
}
int gnss_e200_v4_nav_profile(gnss_error *error)
{
#ifdef E200_WEB12
    return gnss_e200_ab_nav_capacity() ? 0 : fail(error,GNSS_E_FORMAT,
        "A/B navigation requires a supported GPIO or unified register shell");
#else
    return has_shell(UINT32_C(0x474e0002))?0:fail(error,GNSS_E_FORMAT,
        "Navigation TX requires shell 0x474e0002");
#endif
}
int gnss_e200_v4_digital_profile(gnss_error *error)
{
    return has_shell(UINT32_C(0x474e0001))?0:
        fail(error,GNSS_E_FORMAT,"Digital validation requires shell 0x474e0001");
}
static uint32_t nav_status(void *opaque)
{
    struct endpoint *ep=opaque;
    mmio_sync();
    return ep->regs[2];
}
static void nav_arm(void *opaque,int enabled)
{
    struct endpoint *ep=opaque;
    ep->regs[0]=enabled?1u:0u;
    mmio_sync();
}
static int64_t nav_clock(void *opaque)
{
    (void)opaque;
    return monotonic_ms();
}
static int nav_pause(void *opaque)
{
    (void)opaque;
    if(stopped) return 1;
    const struct timespec pause={.tv_nsec=1000000};
    nanosleep(&pause,NULL);
    return stopped!=0;
}

struct trace_endpoints { struct endpoint control,data; };
static void trace_command(void *opaque,uint32_t value)
{
    struct trace_endpoints *trace=opaque;
    trace->control.regs[0]=value;
    mmio_sync();
}
static uint32_t trace_status(void *opaque)
{
    struct trace_endpoints *trace=opaque;
    mmio_sync();
    return trace->control.regs[2];
}
static void trace_words(void *opaque,uint32_t *lo,uint32_t *hi)
{
    struct trace_endpoints *trace=opaque;
    mmio_sync();
    *lo=trace->data.regs[0];
    *hi=trace->data.regs[2];
}

struct runtime_stats {
    struct e200_latency generate,encode,submit,total;
    uint64_t previous_ns,frame_ns,poll_ns,max_poll_ns;
    unsigned min_before_final,observations,rejected,saw_iq;
    gnss_ps_stage previous_stage;
    int clock_error;
};

static int clock_ns(uint64_t *ns)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    *ns=(uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;
    return 0;
}

/* Use the same clock as /proc/uptime so host captures can be aligned even
 * when the E200 wall clock has not been set. */
static void log_navigation_time(const char *event,uint32_t status)
{
    struct timespec stamp;
    if(clock_gettime(CLOCK_BOOTTIME,&stamp)==0)
        printf("E200 TX EVENT %s uptime=%" PRIdMAX ".%09ld status=%08" PRIx32 "\n",
               event,(intmax_t)stamp.tv_sec,stamp.tv_nsec,status);
}

static void stage_timing(void *opaque,gnss_ps_stage stage,int status)
{
    struct runtime_stats *s=opaque;
    uint64_t ns;
    if(clock_ns(&ns) || ns<s->previous_ns) {s->clock_error=1;return;}
    if(stage==GNSS_PS_GENERATE || (stage==GNSS_PS_SUBMIT && s->previous_stage==GNSS_PS_FRAME_RESULT))
        s->frame_ns=ns;
    if(stage==GNSS_PS_ENCODE) e200_latency_add(&s->generate,ns-s->previous_ns);
    if(stage==GNSS_PS_SUBMIT && s->previous_stage==GNSS_PS_ENCODE) e200_latency_add(&s->encode,ns-s->previous_ns);
    if(stage==GNSS_PS_FRAME_RESULT) {
        if(s->previous_stage==GNSS_PS_SUBMIT) e200_latency_add(&s->submit,ns-s->previous_ns);
        if(!status) e200_latency_add(&s->total,ns-s->frame_ns);
        else ++s->rejected;
    }
    s->previous_ns=ns;
    s->previous_stage=stage;
}

static void print_latency(const char *name,const struct e200_latency *lat)
{
    printf(" %s_count=%" PRIu64 " %s_p999_us=%" PRIu64 " %s_max_us=%" PRIu64,
        name,lat->count,name,e200_latency_p999_us(lat),name,lat->max_us);
}

static int wait_ack(struct mailbox *m,uint32_t *out,gnss_error *e)
{
    int64_t start=monotonic_ms(),now;
    if(start<0) return fail(e,GNSS_E_IO,"Cannot read clock for E200 mailbox");
    do {
        uint32_t r=m->rx.regs[0];
        if((r&E200_ABI_MASK)!=m->abi) return fail(e,GNSS_E_FORMAT,"Wrong E200 mailbox ABI");
        if((r&E200_SEQ)==m->seq) {
            mmio_sync();
            m->uncertain=0;
            *out=r;
            return 0;
        }
        now=monotonic_ms();
    } while(now>=0 && now-start<100);
    return fail(e,GNSS_E_IO,"E200 mailbox timeout; frame acceptance is unknown");
}

static int request(void *opaque,unsigned op,unsigned arg,uint32_t payload,uint32_t *reply,gnss_error *e)
{
    struct mailbox *m=opaque;
    if(m->uncertain) return fail(e,GNSS_E_IO,"Outstanding E200 command");
    if(op==E200_WORD) {
        m->tx.regs[0]=payload;
        mmio_sync();
    }
    m->seq^=E200_SEQ;
    m->uncertain=1;
    m->tx.regs[2]=m->seq|(op<<28)|arg;
    mmio_sync();
    return wait_ack(m,reply,e);
}

static int control(struct mailbox *m,unsigned op,unsigned arg,uint32_t *reply,gnss_error *e)
{
    int rc=request(m,op,arg,0,reply,e);
    if(rc) return rc;
    if(((*reply>>24)&15u)!=E200_OK) return fail(e,GNSS_E_FORMAT,"E200 control command rejected");
    return 0;
}

static int snapshot(struct mailbox *m,unsigned select,unsigned *state,unsigned *pending,uint32_t *data,gnss_error *e)
{
    uint32_t r;
    int rc=control(m,E200_READ,select,&r,e);
    if(rc) return rc;
    *state=(r>>4)&3u;
    *pending=r&15u;
    *data=m->rx.regs[2];
    if(*pending>GNSS_QUEUE_DEPTH) return fail(e,GNSS_E_FORMAT,"E200 reported invalid pending count");
    return 0;
}

static int open_mailbox(struct mailbox *m,gnss_e200_digital_result *digital,gnss_error *e)
{
    if(has_unified_shell()) {
        if(m->abi!=E200_V4_ABI || digital)
            return fail(e,GNSS_E_FORMAT,"Unified register shell supports the v4 mailbox only");
        if(!open_endpoint(&m->unified,"e200-gnss-regs",E200_REGS_BASE,1) || !unified_id(&m->unified))
            return fail(e,GNSS_E_IO,"Cannot open exclusive E200 unified registers");
        view_endpoint(&m->tx,&m->unified,E200_REGS_MAILBOX_TX);
        view_endpoint(&m->rx,&m->unified,E200_REGS_MAILBOX_RX);
    } else if(!open_endpoint(&m->tx,"gnss-mailbox-tx",UINT64_C(0x43c20000),1) ||
       !open_endpoint(&m->rx,"gnss-mailbox-rx",UINT64_C(0x43c30000),0)) {
        if(digital) digital->blocked=E200_DIGITAL_MAILBOX_UNAVAILABLE;
        return fail(e,GNSS_E_IO,"Cannot open exclusive E200 UIO mailbox (check firmware, permissions and owner)");
    }
    if(digital) {
        int rc=gnss_e200_v4_digital_profile(e);
        if(rc) {digital->blocked=E200_DIGITAL_WRONG_SHELL; return rc;}
    }
    uint32_t reply=m->rx.regs[0];
    if((reply&E200_ABI_MASK)!=m->abi)
        return fail(e,GNSS_E_FORMAT,m->abi==E200_V4_ABI?"v4 ABI unavailable":"v3 ABI unavailable");
    m->seq=reply&E200_SEQ;
    // First read may acknowledge a command left by a previous owner. A
    // second command with the opposite sequence observes the new state.
    return request(m,E200_READ,0,0,&reply,e);
}

struct crc_probe {
    struct mailbox *mailbox;
    unsigned remaining;
    uint32_t response;
};

static int corrupt_crc(void *opaque,unsigned op,unsigned arg,uint32_t word,uint32_t *reply,gnss_error *e)
{
    struct crc_probe *p=opaque;
    if(op==E200_BEGIN) p->remaining=arg & 8191u;
    int last=op==E200_WORD && p->remaining==4;
    if(op==E200_WORD && p->remaining>=4) p->remaining-=4;
    int rc=request(p->mailbox,op,arg,last?word^1u:word,reply,e);
    if(!rc && last) p->response=*reply;
    return rc;
}

static int reject_corrupt_frame(struct mailbox *m,gnss_ps_stream *stream,gnss_error *e)
{
    struct crc_probe probe={.mailbox=m};
    struct e200_transport transport={.request=corrupt_crc,.context=&probe};
    int rc=gnss_ps_stream_service(stream,0,gnss_e200_v4_submit,&transport,e);
    if(rc!=GNSS_E_FORMAT || ((probe.response>>24)&15u)!=E200_CRC)
        return fail(e,GNSS_E_STALE,"Expected the first frame to be rejected by the PL CRC check");
    unsigned state,pending;
    uint32_t commits;
    rc=snapshot(m,0,&state,&pending,&commits,e);
    if(rc) return rc;
    if(state!=E200_IDLE || pending || commits)
        return fail(e,GNSS_E_STALE,"CRC-rejected frame affected the queue");
    puts("E200 v4 CRC: rejected=1 state=IDLE pending=0 committed=0");
    return 0;
}

int gnss_e200_v4_status(gnss_error *e)
{
    struct mailbox m={.tx={.fd=-1},.rx={.fd=-1},.unified={.fd=-1},.abi=E200_V4_ABI};
    static const char *const names[]={"IDLE","RUN","DONE","FAULT"};
    unsigned state=0,pending=0;
    uint32_t commits=0,lo=0,hi=0,iq=0,clips=0;
    int rc=open_mailbox(&m,NULL,e);
    if(!rc) rc=snapshot(&m,0,&state,&pending,&commits,e);
    if(!rc && state!=E200_RUN) {
        const unsigned terminal=state,depth=pending;
        rc=snapshot(&m,1,&state,&pending,&lo,e);
        if(!rc) rc=snapshot(&m,2,&state,&pending,&hi,e);
        if(!rc) rc=snapshot(&m,3,&state,&pending,&iq,e);
        if(!rc) rc=snapshot(&m,4,&state,&pending,&clips,e);
        if(!rc && (state!=terminal || pending!=depth)) rc=fail(e,GNSS_E_STALE,"Mailbox state changed during terminal read");
    }
    if(!rc) {
        printf("E200 v4 STATUS: state=%s pending=%u committed=%" PRIu32,names[state],pending,commits);
        if(state!=E200_RUN)
            printf(" sample=%" PRIu64 " iq=%08" PRIx32 " clipped=%" PRIu32,((uint64_t)hi<<32)|lo,iq,clips);
        putchar('\n');
    }
    close_endpoint(&m.rx);
    close_endpoint(&m.tx);
    close_endpoint(&m.unified);
    return rc;
}

static void stop_handler(int signo) {(void)signo;stopped=1;}

int gnss_e200_tx_cancelled(int fd)
{
    if(fd<0) return 0;
    struct pollfd p={.fd=fd,.events=POLLIN};
    // No commands are read here: EOF or any unexpected traffic cancels.
    return poll(&p,1,0)!=0;
}

struct traced_submit { struct e200_transport *transport; FILE *file; };

static int submit_traced(void *opaque,const uint8_t *bytes,size_t size,int final,gnss_error *e)
{
    struct traced_submit *trace=opaque;
    int rc=gnss_e200_v4_submit(trace->transport,bytes,size,final,e);
    if(!rc && fwrite(bytes,1,size,trace->file)!=size)
        rc=fail(e,GNSS_E_IO,"Cannot write committed GPS1 frame trace");
    return rc;
}

static int service_b1i(const struct e200_b1i_scene *bds, struct e200_transport *transport,
    gnss_ps_stream_info *info, unsigned pending, int cancel_fd, int (*poll_control)(void *),
    void *context, gnss_error *e)
{
    for(;pending<HIGH_WATER;++pending) {
        if(stopped || (poll_control ? poll_control(context) : gnss_e200_tx_cancelled(cancel_fd)))
            return fail(e,GNSS_E_IO,"E200 B1I run cancelled");
        gnss_bds_b1i_block block;
        uint8_t bytes[E200_B1I_BYTES];
        size_t size;
        const uint64_t first=info->next_sample, end=first+RATE/10;
        int rc=gnss_bds_b1i_build_block(&bds->scene,&bds->iono,&bds->pages,first,end,&block);
        if(rc) return fail(e,rc,rc==GNSS_E_STALE ? "Ephemeris outside validity (B1I)" : "Cannot build B1I block");
        rc=e200_b1i_encode(&block,1,1311,first==0,bytes,&size);
        if(rc) return fail(e,rc,"Cannot encode BDS1 mailbox block");
        rc=e200_b1i_submit(transport,bytes,size,e);
        if(rc) return rc;
        info->next_sample=end;
        ++info->frames_submitted;
    }
    return GNSS_OK;
}

static int run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,uint32_t abi,int diagnostic,
    int starve,int crc_probe,FILE *trace_file,int navigation,FILE *iq_trace,
    gnss_e200_digital_result *digital,int stop_fd,int (*control_poll)(void *),void *context,
    const struct e200_b1i_scene *bds,gnss_error *e)
{
    struct mailbox m={.tx={.fd=-1},.rx={.fd=-1},.unified={.fd=-1},.abi=abi};
    struct endpoint nav={.fd=-1};
    struct e200_nav_transport nav_transport={&nav,nav_status,nav_arm,nav_clock,nav_pause};
    struct trace_endpoints capture={.control={.fd=-1},.data={.fd=-1}};
    struct e200_trace_transport capture_transport={&capture,trace_command,trace_status,trace_words,nav_clock,nav_pause};
    int nav_owned=0,capture_owned=0;
    int v4=abi==E200_V4_ABI;
    struct e200_transport transport={.request=request,.context=&m};
    struct traced_submit trace={.transport=&transport,.file=trace_file};
    gnss_ps_submit_fn submit=trace_file?submit_traced:(v4?gnss_e200_v4_submit:gnss_e200_v3_submit);
    void *submit_context=trace_file?(void *)&trace:(void *)&transport;
    gnss_ps_stream *stream=NULL;
    gnss_ps_stream_config cfg={.wire={.generation=1,.amplitudes={.125}},.frame_samples=RATE/10,
        .low_water=LOW_WATER,.high_water=HIGH_WATER};
    gnss_ps_stream_info info={.end_sample=UINT64_MAX};
    struct sigaction action={.sa_handler=stop_handler},old_int,old_term;
    int rc=0,owned=0,int_set=0,term_set=0;
    uint32_t reply,commits,lo,hi,clips=0,iq=0;
    uint64_t starve_sample=0,starve_frames=0;
    struct runtime_stats stats={.min_before_final=GNSS_QUEUE_DEPTH,.previous_stage=GNSS_PS_FRAME_RESULT};
    unsigned state,pending,min_pending=GNSS_QUEUE_DEPTH;
    gnss_scene_info scene_info;
    if(!bds) {
        rc=gnss_scene_get_info(scene,&scene_info,e);
        if(rc) return rc;
        if(!channels || channels>GNSS_WIRE_CHANNELS || scene_info.channels!=channels)
            return fail(e,GNSS_E_RANGE,"Scene does not contain the requested number of GPS channels");
    }
#ifdef E200_WEB12
    if(navigation) {
        const double gain=stop_fd>=0 ? .04*sqrt(8.0/12.0) : e200_ab_gain(getenv("E200_AB_GAIN_MODE"),channels);
        if(!gain || (stop_fd<0 && duration_ms!=120000) || channels>gnss_e200_ab_nav_capacity())
            return fail(e,GNSS_E_RANGE,"A/B requires a supported 120-second lane/gain profile");
        for(unsigned i=0;i<channels;++i) cfg.wire.amplitudes[i]=gain;
    } else
#endif
    if(v4) for(unsigned i=0;i<channels;++i) cfg.wire.amplitudes[i]=.1;
    if(iq_trace && (!navigation || !trace_file || duration_ms!=1))
        return fail(e,GNSS_E_ARGUMENT,"Navigation capture requires duration_ms=1 and both trace files");
    if(navigation && (rc=gnss_e200_v4_nav_profile(e)))
        return rc;
    if(navigation && !bds && scene_info.sample_count<16)
        return fail(e,GNSS_E_RANGE,"Navigation TX requires at least 16 samples");
    if(digital && (rc=gnss_e200_v4_digital_profile(e))) {
        digital->blocked=E200_DIGITAL_WRONG_SHELL;
        return rc;
    }
    rc=open_mailbox(&m,digital,e);
    if(!rc && bds && !endpoint_has_b1i(&m.unified)) rc=fail(e,GNSS_E_FORMAT,"B1I capability missing from PL");
    if(!rc && navigation) {
        if(m.unified.regs) view_endpoint(&nav,&m.unified,E200_REGS_SESSION);
        else if(!open_endpoint(&nav,"gnss-nav-tx",UINT64_C(0x43c60000),1))
            rc=fail(e,GNSS_E_IO,"Cannot open exclusive navigation TX UIO (check profile overlay)");
        if(!rc) {
            rc=gnss_e200_nav_disarm(&nav_transport,e);
            nav_owned=!rc;
        }
    }
    if(!rc && iq_trace) {
        if(m.unified.regs) {
            view_endpoint(&capture.control,&m.unified,E200_REGS_TRACE_CONTROL);
            view_endpoint(&capture.data,&m.unified,E200_REGS_TRACE_DATA);
            capture_owned=1;
        } else if(!open_endpoint(&capture.control,"gnss-nav-trace-control",UINT64_C(0x43c70000),1) ||
           !open_endpoint(&capture.data,"gnss-nav-trace-data",UINT64_C(0x43c80000),0))
            rc=fail(e,GNSS_E_IO,"Cannot open navigation trace UIO (check profile overlay)");
        else capture_owned=1;
    }
    if(!rc) rc=snapshot(&m,0,&state,&pending,&commits,e);
    if(rc) goto end;
    if(digital && (state!=E200_IDLE || pending || commits)) {
        digital->blocked=E200_DIGITAL_NOT_IDLE;
        rc=fail(e,GNSS_E_STALE,"Digital mailbox is not idle; prior run may require recovery");
        goto end;
    }
    sigemptyset(&action.sa_mask);
    stopped=0;
    if(sigaction(SIGINT,&action,&old_int)) {rc=fail(e,GNSS_E_IO,"Cannot install SIGINT handler");goto end;}
    int_set=1;
    if(sigaction(SIGTERM,&action,&old_term)) {rc=fail(e,GNSS_E_IO,"Cannot install SIGTERM handler");goto end;}
    term_set=1;
    if(!bds) rc=gnss_ps_stream_open(scene,&cfg,&stream,e);
    if(rc) goto end;
    owned=1;
    rc=control(&m,E200_CLEAR,0,&reply,e);
    if(rc) goto end;
    if(crc_probe) {
        rc=reject_corrupt_frame(&m,stream,e);
        if(rc) goto end;
    }
    rc=bds ? service_b1i(bds,&transport,&info,0,stop_fd,NULL,context,e) :
        gnss_ps_stream_service(stream,0,submit,submit_context,e);
    if(rc) goto end;
    if(starve) {
        rc=gnss_ps_stream_get_info(stream,&info,e);
        if(rc) goto end;
        if(info.next_sample>=info.end_sample) {rc=fail(e,GNSS_E_RANGE,"Starvation probe requires more than six frames");goto end;}
        starve_sample=info.next_sample;
        starve_frames=info.frames_submitted;
    }
    int64_t start=monotonic_ms(),last_refill=0;
    if(start<0 || stopped || gnss_e200_tx_cancelled(stop_fd)) {rc=fail(e,GNSS_E_IO,"E200 run stopped before ARM");goto end;}
    if(navigation) {
        rc=gnss_e200_nav_wait(&nav_transport,E200_NAV_READY,start+1000,e);
        if(!rc && iq_trace) rc=gnss_e200_trace_arm(&capture_transport,start+1000,e);
        if(!rc) rc=gnss_e200_nav_arm(&nav_transport,start+1000,e);
        if(rc) goto end;
    }
    if(gnss_e200_tx_cancelled(stop_fd)) {rc=fail(e,GNSS_E_IO,"E200 run cancelled before ARM");goto end;}
    rc=control(&m,E200_ARM,0,&reply,e);
    if(rc) goto end;
    if(digital) digital->armed=1;
    if(navigation) log_navigation_time("ARM_ACK",nav_status(&nav));
    if(stop_fd>=0) puts("E200 WEB ARM");
    if(diagnostic) {
        if(!digital) {puts("E200 v4 ARMED"); fflush(stdout);}
        if(clock_ns(&stats.poll_ns)) {rc=fail(e,GNSS_E_IO,"Cannot read diagnostic clock");goto end;}
        if(!bds) gnss_ps_stream_set_observer(stream,stage_timing,&stats);
    }
    for(;;) {
        int64_t now=monotonic_ms();
        if(stopped || now<0 || (duration_ms && now-start>(int64_t)duration_ms+5000) ||
            (control_poll ? control_poll(context) : gnss_e200_tx_cancelled(stop_fd))) {
            rc=fail(e,GNSS_E_IO,"E200 run stopped or exceeded deadline");goto end;
        }
        if(diagnostic) {
            uint64_t ns;
            if(clock_ns(&ns) || ns<stats.poll_ns) {rc=fail(e,GNSS_E_IO,"Invalid diagnostic clock");goto end;}
            uint64_t gap=ns-stats.poll_ns;
            if(gap>stats.max_poll_ns) stats.max_poll_ns=gap;
            stats.poll_ns=ns;
        }
        rc=snapshot(&m,0,&state,&pending,&commits,e);
        if(rc) goto end;
        if(navigation) {
            // Mailbox and DAC status are observed at different instants.
            // Validate terminal counts below instead of comparing their
            // transitional RUN/DONE flags as if they were an atomic snapshot.
            rc=gnss_e200_nav_check(&nav_transport,NULL,e);
            if(rc) goto end;
        }
        if(digital) {
            digital->terminal=(int)state;
            digital->frames=commits;
        }
        if(state==E200_DONE || state==E200_FAULT) break;
        if(state!=E200_RUN) {rc=fail(e,GNSS_E_FORMAT,"Unexpected E200 playback state");goto end;}
        if(diagnostic && !stats.saw_iq) {
            unsigned sampled_state,sampled_pending;
            rc=snapshot(&m,3,&sampled_state,&sampled_pending,&iq,e);
            if(rc) goto end;
            stats.saw_iq=iq!=0;
            if(digital) digital->saw_iq=stats.saw_iq;
        }
        if(pending<min_pending) min_pending=pending;
        rc=bds ? GNSS_OK : gnss_ps_stream_get_info(stream,&info,e);
        if(rc) goto end;
        if(diagnostic && !starve && info.next_sample<info.end_sample) {
            ++stats.observations;
            if(pending<stats.min_before_final) stats.min_before_final=pending;
        }
        if(!starve && pending<=LOW_WATER && info.next_sample<info.end_sample) {
            rc=bds ? service_b1i(bds,&transport,&info,pending,stop_fd,control_poll,context,e) :
                gnss_ps_stream_service(stream,pending,submit,submit_context,e);
            if(rc && rc!=GNSS_E_CAPACITY) goto end;
            int64_t elapsed=monotonic_ms()-now;
            if(elapsed>last_refill) last_refill=elapsed;
        }
        const struct timespec pause={.tv_nsec=1000000};
        nanosleep(&pause,NULL);
    }
    unsigned terminal=state;
    if(navigation && terminal==E200_DONE) {
        int64_t now=monotonic_ms();
        if(now<0) {rc=fail(e,GNSS_E_IO,"Invalid DAC drain clock");goto end;}
        rc=gnss_e200_nav_wait(&nav_transport,E200_NAV_DONE,now+1000,e);
        if(rc) goto end;
        log_navigation_time("DRAINED",nav_status(&nav));
        if(stop_fd>=0) puts("E200 WEB DRAIN");
        printf("E200 navigation TX DRAINED: status=%08" PRIx32 "\n",nav_status(&nav));
    }
    rc=snapshot(&m,1,&state,&pending,&lo,e);
    if(!rc) rc=snapshot(&m,2,&state,&pending,&hi,e);
    if(!rc && v4) rc=snapshot(&m,4,&state,&pending,&clips,e);
    if(!rc && diagnostic) rc=snapshot(&m,3,&state,&pending,&iq,e);
    if(!rc && !bds) rc=gnss_ps_stream_get_info(stream,&info,e);
    if(rc) goto end;
    uint64_t sample=((uint64_t)hi<<32)|lo;
    if(digital) {
        digital->samples=sample;
        digital->clipped=clips;
        digital->counters_valid=state==terminal && !pending;
    }
    if(starve) {
        printf("E200 v4 STARVE: state=%u committed=%" PRIu32 " sample=%" PRIu64 " expected=%" PRIu64
               " pending=%u clipped=%" PRIu32 " saw_nonzero_iq=%u terminal_iq=%08" PRIx32 "\n",
               terminal,commits,sample,starve_sample,pending,clips,stats.saw_iq,iq);
        if(terminal!=E200_FAULT || state!=terminal || sample!=starve_sample || commits!=starve_frames || pending || clips || iq || !stats.saw_iq)
            rc=fail(e,GNSS_E_STALE,"Unexpected E200 starvation outcome");
        goto end;
    }
    if(!digital) {
        printf("E200 %s %s: committed=%" PRIu32 " sample=%" PRIu64 " expected=%" PRIu64
               " min_pending=%u max_refill_ms=%" PRId64,v4?"v4":"v3",terminal==E200_DONE?"DONE":"FAULT",
               commits,sample,info.end_sample,min_pending,last_refill);
        if(v4) printf(" channels=%u clipped=%" PRIu32,channels,clips);
        putchar('\n');
        if(diagnostic) {
            printf("E200 v4 DIAG: prefinal_observations=%u min_prefinal_pending=",stats.observations);
            if(stats.observations) printf("%u",stats.min_before_final); else printf("NA");
            printf(" max_poll_gap_us=%" PRIu64 " rejected_attempts=%u saw_nonzero_iq=%u terminal_iq=%08" PRIx32,
                (stats.max_poll_ns+999)/1000,stats.rejected,stats.saw_iq,iq);
            print_latency("generate",&stats.generate);
            print_latency("encode",&stats.encode);
            print_latency("submit",&stats.submit);
            print_latency("frame",&stats.total);
            putchar('\n');
        }
    }
    if(terminal!=E200_DONE || state!=terminal || sample!=info.end_sample || pending || info.next_sample!=info.end_sample ||
       commits!=info.frames_submitted || (diagnostic && (clips || iq || stats.clock_error)))
        rc=fail(e,GNSS_E_STALE,"E200 drain, samples or digital diagnostics did not match the PS stream");
    if(!rc && iq_trace) {
        unsigned rows=0;
        int64_t now=monotonic_ms();
        if(now<0) rc=fail(e,GNSS_E_IO,"Invalid trace readout clock");
        else rc=gnss_e200_trace_dump(&capture_transport,iq_trace,now+10000,&rows,e);
        if(!rc) printf("E200 navigation TRACE: rows=%u; host GPS1 comparison pending\n",rows);
    }
end:
    // On success EOS has already muted the DAC. On error disarm first,
    // then CLEAR the source; never discard a normal in-flight FIFO tail.
    if(nav_owned) {
        gnss_error cleanup={0};
        int disarm=gnss_e200_nav_disarm(&nav_transport,&cleanup);
        if(disarm && !rc) rc=fail(e,disarm,cleanup.message);
    }
    if(capture_owned) {
        gnss_error cleanup={0};
        int64_t now=monotonic_ms();
        int clear=gnss_e200_trace_disarm(&capture_transport,now<0?0:now+1000,&cleanup);
        if(clear) {
            fprintf(stderr,"E200 trace disarm failed: %s\n",cleanup.message);
            if(!rc) rc=fail(e,clear,cleanup.message);
        }
    }
    if(owned) {
        gnss_error cleanup={0};
        int clear=m.uncertain?wait_ack(&m,&reply,&cleanup):0;
        if(!clear) clear=control(&m,E200_CLEAR,0,&reply,&cleanup);
        if(!clear && diagnostic) {
            clear=snapshot(&m,0,&state,&pending,&commits,&cleanup);
            if(!clear && (state!=E200_IDLE || pending || commits))
                clear=fail(&cleanup,GNSS_E_STALE,"CLEAR did not return to idle");
            if(!clear && !digital) puts("E200 v4 CLEAR: state=IDLE pending=0 committed=0");
        }
        if(digital) digital->cleanup=clear?-1:1;
        if(clear) {
            fprintf(stderr,"E200 session clear failed: %s; check device state before restarting\n",cleanup.message);
            if(!rc) rc=fail(e,GNSS_E_IO,cleanup.message);
        }
    }
    if(term_set) sigaction(SIGTERM,&old_term,NULL);
    if(int_set) sigaction(SIGINT,&old_int,NULL);
    gnss_ps_stream_free(stream);
    close_endpoint(&capture.data);
    close_endpoint(&capture.control);
    close_endpoint(&nav);
    close_endpoint(&m.rx);
    close_endpoint(&m.tx);
    close_endpoint(&m.unified);
    return rc;
}

int gnss_e200_b1i_web_tx(const struct e200_b1i_scene *bds, int cancel_fd,
    int (*control_poll)(void *),void *context,gnss_error *e)
{
    if(!bds || bds->scene.count<4 || bds->scene.count>E200_B1I_LANES || cancel_fd<0 || !control_poll)
        return fail(e,GNSS_E_ARGUMENT,"Invalid B1I scene or session controls");
    return run(NULL,0,bds->scene.count,E200_V4_ABI,1,0,0,NULL,1,NULL,NULL,cancel_fd,control_poll,context,bds,e);
}

int gnss_e200_v3_run(const gnss_scene *scene,uint32_t duration_ms,gnss_error *e)
{
    return run(scene,duration_ms,1,E200_ABI,0,0,0,NULL,0,NULL,NULL,-1,NULL,NULL,NULL,e);
}

int gnss_e200_v4_run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,gnss_error *e)
{
    return run(scene,duration_ms,channels,E200_V4_ABI,0,0,0,NULL,0,NULL,NULL,-1,NULL,NULL,NULL,e);
}

int gnss_e200_v4_diagnose(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,int starve,int crc_probe,gnss_error *e)
{
    return run(scene,duration_ms,channels,E200_V4_ABI,1,starve,crc_probe,NULL,0,NULL,NULL,-1,NULL,NULL,NULL,e);
}

int gnss_e200_v4_trace(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,FILE *trace,gnss_error *e)
{
    if(!trace) return fail(e,GNSS_E_ARGUMENT,"Missing GPS1 frame trace file");
    return run(scene,duration_ms,channels,E200_V4_ABI,1,0,0,trace,0,NULL,NULL,-1,NULL,NULL,NULL,e);
}

int gnss_e200_v4_nav_run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,gnss_error *e)
{
    return run(scene,duration_ms,channels,E200_V4_ABI,1,0,0,NULL,1,NULL,NULL,-1,NULL,NULL,NULL,e);
}

int gnss_e200_v4_web_tx_run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,int cancel_fd,gnss_error *e)
{
    if(cancel_fd<0) return fail(e,GNSS_E_ARGUMENT,"Missing TX cancellation pipe");
    return run(scene,duration_ms,channels,E200_V4_ABI,1,0,0,NULL,1,NULL,NULL,cancel_fd,NULL,NULL,NULL,e);
}

int gnss_e200_v4_web_tx_controlled(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,
    int cancel_fd,int (*control_poll)(void *),void *context,gnss_error *e)
{
    if(cancel_fd<0 || !control_poll) return fail(e,GNSS_E_ARGUMENT,"Missing web TX controls");
    return run(scene,duration_ms,channels,E200_V4_ABI,1,0,0,NULL,1,NULL,NULL,cancel_fd,control_poll,context,NULL,e);
}

int gnss_e200_v4_nav_trace(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,FILE *trace,gnss_error *e)
{
    if(!trace) return fail(e,GNSS_E_ARGUMENT,"Missing GPS1 frame trace file");
    return run(scene,duration_ms,channels,E200_V4_ABI,1,0,0,trace,1,NULL,NULL,-1,NULL,NULL,NULL,e);
}

int gnss_e200_v4_nav_capture(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,FILE *frames,FILE *capture,gnss_error *e)
{
    if(!frames || !capture) return fail(e,GNSS_E_ARGUMENT,"Missing navigation capture files");
    return run(scene,duration_ms,channels,E200_V4_ABI,1,0,0,frames,1,capture,NULL,-1,NULL,NULL,NULL,e);
}

int gnss_e200_v4_digital_run(const gnss_scene *scene,uint32_t duration_ms,unsigned channels,
                            gnss_e200_digital_result *result,gnss_error *e)
{
    if(!result) return fail(e,GNSS_E_ARGUMENT,"Missing digital validation result");
    *result=(gnss_e200_digital_result){.terminal=-1};
    return run(scene,duration_ms,channels,E200_V4_ABI,1,0,0,NULL,0,NULL,result,-1,NULL,NULL,NULL,e);
}
