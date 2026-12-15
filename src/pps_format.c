/*
 * pps_format.c - the PPS object encoding for GhostScan QNX.
 *
 * Formatters turn state into PPS text; parsers turn PPS text
 * back into state. The pair is exact: format then parse
 * reproduces every published field bit-for-bit (doubles ride
 * on %.17g for that reason). See pps_layout.h for the object
 * layout and the reject-don't-escape rule for illegal
 * characters.
 */
#include "pps_layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Writing                                                             */
/* ------------------------------------------------------------------ */

static int text_legal(const char *s, int is_key)
{
    size_t i;

    if (s == NULL || (is_key && s[0] == '\0')) {
        return 0;
    }
    for (i = 0; s[i] != '\0'; i++) {
        if (s[i] == '\n' || s[i] == '\r') {
            return 0;
        }
        if (is_key && s[i] == ':') {
            return 0;
        }
    }
    return 1;
}

int pps_append_attr(char *buf, size_t buflen, size_t *used,
                    const char *key, const char *value)
{
    size_t klen;
    size_t vlen;
    size_t need;

    if (buf == NULL || used == NULL ||
        !text_legal(key, 1) || !text_legal(value, 0)) {
        return -1;
    }
    klen = strlen(key);
    vlen = strlen(value);
    need = klen + 2 + vlen + 1;         /* "::" and the newline  */
    if (*used + need + 1 > buflen) {    /* +1 for the NUL        */
        return -1;
    }
    memcpy(buf + *used, key, klen);
    *used += klen;
    buf[(*used)++] = ':';
    buf[(*used)++] = ':';
    memcpy(buf + *used, value, vlen);
    *used += vlen;
    buf[(*used)++] = '\n';
    buf[*used] = '\0';
    return 0;
}

static int attr_str(char *buf, size_t buflen, size_t *used,
                    const char *key, const char *value)
{
    return pps_append_attr(buf, buflen, used, key, value);
}

static int attr_d(char *buf, size_t buflen, size_t *used,
                  const char *key, double value)
{
    char tmp[40];

    /* %.17g: the shortest form that strtod() reads back as the
     * identical double. PPS values are strings; the round-trip
     * is earned here. */
    snprintf(tmp, sizeof(tmp), "%.17g", value);
    return pps_append_attr(buf, buflen, used, key, tmp);
}

static int attr_l(char *buf, size_t buflen, size_t *used,
                  const char *key, long value)
{
    char tmp[24];

    snprintf(tmp, sizeof(tmp), "%ld", value);
    return pps_append_attr(buf, buflen, used, key, tmp);
}

static int attr_ul(char *buf, size_t buflen, size_t *used,
                   const char *key, unsigned long value)
{
    char tmp[24];

    snprintf(tmp, sizeof(tmp), "%lu", value);
    return pps_append_attr(buf, buflen, used, key, tmp);
}

#define PPS_STEP(expr) do { if ((expr) != 0) { return -1; } } while (0)

