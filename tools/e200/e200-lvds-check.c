#define _POSIX_C_SOURCE 200809L
/* E200 digital interface check: internal PN or the bench-only fixed IQ burst. */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "ad9361.h"
#include "e200_ad9361_config.h"
#include "no_os_delay.h"
#include "e200_v3.h"
#include "e200_unified_regs.h"
#include "e200_ab_profile.h"
#include "static_scene.h"
#include "tx-common.h"
#include "tx-nav.h"
#include "tx-b1i.h"

/* ADI AXI AD9361 DAC registers relative to the combined ADC aperture. */
#define ADC_VERSION       0x0000u
#define DAC_VERSION       0x4000u
#define DAC_SYNC          0x4044u
#define DAC_IQ(c)         (0x4414u + 0x40u * (c))
#define DAC_SOURCE(c)     (0x4418u + 0x40u * (c))
#define CHANNELS          4u
#define MAX_TX_ATTEN_MDB  89750u
#define TX_ATTEN_STEP_MDB 250u
#define GPS_L1_HZ         UINT64_C(1575420000)
#define BDS_B1I_HZ        UINT64_C(1561098000)
#define GPS_LO_READBACK_TOL_HZ UINT64_C(2)
#define GPS_TX_BW_HZ      3000000u
#define OFFSET_IQ_HZ      UINT64_C(15360000)
#define OFFSET_TX_BW_HZ   36000000u
#define OFFSET_WIDE_TX_BW_HZ 56000000u
#define OFFSET_RATE       61440000u
#define GNSS_ID_BASE      0x43c10000u
#define OFFSET_SHELL_CAP  0x434c4b02u
#define RF_MAX_DURATION_MS 60000u
#define SHIELDED_MAX_DURATION_MS 120000u
#define TEST_MS           1000u
#define AXI_REF_HZ       100000000u

/* Bench-only GPIO apertures, relative to the first one. */
#define BENCH_BASE        0x43c60000u
#define BENCH_MAP_SIZE    0x21000u
#define BENCH_CMD         0x00000u
#define BENCH_STATUS      0x00008u
#define TRACE_CMD         0x10000u
#define TRACE_STATUS      0x10008u
#define TRACE_WORD0       0x20000u
#define TRACE_WORD1       0x20008u
#define TRACE_ENABLE      UINT32_C(0x80000000)
#define TRACE_DONE        UINT32_C(0x80000000)
#define TRACE_OVERFLOW    UINT32_C(0x40000000)
#define TRACE_ARMED       UINT32_C(0x20000000)
#define TRACE_META        0x4000u
#define TRACE_ROWS        0x4000u
#define TRACE_TAG         0x00750000u

static int wait_reg(volatile uint32_t *regs, unsigned int addr, uint32_t mask, uint32_t expected)
{
    for (unsigned int poll = 0; poll < 8; ++poll)
        if ((regs[addr / 4] & mask) == expected)
            return 0;
    for (unsigned int ms = 0; ms < 100; ++ms) {
        if ((regs[addr / 4] & mask) == expected)
            return 0;
        no_os_mdelay(1);
    }
    fprintf(stderr, "Timed out at +0x%x: value=0x%08" PRIx32 " expected=0x%08" PRIx32 " mask=0x%08" PRIx32 "\n",
            addr, regs[addr / 4], expected, mask);
    return -ETIMEDOUT;
}

static void set_dac_source(struct axi_adc *adc, uint32_t source)
{
    for (unsigned int c = 0; c < CHANNELS; ++c) {
        axi_adc_write(adc, DAC_IQ(c), 0);
        axi_adc_write(adc, DAC_SOURCE(c), source);
    }
    axi_adc_write(adc, DAC_SYNC, 1);
}

static int tx_lo_off(struct ad9361_rf_phy *phy)
{
    if (ad9361_tx_lo_powerdown(phy, OFF) < 0)
        return -EIO;
    int synth = ad9361_spi_read(phy->spi, REG_TX_SYNTH_POWER_DOWN_OVERRIDE);
    if (synth < 0 || !(synth & TX_LO_POWER_DOWN)) {
        fputs("TX LO power-down not confirmed\n", stderr);
        return -EIO;
    }
    return 0;
}

static int check_data_clock(struct axi_adc *adc, uint32_t rate)
{
    uint32_t count;
    /* The ADI clock monitor counts device clocks per 65536 AXI clocks. */
    const uint32_t expected = rate * 4;
    const uint32_t tolerance = expected / 100;
    no_os_mdelay(10);
    axi_adc_read(adc, AXI_ADC_REG_CLK_FREQ, &count);
    uint64_t measured = ((uint64_t)count * AXI_REF_HZ) >> 16;
    printf("DATA_CLK estimate: %" PRIu64 " Hz (expected %" PRIu32 " Hz; count=%" PRIu32 ")\n",
           measured, expected, count);
    return measured < expected - tolerance || measured > expected + tolerance ? -EIO : 0;
}

static void read_pn(struct axi_adc *adc, unsigned int ms, uint32_t *status, uint32_t ch[CHANNELS])
{
    for (unsigned int c = 0; c < CHANNELS; ++c)
        axi_adc_write(adc, AXI_ADC_REG_CHAN_STATUS(c), AXI_ADC_PN_ERR | AXI_ADC_PN_OOS);
    no_os_mdelay(ms);
    axi_adc_read(adc, AXI_ADC_REG_STATUS, status);
    for (unsigned int c = 0; c < CHANNELS; ++c)
        axi_adc_read(adc, AXI_ADC_REG_CHAN_STATUS(c), &ch[c]);
}

