#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gnss_bds_rinex.h"
#include "navigation_internal.h"

enum { MAX_RECORDS = 100000, MAX_HEADER_LINES = 10000 };

typedef struct {
    FILE *file;
    size_t line;
    char text[256];
} reader;

static int read_line(reader *r)
{
    size_t len = 0;
    int c;
    ++r->line;
    while ((c = fgetc(r->file)) != EOF && c != '\n') {
        if (len == sizeof(r->text) - 1 || (c < ' ' && c != '\r') || c > '~') return -1;
        r->text[len++] = (char)c;
    }
    if (ferror(r->file)) return -1;
    if (c == EOF && !len) return 0;
    if (c == '\n' && len && r->text[len - 1] == '\r') --len;
    if (memchr(r->text, '\r', len)) return -1;
    while (len && r->text[len - 1] == ' ') --len;
    r->text[len] = '\0';
    return 1;
}

static bool decimal(const char *line, size_t start, size_t width, bool optional, double *out)
{
    char field[20]; /* Longest RINEX 3 numeric field is D19.12. */
    size_t len = strlen(line);
    for (size_t i = 0; i < width; ++i) {
        char c = start + i < len ? line[start + i] : ' ';
        field[i] = c == 'D' || c == 'd' ? 'e' : c;
    }
    while (width && field[width - 1] == ' ') --width;
    field[width] = '\0';
    const char *start_num = field + strspn(field, " ");
    if (!*start_num && optional) {
        *out = NAN;
        return true;
    }
    if (!*start_num || start_num[strspn(start_num, "+-0123456789.eE")]) return false;
    char *end;
    errno = 0;
    double value = strtod(start_num, &end);
    if (errno || *end || !isfinite(value)) return false;
    *out = value;
    return true;
}

static bool integer(double x, int min, int max)
{
    return x >= min && x <= max && floor(x) == x;
}

static int digits(const char *s, unsigned n)
{
    int value = 0;
    for (unsigned i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return -1;
        value = 10 * value + s[i] - '0';
    }
    return value;
}

static int days_before_year(int year)
{
    int y = year - 1;
    return 365 * y + y / 4 - y / 100 + y / 400;
}

static bool calendar(const char *line, gnss_bdt_time *toc)
{
    static const int month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int year = digits(line + 4, 4), month = digits(line + 9, 2), day = digits(line + 12, 2);
    int hour = digits(line + 15, 2), minute = digits(line + 18, 2), second = digits(line + 21, 2);
    if (line[8] != ' ' || line[11] != ' ' || line[14] != ' ' || line[17] != ' ' || line[20] != ' '
        || year < 2006 || month < 1 || month > 12 || day < 1
        || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) return false;
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    if (day > month_days[month - 1] + (month == 2 && leap)) return false;
    int days = days_before_year(year) - days_before_year(2006) + day - 1;
    for (int m = 1; m < month; ++m) days += month_days[m - 1] + (m == 2 && leap);
    *toc = (gnss_bdt_time){ days / 7, (days % 7) * 86400 + hour * 3600 + minute * 60 + second };
    return true;
}

/* RINEX 3.05 Table A5. Optional records are not needed for orbit decoding;
 * malformed or duplicate entries must not become automatic time data. */
static bool utc_correction(const char *line, gnss_bds_rinex_table *t)
{
    double sow, week;
    if (!decimal(line, 5, 17, false, &t->utc_a0_s) || !decimal(line, 22, 16, false, &t->utc_a1_sps)
        || !decimal(line, 39, 6, false, &sow) || !integer(sow, 0, 604799)
        || !decimal(line, 46, 4, false, &week) || !integer(week, 0, 8191)) return false;
    t->utc_reference = (gnss_bdt_time){(int32_t)week, sow};
    return true;
}

static bool leap_event(const char *line, bool gps, gnss_bds_rinex_table *t)
{
    /* GPS and BDT label the same UTC day, but use different day numbering,
     * week epochs, and accumulated leap counts. Blank system means GPS. */
    const int week_offset = gps ? 1356 : 0, leap_offset = gps ? 14 : 0, day_offset = gps ? 1 : 0;
    double before, after, week, day;
    if (!decimal(line, 0, 6, false, &before) || !integer(before, leap_offset, 127 + leap_offset)
        || !decimal(line, 6, 6, false, &after) || !integer(after, leap_offset, 127 + leap_offset)
        || fabs(after - before) > 1
        || !decimal(line, 12, 6, false, &week) || !integer(week, week_offset, 8191 + week_offset)
        || !decimal(line, 18, 6, false, &day) || !integer(day, day_offset, 6 + day_offset)) return false;
    t->leap_before = (int)before - leap_offset;
    t->leap_after = (int)after - leap_offset;
    t->leap_week = (int)week - week_offset;
    t->leap_day = (int)day - day_offset;
    return true;
}

