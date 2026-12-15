/*
 * test_safety.c - host tests for the safety set (safety.h):
 * damage sensing and the diagram (build list section 9), the
 * parking-lot hit (section 10), fire suppression (section 11),
 * and the crash sequence (section 12), over the sealed witness
 * log (section 8's law).
 *
 * These tests guard the set's load-bearing claims:
 *  - a hit carries its time, side, and severity onto the
 *    diagram (orange contact, red hit) and into a sealed
 *    record; a contact never washes a hit back to orange;
 *  - the owner-tier sensor shutdown is itself witnessed, as a
 *    gap pair, and while the sensors are down nothing
 *    registers at all;
 *  - a hit while parked wakes only the struck side's cameras,
 *    and the footage rides the same sealed record as the hit;
 *  - a suppression valve fires only on direct flame heat at
 *    that valve, only the burning zone discharges, a spent
 *    valve never fires twice, and the melt dumps the tank at
 *    the melt point;
 *  - the crash sequence runs in its order and no other: the
 *    belt is untouched until the halt, whatever is happening;
 *  - the distress call arms when a sequence completes, is
 *    never dropped across a dead link (store-and-forward,
 *    retries counted), sends with the position as of the
 *    send, beacons while unacknowledged, and stops at the
 *    ack - every transition sealed in the witness log, in
 *    order;
 *  - a sealed record is history - clears, acks, and later
 *    events never reach back into it;
 *  - the safety set pushes nothing: the vehicle model's event
 *    outbox only ever carries its own two pushes.
 */
#include "safety.h"
#include "sim_engine.h"
#include "vehicle_state.h"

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

/* ------------------------------------------------------------------ */
/* A bench rig: vehicle state + safety state + one tick of feed.       */
/* Inputs reset after every run (power on, nothing else), the            */
/* way the simulator refills its feed each tick.                         */
/* ------------------------------------------------------------------ */

typedef struct {
    vehicle_state_t vs;
    safety_state_t  sf;
    safety_inputs_t in;
    /* The distress channel's bench posture, reapplied by
     * rig_run every tick (the inputs themselves reset): the
     * link stands up and no descriptor is handed in, unless
     * the test says otherwise. */
    int             link_up;
    const uint8_t  *desc;
    uint8_t         desc_len;
} rig_t;

static void rig_init(rig_t *r)
{
    vs_init(&r->vs);
    safety_init(&r->sf);
    memset(&r->in, 0, sizeof(r->in));
    r->in.power_available = 1;
    r->in.distress_link_up = 1;
    r->link_up = 1;
    r->desc = NULL;
    r->desc_len = 0;
}

static void rig_run(rig_t *r)
{
    r->in.distress_link_up = (uint8_t)(r->link_up != 0);
    r->in.vehicle_desc = r->desc;
    r->in.vehicle_desc_len = r->desc_len;
    safety_run(&r->sf, &r->vs, &r->in);
    memset(&r->in, 0, sizeof(r->in));
    r->in.power_available = 1;
    r->vs.tick++;
}

static void rig_impact(rig_t *r, safety_position_t pos, double mag)
{
    r->in.impact_mag[pos] = mag;
    r->in.impact_mask |= (1u << pos);
}

/* The newest sealed record, copied out. 1 if one exists. */
static int last_record(rig_t *r, safety_witness_t *out)
{
    size_t n = safety_witness_count(&r->sf);
    if (n == 0) {
        return 0;
    }
    return safety_witness_get(&r->sf, n - 1, out) == 0;
}

/* The first sealed record of a kind, copied out. 1 if one
 * exists. (The distress flow seals its QUEUED/SENT records on
 * the same tick a crash sequence completes, so the CRASH
 * record is no longer necessarily the log's last word.) */
static int find_record(rig_t *r, safety_witness_kind_t kind,
                       safety_witness_t *out)
{
    size_t i, n = safety_witness_count(&r->sf);
    for (i = 0; i < n; i++) {
        if (safety_witness_get(&r->sf, i, out) == 0 &&
            out->kind == (uint16_t)kind) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Section 9: damage grading, the diagram, the record                  */
/* ------------------------------------------------------------------ */

static void test_damage_grading(void)
{
    rig_t r;
    safety_witness_t rec;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;   /* driving: no parking flow */

    /* A brush under the contact floor registers nothing. */
    rig_impact(&r, SAFETY_POS_LEFT, 0.3);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_LEFT].mark == SAFETY_MARK_NONE);
    CHECK(safety_witness_count(&r.sf) == 0);

    /* A contact: orange on the diagram, a sealed record with
     * the time, the side, and the magnitude. */
    rig_impact(&r, SAFETY_POS_LEFT, 1.2);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_LEFT].mark == SAFETY_MARK_CONTACT);
    CHECK(r.sf.damage[SAFETY_POS_LEFT].hit_count == 1);
    CHECK(r.sf.damage[SAFETY_POS_LEFT].last_magnitude == 1.2);
    CHECK(last_record(&r, &rec) == 1);
    CHECK(rec.kind == SAFETY_WITNESS_DAMAGE);
    CHECK(rec.position == SAFETY_POS_LEFT);
    CHECK(rec.magnitude == 1.2);
    CHECK(rec.flags == 0);

    /* A real hit at the rear: red, its own record. */
    rig_impact(&r, SAFETY_POS_REAR, 4.0);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_REAR].mark == SAFETY_MARK_HIT);
    CHECK(last_record(&r, &rec) == 1);
    CHECK(rec.position == SAFETY_POS_REAR);
    CHECK(rec.magnitude == 4.0);

    /* A later contact at the rear never washes the hit back
     * to orange - but it is still recorded, and counted. */
    rig_impact(&r, SAFETY_POS_REAR, 1.0);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_REAR].mark == SAFETY_MARK_HIT);
    CHECK(r.sf.damage[SAFETY_POS_REAR].hit_count == 2);

    /* A hit upgrades a contact to red. */
    rig_impact(&r, SAFETY_POS_LEFT, 3.0);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_LEFT].mark == SAFETY_MARK_HIT);

    /* The consumed mask is cleared by the run. */
    CHECK(r.in.impact_mask == 0);

    /* Untouched positions stay untouched. */
    CHECK(r.sf.damage[SAFETY_POS_FRONT].mark == SAFETY_MARK_NONE);
    CHECK(r.sf.damage[SAFETY_POS_FRONT].hit_count == 0);
}

