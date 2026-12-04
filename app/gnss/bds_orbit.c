#include <math.h>
#include "gnss_bds_orbit.h"
#include "bds_time_internal.h"

/* B1I ICD Table 5-11 (BDCS) and section 5.2.4.9. */
static const double gravity = 3.986004418e14;
static const double rotation = 7.2921150e-5;
static const double light = 299792458.0;

static int add_seconds(gnss_bdt_time time, double step, gnss_bdt_time *out)
{
    double sow = time.sow + step;
    int64_t week = time.week;
    if (sow < 0) {
        sow += GNSS_BDT_WEEK_SECONDS;
        --week;
    }
    /* Rounding just below the boundary can also produce exactly one week. */
    if (sow >= GNSS_BDT_WEEK_SECONDS) {
        sow -= GNSS_BDT_WEEK_SECONDS;
        ++week;
    }
    if (week < 0 || week > INT32_MAX || !(sow >= 0 && sow < GNSS_BDT_WEEK_SECONDS)) return GNSS_E_RANGE;
    *out = (gnss_bdt_time){ (int32_t)week, sow };
    return GNSS_OK;
}

static bool ephemeris_valid(const gnss_bds_ephemeris *e)
{
    if (!gnss_bds_d1_eligible(e) || !bdt_valid(e->toc) || !bdt_valid(e->toe)
        || !(e->ecc >= 0 && e->ecc < 0.5) || !(e->sqrt_a >= 4000 && e->sqrt_a < 8192)) return false;
    const double values[] = {
        e->af0, e->af1, e->af2, e->delta_n, e->m0, e->omega0, e->omega_dot, e->omega, e->i0,
        e->idot, e->cuc, e->cus, e->crc, e->crs, e->cic, e->cis, e->tgd1
    };
    for (size_t i = 0; i < sizeof(values) / sizeof(*values); ++i)
        if (!isfinite(values[i])) return false;
    return true;
}

static bool fresh(const gnss_bds_ephemeris *e, gnss_bdt_time time, double tolerance)
{
    double limit = GNSS_BDS_REFERENCE_AGE_S + tolerance;
    return fabs(bdt_delta(time, e->toe)) <= limit && fabs(bdt_delta(time, e->toc)) <= limit;
}

static int state_at(const gnss_bds_ephemeris *e, gnss_bdt_time time, gnss_bds_satellite_state *out)
{
    double tk = bdt_delta(time, e->toe), tc = bdt_delta(time, e->toc);

    double a = e->sqrt_a * e->sqrt_a;
    double motion = sqrt(gravity) / (a * e->sqrt_a) + e->delta_n;
    double mean = e->m0 + motion * tk, E = mean;
    bool converged = false;
    for (unsigned k = 0; k < 20; ++k) {
        double step = (E - e->ecc * sin(E) - mean) / (1 - e->ecc * cos(E));
        E -= step;
        if (fabs(step) <= 1e-13) {
            converged = true;
            break;
        }
    }
    if (!converged) return GNSS_E_RANGE;

    double sE = sin(E), cE = cos(E), den = 1 - e->ecc * cE, Edot = motion / den;
    double root = sqrt(1 - e->ecc * e->ecc);
    double phi = atan2(root * sE, cE - e->ecc) + e->omega, pdot = root * Edot / den;
    double c2 = cos(2 * phi), s2 = sin(2 * phi);
    double u = phi + e->cus * s2 + e->cuc * c2;
    double r = a * den + e->crs * s2 + e->crc * c2;
    double i = e->i0 + e->idot * tk + e->cis * s2 + e->cic * c2;
    double udot = pdot * (1 + 2 * (e->cus * c2 - e->cuc * s2));
    double rdot = a * e->ecc * sE * Edot + 2 * pdot * (e->crs * c2 - e->crc * s2);
    double idot = e->idot + 2 * pdot * (e->cis * c2 - e->cic * s2);
    double ndot = e->omega_dot - rotation;
    double node = e->omega0 + ndot * tk - rotation * e->toe.sow;

    double x = r * cos(u), y = r * sin(u);
    double xd = rdot * cos(u) - y * udot, yd = rdot * sin(u) + x * udot;
    double cn = cos(node), sn = sin(node), ci = cos(i), si = sin(i);
    double yc = y * ci, ycd = yd * ci - y * si * idot;
    double relativity = -2 * sqrt(gravity) * e->ecc * e->sqrt_a / (light * light);
    gnss_bds_satellite_state result = {
        .position_m = { x * cn - yc * sn, x * sn + yc * cn, y * si },
        .clock_s = e->af0 + tc * (e->af1 + tc * e->af2) + relativity * sE - e->tgd1,
        .clock_drift_sps = e->af1 + 2 * tc * e->af2 + relativity * cE * Edot
    };
    result.velocity_mps[0] = xd * cn - ycd * sn - ndot * result.position_m[1];
    result.velocity_mps[1] = xd * sn + ycd * cn + ndot * result.position_m[0];
    result.velocity_mps[2] = yd * si + y * ci * idot;
    for (unsigned k = 0; k < 3; ++k)
        if (!isfinite(result.position_m[k]) || !isfinite(result.velocity_mps[k])) return GNSS_E_RANGE;
    if (!isfinite(result.clock_drift_sps) || !(fabs(result.clock_s) < 1)) return GNSS_E_RANGE;
    *out = result;
    return GNSS_OK;
}