static int check_pn(struct ad9361_rf_phy *phy, bool tx)
{
    struct axi_adc *adc = phy->rx_adc;
    const uint32_t pn_mask = AXI_ADC_PN_ERR | AXI_ADC_PN_OOS;
    const char *path = tx ? "TX-loopback" : "RX-PRBS";
    uint32_t status, ch[CHANNELS], pn = 0, invalid = 0;
    int ret;

    ret = ad9361_bist_prbs(phy, tx ? BIST_DISABLE : BIST_INJ_RX);
    if (ret < 0)
        return ret;
    ret = ad9361_bist_loopback(phy, tx ? 1 : 0);
    if (ret < 0)
        return ret;
    set_dac_source(adc, tx ? AXI_DAC_DATA_SEL_PNXX : AXI_DAC_DATA_SEL_ZERO);
    for (unsigned int c = 0; c < CHANNELS; ++c) {
        /* ADC data select 0 is pin data; do not accept FPGA loopback. */
        axi_adc_write(adc, AXI_ADC_REG_CHAN_CNTRL_3(c), 0);
        axi_adc_set_pnsel(adc, c, tx ? AXI_ADC_PN_CUSTOM : AXI_ADC_PN9);
    }
    /* Allow the checker to lock; then clear only its sticky error bits. */
    no_os_mdelay(25);
    read_pn(adc, TEST_MS, &status, ch);
    for (unsigned int c = 0; c < CHANNELS; ++c)
        pn |= ch[c] & pn_mask;
    printf("LVDS %s %s: %u ms core=0x%02" PRIx32
           " I/Q=0x%02" PRIx32 ",0x%02" PRIx32 ",0x%02" PRIx32 ",0x%02" PRIx32 "\n",
           pn || !(status & AXI_ADC_STATUS) ? "FAIL" : "PASS",
           path, TEST_MS, status, ch[0], ch[1], ch[2], ch[3]);
    if (pn || !(status & AXI_ADC_STATUS))
        return -EIO;

    /* Prove the checkers are live by removing the pattern, keeping the clock. */
    if (tx) {
        set_dac_source(adc, AXI_DAC_DATA_SEL_ZERO);
    } else if (ad9361_bist_prbs(phy, BIST_DISABLE) < 0) {
        return -EIO;
    }
    read_pn(adc, 25, &status, ch);
    for (unsigned int c = 0; c < CHANNELS; ++c)
        if (!(ch[c] & pn_mask))
            invalid |= 1u << c;
    printf("NEGATIVE %s %s: pattern removed, core=0x%02" PRIx32
           " I/Q=0x%02" PRIx32 ",0x%02" PRIx32 ",0x%02" PRIx32 ",0x%02" PRIx32 "\n",
           invalid || !(status & AXI_ADC_STATUS) ? "FAIL" : "PASS",
           path, status, ch[0], ch[1], ch[2], ch[3]);
    return invalid || !(status & AXI_ADC_STATUS) ? -EIO : 0;
}

static int quiet(struct ad9361_rf_phy *phy)
{
    int ret = 0;
    int bist, observe, synth;

    set_dac_source(phy->rx_adc, AXI_DAC_DATA_SEL_ZERO);
    if (ad9361_bist_prbs(phy, BIST_DISABLE) < 0)
        ret = -EIO;
    if (ad9361_bist_loopback(phy, 0) < 0)
        ret = -EIO;
    if (ad9361_tx_lo_powerdown(phy, OFF) < 0)
        ret = -EIO;
    bist = ad9361_spi_read(phy->spi, REG_BIST_CONFIG);
    observe = ad9361_spi_read(phy->spi, REG_OBSERVE_CONFIG);
    synth = ad9361_spi_read(phy->spi, REG_TX_SYNTH_POWER_DOWN_OVERRIDE);
    if (bist != 0 || observe < 0 || (observe & DATA_PORT_LOOP_TEST_ENABLE) ||
        synth < 0 || !(synth & TX_LO_POWER_DOWN))
        ret = -EIO;
    for (unsigned int c = 0; c < CHANNELS; ++c) {
        uint32_t source;
        axi_adc_set_pnsel(phy->rx_adc, c, AXI_ADC_PN9);
        axi_adc_read(phy->rx_adc, DAC_SOURCE(c), &source);
        if ((source & 0xf) != AXI_DAC_DATA_SEL_ZERO)
            ret = -EIO;
    }
    printf("CLEANUP %s: BIST=0x%02x OBSERVE=0x%02x TX_SYNTH=0x%02x DAC=ZERO\n",
           ret ? "FAIL" : "PASS", (unsigned)bist, (unsigned)observe, (unsigned)synth);
    return ret;
}

static int read_navigation_id(uint32_t *id, uint32_t *capability);

static int fixed_iq(struct ad9361_rf_phy *phy)
{
    struct axi_adc *adc = phy->rx_adc;
    volatile uint32_t *regs;
    FILE *file = NULL;
    int ret = -EIO, cfg, observe, synth;
    uint32_t shell, capability;
    if (read_navigation_id(&shell, &capability) || shell == E200_REGS_SHELL_ID)
        return -ENODEV; /* This diagnostic needs the legacy fixed-vector shell. */
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0)
        return -errno;
    regs = mmap(NULL, BENCH_MAP_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, BENCH_BASE);
    close(fd);
    if (regs == MAP_FAILED)
        return -errno;
    if ((regs[BENCH_STATUS / 4] >> 16) != 0x5458 ||
        (regs[TRACE_STATUS / 4] & 0x1fff0000u) != TRACE_TAG) {
        fputs("Wrong PL image for fixed IQ capture\n", stderr);
        munmap((void *)regs, BENCH_MAP_SIZE);
        return -ENODEV;
    }
    regs[BENCH_CMD / 4] = 0;
    regs[TRACE_CMD / 4] = 0;
    if (wait_reg(regs, BENCH_STATUS, 0x7f, 0x40) || wait_reg(regs, TRACE_STATUS, 0xe0000000u, 0))
        goto out;

    set_dac_source(adc, AXI_DAC_DATA_SEL_ZERO);
    if (ad9361_bist_prbs(phy, BIST_DISABLE) < 0 ||
        ad9361_tx_lo_powerdown(phy, OFF) < 0 || ad9361_bist_loopback(phy, 1) < 0)
        goto out;
    cfg = ad9361_spi_read(phy->spi, REG_BIST_CONFIG);
    observe = ad9361_spi_read(phy->spi, REG_OBSERVE_CONFIG);
    synth = ad9361_spi_read(phy->spi, REG_TX_SYNTH_POWER_DOWN_OVERRIDE);
    if (cfg != 0 || observe < 0 || !(observe & DATA_PORT_LOOP_TEST_ENABLE) ||
        synth < 0 || !(synth & TX_LO_POWER_DOWN))
        goto out;
    for (unsigned int c = 0; c < CHANNELS; ++c) {
        uint32_t input, source;
        axi_adc_write(adc, AXI_ADC_REG_CHAN_CNTRL(c),
                      AXI_ADC_FORMAT_SIGNEXT | AXI_ADC_FORMAT_ENABLE | AXI_ADC_ENABLE);
        axi_adc_write(adc, AXI_ADC_REG_CHAN_CNTRL_3(c), 0);
        axi_adc_write(adc, DAC_SOURCE(c), c < 2 ? AXI_DAC_DATA_SEL_DMA : AXI_DAC_DATA_SEL_ZERO);
        axi_adc_read(adc, AXI_ADC_REG_CHAN_CNTRL_3(c), &input);
        axi_adc_read(adc, DAC_SOURCE(c), &source);
        if (input || (source & 15u) != (c < 2 ? AXI_DAC_DATA_SEL_DMA : AXI_DAC_DATA_SEL_ZERO))
            goto out;
    }
    axi_adc_write(adc, DAC_SYNC, 1);
    printf("Fixed IQ routing: ADC pin data; TX1 bridge, TX2 ZERO; OBSERVE=0x%02x TX_SYNTH=0x%02x\n",
           (unsigned)observe, (unsigned)synth);
    regs[TRACE_CMD / 4] = TRACE_ENABLE;
    if (wait_reg(regs, TRACE_STATUS, 0xe0000000u, TRACE_ARMED))
        goto out;
    regs[BENCH_CMD / 4] = 1;
    if (wait_reg(regs, BENCH_STATUS, 0x3f, 0x05) ||
        wait_reg(regs, TRACE_STATUS, TRACE_DONE | TRACE_OVERFLOW, TRACE_DONE))
        goto out;
    printf("Fixed IQ terminal bench=0x%08" PRIx32 " trace=0x%08" PRIx32 "\n",
           regs[BENCH_STATUS / 4], regs[TRACE_STATUS / 4]);
    regs[BENCH_CMD / 4] = 0;
    set_dac_source(adc, AXI_DAC_DATA_SEL_ZERO);
    file = fopen("fixed-iq.trace", "wb");
    if (!file)
        goto out;
    for (uint32_t n = 0; n < TRACE_ROWS; ++n) {
        uint32_t row[3];
        regs[TRACE_CMD / 4] = TRACE_ENABLE | n;
        if (wait_reg(regs, TRACE_STATUS, 0xffffu, n))
            goto out;
        row[0] = regs[TRACE_WORD0 / 4];
        row[1] = regs[TRACE_WORD1 / 4];
        regs[TRACE_CMD / 4] = TRACE_ENABLE | TRACE_META | n;
        if (wait_reg(regs, TRACE_STATUS, 0xffffu, TRACE_META | n))
            goto out;
        row[2] = regs[TRACE_WORD0 / 4];
        if (fwrite(row, sizeof(row), 1, file) != 1)
            goto out;
        if (row[2] & TRACE_DONE) {
            printf("Fixed IQ trace: %" PRIu32 " rows, end clock=%" PRIu32 "\n",
                   n + 1, (row[2] >> 8) & 0xffffu);
            ret = 0;
            break;
        }
    }
