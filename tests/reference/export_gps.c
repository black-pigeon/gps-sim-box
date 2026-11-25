/* Test-only adapter: the MIT reference is never linked into firmware. */
#define main gps_sdr_sim_unused_main
#include "../../reference/gps-sdr-sim/gpssim.c"
#undef main

static void field(const char *name, double value)
{
    printf("\"%s\":%.17g,", name, value);
}

int main(int argc, char **argv)
{
    static ephem_t ephemerides[EPHEM_ARRAY_SIZE][MAX_SAT];
    ionoutc_t iono = {0};
    int first = 1;
    if (argc != 2 || readRinexNavAll(ephemerides, &iono, argv[1]) <= 0)
        return 1;
    printf("{\"ca\":[");
    for (int prn=1; prn<=32; ++prn) {
        int ca[CA_SEQ_LEN];
        codegen(ca,prn);
        printf("%s\"",prn==1?"":",");
        for (int k=0;k<CA_SEQ_LEN;++k) putchar(ca[k]?'1':'0');
        putchar('"');
    }
    printf("],\"states\":[");
    for (int prn=0;prn<MAX_SAT;++prn) {
        ephem_t e=ephemerides[0][prn];
        if (!e.vflg) continue;
        for (int tick=0;tick<3;++tick) {
            gpstime_t t=e.toe;
            double p[3],v[3],clk[2];
            t.sec+=123.45+tick*600;
            satpos(e,t,p,v,clk);
            printf("%s{",first?"":","); first=0;
            field("svid",prn+1); field("week",t.week); field("tow",t.sec);
            printf("\"position\":[%.17g,%.17g,%.17g],",p[0],p[1],p[2]);
            printf("\"velocity\":[%.17g,%.17g,%.17g],",v[0],v[1],v[2]);
            printf("\"clock_s\":%.17g}",clk[0]);
        }
    }
    printf("],\"lnav_words\":[");
    first=1;
    for (unsigned previous=0;previous<4;++previous) {
        for (int terminate=0;terminate<2;++terminate) {
            for (int k=0;k<29;++k) {
                const unsigned long patterns[]={0,0xFFFFFFUL,0x8B0000UL,0x123456UL,0xABCDEFUL};
                unsigned long payload=k<5?patterns[k]:(1UL<<(k-5));
                unsigned long word=computeChecksum(((unsigned long)previous<<30)|(payload<<6),terminate);
                printf("%s{\"previous\":%u,\"terminate\":%d,\"data\":%lu,\"word\":%lu}",
                       first?"":",",previous,terminate,payload,word);
                first=0;
            }
        }
    }
    /* Only SF1-3 field layout is referenced; upstream quantization, URA,
     * flags/pages are not truth. Rate inputs sit 1/4 LSB inside the intended
     * C truncation bucket: exact boundary 3*LSB*PI decodes as 2.99999... here. */
    ephem_t synthetic={0};
    synthetic.toe.week=synthetic.toc.week=2190;
    synthetic.toe.sec=synthetic.toc.sec=518400;
    synthetic.iode=45;synthetic.iodc=301;synthetic.codeL2=2;
    synthetic.af0=-3*POW2_M31;synthetic.af1=7*POW2_M43;
    synthetic.af2=-2*POW2_M55;synthetic.tgd=-4*POW2_M31;
    synthetic.m0=-PI/2;synthetic.omg0=PI/4;synthetic.inc0=PI/8;synthetic.aop=-PI/4;
    synthetic.deltan=3.25*POW2_M43*PI;synthetic.omgdot=-100.25*POW2_M43*PI;synthetic.idot=-9.25*POW2_M43*PI;
    synthetic.crs=-100*POW2_M5;synthetic.crc=200*POW2_M5;
    synthetic.cuc=-30*POW2_M29;synthetic.cus=40*POW2_M29;
    synthetic.cic=-50*POW2_M29;synthetic.cis=60*POW2_M29;
    synthetic.ecc=1000*POW2_M33;synthetic.sqrta=5153.5;
    unsigned long subframes[5][10];
    eph2sbf(synthetic,iono,subframes);
    printf("],\"ephemeris_payloads\":[");
    for (int sf=0;sf<3;++sf) {
        printf("%s[",sf?",":"");
        for (int word=0;word<10;++word)
            printf("%s%lu",word?",":"",subframes[sf][word]>>6);
        printf("]");
    }
    printf("]}\n");
    return first?1:0;
}
