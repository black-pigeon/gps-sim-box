#include <string.h>
#include "navigation_internal.h"
int gnss_nav_build_pages(const gnss_almanac_set *s,const gnss_iono_utc *io,
                        const gnss_interval *v,gnss_page_bank *out,
                        gnss_almanac_set *back,gnss_iono_utc *back_utc,gnss_error *e)
{
    if(!s || !io || !v || !out) return gnss_fail(e,GNSS_E_ARGUMENT,0,"Missing navigation input/output");
    gnss_almanac_set b;gnss_iono_utc u;gnss_page_bank pages={0};int rc;
    if((rc=gnss_validate_interval(*v,e)) || (rc=gnss_validate_set(s,&b,e))
       || (rc=gnss_validate_utc(io,&u,e)) || (rc=gnss_week_in_interval(s->epoch.week,*v,e))
       || (rc=gnss_week_in_interval(io->utc_week,*v,e)) || (rc=gnss_week_in_interval(io->leap_week,*v,e))) return rc;
    pages.validity=*v;
    gnss_multi_payloads(&b,&u,&pages);
    /* Commit only after all validation and backend work; same-type input and
     * readback pointers may alias without changing the backend's inputs. */
    *out=pages;if(back) *back=b;if(back_utc) *back_utc=u;
    return gnss_fail(e,0,0,"");
}
int gnss_nav_get_page(const gnss_page_bank *bank,int sf,int number,gnss_gps_time start,
                      uint32_t out[8],gnss_error *e)
{
    if(!bank || !out || (sf!=4 && sf!=5) || number<1 || number>25 || !gnss_time_valid(start))
        return gnss_fail(e,GNSS_E_ARGUMENT,0,"Invalid page retrieval request");
    int rc=gnss_validate_interval(bank->validity,e);if(rc) return rc;
    const gnss_lnav_page *p=&bank->page[sf-4][number-1];
    if(!p->present) return gnss_fail(e,GNSS_E_MISSING,0,"Page semantics not provided");
    if(p->present!=1 || p->subframe!=sf || p->number!=number)
        return gnss_fail(e,GNSS_E_FORMAT,0,"Page header/index mismatch");
    static const unsigned ids[]={57,25,26,27,28,57,29,30,31,32,57,62,52,53,54,57,55,56,58,59,57,60,61,62,63};
    unsigned expected=sf==4?ids[number-1]:(number==25?51:(unsigned)number);
    unsigned actual=(p->payload[0]>>16)&63;
    if((p->payload[0]>>22)!=1 || (actual!=expected && !(actual==0 && expected<=32)) || (p->payload[7]&3))
        return gnss_fail(e,GNSS_E_FORMAT,0,"Invalid LNAV data ID/SV ID/tail");
    for(int k=0;k<8;++k)
        if(p->payload[k]>0xFFFFFF) return gnss_fail(e,GNSS_E_FORMAT,0,"Source word exceeds24bits");
    if(actual==0) {
        uint32_t pattern=(p->payload[0]&0x8000)?0xAAAAAA:0x555555;
        if((p->payload[0]&65535)!=(pattern&65535) || p->payload[7]!=(pattern&0xFFFFFC))
            return gnss_fail(e,GNSS_E_FORMAT,0,"Invalid dummy almanac pattern");
        for(int k=1;k<7;++k) if(p->payload[k]!=pattern)
            return gnss_fail(e,GNSS_E_FORMAT,0,"Invalid dummy almanac pattern");
    }
    if(gnss_time_delta(start,bank->validity.start_time)<0 || gnss_time_delta(bank->validity.end_time,start)<6)
        return gnss_fail(e,GNSS_E_STALE,0,"Validity does not cover entire6second page");
    memcpy(out,p->payload,8*sizeof(*out));return gnss_fail(e,0,0,"");
}
