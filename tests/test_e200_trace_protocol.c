#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "e200_trace_protocol.h"

struct model {
    uint32_t command, ack;
    int pending, enabled, done, overflow, interrupted, bad_tag, no_end;
    int64_t now;
};
static void command(void *opaque,uint32_t value)
{
    struct model *m=opaque;
    m->command=value; m->pending=2;
}
static uint32_t status(void *opaque)
{
    struct model *m=opaque;
    if(m->pending && !--m->pending) {
        m->ack=m->command&0xffff;
        m->enabled=(m->command>>31)!=0;
        if(!m->enabled) m->done=0;
    }
    if(m->enabled && m->now>=4) m->done=1;
    return (m->bad_tag?0:0x00750000u)|m->ack|(m->enabled?0x20000000u:0)|
        (m->done?0x80000000u:0)|(m->overflow?0x40000000u:0);
}
static void words(void *opaque,uint32_t *lo,uint32_t *hi)
{
    struct model *m=opaque;
    unsigned row=m->command&0x3fff;
    if(m->command&0x4000) {
        *lo=row==0?0x33u:row==1?0x000002c6u:(!m->no_end?0x80008104u:0);
        *hi=0;
    } else {
        *lo=row==0?0x1234abcdu:0;
        *hi=row==1?0xff800080u:0;
    }
}
static int64_t clock_ms(void *opaque) { return ((struct model *)opaque)->now; }
static int pause_poll(void *opaque)
{
    struct model *m=opaque;
    ++m->now;
    return m->interrupted;
}
static struct e200_trace_transport transport(struct model *m)
{
    return (struct e200_trace_transport){m,command,status,words,clock_ms,pause_poll};
}
int main(void)
{
    gnss_error e={0};
    struct model m={0};
    struct e200_trace_transport t=transport(&m);
    FILE *file=tmpfile(); assert(file);
    assert(!gnss_e200_trace_arm(&t,100,&e));
    unsigned count=0;
    assert(!gnss_e200_trace_dump(&t,file,100,&count,&e));
    assert(count==3 && ftell(file)==36);
    rewind(file);
    const unsigned char expected[]={
        0xcd,0xab,0x34,0x12,0,0,0,0,0x33,0,0,0,
        0,0,0,0,0x80,0,0x80,0xff,0xc6,2,0,0,
        0,0,0,0,0,0,0,0,4,0x81,0,0x80};
    unsigned char actual[sizeof(expected)];
    assert(fread(actual,1,sizeof(actual),file)==sizeof(actual));
    assert(!memcmp(actual,expected,sizeof(actual)));
    assert(!gnss_e200_trace_disarm(&t,200,&e));
    fclose(file);

    m=(struct model){.bad_tag=1}; t=transport(&m);
    assert(gnss_e200_trace_arm(&t,100,&e));
    m=(struct model){0}; t=transport(&m);
    assert(!gnss_e200_trace_arm(&t,100,&e));
    m.interrupted=1; file=tmpfile(); assert(file);
    assert(gnss_e200_trace_dump(&t,file,100,&count,&e));
    assert(ftell(file)==0); fclose(file);
    m=(struct model){0}; t=transport(&m);
    assert(!gnss_e200_trace_arm(&t,100,&e));
    m.overflow=1; file=tmpfile(); assert(file);
    assert(gnss_e200_trace_dump(&t,file,100,&count,&e));
    assert(ftell(file)==0); fclose(file);
    m=(struct model){0}; t=transport(&m);
    assert(!gnss_e200_trace_arm(&t,100,&e));
    file=tmpfile(); assert(file);
    assert(gnss_e200_trace_dump(&t,file,m.now,&count,&e));
    assert(ftell(file)==0); fclose(file);
    m=(struct model){.no_end=1}; t=transport(&m);
    assert(!gnss_e200_trace_arm(&t,100,&e));
    file=tmpfile(); assert(file);
    assert(gnss_e200_trace_dump(&t,file,100000,&count,&e));
    assert(ftell(file)==16384*12); fclose(file);
    puts("PASS: trace waits for tail, exports LE rows, rejects wrong tag/overflow/timeout/interruption/no end");
    return 0;
}