int pps_format_state(const vehicle_state_t *s, char *buf, size_t buflen)
{
    size_t used = 0;

    if (s == NULL || buf == NULL || buflen == 0) {
        return -1;
    }
    buf[0] = '\0';

    PPS_STEP(attr_ul(buf, buflen, &used, "tick", (unsigned long)s->tick));
    PPS_STEP(attr_d(buf, buflen, &used, "rpm", s->live.rpm));
    PPS_STEP(attr_d(buf, buflen, &used, "speed_kmh", s->live.speed_kmh));
    PPS_STEP(attr_d(buf, buflen, &used, "coolant_c", s->live.coolant_c));
    PPS_STEP(attr_d(buf, buflen, &used, "intake_c", s->live.intake_c));
    PPS_STEP(attr_d(buf, buflen, &used, "throttle_pct", s->live.throttle_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "load_pct", s->live.load_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "fuel_level_pct",
                    s->live.fuel_level_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "fuel_rate_lph",
                    s->live.fuel_rate_lph));
    PPS_STEP(attr_d(buf, buflen, &used, "fuel_pressure_kpa",
                    s->live.fuel_pressure_kpa));
    PPS_STEP(attr_d(buf, buflen, &used, "map_kpa", s->live.map_kpa));
    PPS_STEP(attr_d(buf, buflen, &used, "voltage", s->live.voltage));
    PPS_STEP(attr_d(buf, buflen, &used, "odometer_km", s->live.odometer_km));
    PPS_STEP(attr_l(buf, buflen, &used, "moisture_pct",
                    (long)s->sensors.moisture_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "ambient_light_lux",
                    s->sensors.ambient_light_lux));
    PPS_STEP(attr_d(buf, buflen, &used, "shock_mag", s->sensors.shock_mag));
    PPS_STEP(attr_ul(buf, buflen, &used, "shock_tick",
                     (unsigned long)s->sensors.shock_tick));
    PPS_STEP(attr_l(buf, buflen, &used, "shock_pending",
                    s->sensors.shock_pending ? 1L : 0L));
    PPS_STEP(attr_d(buf, buflen, &used, "owner_distance_ft",
                    s->sensors.owner_distance_ft));
    PPS_STEP(attr_l(buf, buflen, &used, "owner_key_present",
                    s->sensors.owner_key_present ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "srs_fault",
                    s->sensors.srs_fault ? 1L : 0L));
    PPS_STEP(attr_d(buf, buflen, &used, "pitch_deg",
                    s->sensors.veh_pitch_deg));
    PPS_STEP(attr_d(buf, buflen, &used, "roll_deg",
                    s->sensors.veh_roll_deg));
    PPS_STEP(attr_d(buf, buflen, &used, "gps_lat_deg",
                    s->sensors.gps_lat_deg));
    PPS_STEP(attr_d(buf, buflen, &used, "gps_lon_deg",
                    s->sensors.gps_lon_deg));
    PPS_STEP(attr_d(buf, buflen, &used, "gps_heading_deg",
                    s->sensors.gps_heading_deg));
    PPS_STEP(attr_d(buf, buflen, &used, "radar_fwd_distance_m",
                    s->sensors.radar_fwd_distance_m));
    PPS_STEP(attr_d(buf, buflen, &used, "radar_fwd_rel_speed_mps",
                    s->sensors.radar_fwd_rel_speed_mps));
    PPS_STEP(attr_l(buf, buflen, &used, "radar_blind_left",
                    s->sensors.radar_blind_left ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "radar_blind_right",
                    s->sensors.radar_blind_right ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "wipers",
                    (long)s->actuators.wipers));
    PPS_STEP(attr_l(buf, buflen, &used, "dash_dim_pct",
                    (long)s->actuators.dash_dim_pct));
    PPS_STEP(attr_l(buf, buflen, &used, "headlights_on",
                    s->actuators.headlights_on ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "doors_locked",
                    s->actuators.doors_locked ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "windows_pct",
                    (long)s->actuators.windows_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "climate_setpoint_c",
                    s->actuators.climate_setpoint_c));
    PPS_STEP(attr_l(buf, buflen, &used, "engine_running",
                    s->actuators.engine_running ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "locator_active",
                    s->actuators.locator_active ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "locator_seconds_left",
                    (long)s->actuators.locator_seconds_left));
    PPS_STEP(attr_l(buf, buflen, &used, "hazards_active",
                    s->actuators.hazards_active ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "hvac_mode",
                    (long)s->actuators.hvac_mode));
    PPS_STEP(attr_l(buf, buflen, &used, "hvac_fan_pct",
                    (long)s->actuators.hvac_fan_pct));
    PPS_STEP(attr_l(buf, buflen, &used, "airbags_status",
                    (long)s->actuators.airbags_status));
    PPS_STEP(attr_l(buf, buflen, &used, "airbag_fault_lamp",
                    s->actuators.airbag_fault_lamp ? 1L : 0L));
    PPS_STEP(attr_ul(buf, buflen, &used, "airbag_deploy_count",
                     (unsigned long)s->actuators.airbag_deploy_count));
    PPS_STEP(attr_l(buf, buflen, &used, "fender_lights_on",
                    s->actuators.fender_lights_on ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "fender_override",
                    (long)s->actuators.fender_override));
    PPS_STEP(attr_l(buf, buflen, &used, "rear_tint_pct",
                    (long)s->actuators.rear_tint_pct));
    PPS_STEP(attr_l(buf, buflen, &used, "rear_tint_auto",
                    s->actuators.rear_tint_auto ? 1L : 0L));
    PPS_STEP(attr_d(buf, buflen, &used, "servo_fl_pct",
                    s->actuators.servo_fl_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "servo_fr_pct",
                    s->actuators.servo_fr_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "servo_rl_pct",
                    s->actuators.servo_rl_pct));
    PPS_STEP(attr_d(buf, buflen, &used, "servo_rr_pct",
                    s->actuators.servo_rr_pct));
    PPS_STEP(attr_l(buf, buflen, &used, "at_level",
                    s->actuators.at_level ? 1L : 0L));
    PPS_STEP(attr_d(buf, buflen, &used, "fuel_economy_mpg",
                    s->actuators.fuel_economy_mpg));
    PPS_STEP(attr_d(buf, buflen, &used, "trip_distance_km",
                    s->actuators.trip_distance_km));
    PPS_STEP(attr_d(buf, buflen, &used, "trip_fuel_used_l",
                    s->actuators.trip_fuel_used_l));
    PPS_STEP(attr_d(buf, buflen, &used, "trip_economy_mpg",
                    s->actuators.trip_economy_mpg));
    PPS_STEP(attr_l(buf, buflen, &used, "hazard_ahead_active",
                    s->actuators.hazard_ahead_active ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "hazard_ahead_kind",
                    (long)s->actuators.hazard_ahead_kind));
    PPS_STEP(attr_l(buf, buflen, &used, "hazard_ahead_severity",
                    (long)s->actuators.hazard_ahead_severity));
    PPS_STEP(attr_d(buf, buflen, &used, "hazard_ahead_distance_m",
                    s->actuators.hazard_ahead_distance_m));
    PPS_STEP(attr_l(buf, buflen, &used, "fwd_obstacle_active",
                    s->actuators.fwd_obstacle_active ? 1L : 0L));
    PPS_STEP(attr_d(buf, buflen, &used, "fwd_obstacle_distance_m",
                    s->actuators.fwd_obstacle_distance_m));
    PPS_STEP(attr_l(buf, buflen, &used, "collision_warning",
                    s->actuators.collision_warning ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "blind_left_active",
                    s->actuators.blind_left_active ? 1L : 0L));
    PPS_STEP(attr_l(buf, buflen, &used, "blind_right_active",
                    s->actuators.blind_right_active ? 1L : 0L));

    return (int)used;
}