out:
    regs[BENCH_CMD / 4] = 0;
    regs[TRACE_CMD / 4] = 0;
    if (wait_reg(regs, BENCH_STATUS, 0x7f, 0x40) || wait_reg(regs, TRACE_STATUS, 0xe0000000u, 0))
        ret = -EIO;
    if (file && fclose(file))
        ret = -EIO;
    munmap((void *)regs, BENCH_MAP_SIZE);
    return ret;
}

struct navigation_capture {
    gnss_scene *scene;
    struct e200_b1i_scene b1i_scene;
    gnss_scene_config settings;
    uint32_t tx_attenuation_mdb;
    uint32_t tx_bandwidth_hz;
    bool offset_iq, web, b1i;
    FILE *frames;
    FILE *iq;
};

static uint64_t navigation_lo(const struct navigation_capture *capture)
{
    uint64_t center = capture->b1i ? BDS_B1I_HZ : GPS_L1_HZ;
    return capture->offset_iq ? center - OFFSET_IQ_HZ : center;
}

static int read_navigation_id(uint32_t *id, uint32_t *capability)
{
    int fd = open("/dev/mem", O_RDONLY | O_SYNC);
    if (fd < 0)
        return -errno;
    volatile const uint32_t *regs = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, GNSS_ID_BASE);
    close(fd);
    if (regs == MAP_FAILED)
        return -errno;
    *id = regs[0];
    *capability = regs[2];
    munmap((void *)regs, 4096);
    return 0;
}

static int read_navigation_capability(uint32_t *capability)
{
    uint32_t id;
    return read_navigation_id(&id, capability);
}

static bool parse_tx_attenuation_mdb(const char *value, uint32_t *mdb)
{
    if (!value || !*value || (value[0] == '0' && value[1]))
        return false;
    const size_t size = strlen(value);
    if (size > 5 || strspn(value, "0123456789") != size)
        return false;
    const unsigned long parsed = strtoul(value, NULL, 10);
    if (parsed > MAX_TX_ATTEN_MDB || parsed % TX_ATTEN_STEP_MDB != 0)
        return false;
    *mdb = (uint32_t)parsed;
    return true;
}

#ifndef E200_WEB12
static int navigation_preflight(char **argv, struct navigation_capture *capture, bool rf)
{
    gnss_error error = {0};
    struct stat st;
    const char *terminated = getenv("E200_LVDS_TX_TERMINATED");
    const char *conducted = getenv("E200_NAV_RF_CONDUCTED");
    const char *shielded = getenv("E200_NAV_RF_SHIELDED");
    const bool load = terminated && strcmp(terminated, "yes") == 0;
    const bool receiver = rf && conducted && strcmp(conducted, "yes") == 0;
    const bool antennas = rf && shielded && strcmp(shielded, "yes") == 0;
    const char *attenuation = getenv("E200_NAV_RF_ATTEN_MDB");
    const char *conducted_min = getenv("E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB");
    if ((load && (receiver || antennas)) || (receiver && antennas)) {
        fputs("Conflicting TX paths\n", stderr);
        return -1;
    }
    if (!load && !receiver && !antennas) {
        fputs("Navigation bench test requires E200_LVDS_TX_TERMINATED=yes after physical confirmation\n", stderr);
        return -1;
    }
    capture->tx_attenuation_mdb = MAX_TX_ATTEN_MDB;
    const bool override = attenuation && *attenuation;
    if ((conducted_min && *conducted_min) || (receiver && override)) {
        uint32_t minimum;
        if (!receiver || !override || !parse_tx_attenuation_mdb(conducted_min, &minimum)) {
            fputs("Conducted TX1 attenuation override requires a valid calibrated minimum\n", stderr);
            return -1;
        }
        if (!parse_tx_attenuation_mdb(attenuation, &capture->tx_attenuation_mdb)) {
            fputs("Conducted TX1 attenuation override must be 0 to 89750 mdB in 250 mdB steps\n", stderr);
            return -1;
        }
        if (capture->tx_attenuation_mdb < minimum) {
            fputs("Conducted TX1 attenuation must not be lower than the calibrated minimum\n", stderr);
            return -1;
        }
    } else if (override) {
        if (!antennas || (strcmp(attenuation, "89750") && strcmp(attenuation, "83750") &&
                          strcmp(attenuation, "77750") && strcmp(attenuation, "71750"))) {
            fputs("TX1 attenuation override requires shielded --nav-rf and a supported attenuation step\n", stderr);
            return -1;
        }
        capture->tx_attenuation_mdb = (uint32_t)strtoul(attenuation, NULL, 10);
    }
    const char *bandwidth = getenv("E200_NAV_TX_BW_HZ");
    if (bandwidth && *bandwidth) {
        const char *resident = getenv("E200_NAV_CLOCK_RESIDENT");
        if (!rf || !resident || strcmp(resident, "yes") ||
            (strcmp(bandwidth, "36000000") && strcmp(bandwidth, "56000000"))) {
            fputs("TX bandwidth override requires resident offset-iq --nav-rf and 36000000 or 56000000 Hz\n",
                  stderr);
            return -1;
        }
        capture->tx_bandwidth_hz = !strcmp(bandwidth, "56000000") ? OFFSET_WIDE_TX_BW_HZ : OFFSET_TX_BW_HZ;
    }
    for (unsigned i = 2; i <= 3; ++i) {
        if (stat(argv[i], &st) || !S_ISREG(st.st_mode)) {
            fputs("Invalid navigation scene input (regular RINEX and CONFIG files required)\n", stderr);
            return -1;
        }
    }
    if (gnss_e200_static_scene_open(argv[2], argv[3], &capture->scene, &capture->settings, &error)) {
        fprintf(stderr, "Invalid navigation scene: %s\n", error.message);
        return -1;
    }
    if (!rf && (capture->settings.duration_ms != 1 || capture->settings.sample_rate_hz != 7680000)) {
        fputs("Navigation chip capture requires duration_ms=1 at 7680000 samples/s\n", stderr);
        return -1;
    }
    const uint32_t max_duration_ms = antennas ? SHIELDED_MAX_DURATION_MS : RF_MAX_DURATION_MS;
    if (rf && (capture->settings.duration_ms > max_duration_ms ||
               capture->settings.sample_rate_hz != 7680000)) {
        fprintf(stderr, "Navigation RF bench requires duration_ms <= %u at 7680000 samples/s\n",
                max_duration_ms);
        return -1;
    }
    for (unsigned i = 4; i <= (rf ? 4u : 5u); ++i) {
        if (!lstat(argv[i], &st) || errno != ENOENT) {
            fputs("Navigation output must not exist (including symbolic links)\n", stderr);
            return -1;
        }
    }
    if (gnss_e200_v4_nav_profile(&error)) {
        fprintf(stderr, "%s\n", error.message);
        return -1;
    }
    uint32_t capability;
    if (read_navigation_capability(&capability)) {
        fputs("Cannot read navigation shell capability\n", stderr);
        return -1;
    }
    capture->offset_iq = capability == OFFSET_SHELL_CAP;
    if (capture->tx_bandwidth_hz && !capture->offset_iq) {
        fputs("TX bandwidth override requires the running offset-iq PL\n", stderr);
        return -1;
    }
    if (!capture->tx_bandwidth_hz)
        capture->tx_bandwidth_hz = capture->offset_iq ? OFFSET_TX_BW_HZ : GPS_TX_BW_HZ;
    if (capture->offset_iq && !rf) {
        fputs("Use the baseband PL for the 7.68 MS/s chip capture\n", stderr);
        return -1;
    }
    /* Exclusive creation is before radio setup; a failing open cannot radiate. */
    capture->frames = fopen(argv[4], "wbx");
    if (!rf && capture->frames)
        capture->iq = fopen(argv[5], "wbx");
    if (!capture->frames || (!rf && !capture->iq)) {
        fputs("Cannot create exclusive navigation output files\n", stderr);
        return -1;
    }
    return 0;
}

