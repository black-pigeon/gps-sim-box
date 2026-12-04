#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "gnss_bds_d1.h"

/* Each mutation preserves the on-disk fixed-width field, unless truncating. */
static void variant(const char *source, const char *dest, int change)
{
    FILE *in = fopen(source, "rb"), *out = fopen(dest, "wb");
    assert(in && out);
    char line[256];
    unsigned c19 = 0;
    while (fgets(line, sizeof(line), in)) {
        if (!strncmp(line, "C19 ", 4)) c19 = 1;
        if (change == 1 && c19 == 1) memcpy(line + 4, "2026 11 28 23 59 52", 19);
        if (change == 1 && c19 == 4) memcpy(line + 4, " 0.000000000000e+00", 19);
        if (change == 1 && c19 == 6) memcpy(line + 42, " 1.091000000000e+03", 19);
        if (change == 1 && c19 == 8) memcpy(line + 4, "-8.000000000000e+00", 19);
        if (change == 2 && c19 == 8) memcpy(line + 4, " .999999999999e+09 ", 19);
        if (change == 3 && c19 == 8) break;
        if (change == 4 && c19 == 1) memcpy(line + 4, "2026 02 29", 10);
        if (change == 5 && c19 == 7) memcpy(line + 23, " 1.000000000000e+00", 19);
        if (change == 6 && c19 == 2) line[11] = 'x';
        if (change == 7 && !strncmp(line, "BDSB ", 5) && line[54] == ' ') continue;
        if (change >= 8 && strlen(line) > 73 && !strncmp(line + 60, "END OF HEADER", 13)) {
            assert(fprintf(out, "%-60sTIME SYSTEM CORR\n",
                "BDUT  1.0000000000E-08 2.000000000E-13 335000 1090") > 0);
            if (change == 8) assert(fprintf(out, "%6d%6d%6d%6dBDT%33sLEAP SECONDS\n", 4, 5, 1092, 2, "") > 0);
            if (change == 9) assert(fprintf(out, "%6d%54sLEAP SECONDS\n", 18, "") > 0);
            if (change == 10) assert(fprintf(out, "%6d%6d%6d%6dGPS%33sLEAP SECONDS\n", 18, 19, 2448, 3, "") > 0);
        }
        assert(fputs(line, out) >= 0);
        if (c19) ++c19;
    }
    assert(!ferror(in));
    assert(!fclose(in));
    assert(!fclose(out));
}

static uint32_t d1_field(const uint8_t *wire, unsigned start, unsigned width)
{
    uint32_t value = 0;
    for (unsigned i = start; i < start + width; ++i) {
        unsigned index = i;
        if (i >= 26) {
            unsigned info = (i - 26) % 22;
            index = 30 + ((i - 26) / 22) * 30 + (info % 11) * 2 + info / 11;
        }
        assert(wire[index] <= 1);
        value = (value << 1) | wire[index];
    }
    return value;
}

static void expect_fields(const uint8_t *wire, const int64_t (*fields)[3], size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        unsigned width = (unsigned)fields[i][1];
        uint32_t mask = (uint32_t)((UINT64_C(1) << width) - 1);
        assert(d1_field(wire, (unsigned)fields[i][0], width) == ((uint32_t)fields[i][2] & mask));
    }
}