static void test_diagram_clears(void)
{
    rig_t r;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    rig_impact(&r, SAFETY_POS_LEFT, 4.0);
    rig_impact(&r, SAFETY_POS_REAR, 1.2);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_LEFT].mark == SAFETY_MARK_HIT);
    CHECK(r.sf.damage[SAFETY_POS_REAR].mark == SAFETY_MARK_CONTACT);

    /* Clearing one position leaves the other marked. */
    CHECK(safety_diagram_clear_damage(&r.sf, SAFETY_POS_LEFT) == 0);
    CHECK(r.sf.damage[SAFETY_POS_LEFT].mark == SAFETY_MARK_NONE);
    CHECK(r.sf.damage[SAFETY_POS_REAR].mark == SAFETY_MARK_CONTACT);

    /* Clearing a clear position is a no-op with its own code,
     * and a bad position is rejected. */
    CHECK(safety_diagram_clear_damage(&r.sf, SAFETY_POS_LEFT) == 1);
    CHECK(safety_diagram_clear_damage(&r.sf, SAFETY_POS_COUNT) == -1);

    /* The witness log keeps what the diagram forgot. */
    CHECK(safety_witness_count(&r.sf) == 2);

    safety_diagram_clear_all(&r.sf);
    CHECK(r.sf.damage[SAFETY_POS_REAR].mark == SAFETY_MARK_NONE);
}

/* ------------------------------------------------------------------ */
/* Section 9: the sensor shutdown and its gap                          */
/* ------------------------------------------------------------------ */

static void test_sensor_gap(void)
{
    rig_t r;
    safety_witness_t open_rec, close_rec;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;

    /* Shutting down seals the gap's opening. */
    CHECK(safety_sensors_set_enabled(&r.sf, &r.vs, 0) == 0);
    CHECK(r.sf.sensors_enabled == 0);
    CHECK(r.sf.gap_open == 1);
    CHECK(last_record(&r, &open_rec) == 1);
    CHECK(open_rec.kind == SAFETY_WITNESS_GAP_OPEN);
    CHECK(open_rec.gap_id == 1);

    /* Asking again is a no-op: no second record. */
    CHECK(safety_sensors_set_enabled(&r.sf, &r.vs, 0) == 1);
    CHECK(safety_witness_count(&r.sf) == 1);

    /* While the sensors are down, a hard hit registers
     * NOTHING - no mark, no record, no sequence. */
    rig_impact(&r, SAFETY_POS_FRONT, 8.5);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_FRONT].mark == SAFETY_MARK_NONE);
    CHECK(safety_witness_count(&r.sf) == 1);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_IDLE);

    /* Bringing them back seals the close, with the same id:
     * the pair is the gap's open and close times, and neither
     * record was edited to complete the other. */
    CHECK(safety_sensors_set_enabled(&r.sf, &r.vs, 1) == 0);
    CHECK(r.sf.sensors_enabled == 1);
    CHECK(r.sf.gap_open == 0);
    CHECK(last_record(&r, &close_rec) == 1);
    CHECK(close_rec.kind == SAFETY_WITNESS_GAP_CLOSE);
    CHECK(close_rec.gap_id == open_rec.gap_id);
    CHECK(close_rec.tick >= open_rec.tick);

    /* Sensing resumes, and a second gap gets the next id. */
    rig_impact(&r, SAFETY_POS_FRONT, 4.0);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_FRONT].mark == SAFETY_MARK_HIT);
    CHECK(safety_sensors_set_enabled(&r.sf, &r.vs, 0) == 0);
    CHECK(last_record(&r, &close_rec) == 1);
    CHECK(close_rec.gap_id == 2);
}

/* ------------------------------------------------------------------ */
/* Section 10: the parking-lot hit                                     */
/* ------------------------------------------------------------------ */

static void test_parking_flow(void)
{
    rig_t r;
    safety_witness_t rec;

    /* vs_init's posture is the parked one: engine off, doors
     * locked. A hit-grade impact wakes the struck side only. */
    rig_init(&r);
    rig_impact(&r, SAFETY_POS_RIGHT, 4.5);
    rig_run(&r);
    CHECK(r.sf.cameras[SAFETY_POS_RIGHT].recording == 1);
    CHECK(r.sf.cameras[SAFETY_POS_RIGHT].face_zoom == 1);
    CHECK(r.sf.cameras[SAFETY_POS_RIGHT].plate_zoom == 1);
    CHECK(r.sf.cameras[SAFETY_POS_LEFT].recording == 0);
    CHECK(r.sf.parking_hit_active == 1);
    /* The footage rides the SAME sealed record as the hit. */
    CHECK(last_record(&r, &rec) == 1);
    CHECK(rec.kind == SAFETY_WITNESS_DAMAGE);
    CHECK((rec.flags & SAFETY_WF_CAMERA) != 0);

    /* The safety set pushed nothing into the vehicle outbox. */
    CHECK(vs_event_count(&r.vs) == 0);

    /* A contact while parked marks the diagram but wakes no
     * camera - a brush is not a hit. */
    rig_init(&r);
    rig_impact(&r, SAFETY_POS_RIGHT, 1.2);
    rig_run(&r);
    CHECK(r.sf.damage[SAFETY_POS_RIGHT].mark == SAFETY_MARK_CONTACT);
    CHECK(r.sf.cameras[SAFETY_POS_RIGHT].recording == 0);
    CHECK(r.sf.parking_hit_active == 0);

    /* The same hit while driving wakes nothing either. */
    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    rig_impact(&r, SAFETY_POS_RIGHT, 4.5);
    rig_run(&r);
    CHECK(r.sf.cameras[SAFETY_POS_RIGHT].recording == 0);
    CHECK(last_record(&r, &rec) == 1);
    CHECK((rec.flags & SAFETY_WF_CAMERA) == 0);

    /* Unlocked is not the watch's posture. */
    rig_init(&r);
    r.vs.actuators.doors_locked = 0;
    rig_impact(&r, SAFETY_POS_RIGHT, 4.5);
    rig_run(&r);
    CHECK(r.sf.cameras[SAFETY_POS_RIGHT].recording == 0);

    /* Acknowledge: the cameras stop, the flag clears, and the
     * sealed record does not change by a single byte. */
    rig_init(&r);
    rig_impact(&r, SAFETY_POS_RIGHT, 4.5);
    rig_run(&r);
    CHECK(safety_witness_get(&r.sf, 0, &rec) == 0);
    {
        safety_witness_t before = rec, after;
        safety_parking_ack(&r.sf);
        CHECK(r.sf.cameras[SAFETY_POS_RIGHT].recording == 0);
        CHECK(r.sf.parking_hit_active == 0);
        CHECK(safety_witness_get(&r.sf, 0, &after) == 0);
        CHECK(memcmp(&before, &after, sizeof(before)) == 0);
    }
}

