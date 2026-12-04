#include <assert.h>
#include <string.h>
#include "gnss_bds_d1.h"

static void check_bits(const uint8_t *bits, const char *expected)
{
    while (*expected) assert(*bits++ == (uint8_t)(*expected++ - '0'));
}

static unsigned syndrome(const uint8_t *bits, unsigned stride)
{
    /* Positional syndromes from B1I ICD table 5-2, most significant bit first. */
    static const uint8_t columns[] = {9, 13, 15, 14, 7, 10, 5, 11, 12, 6, 3, 8, 4, 2, 1};
    unsigned value = 0;
    for (unsigned i = 0; i < sizeof(columns); ++i) {
        assert(bits[i * stride] <= 1);
        if (bits[i * stride]) value ^= columns[i];
    }
    return value;
}

int main(void)
{
    uint8_t info[GNSS_BDS_D1_INFO_BITS] = {0};
    uint8_t bits[GNSS_BDS_D1_WIRE_BITS];
    uint8_t nh[2 * GNSS_BDS_D1_NH_SYMBOLS];
    const char first[] = "11100010010000000000000001";
    for (unsigned i = 0; i < sizeof(first) - 1; ++i) info[i] = (uint8_t)(first[i] - '0');
    for (unsigned i = 26; i < sizeof(info); i += 22) info[i + 10] = info[i + 11] = 1;
    assert(gnss_bds_d1_encode(info, sizeof(info), bits, sizeof(bits)) == GNSS_OK);
    check_bits(bits, "111000100100000000000000010011");
    for (unsigned i = 30; i < sizeof(bits); i += 30)
        check_bits(bits + i, "010000000000000000001001001011");

    for (unsigned word = 0; word < 2048; ++word) {
        for (unsigned i = 0; i < 11; ++i) info[15 + i] = (word >> (10 - i)) & 1u;
        assert(gnss_bds_d1_encode(info, sizeof(info), bits, sizeof(bits)) == GNSS_OK);
        assert(!memcmp(bits + 15, info + 15, 11));
        assert(syndrome(bits + 15, 1) == 0);
        assert(syndrome(bits + 30, 2) == 0 && syndrome(bits + 31, 2) == 0);
    }

    memset(bits, 0xa5, sizeof(bits));
    assert(gnss_bds_d1_encode(info, sizeof(info) - 1, bits, sizeof(bits)) == GNSS_E_ARGUMENT);
    assert(gnss_bds_d1_encode(info, sizeof(info), bits, sizeof(bits) - 1) == GNSS_E_CAPACITY);
    info[sizeof(info) - 1] = 2;
    assert(gnss_bds_d1_encode(info, sizeof(info), bits, sizeof(bits)) == GNSS_E_FORMAT);
    for (unsigned i = 0; i < sizeof(bits); ++i) assert(bits[i] == 0xa5);

    const uint8_t nav[] = {0, 1};
    assert(gnss_bds_d1_expand_nh(nav, sizeof(nav), nh, sizeof(nh)) == GNSS_OK);
    check_bits(nh, "00000100110101001110" "11111011001010110001");
    memset(nh, 0xa5, sizeof(nh));
    const uint8_t invalid[] = {0, 2};
    assert(gnss_bds_d1_expand_nh(invalid, sizeof(invalid), nh, sizeof(nh)) == GNSS_E_FORMAT);
    assert(gnss_bds_d1_expand_nh(nav, sizeof(nav), nh, sizeof(nh) - 1) == GNSS_E_CAPACITY);
    for (unsigned i = 0; i < sizeof(nh); ++i) assert(nh[i] == 0xa5);
    return 0;
}
