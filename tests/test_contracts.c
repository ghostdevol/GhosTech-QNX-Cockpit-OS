/*
 * test_contracts.c - host tests for the chunk-3 interface
 * contracts: bus_contract.h, msg_proto.h, gauge_themes.h, and
 * the PPS formatter/parser pair.
 *
 * These tests guard the agreements between processes. The wire
 * structs' sizes are pinned to the byte: if a layout changes,
 * this suite fails and the contract version must be bumped -
 * a silent drift between the resource manager and its clients
 * is exactly what the contracts exist to prevent.
 */
#include "bus_contract.h"
#include "dtc_defs.h"
#include "gauge_themes.h"
#include "msg_proto.h"
#include "pps_layout.h"
#include "vehicle_state.h"
#include "voice_intents.h"

#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failures = 0;

#define CHECK(cond) do {                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                               \
    } while (0)

static int str_contains(const char *haystack, const char *needle)
{
    if (haystack == NULL) {
        return 0;
    }
    return strstr(haystack, needle) != NULL;
}

#define CHECK_STR_CONTAINS(haystack, needle) do {                       \
        checks++;                                                       \
        if (!str_contains((haystack), (needle))) {                      \
            failures++;                                                 \
            printf("FAIL %s:%d: \"%s\" does not contain \"%s\"\n",      \
                   __FILE__, __LINE__,                                  \
                   (haystack) != NULL ? (haystack) : "(null)", needle); \
        }                                                               \
    } while (0)

#define CHECK_STR_NOT_CONTAINS(haystack, needle) do {                   \
        checks++;                                                       \
        if (str_contains((haystack), (needle))) {                       \
            failures++;                                                 \
            printf("FAIL %s:%d: \"%s\" unexpectedly contains \"%s\"\n", \
                   __FILE__, __LINE__,                                  \
                   (haystack) != NULL ? (haystack) : "(null)", needle); \
        }                                                               \
    } while (0)

static int count_lines(const char *text)
{
    int n = 0;

    while (*text != '\0') {
        if (*text == '\n') {
            n++;
        }
        text++;
    }
    return n;
}

/* A state with something in every corner: codes in all three
 * sets, a raised tamper with a queued event, sensors mid-scene,
 * actuators off their defaults. */
static void populate(vehicle_state_t *s)
{
    vs_init(s);

    s->tick = 1234;
    s->live.rpm = 2345.5;
    s->live.speed_kmh = 87.25;
    s->live.coolant_c = 91.5;
    s->live.intake_c = 24.25;
    s->live.throttle_pct = 31.5;
    s->live.load_pct = 44.75;
    s->live.fuel_level_pct = 52.5;
    s->live.fuel_pressure_kpa = 287.5;
    s->live.map_kpa = 68.25;
    s->live.voltage = 13.8;
    s->live.odometer_km = 123456.789;

    vs_dtc_set_add(&s->stored, "P0301");
    vs_dtc_set_add(&s->stored, "P0171");
    vs_dtc_set_add(&s->pending, "P0420");
    vs_dtc_set_add(&s->permanent, "U0100");

    s->live.fuel_rate_lph = 7.5;

    s->sensors.moisture_pct = 64;
    s->sensors.ambient_light_lux = 123.5;
    s->sensors.shock_mag = 4.2;
    s->sensors.shock_tick = 99;
    s->sensors.shock_pending = 1;
    s->sensors.owner_distance_ft = 32.5;
    s->sensors.owner_key_present = 1;
    s->sensors.srs_fault = 1;
    s->sensors.veh_pitch_deg = 1.5;
    s->sensors.veh_roll_deg = -0.5;
    s->sensors.gps_lat_deg = 45.25;
    s->sensors.gps_lon_deg = -93.5;
    s->sensors.gps_heading_deg = 270.0;
    s->sensors.radar_fwd_distance_m = 42.0;
    s->sensors.radar_fwd_rel_speed_mps = 3.5;
    s->sensors.radar_blind_left = 1;
    s->sensors.radar_blind_right = 0;

    s->actuators.wipers = VS_WIPERS_HIGH;
    s->actuators.dash_dim_pct = 80;
    s->actuators.tamper_raised = 1;
    s->actuators.tamper_count = 3;
    s->actuators.locator_active = 1;
    s->actuators.locator_seconds_left = 12;
    s->actuators.doors_locked = 0;
    s->actuators.windows_pct = 40;
    s->actuators.climate_setpoint_c = 22.5;
    s->actuators.hvac_mode = VS_HVAC_AC;
    s->actuators.hvac_fan_pct = 60;
    s->actuators.hazards_active = 1;
    s->actuators.headlights_on = 1;
    s->actuators.engine_running = 1;
    s->actuators.airbags_status = VS_AIRBAGS_FAULT;
    s->actuators.airbag_fault_lamp = 1;
    s->actuators.airbag_deploy_count = 0;
    s->actuators.fender_lights_on = 1;
    s->actuators.fender_override = VS_FENDER_FORCE_ON;
    s->actuators.rear_tint_pct = 65;
    s->actuators.rear_tint_auto = 0;
    s->actuators.servo_fl_pct = 41.0;
    s->actuators.servo_fr_pct = 42.0;
    s->actuators.servo_rl_pct = 58.0;
    s->actuators.servo_rr_pct = 59.0;
    s->actuators.at_level = 0;
    s->actuators.fuel_economy_mpg = 28.5;
    s->actuators.trip_distance_km = 12.5;
    s->actuators.trip_fuel_used_l = 1.25;
    s->actuators.trip_economy_mpg = 27.5;
    s->actuators.hazard_ahead_active = 1;
    s->actuators.hazard_ahead_kind = VS_HAZARD_POTHOLE;
    s->actuators.hazard_ahead_severity = 2;
    s->actuators.hazard_ahead_distance_m = 123.5;
    s->actuators.fwd_obstacle_active = 1;
    s->actuators.fwd_obstacle_distance_m = 42.0;
    s->actuators.collision_warning = 1;
    s->actuators.blind_left_active = 1;
    s->actuators.blind_right_active = 0;

    s->events.items[0].type = VS_EVENT_TAMPER;
    s->events.items[0].tick = 99;
    s->events.items[0].shock_mag = 4.2;
    s->events.head = 0;
    s->events.count = 1;
}