/* ------------------------------------------------------------------ */
/* Section 11: fire suppression                                        */
/* ------------------------------------------------------------------ */

static void test_suppression(void)
{
    rig_t r;
    safety_witness_t rec;
    int z;

    rig_init(&r);

    /* Flame heat at zone 3 only: only zone 3 discharges. */
    r.in.flame_heat[3] = 1;
    rig_run(&r);
    CHECK(r.sf.zone_discharged[3] == 1);
    for (z = 0; z < SAFETY_SUPPRESSION_ZONES; z++) {
        if (z != 3) {
            CHECK(r.sf.zone_discharged[z] == 0);
        }
    }
    CHECK(r.sf.discharge_count == 1);
    CHECK(r.sf.tank == SAFETY_TANK_PARTIAL);
    CHECK(r.sf.suppression_shown[3] == 1);
    CHECK(r.sf.suppression_shown[4] == 0);
    CHECK(last_record(&r, &rec) == 1);
    CHECK(rec.kind == SAFETY_WITNESS_SUPPRESSION);
    CHECK(rec.position == 3);
    CHECK((rec.flags & SAFETY_WF_MELT) == 0);

    /* The spent valve cannot fire again, however long the
     * flame holds. */
    r.in.flame_heat[3] = 1;
    rig_run(&r);
    r.in.flame_heat[3] = 1;
    rig_run(&r);
    CHECK(r.sf.discharge_count == 1);
    CHECK(safety_witness_count(&r.sf) == 1);

    /* Two zones burning in the same tick: both answer. */
    r.in.flame_heat[4] = 1;
    r.in.flame_heat[5] = 1;
    rig_run(&r);
    CHECK(r.sf.zone_discharged[4] == 1);
    CHECK(r.sf.zone_discharged[5] == 1);
    CHECK(r.sf.discharge_count == 3);

    /* The diagram's suppression mark clears per zone, like
     * the damage marks. */
    CHECK(safety_diagram_clear_suppression(&r.sf, 4) == 0);
    CHECK(r.sf.suppression_shown[4] == 0);
    CHECK(r.sf.suppression_shown[3] == 1);
    CHECK(safety_diagram_clear_suppression(&r.sf, 4) == 1);
    CHECK(safety_diagram_clear_suppression(&r.sf, 99) == -1);

    /* The melt: the melt point becomes the nozzle and the
     * whole tank goes there. */
    r.in.line_melt = 1;
    r.in.melt_zone = 7;
    rig_run(&r);
    CHECK(r.sf.melt_dumped == 1);
    CHECK(r.sf.tank == SAFETY_TANK_EMPTY);
    CHECK(r.sf.suppression_shown[7] == 1);
    CHECK(last_record(&r, &rec) == 1);
    CHECK(rec.kind == SAFETY_WITNESS_SUPPRESSION);
    CHECK(rec.position == 7);
    CHECK((rec.flags & SAFETY_WF_MELT) != 0);

    /* An empty tank feeds nothing: fresh flame elsewhere
     * discharges nothing, and a second melt is a no-op. */
    {
        unsigned before = r.sf.discharge_count;
        size_t records = safety_witness_count(&r.sf);
        r.in.flame_heat[0] = 1;
        r.in.line_melt = 1;
        r.in.melt_zone = 1;
        rig_run(&r);
        CHECK(r.sf.zone_discharged[0] == 0);
        CHECK(r.sf.discharge_count == before);
        CHECK(safety_witness_count(&r.sf) == records);
    }
}

static void test_suppression_all_zones_empty_tank(void)
{
    rig_t r;
    int z;

    /* Every valve spent, no melt: the tank is empty too. */
    rig_init(&r);
    for (z = 0; z < SAFETY_SUPPRESSION_ZONES; z++) {
        r.in.flame_heat[z] = 1;
    }
    rig_run(&r);
    CHECK(r.sf.discharge_count == SAFETY_SUPPRESSION_ZONES);
    CHECK(r.sf.tank == SAFETY_TANK_EMPTY);
    CHECK(r.sf.melt_dumped == 0);
}

/* ------------------------------------------------------------------ */
/* Section 12: the crash sequence                                      */
/* ------------------------------------------------------------------ */