static bool header(reader *r, gnss_bds_rinex_table *table)
{
    if (read_line(r) != 1 || strlen(r->text) < 61 || strcmp(r->text + 60, "RINEX VERSION / TYPE")
        || r->text[20] != 'N' || (r->text[40] != 'M' && r->text[40] != 'C')
        || !decimal(r->text, 0, 9, false, &table->version)
        || table->version < 3.0 || table->version > 3.05) return false;
    unsigned iono_mask = 0, utc_count = 0, gps_leap_count = 0, bdt_leap_count = 0;
    char gps_leap[61] = {0}, bdt_leap[61] = {0};
    for (unsigned i = 0; i < MAX_HEADER_LINES && read_line(r) == 1; ++i) {
        if (strlen(r->text) < 61) continue;
        const char *label = r->text + 60;
        if (!strcmp(label, "END OF HEADER")) {
            table->has_global_iono = iono_mask == 3;
            table->has_leap_event = bdt_leap_count ?
                bdt_leap_count == 1 && leap_event(bdt_leap, false, table) :
                gps_leap_count == 1 && leap_event(gps_leap, true, table);
            return true;
        }
        if (!strcmp(label, "TIME SYSTEM CORR") && !strncmp(r->text, "BDUT ", 5)) {
            table->has_utc_correction = ++utc_count == 1 && utc_correction(r->text, table);
            continue;
        }
        if (!strcmp(label, "LEAP SECONDS")) {
            if (!strncmp(r->text + 24, "BDT", 3)) {
                if (++bdt_leap_count == 1) memcpy(bdt_leap, r->text, 60);
            } else if (!strncmp(r->text + 24, "GPS", 3) || !strncmp(r->text + 24, "   ", 3)) {
                if (++gps_leap_count == 1) memcpy(gps_leap, r->text, 60);
            }
            continue;
        }
        if (strcmp(label, "IONOSPHERIC CORR")) continue;
        if (strspn(r->text + 53, " ") < 7) continue; /* Hour and/or SV tags. */
        bool alpha = !strncmp(r->text, "BDSA ", 5);
        if (!alpha && strncmp(r->text, "BDSB ", 5)) continue;
        unsigned flag = alpha ? 1 : 2;
        double *values = alpha ? table->global_iono.alpha : table->global_iono.beta;
        for (unsigned k = 0; k < 4; ++k) {
            double value;
            if (!decimal(r->text, 5 + 12 * k, 12, false, &value)
                || ((iono_mask & flag) && value != values[k])) return false;
            values[k] = value;
        }
        iono_mask |= flag;
    }
    return false;
}

/* RINEX 3.05 Tables A7-A19. GLONASS added a fifth line in 3.05. */
static unsigned record_lines(char system, double version)
{
    switch (system) {
    case 'R': return version >= 3.05 ? 5 : 4;
    case 'S': return 4;
    case 'C': case 'G': case 'E': case 'J': case 'I': return 8;
    default: return 0;
    }
}

static bool continuation(reader *r)
{
    return read_line(r) == 1 && strspn(r->text, " ") >= 4;
}

