/*
 * test_sim.c - host tests for the vehicle-state model and the
 * simulator engine.
 *
 * These tests guard the design's load-bearing claims:
 *  - a healthy car produces no codes and no events;
 *  - faults mature pending -> stored by the documented rule;
 *  - the automations answer their sensors (wipers, dim,
 *    headlights with hysteresis, locator);
 *  - a shock raises exactly one event, and the only events the
 *    engine ever emits are the two named pushes - tamper and
 *    airbag deployment; diagnostics are pull, never push;
 *  - proximity without the authorized key does nothing;
 *  - the manual controls (chunk 4b) do exactly their one job:
 *    locator off kills the blink and it stays killed while the
 *    owner stays inside, hazards and locator never touch each
 *    other, and HVAC mode, setpoint, and fan are independent;
 *  - same seed, same run: the hash says so.
 */
#include "vehicle_state.h"
#include "sim_engine.h"
#include "dtc_defs.h"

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

/* Drain the outbox; returns how many events came out. If types is
 * non-NULL it receives each event's type (up to types_max). */
static int drain_events(vehicle_state_t *s, vs_event_type_t *types,
                        int types_max)
{
    vs_event_t ev;
    int n = 0;

    while (vs_event_poll(s, &ev) == 0) {
        if (types != NULL && n < types_max) {
            types[n] = ev.type;
        }
        n++;
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* The DTC sets and the promotion rule, unit-level                     */
/* ------------------------------------------------------------------ */

static void test_dtc_sets(void)
{
    vehicle_state_t s;

    vs_init(&s);

    CHECK(vs_dtc_set_add(&s.stored, "P0301") == 0);
    CHECK(vs_dtc_set_contains(&s.stored, "P0301") == 1);
    CHECK(vs_dtc_set_add(&s.stored, "P0301") == 1);   /* duplicate */
    CHECK(vs_dtc_set_add(&s.stored, "p0171") == 0);   /* canonicalized */
    CHECK(vs_dtc_set_contains(&s.stored, "P0171") == 1);
    CHECK(vs_dtc_set_add(&s.stored, "XYZ") == -1);    /* malformed */
    CHECK(vs_dtc_set_contains(&s.stored, "XYZ") == 0);
    CHECK(vs_dtc_set_contains(&s.stored, "P0420") == 0);
    CHECK(vs_dtc_set_remove(&s.stored, "P0301") == 0);
    CHECK(vs_dtc_set_contains(&s.stored, "P0301") == 0);
    CHECK(vs_dtc_set_remove(&s.stored, "P0301") == 1); /* already gone */

    CHECK(vs_dtc_set_add(&s.permanent, "P0420") == 0);
    CHECK(vs_dtc_set_contains(&s.permanent, "P0420") == 1);
}

static void test_promotion_rule(void)
{
    vehicle_state_t s;

    /* Seen once: pending. Seen on the next consecutive tick: stored. */
    vs_init(&s);
    CHECK(vs_fault_raise(&s, "P0301") == 0);
    CHECK(vs_dtc_set_contains(&s.pending, "P0301") == 1);
    CHECK(vs_dtc_set_contains(&s.stored, "P0301") == 0);
    vs_tick_end(&s);
    CHECK(vs_fault_raise(&s, "P0301") == 2);          /* promoted */
    CHECK(vs_dtc_set_contains(&s.stored, "P0301") == 1);
    CHECK(vs_dtc_set_contains(&s.pending, "P0301") == 0);
    vs_tick_end(&s);
    CHECK(vs_fault_raise(&s, "P0301") == 1);          /* already stored */

    /* Not seen on the next tick: the pending fault never matures. */
    vs_init(&s);
    CHECK(vs_fault_raise(&s, "P0171") == 0);
    vs_tick_end(&s);
    vs_tick_end(&s);                                  /* a silent tick */
    CHECK(vs_dtc_set_contains(&s.pending, "P0171") == 0);
    CHECK(vs_dtc_set_contains(&s.stored, "P0171") == 0);
    CHECK(vs_fault_raise(&s, "P0171") == 0);          /* starts over */
    CHECK(vs_dtc_set_contains(&s.pending, "P0171") == 1);
    CHECK(vs_dtc_set_contains(&s.stored, "P0171") == 0);

    /* Scan-tool clear reaches pending and stored, never permanent. */
    vs_init(&s);
    vs_fault_raise(&s, "P0442");
    CHECK(vs_fault_clear(&s, "P0442") == 0);
    CHECK(vs_dtc_set_contains(&s.pending, "P0442") == 0);
    CHECK(vs_fault_clear(&s, "P0442") == 1);
    vs_dtc_set_add(&s.permanent, "P0420");
    vs_fault_raise(&s, "P0420");
    vs_tick_end(&s);
    vs_fault_raise(&s, "P0420");                      /* now stored too */
    CHECK(vs_fault_clear(&s, "P0420") == 0);
    CHECK(vs_dtc_set_contains(&s.stored, "P0420") == 0);
    CHECK(vs_dtc_set_contains(&s.permanent, "P0420") == 1);

    CHECK(vs_fault_raise(&s, "XYZ") == -1);
    CHECK(vs_fault_clear(&s, "XYZ") == -1);
}

/* ------------------------------------------------------------------ */
/* Scenarios                                                           */
/* ------------------------------------------------------------------ */

static void test_healthy(void)
{
    sim_engine_t e;
    int locator_seen = 0;
    int i;

    sim_init(&e, 1234u, SCN_HEALTHY);
    for (i = 0; i < 600; i++) {
        sim_tick(&e);
        if (e.state.actuators.locator_active) {
            locator_seen = 1;
        }
    }

    CHECK(e.state.stored.count == 0);
    CHECK(e.state.pending.count == 0);
    CHECK(e.state.permanent.count == 0);
    CHECK(drain_events(&e.state, NULL, 0) == 0);
    CHECK(e.state.actuators.tamper_count == 0);
    CHECK(e.state.actuators.tamper_raised == 0);
    CHECK(locator_seen == 0);
    CHECK(e.state.actuators.wipers == VS_WIPERS_OFF);
    CHECK(e.state.actuators.engine_running == 1);

    /* The drive itself is plausible: warmed up, charged, moved. */
    CHECK(e.state.live.coolant_c > 80.0);
    CHECK(e.state.live.voltage > 13.5 && e.state.live.voltage < 14.7);
    CHECK(e.state.live.fuel_level_pct < 68.0);
    CHECK(e.state.live.fuel_level_pct > 60.0);
    CHECK(e.state.live.odometer_km > 5.0);
}

static void test_misfire(void)
{
    sim_engine_t e;
    int saw_pending_first = 0;
    int i;
    char line[512];
    const dtc_def_t *def;

    sim_init(&e, 555u, SCN_MISFIRE);
    for (i = 0; i < 300 && !saw_pending_first; i++) {
        sim_tick(&e);
        if (vs_dtc_set_contains(&e.state.pending, "P0301")) {
            /* First sighting must be pending only - not stored. */
            CHECK(vs_dtc_set_contains(&e.state.stored, "P0301") == 0);
            saw_pending_first = 1;
        }
    }
    CHECK(saw_pending_first == 1);

    /* One more tick of the same fault: it matures to stored. */
    sim_tick(&e);
    CHECK(vs_dtc_set_contains(&e.state.stored, "P0301") == 1);
    CHECK(vs_dtc_set_contains(&e.state.pending, "P0301") == 0);

    /* And the code renders through the definitions layer. */
    def = dtc_lookup("P0301");
    CHECK(def != NULL);
    CHECK(def->severity == DTC_SEV_SERIOUS);
    dtc_format(line, sizeof(line), "P0301");
    CHECK_STR_CONTAINS(line, "Cylinder 1 is misfiring");
    CHECK_STR_CONTAINS(line, "SERIOUS");
}

static void test_lean(void)
{
    sim_engine_t lean;
    sim_engine_t healthy;
    double pressure_before;

    sim_init(&lean, 777u, SCN_LEAN);
    sim_run(&lean, 40u);                     /* drift has not begun */
    pressure_before = lean.state.live.fuel_pressure_kpa;
    CHECK(pressure_before > 320.0);

    sim_run(&lean, 260u);
    CHECK(vs_dtc_set_contains(&lean.state.stored, "P0171") == 1);

    /* The drift is visible in live data, not just in the code:
     * rail pressure sagged hard... */
    CHECK(lean.state.live.fuel_pressure_kpa < pressure_before - 60.0);

    /* ...and the throttle opened up to compensate, against a
     * healthy car on the same seed at the same point in the trip. */
    sim_init(&healthy, 777u, SCN_HEALTHY);
    sim_run(&healthy, 300u);
    CHECK(lean.state.live.throttle_pct >
          healthy.state.live.throttle_pct + 5.0);
}

static void test_rain_and_dusk(void)
{
    sim_engine_t rain;
    sim_engine_t dusk;

    sim_init(&rain, 42u, SCN_RAIN);
    sim_run(&rain, 120u);
    CHECK(rain.state.sensors.moisture_pct == 88);
    CHECK(rain.state.actuators.wipers == VS_WIPERS_HIGH);

    sim_init(&dusk, 42u, SCN_DUSK);
    sim_run(&dusk, 5u);
    CHECK(dusk.state.actuators.dash_dim_pct == 0);   /* still daylight */
    CHECK(dusk.state.actuators.headlights_on == 0);
    sim_run(&dusk, 115u);
    CHECK(dusk.state.sensors.ambient_light_lux < 40.0);
    CHECK(dusk.state.actuators.dash_dim_pct >= 90);
    CHECK(dusk.state.actuators.headlights_on == 1);  /* dark: lights on */
}

static void test_headlights(void)
{
    vehicle_state_t s;

    /* Power-on default: the parked state is a bright morning
     * (750 lux) and the lights are off, and stay off. */
    vs_init(&s);
    CHECK(s.actuators.headlights_on == 0);
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 0);

    /* Falling light: still off just above the on-threshold,
     * on at it. */
    s.sensors.ambient_light_lux = 61.0;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 0);
    s.sensors.ambient_light_lux = VS_HEADLIGHT_LUX_ON;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 1);
    s.sensors.ambient_light_lux = 15.0;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 1);

    /* Hysteresis, rising: between the thresholds the state
     * holds - back up to streetlight brightness and the lights
     * stay on until the off-threshold itself. */
    s.sensors.ambient_light_lux = 90.0;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 1);
    s.sensors.ambient_light_lux = 119.0;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 1);
    s.sensors.ambient_light_lux = VS_HEADLIGHT_LUX_OFF;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 0);

    /* Hysteresis, falling again: the same in-between light now
     * holds them OFF. Same lux, different answer - the state
     * is the memory, which is the whole point of two
     * thresholds. */
    s.sensors.ambient_light_lux = 90.0;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 0);
    s.sensors.ambient_light_lux = 750.0;
    vs_automations_run(&s);
    CHECK(s.actuators.headlights_on == 0);
}