static void check_d1_subframes(const gnss_bds_ephemeris *eph, const gnss_bds_iono *iono)
{
    uint8_t sf[3][GNSS_BDS_D1_WIRE_BITS];
    gnss_bdt_time epoch = {1090, 334800};
    assert(gnss_bds_d1_ephemeris(eph, iono, epoch, sf) == GNSS_OK);
    for (unsigned i = 0; i < 3; ++i) {
        assert(d1_field(sf[i], 0, 11) == 0x712 && d1_field(sf[i], 11, 4) == 0);
        assert(d1_field(sf[i], 15, 3) == i + 1);
        assert(d1_field(sf[i], 18, 20) == 334800 + i * 6);
    }
    /* Independent ICD Fig. 5-8..10 field offsets (parity removed), and
     * expected scaled integers for the C19/BDSA/BDSB fixture. */
    const int64_t sf1[][3] = {
        {38,1,0}, {39,5,1}, {44,4,0}, {48,13,1090}, {61,17,41850},
        {78,10,93}, {88,10,93}, {98,8,26}, {106,8,-2}, {114,8,-8}, {122,8,17},
        {130,8,68}, {138,8,-27}, {146,8,18}, {154,8,-7},
        {162,11,0}, {173,24,-8096172}, {197,22,-3011}, {219,5,1}
    };
    const int64_t sf2[][3] = {
        {38,16,7427}, {54,18,-21207}, {72,32,1435052070}, {104,32,6200453},
        {136,18,23804}, {154,18,9660}, {172,18,-12907}, {190,32,2769630531}, {222,2,1}
    };
    const int64_t sf3[][3] = {
        {38,15,9082}, {53,32,678378112}, {85,18,-124}, {103,24,-17394}, {127,18,-35},
        {145,14,139}, {159,32,-38177299}, {191,32,489458169}, {223,1,0}
    };
    expect_fields(sf[0], sf1, sizeof(sf1) / sizeof(sf1[0]));
    expect_fields(sf[1], sf2, sizeof(sf2) / sizeof(sf2[0]));
    expect_fields(sf[2], sf3, sizeof(sf3) / sizeof(sf3[0]));

    gnss_bds_ephemeris edge = *eph;
    edge.toe = edge.toc = (gnss_bdt_time){8191, 604792};
    edge.accuracy_m = 8192;
    edge.tgd1 = -5.12e-8;
    edge.tgd2 = 5.11e-8;
    edge.af2 = ldexp(-1, -66);
    assert(gnss_bds_d1_ephemeris(&edge, iono, (gnss_bdt_time){8192, 0}, sf) == GNSS_OK);
    assert(d1_field(sf[0], 48, 13) == 0 && d1_field(sf[0], 18, 20) == 0);
    assert(d1_field(sf[0], 61, 17) == 75599 && d1_field(sf[2], 18, 20) == 12);
    assert(d1_field(sf[0], 44, 4) == 15 && d1_field(sf[0], 162, 11) == 2047);
    assert(d1_field(sf[0], 78, 10) == 512 && d1_field(sf[0], 88, 10) == 511);
    assert(d1_field(sf[1], 222, 2) == 2 && d1_field(sf[2], 38, 15) == 10063);

    uint8_t prior[sizeof(sf)];
    memcpy(prior, sf, sizeof(sf));
    assert(gnss_bds_d1_ephemeris(eph, NULL, epoch, sf) == GNSS_E_MISSING);
    assert(gnss_bds_d1_ephemeris(eph, iono, (gnss_bdt_time){1090, 334806}, sf) == GNSS_E_RANGE);
    edge = *eph;
    edge.prn = 59;
    assert(gnss_bds_d1_ephemeris(&edge, iono, epoch, sf) == GNSS_E_RANGE);
    edge = *eph;
    edge.toe.sow += 1;
    assert(gnss_bds_d1_ephemeris(&edge, iono, epoch, sf) == GNSS_E_RANGE);
    edge = *eph;
    edge.tgd2 = 5.12e-8;
    assert(gnss_bds_d1_ephemeris(&edge, iono, epoch, sf) == GNSS_E_RANGE);
    assert(!memcmp(sf, prior, sizeof(sf)));
}

