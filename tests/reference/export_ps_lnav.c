/* Production PS output, compared against independent MATLAB encoders. */
#include <stdio.h>
#include <stdlib.h>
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
static void fail(gnss_error e) {fprintf(stderr,"%s\n",e.message);exit(1);}
int main(void)
{
    gnss_page_bank bank;gnss_error e;
    gnss_almanac_set a={.epoch={2190,516096}};
    gnss_iono_utc io={.utc_week=2190,.leap_week=2190,.dn=1,.delta_tls=18,.delta_tlsf=18};
    gnss_interval v={{2190,510000},{2191,8000}};
    if(gnss_nav_build_pages(&a,&io,&v,&bank,NULL,NULL,&e) || gnss_nav_complete_simulation_pages(&bank,"GPS SIM TEST",&e)) fail(e);
    printf("{\"schema\":1,\"word_vectors\":[");int first=1;
    for(unsigned prev=0;prev<4;++prev) for(unsigned term=0;term<2;++term) for(unsigned k=0;k<29;++k) {
        const uint32_t fixed[]={0,0xffffff,0x8b0000,0x123456,0xabcdef};
        uint32_t input=k<5?fixed[k]:1u<<(k-5),word,data;uint8_t next;
        if(gnss_lnav_encode_word(input,prev,term,&word,&next,&data,&e)) fail(e);
        printf("%s{\"previous\":%u,\"terminate\":%u,\"data\":%u,\"word\":%u}",first?"":",",prev,term,input,word);first=0;
    }
    printf("],\"pages\":[");
    for(int sf=0;sf<2;++sf) for(int p=0;p<25;++p) {
        printf("%s[",sf||p?",":"");
        for(int w=0;w<8;++w) printf("%s%u",w?",":"",bank.page[sf][p].payload[w]);
        putchar(']');
    }
    printf("],\"streams\":[");
    gnss_ephemeris ep=fixture();
    gnss_lnav_options o={.aodo=31,.alert=1,.anti_spoof=1,.integrity=1};
    static uint32_t words[1300];
    for(unsigned c=0;c<5;++c) {
        gnss_gps_time t={2190,c==4?604770:518400};
        if(c==4) ep.toe=ep.toc=604768;
        gnss_lnav_stream stream;
        if(gnss_lnav_build_stream(&ep,&bank,t,&o,24,c==4?3:26,c%4,words,1300,&stream,NULL,&e)) fail(e);
        printf("%s{\"week\":%d,\"tow\":%.17g,\"previous\":%u,\"frames\":%u,\"words\":[",c?",":"",t.week,t.tow,c%4,stream.frames);
        for(size_t k=0;k<stream.word_count;++k) printf("%s%u",k?",":"",words[k]);
        printf("]}");
    }
    printf("]}\n");return 0;
}
