#include <inttypes.h>
#include "e200_trace_protocol.h"
#define ENABLE UINT32_C(0x80000000)
#define OVERFLOW UINT32_C(0x40000000)
#define ARMED UINT32_C(0x20000000)
#define TAG UINT32_C(0x00750000)
#define STATE UINT32_C(0xe0000000)
#define META UINT32_C(0x4000)
#define ROWS 16384u

static int fail(gnss_error *e,int code,const char *message)
{
    if(e) {
        *e=(gnss_error){.code=code};
        snprintf(e->message,sizeof(e->message),"%s",message);
    }
    return code;
}
static int wait_for(struct e200_trace_transport *t,uint32_t mask,uint32_t value,int64_t deadline,gnss_error *e)
{
    unsigned polls=0;
    for(;;) {
        uint32_t status=t->status(t->context);
        int64_t now=t->clock_ms(t->context);
        if((status&UINT32_C(0x1fff0000))!=TAG)
            return fail(e,GNSS_E_STALE,"Wrong navigation trace signature");
        if(status&OVERFLOW) return fail(e,GNSS_E_RANGE,"Navigation trace overflow");
        if(now<0 || now>=deadline) return fail(e,GNSS_E_IO,"Navigation trace timeout/clock failure");
        if((status&mask)==value) return 0;
        if(!(++polls&7u) && t->pause_poll(t->context))
            return fail(e,GNSS_E_IO,"Navigation trace interrupted");
    }
}
int gnss_e200_trace_disarm(struct e200_trace_transport *t,int64_t deadline,gnss_error *e)
{
    t->command(t->context,0);
    /* Disarming also clears an old overflow. Permit it during this reset. */
    for(;;) {
        uint32_t status=t->status(t->context);
        int64_t now=t->clock_ms(t->context);
        if((status&UINT32_C(0x1fff0000))!=TAG)
            return fail(e,GNSS_E_STALE,"Wrong navigation trace signature");
        if(now<0 || now>=deadline) return fail(e,GNSS_E_IO,"Trace disarm timeout/clock failure");
        if(!(status&STATE)) return 0;
        if(t->pause_poll(t->context)) return fail(e,GNSS_E_IO,"Trace disarm interrupted");
    }
}
int gnss_e200_trace_arm(struct e200_trace_transport *t,int64_t deadline,gnss_error *e)
{
    int rc=gnss_e200_trace_disarm(t,deadline,e);
    if(rc) return rc;
    t->command(t->context,ENABLE);
    return wait_for(t,STATE,ARMED,deadline,e);
}
int gnss_e200_trace_dump(struct e200_trace_transport *t,FILE *file,int64_t deadline,unsigned *rows,gnss_error *e)
{
    if(!file || !rows) return fail(e,GNSS_E_ARGUMENT,"Missing trace output");
    *rows=0;
    int rc=wait_for(t,STATE,ENABLE|ARMED,deadline,e);
    if(rc) return rc;
    for(unsigned n=0;n<ROWS;++n) {
        uint32_t lo,hi,meta,unused;
        t->command(t->context,ENABLE|n);
        rc=wait_for(t,STATE|0xffffu,ENABLE|ARMED|n,deadline,e);
        if(rc) return rc;
        t->words(t->context,&lo,&hi);
        t->command(t->context,ENABLE|META|n);
        rc=wait_for(t,STATE|0xffffu,ENABLE|ARMED|META|n,deadline,e);
        if(rc) return rc;
        t->words(t->context,&meta,&unused);
        const uint32_t words[]={lo,hi,meta};
        uint8_t bytes[12];
        for(unsigned k=0;k<3;++k)
            for(unsigned b=0;b<4;++b) bytes[4*k+b]=(uint8_t)(words[k]>>(8*b));
        if(fwrite(bytes,1,sizeof(bytes),file)!=sizeof(bytes))
            return fail(e,GNSS_E_IO,"Cannot write navigation IQ trace");
        *rows=n+1;
        if(meta&ENABLE) return 0;
    }
    return fail(e,GNSS_E_STALE,"Navigation trace has no end marker");
}