#else
static int navigation_preflight(char **argv, struct navigation_capture *capture, bool rf)
{
    gnss_error error = {0};
    struct stat st;
    const char *terminated = getenv("E200_LVDS_TX_TERMINATED");
    const char *conducted = getenv("E200_NAV_RF_CONDUCTED");
    const char *shielded = getenv("E200_NAV_RF_SHIELDED");
    const bool load = terminated && strcmp(terminated, "yes") == 0;
    const bool receiver = rf && conducted && strcmp(conducted, "yes") == 0;
    const bool antennas = rf && shielded && strcmp(shielded, "yes") == 0;
    const char *attenuation = getenv("E200_NAV_RF_ATTEN_MDB");
    const char *conducted_min = getenv("E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB");
    if (!antennas || load || receiver) {
        fputs("A/B bench requires the physically confirmed shielded path\n", stderr);
        return -1;
    }
    if ((load && (receiver || antennas)) || (receiver && antennas)) {
        fputs("Conflicting TX paths\n", stderr);
        return -1;
    }
    if (!load && !receiver && !antennas) {
        fputs("Navigation bench test requires E200_LVDS_TX_TERMINATED=yes after physical confirmation\n", stderr);
        return -1;
    }
    capture->tx_attenuation_mdb = MAX_TX_ATTEN_MDB;
    const bool override = attenuation && *attenuation;
    if ((conducted_min && *conducted_min) || (receiver && override)) {
        uint32_t minimum;
        if (!receiver || !override || !parse_tx_attenuation_mdb(conducted_min, &minimum)) {
            fputs("Conducted TX1 attenuation override requires a valid calibrated minimum\n", stderr);
            return -1;
        }
        if (!parse_tx_attenuation_mdb(attenuation, &capture->tx_attenuation_mdb)) {
            fputs("Conducted TX1 attenuation override must be 0 to 89750 mdB in 250 mdB steps\n", stderr);
            return -1;
        }
        if (capture->tx_attenuation_mdb < minimum) {
            fputs("Conducted TX1 attenuation must not be lower than the calibrated minimum\n", stderr);
            return -1;
        }
    } else if (override) {
        if (!antennas || (strcmp(attenuation, "89750") && strcmp(attenuation, "83750") &&
                          strcmp(attenuation, "77750") && strcmp(attenuation, "71750"))) {
            fputs("TX1 attenuation override requires shielded --nav-rf and a supported attenuation step\n", stderr);
            return -1;
        }
        capture->tx_attenuation_mdb = (uint32_t)strtoul(attenuation, NULL, 10);
    }
    const char *bandwidth = getenv("E200_NAV_TX_BW_HZ");
    if (bandwidth && *bandwidth) {
        const char *resident = getenv("E200_NAV_CLOCK_RESIDENT");
        if (!rf || !resident || strcmp(resident, "yes") ||
            (strcmp(bandwidth, "36000000") && strcmp(bandwidth, "56000000"))) {
            fputs("TX bandwidth override requires resident offset-iq --nav-rf and 36000000 or 56000000 Hz\n",
                  stderr);
            return -1;
        }
        capture->tx_bandwidth_hz = !strcmp(bandwidth, "56000000") ? OFFSET_WIDE_TX_BW_HZ : OFFSET_TX_BW_HZ;
    }
    for (unsigned i = 2; i <= 3; ++i) {
        if (stat(argv[i], &st) || !S_ISREG(st.st_mode)) {
            fputs("Invalid navigation scene input (regular RINEX and CONFIG files required)\n", stderr);
            return -1;
        }
    }
    if (gnss_e200_static_scene_open(argv[2], argv[3], &capture->scene, &capture->settings, &error)) {
        fprintf(stderr, "Invalid navigation scene: %s\n", error.message);
        return -1;
    }
    if (!e200_ab_gain(getenv("E200_AB_GAIN_MODE"), capture->settings.max_channels) ||
        capture->settings.duration_ms != SHIELDED_MAX_DURATION_MS) {
        fputs("A/B bench requires a valid gain plan and a 120-second fixture\n", stderr);
        return -1;
    }
    if (!rf && (capture->settings.duration_ms != 1 || capture->settings.sample_rate_hz != 7680000)) {
        fputs("Navigation chip capture requires duration_ms=1 at 7680000 samples/s\n", stderr);
        return -1;
    }
    const uint32_t max_duration_ms = antennas ? SHIELDED_MAX_DURATION_MS : RF_MAX_DURATION_MS;
    if (rf && (capture->settings.duration_ms > max_duration_ms ||
               capture->settings.sample_rate_hz != 7680000)) {
        fprintf(stderr, "Navigation RF bench requires duration_ms <= %u at 7680000 samples/s\n",
                max_duration_ms);
        return -1;
    }
    for (unsigned i = 4; i <= (rf ? 4u : 5u); ++i) {
        if (!lstat(argv[i], &st) || errno != ENOENT) {
            fputs("Navigation output must not exist (including symbolic links)\n", stderr);
            return -1;
        }
    }
    const unsigned capacity=gnss_e200_ab_nav_capacity();
    if (!capacity || capture->settings.max_channels > capacity) {
        fputs("A/B navigation requires shell 0x474e000c or 0x474e000a with sufficient lane capacity\n", stderr);
        return -1;
    }
    uint32_t capability=0;
    if (read_navigation_capability(&capability)) {
        fputs("Cannot read navigation shell capability\n", stderr);
        return -1;
    }
    if (capability != OFFSET_SHELL_CAP) {
        fputs("A/B fixture requires the 61.44 MSPS offset-IQ capability\n", stderr);
        return -1;
    }
    capture->offset_iq = true;
    if (capture->tx_bandwidth_hz && !capture->offset_iq) {
        fputs("TX bandwidth override requires the running offset-iq PL\n", stderr);
        return -1;
    }
    if (!capture->tx_bandwidth_hz)
        capture->tx_bandwidth_hz = capture->offset_iq ? OFFSET_TX_BW_HZ : GPS_TX_BW_HZ;
    if (capture->offset_iq && !rf) {
        fputs("Use the baseband PL for the 7.68 MS/s chip capture\n", stderr);
        return -1;
    }
    /* Exclusive creation is before radio setup; a failing open cannot radiate. */
    capture->frames = fopen(argv[4], "wbx");
    if (!rf && capture->frames)
        capture->iq = fopen(argv[5], "wbx");
    if (!capture->frames || (!rf && !capture->iq)) {
        fputs("Cannot create exclusive navigation output files\n", stderr);
        return -1;
    }
    return 0;
}