static void test_crash_sequence_order(void)
{
    rig_t r;
    safety_witness_t rec;
    uint32_t start_tick;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    start_tick = r.vs.tick;

    /* The crash lands. Step 1 (windows) lands on the trigger
     * tick itself, while power exists. */
    rig_impact(&r, SAFETY_POS_FRONT, 8.5);
    rig_run(&r);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_BELT);
    CHECK(r.sf.crash_step_outcome[0] == SAFETY_STEP_DONE);
    CHECK(r.sf.crash_step_tick[0] == start_tick);
    CHECK(r.vs.actuators.windows_pct == 100);
    CHECK(r.sf.belt_released == 0);
    CHECK(safety_witness_count(&r.sf) == 1);   /* the DAMAGE record */

    /* Still moving: the sequence waits at the belt step, and
     * the belt is untouched, run after run. */
    rig_run(&r);
    rig_run(&r);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_BELT);
    CHECK(r.sf.belt_released == 0);
    CHECK(r.sf.crash_step_outcome[1] == SAFETY_STEP_PENDING);

    /* The halt: the secondary buckle detaches. */
    r.in.vehicle_halted = 1;
    rig_run(&r);
    CHECK(r.sf.belt_released == 1);
    CHECK(r.sf.crash_step_outcome[1] == SAFETY_STEP_DONE);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_BATTERY);
    CHECK(r.sf.battery_isolated == 0);

    /* Battery cut-off next - never before the belt. */
    rig_run(&r);
    CHECK(r.sf.battery_isolated == 1);
    CHECK(r.sf.crash_step_outcome[2] == SAFETY_STEP_DONE);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_SUPPRESSION);

    /* Flame answers at the suppression step. */
    r.in.flame_heat[2] = 1;
    rig_run(&r);
    CHECK(r.sf.zone_discharged[2] == 1);
    CHECK(r.sf.crash_step_outcome[3] == SAFETY_STEP_DISCHARGED);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_WITNESS);

    /* The witness writes it all: one sealed CRASH record, the
     * five steps in order, ticks never going backwards. (The
     * distress flow arms on this same tick and seals after
     * it, so the CRASH record is found, not assumed last.) */
    rig_run(&r);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_DONE);
    CHECK(r.sf.crash_count == 1);
    CHECK(find_record(&r, SAFETY_WITNESS_CRASH, &rec) == 1);
    CHECK(rec.kind == SAFETY_WITNESS_CRASH);
    CHECK(rec.position == SAFETY_POS_FRONT);
    CHECK(rec.magnitude == 8.5);
    CHECK(rec.step_outcome[0] == SAFETY_STEP_DONE);
    CHECK(rec.step_outcome[1] == SAFETY_STEP_DONE);
    CHECK(rec.step_outcome[2] == SAFETY_STEP_DONE);
    CHECK(rec.step_outcome[3] == SAFETY_STEP_DISCHARGED);
    CHECK(rec.step_outcome[4] == SAFETY_STEP_DONE);
    CHECK(rec.step_tick[0] == start_tick);
    CHECK(rec.step_tick[1] >= rec.step_tick[0]);
    CHECK(rec.step_tick[2] >= rec.step_tick[1]);
    CHECK(rec.step_tick[3] >= rec.step_tick[2]);
    CHECK(rec.step_tick[4] >= rec.step_tick[3]);
}

static void test_crash_sequence_no_power_no_flame(void)
{
    rig_t r;
    safety_witness_t rec;

    rig_init(&r);
    r.in.power_available = 0;   /* the crash took the electrics */

    rig_impact(&r, SAFETY_POS_REAR, 9.0);
    rig_run(&r);
    /* The windows step is honestly skipped, and the sequence
     * does not stall on it. */
    CHECK(r.sf.crash_step_outcome[0] == SAFETY_STEP_SKIPPED_NO_POWER);
    CHECK(r.vs.actuators.windows_pct == 0);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_BELT);

    r.in.vehicle_halted = 1;
    rig_run(&r);   /* belt    */
    rig_run(&r);   /* battery */
    rig_run(&r);   /* suppression: no flame anywhere */
    CHECK(r.sf.crash_step_outcome[3] == SAFETY_STEP_NO_FLAME);
    rig_run(&r);   /* witness */
    CHECK(r.sf.crash_phase == SAFETY_CRASH_DONE);
    CHECK(find_record(&r, SAFETY_WITNESS_CRASH, &rec) == 1);
    CHECK(rec.kind == SAFETY_WITNESS_CRASH);
    CHECK(rec.step_outcome[0] == SAFETY_STEP_SKIPPED_NO_POWER);
    CHECK(rec.step_outcome[3] == SAFETY_STEP_NO_FLAME);
}

static void test_crash_sequence_halted_at_impact(void)
{
    rig_t r;

    /* Already at rest when the crash-grade hit lands (a car
     * rear-ended at a light): the windows step lands on the
     * trigger tick, and the belt step still waits for the
     * NEXT run - one step per run after the first. */
    rig_init(&r);
    r.in.vehicle_halted = 1;
    rig_impact(&r, SAFETY_POS_REAR, 8.0);
    rig_run(&r);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_BELT);
    CHECK(r.sf.belt_released == 0);
    r.in.vehicle_halted = 1;
    rig_run(&r);
    CHECK(r.sf.belt_released == 1);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_BATTERY);
}

static void test_crash_sequence_airbag_trigger(void)
{
    rig_t r;

    /* No damage-sensor grading at all - the bags fired, and
     * the deployment itself starts the sequence. */
    rig_init(&r);
    r.vs.actuators.airbags_status = VS_AIRBAGS_DEPLOYED;
    r.vs.sensors.shock_mag = 7.5;
    rig_run(&r);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_BELT);
    CHECK(r.sf.crash_magnitude == 7.5);
    CHECK(r.sf.crash_step_outcome[0] == SAFETY_STEP_DONE);

    /* The sequence running does not restart itself while the
     * bags stay deployed. */
    r.in.vehicle_halted = 1;
    rig_run(&r);
    rig_run(&r);
    rig_run(&r);
    rig_run(&r);
    CHECK(r.sf.crash_phase == SAFETY_CRASH_DONE);
    CHECK(r.sf.crash_count == 1);
}