int gnss_bds_satellite_state_at(const gnss_bds_ephemeris *e, gnss_bdt_time time, gnss_bds_satellite_state *out)
{
    if (!e || !out) return GNSS_E_ARGUMENT;
    if (!bdt_valid(time) || !ephemeris_valid(e)) return GNSS_E_RANGE;
    if (!fresh(e, time, 0)) return GNSS_E_STALE;
    return state_at(e, time, out);
}

int gnss_bds_range_moving_at(const gnss_bds_ephemeris *e, gnss_bdt_time time,
                             const double receiver[3], const double velocity[3], gnss_bds_range *out)
{
    if (!e || !receiver || !out) return GNSS_E_ARGUMENT;
    if (!bdt_valid(time) || !ephemeris_valid(e)) return GNSS_E_RANGE;
    for (unsigned i = 0; i < 3; ++i)
        if (!(fabs(receiver[i]) <= 1e7) || (velocity && !(fabs(velocity[i]) < light))) return GNSS_E_RANGE;
    /* Permit the solver's full one-second light-time window before testing
     * age at the converged transmit time. */
    if (!fresh(e, time, 1)) return GNSS_E_STALE;

    gnss_bds_range result = {0};
    gnss_bds_satellite_state state;
    double tau = 0, cn = 1, sn = 0, los[3];
    bool converged = false;
    for (unsigned k = 0; k < 12; ++k) {
        int rc = add_seconds(time, -tau, &result.transmit_time);
        if (rc) return rc;
        rc = state_at(e, result.transmit_time, &state);
        if (rc) return rc;
        cn = cos(rotation * tau);
        sn = sin(rotation * tau);
        double *p = result.satellite_rx_frame_m;
        p[0] = cn * state.position_m[0] + sn * state.position_m[1];
        p[1] = cn * state.position_m[1] - sn * state.position_m[0];
        p[2] = state.position_m[2];
        for (unsigned i = 0; i < 3; ++i) los[i] = p[i] - receiver[i];
        result.geometric_m = hypot(hypot(los[0], los[1]), los[2]);
        double next = result.geometric_m / light;
        if (!(next > 0 && next < 1)) return GNSS_E_RANGE;
        if (fabs(next - tau) < 2e-12) {
            converged = true;
            break;
        }
        tau = next;
    }
    if (!converged) return GNSS_E_RANGE;
    if (!fresh(e, result.transmit_time, 0)) return GNSS_E_STALE;

    for (unsigned i = 0; i < 3; ++i) los[i] /= result.geometric_m;
    const double *p = result.satellite_rx_frame_m, *v = state.velocity_mps;
    double projected = los[0] * (cn * v[0] + sn * v[1])
                     + los[1] * (cn * v[1] - sn * v[0]) + los[2] * v[2];
    double rotation_term = rotation * (los[0] * p[1] - los[1] * p[0]);
    /* Receiver velocity changes the numerator, not the derivative in tau. */
    double relative = projected;
    if (velocity)
        relative -= los[0] * velocity[0] + los[1] * velocity[1] + los[2] * velocity[2];
    double geometric_rate = relative / (1 + (projected - rotation_term) / light);
    result.satellite_clock_s = state.clock_s;
    result.pseudorange_m = result.geometric_m - light * state.clock_s;
    result.pseudorange_rate_mps = geometric_rate - (light - geometric_rate) * state.clock_drift_sps;
    result.doppler_hz = -result.pseudorange_rate_mps * GNSS_BDS_B1I_CARRIER_HZ / light;
    if (!(result.pseudorange_m > 0) || !isfinite(result.doppler_hz)) return GNSS_E_RANGE;
    int rc = add_seconds(result.transmit_time, state.clock_s, &result.signal_time);
    if (rc) return rc;
    *out = result;
    return GNSS_OK;
}

int gnss_bds_range_at(const gnss_bds_ephemeris *e, gnss_bdt_time time,
                      const double receiver[3], gnss_bds_range *out)
{
    return gnss_bds_range_moving_at(e, time, receiver, NULL, out);
}