static bool bds_record(reader *r, int prn, gnss_bds_ephemeris *e)
{
    if (prn > 63 || !calendar(r->text, &e->toc)) return false;
    double clk[3], data[7][4];
    for (unsigned k = 0; k < 3; ++k)
        if (!decimal(r->text, 23 + 19 * k, 19, false, clk + k)) return false;
    for (unsigned row = 0; row < 7; ++row) {
        if (!continuation(r)) return false;
        for (unsigned col = 0; col < 4; ++col) {
            bool optional = (row == 4 && (col == 1 || col == 3)) || (row == 6 && col != 1);
            if (!decimal(r->text, 4 + 19 * col, 19, optional, &data[row][col])) return false;
        }
    }
    const double week = data[4][2], toe = data[2][0], transmission = data[6][0];
    if (!integer(week, 0, INT32_MAX) || fabs(week - e->toc.week) > 1
        || !integer(toe, 0, GNSS_BDT_WEEK_SECONDS - 1)
        || !integer(data[0][0], 0, 31) || !integer(data[6][1], 0, 31)
        || !integer(data[5][1], 0, 1) || data[5][0] < 0
        || data[1][1] < 0 || data[1][1] >= 0.5 || data[1][3] <= 0 || data[1][3] >= 8192) return false;
    e->prn = (uint8_t)prn;
    e->toe = (gnss_bdt_time){ (int32_t)week, toe };
    if (!isnan(transmission) && transmission != .999999999999e+09) {
        if (transmission < -GNSS_BDT_WEEK_SECONDS || transmission >= 2 * GNSS_BDT_WEEK_SECONDS) return false;
        int shift = (int)floor(transmission / GNSS_BDT_WEEK_SECONDS);
        if (week + shift < 0 || week + shift > INT32_MAX) return false;
        e->transmission = (gnss_bdt_time){ (int32_t)week + shift, transmission - shift * GNSS_BDT_WEEK_SECONDS };
        e->has_transmission_time = true;
    }
    e->af0 = clk[0]; e->af1 = clk[1]; e->af2 = clk[2];
    e->aode = (uint8_t)data[0][0]; e->crs = data[0][1]; e->delta_n = data[0][2]; e->m0 = data[0][3];
    e->cuc = data[1][0]; e->ecc = data[1][1]; e->cus = data[1][2]; e->sqrt_a = data[1][3];
    e->cic = data[2][1]; e->omega0 = data[2][2]; e->cis = data[2][3];
    e->i0 = data[3][0]; e->crc = data[3][1]; e->omega = data[3][2]; e->omega_dot = data[3][3];
    e->idot = data[4][0]; e->accuracy_m = data[5][0]; e->sat_h1 = (uint8_t)data[5][1];
    e->tgd1 = data[5][2]; e->tgd2 = data[5][3]; e->aodc = (uint8_t)data[6][1];
    return true;
}

int gnss_bds_rinex_read(const char *path, gnss_bds_rinex_table *out, gnss_error *error)
{
    if (!path || !out) return gnss_fail(error, GNSS_E_ARGUMENT, 0, "Missing BDS RINEX input/output");
    FILE *file = fopen(path, "rb");
    if (!file) return gnss_fail(error, GNSS_E_IO, 0, "Cannot open BDS RINEX file");
    reader r = { .file = file };
    gnss_bds_rinex_table table = {0};
    const char *message = "Invalid BeiDou RINEX 3 header";
    int error_code = GNSS_E_FORMAT;
    if (!header(&r, &table)) goto fail;

    int status;
    size_t capacity = 0;
    message = "Invalid or truncated RINEX 3 record";
    while ((status = read_line(&r)) == 1) {
        if (!r.text[0]) continue;
        unsigned lines = record_lines(r.text[0], table.version);
        if (!lines || strlen(r.text) < 23 || r.text[3] != ' ') goto fail;
        int prn = digits(r.text + 1, 2);
        if (prn < 1) goto fail;
        if (r.text[0] != 'C') {
            for (unsigned i = 1; i < lines; ++i)
                if (!continuation(&r)) goto fail;
            continue;
        }
        gnss_bds_ephemeris eph = {0};
        if (!bds_record(&r, prn, &eph)) goto fail;
        if (table.count == MAX_RECORDS) {
            error_code = GNSS_E_CAPACITY;
            message = "BDS RINEX record limit exceeded";
            goto fail;
        }
        if (table.count == capacity) {
            size_t next = capacity ? capacity * 2 : 256;
            if (next > MAX_RECORDS) next = MAX_RECORDS;
            gnss_bds_ephemeris *records = realloc(table.records, next * sizeof(*records));
            if (!records) {
                error_code = GNSS_E_MEMORY;
                message = "Cannot allocate BDS RINEX records";
                goto fail;
            }
            table.records = records;
            capacity = next;
        }
        table.records[table.count++] = eph;
    }
    if (status < 0) goto fail;
    if (!table.count) {
        error_code = GNSS_E_MISSING;
        message = "No BeiDou records in RINEX file";
        goto fail;
    }
    if (fclose(file)) {
        free(table.records);
        return gnss_fail(error, GNSS_E_IO, r.line, "Cannot close BDS RINEX file");
    }
    *out = table;
    return gnss_fail(error, GNSS_OK, 0, "");

fail:
    if (ferror(file)) {
        error_code = GNSS_E_IO;
        message = "Cannot read BDS RINEX file";
    }
    fclose(file);
    free(table.records);
    return gnss_fail(error, error_code, r.line, message);
}

void gnss_bds_rinex_free(gnss_bds_rinex_table *table)
{
    if (table) {
        free(table->records);
        *table = (gnss_bds_rinex_table){0};
    }
}

bool gnss_bds_d1_eligible(const gnss_bds_ephemeris *eph)
{
    return eph && eph->prn >= 6 && eph->prn <= 58 && eph->sat_h1 == 0;
}