static int scan(const char *path)
{
    gnss_bds_rinex_table table = {0};
    gnss_error error;
    if (gnss_bds_rinex_read(path, &table, &error)) {
        fprintf(stderr, "%s:%zu: %s\n", path, error.line, error.message);
        return 1;
    }
    size_t d1 = 0, packed = 0, rejected = 0;
    for (size_t i = 0; i < table.count; ++i) {
        const gnss_bds_ephemeris *eph = &table.records[i];
        if (!gnss_bds_d1_eligible(eph)) continue;
        ++d1;
        if (!table.has_global_iono) continue;
        gnss_bdt_time start = {eph->toc.week, 30 * floor(eph->toc.sow / 30)};
        uint8_t sf[3][GNSS_BDS_D1_WIRE_BITS];
        if (gnss_bds_d1_ephemeris(eph, &table.global_iono, start, sf) == GNSS_OK) ++packed;
        else ++rejected;
    }
    printf("RINEX %.2f: %zu BeiDou records, %zu healthy D1, %zu packed, %zu rejected, global iono %s\n",
           table.version, table.count, d1, packed, rejected, table.has_global_iono ? "present" : "absent");
    gnss_bds_rinex_free(&table);
    return !d1 || rejected;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    if (!strcmp(argv[1], "--scan")) return scan(argv[2]);
    char temp[1024];
    int n = snprintf(temp, sizeof(temp), "%s/bds-rinex-%ld.nav", argv[2], (long)getpid());
    assert(n > 0 && (size_t)n < sizeof(temp));
    gnss_error error;
    gnss_bds_rinex_table table = {0};
    assert(gnss_bds_rinex_read(argv[1], &table, &error) == GNSS_OK);
    assert(table.count == 2 && table.version == 3.05);
    assert(!gnss_bds_d1_eligible(&table.records[0])); /* GEO, not D1. */
    const gnss_bds_ephemeris *e = &table.records[1];
    assert(e->prn == 19 && gnss_bds_d1_eligible(e));
    assert(e->toc.week == 1090 && e->toc.sow == 334800);
    assert(e->toe.week == 1090 && e->toe.sow == 334800);
    assert(e->has_transmission_time && e->transmission.week == 1090 && e->transmission.sow == 334800);
    assert(e->aode == 1 && e->aodc == 1 && !e->sat_h1);
    assert(e->af0 == -9.425184689462e-04 && e->omega0 == -5.585026092469e-02);
    assert(e->cuc == -9.875278919935e-06 && e->tgd1 == 9.3e-9);
    assert(table.has_global_iono && table.global_iono.alpha[1] == -1.4901e-08);
    assert(table.global_iono.beta[3] == -458800);
    check_d1_subframes(e, &table.global_iono);
    gnss_bds_rinex_free(&table);

    for (int i = 1; i <= 10; ++i) {
        variant(argv[1], temp, i);
        int status = gnss_bds_rinex_read(temp, &table, &error);
        if (i == 3 || i == 4 || i == 6) {
            assert(status == GNSS_E_FORMAT && error.line >= 21 && !table.records);
            continue;
        }
        assert(status == GNSS_OK && table.count == 2);
        e = &table.records[1];
        if (i == 1) {
            assert(e->toc.week == 1090 && e->toc.sow == 604792);
            assert(e->toe.week == 1091 && e->toe.sow == 0);
            assert(e->has_transmission_time && e->transmission.week == 1090 && e->transmission.sow == 604792);
        }
        if (i == 2) assert(!e->has_transmission_time);
        if (i == 5) assert(e->sat_h1 == 1 && !gnss_bds_d1_eligible(e));
        if (i == 7) assert(!table.has_global_iono);
        assert(table.has_utc_correction == (i >= 8));
        assert(table.has_leap_event == (i == 8 || i == 10));
        if (i >= 8) {
            assert(table.utc_reference.week == 1090 && table.utc_reference.sow == 335000);
            assert(table.utc_a0_s == 1e-8 && table.utc_a1_sps == 2e-13);
        }
        if (table.has_leap_event) {
            assert(table.leap_before == 4 && table.leap_after == 5);
            assert(table.leap_week == 1092 && table.leap_day == 2);
        }
        gnss_bds_rinex_free(&table);
    }
    assert(!unlink(temp));
    return 0;
}