#endif

#ifndef E200_WEB12
static int web_preflight(int argc, char **argv, struct navigation_capture *capture)
{
    unsigned count = (unsigned)(argc - 4) / 3, seconds, value;
    gnss_e200_web_waypoint path[GNSS_SCENE_MAX_WAYPOINTS];
    gnss_error error = {0};
    uint32_t capability;
    struct stat cancel_pipe;
    if (fstat(STDIN_FILENO, &cancel_pipe) || !S_ISFIFO(cancel_pipe.st_mode) ||
        !tx_uint(argv[2], 120, &seconds) || seconds < (count > 1 ? 60u : 1u) ||
        !tx_uint(argv[3], 78000, &value) || value % TX_ATTEN_STEP_MDB ||
        gnss_e200_tx_cancelled(STDIN_FILENO)) {
        fputs("Invalid or cancelled resident web TX request\n", stderr);
        return -1;
    }
    for (unsigned i = 0; i < count; ++i) {
        char **p = argv + 4 + 3 * i;
        if (!tx_double(p[0], -90, 90, &path[i].lat) || !tx_double(p[1], -180, 180, &path[i].lon) ||
            !tx_double(p[2], -500, 100000, &path[i].height_m)) return -1;
    }
    if (gnss_e200_v4_nav_profile(&error) || read_navigation_capability(&capability) ||
        capability != OFFSET_SHELL_CAP) {
        fputs("Resident web TX needs offset-IQ navigation PL\n", stderr);
        return -1;
    }
    const char *rinex = "/usr/share/e200-gnss-data/brdc0010.22n";
    const char *profile = getenv("E200_WEB_GPS_PROPAGATION");
    unsigned models = GNSS_PROPAGATION_NOMINAL;
    if (!profile) profile = "nominal";
    if (strcmp(profile, "vacuum") == 0)
        models = GNSS_PROPAGATION_VACUUM;
    else if (strcmp(profile, "tropo") == 0)
        models = GNSS_PROPAGATION_TROPOSPHERE;
    else if (strcmp(profile, "nominal") != 0) {
        fputs("Unknown web TX propagation profile\n", stderr);
        return -1;
    }
    const char *start_name = getenv("E200_WEB_GPS_START");
    if (!start_name) start_name = "legacy";
    gnss_web_gps_start start = GNSS_WEB_GPS_START_LEGACY;
    if (count == 1 && strcmp(start_name, "lnav-lead12") == 0)
        start = GNSS_WEB_GPS_START_LNAV_LEAD12;
    else if (count == 1 && strcmp(start_name, "lnav-week-page30") == 0)
        start = GNSS_WEB_GPS_START_WEEK_PAGE30;
    else if (count == 1 && strcmp(start_name, "lnav-week-page60") == 0)
        start = GNSS_WEB_GPS_START_WEEK_PAGE60;
    else if (strcmp(start_name, "legacy") != 0) {
        fputs("Unknown or unsupported web TX start profile\n", stderr);
        return -1;
    }
    int rc = gnss_e200_web_tx_open_with_start(rinex, path, count, seconds, models, start,
        &capture->scene, &capture->settings, &error);
    if (rc) {
        fprintf(stderr, "Resident web TX scene rejected: %s\n", error.message);
        return -1;
    }
    printf("E200 GPS propagation: %s\n", profile);
    printf("E200 GPS start: profile=%s week=%d sow=%.0f\n", start_name, capture->settings.start.week,
        capture->settings.start.tow);
    capture->tx_attenuation_mdb = value;
    capture->tx_bandwidth_hz = OFFSET_TX_BW_HZ;
    capture->offset_iq = true;
    capture->web = true;
    return 0;
}

#else
static int web_b1i_open(struct navigation_capture *capture, const gnss_e200_web_waypoint *points,
                        unsigned count, const char *metadata)
{
    if (!e200_web_has_b1i()) {
        fputs("B1I requires a matching dual-mode bitstream\n", stderr);
        return -1;
    }
    struct tx_b1i_plan plan;
    struct tx_point coords[TX_MAX_POINTS];
    if (count > TX_MAX_POINTS) return -1;
    for (unsigned i = 0; i < count; ++i)
        coords[i] = (struct tx_point){points[i].lat, points[i].lon, points[i].height_m};
    const enum tx_b1i_result result = tx_b1i_plan_track(metadata, coords, count, &plan);
    if (result != TX_B1I_OK) {
        fputs(result == TX_B1I_TIME ? "E200 WEB B1I_TIME\n" :
              result == TX_B1I_COVERAGE ? "E200 WEB B1I_COVERAGE\n" :
              result == TX_B1I_DURATION ? "E200 WEB B1I_DURATION\n" :
              result == TX_B1I_CHANGED ? "E200 WEB B1I_CHANGED\n" : "E200 WEB B1I_NAV\n", stderr);
        return -1;
    }
    capture->b1i_scene.scene = plan.scene;
    capture->b1i_scene.iono = plan.iono;
    capture->b1i_scene.pages = plan.pages;
    capture->b1i = true;
    capture->settings.continuous = true;
    printf("E200 B1I start: BDT week=%d sow=%.6f channels=%u\n",
        plan.scene.start.week, plan.scene.start.sow, plan.scene.count);
    return 0;
}