static void test_crash_sequence_second_crash(void)
{
    rig_t r;
    int i;

    /* A completed sequence does not bar the next crash from
     * running its own. */
    rig_init(&r);
    for (i = 0; i < 2; i++) {
        rig_impact(&r, SAFETY_POS_FRONT, 8.5);
        rig_run(&r);
        r.in.vehicle_halted = 1;
        rig_run(&r);
        rig_run(&r);
        rig_run(&r);
        rig_run(&r);
        CHECK(r.sf.crash_phase == SAFETY_CRASH_DONE);
    }
    CHECK(r.sf.crash_count == 2);
}

/* ------------------------------------------------------------------ */
/* The distress call: dispatch through the server channel              */
/* ------------------------------------------------------------------ */

/* Run one full crash sequence to completion on the rig: the
 * trigger impact, then the halt and the remaining steps, one
 * per run. The distress flow arms on the last of these runs. */
static void rig_crash(rig_t *r, safety_position_t pos, double mag)
{
    rig_impact(r, pos, mag);
    rig_run(r);            /* windows, on the trigger tick      */
    r->in.vehicle_halted = 1;
    rig_run(r);            /* belt                              */
    rig_run(r);            /* battery                           */
    rig_run(r);            /* suppression                       */
    rig_run(r);            /* witness: CRASH seals, distress arms */
}

/* Count the DISTRESS records carrying one transition flag. */
static int distress_records_with(rig_t *r, uint8_t flag)
{
    size_t i, n = safety_witness_count(&r->sf);
    safety_witness_t rec;
    int found = 0;

    for (i = 0; i < n; i++) {
        if (safety_witness_get(&r->sf, i, &rec) == 0 &&
            rec.kind == SAFETY_WITNESS_DISTRESS &&
            (rec.flags & flag) != 0) {
            found++;
        }
    }
    return found;
}

/* The witness-log index of the first DISTRESS record carrying
 * the flag, or -1. */
static long distress_record_index(rig_t *r, uint8_t flag)
{
    size_t i, n = safety_witness_count(&r->sf);
    safety_witness_t rec;

    for (i = 0; i < n; i++) {
        if (safety_witness_get(&r->sf, i, &rec) == 0 &&
            rec.kind == SAFETY_WITNESS_DISTRESS &&
            (rec.flags & flag) != 0) {
            return (long)i;
        }
    }
    return -1;
}

static void test_distress_link_up_immediate(void)
{
    rig_t r;
    safety_distress_msg_t msg;
    safety_witness_t crash_rec;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    r.vs.sensors.gps_lat_deg = 45.5;
    r.vs.sensors.gps_lon_deg = -93.25;

    /* No crash yet: the flow stands idle and hands nothing out. */
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_IDLE);
    CHECK(safety_distress_get(&r.sf, &msg) == -1);

    /* The sequence completes with the link up: the message
     * queues and sends on the same tick - QUEUED seals first,
     * SENT second; the order is the proof. */
    rig_crash(&r, SAFETY_POS_FRONT, 8.5);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_SENT);
    CHECK(r.sf.distress_count == 1);
    CHECK(distress_records_with(&r, SAFETY_WF_QUEUED) == 1);
    CHECK(distress_records_with(&r, SAFETY_WF_SENT) == 1);
    CHECK(distress_record_index(&r, SAFETY_WF_QUEUED) <
          distress_record_index(&r, SAFETY_WF_SENT));

    /* The payload is the car's own truth: position from the
     * GPS feed, the crash's severity, and the identity of the
     * sealed CRASH record it serves. */
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.serial == 1);
    CHECK(msg.lat_deg == 45.5);
    CHECK(msg.lon_deg == -93.25);
    CHECK(msg.severity_mag == 8.5);
    CHECK(msg.severity_grade == SAFETY_DISTRESS_GRADE_CRASH);
    CHECK(msg.crash_position == SAFETY_POS_FRONT);
    CHECK(msg.queued_tick == msg.sent_tick);
    CHECK(msg.ack_tick == 0);
    CHECK(msg.crash_witness_index >= 0);
    CHECK(safety_witness_get(&r.sf, (size_t)msg.crash_witness_index,
                              &crash_rec) == 0);
    CHECK(crash_rec.kind == SAFETY_WITNESS_CRASH);
    CHECK(crash_rec.magnitude == 8.5);
    /* The DISTRESS records carry the same crash identity. */
    {
        safety_witness_t drec;
        long di = distress_record_index(&r, SAFETY_WF_SENT);
        CHECK(di >= 0);
        CHECK(safety_witness_get(&r.sf, (size_t)di, &drec) == 0);
        CHECK(drec.position == SAFETY_POS_FRONT);
        CHECK(drec.magnitude == 8.5);
        CHECK(drec.gap_id == (uint8_t)msg.crash_witness_index);
    }

    /* The ack lands: ACKED seals, the tick is on the message,
     * and the one-shot input was consumed by the run. */
    r.in.distress_ack = 1;
    rig_run(&r);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_ACKED);
    CHECK(r.in.distress_ack == 0);
    CHECK(distress_records_with(&r, SAFETY_WF_ACKED) == 1);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.ack_tick >= msg.sent_tick);

    /* A second crash arms a fresh message with the next
     * serial - the acked one is replaced, never lost track
     * of: the count says two calls for help stood here. */
    rig_crash(&r, SAFETY_POS_REAR, 9.0);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_SENT);
    CHECK(r.sf.distress_count == 2);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.serial == 2);
    CHECK(msg.severity_mag == 9.0);
    CHECK(msg.crash_position == SAFETY_POS_REAR);
}