static void test_shock(void)
{
    sim_engine_t e;
    vs_event_t ev;

    sim_init(&e, 99u, SCN_SHOCK);
    sim_run(&e, 200u);          /* covers the hit AND the soft bump */

    CHECK(e.state.actuators.tamper_count == 1);
    CHECK(e.state.actuators.tamper_raised == 1);
    /* A 4.2 hit is a break-in attempt, not a crash: the
     * airbags stay OK through the whole scenario. */
    CHECK(e.state.actuators.airbags_status == VS_AIRBAGS_OK);
    CHECK(e.state.actuators.airbag_fault_lamp == 0);
    CHECK(e.state.actuators.airbag_deploy_count == 0);
    CHECK(vs_event_count(&e.state) == 1);
    CHECK(vs_event_poll(&e.state, &ev) == 0);
    CHECK(ev.type == VS_EVENT_TAMPER);
    CHECK(ev.shock_mag > 4.0);
    CHECK(strcmp(vs_event_type_name(ev.type), "TAMPER") == 0);
    CHECK(vs_event_poll(&e.state, &ev) == -1);        /* exactly one */

    /* Acknowledging clears the flag, not the history. */
    vs_tamper_ack(&e.state);
    CHECK(e.state.actuators.tamper_raised == 0);
    CHECK(e.state.actuators.tamper_count == 1);
}

