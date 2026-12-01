#ifndef GNSS_LNAV_H
#define GNSS_LNAV_H
#include "gnss_ephemeris.h"
#ifdef __cplusplus
extern "C" {
#endif
/* aodo is a 5-bit broadcast index, not seconds. page_policy controls SF4/SF5. */
enum { GNSS_LNAV_PAGES_EXPLICIT=0, GNSS_LNAV_PAGES_WEEK_ALIGNED=1 };
typedef struct { uint8_t fit_flag,aodo,alert,anti_spoof,integrity,page_policy; } gnss_lnav_options;
typedef struct {
    gnss_gps_time start_time,end_time;
    const uint32_t *words; /* caller-owned flat [frame][5 subframes][10 words] */
    size_t word_count;
    unsigned frames,first_page;
    uint8_t previous,next;
} gnss_lnav_stream;
typedef struct {
    uint64_t bit_index,code_epoch;
    uint8_t bit;
    int8_t sign;
    double code_phase_chips;
} gnss_lnav_sample;
/* On any failure outputs are unchanged. Output objects must not overlap,
 * except same-type input/back may alias. Stream storage lives with the caller.
 * Calls are pure software; no clock, hardware, or global mutable state. */
int gnss_lnav_encode_word(uint32_t data,unsigned previous,unsigned terminate,
    uint32_t *word,uint8_t *next,uint32_t *solved_data,gnss_error *error);
int gnss_lnav_decode_word(uint32_t word,unsigned previous,
    uint32_t *data,uint8_t *next,gnss_error *error);
/* Explicit simulation policy: reserved body=0, NMCT unavailable, message padded
 * to 22 allowed bytes. Fill only missing non-almanac SF4 slots; preserve others.
 * Message is an ICD byte string (degree sign is single byte 0xF8, not UTF-8). */
int gnss_nav_complete_simulation_pages(gnss_page_bank *bank,const char *message,gnss_error *error);
/* 1..240 complete frames at a normalized 30-second boundary. A complete bank
 * is required. Capacity is in uint32 words (50 per frame). Explicit phase
 * uses first_page and continues across weeks. Week-aligned phase derives each
 * page from the frame's time of week and ignores first_page. The stream reports
 * the effective first page. Transmitted HOW and week track the actual time. */
int gnss_lnav_build_stream(const gnss_ephemeris *e,const gnss_page_bank *bank,
    gnss_gps_time start,const gnss_lnav_options *options,unsigned first_page,unsigned frames,
    unsigned previous,uint32_t *words,size_t capacity,gnss_lnav_stream *out,
    gnss_ephemeris *back,gnss_error *error);
int gnss_lnav_lookup(const gnss_lnav_stream *stream,gnss_gps_time signal_time,
    gnss_lnav_sample *out,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
