#ifndef GNSS_EPHEMERIS_H
#define GNSS_EPHEMERIS_H
#include "gnss_navigation.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Angles/rates in radians, distances in metres, clock terms in seconds. */
typedef struct {
    int32_t svid,week,toc_week,iode,iodc,code_l2,l2_pflag,health;
    double toe,toc,tgd,af0,af1,af2,crs,deltan,m0,cuc,ecc,cus,sqrta;
    double cic,omg0,cis,inc0,crc,aop,omgdot,idot,ura;
    gnss_gps_time transmission; /* RINEX metadata, not an LNAV field */
    uint8_t has_transmission_time;
} gnss_ephemeris;
int gnss_eph_quantize(const gnss_ephemeris *input,gnss_ephemeris *back,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