static void test_only_two_pushes_ever(void)
{
    int id;

    for (id = 0; id < (int)SCN_COUNT; id++) {
        sim_engine_t e;
        vs_event_type_t types[16];
        int n;
        int i;

        sim_init(&e, 7u, (sim_scenario_id_t)id);
        sim_run(&e, 400u);
        n = drain_events(&e.state, types, 16);
        /* Every event ever emitted is one of the two named
         * pushes - tamper or airbag deployment. Nothing else
         * may ever come out of the outbox. */
        for (i = 0; i < n && i < 16; i++) {
            CHECK(types[i] == VS_EVENT_TAMPER ||
                  types[i] == VS_EVENT_AIRBAG_DEPLOYED);
        }
        /* And only their own scenarios produce any. */
        if (id == (int)SCN_SHOCK) {
            CHECK(n == 1);
            CHECK(types[0] == VS_EVENT_TAMPER);
        } else if (id == (int)SCN_CRASH) {
            CHECK(n == 1);
            CHECK(types[0] == VS_EVENT_AIRBAG_DEPLOYED);
        } else {
            CHECK(n == 0);
        }
    }
}

static void test_proximity_with_key(void)
{
    sim_engine_t e;
    int episodes = 0;
    int active_ticks = 0;
    int was_active = 0;
    double min_dist = 1e9;
    int i;

    sim_init(&e, 2024u, SCN_PROXIMITY);      /* key present by default */
    for (i = 0; i < 300; i++) {
        int active;

        sim_tick(&e);
        if (e.state.sensors.owner_distance_ft < min_dist) {
            min_dist = e.state.sensors.owner_distance_ft;
        }
        active = e.state.actuators.locator_active;
        if (active && !was_active) {
            episodes++;
        }
        if (active) {
            active_ticks++;
        }
        was_active = active;

        /* Well after the blink, the owner is still at the car -
         * and it must NOT have retriggered. */
        if (i == 100) {
            CHECK(e.state.sensors.owner_distance_ft < 50.0);
            CHECK(e.state.actuators.locator_active == 0);
        }
    }

    CHECK(min_dist <= 50.0);                 /* the walk got inside */
    CHECK(episodes == 1);                    /* one blink, edge-fired */
    CHECK(active_ticks >= 20 && active_ticks <= 30);
    CHECK(e.state.actuators.locator_active == 0);
}

static void test_proximity_without_key(void)
{
    sim_engine_t e;
    int active_seen = 0;
    double min_dist = 1e9;
    int i;

    sim_init(&e, 2024u, SCN_PROXIMITY);
    sim_set_owner_key(&e, 0);                /* a stranger's phone */
    for (i = 0; i < 300; i++) {
        sim_tick(&e);
        if (e.state.sensors.owner_distance_ft < min_dist) {
            min_dist = e.state.sensors.owner_distance_ft;
        }
        if (e.state.actuators.locator_active) {
            active_seen = 1;
        }
    }

    /* The walk still happened - proximity alone changed nothing. */
    CHECK(min_dist <= 50.0);
    CHECK(active_seen == 0);
}

/* ------------------------------------------------------------------ */
/* Manual controls (chunk 4b) - the commands land on the state         */
/* through the vs_* functions, the same ones the resource              */
/* manager will call when a SEND_COMMAND arrives.                      */
/* ------------------------------------------------------------------ */

static void test_locator_manual_controls(void)
{
    vehicle_state_t s;
    int i;

    /* Proximity fires the blink; LOCATOR_OFF kills it mid-run,
     * and it stays dead while the owner stays inside - the
     * firing consumed the edge, so there is nothing to re-fire. */
    vs_init(&s);
    s.sensors.owner_key_present = 1;
    s.sensors.owner_distance_ft = 30.0;
    vs_automations_run(&s);
    CHECK(s.actuators.locator_active == 1);
    for (i = 0; i < 4; i++) {           /* ~5 seconds in, total */
        vs_automations_run(&s);
    }
    CHECK(s.actuators.locator_active == 1);
    CHECK(s.actuators.locator_seconds_left ==
          VS_LOCATOR_BLINK_SECONDS - 5);
    vs_locator_off(&s);
    CHECK(s.actuators.locator_active == 0);
    CHECK(s.actuators.locator_seconds_left == 0);
    /* The rest of the original window and beyond, owner still
     * standing at the car: no re-fire, ever. */
    for (i = 0; i < VS_LOCATOR_BLINK_SECONDS + 5; i++) {
        vs_automations_run(&s);
        CHECK(s.actuators.locator_active == 0);
        CHECK(s.actuators.locator_seconds_left == 0);
    }
    /* OFF with nothing running: a harmless no-op. */
    vs_locator_off(&s);
    CHECK(s.actuators.locator_active == 0);
    CHECK(s.actuators.locator_seconds_left == 0);

    /* Leaving re-arms; coming back fires again - the manual
     * off did not break the edge. */
    s.sensors.owner_distance_ft = 200.0;
    vs_automations_run(&s);
    CHECK(s.actuators.locator_active == 0);
    s.sensors.owner_distance_ft = 30.0;
    vs_automations_run(&s);
    CHECK(s.actuators.locator_active == 1);

    /* OFF also stops a blink the owner started by command. */
    vs_locator_off(&s);
    vs_locator_ping(&s);
    CHECK(s.actuators.locator_active == 1);
    vs_locator_off(&s);
    CHECK(s.actuators.locator_active == 0);
    CHECK(s.actuators.locator_seconds_left == 0);

    /* PING starts a blink from anywhere - no key, no radius -
     * and the timer still ends it naturally. */
    vs_init(&s);
    CHECK(s.actuators.locator_active == 0);
    vs_locator_ping(&s);
    CHECK(s.actuators.locator_active == 1);
    CHECK(s.actuators.locator_seconds_left == VS_LOCATOR_BLINK_SECONDS);
    for (i = 0; i < VS_LOCATOR_BLINK_SECONDS - 1; i++) {
        vs_automations_run(&s);
    }
    CHECK(s.actuators.locator_active == 1);
    vs_automations_run(&s);
    CHECK(s.actuators.locator_active == 0);
    CHECK(s.actuators.locator_seconds_left == 0);
}