static int format_set(char *buf, size_t buflen, size_t *used,
                      const char *count_key, const char *item_prefix,
                      const vs_dtc_set_t *set)
{
    char   key[32];
    size_t i;

    PPS_STEP(attr_ul(buf, buflen, used, count_key,
                     (unsigned long)set->count));
    for (i = 0; i < set->count; i++) {
        snprintf(key, sizeof(key), "%s%lu", item_prefix, (unsigned long)i);
        PPS_STEP(attr_str(buf, buflen, used, key, set->codes[i]));
    }
    return 0;
}

int pps_format_dtcs(const vehicle_state_t *s, char *buf, size_t buflen)
{
    size_t used = 0;

    if (s == NULL || buf == NULL || buflen == 0) {
        return -1;
    }
    buf[0] = '\0';

    PPS_STEP(format_set(buf, buflen, &used,
                        "stored_count", "stored_", &s->stored));
    PPS_STEP(format_set(buf, buflen, &used,
                        "pending_count", "pending_", &s->pending));
    PPS_STEP(format_set(buf, buflen, &used,
                        "permanent_count", "permanent_", &s->permanent));

    return (int)used;
}

int pps_format_alerts(const vehicle_state_t *s, char *buf, size_t buflen)
{
    size_t used = 0;

    if (s == NULL || buf == NULL || buflen == 0) {
        return -1;
    }
    buf[0] = '\0';

    /* The tamper state and the airbag state - the two pushes -
     * and nothing else: see the layout header for why nothing
     * else may live here. */
    PPS_STEP(attr_l(buf, buflen, &used, "tamper_raised",
                    s->actuators.tamper_raised ? 1L : 0L));
    PPS_STEP(attr_ul(buf, buflen, &used, "tamper_count",
                     (unsigned long)s->actuators.tamper_count));
    PPS_STEP(attr_d(buf, buflen, &used, "last_shock_mag",
                    s->sensors.shock_mag));
    PPS_STEP(attr_ul(buf, buflen, &used, "last_shock_tick",
                     (unsigned long)s->sensors.shock_tick));
    PPS_STEP(attr_l(buf, buflen, &used, "airbags_status",
                    (long)s->actuators.airbags_status));
    PPS_STEP(attr_l(buf, buflen, &used, "airbag_fault_lamp",
                    s->actuators.airbag_fault_lamp ? 1L : 0L));
    PPS_STEP(attr_ul(buf, buflen, &used, "airbag_deploy_count",
                     (unsigned long)s->actuators.airbag_deploy_count));

    return (int)used;
}

