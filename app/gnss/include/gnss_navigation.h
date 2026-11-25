#ifndef GNSS_NAVIGATION_H
#define GNSS_NAVIGATION_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Pure software contract; no MMIO, SDR, network or PL scheduling side effects.
 * All public angles/rates are radians(/second). Times use normalized GPST. */
typedef struct { int32_t week; double tow; } gnss_gps_time;
typedef struct { gnss_gps_time start_time,end_time; } gnss_interval;
enum { GNSS_OK=0,GNSS_E_ARGUMENT,GNSS_E_IO,GNSS_E_FORMAT,GNSS_E_RANGE,
       GNSS_E_STALE,GNSS_E_WEEK,GNSS_E_MISSING,GNSS_E_CAPACITY,GNSS_E_MEMORY };
typedef struct { int code; size_t line; char message[128]; } gnss_error;
typedef struct {
    uint8_t present,svid,health8,health6,config,as_flag;
    uint16_t svn;
    uint8_t ura_index;
    double ecc,delta_i,omgdot,sqrta,omg0,aop,m0,af0,af1;
} gnss_almanac;
typedef struct {
    gnss_gps_time epoch;
    uint32_t count,raw_week,week_modulus;
    gnss_almanac sv[32]; /* index = PRN-1; absent slots have present=0 */
} gnss_almanac_set;
enum { GNSS_SEM_ALL_DATA_BAD=1 };
typedef struct {
    gnss_gps_time scenario;
    uint32_t week_modulus; /* 0=full week; 256/1024=explicit SEM week residue */
    double max_age_s; /* caller policy: >0 and <=28 days, not accuracy guarantee */
    int health_policy; /* must explicitly choose GNSS_SEM_ALL_DATA_BAD */
} gnss_sem_options;
typedef struct {
    double alpha[4],beta[4],a0,a1;
    int32_t utc_week,tot,delta_tls,leap_week,dn,delta_tlsf;
} gnss_iono_utc;
typedef struct {
    uint8_t present,subframe,number;
    uint32_t payload[8]; /* word3..10 source data24; excludes parity */
} gnss_lnav_page;
typedef struct {
    gnss_interval validity;
    gnss_lnav_page page[2][25]; /* SF4/5; reserved/NMCT/message slots absent */
} gnss_page_bank;
/* Output objects are unchanged on failure; error is optional. Do not alias
 * objects of different types. Input/back objects of the same type may alias.
 * Routines have no global writable state; each caller owns its file/buffers. */
int gnss_sem_read(const char *path,const gnss_sem_options *options,
                  gnss_almanac_set *out,gnss_error *error);
int gnss_nav_build_pages(const gnss_almanac_set *almanacs,const gnss_iono_utc *iono_utc,
                         const gnss_interval *validity,gnss_page_bank *pages,
                         gnss_almanac_set *back_almanacs,gnss_iono_utc *back_utc,
                         gnss_error *error);
/* start is the actual page leading edge, not the enclosing SF1 frame time.
 * Checks [start,start+6) against the bank's declared applicability interval. */
int gnss_nav_get_page(const gnss_page_bank *bank,int sf,int number,gnss_gps_time start,
                      uint32_t out[8],gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
