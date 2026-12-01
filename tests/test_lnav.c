/* Tests public behavior: parity, quantized payload, explicit page phase and coverage. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gnss_lnav.h"
#define PI 3.14159265358979323846264338327950288
static gnss_ephemeris fixture(void)
{
    return (gnss_ephemeris){.svid=1,.week=2190,.toc_week=2190,.toe=518400,.toc=518400,
        .iode=45,.iodc=301,.code_l2=2,.ura=2.4,.sqrta=5153.5,.ecc=1000*0x1p-33,
        .m0=-PI/2,.omg0=PI/4,.inc0=PI/8,.aop=-PI/4,.deltan=3*PI*0x1p-43,
        .omgdot=-100*PI*0x1p-43,.idot=-9*PI*0x1p-43,.crs=-100*0x1p-5,.crc=200*0x1p-5,
        .cuc=-30*0x1p-29,.cus=40*0x1p-29,.cic=-50*0x1p-29,.cis=60*0x1p-29,
        .af0=-3*0x1p-31,.af1=7*0x1p-43,.af2=-2*0x1p-55,.tgd=-4*0x1p-31};
}
static void pages(gnss_page_bank *b)
{
    gnss_almanac_set s={.epoch={2190,516096}};
    gnss_iono_utc io={.utc_week=2190,.leap_week=2190,.dn=1,.delta_tls=18,.delta_tlsf=18};
    gnss_interval v={{2190,510000},{2191,8000}};
    assert(!gnss_nav_build_pages(&s,&io,&v,b,NULL,NULL,NULL));
    assert(!gnss_nav_complete_simulation_pages(b,"GPS SIM TEST",NULL));
}
int main(void)
{
    gnss_error err; uint32_t word=0,data=0;uint8_t next=0;
    assert(!gnss_lnav_encode_word(0,0,0,&word,&next,&data,&err) && word==0);
    assert(!gnss_lnav_encode_word(0,1,0,&word,&next,&data,&err) && word==0x3fffffd6);
    assert(!gnss_lnav_decode_word(word,1,&data,&next,&err) && data==0);
    for(unsigned prev=0;prev<4;++prev) for(unsigned term=0;term<2;++term) {
        assert(!gnss_lnav_encode_word(0x8b1234,prev,term,&word,&next,&data,&err));
        uint32_t source=data;assert(!gnss_lnav_decode_word(word,prev,&data,&next,&err) && data==source);
        if(term) assert(next==0);
        for(unsigned k=0;k<30;++k) assert(gnss_lnav_decode_word(word^(1u<<k),prev,&data,&next,&err)==GNSS_E_FORMAT);
    }
    word=123;assert(gnss_lnav_encode_word(0x1000000,0,0,&word,&next,&data,&err) && word==123);
    gnss_ephemeris e=fixture(),back;
    assert(!gnss_eph_quantize(&e,&back,&err));assert(back.af0==e.af0 && back.toe==e.toe);
    e.iodc=504;e.iode=248;assert(gnss_eph_quantize(&e,&back,&err));
    e=fixture();e.toc+=16;assert(gnss_eph_quantize(&e,&back,&err));
    e=fixture();e.m0=PI;assert(gnss_eph_quantize(&e,&back,&err));
    e=fixture();e.af0=-3.5*0x1p-31;assert(!gnss_eph_quantize(&e,&back,&err) && back.af0==-4*0x1p-31);
    e=fixture();
    gnss_page_bank bank;pages(&bank);
    assert(bank.page[0][12].payload[0]==0x748000); /* ID52, AI=10 */
    assert(bank.page[0][16].payload[0]==0x774750); /* ID55, 'G','P' */
    assert(bank.page[0][0].payload[0]==0x790000); /* ID57, reserved0 */
    gnss_page_bank saved=bank;assert(gnss_nav_complete_simulation_pages(&bank,"lowercase",&err));
    assert(!memcmp(&bank,&saved,sizeof(bank)));
    static uint32_t words[1300],a[600],b[700];gnss_lnav_stream s,sa,sb;
    gnss_lnav_options o={0};gnss_gps_time start={2190,518400};
    assert(!gnss_lnav_build_stream(&e,&bank,start,&o,24,26,2,words,1300,&s,&back,&err));
    assert(s.word_count==1300 && s.next==0 && s.end_time.tow==519180);
    assert(!gnss_lnav_build_stream(&e,&bank,start,&o,24,12,2,a,600,&sa,NULL,&err));
    start.tow+=360;
    assert(!gnss_lnav_build_stream(&e,&bank,start,&o,11,14,sa.next,b,700,&sb,NULL,&err));
    assert(!memcmp(words,a,sizeof(a)) && !memcmp(words+600,b,sizeof(b)));
    gnss_lnav_sample sample;
    assert(!gnss_lnav_lookup(&s,(gnss_gps_time){2190,518400.0205},&sample,&err));
    assert(sample.bit_index==1 && sample.code_epoch==20 && fabs(sample.code_phase_chips-511.5)<.001);
    assert(gnss_lnav_lookup(&s,s.end_time,&sample,&err)==GNSS_E_STALE);
    assert(gnss_lnav_lookup(&s,(gnss_gps_time){2190,nextafter(518400.,-INFINITY)},&sample,&err)==GNSS_E_STALE);
    assert(!gnss_lnav_lookup(&s,(gnss_gps_time){2190,nextafter(519180.,-INFINITY)},&sample,&err) && sample.bit_index==38999);
    saved=bank;bank.page[0][1].present=0;memset(words,0xa5,sizeof(words));
    gnss_lnav_stream before=s;gnss_ephemeris prior=back;
    assert(gnss_lnav_build_stream(&e,&bank,(gnss_gps_time){2190,518400},&o,24,26,0,words,1300,&s,&back,&err)==GNSS_E_MISSING);
    assert(words[0]==0xa5a5a5a5 && !memcmp(&s,&before,sizeof(s)) && !memcmp(&back,&prior,sizeof(back)));
    bank=saved;
    assert(gnss_lnav_build_stream(&e,&bank,(gnss_gps_time){2190,518400},&o,1,26,0,words,1299,&s,NULL,&err)==GNSS_E_CAPACITY);
    assert(gnss_lnav_build_stream(&e,&bank,(gnss_gps_time){2191,518400},&o,1,1,0,words,1300,&s,NULL,&err)==GNSS_E_STALE);
    e.toe=e.toc=604768;
    assert(!gnss_lnav_build_stream(&e,&bank,(gnss_gps_time){2190,604770},&o,24,3,0,words,1300,&s,NULL,&err));
    assert(s.end_time.week==2191 && s.end_time.tow==60);
    assert(!gnss_lnav_lookup(&s,(gnss_gps_time){2191,0},&sample,&err) && sample.bit_index==1500);
    assert(!gnss_lnav_lookup(&s,(gnss_gps_time){2191,nextafter(60.,-INFINITY)},&sample,&err)
        && sample.bit_index==4499 && sample.code_epoch==89999);
    assert(gnss_lnav_lookup(&s,s.end_time,&sample,&err)==GNSS_E_STALE);
    /* Give the pages distinct legal SV IDs: default dummy almanacs would all decode as 0. */
    for(unsigned p=1;p<=24;++p) {
        uint32_t *payload=bank.page[1][p-1].payload;
        memset(payload,0,8*sizeof(*payload));
        payload[0]=(1u<<22)|(p<<16);
    }
    const gnss_gps_time last_frame={2190,604770},new_week={2191,0};
    assert(!gnss_lnav_build_stream(&e,&bank,last_frame,&o,10,3,0,words,1300,&s,NULL,&err));
    assert(!gnss_lnav_decode_word(words[92],words[91]&3,&data,&next,&err) && (data>>16&63)==11);
    o.page_policy=GNSS_LNAV_PAGES_WEEK_ALIGNED;
    assert(!gnss_lnav_build_stream(&e,&bank,last_frame,&o,1,3,0,words,1300,&s,NULL,&err));
    assert(s.first_page==10);
    const unsigned page_ids[]={10,1,2};
    for(unsigned f=0;f<3;++f) {
        const unsigned idx=50*f+42;
        assert(!gnss_lnav_decode_word(words[idx],words[idx-1]&3,&data,&next,&err));
        assert((data>>16&63)==page_ids[f]);
    }
    assert(!gnss_lnav_build_stream(&e,&bank,new_week,&o,25,2,0,b,700,&sb,NULL,&err));
    assert(sb.first_page==1 && !memcmp(words+50,b,100*sizeof(*b)));
    o.page_policy=255;
    assert(gnss_lnav_build_stream(&e,&bank,new_week,&o,1,1,0,b,700,&sb,NULL,&err)==GNSS_E_ARGUMENT);
    puts("PS LNAV parity, quantization, pages, stream and lookup passed");
    return 0;
}
