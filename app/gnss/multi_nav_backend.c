/* Invoke pinned, unmodified upstream source in an isolated translation unit.
 * The local type-only header suppresses the upstream curl API include guard.
 * Upstream symbol names are private to this adapter; its frame scheduler is
 * not part of our API and is not used. MIT source/license retained in reference. */
#include <string.h>
#include "navigation_internal.h"
#include "multi_almanac_types.h"
#define eph2sbf gnss_multi_eph2sbf
#define generateNavMsg gnss_multi_unused_generateNavMsg
#define sbf4_svId gnss_multi_sbf4_svId
#define sbf5_svId gnss_multi_sbf5_svId
#include "../../reference/multi-sdr-gps-sim-core/navmsg.c"
#undef eph2sbf
#undef generateNavMsg
#undef sbf4_svId
#undef sbf5_svId

static void set_bits(uint32_t payload[8],unsigned offset,unsigned n,unsigned value)
{
    for(unsigned k=0;k<n;++k) {
        unsigned b=offset+k,w=b/24,shift=23-b%24;
        payload[w]=(payload[w]&~(1u<<shift))|(((value>>(n-1-k))&1u)<<shift);
    }
}
static void copy_page(gnss_page_bank *out,int sf,int number,const unsigned long words[10])
{
    gnss_lnav_page *p=&out->page[sf-4][number-1];
    p->present=1;p->subframe=(uint8_t)sf;p->number=(uint8_t)number;
    for(int k=0;k<8;++k) p->payload[k]=(uint32_t)(words[k+2]>>6);
}
void gnss_multi_payloads(const gnss_almanac_set *s,const gnss_iono_utc *io,gnss_page_bank *out)
{
    almanac_gps_t alm={0};ephem_t eph={0};ionoutc_t utc={0};
    unsigned long words[N_SBF_PAGE][N_DWRD_SBF];
    eph.toe.week=s->epoch.week;eph.toe.sec=s->epoch.tow;
    for(int k=0;k<32;++k) {
        const gnss_almanac *a=&s->sv[k];almanac_prn_t *b=&alm.sv[k];
        if(!a->present || a->health6==63) continue;
        b->valid=1;b->svid=a->svid;b->health=a->health8;
        b->toa=(gpstime_t){s->epoch.week,s->epoch.tow};b->e=a->ecc;
        /* Actual upstream encoding units are SEM semicircles, despite rad comments. */
        b->delta_i=a->delta_i/GNSS_PI;b->omegadot=a->omgdot/GNSS_PI;
        b->sqrta=a->sqrta;b->omega0=a->omg0/GNSS_PI;b->aop=a->aop/GNSS_PI;
        b->m0=a->m0/GNSS_PI;b->af0=a->af0;b->af1=a->af1;
    }
    utc.vflg=1;utc.alpha0=io->alpha[0];utc.alpha1=io->alpha[1];
    utc.alpha2=io->alpha[2];utc.alpha3=io->alpha[3];
    utc.beta0=io->beta[0];utc.beta1=io->beta[1];utc.beta2=io->beta[2];utc.beta3=io->beta[3];
    utc.A0=io->a0;utc.A1=io->a1;utc.tot=io->tot;utc.wnt=io->utc_week;
    utc.dtls=io->delta_tls;utc.wnlsf=io->leap_week;utc.dn=io->dn;utc.dtlsf=io->delta_tlsf;
    gnss_multi_eph2sbf(eph,utc,&alm,NULL,words);
    for(int k=0;k<24;++k) copy_page(out,5,k+1,words[4+2*k]);
    static const int number[]={2,3,4,5,7,8,9,10};
    for(int k=0;k<8;++k) copy_page(out,4,number[k],words[3+2*(number[k]-1)]);
    copy_page(out,4,18,words[3+17*2]);
    copy_page(out,4,25,words[3+24*2]);copy_page(out,5,25,words[4+24*2]);
    uint32_t *p4=out->page[0][24].payload,*p5=out->page[1][24].payload;
    memset(p4,0,8*sizeof(*p4));memset(p5,0,8*sizeof(*p5));
    p4[0]=0x7F0000;p5[0]=0x730000|((uint32_t)(s->epoch.tow/4096)<<8)|((uint32_t)s->epoch.week%256);
    for(unsigned k=0;k<32;++k) {
        const gnss_almanac *a=&s->sv[k];unsigned h=a->present?a->health6:63;
        unsigned config=a->present?((unsigned)a->as_flag*8+a->config):0;
        set_bits(p4,8+4*k,4,config);
        if(k<24) set_bits(p5,24+6*k,6,h);
        else set_bits(p4,138+6*(k-24),6,h);
    }
}