int pps_format_theme(const gauge_ui_state_t *ui, char *buf, size_t buflen)
{
    size_t used = 0;
    const gauge_theme_t *theme;

    if (ui == NULL || buf == NULL || buflen == 0) {
        return -1;
    }
    buf[0] = '\0';

    theme = gauge_theme_by_id((int)ui->active_theme_id);
    if (theme == NULL) {
        return -1;
    }
    PPS_STEP(attr_l(buf, buflen, &used, "theme_id", (long)theme->id));
    PPS_STEP(attr_str(buf, buflen, &used, "theme_name", theme->name));

    return (int)used;
}

/* ------------------------------------------------------------------ */
/* Reading                                                             */
/* ------------------------------------------------------------------ */

/*
 * One line of PPS text, split at "::". Returns 1 when a line
 * was read, 0 at end of text, -1 on a malformed (non-empty,
 * separator-less) line. Blank lines are skipped.
 */
static int pps_next(const char **pp, const char **key, size_t *klen,
                    const char **val, size_t *vlen)
{
    const char *p = *pp;

    for (;;) {
        const char *nl;
        const char *sep;
        size_t llen;
        size_t i;

        if (p == NULL || *p == '\0') {
            *pp = p;
            return 0;
        }
        nl = strchr(p, '\n');
        llen = (nl != NULL) ? (size_t)(nl - p) : strlen(p);
        if (llen == 0) {
            p = nl + 1;
            continue;
        }
        sep = NULL;
        for (i = 0; i + 1 < llen; i++) {
            if (p[i] == ':' && p[i + 1] == ':') {
                sep = p + i;
                break;
            }
        }
        if (sep == NULL) {
            return -1;
        }
        *key = p;
        *klen = (size_t)(sep - p);
        *val = sep + 2;
        *vlen = llen - *klen - 2;
        *pp = (nl != NULL) ? nl + 1 : p + llen;
        return 1;
    }
}

static int key_is(const char *key, size_t klen, const char *name)
{
    size_t n = strlen(name);

    return klen == n && memcmp(key, name, n) == 0;
}

static int val_copy(char *tmp, size_t tsize, const char *val, size_t vlen)
{
    if (vlen >= tsize) {
        return -1;
    }
    memcpy(tmp, val, vlen);
    tmp[vlen] = '\0';
    return 0;
}

static int parse_d(const char *val, size_t vlen, double *out)
{
    char  tmp[64];
    char *end;

    if (val_copy(tmp, sizeof(tmp), val, vlen) != 0) {
        return -1;
    }
    *out = strtod(tmp, &end);
    if (end == tmp || *end != '\0') {
        return -1;
    }
    return 0;
}

static int parse_l(const char *val, size_t vlen, long *out)
{
    char  tmp[32];
    char *end;

    if (val_copy(tmp, sizeof(tmp), val, vlen) != 0) {
        return -1;
    }
    *out = strtol(tmp, &end, 10);
    if (end == tmp || *end != '\0') {
        return -1;
    }
    return 0;
}

static int parse_ul(const char *val, size_t vlen, unsigned long *out)
{
    char  tmp[32];
    char *end;

    if (val_copy(tmp, sizeof(tmp), val, vlen) != 0) {
        return -1;
    }
    *out = strtoul(tmp, &end, 10);
    if (end == tmp || *end != '\0') {
        return -1;
    }
    return 0;
}

