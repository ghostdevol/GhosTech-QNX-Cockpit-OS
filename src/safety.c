/*
 * safety.c - implementation of the safety set. See safety.h
 * for the doctrine and the rules; this file just keeps them.
 */
#include "safety.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* Names                                                               */
/* ------------------------------------------------------------------ */

const char *safety_position_name(safety_position_t pos)
{
    switch (pos) {
    case SAFETY_POS_FRONT:       return "FRONT";
    case SAFETY_POS_FRONT_LEFT:  return "FRONT_LEFT";
    case SAFETY_POS_LEFT:        return "LEFT";
    case SAFETY_POS_REAR_LEFT:   return "REAR_LEFT";
    case SAFETY_POS_REAR:        return "REAR";
    case SAFETY_POS_REAR_RIGHT:  return "REAR_RIGHT";
    case SAFETY_POS_RIGHT:       return "RIGHT";
    case SAFETY_POS_FRONT_RIGHT: return "FRONT_RIGHT";
    case SAFETY_POS_COUNT:       return "COUNT";
    default:                     return "UNKNOWN";
    }
}

const char *safety_witness_kind_name(safety_witness_kind_t kind)
{
    switch (kind) {
    case SAFETY_WITNESS_DAMAGE:     return "DAMAGE";
    case SAFETY_WITNESS_GAP_OPEN:   return "GAP_OPEN";
    case SAFETY_WITNESS_GAP_CLOSE:  return "GAP_CLOSE";
    case SAFETY_WITNESS_SUPPRESSION: return "SUPPRESSION";
    case SAFETY_WITNESS_CRASH:      return "CRASH";
    case SAFETY_WITNESS_DISTRESS:   return "DISTRESS";
    default:                        return "UNKNOWN";
    }
}

const char *safety_distress_state_name(safety_distress_state_t state)
{
    switch (state) {
    case SAFETY_DISTRESS_IDLE:   return "IDLE";
    case SAFETY_DISTRESS_QUEUED: return "QUEUED";
    case SAFETY_DISTRESS_SENT:   return "SENT";
    case SAFETY_DISTRESS_ACKED:  return "ACKED";
    default:                     return "UNKNOWN";
    }
}

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

void safety_init(safety_state_t *sf)
{
    if (sf == NULL) {
        return;
    }
    memset(sf, 0, sizeof(*sf));
    sf->sensors_enabled = 1;
    sf->tank = SAFETY_TANK_FULL;
}

/* ------------------------------------------------------------------ */
/* The witness log - the only writer                                   */
/* ------------------------------------------------------------------ */

/*
 * Seal one record. The record is written whole, at the tail,
 * and nothing ever touches it again. A full log refuses the
 * append and counts the refusal - the loss is on the record
 * even when the record cannot be.
 */
static void witness_append(safety_state_t *sf,
                           const safety_witness_t *rec)
{
    if (sf->witness_count >= SAFETY_WITNESS_MAX) {
        sf->witness_overflow++;
        return;
    }
    sf->witness[sf->witness_count] = *rec;
    sf->witness_count++;
}

size_t safety_witness_count(const safety_state_t *sf)
{
    if (sf == NULL) {
        return 0;
    }
    return sf->witness_count;
}

int safety_witness_get(const safety_state_t *sf, size_t i,
                       safety_witness_t *out)
{
    if (sf == NULL || out == NULL || i >= sf->witness_count) {
        return -1;
    }
    *out = sf->witness[i];
    return 0;
}

/* ------------------------------------------------------------------ */
/* The crash sequence - starting and stepping                          */
/* ------------------------------------------------------------------ */

/*
 * Begin the sequence (section 12; step 1 lands here, on the
 * trigger tick): the windows go down while power exists - if
 * the circuits can. With no power the step is recorded
 * SKIPPED_NO_POWER and the sequence moves on; a dead car does
 * not stall the order.
 */