static int web_preflight(int argc, char **argv, struct navigation_capture *capture)
{
    unsigned count = (unsigned)(argc - 4) / 3, seconds, value;
    gnss_e200_web_waypoint path[GNSS_SCENE_MAX_WAYPOINTS];
    gnss_error error = {0};
    uint32_t capability=0;
    struct stat cancel_pipe;
    const char *mode=getenv("E200_WEB_CONTINUOUS");
    bool continuous=mode && strcmp(mode,"1") == 0;
    bool auto_track=continuous && count>1 && !strcmp(argv[2],"auto");
    seconds=0;
    if (fstat(STDIN_FILENO, &cancel_pipe) || !S_ISFIFO(cancel_pipe.st_mode) ||
        (!auto_track && (!tx_uint(argv[2], E200_TX_MAX_SECONDS, &seconds) ||
                         (count > 1 ? seconds < 60u : (continuous ? seconds != 0 : seconds == 0)))) ||
        !tx_uint(argv[3], E200_TX_ATTEN_LIMIT, &value) || value % TX_ATTEN_STEP_MDB ||
        gnss_e200_tx_cancelled(STDIN_FILENO)) {
        fputs("Invalid or cancelled resident web TX request\n", stderr);
        return -1;
    }
    for (unsigned i = 0; i < count; ++i) {
        char **p = argv + 4 + 3 * i;
        if (!tx_double(p[0], -90, 90, &path[i].lat) || !tx_double(p[1], -180, 180, &path[i].lon) ||
            !tx_double(p[2], -500, 100000, &path[i].height_m)) return -1;
    }
    if (!e200_web12_attenuation(value) || gnss_e200_ab_nav_capacity() != 12 ||
        read_navigation_capability(&capability) || capability != OFFSET_SHELL_CAP) {
        fputs("Web A/B TX requires the qualified 12-lane shielded profile\n", stderr);
        return -1;
    }
    const char *shielded = getenv("E200_NAV_RF_SHIELDED");
    if (!shielded || strcmp(shielded,"yes") != 0) return -1;
    const char *b1i = getenv("E200_WEB_B1I");
    if (b1i) {
        if (!continuous || (count > 1 && !auto_track) || web_b1i_open(capture,path,count,b1i)) return -1;
        capture->tx_attenuation_mdb = value;
        capture->tx_bandwidth_hz = OFFSET_TX_BW_HZ;
        capture->offset_iq = capture->web = true;
        return 0;
    }
    const char *rinex = "/usr/share/e200-gnss-data/brdc0010.22n";
    gnss_gps_time recent = {E200_REPLAY_GPS_WEEK,E200_REPLAY_GPS_TOW};
    const char *selection=getenv("E200_WEB_NAV");
    bool use_recent=continuous && selection && strcmp(selection,"recent") == 0;
    bool use_upload=continuous && selection && strcmp(selection,"uploaded") == 0;
    int nav_fd=-1;
    char uploaded[48];
    if (use_recent) rinex = E200_TX_GPS_BUILTIN_FILE;
    if (use_upload) {
        nav_fd=tx_nav_open();
        if (nav_fd<0) return -1;
        snprintf(uploaded,sizeof(uploaded),"/proc/self/fd/%d",nav_fd);
        if (!tx_nav_epoch(uploaded,&recent)) { close(nav_fd); return -1; }
        rinex=uploaded;
    }
    int rc = continuous ? gnss_e200_web_tx_open_continuous(rinex,path,count,seconds,
        use_recent || use_upload ? &recent : NULL,
        &capture->scene,&capture->settings,&error) :
        gnss_e200_web_tx_open_profile(rinex,path,count,seconds,GNSS_PROPAGATION_NOMINAL,
        &capture->scene,&capture->settings,&error);
    if (nav_fd>=0) close(nav_fd);
    if (rc) {
        if (auto_track && rc == GNSS_E_STALE) fputs("E200 WEB TRACK_COVERAGE\n", stderr);
        fprintf(stderr,"Web A/B scene rejected: %s\n",error.message);
        return -1;
    }
    printf("E200 GPS start: week=%d sow=%.0f channels=%u\n",capture->settings.start.week,
        capture->settings.start.tow,capture->settings.max_channels);
    capture->tx_attenuation_mdb = value;
    capture->tx_bandwidth_hz = OFFSET_TX_BW_HZ;
    capture->offset_iq = true;
    capture->web = true;
    return 0;
}

#endif

static int navigation_iq(struct ad9361_rf_phy *phy, struct navigation_capture *capture)
{
    struct axi_adc *adc = phy->rx_adc;
    gnss_error error = {0};
    set_dac_source(adc, AXI_DAC_DATA_SEL_ZERO);
    if (ad9361_bist_prbs(phy, BIST_DISABLE) < 0 || tx_lo_off(phy) ||
        ad9361_bist_loopback(phy, 1) < 0)
        return -EIO;
    int cfg = ad9361_spi_read(phy->spi, REG_BIST_CONFIG);
    int observe = ad9361_spi_read(phy->spi, REG_OBSERVE_CONFIG);
    int synth = ad9361_spi_read(phy->spi, REG_TX_SYNTH_POWER_DOWN_OVERRIDE);
    if (cfg != 0 || observe < 0 || !(observe & DATA_PORT_LOOP_TEST_ENABLE) ||
        synth < 0 || !(synth & TX_LO_POWER_DOWN))
        return -EIO;
    for (unsigned c = 0; c < CHANNELS; ++c) {
        uint32_t input, source, format;
        uint32_t wanted = c < 2 ? AXI_DAC_DATA_SEL_DMA : AXI_DAC_DATA_SEL_ZERO;
        uint32_t format_mask = AXI_ADC_FORMAT_SIGNEXT | AXI_ADC_FORMAT_ENABLE | AXI_ADC_ENABLE;
        axi_adc_write(adc, AXI_ADC_REG_CHAN_CNTRL(c), format_mask);
        axi_adc_write(adc, AXI_ADC_REG_CHAN_CNTRL_3(c), 0);
        axi_adc_write(adc, DAC_SOURCE(c), wanted);
        axi_adc_read(adc, AXI_ADC_REG_CHAN_CNTRL(c), &format);
        axi_adc_read(adc, AXI_ADC_REG_CHAN_CNTRL_3(c), &input);
        axi_adc_read(adc, DAC_SOURCE(c), &source);
        if (input || (source & 15u) != wanted || (format & format_mask) != format_mask)
            return -EIO;
    }
    axi_adc_write(adc, DAC_SYNC, 1);
    puts("Navigation routing: 7.68 MS/s; ADC pin data SIGNEXT; TX1 bridge, TX2 ZERO; chip digital loop; TX LO off");
    int rc = gnss_e200_v4_nav_capture(capture->scene, capture->settings.duration_ms,
        capture->settings.max_channels, capture->frames, capture->iq, &error);
    if (rc)
        fprintf(stderr, "Navigation capture failed: %s\n", error.message);
    return rc;
}