static void test_distress_store_and_forward(void)
{
    rig_t r;
    safety_distress_msg_t msg;
    int i;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    r.link_up = 0;   /* the crash took the link with it */
    r.vs.sensors.gps_lat_deg = 46.0;
    r.vs.sensors.gps_lon_deg = -94.0;

    /* The sequence completes into a dead link: the message
     * queues and WAITS - it is not dropped, not sent, and it
     * keeps its identity while it waits. */
    rig_crash(&r, SAFETY_POS_FRONT, 8.5);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_QUEUED);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.sent_tick == 0);
    CHECK(msg.lat_deg == 46.0);
    CHECK(distress_records_with(&r, SAFETY_WF_QUEUED) == 1);
    CHECK(distress_records_with(&r, SAFETY_WF_SENT) == 0);

    /* Twenty-five dead ticks: retries are attempted on the
     * interval and counted - and the message still stands. */
    for (i = 0; i < 25; i++) {
        rig_run(&r);
    }
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_QUEUED);
    CHECK(r.sf.distress_retry_count >= 2);
    CHECK(r.sf.distress_count == 1);
    CHECK(distress_records_with(&r, SAFETY_WF_SENT) == 0);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.serial == 1);

    /* The wreck moves while queued (the tow): when the link
     * returns, what goes out carries the position as of the
     * SEND, not the position as of the queue. */
    r.vs.sensors.gps_lat_deg = 46.01;
    r.link_up = 1;
    rig_run(&r);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_SENT);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.lat_deg == 46.01);
    CHECK(msg.sent_tick > msg.queued_tick);
    CHECK(msg.position_tick == msg.sent_tick);
    CHECK(distress_record_index(&r, SAFETY_WF_QUEUED) <
          distress_record_index(&r, SAFETY_WF_SENT));

    /* Unacknowledged, the beacon re-sends on its interval,
     * each re-send carrying the position as of that tick. */
    r.vs.sensors.gps_lat_deg = 46.02;
    for (i = 0; i < (int)SAFETY_DISTRESS_BEACON_TICKS + 2; i++) {
        rig_run(&r);
    }
    CHECK(r.sf.distress_beacon_count >= 1);
    CHECK(distress_records_with(&r, SAFETY_WF_BEACON) >= 1);
    CHECK(distress_record_index(&r, SAFETY_WF_SENT) <
          distress_record_index(&r, SAFETY_WF_BEACON));
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.lat_deg == 46.02);
    CHECK(msg.position_tick > msg.sent_tick);

    /* The ack stops the beacon: no more re-sends, and the
     * transition order in the log reads QUEUED, SENT,
     * BEACON, ACKED. */
    {
        unsigned beacons = r.sf.distress_beacon_count;
        r.in.distress_ack = 1;
        rig_run(&r);
        CHECK(r.sf.distress_state == SAFETY_DISTRESS_ACKED);
        for (i = 0; i < 40; i++) {
            rig_run(&r);
        }
        CHECK(r.sf.distress_beacon_count == beacons);
        CHECK(distress_record_index(&r, SAFETY_WF_BEACON) <
              distress_record_index(&r, SAFETY_WF_ACKED));
    }
}

static void test_distress_refresh_while_queued(void)
{
    rig_t r;
    safety_distress_msg_t msg;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    r.link_up = 0;

    /* Crash one queues its message. Crash two completes
     * while it still waits: the standing message is refreshed
     * in place - same serial, no second message - and now
     * describes the newer crash. */
    rig_crash(&r, SAFETY_POS_FRONT, 8.5);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_QUEUED);
    rig_crash(&r, SAFETY_POS_REAR, 9.5);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_QUEUED);
    CHECK(r.sf.distress_count == 1);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.serial == 1);
    CHECK(msg.severity_mag == 9.5);
    CHECK(msg.crash_position == SAFETY_POS_REAR);
    {
        safety_witness_t crash_rec;
        CHECK(msg.crash_witness_index >= 0);
        CHECK(safety_witness_get(&r.sf,
                                 (size_t)msg.crash_witness_index,
                                 &crash_rec) == 0);
        CHECK(crash_rec.kind == SAFETY_WITNESS_CRASH);
        CHECK(crash_rec.magnitude == 9.5);
    }
    CHECK(distress_records_with(&r, SAFETY_WF_QUEUED) == 1);

    /* And it still goes out when the link returns, carrying
     * the newer crash. */
    r.link_up = 1;
    rig_run(&r);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_SENT);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.severity_mag == 9.5);
}

static void test_distress_no_crash_no_call(void)
{
    rig_t r;
    safety_distress_msg_t msg;
    int i;

    /* A hit that is not a crash starts no sequence and makes
     * no call, whatever the link does. */
    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    rig_impact(&r, SAFETY_POS_LEFT, 4.0);
    rig_run(&r);
    for (i = 0; i < 10; i++) {
        rig_run(&r);
    }
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_IDLE);
    CHECK(safety_distress_get(&r.sf, &msg) == -1);
    CHECK(r.sf.distress_count == 0);
    CHECK(distress_records_with(&r, SAFETY_WF_QUEUED) == 0);
    CHECK(distress_records_with(&r, SAFETY_WF_SENT) == 0);
    CHECK(distress_records_with(&r, SAFETY_WF_BEACON) == 0);
    CHECK(distress_records_with(&r, SAFETY_WF_ACKED) == 0);

    /* A stray ack with nothing standing is consumed and
     * changes nothing. */
    r.in.distress_ack = 1;
    rig_run(&r);
    CHECK(r.in.distress_ack == 0);
    CHECK(r.sf.distress_state == SAFETY_DISTRESS_IDLE);
}

static void test_distress_vehicle_descriptor(void)
{
    static const uint8_t desc[] = "GHOSTSCAN-UNIT-7";
    rig_t r;
    safety_distress_msg_t msg;

    /* The descriptor the platform hands in rides the message
     * verbatim - copied at arming, not referenced. */
    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    r.desc = desc;
    r.desc_len = (uint8_t)(sizeof(desc) - 1);
    rig_crash(&r, SAFETY_POS_FRONT, 8.5);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.vehicle_desc_len == (uint8_t)(sizeof(desc) - 1));
    CHECK(memcmp(msg.vehicle_desc, desc, sizeof(desc) - 1) == 0);

    /* No descriptor handed in: the message carries none -
     * nothing is invented to fill the field. */
    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    rig_crash(&r, SAFETY_POS_FRONT, 8.5);
    CHECK(safety_distress_get(&r.sf, &msg) == 0);
    CHECK(msg.vehicle_desc_len == 0);
}