static void crash_start(safety_state_t *sf, vehicle_state_t *vs,
                        const safety_inputs_t *in, uint32_t tick,
                        safety_position_t pos, double magnitude)
{
    int i;

    sf->crash_phase = SAFETY_CRASH_BELT;
    sf->crash_start_tick = tick;
    sf->crash_position = (uint8_t)pos;
    sf->crash_magnitude = magnitude;
    sf->crash_discharges_at_start = sf->discharge_count;
    for (i = 0; i < SAFETY_CRASH_STEPS; i++) {
        sf->crash_step_outcome[i] = SAFETY_STEP_PENDING;
        sf->crash_step_tick[i] = 0;
    }

    /* Step 1: windows down, if the circuits can. */
    if (in->power_available) {
        if (vs != NULL) {
            vs->actuators.windows_pct = 100;
        }
        sf->crash_step_outcome[0] = SAFETY_STEP_DONE;
    } else {
        sf->crash_step_outcome[0] = SAFETY_STEP_SKIPPED_NO_POWER;
    }
    sf->crash_step_tick[0] = tick;
}

/*
 * Advance the sequence by one step, if the current step's
 * condition holds. The belt step's condition is the halt:
 * until it arrives the machine waits, and the belt stays
 * exactly as it was - untouched during the crash.
 */
