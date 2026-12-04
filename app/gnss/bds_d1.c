#include <math.h>
#include <string.h>
#include "gnss_bds_d1.h"
#include "navigation_internal.h"

static int validate_bits(const uint8_t *bits, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if (bits[i] > 1) return GNSS_E_FORMAT;
    return GNSS_OK;
}

/* B1I ICD sections 5.1.3 and 5.2.2: systematic BCH(15,11,1), MSB first. */
static unsigned bch15(const uint8_t *bits)
{
    unsigned word = 0;
    for (unsigned i = 0; i < 11; ++i) word = (word << 1) | bits[i];
    word <<= 4;
    unsigned remainder = word;
    for (int i = 10; i >= 0; --i)
        if (remainder & (0x10u << i)) remainder ^= 0x13u << i;
    return word | remainder;
}

int gnss_bds_d1_encode(const uint8_t *info, size_t count, uint8_t *bits, size_t capacity)
{
    if (!info || !bits || count != GNSS_BDS_D1_INFO_BITS) return GNSS_E_ARGUMENT;
    if (capacity < GNSS_BDS_D1_WIRE_BITS) return GNSS_E_CAPACITY;
    int status = validate_bits(info, count);
    if (status) return status;

    /* Word 1 is not interleaved; its first 15 bits are uncoded. */
    unsigned first = bch15(info + 15);
    for (unsigned i = 0; i < 15; ++i) {
        bits[i] = info[i];
        bits[15 + i] = (first >> (14 - i)) & 1u;
    }
    for (unsigned word = 0; word < 9; ++word) {
        const uint8_t *input = info + 26 + 22 * word;
        uint8_t *output = bits + 30 + 30 * word;
        unsigned even = bch15(input), odd = bch15(input + 11);
        for (unsigned i = 0; i < 15; ++i) {
            output[2 * i] = (even >> (14 - i)) & 1u;
            output[2 * i + 1] = (odd >> (14 - i)) & 1u;
        }
    }
    return GNSS_OK;
}

int gnss_bds_d1_expand_nh(const uint8_t *bits, size_t count, uint8_t *symbols, size_t capacity)
{
    static const uint8_t nh[GNSS_BDS_D1_NH_SYMBOLS] = {
        0, 0, 0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1, 0, 0, 1, 1, 1, 0
    };
    if (!bits || !symbols) return GNSS_E_ARGUMENT;
    if (count > capacity / GNSS_BDS_D1_NH_SYMBOLS) return GNSS_E_CAPACITY;
    int status = validate_bits(bits, count);
    if (status) return status;
    for (size_t i = 0; i < count; ++i)
        for (unsigned k = 0; k < GNSS_BDS_D1_NH_SYMBOLS; ++k)
            symbols[i * GNSS_BDS_D1_NH_SYMBOLS + k] = bits[i] ^ nh[k];
    return GNSS_OK;
}

typedef struct {
    uint8_t bits[GNSS_BDS_D1_INFO_BITS];
    unsigned used;
    int status;
} d1_writer;

static void put(d1_writer *w, unsigned width, uint32_t value)
{
    if (w->status != GNSS_OK) return;
    if (width > sizeof(w->bits) - w->used) {
        w->status = GNSS_E_CAPACITY;
        return;
    }
    for (unsigned i = width; i > 0; --i)
        w->bits[w->used++] = (value >> (i - 1)) & 1u;
}

static void put_quantized(d1_writer *w, unsigned width, double units, bool signed_field)
{
    if (w->status != GNSS_OK) return;
    double end = ldexp(1, width - signed_field);
    double raw = round(units);
    if (!isfinite(raw) || raw < (signed_field ? -end : 0) || raw >= end) {
        w->status = GNSS_E_RANGE;
        return;
    }
    put(w, width, (uint32_t)(int64_t)raw);
}

static void put_scaled(d1_writer *w, unsigned width, double value, int lsb)
{
    put_quantized(w, width, ldexp(value, -lsb), true);
}

static void d1_header(d1_writer *w, unsigned index, uint32_t sow)
{
    put(w, 11, 0x712);
    put(w, 4, 0);
    put(w, 3, index);
    put(w, 20, sow);
}

static bool time_valid(gnss_bdt_time time, unsigned quantum)
{
    return time.week >= 0 && time.sow >= 0 && time.sow < GNSS_BDT_WEEK_SECONDS
           && fmod(time.sow, quantum) == 0;
}

static bool same_time_era(gnss_bdt_time epoch, gnss_bdt_time reference)
{
    /* TOE/TOC broadcasts omit their own week; the receiver infers each from SOW. */
    double delta = ((double)epoch.week - reference.week) * GNSS_BDT_WEEK_SECONDS
                   + (epoch.sow - reference.sow);
    return fabs(delta) < GNSS_BDT_WEEK_SECONDS / 2.0;
}

