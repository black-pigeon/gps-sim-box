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
    printf("]}\n");
    return first?1:0;
}