static void crash_advance(safety_state_t *sf,
                          const safety_inputs_t *in, uint32_t tick)
{
    switch (sf->crash_phase) {
    case SAFETY_CRASH_BELT:
        if (!in->vehicle_halted) {
            return;   /* still moving: the belt is untouched */
        }
        /* Step 2: the car has halted; the secondary buckle
         * detaches - the second way out. */
        sf->belt_released = 1;
        sf->crash_step_outcome[1] = SAFETY_STEP_DONE;
        sf->crash_step_tick[1] = tick;
        sf->crash_phase = SAFETY_CRASH_BATTERY;
        break;

    case SAFETY_CRASH_BATTERY:
        /* Step 3: the battery is isolated, so a crushed,
         * shorting harness has nothing feeding it. */
        sf->battery_isolated = 1;
        sf->crash_step_outcome[2] = SAFETY_STEP_DONE;
        sf->crash_step_tick[2] = tick;
        sf->crash_phase = SAFETY_CRASH_SUPPRESSION;
        break;

    case SAFETY_CRASH_SUPPRESSION:
        /* Step 4: suppression answers any flame. The answer
         * itself runs every tick (section 11 stands alone);
         * the step records whether a discharge landed during
         * this sequence. */
        if (sf->discharge_count > sf->crash_discharges_at_start) {
            sf->crash_step_outcome[3] = SAFETY_STEP_DISCHARGED;
        } else {
            sf->crash_step_outcome[3] = SAFETY_STEP_NO_FLAME;
        }
        sf->crash_step_tick[3] = tick;
        sf->crash_phase = SAFETY_CRASH_WITNESS;
        break;

    case SAFETY_CRASH_WITNESS: {
        /* Step 5: the witness writes the whole event down -
         * one sealed record, the five steps in order. */
        safety_witness_t rec;
        int i;

        memset(&rec, 0, sizeof(rec));
        rec.tick = tick;
        rec.kind = SAFETY_WITNESS_CRASH;
        rec.position = sf->crash_position;
        rec.magnitude = sf->crash_magnitude;
        for (i = 0; i < SAFETY_CRASH_STEPS; i++) {
            rec.step_outcome[i] = sf->crash_step_outcome[i];
            rec.step_tick[i] = sf->crash_step_tick[i];
        }
        rec.step_outcome[4] = SAFETY_STEP_DONE;
        rec.step_tick[4] = tick;
        witness_append(sf, &rec);
        sf->crash_count++;
        sf->crash_phase = SAFETY_CRASH_DONE;
        break;
    }

    case SAFETY_CRASH_IDLE:
    case SAFETY_CRASH_DONE:
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* The distress call - arming, dispatch, the beacon                    */
/* ------------------------------------------------------------------ */

/*
 * Refresh the standing message's position from the GPS feed -
 * the position as of this tick. With no vehicle state (the
 * bench's bare-logic mode) the position stands as it was.
 */
static void distress_refresh_position(safety_state_t *sf,
                                      const vehicle_state_t *vs,
                                      uint32_t tick)
{
    if (vs == NULL) {
        return;
    }
    sf->distress.lat_deg = vs->sensors.gps_lat_deg;
    sf->distress.lon_deg = vs->sensors.gps_lon_deg;
    sf->distress.position_tick = tick;
}

/*
 * Seal one DISTRESS record for a dispatch transition. The
 * record carries the crash's position and magnitude, and its
 * gap_id field carries the witness index of the CRASH record
 * the message serves (0xFF when that record was refused).
 */
static void distress_seal(safety_state_t *sf, uint32_t tick,
                          uint8_t transition_flag)
{
    safety_witness_t rec;

    memset(&rec, 0, sizeof(rec));
    rec.tick = tick;
    rec.kind = SAFETY_WITNESS_DISTRESS;
    rec.position = sf->distress.crash_position;
    rec.magnitude = sf->distress.severity_mag;
    rec.flags = transition_flag;
    rec.gap_id = (sf->distress.crash_witness_index >= 0)
        ? (uint8_t)sf->distress.crash_witness_index : 0xFFu;
    witness_append(sf, &rec);
}

/*
 * Build the message for the crash sequence that just
 * completed: the car's own feeds at this moment - position,
 * the crash's severity and position, the sealed CRASH
 * record's index (found by reading the log backwards for the
 * newest CRASH record; -1 when the log refused it) - and the
 * vehicle descriptor the platform handed in, copied verbatim.
 */
static void distress_arm(safety_state_t *sf,
                         const vehicle_state_t *vs,
                         const safety_inputs_t *in, uint32_t tick)
{
    safety_distress_msg_t *m = &sf->distress;
    size_t i;

    memset(m, 0, sizeof(*m));
    sf->distress_count++;
    m->serial = sf->distress_count;
    sf->distress_armed_for = sf->crash_count;
    m->queued_tick = tick;
    m->severity_mag = sf->crash_magnitude;
    m->severity_grade = SAFETY_DISTRESS_GRADE_CRASH;
    m->crash_position = sf->crash_position;
    m->crash_witness_index = -1;
    for (i = sf->witness_count; i-- > 0; ) {
        if (sf->witness[i].kind == SAFETY_WITNESS_CRASH) {
            m->crash_witness_index = (int32_t)i;
            break;
        }
    }
    if (in->vehicle_desc != NULL && in->vehicle_desc_len > 0) {
        size_t len = in->vehicle_desc_len;
        if (len > SAFETY_DISTRESS_DESC_MAX) {
            len = SAFETY_DISTRESS_DESC_MAX;
        }
        memcpy(m->vehicle_desc, in->vehicle_desc, len);
        m->vehicle_desc_len = (uint8_t)len;
    }
    distress_refresh_position(sf, vs, tick);

    sf->distress_state = SAFETY_DISTRESS_QUEUED;
    sf->distress_retry_count = 0;
    sf->distress_beacon_count = 0;
    sf->distress_last_attempt_tick = tick;
    sf->distress_last_beacon_tick = 0;
    distress_seal(sf, tick, SAFETY_WF_QUEUED);
}

/*
 * Run the dispatch once. Arming is checked first - a sequence
 * that completed on this very run queues its message on this
 * tick, and a live link sends it on the same tick (the QUEUED
 * record still seals first: the order is the proof).
 */
static void distress_run(safety_state_t *sf, vehicle_state_t *vs,
                         safety_inputs_t *in, uint32_t tick)
{
    int ack = (in->distress_ack != 0);
    int newer_crash = (sf->crash_phase == SAFETY_CRASH_DONE &&
                       sf->crash_count > sf->distress_armed_for);

    in->distress_ack = 0;   /* one-shot: consumed, like the mask */

    /* Arming (and the in-place refresh of a queued message). */
    if (newer_crash) {
        if (sf->distress_state == SAFETY_DISTRESS_IDLE ||
            sf->distress_state == SAFETY_DISTRESS_ACKED) {
            distress_arm(sf, vs, in, tick);
        } else if (sf->distress_state == SAFETY_DISTRESS_QUEUED) {
            /* The newest crash is the one the call describes:
             * same serial, same queue tick - the payload now
             * names the newer crash. */
            sf->distress_armed_for = sf->crash_count;
            sf->distress.severity_mag = sf->crash_magnitude;
            sf->distress.crash_position = sf->crash_position;
            sf->distress.crash_witness_index = -1;
            {
                size_t i;
                for (i = sf->witness_count; i-- > 0; ) {
                    if (sf->witness[i].kind == SAFETY_WITNESS_CRASH) {
                        sf->distress.crash_witness_index = (int32_t)i;
                        break;
                    }
                }
            }
            distress_refresh_position(sf, vs, tick);
        }
        /* SENT stands: the first call for help is the one
         * being beaconed. */
    }

    if (sf->distress_state == SAFETY_DISTRESS_QUEUED) {
        if (in->distress_link_up) {
            /* The send carries the position as of the send
             * tick - store-and-forward tells where the car is
             * when the words leave, not when they were queued. */
            distress_refresh_position(sf, vs, tick);
            sf->distress.sent_tick = tick;
            sf->distress_state = SAFETY_DISTRESS_SENT;
            sf->distress_last_beacon_tick = tick;
            distress_seal(sf, tick, SAFETY_WF_SENT);
        } else if (tick - sf->distress_last_attempt_tick >=
                   SAFETY_DISTRESS_RETRY_TICKS) {
            /* The dead link refused another attempt. The
             * attempt is counted, not recorded - and the
             * message is NOT dropped. It waits. */
            sf->distress_retry_count++;
            sf->distress_last_attempt_tick = tick;
        }
    } else if (sf->distress_state == SAFETY_DISTRESS_SENT) {
        if (ack) {
            sf->distress.ack_tick = tick;
            sf->distress_state = SAFETY_DISTRESS_ACKED;
            distress_seal(sf, tick, SAFETY_WF_ACKED);
        } else if (tick - sf->distress_last_beacon_tick >=
                   SAFETY_DISTRESS_BEACON_TICKS) {
            /* The locator beacon: the same message, out
             * again, with the position as of now. */
            distress_refresh_position(sf, vs, tick);
            sf->distress_beacon_count++;
            sf->distress_last_beacon_tick = tick;
            distress_seal(sf, tick, SAFETY_WF_BEACON);
        }
    }
}

int safety_distress_get(const safety_state_t *sf,
                        safety_distress_msg_t *out)
{
    if (sf == NULL || out == NULL ||
        sf->distress_state == SAFETY_DISTRESS_IDLE) {
        return -1;
    }
    *out = sf->distress;
    return 0;
}

/* ------------------------------------------------------------------ */
/* The per-tick run                                                    */
/* ------------------------------------------------------------------ */

void safety_run(safety_state_t *sf, vehicle_state_t *vs,
                safety_inputs_t *in)
{
    uint32_t tick;
    uint32_t mask;
    int pos;
    int zone;
    int parked;
    int started = 0;   /* a sequence began this run: its first
                          step already landed, so the advance
                          below must not take a second one        */

    if (sf == NULL || in == NULL) {
        return;
    }
    tick = (vs != NULL) ? vs->tick : 0;

    /* Parked, for section 10: locked, engine off. Read from
     * the vehicle truth, never from a second copy. */
    parked = (vs != NULL && !vs->actuators.engine_running &&
              vs->actuators.doors_locked);

    /* --- Damage impacts (section 9) -------------------------------
     * Consumed exactly once, like the shock. While the sensors
     * are shut down they register nothing at all - the gap
     * records are the whole account of the window. */
    mask = in->impact_mask;
    in->impact_mask = 0;
    if (sf->sensors_enabled) {
        for (pos = 0; pos < SAFETY_POS_COUNT; pos++) {
            double mag;
            safety_damage_t *d;
            safety_witness_t rec;
            int is_hit;

            if ((mask & (1u << pos)) == 0) {
                continue;
            }
            mag = in->impact_mag[pos];
            if (mag < SAFETY_CONTACT_MIN_MAG) {
                continue;   /* a brush: not even a contact */
            }
            is_hit = (mag >= VS_SHOCK_ALERT_MIN);
            d = &sf->damage[pos];
            /* The mark only ever upgrades on its own: a later
             * contact never washes a hit back to orange. */
            if (is_hit) {
                d->mark = SAFETY_MARK_HIT;
            } else if (d->mark == SAFETY_MARK_NONE) {
                d->mark = SAFETY_MARK_CONTACT;
            }
            d->last_tick = tick;
            d->last_magnitude = mag;
            d->hit_count++;

            memset(&rec, 0, sizeof(rec));
            rec.tick = tick;
            rec.kind = SAFETY_WITNESS_DAMAGE;
            rec.position = (uint8_t)pos;
            rec.magnitude = mag;

            /* Section 10: a hit while parked wakes the struck
             * side's cameras - and the footage rides THIS
             * record, the same sealed event. */
            if (parked && is_hit) {
                sf->cameras[pos].recording = 1;
                sf->cameras[pos].face_zoom = 1;
                sf->cameras[pos].plate_zoom = 1;
                sf->parking_hit_active = 1;
                rec.flags |= SAFETY_WF_CAMERA;
            }
            witness_append(sf, &rec);

            /* Section 12 trigger: a crash-grade impact starts
             * the sequence (unless one is already running). */
            if (mag >= VS_SHOCK_DEPLOY_MIN &&
                (sf->crash_phase == SAFETY_CRASH_IDLE ||
                 sf->crash_phase == SAFETY_CRASH_DONE)) {
                crash_start(sf, vs, in, tick,
                            (safety_position_t)pos, mag);
                started = 1;
            }
        }
    }

    /* --- Airbag trigger (section 12 over section 8's piece) -------
     * A crash the damage sensors did not grade (or graded while
     * shut down) still starts the sequence when the bags have
     * fired: the deployment is the impact's own word. Once per
     * deployment - a sequence that already ran for it does not
     * run again while the bags stay deployed. */
    if (vs != NULL &&
        vs->actuators.airbags_status == VS_AIRBAGS_DEPLOYED &&
        sf->crash_phase == SAFETY_CRASH_IDLE) {
        /* The magnitude is the shock the vehicle model last
         * consumed - the deployment's own measurement. The
         * position is recorded FRONT: the deployment carries
         * no side, and the record must not invent one beyond
         * the default it names here. */
        crash_start(sf, vs, in, tick, SAFETY_POS_FRONT,
                    vs->sensors.shock_mag);
        started = 1;
    }

    /* --- Suppression answer (section 11) --------------------------
     * Runs every tick, crash or no crash: a valve fires only
     * on direct flame heat at that valve, and only the burning
     * zone discharges. A spent valve cannot fire again, and an
     * empty tank feeds nothing. */
    if (sf->tank != SAFETY_TANK_EMPTY) {
        for (zone = 0; zone < SAFETY_SUPPRESSION_ZONES; zone++) {
            safety_witness_t rec;

            if (!in->flame_heat[zone] || sf->zone_discharged[zone]) {
                continue;
            }
            sf->zone_discharged[zone] = 1;
            sf->suppression_shown[zone] = 1;
            sf->discharge_count++;
            memset(&rec, 0, sizeof(rec));
            rec.tick = tick;
            rec.kind = SAFETY_WITNESS_SUPPRESSION;
            rec.position = (uint8_t)zone;
            witness_append(sf, &rec);
        }
    }
    /* The melt: the line itself fails, the melt point becomes
     * the nozzle, and the entire tank goes in that area. */
    if (in->line_melt && !sf->melt_dumped &&
        sf->tank != SAFETY_TANK_EMPTY) {
        safety_witness_t rec;

        sf->melt_dumped = 1;
        sf->discharge_count++;
        if (in->melt_zone < SAFETY_SUPPRESSION_ZONES) {
            sf->suppression_shown[in->melt_zone] = 1;
        }
        memset(&rec, 0, sizeof(rec));
        rec.tick = tick;
        rec.kind = SAFETY_WITNESS_SUPPRESSION;
        rec.position = in->melt_zone;
        rec.flags |= SAFETY_WF_MELT;
        witness_append(sf, &rec);
    }
    /* The tank's truth, derived: the melt or the last zone
     * empties it; any discharge spends it. */
    {
        int spent = 0;
        int all = 1;

        for (zone = 0; zone < SAFETY_SUPPRESSION_ZONES; zone++) {
            if (sf->zone_discharged[zone]) {
                spent = 1;
            } else {
                all = 0;
            }
        }
        if (sf->melt_dumped || all) {
            sf->tank = SAFETY_TANK_EMPTY;
        } else if (spent) {
            sf->tank = SAFETY_TANK_PARTIAL;
        } else {
            sf->tank = SAFETY_TANK_FULL;
        }
    }

    /* --- The crash sequence's next step (section 12) -------------- */
    if (!started) {
        crash_advance(sf, in, tick);
    }

    /* --- The distress dispatch (section 12's tail) ----------------
     * Last in the run: it arms on the tick a sequence completes,
     * which is a tick crash_advance just settled. */
    distress_run(sf, vs, in, tick);
}

/* ------------------------------------------------------------------ */
/* Owner commands                                                      */
/* ------------------------------------------------------------------ */

int safety_sensors_set_enabled(safety_state_t *sf,
                               const vehicle_state_t *vs,
                               int enabled)
{
    safety_witness_t rec;
    uint32_t tick = (vs != NULL) ? vs->tick : 0;

    if (sf == NULL) {
        return 1;
    }
    if ((enabled != 0) == (sf->sensors_enabled != 0)) {
        return 1;   /* already as asked: no record for a no-op */
    }
    memset(&rec, 0, sizeof(rec));
    rec.tick = tick;
    if (!enabled) {
        sf->sensors_enabled = 0;
        sf->gap_open = 1;
        sf->gap_id++;
        rec.kind = SAFETY_WITNESS_GAP_OPEN;
        rec.gap_id = sf->gap_id;
    } else {
        sf->sensors_enabled = 1;
        sf->gap_open = 0;
        rec.kind = SAFETY_WITNESS_GAP_CLOSE;
        rec.gap_id = sf->gap_id;
    }
    witness_append(sf, &rec);
    return 0;
}

int safety_diagram_clear_damage(safety_state_t *sf,
                                safety_position_t pos)
{
    if (sf == NULL || pos < 0 || pos >= SAFETY_POS_COUNT) {
        return -1;
    }
    if (sf->damage[pos].mark == SAFETY_MARK_NONE) {
        return 1;
    }
    sf->damage[pos].mark = SAFETY_MARK_NONE;
    return 0;
}

int safety_diagram_clear_suppression(safety_state_t *sf, int zone)
{
    if (sf == NULL || zone < 0 || zone >= SAFETY_SUPPRESSION_ZONES) {
        return -1;
    }
    if (!sf->suppression_shown[zone]) {
        return 1;
    }
    sf->suppression_shown[zone] = 0;
    return 0;
}

void safety_diagram_clear_all(safety_state_t *sf)
{
    int i;

    if (sf == NULL) {
        return;
    }
    for (i = 0; i < SAFETY_POS_COUNT; i++) {
        sf->damage[i].mark = SAFETY_MARK_NONE;
    }
    for (i = 0; i < SAFETY_SUPPRESSION_ZONES; i++) {
        sf->suppression_shown[i] = 0;
    }
}

void safety_parking_ack(safety_state_t *sf)
{
    int i;

    if (sf == NULL) {
        return;
    }
    for (i = 0; i < SAFETY_POS_COUNT; i++) {
        sf->cameras[i].recording = 0;
        sf->cameras[i].face_zoom = 0;
        sf->cameras[i].plate_zoom = 0;
    }
    sf->parking_hit_active = 0;
}