/* Match helpers: each returns 1 if the key matched (value
 * parsed and applied), 0 if it is some other key, -1 if the
 * key matched but the value is malformed. */
static int match_d(const char *key, size_t klen, const char *val,
                   size_t vlen, const char *name, double *field)
{
    if (!key_is(key, klen, name)) {
        return 0;
    }
    return parse_d(val, vlen, field) == 0 ? 1 : -1;
}

static int match_l(const char *key, size_t klen, const char *val,
                   size_t vlen, const char *name, long *field)
{
    if (!key_is(key, klen, name)) {
        return 0;
    }
    return parse_l(val, vlen, field) == 0 ? 1 : -1;
}

static int match_ul(const char *key, size_t klen, const char *val,
                    size_t vlen, const char *name, unsigned long *field)
{
    if (!key_is(key, klen, name)) {
        return 0;
    }
    return parse_ul(val, vlen, field) == 0 ? 1 : -1;
}

#define PPS_MATCH(expr) do {                                  \
        int m_ = (expr);                                      \
        if (m_ < 0) { return -1; }                            \
        if (m_ > 0) { matched = 1; }                          \
    } while (0)

int pps_parse_state(const char *text, vehicle_state_t *out)
{
    const char *p = text;
    const char *key;
    const char *val;
    size_t klen;
    size_t vlen;
    int rc;

    if (text == NULL || out == NULL) {
        return -1;
    }
    while ((rc = pps_next(&p, &key, &klen, &val, &vlen)) > 0) {
        int matched = 0;
        long lv;
        unsigned long ulv;

        PPS_MATCH(match_ul(key, klen, val, vlen, "tick", &ulv));
        if (matched) { out->tick = (uint32_t)ulv; continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "rpm", &out->live.rpm));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "speed_kmh",
                          &out->live.speed_kmh));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "coolant_c",
                          &out->live.coolant_c));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "intake_c",
                          &out->live.intake_c));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "throttle_pct",
                          &out->live.throttle_pct));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "load_pct",
                          &out->live.load_pct));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "fuel_level_pct",
                          &out->live.fuel_level_pct));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "fuel_rate_lph",
                          &out->live.fuel_rate_lph));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "fuel_pressure_kpa",
                          &out->live.fuel_pressure_kpa));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "map_kpa",
                          &out->live.map_kpa));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "voltage",
                          &out->live.voltage));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "odometer_km",
                          &out->live.odometer_km));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "moisture_pct", &lv));
        if (matched) { out->sensors.moisture_pct = (int)lv; continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "ambient_light_lux",
                          &out->sensors.ambient_light_lux));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "shock_mag",
                          &out->sensors.shock_mag));
        if (matched) { continue; }
        PPS_MATCH(match_ul(key, klen, val, vlen, "shock_tick", &ulv));
        if (matched) { out->sensors.shock_tick = (uint32_t)ulv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "shock_pending", &lv));
        if (matched) { out->sensors.shock_pending = (lv != 0); continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "owner_distance_ft",
                          &out->sensors.owner_distance_ft));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "owner_key_present", &lv));
        if (matched) { out->sensors.owner_key_present = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "srs_fault", &lv));
        if (matched) { out->sensors.srs_fault = (lv != 0); continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "pitch_deg",
                          &out->sensors.veh_pitch_deg));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "roll_deg",
                          &out->sensors.veh_roll_deg));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "gps_lat_deg",
                          &out->sensors.gps_lat_deg));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "gps_lon_deg",
                          &out->sensors.gps_lon_deg));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "gps_heading_deg",
                          &out->sensors.gps_heading_deg));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "radar_fwd_distance_m",
                          &out->sensors.radar_fwd_distance_m));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "radar_fwd_rel_speed_mps",
                          &out->sensors.radar_fwd_rel_speed_mps));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "radar_blind_left", &lv));
        if (matched) { out->sensors.radar_blind_left = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "radar_blind_right", &lv));
        if (matched) { out->sensors.radar_blind_right = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "wipers", &lv));
        if (matched) { out->actuators.wipers = (vs_wipers_t)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "dash_dim_pct", &lv));
        if (matched) { out->actuators.dash_dim_pct = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "headlights_on", &lv));
        if (matched) { out->actuators.headlights_on = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "doors_locked", &lv));
        if (matched) { out->actuators.doors_locked = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "windows_pct", &lv));
        if (matched) { out->actuators.windows_pct = (int)lv; continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "climate_setpoint_c",
                          &out->actuators.climate_setpoint_c));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "engine_running", &lv));
        if (matched) { out->actuators.engine_running = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "locator_active", &lv));
        if (matched) { out->actuators.locator_active = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "locator_seconds_left", &lv));
        if (matched) { out->actuators.locator_seconds_left = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "hazards_active", &lv));
        if (matched) { out->actuators.hazards_active = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "hvac_mode", &lv));
        if (matched) { out->actuators.hvac_mode = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "hvac_fan_pct", &lv));
        if (matched) { out->actuators.hvac_fan_pct = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "airbags_status", &lv));
        if (matched) { out->actuators.airbags_status = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "airbag_fault_lamp", &lv));
        if (matched) { out->actuators.airbag_fault_lamp = (lv != 0); continue; }
        PPS_MATCH(match_ul(key, klen, val, vlen, "airbag_deploy_count", &ulv));
        if (matched) { out->actuators.airbag_deploy_count = (unsigned)ulv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "fender_lights_on", &lv));
        if (matched) { out->actuators.fender_lights_on = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "fender_override", &lv));
        if (matched) { out->actuators.fender_override = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "rear_tint_pct", &lv));
        if (matched) { out->actuators.rear_tint_pct = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "rear_tint_auto", &lv));
        if (matched) { out->actuators.rear_tint_auto = (lv != 0); continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "servo_fl_pct",
                          &out->actuators.servo_fl_pct));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "servo_fr_pct",
                          &out->actuators.servo_fr_pct));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "servo_rl_pct",
                          &out->actuators.servo_rl_pct));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "servo_rr_pct",
                          &out->actuators.servo_rr_pct));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "at_level", &lv));
        if (matched) { out->actuators.at_level = (lv != 0); continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "fuel_economy_mpg",
                          &out->actuators.fuel_economy_mpg));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "trip_distance_km",
                          &out->actuators.trip_distance_km));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "trip_fuel_used_l",
                          &out->actuators.trip_fuel_used_l));
        if (matched) { continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "trip_economy_mpg",
                          &out->actuators.trip_economy_mpg));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "hazard_ahead_active", &lv));
        if (matched) { out->actuators.hazard_ahead_active = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "hazard_ahead_kind", &lv));
        if (matched) { out->actuators.hazard_ahead_kind = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "hazard_ahead_severity", &lv));
        if (matched) { out->actuators.hazard_ahead_severity = (int)lv; continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "hazard_ahead_distance_m",
                          &out->actuators.hazard_ahead_distance_m));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "fwd_obstacle_active", &lv));
        if (matched) { out->actuators.fwd_obstacle_active = (lv != 0); continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "fwd_obstacle_distance_m",
                          &out->actuators.fwd_obstacle_distance_m));
        if (matched) { continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "collision_warning", &lv));
        if (matched) { out->actuators.collision_warning = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "blind_left_active", &lv));
        if (matched) { out->actuators.blind_left_active = (lv != 0); continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "blind_right_active", &lv));
        if (matched) { out->actuators.blind_right_active = (lv != 0); continue; }
        /* Unknown attribute: ignored, by design (see header). */
    }
    return rc == 0 ? 0 : -1;
}

