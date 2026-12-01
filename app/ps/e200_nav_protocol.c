#include <inttypes.h>
#include <stdio.h>
#include "e200_nav_protocol.h"
static int fail(gnss_error *e,int code,const char *message,uint32_t status)
{
    if(e) {
        *e=(gnss_error){.code=code};
        snprintf(e->message,sizeof(e->message),"%s (NAV status=%08" PRIx32 ")",message,status);
    }
    return code;
}
static int identity(uint32_t status,gnss_error *e)
{
    return (status&UINT32_C(0xffff0000))==E200_NAV_SIGNATURE?0:
        fail(e,GNSS_E_FORMAT,"Expected navigation TX profile",status);
}
int gnss_e200_nav_check(struct e200_nav_transport *t,int *done,gnss_error *e)
{
    uint32_t status=t->status(t->context);
    int rc=identity(status,e);
    if(!rc && (status&8u)) rc=fail(e,GNSS_E_IO,"Navigation TX fault",status);
    if(!rc && done) *done=(status&4u)!=0;
    return rc;
}
int gnss_e200_nav_disarm(struct e200_nav_transport *t,gnss_error *e)
{
    int rc=identity(t->status(t->context),e);
    if(!rc) t->arm(t->context,0);
    return rc;
}
int gnss_e200_nav_wait(struct e200_nav_transport *t,enum e200_nav_phase phase,int64_t deadline,gnss_error *e)
{
    for(;;) {
        uint32_t status=t->status(t->context);
        int rc=identity(status,e);
        if(rc) return rc;
        if(status&8u) return fail(e,GNSS_E_IO,"Navigation TX fault",status);
        int matched=phase==E200_NAV_READY ? (status&0x45u)==64u :
                    phase==E200_NAV_ACCEPTED ? (status&0x45u)==1u : (status&5u)==5u;
        if(matched) return 0;
        int64_t now=t->clock_ms(t->context);
        if(now<0 || now>=deadline || t->pause_poll(t->context))
            return fail(e,GNSS_E_IO,"Navigation TX wait interrupted or timed out",status);
    }
}
int gnss_e200_nav_arm(struct e200_nav_transport *t,int64_t deadline,gnss_error *e)
{
    uint32_t status=t->status(t->context);
    int rc=identity(status,e);
    if(rc) return rc;
    if((status&0x4du)!=64u) return fail(e,GNSS_E_STALE,"Navigation TX is not ready for a new session",status);
    t->arm(t->context,1);
    return gnss_e200_nav_wait(t,E200_NAV_ACCEPTED,deadline,e);
}
