/*
 * bus_contract.c - conversion between vehicle_state_t and the
 * fixed-width wire snapshot, bus_state_snapshot_t.
 *
 * The state model is the truth; the snapshot is its shape on
 * the wire. These two functions are the only bridge, so the
 * resource manager and its clients can never drift apart on
 * what a snapshot means.
 */
#include "bus_contract.h"

#include <stddef.h>
#include <string.h>

static void codes_out(const vs_dtc_set_t *set,
                      char (*codes)[6], uint32_t *count)
{
    size_t i;

    *count = (uint32_t)set->count;
    for (i = 0; i < set->count && i < VS_DTC_SET_MAX; i++) {
        memcpy(codes[i], set->codes[i], 6);
    }
}

static void codes_in(vs_dtc_set_t *set, const char (*codes)[6],
                     uint32_t count)
{
    uint32_t i;

    set->count = 0;
    for (i = 0; i < count && i < VS_DTC_SET_MAX; i++) {
        /* The codes crossed the wire canonical; add them raw so
         * a snapshot restore never re-validates its own truth. */
        memcpy(set->codes[set->count], codes[i], 6);
        set->count++;
    }
}

void bus_snapshot_from_state(const vehicle_state_t *s,
                             bus_state_snapshot_t *out)
{
    size_t i;
    size_t n;

    if (s == NULL || out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    out->live_rpm               = s->live.rpm;
    out->live_speed_kmh         = s->live.speed_kmh;
    out->live_coolant_c         = s->live.coolant_c;
    out->live_intake_c          = s->live.intake_c;
    out->live_throttle_pct      = s->live.throttle_pct;
    out->live_load_pct          = s->live.load_pct;
    out->live_fuel_level_pct    = s->live.fuel_level_pct;
    out->live_fuel_pressure_kpa = s->live.fuel_pressure_kpa;
    out->live_map_kpa           = s->live.map_kpa;
    out->live_voltage           = s->live.voltage;
    out->live_odometer_km       = s->live.odometer_km;

    out->sens_ambient_light_lux  = s->sensors.ambient_light_lux;
    out->sens_shock_mag          = s->sensors.shock_mag;
    out->sens_owner_distance_ft  = s->sensors.owner_distance_ft;
    out->sens_moisture_pct       = (int32_t)s->sensors.moisture_pct;
    out->sens_shock_tick         = s->sensors.shock_tick;
    out->sens_shock_pending      = (uint8_t)(s->sensors.shock_pending != 0);
    out->sens_owner_key_present  =
        (uint8_t)(s->sensors.owner_key_present != 0);
    out->sens_srs_fault          = (uint8_t)(s->sensors.srs_fault != 0);
    out->sens_pitch_deg          = s->sensors.veh_pitch_deg;
    out->sens_roll_deg           = s->sensors.veh_roll_deg;
    out->sens_gps_lat_deg        = s->sensors.gps_lat_deg;
    out->sens_gps_lon_deg        = s->sensors.gps_lon_deg;
    out->sens_gps_heading_deg    = s->sensors.gps_heading_deg;
    out->sens_radar_fwd_distance_m = s->sensors.radar_fwd_distance_m;
    out->sens_radar_fwd_rel_speed_mps = s->sensors.radar_fwd_rel_speed_mps;
    out->sens_radar_blind_left   =
        (uint8_t)(s->sensors.radar_blind_left != 0);
    out->sens_radar_blind_right  =
        (uint8_t)(s->sensors.radar_blind_right != 0);

    out->live_fuel_rate_lph = s->live.fuel_rate_lph;

    out->climate_setpoint_c = s->actuators.climate_setpoint_c;

    codes_out(&s->stored, out->stored_codes, &out->stored_count);
    codes_out(&s->pending, out->pending_codes, &out->pending_count);
    codes_out(&s->permanent, out->permanent_codes, &out->permanent_count);

    out->act_dash_dim_pct         = (int32_t)s->actuators.dash_dim_pct;
    out->act_tamper_count         = (uint32_t)s->actuators.tamper_count;
    out->act_locator_seconds_left =
        (int32_t)s->actuators.locator_seconds_left;
    out->act_windows_pct          = (int32_t)s->actuators.windows_pct;
    out->act_hvac_fan_pct         = (int32_t)s->actuators.hvac_fan_pct;
    out->act_wipers               = (uint8_t)s->actuators.wipers;
    out->act_tamper_raised        =
        (uint8_t)(s->actuators.tamper_raised != 0);
    out->act_locator_active       =
        (uint8_t)(s->actuators.locator_active != 0);
    out->act_hazards_active       =
        (uint8_t)(s->actuators.hazards_active != 0);
    out->act_headlights_on        =
        (uint8_t)(s->actuators.headlights_on != 0);
    out->act_hvac_mode            = (uint8_t)s->actuators.hvac_mode;
    out->act_doors_locked         =
        (uint8_t)(s->actuators.doors_locked != 0);
    out->act_engine_running       =
        (uint8_t)(s->actuators.engine_running != 0);
    out->act_airbags_status       = (uint8_t)s->actuators.airbags_status;
    out->act_airbag_fault_lamp    =
        (uint8_t)(s->actuators.airbag_fault_lamp != 0);
    out->act_airbag_deploy_count  =
        (uint32_t)s->actuators.airbag_deploy_count;
    out->act_fender_lights_on     =
        (uint8_t)(s->actuators.fender_lights_on != 0);
    out->act_fender_override      = (uint8_t)s->actuators.fender_override;
    out->act_rear_tint_pct        = (int32_t)s->actuators.rear_tint_pct;
    out->act_rear_tint_auto       =
        (uint8_t)(s->actuators.rear_tint_auto != 0);
    out->act_servo_fl_pct         = s->actuators.servo_fl_pct;
    out->act_servo_fr_pct         = s->actuators.servo_fr_pct;
    out->act_servo_rl_pct         = s->actuators.servo_rl_pct;
    out->act_servo_rr_pct         = s->actuators.servo_rr_pct;
    out->act_at_level             = (uint8_t)(s->actuators.at_level != 0);
    out->act_fuel_economy_mpg     = s->actuators.fuel_economy_mpg;
    out->act_trip_distance_km     = s->actuators.trip_distance_km;
    out->act_trip_fuel_used_l     = s->actuators.trip_fuel_used_l;
    out->act_trip_economy_mpg     = s->actuators.trip_economy_mpg;
    out->act_hazard_ahead_active  =
        (uint8_t)(s->actuators.hazard_ahead_active != 0);
    out->act_hazard_ahead_kind    =
        (int32_t)s->actuators.hazard_ahead_kind;
    out->act_hazard_ahead_severity =
        (int32_t)s->actuators.hazard_ahead_severity;
    out->act_hazard_ahead_distance_m = s->actuators.hazard_ahead_distance_m;
    out->act_fwd_obstacle_active  =
        (uint8_t)(s->actuators.fwd_obstacle_active != 0);
    out->act_fwd_obstacle_distance_m = s->actuators.fwd_obstacle_distance_m;
    out->act_collision_warning    =
        (uint8_t)(s->actuators.collision_warning != 0);
    out->act_blind_left_active    =
        (uint8_t)(s->actuators.blind_left_active != 0);
    out->act_blind_right_active   =
        (uint8_t)(s->actuators.blind_right_active != 0);

    /* Queued events, oldest first. The queue's head index is
     * bookkeeping; the wire carries the events in order. */
    out->tick = s->tick;
    out->event_count = (uint32_t)s->events.count;
    n = s->events.count;
    if (n > VS_EVENT_QUEUE_MAX) {
        n = VS_EVENT_QUEUE_MAX;
    }
    for (i = 0; i < n; i++) {
        const vs_event_t *e =
            &s->events.items[(s->events.head + i) % VS_EVENT_QUEUE_MAX];
        out->event_type[i]      = (uint32_t)e->type;
        out->event_tick[i]      = e->tick;
        out->event_shock_mag[i] = e->shock_mag;
    }
}

void bus_snapshot_to_state(const bus_state_snapshot_t *snap,
                           vehicle_state_t *out)
{
    size_t i;
    uint32_t n;

    if (snap == NULL || out == NULL) {
        return;
    }
    vs_init(out);

    out->tick = snap->tick;

    out->live.rpm               = snap->live_rpm;
    out->live.speed_kmh         = snap->live_speed_kmh;
    out->live.coolant_c         = snap->live_coolant_c;
    out->live.intake_c          = snap->live_intake_c;
    out->live.throttle_pct      = snap->live_throttle_pct;
    out->live.load_pct          = snap->live_load_pct;
    out->live.fuel_level_pct    = snap->live_fuel_level_pct;
    out->live.fuel_pressure_kpa = snap->live_fuel_pressure_kpa;
    out->live.map_kpa           = snap->live_map_kpa;
    out->live.voltage           = snap->live_voltage;
    out->live.odometer_km       = snap->live_odometer_km;

    out->sensors.ambient_light_lux = snap->sens_ambient_light_lux;
    out->sensors.shock_mag         = snap->sens_shock_mag;
    out->sensors.owner_distance_ft = snap->sens_owner_distance_ft;
    out->sensors.moisture_pct      = (int)snap->sens_moisture_pct;
    out->sensors.shock_tick        = snap->sens_shock_tick;
    out->sensors.shock_pending     = (int)snap->sens_shock_pending;
    out->sensors.owner_key_present = (int)snap->sens_owner_key_present;
    out->sensors.srs_fault         = (int)snap->sens_srs_fault;
    out->sensors.veh_pitch_deg     = snap->sens_pitch_deg;
    out->sensors.veh_roll_deg      = snap->sens_roll_deg;
    out->sensors.gps_lat_deg       = snap->sens_gps_lat_deg;
    out->sensors.gps_lon_deg       = snap->sens_gps_lon_deg;
    out->sensors.gps_heading_deg   = snap->sens_gps_heading_deg;
    out->sensors.radar_fwd_distance_m = snap->sens_radar_fwd_distance_m;
    out->sensors.radar_fwd_rel_speed_mps =
        snap->sens_radar_fwd_rel_speed_mps;
    out->sensors.radar_blind_left  = (int)snap->sens_radar_blind_left;
    out->sensors.radar_blind_right = (int)snap->sens_radar_blind_right;

    out->live.fuel_rate_lph        = snap->live_fuel_rate_lph;
    /* The hazard table is not on the wire (see bus_contract.h):
     * vs_init() left hazard_count at 0, and the data layer
     * loads its reports into the restored state again. */

    out->actuators.climate_setpoint_c = snap->climate_setpoint_c;

    codes_in(&out->stored, snap->stored_codes, snap->stored_count);
    codes_in(&out->pending, snap->pending_codes, snap->pending_count);
    codes_in(&out->permanent, snap->permanent_codes, snap->permanent_count);
    /* Pending-promotion streaks restart at 0: vs_init() zeroed
     * pending_track, and a restored pending code must repeat to
     * mature, exactly like a fresh sighting. */

    out->actuators.dash_dim_pct        = (int)snap->act_dash_dim_pct;
    out->actuators.tamper_count        = (unsigned)snap->act_tamper_count;
    out->actuators.locator_seconds_left =
        (int)snap->act_locator_seconds_left;
    out->actuators.windows_pct         = (int)snap->act_windows_pct;
    out->actuators.hvac_fan_pct        = (int)snap->act_hvac_fan_pct;
    out->actuators.wipers              = (vs_wipers_t)snap->act_wipers;
    out->actuators.tamper_raised       = (int)snap->act_tamper_raised;
    out->actuators.locator_active      = (int)snap->act_locator_active;
    out->actuators.hazards_active      = (int)snap->act_hazards_active;
    out->actuators.headlights_on       = (int)snap->act_headlights_on;
    out->actuators.hvac_mode           = (int)snap->act_hvac_mode;
    out->actuators.doors_locked        = (int)snap->act_doors_locked;
    out->actuators.engine_running      = (int)snap->act_engine_running;
    out->actuators.airbags_status      = (int)snap->act_airbags_status;
    out->actuators.airbag_fault_lamp   = (int)snap->act_airbag_fault_lamp;
    out->actuators.airbag_deploy_count =
        (unsigned)snap->act_airbag_deploy_count;
    out->actuators.fender_lights_on    = (int)snap->act_fender_lights_on;
    out->actuators.fender_override     = (int)snap->act_fender_override;
    out->actuators.rear_tint_pct       = (int)snap->act_rear_tint_pct;
    out->actuators.rear_tint_auto      = (int)snap->act_rear_tint_auto;
    out->actuators.servo_fl_pct        = snap->act_servo_fl_pct;
    out->actuators.servo_fr_pct        = snap->act_servo_fr_pct;
    out->actuators.servo_rl_pct        = snap->act_servo_rl_pct;
    out->actuators.servo_rr_pct        = snap->act_servo_rr_pct;
    out->actuators.at_level            = (int)snap->act_at_level;
    out->actuators.fuel_economy_mpg    = snap->act_fuel_economy_mpg;
    out->actuators.trip_distance_km    = snap->act_trip_distance_km;
    out->actuators.trip_fuel_used_l    = snap->act_trip_fuel_used_l;
    out->actuators.trip_economy_mpg    = snap->act_trip_economy_mpg;
    out->actuators.hazard_ahead_active = (int)snap->act_hazard_ahead_active;
    out->actuators.hazard_ahead_kind   = (int)snap->act_hazard_ahead_kind;
    out->actuators.hazard_ahead_severity =
        (int)snap->act_hazard_ahead_severity;
    out->actuators.hazard_ahead_distance_m =
        snap->act_hazard_ahead_distance_m;
    out->actuators.fwd_obstacle_active = (int)snap->act_fwd_obstacle_active;
    out->actuators.fwd_obstacle_distance_m =
        snap->act_fwd_obstacle_distance_m;
    out->actuators.collision_warning   = (int)snap->act_collision_warning;
    out->actuators.blind_left_active   = (int)snap->act_blind_left_active;
    out->actuators.blind_right_active  = (int)snap->act_blind_right_active;
    /* Edge-trigger bookkeeping, re-derived from the proximity
     * rule: the blink is armed exactly when the owner is
     * outside the locator radius. */
    out->actuators.locator_armed =
        (snap->sens_owner_distance_ft > VS_LOCATOR_RADIUS_FT) ? 1 : 0;

    n = snap->event_count;
    if (n > VS_EVENT_QUEUE_MAX) {
        n = VS_EVENT_QUEUE_MAX;
    }
    out->events.head = 0;
    out->events.count = (size_t)n;
    for (i = 0; i < n; i++) {
        out->events.items[i].type =
            (vs_event_type_t)snap->event_type[i];
        out->events.items[i].tick      = snap->event_tick[i];
        out->events.items[i].shock_mag = snap->event_shock_mag[i];
    }
}