/* ------------------------------------------------------------------ */
/* The witness log: sealing and the full case                          */
/* ------------------------------------------------------------------ */

static void test_witness_sealing(void)
{
    rig_t r;
    safety_witness_t first, again;

    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    rig_impact(&r, SAFETY_POS_LEFT, 4.0);
    rig_run(&r);
    CHECK(safety_witness_get(&r.sf, 0, &first) == 0);

    /* Everything the owner can do afterwards - clears, acks,
     * gap cycles, more hits - leaves record 0 byte-identical. */
    safety_diagram_clear_all(&r.sf);
    safety_parking_ack(&r.sf);
    safety_sensors_set_enabled(&r.sf, &r.vs, 0);
    safety_sensors_set_enabled(&r.sf, &r.vs, 1);
    rig_impact(&r, SAFETY_POS_REAR, 4.0);
    rig_run(&r);
    CHECK(safety_witness_get(&r.sf, 0, &again) == 0);
    CHECK(memcmp(&first, &again, sizeof(first)) == 0);

    /* Out-of-range reads are refused. */
    CHECK(safety_witness_get(&r.sf, safety_witness_count(&r.sf),
                             &again) == -1);
}

static void test_witness_full(void)
{
    rig_t r;
    int i;

    /* Hit-grade (not crash-grade) impacts, one record each:
     * the log fills at its capacity and every refusal after
     * that is counted, never silent. */
    rig_init(&r);
    r.vs.actuators.engine_running = 1;
    for (i = 0; i < SAFETY_WITNESS_MAX + 8; i++) {
        rig_impact(&r, (i % 2) ? SAFETY_POS_LEFT : SAFETY_POS_RIGHT,
                   4.0);
        rig_run(&r);
    }
    CHECK(safety_witness_count(&r.sf) == SAFETY_WITNESS_MAX);
    CHECK(r.sf.witness_overflow == 8);
}

/* ------------------------------------------------------------------ */
/* Names                                                                 */
/* ------------------------------------------------------------------ */

static void test_names(void)
{
    CHECK(strcmp(safety_position_name(SAFETY_POS_FRONT), "FRONT") == 0);
    CHECK(strcmp(safety_position_name(SAFETY_POS_REAR_LEFT),
                 "REAR_LEFT") == 0);
    CHECK(strcmp(safety_witness_kind_name(SAFETY_WITNESS_CRASH),
                 "CRASH") == 0);
    CHECK(strcmp(safety_witness_kind_name(SAFETY_WITNESS_GAP_OPEN),
                 "GAP_OPEN") == 0);
    CHECK(strcmp(safety_witness_kind_name(SAFETY_WITNESS_DISTRESS),
                 "DISTRESS") == 0);
    CHECK(strcmp(safety_distress_state_name(SAFETY_DISTRESS_QUEUED),
                 "QUEUED") == 0);
    CHECK(strcmp(safety_distress_state_name(SAFETY_DISTRESS_ACKED),
                 "ACKED") == 0);
    CHECK(strcmp(safety_distress_state_name(
                     (safety_distress_state_t)99), "UNKNOWN") == 0);
    CHECK(strcmp(safety_witness_kind_name((safety_witness_kind_t)99),
                 "UNKNOWN") == 0);
}

/* ------------------------------------------------------------------ */
/* The simulator carries the set                                         */
/* ------------------------------------------------------------------ */

static void test_sim_damage(void)
{
    sim_engine_t e;

    sim_init(&e, 7u, SCN_DAMAGE);
    sim_run(&e, 100u);
    CHECK(e.safety.damage[SAFETY_POS_LEFT].mark ==
          SAFETY_MARK_CONTACT);
    CHECK(e.safety.damage[SAFETY_POS_REAR].mark == SAFETY_MARK_HIT);
    CHECK(safety_witness_count(&e.safety) == 2);
    /* Driving: no cameras, and the safety set pushed nothing. */
    CHECK(e.safety.cameras[SAFETY_POS_REAR].recording == 0);
    CHECK(vs_event_count(&e.state) == 0);
}

static void test_sim_parking(void)
{
    sim_engine_t e;
    safety_witness_t rec;

    sim_init(&e, 7u, SCN_PARKING);
    sim_run(&e, 100u);
    CHECK(e.safety.cameras[SAFETY_POS_RIGHT].recording == 1);
    CHECK(e.safety.parking_hit_active == 1);
    CHECK(safety_witness_count(&e.safety) == 1);
    CHECK(safety_witness_get(&e.safety, 0, &rec) == 0);
    CHECK((rec.flags & SAFETY_WF_CAMERA) != 0);
    CHECK(vs_event_count(&e.state) == 0);

    /* Same seed, same run: the safety picture is identical. */
    {
        sim_engine_t e2;
        sim_init(&e2, 7u, SCN_PARKING);
        sim_run(&e2, 100u);
        CHECK(safety_witness_count(&e2.safety) ==
              safety_witness_count(&e.safety));
        CHECK(e2.safety.damage[SAFETY_POS_RIGHT].last_magnitude ==
              e.safety.damage[SAFETY_POS_RIGHT].last_magnitude);
    }
}

static void test_sim_fire(void)
{
    sim_engine_t e;

    sim_init(&e, 7u, SCN_FIRE);
    sim_run(&e, 150u);
    CHECK(e.safety.zone_discharged[3] == 1);
    CHECK(e.safety.zone_discharged[7] == 0);   /* melt, not a valve */
    CHECK(e.safety.melt_dumped == 1);
    CHECK(e.safety.tank == SAFETY_TANK_EMPTY);
    CHECK(e.safety.discharge_count == 2);
    CHECK(e.safety.suppression_shown[3] == 1);
    CHECK(e.safety.suppression_shown[7] == 1);
    CHECK(safety_witness_count(&e.safety) == 2);
}