static unsigned accuracy_index(double accuracy)
{
    static const double upper[] = {
        2.40, 3.40, 4.85, 6.85, 9.65, 13.65, 24, 48, 96, 192, 384, 768, 1536, 3072, 6144
    };
    for (unsigned i = 0; i < sizeof(upper) / sizeof(upper[0]); ++i)
        if (accuracy <= upper[i]) return i;
    return 15;
}

int gnss_bds_d1_ephemeris(const gnss_bds_ephemeris *e, const gnss_bds_iono *iono,
                         gnss_bdt_time start, uint8_t subframes[3][GNSS_BDS_D1_WIRE_BITS])
{
    if (!e || !subframes) return GNSS_E_ARGUMENT;
    if (!iono) return GNSS_E_MISSING;
    if (!gnss_bds_d1_eligible(e) || e->aode > 31 || e->aodc > 31
        || !time_valid(start, 30) || !time_valid(e->toc, 8) || !time_valid(e->toe, 8)
        || !same_time_era(start, e->toc) || !same_time_era(start, e->toe)
        || !isfinite(e->accuracy_m) || e->accuracy_m <= 0
        || !(e->ecc >= 0 && e->ecc < 0.5) || !(e->sqrt_a > 0 && e->sqrt_a < 8192)) return GNSS_E_RANGE;

    d1_writer packed[3] = {0};
    for (unsigned i = 0; i < 3; ++i) d1_header(&packed[i], i + 1, (uint32_t)start.sow + i * 6);
    uint32_t toe = (uint32_t)e->toe.sow / 8;

    /* ICD B1I 3.0 Fig. 5-8 through 5-10, in information-bit order.
     * Word parity and interleaving are applied once all three frames validate. */
    d1_writer *w = &packed[0];
    put(w, 1, e->sat_h1);
    put(w, 5, e->aodc);
    put(w, 4, accuracy_index(e->accuracy_m));
    put(w, 13, (uint32_t)start.week & 0x1fffu);
    put(w, 17, (uint32_t)e->toc.sow / 8);
    put_quantized(w, 10, e->tgd1 / 1e-10, true);
    put_quantized(w, 10, e->tgd2 / 1e-10, true);
    static const int alpha_lsb[] = {-30, -27, -24, -24}, beta_lsb[] = {11, 14, 16, 16};
    for (unsigned i = 0; i < 4; ++i) put_scaled(w, 8, iono->alpha[i], alpha_lsb[i]);
    for (unsigned i = 0; i < 4; ++i) put_scaled(w, 8, iono->beta[i], beta_lsb[i]);
    put_scaled(w, 11, e->af2, -66);
    put_scaled(w, 24, e->af0, -33);
    put_scaled(w, 22, e->af1, -50);
    put(w, 5, e->aode);

    w = &packed[1];
    put_scaled(w, 16, e->delta_n / GNSS_PI, -43);
    put_scaled(w, 18, e->cuc, -31);
    put_scaled(w, 32, e->m0 / GNSS_PI, -31);
    put_quantized(w, 32, ldexp(e->ecc, 33), false);
    put_scaled(w, 18, e->cus, -31);
    put_scaled(w, 18, e->crc, -6);
    put_scaled(w, 18, e->crs, -6);
    put_quantized(w, 32, ldexp(e->sqrt_a, 19), false);
    put(w, 2, toe >> 15);

    w = &packed[2];
    put(w, 15, toe);
    put_scaled(w, 32, e->i0 / GNSS_PI, -31);
    put_scaled(w, 18, e->cic, -31);
    put_scaled(w, 24, e->omega_dot / GNSS_PI, -43);
    put_scaled(w, 18, e->cis, -31);
    put_scaled(w, 14, e->idot / GNSS_PI, -43);
    put_scaled(w, 32, e->omega0 / GNSS_PI, -31);
    put_scaled(w, 32, e->omega / GNSS_PI, -31);
    put(w, 1, 0);

    uint8_t result[3][GNSS_BDS_D1_WIRE_BITS];
    for (unsigned i = 0; i < 3; ++i) {
        if (packed[i].status != GNSS_OK) return packed[i].status;
        int status = gnss_bds_d1_encode(packed[i].bits, packed[i].used, result[i], sizeof(result[i]));
        if (status != GNSS_OK) return status;
    }
    memcpy(subframes, result, sizeof(result));
    return GNSS_OK;
}

static void page_header(d1_writer *w, unsigned sf, uint32_t sow, unsigned page)
{
    d1_header(w, sf, sow);
    put(w, 1, 0);
    put(w, 7, page);
}

