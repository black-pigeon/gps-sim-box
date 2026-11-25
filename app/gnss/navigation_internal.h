#ifndef GNSS_NAVIGATION_INTERNAL_H
#define GNSS_NAVIGATION_INTERNAL_H
#include "gnss_navigation.h"
#define GNSS_PI 3.14159265358979323846264338327950288
int gnss_fail(gnss_error *e,int code,size_t line,const char *message);
int gnss_time_valid(gnss_gps_time t);
double gnss_time_delta(gnss_gps_time a,gnss_gps_time b);
int gnss_validate_set(const gnss_almanac_set *s,gnss_almanac_set *back,gnss_error *e);
int gnss_validate_utc(const gnss_iono_utc *io,gnss_iono_utc *back,gnss_error *e);
int gnss_validate_interval(gnss_interval v,gnss_error *e);
int gnss_week_in_interval(int32_t week,gnss_interval v,gnss_error *e);
void gnss_multi_payloads(const gnss_almanac_set *s,const gnss_iono_utc *io,gnss_page_bank *out);
#endif