#ifdef E200_WEB12
static int web_radio_control(void *context)
{
    struct ad9361_rf_phy *phy = context;
    struct pollfd control = {.fd = STDIN_FILENO, .events = POLLIN};
    int ready = poll(&control, 1, 0);
    if (ready <= 0) return ready < 0 && errno != EINTR;
    if (control.revents != POLLIN) return 1; /* EOF takes precedence over queued writes. */
    uint32_t requested, readback;
    if (read(control.fd, &requested, sizeof(requested)) != sizeof(requested) ||
        !e200_web12_attenuation(requested) ||
        ad9361_set_tx_attenuation(phy, TX1, requested) < 0 ||
        ad9361_get_tx_attenuation(phy, TX1, &readback) < 0 || readback != requested) {
        fputs("TX1 attenuation update could not be confirmed\n", stderr);
        return 1;
    }
    printf("E200 WEB SET_ATTEN %" PRIu32 "\n", readback);
    fflush(stdout);
    return 0;
}

#endif

static int navigation_rf(struct ad9361_rf_phy *phy, struct navigation_capture *capture)
{
    struct axi_adc *adc = phy->rx_adc;
    gnss_error error = {0};
    uint64_t lo;
    uint32_t bandwidth, tx1;
    set_dac_source(adc, AXI_DAC_DATA_SEL_ZERO);
    if (ad9361_bist_prbs(phy, BIST_DISABLE) < 0 || ad9361_bist_loopback(phy, 0) < 0 ||
        ad9361_get_tx_lo_freq(phy, &lo) < 0 ||
        ad9361_get_tx_rf_bandwidth(phy, &bandwidth) < 0) {
        fputs("Cannot disable BIST or read TX LO/bandwidth\n", stderr);
        return -EIO;
    }
    printf("TX setup readback: LO=%" PRIu64 " Hz bandwidth=%" PRIu32 " Hz\n", lo, bandwidth);
    /* no-OS rounds the fractional PLL word and truncates the LO readback
     * to an even Hz. For this L1 profile that can move the result by 2 Hz. */
    const uint64_t expected_lo = navigation_lo(capture);
    if (lo < expected_lo - GPS_LO_READBACK_TOL_HZ ||
        lo > expected_lo + GPS_LO_READBACK_TOL_HZ || bandwidth != capture->tx_bandwidth_hz) {
        fputs("TX LO or bandwidth readback does not match profile\n", stderr);
        return -EIO;
    }
    int bist = ad9361_spi_read(phy->spi, REG_BIST_CONFIG);
    int observe = ad9361_spi_read(phy->spi, REG_OBSERVE_CONFIG);
    if (bist != 0 || observe < 0 || (observe & DATA_PORT_LOOP_TEST_ENABLE)) {
        fprintf(stderr, "TX BIST/loopback did not clear: BIST=%#x OBSERVE=%#x\n", bist, observe);
        return -EIO;
    }
    if ((capture->tx_attenuation_mdb != MAX_TX_ATTEN_MDB &&
         ad9361_set_tx_attenuation(phy, TX1, capture->tx_attenuation_mdb) < 0) ||
        ad9361_get_tx_attenuation(phy, TX1, &tx1) < 0 || tx1 != capture->tx_attenuation_mdb) {
        fputs("TX1 attenuation setting did not read back correctly\n", stderr);
        return -EIO;
    }
    if (capture->web) {
        printf("E200 WEB ATTEN %" PRIu32 "\n", tx1);
        if (gnss_e200_tx_cancelled(STDIN_FILENO)) return -EINTR;
    }
    if (ad9361_tx_lo_powerdown(phy, ON) < 0)
        return -EIO;
    int synth = ad9361_spi_read(phy->spi, REG_TX_SYNTH_POWER_DOWN_OVERRIDE);
    if (synth < 0 || (synth & TX_LO_POWER_DOWN))
        return -EIO;
    bool locked = false;
    for (unsigned ms = 0; ms < 50; ++ms) {
        int reg = ad9361_spi_read(phy->spi, REG_TX_CP_OVERRANGE_VCO_LOCK);
        if (reg < 0)
            return -EIO;
        if (reg & VCO_LOCK) {
            locked = true;
            break;
        }
        no_os_mdelay(1);
    }
    if (!locked) {
        fputs("TX LO did not lock\n", stderr);
        return -EIO;
    }
    for (unsigned c = 0; c < CHANNELS; ++c) {
        uint32_t source;
        uint32_t wanted = c < 2 ? AXI_DAC_DATA_SEL_DMA : AXI_DAC_DATA_SEL_ZERO;
        axi_adc_write(adc, DAC_SOURCE(c), wanted);
        axi_adc_read(adc, DAC_SOURCE(c), &source);
        if ((source & 15u) != wanted)
            return -EIO;
    }
    axi_adc_write(adc, DAC_SYNC, 1);
    printf("RF bench armed: TX LO=%" PRIu64 " Hz locked; bandwidth=%" PRIu32
           " Hz; TX1 bridge, TX2 ZERO; TX1 attenuation=%" PRIu32 " mdB; duration=%" PRIu32 " ms\n",
           lo, bandwidth, tx1, capture->settings.duration_ms);
#ifdef E200_WEB12
    int rc;
    if (capture->b1i) rc = gnss_e200_b1i_web_tx(&capture->b1i_scene,STDIN_FILENO,web_radio_control,phy,&error);
    else if (capture->web) rc = gnss_e200_v4_web_tx_controlled(capture->scene,
        capture->settings.continuous ? 0 : capture->settings.duration_ms,
        capture->settings.max_channels, STDIN_FILENO, web_radio_control, phy, &error);
    else rc = gnss_e200_v4_nav_trace(capture->scene, capture->settings.duration_ms,
            capture->settings.max_channels, capture->frames, &error);
    if (capture->web && capture->settings.continuous && rc == GNSS_E_STALE &&
        (strstr(error.message, "Ephemeris outside") || strstr(error.message, "Validity does not cover")))
        puts("E200 WEB NAV_EXPIRED");
#else
    int rc = capture->web ? gnss_e200_v4_web_tx_run(capture->scene,
        capture->settings.duration_ms, capture->settings.max_channels, STDIN_FILENO, &error) :
        gnss_e200_v4_nav_trace(capture->scene, capture->settings.duration_ms,
            capture->settings.max_channels, capture->frames, &error);
#endif
    if (rc)
        fprintf(stderr, "Navigation RF bench failed: %s\n", error.message);
    return rc;
}