static void test_hazards_hvac(void)
{
    vehicle_state_t s;
    int i;

    vs_init(&s);
    CHECK(s.actuators.hazards_active == 0);
    CHECK(s.actuators.hvac_mode == VS_HVAC_OFF);
    CHECK(s.actuators.hvac_fan_pct == 0);
    CHECK(s.actuators.climate_setpoint_c == 21.0);

    /* Hazards: manual only. On stays on across automation
     * runs, and turning them on moves nothing else. */
    vs_hazards_set(&s, 1);
    CHECK(s.actuators.hazards_active == 1);
    for (i = 0; i < 10; i++) {
        vs_automations_run(&s);
    }
    CHECK(s.actuators.hazards_active == 1);
    CHECK(s.actuators.locator_active == 0);

    /* Independence, both directions: the hazards neither start
     * nor stop a locator blink, and the locator controls never
     * touch the hazards. Separate lamps, separate state. */
    vs_locator_ping(&s);
    CHECK(s.actuators.locator_active == 1);
    vs_hazards_set(&s, 0);
    CHECK(s.actuators.hazards_active == 0);
    CHECK(s.actuators.locator_active == 1);
    CHECK(s.actuators.locator_seconds_left == VS_LOCATOR_BLINK_SECONDS);
    vs_hazards_set(&s, 1);
    vs_locator_off(&s);
    CHECK(s.actuators.locator_active == 0);
    CHECK(s.actuators.hazards_active == 1);
    vs_hazards_set(&s, 0);
    CHECK(s.actuators.hazards_active == 0);

    /* HVAC: the mode is its own control. Setpoint and fan are
     * separate state and survive every mode change; the mode
     * survives theirs. */
    vs_hvac_set_mode(&s, VS_HVAC_HEAT);
    CHECK(s.actuators.hvac_mode == VS_HVAC_HEAT);
    CHECK(s.actuators.climate_setpoint_c == 21.0);
    CHECK(s.actuators.hvac_fan_pct == 0);
    CHECK(vs_hvac_set_fan(&s, 60) == 0);
    CHECK(s.actuators.hvac_fan_pct == 60);
    vs_hvac_set_mode(&s, VS_HVAC_AC);
    CHECK(s.actuators.hvac_mode == VS_HVAC_AC);
    CHECK(s.actuators.hvac_fan_pct == 60);
    CHECK(s.actuators.climate_setpoint_c == 21.0);
    s.actuators.climate_setpoint_c = 23.5;  /* a CLIMATE_SET lands */
    vs_hvac_set_mode(&s, VS_HVAC_OFF);
    CHECK(s.actuators.hvac_mode == VS_HVAC_OFF);
    CHECK(s.actuators.climate_setpoint_c == 23.5);
    CHECK(s.actuators.hvac_fan_pct == 60);

    /* Fan range rule: 0 and 100 are legal; anything outside is
     * rejected and the level does not move - never clamped. */
    CHECK(vs_hvac_set_fan(&s, 0) == 0);
    CHECK(s.actuators.hvac_fan_pct == 0);
    CHECK(vs_hvac_set_fan(&s, 100) == 0);
    CHECK(s.actuators.hvac_fan_pct == 100);
    CHECK(vs_hvac_set_fan(&s, 101) == -1);
    CHECK(s.actuators.hvac_fan_pct == 100);
    CHECK(vs_hvac_set_fan(&s, -1) == -1);
    CHECK(s.actuators.hvac_fan_pct == 100);
}

/* ------------------------------------------------------------------ */
/* The 2026-11-22 feature set: airbags, fender lights, leveling,       */
/* fuel economy, rear tint, GPS hazards, radar.                        */
/* ------------------------------------------------------------------ */

static void test_airbags(void)
{
    vehicle_state_t s;
    vs_event_t ev;

    /* Below crash grade: the 4.2-class hit is tamper only. */
    vs_init(&s);
    s.sensors.shock_mag = 4.2;
    s.sensors.shock_pending = 1;
    vs_automations_run(&s);
    CHECK(s.actuators.airbags_status == VS_AIRBAGS_OK);
    CHECK(s.actuators.airbag_fault_lamp == 0);
    CHECK(s.actuators.tamper_count == 1);
    CHECK(vs_event_count(&s) == 1);

    /* Crash grade: deployed, counted, one event of the second
     * kind - and NO tamper out of the same hit. */
    vs_init(&s);
    s.sensors.shock_mag = 8.5;
    s.sensors.shock_pending = 1;
    vs_automations_run(&s);
    CHECK(s.actuators.airbags_status == VS_AIRBAGS_DEPLOYED);
    CHECK(s.actuators.airbag_fault_lamp == 1);
    CHECK(s.actuators.airbag_deploy_count == 1);
    CHECK(s.actuators.tamper_count == 0);
    CHECK(s.actuators.tamper_raised == 0);
    CHECK(vs_event_count(&s) == 1);
    CHECK(vs_event_poll(&s, &ev) == 0);
    CHECK(ev.type == VS_EVENT_AIRBAG_DEPLOYED);
    CHECK(strcmp(vs_event_type_name(ev.type),
                 "AIRBAG_DEPLOYED") == 0);

    /* Latched: a second crash-grade hit does not recount or
     * re-emit; the status is the car's until serviced. */
    s.sensors.shock_mag = 9.0;
    s.sensors.shock_pending = 1;
    vs_automations_run(&s);
    CHECK(s.actuators.airbags_status == VS_AIRBAGS_DEPLOYED);
    CHECK(s.actuators.airbag_deploy_count == 1);
    CHECK(vs_event_count(&s) == 0);

    /* The SRS module fault input: FAULT and the lamp, no
     * event, and it clears when the module reports healthy. */
    vs_init(&s);
    s.sensors.srs_fault = 1;
    vs_automations_run(&s);
    CHECK(s.actuators.airbags_status == VS_AIRBAGS_FAULT);
    CHECK(s.actuators.airbag_fault_lamp == 1);
    CHECK(vs_event_count(&s) == 0);
    s.sensors.srs_fault = 0;
    vs_automations_run(&s);
    CHECK(s.actuators.airbags_status == VS_AIRBAGS_OK);
    CHECK(s.actuators.airbag_fault_lamp == 0);
}

