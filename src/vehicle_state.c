/*
 * vehicle_state.c - implementation of the shared vehicle-state
 * model. See vehicle_state.h for the doctrine and the rules; this
 * file just keeps them.
 */
#include "vehicle_state.h"

#include "dtc_defs.h"

#include <math.h>
#include <string.h>

/* Display-unit conversions for the fuel readouts. The model
 * is metric (km, litres); mpg is the one readout computed in
 * the dash's units, here, once - see the Fuel rule in the
 * header. */
#define VS_KM_PER_MILE   1.609344
#define VS_L_PER_US_GAL  3.785411784

static double clampd(double v, double lo, double hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

/* ------------------------------------------------------------------ */
/* DTC sets                                                            */
/* ------------------------------------------------------------------ */

int vs_dtc_set_add(vs_dtc_set_t *set, const char *code)
{
    char norm[6];
    size_t i;

    if (set == NULL || dtc_normalize(code, norm) != 0) {
        return -1;
    }
    for (i = 0; i < set->count; i++) {
        if (strcmp(set->codes[i], norm) == 0) {
            return 1;
        }
    }
    if (set->count >= VS_DTC_SET_MAX) {
        return -2;
    }
    memcpy(set->codes[set->count], norm, sizeof(norm));
    set->count++;
    return 0;
}

int vs_dtc_set_remove(vs_dtc_set_t *set, const char *code)
{
    char norm[6];
    size_t i;

    if (set == NULL || dtc_normalize(code, norm) != 0) {
        return -1;
    }
    for (i = 0; i < set->count; i++) {
        if (strcmp(set->codes[i], norm) == 0) {
            /* Close the gap with the last entry; set order is
             * insertion order only until something is removed,
             * and nothing in the design depends on set order. */
            set->count--;
            if (i != set->count) {
                memcpy(set->codes[i], set->codes[set->count],
                       sizeof(set->codes[i]));
            }
            return 0;
        }
    }
    return 1;
}

int vs_dtc_set_contains(const vs_dtc_set_t *set, const char *code)
{
    char norm[6];
    size_t i;

    if (set == NULL || dtc_normalize(code, norm) != 0) {
        return 0;
    }
    for (i = 0; i < set->count; i++) {
        if (strcmp(set->codes[i], norm) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Pending-fault promotion bookkeeping                                 */
/* ------------------------------------------------------------------ */

static vs_pending_track_t *track_find(vehicle_state_t *s, const char *norm)
{
    size_t i;

    for (i = 0; i < s->pending_track_count; i++) {
        if (strcmp(s->pending_track[i].code, norm) == 0) {
            return &s->pending_track[i];
        }
    }
    return NULL;
}

static void track_drop(vehicle_state_t *s, const char *norm)
{
    size_t i;

    for (i = 0; i < s->pending_track_count; i++) {
        if (strcmp(s->pending_track[i].code, norm) == 0) {
            s->pending_track_count--;
            if (i != s->pending_track_count) {
                s->pending_track[i] = s->pending_track[s->pending_track_count];
            }
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

void vs_init(vehicle_state_t *s)
{
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));

    /* Parked, engine off, tank three-quarters, a cool morning. */
    s->live.voltage = 12.6;
    s->live.coolant_c = 18.0;
    s->live.intake_c = 18.0;
    s->live.fuel_level_pct = 68.0;
    s->live.fuel_pressure_kpa = 350.0;
    s->live.map_kpa = 101.0;          /* atmosphere, engine off */

    s->sensors.ambient_light_lux = 750.0;
    s->sensors.owner_distance_ft = 300.0;
    s->sensors.radar_fwd_distance_m = VS_RADAR_NO_TARGET_M;

    s->actuators.climate_setpoint_c = 21.0;
    s->actuators.doors_locked = 1;
    s->actuators.locator_armed = 1;
    s->actuators.rear_tint_auto = 1;
    s->actuators.servo_fl_pct = VS_SERVO_NEUTRAL_PCT;
    s->actuators.servo_fr_pct = VS_SERVO_NEUTRAL_PCT;
    s->actuators.servo_rl_pct = VS_SERVO_NEUTRAL_PCT;
    s->actuators.servo_rr_pct = VS_SERVO_NEUTRAL_PCT;
    s->actuators.at_level = 1;   /* parked flat, servos neutral */
    s->actuators.fwd_obstacle_distance_m = VS_RADAR_NO_TARGET_M;
}

int vs_fault_raise(vehicle_state_t *s, const char *code)
{
    char norm[6];
    vs_pending_track_t *t;
    int rc;

    if (s == NULL || dtc_normalize(code, norm) != 0) {
        return -1;
    }
    if (vs_dtc_set_contains(&s->stored, norm)) {
        return 1;
    }

    t = track_find(s, norm);
    if (t == NULL) {
        if (s->pending_track_count >= VS_DTC_SET_MAX) {
            return -2;
        }
        rc = vs_dtc_set_add(&s->pending, norm);
        if (rc < 0) {
            return rc;
        }
        t = &s->pending_track[s->pending_track_count];
        s->pending_track_count++;
        memcpy(t->code, norm, sizeof(t->code));
        t->streak = 0;
        t->raised_this_tick = 0;
    }

    t->raised_this_tick = 1;
    t->streak++;

    if (t->streak >= VS_PROMOTE_STREAK) {
        vs_dtc_set_remove(&s->pending, norm);
        rc = vs_dtc_set_add(&s->stored, norm);
        track_drop(s, norm);
        if (rc < 0) {
            return rc;
        }
        return 2;
    }
    return 0;
}

int vs_fault_clear(vehicle_state_t *s, const char *code)
{
    char norm[6];
    int removed = 0;

    if (s == NULL || dtc_normalize(code, norm) != 0) {
        return -1;
    }
    if (vs_dtc_set_remove(&s->pending, norm) == 0) {
        removed = 1;
    }
    track_drop(s, norm);
    if (vs_dtc_set_remove(&s->stored, norm) == 0) {
        removed = 1;
    }
    /* Permanent codes are deliberately not touched here. */
    return removed ? 0 : 1;
}

void vs_tick_end(vehicle_state_t *s)
{
    size_t i = 0;

    if (s == NULL) {
        return;
    }
    while (i < s->pending_track_count) {
        vs_pending_track_t *t = &s->pending_track[i];
        if (!t->raised_this_tick) {
            /* Not seen this tick: the fault did not repeat, so
             * the pending entry never matures. Drop it from both
             * the set and the bookkeeping. */
            char code[6];
            memcpy(code, t->code, sizeof(code));
            vs_dtc_set_remove(&s->pending, code);
            track_drop(s, code);
            /* track_drop swapped the last entry into slot i;
             * examine it again rather than advancing. */
        } else {
            t->raised_this_tick = 0;
            i++;
        }
    }
    s->tick++;
}

/* ------------------------------------------------------------------ */
/* Events outbox                                                       */
/* ------------------------------------------------------------------ */

/* The only writer of the outbox in the whole design. */
static void event_push(vehicle_state_t *s, vs_event_type_t type, double mag)
{
    size_t tail;

    if (s->events.count >= VS_EVENT_QUEUE_MAX) {
        /* Full: the newest event is dropped. The tamper count in
         * the actuator state still records that it happened. */
        return;
    }
    tail = (s->events.head + s->events.count) % VS_EVENT_QUEUE_MAX;
    s->events.items[tail].type = type;
    s->events.items[tail].tick = s->tick;
    s->events.items[tail].shock_mag = mag;
    s->events.count++;
}

int vs_event_poll(vehicle_state_t *s, vs_event_t *out)
{
    if (s == NULL || out == NULL || s->events.count == 0) {
        return -1;
    }
    *out = s->events.items[s->events.head];
    s->events.head = (s->events.head + 1) % VS_EVENT_QUEUE_MAX;
    s->events.count--;
    return 0;
}

size_t vs_event_count(const vehicle_state_t *s)
{
    if (s == NULL) {
        return 0;
    }
    return s->events.count;
}

const char *vs_event_type_name(vs_event_type_t type)
{
    switch (type) {
    case VS_EVENT_TAMPER:
        return "TAMPER";
    case VS_EVENT_AIRBAG_DEPLOYED:
        return "AIRBAG_DEPLOYED";
    default:
        return "UNKNOWN";
    }
}

/* ------------------------------------------------------------------ */
/* GPS hazard table                                                    */
/* ------------------------------------------------------------------ */

#define VS_EARTH_RADIUS_M 6371000.0
#define VS_PI             3.14159265358979323846

static double deg2rad(double deg)
{
    return deg * (VS_PI / 180.0);
}

double vs_distance_m(double lat1_deg, double lon1_deg,
                     double lat2_deg, double lon2_deg)
{
    double dlat = deg2rad(lat2_deg - lat1_deg);
    double dlon = deg2rad(lon2_deg - lon1_deg);
    double sdlat = sin(dlat / 2.0);
    double sdlon = sin(dlon / 2.0);
    double a = sdlat * sdlat +
               cos(deg2rad(lat1_deg)) * cos(deg2rad(lat2_deg)) *
                   sdlon * sdlon;

    /* Haversine: stable at road distances, where the plain
     * arc-cos form loses the metres in double rounding. */
    return VS_EARTH_RADIUS_M * 2.0 * atan2(sqrt(a), sqrt(1.0 - a));
}

int vs_hazard_add(vehicle_state_t *s, vs_hazard_kind_t kind,
                  int severity, double lat_deg, double lon_deg,
                  double radius_m)
{
    vs_hazard_t *hz;

    if (s == NULL || severity < 1 || severity > 3 || radius_m < 0.0) {
        return -1;
    }
    if (s->hazard_count >= VS_HAZARD_TABLE_MAX) {
        return -2;
    }
    hz = &s->hazards[s->hazard_count];
    hz->kind = (int)kind;
    hz->severity = severity;
    hz->lat_deg = lat_deg;
    hz->lon_deg = lon_deg;
    hz->radius_m = radius_m;
    s->hazard_count++;
    return 0;
}

const char *vs_hazard_kind_name(vs_hazard_kind_t kind)
{
    switch (kind) {
    case VS_HAZARD_POTHOLE:   return "POTHOLE";
    case VS_HAZARD_BAD_TAR:   return "BAD_TAR";
    case VS_HAZARD_DANGEROUS: return "DANGEROUS";
    case VS_HAZARD_ROADWORK:  return "ROADWORK";
    default:                  return "UNKNOWN";
    }
}

/* ------------------------------------------------------------------ */
/* Automations                                                         */
/* ------------------------------------------------------------------ */

void vs_automations_run(vehicle_state_t *s)
{
    int m;
    double lux;
    int inside;

    if (s == NULL) {
        return;
    }

    /* Auto wipers: level scales with moisture. */
    m = s->sensors.moisture_pct;
    if (m >= VS_WIPER_MOISTURE_HIGH) {
        s->actuators.wipers = VS_WIPERS_HIGH;
    } else if (m >= VS_WIPER_MOISTURE_LOW) {
        s->actuators.wipers = VS_WIPERS_LOW;
    } else if (m >= VS_WIPER_MOISTURE_ON) {
        s->actuators.wipers = VS_WIPERS_INTERMITTENT;
    } else {
        s->actuators.wipers = VS_WIPERS_OFF;
    }

    /* Auto dim: a direct function of ambient light. */
    lux = s->sensors.ambient_light_lux;
    if (lux >= VS_DIM_LUX_FULL) {
        s->actuators.dash_dim_pct = 0;
    } else if (lux <= VS_DIM_LUX_DARK) {
        s->actuators.dash_dim_pct = 100;
    } else {
        s->actuators.dash_dim_pct =
            (int)((VS_DIM_LUX_FULL - lux) * 100.0 /
                  (VS_DIM_LUX_FULL - VS_DIM_LUX_DARK));
    }

    /* Auto headlights: the same LDR, with hysteresis. On at or
     * below the on-threshold, off at or above the off-threshold;
     * between the two, neither branch fires and the flag holds
     * its previous value - the flag itself is the memory, so
     * passing lights cannot flicker the headlights. */
    if (lux <= VS_HEADLIGHT_LUX_ON) {
        s->actuators.headlights_on = 1;
    } else if (lux >= VS_HEADLIGHT_LUX_OFF) {
        s->actuators.headlights_on = 0;
    }

    /* Shock handling: consume the pending shock exactly once.
     * Crash grade is a deployment, not a tamper: the bags fire
     * (latched), and the deployment event - the design's second
     * legal push - goes out. Break-in grade raises the tamper
     * alert and its event. Below both, the bump is forgotten. */
    if (s->sensors.shock_pending) {
        double mag = s->sensors.shock_mag;
        s->sensors.shock_pending = 0;
        if (mag >= VS_SHOCK_DEPLOY_MIN) {
            if (s->actuators.airbags_status != VS_AIRBAGS_DEPLOYED) {
                s->actuators.airbags_status = VS_AIRBAGS_DEPLOYED;
                s->actuators.airbag_deploy_count++;
                event_push(s, VS_EVENT_AIRBAG_DEPLOYED, mag);
            }
        } else if (mag >= VS_SHOCK_ALERT_MIN) {
            s->actuators.tamper_raised = 1;
            s->actuators.tamper_count++;
            event_push(s, VS_EVENT_TAMPER, mag);
        }
    }

    /* Airbag status below crash grade follows the SRS module's
     * own fault input; DEPLOYED latches over all of it. The
     * lamp lights for anything that is not OK. */
    if (s->actuators.airbags_status != VS_AIRBAGS_DEPLOYED) {
        s->actuators.airbags_status =
            s->sensors.srs_fault ? VS_AIRBAGS_FAULT : VS_AIRBAGS_OK;
    }
    s->actuators.airbag_fault_lamp =
        (s->actuators.airbags_status != VS_AIRBAGS_OK);

    /* Parking-lot locator: edge-triggered on entering the radius
     * with the authorized key, runs its seconds, stops. Staying
     * inside does not retrigger; leaving re-arms. */
    inside = s->sensors.owner_key_present &&
             s->sensors.owner_distance_ft <= VS_LOCATOR_RADIUS_FT;
    if (!inside) {
        s->actuators.locator_armed = 1;
    }
    if (inside && s->actuators.locator_armed &&
        !s->actuators.locator_active) {
        s->actuators.locator_active = 1;
        s->actuators.locator_seconds_left = VS_LOCATOR_BLINK_SECONDS;
        s->actuators.locator_armed = 0;
    }
    if (s->actuators.locator_active) {
        if (s->actuators.locator_seconds_left > 0) {
            s->actuators.locator_seconds_left--;
        }
        if (s->actuators.locator_seconds_left == 0) {
            s->actuators.locator_active = 0;
        }
    }

    /* Fender well lights: the roadside coupling - hazards on
     * in the dark lights the tire-service lamps with them -
     * unless a manual hold stands (FORCE_ON / FORCE_OFF). */
    if (s->actuators.fender_override == VS_FENDER_FORCE_ON) {
        s->actuators.fender_lights_on = 1;
    } else if (s->actuators.fender_override == VS_FENDER_FORCE_OFF) {
        s->actuators.fender_lights_on = 0;
    } else {
        s->actuators.fender_lights_on =
            (s->actuators.hazards_active &&
             lux <= VS_HEADLIGHT_LUX_ON) ? 1 : 0;
    }

    /* Servo leveling: the positions are state. Inside the
     * deadband they hold (at_level) - the stance that leveled
     * the vehicle is kept. Outside it, every corner walks by
     * the proportional step: pitch moves the axles against
     * each other, roll moves the sides, each clamped to the
     * step cap and to the travel ends. */
    {
        double pitch = s->sensors.veh_pitch_deg;
        double roll = s->sensors.veh_roll_deg;

        if (fabs(pitch) <= VS_LEVEL_DEADBAND_DEG &&
            fabs(roll) <= VS_LEVEL_DEADBAND_DEG) {
            s->actuators.at_level = 1;
        } else {
            double pstep = clampd(pitch * VS_LEVEL_STEP_GAIN,
                                  -VS_LEVEL_STEP_MAX_PCT,
                                  VS_LEVEL_STEP_MAX_PCT);
            double rstep = clampd(roll * VS_LEVEL_STEP_GAIN,
                                  -VS_LEVEL_STEP_MAX_PCT,
                                  VS_LEVEL_STEP_MAX_PCT);

            s->actuators.at_level = 0;
            s->actuators.servo_fl_pct = clampd(
                s->actuators.servo_fl_pct - pstep - rstep, 0.0, 100.0);
            s->actuators.servo_fr_pct = clampd(
                s->actuators.servo_fr_pct - pstep + rstep, 0.0, 100.0);
            s->actuators.servo_rl_pct = clampd(
                s->actuators.servo_rl_pct + pstep - rstep, 0.0, 100.0);
            s->actuators.servo_rr_pct = clampd(
                s->actuators.servo_rr_pct + pstep + rstep, 0.0, 100.0);
        }
    }

    /* Fuel economy. The run happens once per tick, so the trip
     * totals integrate here, a second at a time - the same way
     * the locator countdown keeps time in this function. */
    if (s->live.speed_kmh > 0.0 && s->live.fuel_rate_lph > 0.0) {
        s->actuators.fuel_economy_mpg =
            (s->live.speed_kmh / VS_KM_PER_MILE) /
            (s->live.fuel_rate_lph / VS_L_PER_US_GAL);
    } else {
        /* Parked (burning fuel, going nowhere: honestly 0), or
         * no flow measured (nothing to claim). */
        s->actuators.fuel_economy_mpg = 0.0;
    }
    s->actuators.trip_distance_km += s->live.speed_kmh / 3600.0;
    s->actuators.trip_fuel_used_l += s->live.fuel_rate_lph / 3600.0;
    if (s->actuators.trip_fuel_used_l > 0.0) {
        s->actuators.trip_economy_mpg =
            (s->actuators.trip_distance_km / VS_KM_PER_MILE) /
            (s->actuators.trip_fuel_used_l / VS_L_PER_US_GAL);
    } else {
        s->actuators.trip_economy_mpg = 0.0;
    }

    /* Rear tint: a direct function of the LDR in the bright
     * band - but only while AUTO holds it. A manual level is
     * left exactly where the owner put it. */
    if (s->actuators.rear_tint_auto) {
        if (lux <= VS_TINT_LUX_START) {
            s->actuators.rear_tint_pct = 0;
        } else if (lux >= VS_TINT_LUX_FULL) {
            s->actuators.rear_tint_pct = 100;
        } else {
            s->actuators.rear_tint_pct =
                (int)((lux - VS_TINT_LUX_START) * 100.0 /
                      (VS_TINT_LUX_FULL - VS_TINT_LUX_START));
        }
    }

    /* GPS hazard layer: the nearest reported hazard inside its
     * warning zone becomes the readout; the rest stay data. */
    {
        size_t i;
        int found = 0;
        double best = 0.0;
        const vs_hazard_t *nearest = NULL;

        for (i = 0; i < s->hazard_count; i++) {
            const vs_hazard_t *hz = &s->hazards[i];
            double d = vs_distance_m(s->sensors.gps_lat_deg,
                                     s->sensors.gps_lon_deg,
                                     hz->lat_deg, hz->lon_deg);
            if (d <= VS_HAZARD_WARN_M + hz->radius_m &&
                (!found || d < best)) {
                found = 1;
                best = d;
                nearest = hz;
            }
        }
        if (found && nearest != NULL) {
            s->actuators.hazard_ahead_active = 1;
            s->actuators.hazard_ahead_kind = nearest->kind;
            s->actuators.hazard_ahead_severity = nearest->severity;
            s->actuators.hazard_ahead_distance_m = best;
        } else {
            s->actuators.hazard_ahead_active = 0;
            s->actuators.hazard_ahead_kind = 0;
            s->actuators.hazard_ahead_severity = 0;
            s->actuators.hazard_ahead_distance_m = 0.0;
        }
    }

    /* Radar: the forward readout, the closing warning, and the
     * blind spots carried as-is. All pulled, never pushed. */
    {
        double dist = s->sensors.radar_fwd_distance_m;
        double rel = s->sensors.radar_fwd_rel_speed_mps;

        if (dist >= 0.0 && dist <= VS_RADAR_RANGE_M) {
            s->actuators.fwd_obstacle_active = 1;
            s->actuators.fwd_obstacle_distance_m = dist;
        } else {
            s->actuators.fwd_obstacle_active = 0;
            s->actuators.fwd_obstacle_distance_m = VS_RADAR_NO_TARGET_M;
        }
        s->actuators.collision_warning =
            (dist >= 0.0 && rel > 0.0 &&
             (dist < VS_RADAR_MIN_GAP_M ||
              dist / rel < VS_RADAR_TTC_WARN_S)) ? 1 : 0;
        s->actuators.blind_left_active =
            (s->sensors.radar_blind_left != 0);
        s->actuators.blind_right_active =
            (s->sensors.radar_blind_right != 0);
    }
}

void vs_tamper_ack(vehicle_state_t *s)
{
    if (s == NULL) {
        return;
    }
    s->actuators.tamper_raised = 0;
}

/* ------------------------------------------------------------------ */
/* Manual controls - see vehicle_state.h for the semantics.            */
/* ------------------------------------------------------------------ */

void vs_locator_ping(vehicle_state_t *s)
{
    if (s == NULL) {
        return;
    }
    /* The same blink the automation fires; the countdown in
     * vs_automations_run() ends it, or vs_locator_off() does. */
    s->actuators.locator_active = 1;
    s->actuators.locator_seconds_left = VS_LOCATOR_BLINK_SECONDS;
}

void vs_locator_off(vehicle_state_t *s)
{
    if (s == NULL) {
        return;
    }
    /* Stop now. locator_armed is NOT touched: a proximity-fired
     * blink already consumed its edge (armed == 0), so the
     * automation cannot re-fire while the owner stays inside
     * the radius - and leaving re-arms, as after a natural end. */
    s->actuators.locator_active = 0;
    s->actuators.locator_seconds_left = 0;
}

void vs_hazards_set(vehicle_state_t *s, int on)
{
    if (s == NULL) {
        return;
    }
    if (!on && s->actuators.hazards_active) {
        /* The episode is over: any manual fender-light hold
         * releases back to FOLLOW for the next one. (The lamps
         * themselves follow on the next automations run - with
         * the hazards off, the coupling lets them go.) */
        s->actuators.fender_override = VS_FENDER_FOLLOW;
    }
    s->actuators.hazards_active = (on != 0);
}

void vs_fender_lights_set(vehicle_state_t *s, int on)
{
    if (s == NULL) {
        return;
    }
    /* Immediate, and held: the override records that a manual
     * command governs the lamps until the episode ends. */
    s->actuators.fender_lights_on = (on != 0);
    s->actuators.fender_override =
        on ? VS_FENDER_FORCE_ON : VS_FENDER_FORCE_OFF;
}

int vs_rear_tint_set(vehicle_state_t *s, int pct)
{
    if (s == NULL || pct < 0 || pct > 100) {
        return -1;   /* rejected, never clamped; level unchanged */
    }
    s->actuators.rear_tint_pct = pct;
    s->actuators.rear_tint_auto = 0;
    return 0;
}

void vs_rear_tint_set_auto(vehicle_state_t *s)
{
    if (s == NULL) {
        return;
    }
    s->actuators.rear_tint_auto = 1;
}

void vs_trip_reset(vehicle_state_t *s)
{
    if (s == NULL) {
        return;
    }
    s->actuators.trip_distance_km = 0.0;
    s->actuators.trip_fuel_used_l = 0.0;
    s->actuators.trip_economy_mpg = 0.0;
}

void vs_hvac_set_mode(vehicle_state_t *s, vs_hvac_mode_t mode)
{
    if (s == NULL) {
        return;
    }
    /* The mode, and only the mode: setpoint and fan level are
     * separate state and are not rewritten here. */
    s->actuators.hvac_mode = (int)mode;
}

int vs_hvac_set_fan(vehicle_state_t *s, int pct)
{
    if (s == NULL || pct < 0 || pct > 100) {
        return -1;   /* rejected, never clamped; level unchanged */
    }
    s->actuators.hvac_fan_pct = pct;
    return 0;
}