/* Match the ARM_ACK clock in gnss-ps and the board script's /proc/uptime. */
static void log_radio_time(const char *phase)
{
    struct timespec stamp;
    if (clock_gettime(CLOCK_BOOTTIME, &stamp) == 0)
        printf("E200 RADIO EVENT %s uptime=%" PRIdMAX ".%09ld\n", phase,
               (intmax_t)stamp.tv_sec, stamp.tv_nsec);
}

int main(int argc, char **argv)
{
    struct ad9361_rf_phy *phy = NULL;
    uint32_t rx_rate, tx_rate, adc_version, dac_version, tx1, tx2;
    struct navigation_capture capture = {0};
    const bool web = argc >= 7 && argc <= 4 + 3 * (int)GNSS_SCENE_MAX_WAYPOINTS &&
        (argc - 4) % 3 == 0 && strcmp(argv[1], "--web-tx") == 0;
    const bool rf = web || (argc == 5 && strcmp(argv[1], "--nav-rf") == 0);
    const bool navigation = rf || (argc == 6 && strcmp(argv[1], "--nav-iq") == 0);
    const bool fixed = (argc == 2 || argc == 3) && strcmp(argv[1], "--fixed-iq") == 0;
    const bool high = (argc == 2 || argc == 3) && strcmp(argv[argc - 1], "--61m44") == 0;
    const bool low = navigation || ((argc == 2 || argc == 3) && strcmp(argv[argc - 1], "--7m68") == 0);
    int rx_delay, tx_delay, ret = 1;

    if (!navigation && argc != 1 && !(argc == 2 && (fixed || high || low)) && !(argc == 3 && fixed && (high || low))) {
        fprintf(stderr, "usage: %s [--fixed-iq] [--7m68 | --61m44]\n       --nav-iq RINEX CONFIG FRAMES.gps1 IQ.trace\n       --nav-rf RINEX CONFIG FRAMES.gps1\n", argv[0]);
        return 2;
    }
#ifdef E200_WEB12
    if (!rf) {
        fputs("A/B binary supports only shielded navigation bench commands\n", stderr);
        return 2;
    }
#endif
    setvbuf(stdout, NULL, _IOLBF, 0);
    if ((web && web_preflight(argc, argv, &capture)) ||
        (!web && navigation && navigation_preflight(argv, &capture, rf))) {
        ret = 2;
        goto done;
    }
    if (web && gnss_e200_tx_cancelled(STDIN_FILENO)) {
        ret = 2;
        goto done;
    }
    e200_ad9361_config_init();
    e200_default_init_param.spi_param.max_speed_hz = 1000000;
    e200_default_init_param.tx_attenuation_mdB = MAX_TX_ATTEN_MDB;
    if (rf) {
        e200_default_init_param.tx_synthesizer_frequency_hz = navigation_lo(&capture);
        e200_default_init_param.rf_tx_bandwidth_hz = capture.offset_iq ? OFFSET_TX_BW_HZ : GPS_TX_BW_HZ;
    }
    if (rf)
        log_radio_time("INIT_START");
    puts("Init E200 AD9361: SPI mode 1, 1 MHz; ext ref 40 MHz; LVDS 2R2T; TX attenuation 89750 mdB");
    if (ad9361_init(&phy, &e200_default_init_param) < 0)
        goto done;
    set_dac_source(phy->rx_adc, AXI_DAC_DATA_SEL_ZERO);
    if (tx_lo_off(phy))
        goto out;

    axi_adc_read(phy->rx_adc, ADC_VERSION, &adc_version);
    axi_adc_read(phy->rx_adc, DAC_VERSION, &dac_version);
    rx_delay = ad9361_spi_read(phy->spi, REG_RX_CLOCK_DATA_DELAY);
    tx_delay = ad9361_spi_read(phy->spi, REG_TX_CLOCK_DATA_DELAY);
    printf("ADI core: ADC=0x%08" PRIx32 " DAC=0x%08" PRIx32
           " RX-delay=0x%02x TX-delay=0x%02x\n",
           adc_version, dac_version, (unsigned)rx_delay, (unsigned)tx_delay);
    if (!adc_version || adc_version == UINT32_MAX || (dac_version >> 16) < 8 ||
        dac_version == UINT32_MAX || rx_delay < 0 || tx_delay < 0)
        goto out;
    /* Test the taps selected during initialization, at an explicitly read rate. */
    uint32_t expected = 30720000u;
    if (capture.offset_iq || high)
        expected = OFFSET_RATE;
    else if (low)
        expected = 7680000u;
    if (((low || high) && ad9361_set_trx_clock_chain_freq(phy, expected) < 0) ||
        tx_lo_off(phy) ||
        ad9361_get_rx_sampling_freq(phy, &rx_rate) < 0 ||
        ad9361_get_tx_sampling_freq(phy, &tx_rate) < 0 ||
        ad9361_get_tx_attenuation(phy, TX1, &tx1) < 0 ||
        ad9361_get_tx_attenuation(phy, TX2, &tx2) < 0)
        goto out;
    printf("Rate: RX=%" PRIu32 " TX=%" PRIu32 " samples/s; attenuation TX1=%" PRIu32
           " TX2=%" PRIu32 " mdB\n", rx_rate, tx_rate, tx1, tx2);
    if (rx_rate != expected || tx_rate != expected || tx1 != MAX_TX_ATTEN_MDB || tx2 != MAX_TX_ATTEN_MDB)
        goto out;
    if (low && check_data_clock(phy->rx_adc, expected))
        goto out;
    if (rf) {
        /* Preserve the known init profile. Apply the optional wide setting only
         * after the final sample rate is checked, while the stream is disarmed. */
        if (capture.tx_bandwidth_hz == OFFSET_WIDE_TX_BW_HZ &&
            (ad9361_set_tx_rf_bandwidth(phy, capture.tx_bandwidth_hz) < 0 || tx_lo_off(phy))) {
            fputs("Could not apply 56000000 Hz TX bandwidth at 61.44 MSPS\n", stderr);
            goto out;
        }
        log_radio_time("INIT_DONE");
        ret = navigation_rf(phy, &capture) != 0;
    } else if (navigation) {
        if (check_pn(phy, false) || check_pn(phy, true))
            goto out;
        ret = navigation_iq(phy, &capture) != 0;
    } else if (fixed) {
        ret = fixed_iq(phy) != 0;
    } else {
        int rx = check_pn(phy, false);
        int tx = check_pn(phy, true);
        ret = rx || tx;
    }
out:
    if (quiet(phy))
        ret = 1;
    else if (web)
        puts("E200 WEB QUIET");
    ad9361_remove(phy);
done:
    if (capture.frames && fclose(capture.frames)) ret = 1;
    if (capture.iq && fclose(capture.iq)) ret = 1;
    gnss_scene_free(capture.scene);
    if (!ret)
        puts(rf ? "COMPLETED navigation RF bench sequence" : navigation ? "CAPTURED navigation chip digital loopback; host comparison pending" : fixed ? "CAPTURED fixed IQ internal digital loopback; host comparison pending" :
             "PASS: AD9361 RX and TX LVDS verified; no application IQ selected");
    return ret;
}
