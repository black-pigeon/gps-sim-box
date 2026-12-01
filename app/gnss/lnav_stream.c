#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gnss_lnav.h"
#include "navigation_internal.h"
int gnss_lnav_encode_word(uint32_t data,unsigned previous,unsigned terminate,
    uint32_t *word,uint8_t *next,uint32_t *solved,gnss_error *error)
{
    if(data>0xffffff || previous>3 || terminate>1 || !word || !next || !solved)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid LNAV word input/output");
    uint32_t w=gnss_multi_word(data,previous,terminate);
    *solved=(w>>6)^((previous&1)?0xffffff:0);*word=w;*next=(uint8_t)(w&3);
    return gnss_fail(error,0,0,"");
}
int gnss_lnav_decode_word(uint32_t word,unsigned previous,uint32_t *data,uint8_t *next,gnss_error *error)
{
    if(word>0x3fffffff || previous>3 || !data || !next)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid received LNAV word");
    uint32_t d=(word>>6)^((previous&1)?0xffffff:0);
    if(gnss_multi_word(d,previous,0)!=word) return gnss_fail(error,GNSS_E_FORMAT,0,"LNAV parity mismatch");
    *data=d;*next=(uint8_t)(word&3);return gnss_fail(error,0,0,"");
}
int gnss_nav_complete_simulation_pages(gnss_page_bank *bank,const char *message,gnss_error *error)
{
    if(!bank || !message) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing page bank/message");
    int rc=gnss_validate_interval(bank->validity,error);if(rc) return rc;
    size_t length=0;
    while(message[length]) {
        unsigned char ch=(unsigned char)message[length];
        if(length==22 || !((ch>='A' && ch<='Z') || (ch>='0' && ch<='9') || ch==248
           || ch==34 || strchr(" +-./:'",ch)))
            return gnss_fail(error,GNSS_E_FORMAT,0,"Special message exceeds 22 permitted ICD characters");
        ++length;
    }
    gnss_page_bank temp=*bank;
    static const uint8_t ids[]={57,25,26,27,28,57,29,30,31,32,57,62,52,53,54,57,55,56,58,59,57,60,61,62,63};
    for(int sf=4;sf<=5;++sf) for(int p=1;p<=25;++p) {
        gnss_lnav_page *page=&temp.page[sf-4][p-1];
        if(page->present) continue;
        unsigned id=sf==4?ids[p-1]:(p==25?51:(unsigned)p);
        if(sf==5 || id<=32 || p==18 || p==25)
            return gnss_fail(error,GNSS_E_MISSING,0,"Missing required almanac/UTC/health page");
        *page=(gnss_lnav_page){.present=1,.subframe=4,.number=(uint8_t)p};
        page->payload[0]=0x400000|(id<<16);
        if(p==13) page->payload[0]|=0x8000; /* AI10: no NMCT available. */
        if(p==17) for(unsigned k=0;k<22;++k) {
            unsigned ch=k<length?(unsigned char)message[k]:' ';
            unsigned bit=8+k*8;
            page->payload[bit/24]|=ch<<(16-bit%24);
        }
    }
    uint32_t payload[8];
    for(int sf=4;sf<=5;++sf) for(int p=1;p<=25;++p)
        if((rc=gnss_nav_get_page(&temp,sf,p,temp.validity.start_time,payload,error))) return rc;
    *bank=temp;return gnss_fail(error,0,0,"");
}
static gnss_gps_time add_seconds(gnss_gps_time t,double seconds)
{
    double tow=t.tow+seconds,whole=floor(tow/604800.);
    t.week+=(int32_t)whole;t.tow=tow-whole*604800.;return t;
}
static unsigned page_at(gnss_gps_time time,unsigned first_page,unsigned index,unsigned policy)
{
    if(policy==GNSS_LNAV_PAGES_WEEK_ALIGNED) return ((unsigned)time.tow/30)%25+1;
    return (first_page-1+index)%25+1;
}
int gnss_lnav_build_stream(const gnss_ephemeris *e,const gnss_page_bank *bank,
    gnss_gps_time start,const gnss_lnav_options *o,unsigned first_page,unsigned frames,
    unsigned previous,uint32_t *words,size_t capacity,gnss_lnav_stream *out,
    gnss_ephemeris *back,gnss_error *error)
{
    if(!e || !bank || !o || !words || !out || !gnss_time_valid(start) || fmod(start.tow,30)
       || o->page_policy>GNSS_LNAV_PAGES_WEEK_ALIGNED
       || (o->page_policy==GNSS_LNAV_PAGES_EXPLICIT && (first_page<1 || first_page>25))
       || frames<1 || frames>240 || previous>3
       || o->fit_flag>1 || o->aodo>31 || o->alert>1 || o->anti_spoof>1 || o->integrity>1)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid LNAV stream input");
    size_t count=50*frames;
    if(capacity<count) return gnss_fail(error,GNSS_E_CAPACITY,0,"LNAV word buffer too small");
    gnss_ephemeris q;int rc=gnss_eph_quantize(e,&q,error);if(rc) return rc;
    if(q.iode>=240 && !o->fit_flag) return gnss_fail(error,GNSS_E_RANGE,0,"IODC requires extended fit flag");
    gnss_gps_time end=add_seconds(start,30*frames);
    if((rc=gnss_eph_age(&q,start,error)) || (rc=gnss_eph_age(&q,end,error))) return rc;
    uint32_t scratch[8];
    /* A full bank must be explicitly provided, even for a shorter request. */
    for(int sf=4;sf<=5;++sf) for(int p=1;p<=25;++p)
        if((rc=gnss_nav_get_page(bank,sf,p,bank->validity.start_time,scratch,error))) return rc;
    uint32_t *temp=malloc(count*sizeof(*temp));
    if(!temp) return gnss_fail(error,GNSS_E_MEMORY,0,"Cannot allocate LNAV transaction buffer");
    uint32_t source[3][10];gnss_multi_ephemeris(&q,source);
    unsigned state=previous;
    for(unsigned f=0;f<frames;++f) {
        gnss_gps_time t=add_seconds(start,30*f);
        unsigned page=page_at(t,first_page,f,o->page_policy);
        for(unsigned sf=1;sf<=5;++sf) {
            uint32_t data[10]={0};
            if(sf<=3) memcpy(data,source[sf-1],sizeof(data));
            else if((rc=gnss_nav_get_page(bank,(int)sf,(int)page,add_seconds(t,6*(sf-1)),data+2,error))) {
                free(temp);return rc;
            }
            data[0]=0x8b0000|((unsigned)o->integrity<<1);
            data[1]=(((unsigned)(t.tow/6)+sf)%100800<<7)|((unsigned)o->alert<<6)
                |((unsigned)o->anti_spoof<<5)|(sf<<2);
            if(sf==1) data[2]=(data[2]&0x3fff)|((uint32_t)(t.week%1024)<<14);
            if(sf==2) data[9]|=((unsigned)o->fit_flag<<7)|((unsigned)o->aodo<<2);
            for(unsigned w=0;w<10;++w) {
                uint32_t encoded=gnss_multi_word(data[w],state,w==1 || w==9);
                temp[f*50+(sf-1)*10+w]=encoded;state=encoded&3;
            }
        }
    }
    gnss_lnav_stream result={.start_time=start,.end_time=end,.words=words,.word_count=count,
        .frames=frames,.first_page=page_at(start,first_page,0,o->page_policy),
        .previous=(uint8_t)previous,.next=(uint8_t)state};
    memcpy(words,temp,count*sizeof(*words));free(temp);*out=result;if(back) *back=q;
    return gnss_fail(error,0,0,"");
}
static double ulp(double x) {return nextafter(x,INFINITY)-x;}
int gnss_lnav_lookup(const gnss_lnav_stream *s,gnss_gps_time t,gnss_lnav_sample *out,gnss_error *error)
{
    if(!s || !out || !s->words || s->frames<1 || s->frames>240 || s->word_count!=50*s->frames
       || s->first_page<1 || s->first_page>25 || s->previous>3 || s->next>3
       || !gnss_time_valid(s->start_time) || !gnss_time_valid(s->end_time) || !gnss_time_valid(t)
       || gnss_time_delta(s->end_time,s->start_time)!=s->frames*30.)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid LNAV stream view/time");
    /* Test normalized endpoints before arithmetic: subtraction across a week
     * can round a valid final instant up to the exclusive end. */
    if(t.week<s->start_time.week || (t.week==s->start_time.week && t.tow<s->start_time.tow)
       || t.week>s->end_time.week || (t.week==s->end_time.week && t.tow>=s->end_time.tow))
        return gnss_fail(error,GNSS_E_STALE,0,"Time outside LNAV stream coverage");
    double limit=s->word_count*600.;
    double ms=(double)(((long double)t.week-s->start_time.week)*604800.L
        +(long double)t.tow-s->start_time.tow)*1000;
    ms=fmax(0,fmin(ms,nextafter(limit,-INFINITY)));
    double tolerance=4*ulp(fmax(1,fmax(fabs(t.tow),fabs(s->start_time.tow))))*1000+4*ulp(fmax(1,fabs(ms)));
    double nearest=round(ms);if(nearest<limit && fabs(nearest-ms)<=tolerance) ms=nearest;
    uint64_t epoch=(uint64_t)floor(ms),bit=epoch/20;
    uint32_t w=s->words[bit/30];
    if(w>0x3fffffff) return gnss_fail(error,GNSS_E_FORMAT,0,"Invalid LNAV stream word");
    uint8_t value=(uint8_t)((w>>(29-bit%30))&1);
    *out=(gnss_lnav_sample){.bit_index=bit,.code_epoch=epoch,.bit=value,.sign=(int8_t)(1-2*value),.code_phase_chips=(ms-epoch)*1023};
    return gnss_fail(error,0,0,"");
}