static void test_crash_scenario(void)
{
    sim_engine_t e;
    vs_event_t ev;

    sim_init(&e, 99u, SCN_CRASH);
    sim_run(&e, 200u);          /* the crash AND the soft bump */

    CHECK(e.state.actuators.airbags_status == VS_AIRBAGS_DEPLOYED);
    CHECK(e.state.actuators.airbag_deploy_count == 1);
    CHECK(e.state.actuators.airbag_fault_lamp == 1);
    CHECK(e.state.actuators.tamper_count == 0);
    CHECK(e.state.actuators.tamper_raised == 0);
    CHECK(vs_event_count(&e.state) == 1);
    CHECK(vs_event_poll(&e.state, &ev) == 0);
    CHECK(ev.type == VS_EVENT_AIRBAG_DEPLOYED);
    CHECK(ev.shock_mag > 8.0);
    CHECK(vs_event_poll(&e.state, &ev) == -1);        /* exactly one */
}

static void test_fender_lights(void)
{
    vehicle_state_t s;

    vs_init(&s);
    CHECK(s.actuators.fender_lights_on == 0);
    CHECK(s.actuators.fender_override == VS_FENDER_FOLLOW);

    /* Daylight + hazards: the coupling needs darkness. */
    s.sensors.ambient_light_lux = 750.0;
    vs_hazards_set(&s, 1);
    vs_automations_run(&s);
    CHECK(s.actuators.fender_lights_on == 0);

    /* Dark + hazards: the work lights come on with them. */
    s.sensors.ambient_light_lux = 30.0;
    vs_automations_run(&s);
    CHECK(s.actuators.fender_lights_on == 1);

    /* A manual OFF holds against the coupling... */
    vs_fender_lights_set(&s, 0);
    CHECK(s.actuators.fender_lights_on == 0);
    CHECK(s.actuators.fender_override == VS_FENDER_FORCE_OFF);
    vs_automations_run(&s);
    CHECK(s.actuators.fender_lights_on == 0);

    /* ...until the hazards cycle off, which hands control
     * back to the coupling. */
    vs_hazards_set(&s, 0);
    CHECK(s.actuators.fender_override == VS_FENDER_FOLLOW);
    vs_automations_run(&s);
    CHECK(s.actuators.fender_lights_on == 0);
    vs_hazards_set(&s, 1);
    vs_automations_run(&s);
    CHECK(s.actuators.fender_lights_on == 1);   /* coupling again */

    /* Manual ON stands alone: daylight, hazards off, and it
     * holds across automation runs. */
    vs_hazards_set(&s, 0);
    s.sensors.ambient_light_lux = 750.0;
    vs_fender_lights_set(&s, 1);
    CHECK(s.actuators.fender_lights_on == 1);
    CHECK(s.actuators.fender_override == VS_FENDER_FORCE_ON);
    vs_automations_run(&s);
    CHECK(s.actuators.fender_lights_on == 1);
    vs_fender_lights_set(&s, 0);
    CHECK(s.actuators.fender_lights_on == 0);
}

static void test_leveling(void)
{
    vehicle_state_t s;
    int i;

    /* Level ground: servos at neutral, at_level set, and
     * repeated runs do not hunt. */
    vs_init(&s);
    CHECK(s.actuators.at_level == 1);
    CHECK(s.actuators.servo_fl_pct == VS_SERVO_NEUTRAL_PCT);
    vs_automations_run(&s);
    CHECK(s.actuators.servo_fl_pct == VS_SERVO_NEUTRAL_PCT);
    CHECK(s.actuators.servo_rr_pct == VS_SERVO_NEUTRAL_PCT);
    CHECK(s.actuators.at_level == 1);

    /* Nose up (positive pitch): the front servos come DOWN and
     * the rears go UP - the stance works against the slope. */
    vs_init(&s);
    s.sensors.veh_pitch_deg = 3.0;
    vs_automations_run(&s);
    CHECK(s.actuators.servo_fl_pct < VS_SERVO_NEUTRAL_PCT);
    CHECK(s.actuators.servo_fr_pct < VS_SERVO_NEUTRAL_PCT);
    CHECK(s.actuators.servo_rl_pct > VS_SERVO_NEUTRAL_PCT);
    CHECK(s.actuators.servo_rr_pct > VS_SERVO_NEUTRAL_PCT);
    CHECK(s.actuators.at_level == 0);

    /* Right side down (positive roll): the right servos rise
     * relative to the left. */
    vs_init(&s);
    s.sensors.veh_roll_deg = 2.0;
    vs_automations_run(&s);
    CHECK(s.actuators.servo_fr_pct > s.actuators.servo_fl_pct);
    CHECK(s.actuators.servo_rr_pct > s.actuators.servo_rl_pct);

    /* Deadband: a preset stance inside +-0.5 deg is left
     * exactly where it was. */
    vs_init(&s);
    s.actuators.servo_fl_pct = 40.0;
    s.actuators.servo_rr_pct = 62.0;
    s.sensors.veh_pitch_deg = 0.4;
    s.sensors.veh_roll_deg = -0.3;
    vs_automations_run(&s);
    CHECK(s.actuators.servo_fl_pct == 40.0);
    CHECK(s.actuators.servo_rr_pct == 62.0);
    CHECK(s.actuators.at_level == 1);

    /* Clamp: a brutal pitch walks the servos to their travel
     * ends and no further. */
    vs_init(&s);
    s.sensors.veh_pitch_deg = 30.0;
    for (i = 0; i < 30; i++) {
        vs_automations_run(&s);
    }
    CHECK(s.actuators.servo_fl_pct == 0.0);
    CHECK(s.actuators.servo_fr_pct == 0.0);
    CHECK(s.actuators.servo_rl_pct == 100.0);
    CHECK(s.actuators.servo_rr_pct == 100.0);
    CHECK(s.actuators.at_level == 0);
}

