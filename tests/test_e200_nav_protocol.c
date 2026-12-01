#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "e200_nav_protocol.h"

struct controller {
    uint32_t status;
    unsigned writes, polls, finish_after;
    int64_t now;
    int fail_pause;
};
static uint32_t status(void *ctx) { return ((struct controller *)ctx)->status; }
static void arm(void *ctx,int enabled)
{
    struct controller *c=ctx;
    ++c->writes;
    c->status=E200_NAV_SIGNATURE|(enabled?1u:64u);
}
static int64_t clock_ms(void *ctx) { return ((struct controller *)ctx)->now; }
static int pause_poll(void *ctx)
{
    struct controller *c=ctx;
    ++c->polls;++c->now;
    if(c->polls==c->finish_after) c->status=E200_NAV_SIGNATURE|5u;
    return c->fail_pause;
}
int main(void)
{
    struct controller c={.status=0x54580040,.finish_after=100};
    struct e200_nav_transport t={&c,status,arm,clock_ms,pause_poll};
    gnss_error e={0};
    assert(gnss_e200_nav_disarm(&t,&e)==GNSS_E_FORMAT && !c.writes);
    c.status=E200_NAV_SIGNATURE|4;
    assert(gnss_e200_nav_arm(&t,10,&e)==GNSS_E_STALE && !c.writes);
    c.status=E200_NAV_SIGNATURE|64;
    assert(!gnss_e200_nav_arm(&t,10,&e) && c.writes==1);
    assert(!gnss_e200_nav_wait(&t,E200_NAV_ACCEPTED,10,&e));
    c.finish_after=3;
    assert(!gnss_e200_nav_wait(&t,E200_NAV_DONE,10,&e) && c.polls==3);
    assert(c.writes==1); /* Waiting for drain never clears/disarms the stream. */
    assert(!gnss_e200_nav_disarm(&t,&e) && c.writes==2);
    assert(!gnss_e200_nav_wait(&t,E200_NAV_READY,10,&e));
    c.status=E200_NAV_SIGNATURE|1;c.finish_after=100;
    assert(gnss_e200_nav_wait(&t,E200_NAV_DONE,5,&e)==GNSS_E_IO && c.now==5);
    c.status=E200_NAV_SIGNATURE|0x29;
    assert(gnss_e200_nav_check(&t,NULL,&e)==GNSS_E_IO && strstr(e.message,"4e540029"));
    c.status=E200_NAV_SIGNATURE|1;c.now=-1;
    assert(gnss_e200_nav_wait(&t,E200_NAV_DONE,10,&e)==GNSS_E_IO);
    c.now=0;c.fail_pause=1;
    assert(gnss_e200_nav_wait(&t,E200_NAV_DONE,10,&e)==GNSS_E_IO);
    c.status=E200_NAV_SIGNATURE|0x29; /* Fault cleanup must still disarm. */
    assert(!gnss_e200_nav_disarm(&t,&e) && c.writes==3);
    return 0;
}