/* One DTC set's lines: "<prefix><digits>" carries a code; the
 * "<prefix>count" line is informational (the parser derives the
 * set from the code lines themselves). Returns 1 if the key
 * belonged to this set, 0 if not, -1 on malformed input. */
static int dtc_line(const char *key, size_t klen, const char *val,
                    size_t vlen, const char *prefix, vs_dtc_set_t *set)
{
    size_t plen = strlen(prefix);
    size_t i;
    char   code[16];

    if (klen <= plen || memcmp(key, prefix, plen) != 0) {
        return 0;
    }
    if (key_is(key, klen, "stored_count") ||
        key_is(key, klen, "pending_count") ||
        key_is(key, klen, "permanent_count")) {
        return 1;
    }
    for (i = plen; i < klen; i++) {
        if (key[i] < '0' || key[i] > '9') {
            return 0;   /* not an indexed code line for this set */
        }
    }
    if (val_copy(code, sizeof(code), val, vlen) != 0) {
        return -1;
    }
    return vs_dtc_set_add(set, code) >= 0 ? 1 : -1;
}

int pps_parse_dtcs(const char *text, vehicle_state_t *out)
{
    const char *p = text;
    const char *key;
    const char *val;
    size_t klen;
    size_t vlen;
    int rc;

    if (text == NULL || out == NULL) {
        return -1;
    }
    /* The dtcs object owns the three sets: rebuild them. */
    out->stored.count = 0;
    out->pending.count = 0;
    out->permanent.count = 0;

    while ((rc = pps_next(&p, &key, &klen, &val, &vlen)) > 0) {
        int m;

        m = dtc_line(key, klen, val, vlen, "stored_", &out->stored);
        if (m < 0) { return -1; }
        if (m > 0) { continue; }
        m = dtc_line(key, klen, val, vlen, "pending_", &out->pending);
        if (m < 0) { return -1; }
        if (m > 0) { continue; }
        m = dtc_line(key, klen, val, vlen, "permanent_", &out->permanent);
        if (m < 0) { return -1; }
        if (m > 0) { continue; }
        /* Unknown attribute: ignored. */
    }
    return rc == 0 ? 0 : -1;
}