static void test_sim_crash_runs_the_sequence(void)
{
    sim_engine_t e;
    safety_witness_t rec;
    size_t i, n;
    int found = 0;

    sim_init(&e, 7u, SCN_CRASH);
    sim_run(&e, 200u);
    CHECK(e.safety.crash_phase == SAFETY_CRASH_DONE);
    CHECK(e.safety.crash_count == 1);
    CHECK(e.safety.belt_released == 1);
    CHECK(e.safety.battery_isolated == 1);
    CHECK(e.state.actuators.windows_pct == 100);
    /* The belt landed only after the halt (tick 120): its
     * step tick is well past the windows step's. */
    n = safety_witness_count(&e.safety);
    for (i = 0; i < n; i++) {
        if (safety_witness_get(&e.safety, i, &rec) == 0 &&
            rec.kind == SAFETY_WITNESS_CRASH) {
            found = 1;
            CHECK(rec.step_outcome[0] == SAFETY_STEP_DONE);
            CHECK(rec.step_outcome[1] == SAFETY_STEP_DONE);
            CHECK(rec.step_outcome[3] == SAFETY_STEP_NO_FLAME);
            CHECK(rec.step_tick[1] > rec.step_tick[0]);
        }
    }
    CHECK(found == 1);
    /* The vehicle outbox carried exactly its one legal push
     * for this scenario: the deployment. */
    CHECK(vs_event_count(&e.state) == 1);
}

static void test_sim_distress(void)
{
    sim_engine_t e;
    safety_distress_msg_t msg;
    safety_witness_t qrec, srec, arec;
    long qi = -1, si = -1, ai = -1;
    size_t i, n;

    /* The crash lands with the link down: the message
     * queues, retries are counted while it waits, the tow
     * moves the wreck, the link returns, the message sends
     * with the moved position, and the server acks. The
     * witness log proves the order. */
    sim_init(&e, 7u, SCN_DISTRESS);
    sim_run(&e, 200u);
    CHECK(e.safety.crash_phase == SAFETY_CRASH_DONE);
    CHECK(e.safety.distress_state == SAFETY_DISTRESS_ACKED);
    CHECK(e.safety.distress_count == 1);
    CHECK(e.safety.distress_retry_count >= 2);
    CHECK(safety_distress_get(&e.safety, &msg) == 0);
    CHECK(msg.severity_mag == 8.5);
    CHECK(msg.sent_tick > msg.queued_tick);
    CHECK(msg.ack_tick > msg.sent_tick);
    /* The tow moved the wreck before the send: the position
     * that went out is north of where the crash happened. */
    CHECK(msg.lat_deg > 45.0);
    CHECK(msg.position_tick == msg.sent_tick);
    n = safety_witness_count(&e.safety);
    for (i = 0; i < n; i++) {
        safety_witness_t rec;
        if (safety_witness_get(&e.safety, i, &rec) != 0 ||
            rec.kind != SAFETY_WITNESS_DISTRESS) {
            continue;
        }
        if ((rec.flags & SAFETY_WF_QUEUED) != 0 && qi < 0) {
            qi = (long)i; qrec = rec;
        }
        if ((rec.flags & SAFETY_WF_SENT) != 0 && si < 0) {
            si = (long)i; srec = rec;
        }
        if ((rec.flags & SAFETY_WF_ACKED) != 0 && ai < 0) {
            ai = (long)i; arec = rec;
        }
    }
    CHECK(qi >= 0 && si > qi && ai > si);
    CHECK(qrec.tick < srec.tick);
    CHECK(srec.tick < arec.tick);
    /* The distress flow pushed nothing into the vehicle
     * outbox: the call rides its own channel. */
    CHECK(vs_event_count(&e.state) == 0);

    /* Same seed, same run: the dispatch is identical. */
    {
        sim_engine_t e2;
        safety_distress_msg_t msg2;
        sim_init(&e2, 7u, SCN_DISTRESS);
        sim_run(&e2, 200u);
        CHECK(e2.safety.distress_state == SAFETY_DISTRESS_ACKED);
        CHECK(safety_distress_get(&e2.safety, &msg2) == 0);
        CHECK(msg2.sent_tick == msg.sent_tick);
        CHECK(msg2.lat_deg == msg.lat_deg);
        CHECK(e2.safety.distress_retry_count ==
              e.safety.distress_retry_count);
    }
}

static void test_sim_healthy_safety_silent(void)
{
    sim_engine_t e;
    int i;

    sim_init(&e, 7u, SCN_HEALTHY);
    sim_run(&e, 200u);
    CHECK(safety_witness_count(&e.safety) == 0);
    CHECK(e.safety.tank == SAFETY_TANK_FULL);
    CHECK(e.safety.crash_phase == SAFETY_CRASH_IDLE);
    for (i = 0; i < SAFETY_POS_COUNT; i++) {
        CHECK(e.safety.damage[i].mark == SAFETY_MARK_NONE);
    }
}

/* ------------------------------------------------------------------ */

int main(void)
{
    test_damage_grading();
    test_diagram_clears();
    test_sensor_gap();
    test_parking_flow();
    test_suppression();
    test_suppression_all_zones_empty_tank();
    test_crash_sequence_order();
    test_crash_sequence_no_power_no_flame();
    test_crash_sequence_halted_at_impact();
    test_crash_sequence_airbag_trigger();
    test_crash_sequence_second_crash();
    test_distress_link_up_immediate();
    test_distress_store_and_forward();
    test_distress_refresh_while_queued();
    test_distress_no_crash_no_call();
    test_distress_vehicle_descriptor();
    test_witness_sealing();
    test_witness_full();
    test_names();
    test_sim_damage();
    test_sim_parking();
    test_sim_fire();
    test_sim_crash_runs_the_sequence();
    test_sim_distress();
    test_sim_healthy_safety_silent();

    printf("test_safety: %d checks, %d failures\n", checks, failures);
    if (failures == 0) {
        printf("ALL TESTS PASSED\n");
        return 0;
    }
    return 1;
}