static void test_slope_scenario(void)
{
    sim_engine_t e;

    sim_init(&e, 42u, SCN_SLOPE);
    /* Starts off level, servos at neutral... */
    sim_tick(&e);
    CHECK(e.state.actuators.at_level == 0);
    /* ...and the loop closes: the stance answers, the
     * measured slope falls into the deadband, and it holds. */
    sim_run(&e, 200u);
    CHECK(e.state.actuators.at_level == 1);
    CHECK(e.state.sensors.veh_pitch_deg <= VS_LEVEL_DEADBAND_DEG);
    CHECK(e.state.sensors.veh_pitch_deg >= -VS_LEVEL_DEADBAND_DEG);
    CHECK(e.state.sensors.veh_roll_deg <= VS_LEVEL_DEADBAND_DEG);
    CHECK(e.state.sensors.veh_roll_deg >= -VS_LEVEL_DEADBAND_DEG);
    /* The rear stance stands higher than the front - that is
     * what leveled a nose-up slope. */
    CHECK(e.state.actuators.servo_rl_pct > e.state.actuators.servo_fl_pct);
}

static int near(double a, double b, double tol)
{
    double d = a - b;

    if (d < 0.0) {
        d = -d;
    }
    return d <= tol;
}

static void test_fuel_economy(void)
{
    vehicle_state_t s;
    int i;

    /* 60 mph burning 2 US gal/h is exactly 30.0 mpg.
     * 60 mph = 96.56064 km/h; 2 gal/h = 7.570823568 L/h. */
    vs_init(&s);
    s.live.speed_kmh = 96.56064;
    s.live.fuel_rate_lph = 7.570823568;
    vs_automations_run(&s);
    CHECK(near(s.actuators.fuel_economy_mpg, 30.0, 0.05));

    /* Parked, engine burning fuel: the documented value is
     * 0.0 - no divide by zero, no infinity on the dash. */
    vs_init(&s);
    s.live.speed_kmh = 0.0;
    s.live.fuel_rate_lph = 0.8;
    vs_automations_run(&s);
    CHECK(s.actuators.fuel_economy_mpg == 0.0);

    /* Trip accumulation: 60 ticks (seconds) at that cruise is
     * one mile on 1/30 of a gallon - 1.609344 km on
     * 0.12618039 L, averaging the same 30 mpg. */
    vs_init(&s);
    s.live.speed_kmh = 96.56064;
    s.live.fuel_rate_lph = 7.570823568;
    for (i = 0; i < 60; i++) {
        vs_automations_run(&s);
    }
    CHECK(near(s.actuators.trip_distance_km, 1.609344, 0.001));
    CHECK(near(s.actuators.trip_fuel_used_l, 0.12618039, 0.0005));
    CHECK(near(s.actuators.trip_economy_mpg, 30.0, 0.1));

    /* Reset zeroes the trip; the instant readout is live
     * state, not trip state, and is untouched. */
    vs_trip_reset(&s);
    CHECK(s.actuators.trip_distance_km == 0.0);
    CHECK(s.actuators.trip_fuel_used_l == 0.0);
    CHECK(s.actuators.trip_economy_mpg == 0.0);
    CHECK(near(s.actuators.fuel_economy_mpg, 30.0, 0.05));
}

static void test_tint(void)
{
    vehicle_state_t s;

    /* The auto function across its band: clear in the dim
     * band and at the start line, half at the midpoint, full
     * at the glare line and beyond. */
    vs_init(&s);
    CHECK(s.actuators.rear_tint_auto == 1);
    CHECK(s.actuators.rear_tint_pct == 0);
    s.sensors.ambient_light_lux = 400.0;
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 0);
    s.sensors.ambient_light_lux = VS_TINT_LUX_START;
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 0);
    s.sensors.ambient_light_lux = 1650.0;    /* the midpoint */
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 50);
    s.sensors.ambient_light_lux = VS_TINT_LUX_FULL;
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 100);
    s.sensors.ambient_light_lux = 3000.0;
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 100);
    /* Darkness clears it again. */
    s.sensors.ambient_light_lux = 15.0;
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 0);

    /* A manual level holds against the auto rule, in both
     * directions... */
    s.sensors.ambient_light_lux = 3000.0;
    CHECK(vs_rear_tint_set(&s, 20) == 0);
    CHECK(s.actuators.rear_tint_pct == 20);
    CHECK(s.actuators.rear_tint_auto == 0);
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 20);
    s.sensors.ambient_light_lux = 15.0;
    CHECK(vs_rear_tint_set(&s, 80) == 0);
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 80);

    /* ...until AUTO is reselected; then the function owns it
     * again. */
    vs_rear_tint_set_auto(&s);
    CHECK(s.actuators.rear_tint_auto == 1);
    vs_automations_run(&s);
    CHECK(s.actuators.rear_tint_pct == 0);

    /* Range rule, same as the fan: rejected, never clamped. */
    CHECK(vs_rear_tint_set(&s, 101) == -1);
    CHECK(vs_rear_tint_set(&s, -1) == -1);
    CHECK(s.actuators.rear_tint_pct == 0);
    CHECK(s.actuators.rear_tint_auto == 1);
}

static void test_glare_scenario(void)
{
    sim_engine_t e;
    int saw_full_tint = 0;
    int i;

    sim_init(&e, 42u, SCN_GLARE);
    for (i = 0; i < 200; i++) {
        sim_tick(&e);
        if (e.state.actuators.rear_tint_pct == 100) {
            saw_full_tint = 1;
        }
    }
    /* The glare drove the tint to full mid-run... */
    CHECK(saw_full_tint == 1);
    /* ...and the fall into dusk let it clear. */
    CHECK(e.state.sensors.ambient_light_lux == 100.0);
    CHECK(e.state.actuators.rear_tint_pct == 0);
}