int pps_parse_alerts(const char *text, vehicle_state_t *out)
{
    const char *p = text;
    const char *key;
    const char *val;
    size_t klen;
    size_t vlen;
    int rc;

    if (text == NULL || out == NULL) {
        return -1;
    }
    while ((rc = pps_next(&p, &key, &klen, &val, &vlen)) > 0) {
        int matched = 0;
        long lv;
        unsigned long ulv;

        PPS_MATCH(match_l(key, klen, val, vlen, "tamper_raised", &lv));
        if (matched) { out->actuators.tamper_raised = (lv != 0); continue; }
        PPS_MATCH(match_ul(key, klen, val, vlen, "tamper_count", &ulv));
        if (matched) { out->actuators.tamper_count = (unsigned)ulv; continue; }
        PPS_MATCH(match_d(key, klen, val, vlen, "last_shock_mag",
                          &out->sensors.shock_mag));
        if (matched) { continue; }
        PPS_MATCH(match_ul(key, klen, val, vlen, "last_shock_tick", &ulv));
        if (matched) { out->sensors.shock_tick = (uint32_t)ulv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "airbags_status", &lv));
        if (matched) { out->actuators.airbags_status = (int)lv; continue; }
        PPS_MATCH(match_l(key, klen, val, vlen, "airbag_fault_lamp", &lv));
        if (matched) { out->actuators.airbag_fault_lamp = (lv != 0); continue; }
        PPS_MATCH(match_ul(key, klen, val, vlen, "airbag_deploy_count", &ulv));
        if (matched) { out->actuators.airbag_deploy_count = (unsigned)ulv; continue; }
        /* Unknown attribute: ignored. */
    }
    return rc == 0 ? 0 : -1;
}

int pps_parse_theme(const char *text, gauge_ui_state_t *out)
{
    const char *p = text;
    const char *key;
    const char *val;
    size_t klen;
    size_t vlen;
    int rc;
    long id = -1;
    int have_id = 0;

    if (text == NULL || out == NULL) {
        return -1;
    }
    while ((rc = pps_next(&p, &key, &klen, &val, &vlen)) > 0) {
        long lv;

        if (key_is(key, klen, "theme_id")) {
            if (parse_l(val, vlen, &lv) != 0) {
                return -1;
            }
            id = lv;
            have_id = 1;
        }
        /* theme_name is for humans; the id is authoritative. */
    }
    if (rc != 0) {
        return -1;
    }
    if (!have_id) {
        return -1;
    }
    /* Validate before applying: a corrupt theme object never
     * half-switches the face. */
    if (gauge_ui_state_set(out, (int)id) != 0) {
        return -1;
    }
    return 0;
}