static void check_sets_equal(const vehicle_state_t *a,
                             const vehicle_state_t *b)
{
    CHECK(a->stored.count == b->stored.count);
    CHECK(a->pending.count == b->pending.count);
    CHECK(a->permanent.count == b->permanent.count);
    CHECK(vs_dtc_set_contains(&b->stored, "P0301") ==
          vs_dtc_set_contains(&a->stored, "P0301"));
    CHECK(vs_dtc_set_contains(&b->stored, "P0171") ==
          vs_dtc_set_contains(&a->stored, "P0171"));
    CHECK(vs_dtc_set_contains(&b->pending, "P0420") ==
          vs_dtc_set_contains(&a->pending, "P0420"));
    CHECK(vs_dtc_set_contains(&b->permanent, "U0100") ==
          vs_dtc_set_contains(&a->permanent, "U0100"));
}

int main(void)
{
    /* --- Wire sizes, pinned ---------------------------------- */
    /* bus_contract.h (host gcc / LP64 ABI; qcc targets share
     * the layout discipline - a change here means a version
     * bump, not a shrug). */
    CHECK(sizeof(bus_msg_header_t) == 8);
    CHECK(sizeof(bus_status_reply_t) == 12);
    CHECK(sizeof(bus_get_state_req_t) == 8);
    CHECK(sizeof(bus_state_snapshot_t) == 776);
    CHECK(sizeof(bus_get_state_reply_t) == 792);
    CHECK(sizeof(bus_get_dtcs_req_t) == 12);
    CHECK(sizeof(bus_get_dtcs_reply_t) == 112);
    CHECK(sizeof(bus_send_command_req_t) == 16);
    CHECK(sizeof(bus_send_command_reply_t) == 16);
    CHECK(sizeof(bus_sensor_set_req_t) == 32);
    /* msg_proto.h */
    CHECK(sizeof(msg_header_t) == 8);
    CHECK(sizeof(msg_dtc_lookup_req_t) == 16);
    CHECK(sizeof(msg_dtc_lookup_reply_t) == 488);
    CHECK(sizeof(msg_state_digest_req_t) == 8);
    CHECK(sizeof(msg_state_digest_reply_t) == 72);
    CHECK(sizeof(gauge_ui_state_t) == 1);

    /* Reply string fields hold the definitions layer's real
     * strings: capacities vs the measured table maxima
     * (system 37, meaning 192, check-first 170 chars). */
    CHECK(MSG_SYSTEM_CHARS >= 37 + 1);
    CHECK(MSG_MEANING_CHARS >= 192 + 1);
    CHECK(MSG_CHECK_FIRST_CHARS >= 170 + 1);
    {
        static const char *const spot[] = {
            "P0011", "P0171", "P0300", "P0420", "U0100"
        };
        size_t i;

        for (i = 0; i < sizeof(spot) / sizeof(spot[0]); i++) {
            const dtc_def_t *def = dtc_lookup(spot[i]);

            CHECK(def != NULL);
            if (def != NULL) {
                CHECK(strlen(def->system) < MSG_SYSTEM_CHARS);
                CHECK(strlen(def->meaning) < MSG_MEANING_CHARS);
                CHECK(strlen(def->check_first) < MSG_CHECK_FIRST_CHARS);
            }
        }
    }

    /* --- Paths ------------------------------------------------ */
    CHECK(strcmp(BUS_PATH_STATE, "/dev/vehicle/state") == 0);
    CHECK(strcmp(BUS_PATH_DTCS, "/dev/vehicle/dtcs") == 0);
    CHECK(strcmp(BUS_PATH_CONTROL, "/dev/vehicle/control") == 0);
    CHECK(strcmp(BUS_PATH_SENSORS, "/dev/vehicle/sensors") == 0);
    CHECK(strcmp(PPS_PATH_STATE, "/pps/vehicle/state") == 0);
    CHECK(strcmp(PPS_PATH_DTCS, "/pps/vehicle/dtcs") == 0);
    CHECK(strcmp(PPS_PATH_ALERTS, "/pps/vehicle/alerts") == 0);
    CHECK(strcmp(PPS_PATH_THEME, "/pps/vehicle/theme") == 0);

    /* --- Command id coverage ----------------------------------- */
    /* Every control feature in Daniel's remote set (concept
     * record, 2026-11-21) has exactly one command id. The live
     * camera feed is not here on purpose: a feed is a phone-link
     * stream, not a vehicle-bus control. */
    {
        static const int ctls[] = {
            BUS_CTL_LOCK, BUS_CTL_UNLOCK, BUS_CTL_WINDOWS_SET,
            BUS_CTL_CLIMATE_SET, BUS_CTL_ENGINE_START,
            BUS_CTL_ENGINE_STOP, BUS_CTL_LOCATOR_PING,
            BUS_CTL_SET_GAUGE_THEME,
            BUS_CTL_LOCATOR_OFF, BUS_CTL_HAZARDS_ON,
            BUS_CTL_HAZARDS_OFF, BUS_CTL_HVAC_OFF,
            BUS_CTL_HVAC_HEAT, BUS_CTL_HVAC_AC,
            BUS_CTL_HVAC_FAN_SET,
            BUS_CTL_FENDER_LIGHTS_ON, BUS_CTL_FENDER_LIGHTS_OFF,
            BUS_CTL_REAR_TINT_SET, BUS_CTL_REAR_TINT_AUTO,
            BUS_CTL_TRIP_RESET
        };
        size_t i;
        size_t j;

        CHECK(sizeof(ctls) / sizeof(ctls[0]) == 20);
        for (i = 0; i < sizeof(ctls) / sizeof(ctls[0]); i++) {
            for (j = i + 1; j < sizeof(ctls) / sizeof(ctls[0]); j++) {
                CHECK(ctls[i] != ctls[j]);
            }
        }
    }
    /* Append-only, pinned: an id that has shipped keeps its
     * value forever (chunk 4b added 9-15 without renumbering
     * 1-8). If this block fails, someone renumbered the wire. */
    CHECK(BUS_CTL_LOCK == 1);
    CHECK(BUS_CTL_UNLOCK == 2);
    CHECK(BUS_CTL_WINDOWS_SET == 3);
    CHECK(BUS_CTL_CLIMATE_SET == 4);
    CHECK(BUS_CTL_ENGINE_START == 5);
    CHECK(BUS_CTL_ENGINE_STOP == 6);
    CHECK(BUS_CTL_LOCATOR_PING == 7);
    CHECK(BUS_CTL_SET_GAUGE_THEME == 8);
    CHECK(BUS_CTL_LOCATOR_OFF == 9);
    CHECK(BUS_CTL_HAZARDS_ON == 10);
    CHECK(BUS_CTL_HAZARDS_OFF == 11);
    CHECK(BUS_CTL_HVAC_OFF == 12);
    CHECK(BUS_CTL_HVAC_HEAT == 13);
    CHECK(BUS_CTL_HVAC_AC == 14);
    CHECK(BUS_CTL_HVAC_FAN_SET == 15);
    CHECK(BUS_CTL_FENDER_LIGHTS_ON == 16);
    CHECK(BUS_CTL_FENDER_LIGHTS_OFF == 17);
    CHECK(BUS_CTL_REAR_TINT_SET == 18);
    CHECK(BUS_CTL_REAR_TINT_AUTO == 19);
    CHECK(BUS_CTL_TRIP_RESET == 20);
    CHECK(BUS_CONTRACT_VERSION == 4);
    CHECK(MSG_PULSE_TAMPER_CODE != MSG_PULSE_AIRBAG_CODE);
    CHECK(BUS_CMD_GET_STATE != BUS_CMD_GET_DTCS);
    CHECK(BUS_CMD_GET_STATE != BUS_CMD_SEND_COMMAND);
    CHECK(BUS_CMD_GET_STATE != BUS_CMD_SENSOR_SET);
    CHECK(BUS_CMD_GET_DTCS != BUS_CMD_SEND_COMMAND);
    CHECK(BUS_CMD_GET_DTCS != BUS_CMD_SENSOR_SET);
    CHECK(BUS_CMD_SEND_COMMAND != BUS_CMD_SENSOR_SET);
    CHECK(BUS_SENSOR_MOISTURE != BUS_SENSOR_AMBIENT_LIGHT);
    CHECK(BUS_SENSOR_MOISTURE != BUS_SENSOR_SHOCK);
    CHECK(BUS_SENSOR_MOISTURE != BUS_SENSOR_PROXIMITY);
    CHECK(BUS_SENSOR_AMBIENT_LIGHT != BUS_SENSOR_SHOCK);
    CHECK(BUS_SENSOR_AMBIENT_LIGHT != BUS_SENSOR_PROXIMITY);
    CHECK(BUS_SENSOR_SHOCK != BUS_SENSOR_PROXIMITY);
    /* Sensor ids are append-only too: the 2026-11-22 set
     * continues the sequence without renumbering 1-4. */
    CHECK(BUS_SENSOR_SRS_FAULT == 5);
    CHECK(BUS_SENSOR_PITCH_ROLL == 6);
    CHECK(BUS_SENSOR_GPS_POSITION == 7);
    CHECK(BUS_SENSOR_GPS_HEADING == 8);
    CHECK(BUS_SENSOR_RADAR_FWD == 9);
    CHECK(BUS_SENSOR_RADAR_BLIND == 10);
    {
        static const int sensors[] = {
            BUS_SENSOR_MOISTURE, BUS_SENSOR_AMBIENT_LIGHT,
            BUS_SENSOR_SHOCK, BUS_SENSOR_PROXIMITY,
            BUS_SENSOR_SRS_FAULT, BUS_SENSOR_PITCH_ROLL,
            BUS_SENSOR_GPS_POSITION, BUS_SENSOR_GPS_HEADING,
            BUS_SENSOR_RADAR_FWD, BUS_SENSOR_RADAR_BLIND
        };
        size_t i;
        size_t j;

        CHECK(sizeof(sensors) / sizeof(sensors[0]) == 10);
        for (i = 0; i < sizeof(sensors) / sizeof(sensors[0]); i++) {
            for (j = i + 1; j < sizeof(sensors) / sizeof(sensors[0]); j++) {
                CHECK(sensors[i] != sensors[j]);
            }
        }
    }
    CHECK(MSG_DTC_LOOKUP_REQ != MSG_STATE_DIGEST_REQ);
    CHECK(MSG_DTC_LOOKUP_REPLY != MSG_STATE_DIGEST_REPLY);

    /* --- Snapshot round-trip ------------------------------------ */
    {
        vehicle_state_t s;
        vehicle_state_t back;
        bus_state_snapshot_t snap;

        populate(&s);
        bus_snapshot_from_state(&s, &snap);

        CHECK(snap.tick == 1234);
        CHECK(snap.live_rpm == 2345.5);
        CHECK(snap.live_odometer_km == 123456.789);
        CHECK(snap.stored_count == 2);
        CHECK(snap.pending_count == 1);
        CHECK(snap.permanent_count == 1);
        CHECK(strcmp(snap.stored_codes[0], "P0301") == 0);
        CHECK(snap.act_headlights_on == 1);
        CHECK(snap.event_count == 1);
        CHECK(snap.event_type[0] == (uint32_t)VS_EVENT_TAMPER);
        CHECK(snap.event_tick[0] == 99);
        CHECK(snap.event_shock_mag[0] == 4.2);

        bus_snapshot_to_state(&snap, &back);
        CHECK(back.tick == s.tick);
        CHECK(back.live.rpm == s.live.rpm);
        CHECK(back.live.speed_kmh == s.live.speed_kmh);
        CHECK(back.live.coolant_c == s.live.coolant_c);
        CHECK(back.live.odometer_km == s.live.odometer_km);
        CHECK(back.live.voltage == s.live.voltage);
        check_sets_equal(&s, &back);
        CHECK(back.sensors.moisture_pct == 64);
        CHECK(back.sensors.ambient_light_lux == 123.5);
        CHECK(back.sensors.shock_mag == 4.2);
        CHECK(back.sensors.shock_tick == 99);
        CHECK(back.sensors.shock_pending == 1);
        CHECK(back.sensors.owner_distance_ft == 32.5);
        CHECK(back.sensors.owner_key_present == 1);
        CHECK(back.actuators.wipers == VS_WIPERS_HIGH);
        CHECK(back.actuators.dash_dim_pct == 80);
        CHECK(back.actuators.tamper_raised == 1);
        CHECK(back.actuators.tamper_count == 3);
        CHECK(back.actuators.locator_active == 1);
        CHECK(back.actuators.locator_seconds_left == 12);
        CHECK(back.actuators.doors_locked == 0);
        CHECK(back.actuators.windows_pct == 40);
        CHECK(back.actuators.climate_setpoint_c == 22.5);
        CHECK(back.actuators.hvac_mode == VS_HVAC_AC);
        CHECK(back.actuators.hvac_fan_pct == 60);
        CHECK(back.actuators.hazards_active == 1);
        CHECK(back.actuators.headlights_on == 1);
        CHECK(back.actuators.engine_running == 1);
        /* The 2026-11-22 fields ride the same snapshot. */
        CHECK(snap.sens_srs_fault == 1);
        CHECK(snap.act_airbags_status == VS_AIRBAGS_FAULT);
        CHECK(snap.act_rear_tint_pct == 65);
        CHECK(snap.live_fuel_rate_lph == 7.5);
        CHECK(back.live.fuel_rate_lph == 7.5);
        CHECK(back.sensors.srs_fault == 1);
        CHECK(back.sensors.veh_pitch_deg == 1.5);
        CHECK(back.sensors.veh_roll_deg == -0.5);
        CHECK(back.sensors.gps_lat_deg == 45.25);
        CHECK(back.sensors.gps_lon_deg == -93.5);
        CHECK(back.sensors.gps_heading_deg == 270.0);
        CHECK(back.sensors.radar_fwd_distance_m == 42.0);
        CHECK(back.sensors.radar_fwd_rel_speed_mps == 3.5);
        CHECK(back.sensors.radar_blind_left == 1);
        CHECK(back.sensors.radar_blind_right == 0);
        CHECK(back.actuators.airbags_status == VS_AIRBAGS_FAULT);
        CHECK(back.actuators.airbag_fault_lamp == 1);
        CHECK(back.actuators.fender_lights_on == 1);
        CHECK(back.actuators.fender_override == VS_FENDER_FORCE_ON);
        CHECK(back.actuators.rear_tint_pct == 65);
        CHECK(back.actuators.rear_tint_auto == 0);
        CHECK(back.actuators.servo_fl_pct == 41.0);
        CHECK(back.actuators.servo_fr_pct == 42.0);
        CHECK(back.actuators.servo_rl_pct == 58.0);
        CHECK(back.actuators.servo_rr_pct == 59.0);
        CHECK(back.actuators.at_level == 0);
        CHECK(back.actuators.fuel_economy_mpg == 28.5);
        CHECK(back.actuators.trip_distance_km == 12.5);
        CHECK(back.actuators.trip_fuel_used_l == 1.25);
        CHECK(back.actuators.trip_economy_mpg == 27.5);
        CHECK(back.actuators.hazard_ahead_active == 1);
        CHECK(back.actuators.hazard_ahead_kind == VS_HAZARD_POTHOLE);
        CHECK(back.actuators.hazard_ahead_severity == 2);
        CHECK(back.actuators.hazard_ahead_distance_m == 123.5);
        CHECK(back.actuators.fwd_obstacle_active == 1);
        CHECK(back.actuators.fwd_obstacle_distance_m == 42.0);
        CHECK(back.actuators.collision_warning == 1);
        CHECK(back.actuators.blind_left_active == 1);
        CHECK(back.actuators.blind_right_active == 0);
        /* The hazard TABLE is loaded data, not wire state: a
         * restore starts with an empty table for the data
         * layer to load again. */
        CHECK(back.hazard_count == 0);
        CHECK(back.events.count == 1);
        CHECK(back.events.items[0].type == VS_EVENT_TAMPER);
        /* Bookkeeping, re-derived: the owner is INSIDE the
         * radius in this scene, so the blink is not re-armed. */
        CHECK(back.actuators.locator_armed == 0);
        /* And with the owner far away, a restore re-arms it. */
        snap.sens_owner_distance_ft = 120.0;
        bus_snapshot_to_state(&snap, &back);
        CHECK(back.actuators.locator_armed == 1);
    }

    /* --- PPS round-trip ------------------------------------------ */
    {
        vehicle_state_t s;
        vehicle_state_t back;
        char state_text[8192];
        char dtcs_text[4096];
        char alerts_text[1024];
        int n;

        populate(&s);

        n = pps_format_state(&s, state_text, sizeof(state_text));
        CHECK(n > 0);
        CHECK((size_t)n == strlen(state_text));
        n = pps_format_dtcs(&s, dtcs_text, sizeof(dtcs_text));
        CHECK(n > 0);
        n = pps_format_alerts(&s, alerts_text, sizeof(alerts_text));
        CHECK(n > 0);

        CHECK_STR_CONTAINS(state_text, "rpm::2345.5");
        CHECK_STR_CONTAINS(state_text, "hazards_active::1");
        CHECK_STR_CONTAINS(state_text, "headlights_on::1");
        CHECK_STR_CONTAINS(state_text, "hvac_mode::2");
        CHECK_STR_CONTAINS(state_text, "hvac_fan_pct::60");
        CHECK_STR_CONTAINS(state_text, "fuel_rate_lph::7.5");
        CHECK_STR_CONTAINS(state_text, "gps_lat_deg::45.25");
        CHECK_STR_CONTAINS(state_text, "radar_fwd_distance_m::42");
        CHECK_STR_CONTAINS(state_text, "airbags_status::1");
        CHECK_STR_CONTAINS(state_text, "rear_tint_pct::65");
        CHECK_STR_CONTAINS(state_text, "servo_fl_pct::41");
        CHECK_STR_CONTAINS(state_text, "trip_fuel_used_l::1.25");
        CHECK_STR_CONTAINS(state_text, "hazard_ahead_kind::0");
        CHECK_STR_CONTAINS(state_text, "hazard_ahead_distance_m::123.5");
        CHECK_STR_CONTAINS(state_text, "collision_warning::1");
        CHECK_STR_CONTAINS(dtcs_text, "stored_count::2");
        CHECK_STR_CONTAINS(dtcs_text, "stored_0::P0301");
        CHECK_STR_CONTAINS(dtcs_text, "pending_0::P0420");
        CHECK_STR_CONTAINS(dtcs_text, "permanent_0::U0100");

        vs_init(&back);
        CHECK(pps_parse_state(state_text, &back) == 0);
        CHECK(pps_parse_dtcs(dtcs_text, &back) == 0);
        CHECK(pps_parse_alerts(alerts_text, &back) == 0);

        CHECK(back.tick == s.tick);
        CHECK(back.live.rpm == s.live.rpm);
        CHECK(back.live.speed_kmh == s.live.speed_kmh);
        CHECK(back.live.coolant_c == s.live.coolant_c);
        CHECK(back.live.intake_c == s.live.intake_c);
        CHECK(back.live.throttle_pct == s.live.throttle_pct);
        CHECK(back.live.load_pct == s.live.load_pct);
        CHECK(back.live.fuel_level_pct == s.live.fuel_level_pct);
        CHECK(back.live.fuel_pressure_kpa == s.live.fuel_pressure_kpa);
        CHECK(back.live.map_kpa == s.live.map_kpa);
        CHECK(back.live.voltage == s.live.voltage);
        CHECK(back.live.odometer_km == s.live.odometer_km);
        check_sets_equal(&s, &back);
        CHECK(back.sensors.moisture_pct == 64);
        CHECK(back.sensors.ambient_light_lux == 123.5);
        CHECK(back.sensors.shock_mag == 4.2);
        CHECK(back.sensors.shock_tick == 99);
        CHECK(back.sensors.shock_pending == 1);
        CHECK(back.sensors.owner_distance_ft == 32.5);
        CHECK(back.sensors.owner_key_present == 1);
        CHECK(back.actuators.wipers == VS_WIPERS_HIGH);
        CHECK(back.actuators.dash_dim_pct == 80);
        CHECK(back.actuators.doors_locked == 0);
        CHECK(back.actuators.windows_pct == 40);
        CHECK(back.actuators.climate_setpoint_c == 22.5);
        CHECK(back.actuators.hvac_mode == VS_HVAC_AC);
        CHECK(back.actuators.hvac_fan_pct == 60);
        CHECK(back.actuators.hazards_active == 1);
        CHECK(back.actuators.headlights_on == 1);
        CHECK(back.actuators.engine_running == 1);
        /* The 2026-11-22 fields ride PPS the same way. */
        CHECK(back.live.fuel_rate_lph == 7.5);
        CHECK(back.sensors.srs_fault == 1);
        CHECK(back.sensors.veh_pitch_deg == 1.5);
        CHECK(back.sensors.veh_roll_deg == -0.5);
        CHECK(back.sensors.gps_lat_deg == 45.25);
        CHECK(back.sensors.gps_lon_deg == -93.5);
        CHECK(back.sensors.gps_heading_deg == 270.0);
        CHECK(back.sensors.radar_fwd_distance_m == 42.0);
        CHECK(back.sensors.radar_fwd_rel_speed_mps == 3.5);
        CHECK(back.sensors.radar_blind_left == 1);
        CHECK(back.sensors.radar_blind_right == 0);
        CHECK(back.actuators.airbags_status == VS_AIRBAGS_FAULT);
        CHECK(back.actuators.airbag_fault_lamp == 1);
        CHECK(back.actuators.fender_lights_on == 1);
        CHECK(back.actuators.fender_override == VS_FENDER_FORCE_ON);
        CHECK(back.actuators.rear_tint_pct == 65);
        CHECK(back.actuators.rear_tint_auto == 0);
        CHECK(back.actuators.servo_fl_pct == 41.0);
        CHECK(back.actuators.servo_fr_pct == 42.0);
        CHECK(back.actuators.servo_rl_pct == 58.0);
        CHECK(back.actuators.servo_rr_pct == 59.0);
        CHECK(back.actuators.fuel_economy_mpg == 28.5);
        CHECK(back.actuators.trip_distance_km == 12.5);
        CHECK(back.actuators.trip_fuel_used_l == 1.25);
        CHECK(back.actuators.trip_economy_mpg == 27.5);
        CHECK(back.actuators.hazard_ahead_active == 1);
        CHECK(back.actuators.hazard_ahead_kind == VS_HAZARD_POTHOLE);
        CHECK(back.actuators.hazard_ahead_severity == 2);
        CHECK(back.actuators.hazard_ahead_distance_m == 123.5);
        CHECK(back.actuators.fwd_obstacle_active == 1);
        CHECK(back.actuators.fwd_obstacle_distance_m == 42.0);
        CHECK(back.actuators.collision_warning == 1);
        CHECK(back.actuators.blind_left_active == 1);
        CHECK(back.actuators.blind_right_active == 0);
        CHECK(back.actuators.locator_active == 1);
        CHECK(back.actuators.locator_seconds_left == 12);
        /* Tamper arrives via the alerts object, not state. */
        CHECK(back.actuators.tamper_raised == 1);
        CHECK(back.actuators.tamper_count == 3);
        /* The events outbox is not a PPS citizen. */
        CHECK(back.events.count == 0);
    }

    /* --- Alerts object purity ------------------------------------- */
    /* The pull-not-push law, structural: the alerts object
     * carries the two push states - tamper and airbags - and
     * nothing else: no codes, no live values, nothing to nag
     * about. */
    {
        vehicle_state_t s;
        char alerts_text[1024];

        populate(&s);
        CHECK(pps_format_alerts(&s, alerts_text, sizeof(alerts_text)) > 0);
        CHECK(count_lines(alerts_text) == 7);
        CHECK_STR_CONTAINS(alerts_text, "tamper_raised::1");
        CHECK_STR_CONTAINS(alerts_text, "tamper_count::3");
        CHECK_STR_CONTAINS(alerts_text, "last_shock_mag::");
        CHECK_STR_CONTAINS(alerts_text, "last_shock_tick::99");
        CHECK_STR_CONTAINS(alerts_text, "airbags_status::1");
        CHECK_STR_CONTAINS(alerts_text, "airbag_fault_lamp::1");
        CHECK_STR_CONTAINS(alerts_text, "airbag_deploy_count::0");
        CHECK_STR_NOT_CONTAINS(alerts_text, "rpm");
        CHECK_STR_NOT_CONTAINS(alerts_text, "voltage");
        CHECK_STR_NOT_CONTAINS(alerts_text, "P0301");
        CHECK_STR_NOT_CONTAINS(alerts_text, "stored");
        CHECK_STR_NOT_CONTAINS(alerts_text, "pending");
    }

    /* --- PPS encoding rule: reject, don't escape ------------------- */
    {
        char buf[256];
        size_t used = 0;

        strcpy(buf, "kept::1\n");
        used = strlen(buf);
        CHECK(pps_append_attr(buf, sizeof(buf), &used,
                              "good", "line\nbreak") == -1);
        CHECK(used == strlen("kept::1\n"));
        CHECK(strcmp(buf, "kept::1\n") == 0);
        CHECK(pps_append_attr(buf, sizeof(buf), &used,
                              "good", "carriage\rreturn") == -1);
        CHECK(pps_append_attr(buf, sizeof(buf), &used,
                              "bad:key", "v") == -1);
        CHECK(pps_append_attr(buf, sizeof(buf), &used,
                              "", "v") == -1);
        CHECK(used == strlen("kept::1\n"));
        /* A legal line still lands after the rejections. */
        CHECK(pps_append_attr(buf, sizeof(buf), &used,
                              "good", "clean") == 0);
        CHECK_STR_CONTAINS(buf, "good::clean");
        /* Too-small buffer fails cleanly. */
        {
            vehicle_state_t s;
            char tiny[16];

            populate(&s);
            CHECK(pps_format_state(&s, tiny, sizeof(tiny)) == -1);
        }
        /* Malformed text fails the parse. */
        {
            vehicle_state_t s;

            vs_init(&s);
            CHECK(pps_parse_state("no separator here\n", &s) == -1);
            CHECK(pps_parse_state("rpm::notanumber\n", &s) == -1);
            /* Unknown attributes are ignored, not fatal. */
            CHECK(pps_parse_state("future_thing::7\nrpm::800\n", &s) == 0);
            CHECK(s.live.rpm == 800.0);
        }
    }

    /* --- Gauge themes ---------------------------------------------- */
    {
        size_t i;
        size_t j;

        CHECK(gauge_theme_count() == 5);
        CHECK(gauge_theme_count() == (size_t)THEME_COUNT);
        for (i = 0; i < gauge_theme_count(); i++) {
            const gauge_theme_t *t = gauge_theme_by_id((int)i);

            CHECK(t != NULL);
            if (t != NULL) {
                CHECK(t->id == (int)i);
                CHECK(t->name != NULL && t->name[0] != '\0');
                CHECK(t->description != NULL && t->description[0] != '\0');
            }
            for (j = i + 1; j < gauge_theme_count(); j++) {
                const gauge_theme_t *u = gauge_theme_by_id((int)j);

                CHECK(u != NULL);
                if (t != NULL && u != NULL) {
                    CHECK(strcmp(t->name, u->name) != 0);
                }
            }
        }
        /* Daniel's brand, his spelling - and the sponsor's. */
        CHECK(strcmp(gauge_theme_by_id(THEME_GHOSTTECH_DESIGNZ)->name,
                     "GhostTech Designz") == 0);
        CHECK(strcmp(gauge_theme_by_id(THEME_BLACKBERRY_QNX)->name,
                     "BlackBerry QNX") == 0);
        CHECK(gauge_theme_by_id(-1) == NULL);
        CHECK(gauge_theme_by_id(THEME_COUNT) == NULL);
        CHECK(gauge_theme_id_valid(THEME_NIGHT) == 1);
        CHECK(gauge_theme_id_valid(99) == 0);

        /* UI state: power-on face is GhostTech Designz; a bad
         * id is refused and changes nothing. */
        {
            gauge_ui_state_t ui;

            gauge_ui_state_init(&ui);
            CHECK(ui.active_theme_id == THEME_GHOSTTECH_DESIGNZ);
            CHECK(gauge_ui_state_set(&ui, THEME_NIGHT) == 0);
            CHECK(ui.active_theme_id == THEME_NIGHT);
            CHECK(gauge_ui_state_set(&ui, 99) == -1);
            CHECK(ui.active_theme_id == THEME_NIGHT);
        }

        /* The theme rides PPS: format, parse, same design. */
        {
            gauge_ui_state_t ui;
            gauge_ui_state_t back;
            char theme_text[256];

            gauge_ui_state_init(&ui);
            CHECK(gauge_ui_state_set(&ui, THEME_BLACKBERRY_QNX) == 0);
            CHECK(pps_format_theme(&ui, theme_text,
                                   sizeof(theme_text)) > 0);
            CHECK_STR_CONTAINS(theme_text, "theme_id::4");
            CHECK_STR_CONTAINS(theme_text, "theme_name::BlackBerry QNX");
            gauge_ui_state_init(&back);
            CHECK(pps_parse_theme(theme_text, &back) == 0);
            CHECK(back.active_theme_id == THEME_BLACKBERRY_QNX);
            /* A corrupt id never half-switches the face. */
            CHECK(pps_parse_theme("theme_id::99\n", &back) == -1);
            CHECK(back.active_theme_id == THEME_BLACKBERRY_QNX);
            CHECK(pps_parse_theme("theme_name::No Id\n", &back) == -1);
        }
    }

    /* --- Voice intents -------------------------------------------- */
    /* The intent layer: phrases land on the EXISTING commands,
     * parameters arrive in bus units, unknown is NO_MATCH -
     * never a guess. Speech recognition itself is a later
     * platform piece; this is only the mapping. */
    {
        voice_result_t r;
        int i;

        CHECK(voice_parse("hazards on", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HAZARDS_ON);
        CHECK(r.control_cmd == BUS_CTL_HAZARDS_ON);
        CHECK(r.has_arg == 0);
        CHECK(voice_parse("Turn Off The Hazards!", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HAZARDS_OFF);
        CHECK(r.control_cmd == BUS_CTL_HAZARDS_OFF);

        CHECK(voice_parse("find my car", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_LOCATOR_PING);
        CHECK(r.control_cmd == BUS_CTL_LOCATOR_PING);
        CHECK(voice_parse("where is my car?", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_LOCATOR_PING);
        CHECK(voice_parse("stop the locator", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_LOCATOR_OFF);
        CHECK(r.control_cmd == BUS_CTL_LOCATOR_OFF);
        CHECK(voice_parse("locator off", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_LOCATOR_OFF);

        CHECK(voice_parse("climate off", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HVAC_OFF);
        CHECK(voice_parse("hvac off", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HVAC_OFF);
        CHECK(voice_parse("heat on", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HVAC_HEAT);
        CHECK(r.control_cmd == BUS_CTL_HVAC_HEAT);
        CHECK(voice_parse("turn on the heat", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HVAC_HEAT);
        CHECK(voice_parse("ac on", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HVAC_AC);
        CHECK(voice_parse("air conditioning on", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HVAC_AC);

        /* Spoken Fahrenheit, bus tenths-of-C: 72 F is 22.2 C,
         * 68 F is exactly 20.0 C. */
        CHECK(voice_parse("set temperature to 72", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_CLIMATE_SET);
        CHECK(r.control_cmd == BUS_CTL_CLIMATE_SET);
        CHECK(r.has_arg == 1);
        CHECK(r.arg0 == 222);
        CHECK(voice_parse("temperature to 68", &r) == 0);
        CHECK(r.arg0 == 200);
        /* A setpoint nobody sane asked for is NO_MATCH. */
        CHECK(voice_parse("set temperature to 200", &r) == -1);
        CHECK(r.intent == VOICE_INTENT_NONE);
        CHECK(r.control_cmd == -1);

        CHECK(voice_parse("fan to 50", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_HVAC_FAN_SET);
        CHECK(r.control_cmd == BUS_CTL_HVAC_FAN_SET);
        CHECK(r.has_arg == 1);
        CHECK(r.arg0 == 50);
        CHECK(voice_parse("set the fan to 100", &r) == 0);
        CHECK(r.arg0 == 100);
        /* A fan level the bus would reject is NO_MATCH here. */
        CHECK(voice_parse("fan to 150", &r) == -1);
        CHECK(r.intent == VOICE_INTENT_NONE);

        /* Every gauge design by name; the argument is its
         * THEME id, the same one SET_GAUGE_THEME carries. */
        CHECK(voice_parse("classic gauges", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_SET_GAUGE_THEME);
        CHECK(r.control_cmd == BUS_CTL_SET_GAUGE_THEME);
        CHECK(r.arg0 == THEME_CLASSIC);
        CHECK(voice_parse("gauge theme sport", &r) == 0);
        CHECK(r.arg0 == THEME_SPORT);
        CHECK(voice_parse("ghosttech designz gauges", &r) == 0);
        CHECK(r.arg0 == THEME_GHOSTTECH_DESIGNZ);
        CHECK(voice_parse("night gauges", &r) == 0);
        CHECK(r.arg0 == THEME_NIGHT);
        CHECK(voice_parse("gauge theme blackberry qnx", &r) == 0);
        CHECK(r.arg0 == THEME_BLACKBERRY_QNX);

        CHECK(voice_parse("fender lights on", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_FENDER_LIGHTS_ON);
        CHECK(r.control_cmd == BUS_CTL_FENDER_LIGHTS_ON);
        CHECK(voice_parse("work lights off", &r) == 0);
        CHECK(r.intent == VOICE_INTENT_FENDER_LIGHTS_OFF);
        CHECK(r.control_cmd == BUS_CTL_FENDER_LIGHTS_OFF);

        /* Unknown and garbage: NO_MATCH. "headlights on" is
         * NO_MATCH on purpose - the command set has no
         * headlight override for it to land on. */
        CHECK(voice_parse("headlights on", &r) == -1);
        CHECK(r.intent == VOICE_INTENT_NONE);
        CHECK(voice_parse("open the pod bay doors", &r) == -1);
        CHECK(voice_parse("", &r) == -1);
        CHECK(voice_parse("set temperature to warm", &r) == -1);
        CHECK(voice_parse(NULL, &r) == -1);

        /* The mapping function and the parser can never
         * disagree: every intent in the set lands on a real
         * command and has a name. */
        for (i = 1; i < (int)VOICE_INTENT_COUNT; i++) {
            CHECK(voice_intent_control_cmd((voice_intent_t)i) > 0);
            CHECK(voice_intent_name((voice_intent_t)i) != NULL);
        }
        CHECK(voice_intent_control_cmd(VOICE_INTENT_NONE) == -1);
        CHECK(strcmp(voice_intent_name(VOICE_INTENT_HAZARDS_ON),
                     "HAZARDS_ON") == 0);
        CHECK(strcmp(voice_intent_name(VOICE_INTENT_NONE),
                     "NONE") == 0);
    }

    printf("test_contracts: %d checks, %d failures\n", checks, failures);
    if (failures == 0) {
        printf("ALL TESTS PASSED\n");
        return 0;
    }
    return 1;
}
