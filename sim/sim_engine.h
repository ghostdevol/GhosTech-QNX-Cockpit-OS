/*
 * sim_engine.h - deterministic vehicle simulator for GhostScan QNX.
 *
 * The simulator stands in for the vehicle bus on the bench and in
 * QEMU: it evolves a vehicle_state_t the same way a healthy (or
 * deliberately unhealthy) car would, one tick at a time, so the
 * resource manager, the diagnostics service, and the dash all eat
 * the same data whether a car is attached or not.
 *
 * Determinism is a hard requirement, not a nicety: the engine is
 * tick-based with a fixed timestep (1 tick = 1 second, matching
 * the state model) and its own seeded PRNG (xorshift32). No wall
 * clock, no rand(). Same seed + same scenario = same run, byte
 * for byte, which is what makes the host tests - and a demo that
 * has to work on stage - possible.
 *
 * Each tick, in order: the base drive evolves, the scenario
 * overlay applies (faults are raised, sensors are driven), the
 * tick closes (pending faults mature or drop), and the state
 * model's automations run - the same pure functions the QNX
 * services will run, exercised here for real.
 *
 * Scenarios are selected by id:
 *   SCN_HEALTHY    a clean drive; no faults, no events, ever
 *   SCN_MISFIRE    cylinder 1 starts misfiring: P0301 pending,
 *                  then stored, and the rpm trace stumbles
 *   SCN_LEAN       fuel pressure sags, the throttle compensates,
 *                  P0171 lands stored
 *   SCN_RAIN       the moisture sensor climbs; the wipers answer
 *   SCN_DUSK       ambient light falls away; the dash dim and
 *                  the auto headlights answer
 *   SCN_SHOCK      one hard shock (plus one soft bump that must
 *                  NOT alert) - exactly one tamper event
 *   SCN_PROXIMITY  the owner's device walks from 200 ft to inside
 *                  the locator radius and back out; with the
 *                  authorized key the taillight blinks, without
 *                  it nothing happens
 *   SCN_CRASH      one crash-grade shock - the airbags deploy,
 *                  exactly one deployment event, no tamper
 *   SCN_SLOPE      parked on a slope (pitch and roll off level);
 *                  the leveling servos answer and the body
 *                  settles inside the deadband
 *   SCN_GLARE      midday glare climbs, holds, and falls away;
 *                  the rear tint answers up and back down
 *   SCN_NAV        a drive due north past two planted hazards;
 *                  the hazard-ahead readout picks the nearest,
 *                  follows it in, and clears after the pass
 *   SCN_TRAFFIC    radar traffic: a slower vehicle ahead closes
 *                  the gap until the collision warning raises,
 *                  then pulls away; a blind-spot pass on the
 *                  left only
 *   SCN_DAMAGE     the safety set's damage sensors: a contact on
 *                  the left (orange), then a real hit at the
 *                  rear (red) - the diagram answers both
 *   SCN_PARKING    parked, locked, engine off: a hit on the
 *                  right wakes that side's cameras and lands on
 *                  the sealed witness record
 *   SCN_FIRE       flame heat at one suppression zone (only
 *                  that zone discharges), then the loop line
 *                  melts and the whole tank goes at the melt
 *                  point
 *   SCN_DISTRESS   a crash with the server link DOWN at
 *                  impact: the crash sequence completes, the
 *                  distress message queues and waits
 *                  (store-and-forward), the wreck is towed so
 *                  the GPS creeps, the link returns and the
 *                  message sends with the position as of the
 *                  send, and the server's ack lands
 *
 * The safety set (safety.h) runs inside the same tick, after
 * the vehicle model's automations: the engine carries a
 * safety_state_t and the per-tick safety_inputs_t the overlays
 * fill. SCN_CRASH drives it too - the crash-grade hit feeds a
 * front damage impact, and the car is halted from tick 120, so
 * the crash sequence runs its order inside that scenario.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef SIM_ENGINE_H
#define SIM_ENGINE_H

#include "vehicle_state.h"
#include "safety.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SCN_HEALTHY = 0,
    SCN_MISFIRE,
    SCN_LEAN,
    SCN_RAIN,
    SCN_DUSK,
    SCN_SHOCK,
    SCN_PROXIMITY,
    SCN_CRASH,
    SCN_SLOPE,
    SCN_GLARE,
    SCN_NAV,
    SCN_TRAFFIC,
    SCN_DAMAGE,         /* 2026-12-04: the safety set           */
    SCN_PARKING,
    SCN_FIRE,
    SCN_DISTRESS,       /* 2026-12-04: the distress call        */
    SCN_COUNT
} sim_scenario_id_t;

typedef struct {
    vehicle_state_t   state;
    safety_state_t    safety;         /* the safety set's state   */
    safety_inputs_t   safety_inputs;  /* this tick's safety feed:
                                         refilled by sim_tick
                                         every tick (power on,
                                         nothing else) and bent
                                         by the overlays          */
    sim_scenario_id_t scenario;
    uint32_t          rng_state;      /* xorshift32 state           */
    uint32_t          tick;           /* ticks run so far           */
    int               owner_key_override; /* -1: scenario default;
                                             0/1: forced by the
                                             caller (tests, demo)   */
} sim_engine_t;

/*
 * Initialize an engine. seed 0 is accepted and replaced with a
 * fixed nonzero constant (xorshift32 has no zero state); the run
 * is still fully deterministic.
 */
void sim_init(sim_engine_t *e, uint32_t seed, sim_scenario_id_t scenario);

/* Advance the simulation one tick (one second). */
void sim_tick(sim_engine_t *e);

/* Advance n ticks. */
void sim_run(sim_engine_t *e, uint32_t ticks);

/* "HEALTHY" / "MISFIRE" / ... for logs and the demo script. */
const char *sim_scenario_name(sim_scenario_id_t scenario);

/*
 * Force the authorized-key flag the proximity scenario presents
 * (1 = the nearby device holds the owner's key, 0 = it does not).
 * Until this is called, the scenario uses its default (key
 * present). This is how the no-key case is tested and demoed.
 */
void sim_set_owner_key(sim_engine_t *e, int present);

/*
 * A hash of everything observable about the run: tick, live data,
 * all three DTC sets, sensors, actuators, tamper count. Two runs
 * with the same seed and scenario hash identically; that is the
 * determinism contract the tests hold.
 */
uint32_t sim_state_hash(const sim_engine_t *e);

#ifdef __cplusplus
}
#endif

#endif /* SIM_ENGINE_H */
