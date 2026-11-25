/* Pure software tests; no hardware initialization or transmit path. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "gnss_navigation.h"
#define PI 3.14159265358979323846264338327950288

static const char *record="25\n80\n0\n0.005886554718017578125 -0.0044727325439453125 -7.275957614183426e-8\n5154.07958984375 -0.14717185497283935546875 0.91246616840362548828125\n-0.41208136081695556640625 -0.00024509429931640625 1.858999176818534e-9\n37\n12\n";
static const char *good="1 TEST.ALM\n143 147456\n\n25\n80\n0\n0.005 -0.004 -7D-8\n5153.5 -0.14 0.9\n-0.4 -0.0002 1D-9\n37\n12\n";
static char temporary[1024];
static void write_file(const char *text)
{
    FILE *f=fopen(temporary,"wb");assert(f);assert(fputs(text,f)>=0);assert(!fclose(f));
}
static gnss_sem_options options(void)
{
    gnss_sem_options o={{2191,147456},256,302400,GNSS_SEM_ALL_DATA_BAD};return o;
}
static void reject_text(const char *text,gnss_sem_options opt,int expected)
{
    gnss_almanac_set out,before;memset(&out,0xA5,sizeof(out));before=out;
    gnss_error error={0};write_file(text);
    int rc=gnss_sem_read(temporary,&opt,&out,&error);
    assert(rc==expected && error.code==rc && error.message[0]);
    assert(memcmp(&out,&before,sizeof(out))==0);
}
static void test_sem(const char *fixture)
{
    gnss_error error;gnss_almanac_set s;gnss_sem_options opt=options();
    write_file(good);assert(gnss_sem_read(temporary,&opt,&s,&error)==0);
    assert(s.count==1 && s.epoch.week==2191 && s.epoch.tow==147456 && s.raw_week==143);
    gnss_almanac *a=&s.sv[24];assert(a->present && a->svid==25 && a->svn==80);
    assert(a->health6==37 && a->health8==229 && a->config==4 && a->as_flag==1);
    assert(fabs(a->delta_i+.004*PI)<1e-16 && fabs(a->omgdot+7e-8*PI)<1e-21);
    opt.week_modulus=1024;write_file("1 TEST\n143 147456\n");
    /* Same residue works across the second 1024-week rollover. */
    write_file(good);assert(gnss_sem_read(temporary,&opt,&s,&error)==0 && s.epoch.week==2191);
    opt.week_modulus=0;
    reject_text(good,opt,GNSS_E_STALE);
    char full[4096];snprintf(full,sizeof(full),"1 TEST\n2191 147456\n%s",record);
    write_file(full);assert(!gnss_sem_read(temporary,&opt,&s,&error) && s.epoch.week==2191);
    opt=options();opt.scenario.week=2319;
    reject_text(good,opt,GNSS_E_WEEK);
    opt=options();opt.scenario.tow+=302401;
    reject_text(good,opt,GNSS_E_STALE);
    opt=options();opt.week_modulus=512;reject_text(good,opt,GNSS_E_ARGUMENT);
    opt=options();opt.max_age_s=NAN;reject_text(good,opt,GNSS_E_ARGUMENT);
    opt=options();opt.health_policy=0;reject_text(good,opt,GNSS_E_ARGUMENT);
    opt=options();
    char cr_header[4096];snprintf(cr_header,sizeof(cr_header),"1 TEST\rXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX\n143 147456\n%s",record);
    reject_text(cr_header,opt,GNSS_E_FORMAT);
    reject_text("0 TEST\n143 147456\n",opt,GNSS_E_FORMAT);
    reject_text("33 TEST\n143 147456\n",opt,GNSS_E_FORMAT);
    reject_text("1 TEST\n256 147456\n",opt,GNSS_E_WEEK);
    reject_text("1 TEST\n143 147457\n",opt,GNSS_E_RANGE);
    reject_text("1 TEST\n143 147456\n25\n80\n0\nNaN 0 0\n",opt,GNSS_E_FORMAT);
    reject_text("1 TEST\n143 147456\n0\n",opt,GNSS_E_FORMAT);
    reject_text("1 TEST\n143 147456\n33\n",opt,GNSS_E_FORMAT);
    reject_text("1 TEST\n143 147456\n25\n80\n16\n",opt,GNSS_E_FORMAT);
    reject_text("1 TEST\n143 147456\n25\n256\n0\n.005 -.004 -7e-8\n5153.5 -.14 .9\n-.4 -.0002 1e-9\n0\n12\n",opt,GNSS_E_FORMAT);
    reject_text("1 TEST\n143 147456\n25\n80\n0\n.01 0 0 extra\n",opt,GNSS_E_FORMAT);
    reject_text("1 TEST\n143 147456\n25\n80\n0\n.01 0 0\n",opt,GNSS_E_FORMAT);
    char text[4096];snprintf(text,sizeof(text),"2 TEST\n143 147456\n%s%s",record,record);
    reject_text(text,opt,GNSS_E_FORMAT);
    snprintf(text,sizeof(text),"1 TEST\n143 147456\n%s%s",record,record);
    reject_text(text,opt,GNSS_E_FORMAT);
    snprintf(text,sizeof(text),"2 TEST\n143 147456\n%s",record);
    reject_text(text,opt,GNSS_E_FORMAT);
    for (int health=0;health<64;++health) {
        snprintf(text,sizeof(text),"1 TEST\r\n143 147456\r\n25\r\n\r\n0\r\n.005 -0.004 -7D-8\r\n5153.5 -0.14 0.9\r\n-0.4 -0.0002 1d-9\r\n%d\r\n12\r\n",health);
        write_file(text);assert(gnss_sem_read(temporary,&opt,&s,&error)==0);
        assert(s.sv[24].health8==(health<32?health:224+health%32));
        assert(s.sv[24].svn==0);
    }
    for (int config=6;config<16;++config) {
        if ((config&7)<6) continue;
        snprintf(text,sizeof(text),"1 TEST\n143 147456\n25\n80\n0\n.005 -.004 -7e-8\n5153.5 -.14 .9\n-.4 -.0002 1e-9\n0\n%d\n",config);
        reject_text(text,opt,GNSS_E_FORMAT);
    }
    /* Real archived SEM residue398 is closest to full week2446. */
    opt=(gnss_sem_options){{2446,61440},1024,302400,GNSS_SEM_ALL_DATA_BAD};
    assert(gnss_sem_read(fixture,&opt,&s,&error)==0);
    assert(s.count==32 && s.raw_week==398 && s.epoch.week==2446 && s.epoch.tow==61440);
    assert(s.sv[0].svn==80 && s.sv[0].config==4 && s.sv[0].as_flag==1);
    assert(fabs(s.sv[0].ecc-2.25925445556641e-3)<1e-18);
}
static gnss_iono_utc iono(void)
{
    gnss_iono_utc io={{13*0x1p-30,-0x1p-27,-0x1p-24,2*0x1p-24},
        {57*2048.,-15*16384.,-65536.,17*65536.},
        -123456789*0x1p-30,-7654321*0x1p-50,2191,147456,18,2200,3,19};return io;
}
static gnss_almanac_set almanac(void)
{
    gnss_almanac_set s={0};s.count=1;s.epoch=(gnss_gps_time){2191,147456};
    gnss_almanac *a=&s.sv[24];
    *a=(gnss_almanac){.present=1,.svid=25,.health8=165,.health6=37,.config=4,.as_flag=1,
        .ecc=12345*0x1p-21,.delta_i=-2345*PI*0x1p-19,.omgdot=-20000*PI*0x1p-38,
        .sqrta=10555555*0x1p-11,.omg0=-1234567*PI*0x1p-23,
        .aop=7654321*PI*0x1p-23,.m0=-3456789*PI*0x1p-23,.af0=-257*0x1p-20,.af1=511*0x1p-38};
    return s;
}
static void test_pages(void)
{
    gnss_error e;gnss_almanac_set a=almanac(),back;
    gnss_iono_utc io=iono(),b;
    gnss_interval v={{2190,518000},{2191,200000}};gnss_page_bank p;
    assert(!gnss_nav_build_pages(&a,&io,&v,&p,&back,&b,&e));
    static const uint32_t want[]={0x593039,0x24F6D7,0xB1E0A5,0xA110A3,0xED2979,0x74CBB1,0xCB40EB,0xDF3FFC};
    assert(!memcmp(want,p.page[0][1].payload,sizeof(want)));
    assert(p.page[0][1].present && !p.page[0][0].present && p.page[0][17].present);
    assert(p.page[1][0].payload[0]==0x40AAAA && p.page[1][0].payload[7]==0xAAAAA8);
    assert((p.page[0][24].payload[5]&63)==37);
    assert(p.page[1][24].payload[1]==0xFFFFFF);
    assert(fabs(back.sv[24].af0-a.sv[24].af0)<1e-20);
    uint32_t payload[8];gnss_gps_time start={2190,518400};
    assert(!gnss_nav_get_page(&p,4,2,start,payload,&e));
    assert(!memcmp(want,payload,sizeof(want)));
    assert(gnss_nav_get_page(&p,4,1,start,payload,&e)==GNSS_E_MISSING);
    assert(gnss_nav_get_page(&p,3,2,start,payload,&e)==GNSS_E_ARGUMENT);
    p.validity=(gnss_interval){{2190,518400},{2190,518406}};
    assert(!gnss_nav_get_page(&p,4,2,start,payload,&e));
    start.tow+=.001;
    memset(payload,0xA5,sizeof(payload));uint32_t before[8];memcpy(before,payload,sizeof(before));
    assert(gnss_nav_get_page(&p,4,2,start,payload,&e)==GNSS_E_STALE);
    assert(!memcmp(before,payload,sizeof(before)));
    gnss_page_bank saved;memset(&p,0xA5,sizeof(p));saved=p;
    gnss_almanac_set saved_back;memset(&back,0xA5,sizeof(back));saved_back=back;
    gnss_iono_utc saved_io;memset(&b,0xA5,sizeof(b));saved_io=b;
    a.sv[24].health6=5;
    assert(gnss_nav_build_pages(&a,&io,&v,&p,&back,&b,&e)==GNSS_E_RANGE);
    assert(!memcmp(&saved,&p,sizeof(p)) && !memcmp(&saved_back,&back,sizeof(back)) && !memcmp(&saved_io,&b,sizeof(b)));
    a=almanac();a.sv[24].m0=NAN;
    assert(gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e)==GNSS_E_RANGE);
    a=almanac();io.leap_week=2319;
    assert(gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e)==GNSS_E_WEEK);
    io=iono();io.alpha[0]=128*0x1p-30;
    assert(gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e)==GNSS_E_RANGE);
    io=iono();io.tot++;
    assert(gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e)==GNSS_E_RANGE);
    io=iono();a.sv[24].health6=63;a.sv[24].health8=255;
    assert(!gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e));
    assert(p.page[0][1].payload[0]==0x40AAAA && (p.page[0][24].payload[5]&63)==63);
    a=almanac();io=iono();
    const double limits[]={-2.,2.-0x1p-30};
    for(unsigned k=0;k<2;++k) {
        io.a0=limits[k];
        a.sv[24].af0=(k?1023:-1024)*0x1p-20;
        a.sv[24].af1=(k?1023:-1024)*0x1p-38;
        assert(!gnss_nav_build_pages(&a,&io,&v,&p,&back,&b,&e));
        assert(b.a0==limits[k] && back.sv[24].af0==a.sv[24].af0);
        assert(p.page[0][17].payload[4]==(k?0x7FFFFF:0x800000));
    }
    io.a0=2.;assert(gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e)==GNSS_E_RANGE);
    io.a0=-2.-0x1p-30;assert(gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e)==GNSS_E_RANGE);
    io=iono();a.sv[24].af1=1024*0x1p-38;
    assert(gnss_nav_build_pages(&a,&io,&v,&p,NULL,NULL,&e)==GNSS_E_RANGE);
}
int main(int argc,char **argv)
{
    assert(argc==3);snprintf(temporary,sizeof(temporary),"%s/sem-test-XXXXXX",argv[2]);
    int fd=mkstemp(temporary);assert(fd>=0);close(fd);
    test_sem(argv[1]);test_pages();assert(!unlink(temporary));
    puts("SEM input and PS semantic page tests passed");return 0;
}