static void test_hazards(void)
{
    vehicle_state_t s;

    /* Distance math against a known pair: 0.001 degrees of
     * latitude is 111.19 m of meridian, anywhere on earth. */
    CHECK(near(vs_distance_m(45.0, -93.0, 45.001, -93.0),
               111.19, 1.5));
    CHECK(vs_distance_m(45.0, -93.0, 45.0, -93.0) == 0.0);
    CHECK(strcmp(vs_hazard_kind_name(VS_HAZARD_POTHOLE),
                 "POTHOLE") == 0);
    CHECK(strcmp(vs_hazard_kind_name(VS_HAZARD_ROADWORK),
                 "ROADWORK") == 0);

    /* Loading discipline: bad reports are refused, and the
     * table has a hard capacity. */
    vs_init(&s);
    CHECK(vs_hazard_add(&s, VS_HAZARD_POTHOLE, 0, 45.0, -93.0,
                        10.0) == -1);
    CHECK(vs_hazard_add(&s, VS_HAZARD_POTHOLE, 4, 45.0, -93.0,
                        10.0) == -1);
    CHECK(vs_hazard_add(&s, VS_HAZARD_POTHOLE, 2, 45.0, -93.0,
                        -5.0) == -1);
    CHECK(s.hazard_count == 0);

    /* Nearest of several wins, with kind and severity riding
     * the readout. Car at 45.0, -93.0: the bad tar is ~300 m
     * north, the pothole ~450 m. */
    s.sensors.gps_lat_deg = 45.0;
    s.sensors.gps_lon_deg = -93.0;
    CHECK(vs_hazard_add(&s, VS_HAZARD_POTHOLE, 2, 45.004047,
                        -93.0, 10.0) == 0);
    CHECK(vs_hazard_add(&s, VS_HAZARD_BAD_TAR, 1, 45.002698,
                        -93.0, 5.0) == 0);
    vs_automations_run(&s);
    CHECK(s.actuators.hazard_ahead_active == 1);
    CHECK(s.actuators.hazard_ahead_kind == VS_HAZARD_BAD_TAR);
    CHECK(s.actuators.hazard_ahead_severity == 1);
    CHECK(near(s.actuators.hazard_ahead_distance_m, 300.0, 3.0));

    /* Outside the warning distance: no readout. */
    vs_init(&s);
    s.sensors.gps_lat_deg = 45.0;
    s.sensors.gps_lon_deg = -93.0;
    CHECK(vs_hazard_add(&s, VS_HAZARD_DANGEROUS, 3, 45.006,
                        -93.0, 0.0) == 0);      /* ~667 m north */
    vs_automations_run(&s);
    CHECK(s.actuators.hazard_ahead_active == 0);

    /* A hazard's own radius extends its warning zone: the
     * same centre warns when the stretch itself is wide. */
    vs_init(&s);
    s.sensors.gps_lat_deg = 45.0;
    s.sensors.gps_lon_deg = -93.0;
    CHECK(vs_hazard_add(&s, VS_HAZARD_DANGEROUS, 3, 45.006,
                        -93.0, 200.0) == 0);
    vs_automations_run(&s);
    CHECK(s.actuators.hazard_ahead_active == 1);
    CHECK(near(s.actuators.hazard_ahead_distance_m, 667.0, 5.0));

    /* Capacity: the table fills at VS_HAZARD_TABLE_MAX and
     * the next report is refused, not overwritten. */
    vs_init(&s);
    {
        int i;
        int rc = 0;

        for (i = 0; i < VS_HAZARD_TABLE_MAX; i++) {
            rc = vs_hazard_add(&s, VS_HAZARD_POTHOLE, 1,
                               45.0, -93.0, 1.0);
            CHECK(rc == 0);
        }
        CHECK(s.hazard_count == VS_HAZARD_TABLE_MAX);
        CHECK(vs_hazard_add(&s, VS_HAZARD_POTHOLE, 1,
                            45.0, -93.0, 1.0) == -2);
        CHECK(s.hazard_count == VS_HAZARD_TABLE_MAX);
    }
}

static void test_nav_scenario(void)
{
    sim_engine_t e;
    int saw_roadwork = 0;
    int saw_pothole_close = 0;
    int i;

    sim_init(&e, 42u, SCN_NAV);
    CHECK(e.state.hazard_count == 2);
    for (i = 0; i < 400; i++) {
        sim_tick(&e);
        if (e.state.actuators.hazard_ahead_active &&
            e.state.actuators.hazard_ahead_kind ==
                VS_HAZARD_ROADWORK &&
            e.state.actuators.hazard_ahead_severity == 3) {
            saw_roadwork = 1;
        }
        if (e.state.actuators.hazard_ahead_active &&
            e.state.actuators.hazard_ahead_kind ==
                VS_HAZARD_POTHOLE &&
            e.state.actuators.hazard_ahead_distance_m < 30.0) {
            saw_pothole_close = 1;
        }
    }
    /* The roadwork (nearer first) was the readout on the way
     * in; the pothole took over and was followed to its
     * closest point; by the end of the run both are behind
     * the car and the readout has cleared. */
    CHECK(saw_roadwork == 1);
    CHECK(saw_pothole_close == 1);
    CHECK(e.state.actuators.hazard_ahead_active == 0);
}