static void page_almanac(d1_writer *w, const gnss_bds_d1_pages *p, unsigned prn, unsigned tail)
{
    const gnss_bds_d1_almanac *a = &p->almanac[prn - 1];
    if (a->present) {
        if (!(a->sqrt_a > 0 && a->sqrt_a < 8192) || !(a->ecc >= 0 && a->ecc < 0.0625)) {
            w->status = GNSS_E_RANGE;
            return;
        }
        put_quantized(w, 24, ldexp(a->sqrt_a, 11), false);
        put_scaled(w, 11, a->a1, -38);
        put_scaled(w, 11, a->a0, -20);
        put_scaled(w, 24, a->omega0 / GNSS_PI, -23);
        put_quantized(w, 17, ldexp(a->ecc, 21), false);
        put_scaled(w, 16, a->delta_i / GNSS_PI, -19);
        put(w, 8, (uint32_t)p->almanac_epoch.sow / 4096);
        put_scaled(w, 17, a->omega_dot / GNSS_PI, -38);
        put_scaled(w, 24, a->omega / GNSS_PI, -23);
        put_scaled(w, 24, a->m0 / GNSS_PI, -23);
    } else {
        /* Invalid zero semi-major axis: no orbit is advertised. */
        w->used = 222;
    }
    put(w, 2, tail);
}

static void page_health(d1_writer *w, const gnss_bds_d1_pages *p, unsigned first, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        unsigned prn = first + i;
        unsigned health = prn > 63 ? 0 : p->almanac[prn - 1].present ? p->health[prn - 1] : 0x100;
        if (health > 0x1ff) {
            w->status = GNSS_E_RANGE;
            return;
        }
        put(w, 9, health);
    }
}

static void page_utc(d1_writer *w, const gnss_bds_d1_utc *utc, int32_t week)
{
    if (!utc->present) {
        w->status = GNSS_E_MISSING;
        return;
    }
    if (utc->leap_week < 0 || fabs((double)utc->leap_week - week) > 127 || utc->leap_day > 6) {
        w->status = GNSS_E_RANGE;
        return;
    }
    put(w, 8, (uint8_t)utc->leap_before);
    put(w, 8, (uint8_t)utc->leap_after);
    put(w, 8, (uint32_t)utc->leap_week & 255);
    put_scaled(w, 32, utc->a0_s, -30);
    put_scaled(w, 24, utc->a1_sps, -50);
    put(w, 8, utc->leap_day);
}

int gnss_bds_d1_side_pages(const gnss_bds_d1_pages *pages, gnss_bdt_time start,
                          uint8_t subframes[2][GNSS_BDS_D1_WIRE_BITS])
{
    if (!pages || !subframes) return GNSS_E_ARGUMENT;
    if (!time_valid(start, 30) || !time_valid(pages->almanac_epoch, 4096)) return GNSS_E_RANGE;
    unsigned sow = (unsigned)start.sow, frame = sow / 30;
    unsigned page = frame % 24 + 1, group = (frame / 24) % 3 + 1;
    d1_writer packed[2] = {0};
    page_header(&packed[0], 4, sow + 18, page);
    page_almanac(&packed[0], pages, page, pages->extended ? 3 : 0);
    d1_writer *w = &packed[1];
    page_header(w, 5, sow + 24, page);
    /* ICD Fig. 5-11-1 through 5-11-7, after removing each word's parity. */
    if (page <= 6) page_almanac(w, pages, page + 24, pages->extended ? 3 : 0);
    else if (page == 7) page_health(w, pages, 1, 19);
    else if (page == 8) {
        page_health(w, pages, 20, 11);
        put(w, 8, (uint32_t)pages->almanac_epoch.week & 255);
        put(w, 8, (uint32_t)pages->almanac_epoch.sow / 4096);
    } else if (page == 10) page_utc(w, &pages->utc, start.week);
    else if (page >= 11 && pages->extended) {
        unsigned first = 31 + (group - 1) * 13;
        unsigned prn = first + page - 11;
        if (page == 24) {
            page_health(w, pages, first, 13);
            put(w, 2, group);
        } else if (prn <= 63) page_almanac(w, pages, prn, group);
    }
    uint8_t result[2][GNSS_BDS_D1_WIRE_BITS];
    for (unsigned i = 0; i < 2; ++i) {
        if (packed[i].status != GNSS_OK) return packed[i].status;
        int rc = gnss_bds_d1_encode(packed[i].bits, GNSS_BDS_D1_INFO_BITS, result[i], sizeof(result[i]));
        if (rc) return rc;
    }
    memcpy(subframes, result, sizeof(result));
    return GNSS_OK;
}

int gnss_bds_d1_frame(const gnss_bds_ephemeris *eph, const gnss_bds_iono *iono,
                      const gnss_bds_d1_pages *pages, gnss_bdt_time start,
                      uint8_t subframes[5][GNSS_BDS_D1_WIRE_BITS])
{
    if (!subframes) return GNSS_E_ARGUMENT;
    uint8_t result[5][GNSS_BDS_D1_WIRE_BITS];
    int rc = gnss_bds_d1_ephemeris(eph, iono, start, result);
    if (!rc) rc = gnss_bds_d1_side_pages(pages, start, result + 3);
    if (rc) return rc;
    memcpy(subframes, result, sizeof(result));
    return GNSS_OK;
}