static void test_radar(void)
{
    vehicle_state_t s;

    /* No target: no readout, no warning, whatever the
     * relative-speed field holds. */
    vs_init(&s);
    CHECK(s.sensors.radar_fwd_distance_m == VS_RADAR_NO_TARGET_M);
    vs_automations_run(&s);
    CHECK(s.actuators.fwd_obstacle_active == 0);
    CHECK(s.actuators.fwd_obstacle_distance_m == VS_RADAR_NO_TARGET_M);
    CHECK(s.actuators.collision_warning == 0);

    /* In range, holding station: the readout carries the
     * range; no closing, no warning. */
    s.sensors.radar_fwd_distance_m = 42.0;
    s.sensors.radar_fwd_rel_speed_mps = 0.0;
    vs_automations_run(&s);
    CHECK(s.actuators.fwd_obstacle_active == 1);
    CHECK(s.actuators.fwd_obstacle_distance_m == 42.0);
    CHECK(s.actuators.collision_warning == 0);

    /* Closing slowly at a safe gap: TTC is 25 s - no warning. */
    s.sensors.radar_fwd_distance_m = 100.0;
    s.sensors.radar_fwd_rel_speed_mps = 4.0;
    vs_automations_run(&s);
    CHECK(s.actuators.collision_warning == 0);

    /* Closing fast: TTC 2.0 s is under the 3 s line. */
    s.sensors.radar_fwd_distance_m = 40.0;
    s.sensors.radar_fwd_rel_speed_mps = 20.0;
    vs_automations_run(&s);
    CHECK(s.actuators.collision_warning == 1);

    /* TTC boundary: exactly 3.0 s is not under the line;
     * just inside it is. */
    s.sensors.radar_fwd_distance_m = 30.0;
    s.sensors.radar_fwd_rel_speed_mps = 10.0;
    vs_automations_run(&s);
    CHECK(s.actuators.collision_warning == 0);
    s.sensors.radar_fwd_distance_m = 29.0;
    vs_automations_run(&s);
    CHECK(s.actuators.collision_warning == 1);

    /* Under the minimum gap, any closing at all warns - even
     * a creep whose TTC looks harmless. */
    s.sensors.radar_fwd_distance_m = 5.0;
    s.sensors.radar_fwd_rel_speed_mps = 0.5;
    vs_automations_run(&s);
    CHECK(s.actuators.collision_warning == 1);

    /* Opening: a negative relative speed never warns, at any
     * range. */
    s.sensors.radar_fwd_distance_m = 6.0;
    s.sensors.radar_fwd_rel_speed_mps = -3.0;
    vs_automations_run(&s);
    CHECK(s.actuators.collision_warning == 0);

    /* Beyond the readout range: inactive even while closing. */
    s.sensors.radar_fwd_distance_m = 200.0;
    s.sensors.radar_fwd_rel_speed_mps = 20.0;
    vs_automations_run(&s);
    CHECK(s.actuators.fwd_obstacle_active == 0);
    CHECK(s.actuators.collision_warning == 0);

    /* Blind spots: carried as-is, independent per side. */
    vs_init(&s);
    s.sensors.radar_blind_left = 1;
    vs_automations_run(&s);
    CHECK(s.actuators.blind_left_active == 1);
    CHECK(s.actuators.blind_right_active == 0);
    s.sensors.radar_blind_left = 0;
    s.sensors.radar_blind_right = 1;
    vs_automations_run(&s);
    CHECK(s.actuators.blind_left_active == 0);
    CHECK(s.actuators.blind_right_active == 1);
}

static void test_traffic_scenario(void)
{
    sim_engine_t e;

    sim_init(&e, 42u, SCN_TRAFFIC);
    sim_run(&e, 30u);                       /* no target yet */
    CHECK(e.state.actuators.fwd_obstacle_active == 0);
    CHECK(e.state.actuators.collision_warning == 0);

    sim_run(&e, 31u);                       /* through t=60 */
    CHECK(e.state.actuators.fwd_obstacle_active == 1);
    CHECK(near(e.state.actuators.fwd_obstacle_distance_m,
               70.0, 0.01));
    CHECK(e.state.actuators.collision_warning == 0);

    sim_run(&e, 20u);                       /* t=80: hard close */
    CHECK(e.state.actuators.collision_warning == 1);

    sim_run(&e, 10u);                       /* t=90: opening */
    CHECK(e.state.actuators.collision_warning == 0);
    CHECK(e.state.actuators.fwd_obstacle_active == 1);
    CHECK(e.state.actuators.blind_left_active == 1);
    CHECK(e.state.actuators.blind_right_active == 0);

    sim_run(&e, 10u);                       /* t=100: clear */
    CHECK(e.state.actuators.fwd_obstacle_active == 0);
    CHECK(e.state.actuators.blind_left_active == 1);
}

static void test_determinism(void)
{
    sim_engine_t a;
    sim_engine_t b;
    sim_engine_t c;
    uint32_t h_init;

    sim_init(&a, 42u, SCN_MISFIRE);
    h_init = sim_state_hash(&a);
    sim_init(&b, 42u, SCN_MISFIRE);
    sim_run(&a, 300u);
    sim_run(&b, 300u);
    CHECK(sim_state_hash(&a) == sim_state_hash(&b));
    CHECK(sim_state_hash(&a) != h_init);

    /* Seed 0 is legal and still deterministic. */
    sim_init(&a, 0u, SCN_LEAN);
    sim_init(&c, 0u, SCN_LEAN);
    sim_run(&a, 200u);
    sim_run(&c, 200u);
    CHECK(sim_state_hash(&a) == sim_state_hash(&c));
}

static void test_scenario_names(void)
{
    CHECK(strcmp(sim_scenario_name(SCN_HEALTHY), "HEALTHY") == 0);
    CHECK(strcmp(sim_scenario_name(SCN_MISFIRE), "MISFIRE") == 0);
    CHECK(strcmp(sim_scenario_name(SCN_PROXIMITY), "PROXIMITY") == 0);
    CHECK(strcmp(sim_scenario_name(SCN_CRASH), "CRASH") == 0);
    CHECK(strcmp(sim_scenario_name(SCN_SLOPE), "SLOPE") == 0);
    CHECK(strcmp(sim_scenario_name(SCN_GLARE), "GLARE") == 0);
    CHECK(strcmp(sim_scenario_name(SCN_NAV), "NAV") == 0);
    CHECK(strcmp(sim_scenario_name(SCN_TRAFFIC), "TRAFFIC") == 0);
}

int main(void)
{
    test_dtc_sets();
    test_promotion_rule();
    test_healthy();
    test_misfire();
    test_lean();
    test_rain_and_dusk();
    test_headlights();
    test_shock();
    test_only_two_pushes_ever();
    test_proximity_with_key();
    test_proximity_without_key();
    test_locator_manual_controls();
    test_hazards_hvac();
    test_airbags();
    test_crash_scenario();
    test_fender_lights();
    test_leveling();
    test_slope_scenario();
    test_fuel_economy();
    test_tint();
    test_glare_scenario();
    test_hazards();
    test_nav_scenario();
    test_radar();
    test_traffic_scenario();
    test_determinism();
    test_scenario_names();

    printf("test_sim: %d checks, %d failures\n", checks, failures);
    if (failures == 0) {
        printf("ALL TESTS PASSED\n");
        return 0;
    }
    return 1;
}
