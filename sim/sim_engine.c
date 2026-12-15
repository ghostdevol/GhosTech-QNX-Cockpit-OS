/*
 * sim_engine.c - the deterministic simulator. See sim_engine.h
 * for the contract; this file is the drive, the scenarios, and
 * nothing else. All randomness comes from the engine's own
 * xorshift32, seeded at init.
 */
#include "sim_engine.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* PRNG                                                                */
/* ------------------------------------------------------------------ */

static uint32_t rng_next(sim_engine_t *e)
{
    uint32_t x = e->rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    e->rng_state = x;
    return x;
}

/* Uniform in [0, 1). */
static double rng_unit(sim_engine_t *e)
{
    return (double)(rng_next(e) >> 8) / 16777216.0;
}

/* Symmetric noise in [-amp, +amp). */
static double rng_noise(sim_engine_t *e, double amp)
{
    return (rng_unit(e) * 2.0 - 1.0) * amp;
}

static double clamp(double v, double lo, double hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

/* Move *v toward target by a fixed fraction of the gap, plus noise. */
static void approach(sim_engine_t *e, double *v, double target,
                     double rate, double noise)
{
    *v += (target - *v) * rate + rng_noise(e, noise);
}

/* ------------------------------------------------------------------ */
/* The base healthy drive                                              */
/*                                                                     */
/* One canned trip: idle warm-up, accelerate, cruise, slow back to     */
/* idle. Every scenario rides this drive unless it says otherwise;     */
/* the overlays below bend it. Targets are functions of the tick,      */
/* so the shape of the trip never depends on the PRNG - only the       */
/* texture does.                                                       */
/* ------------------------------------------------------------------ */

static void drive_targets(uint32_t t, double *speed, double *rpm,
                          double *load, double *throttle)
{
    if (t < 20) {                    /* warm-up idle */
        *speed = 0.0;     *rpm = 820.0;  *load = 22.0; *throttle = 14.0;
    } else if (t < 50) {             /* accelerate */
        *speed = 100.0;   *rpm = 2650.0; *load = 78.0; *throttle = 66.0;
    } else if (t < 400) {            /* cruise */
        *speed = 100.0;   *rpm = 2350.0; *load = 45.0; *throttle = 32.0;
    } else if (t < 430) {            /* slow down */
        *speed = 0.0;     *rpm = 900.0;  *load = 30.0; *throttle = 16.0;
    } else {                         /* idle again */
        *speed = 0.0;     *rpm = 820.0;  *load = 22.0; *throttle = 14.0;
    }
}

static void base_drive(sim_engine_t *e)
{
    vehicle_state_t *s = &e->state;
    double speed_t, rpm_t, load_t, throttle_t;

    drive_targets(e->tick, &speed_t, &rpm_t, &load_t, &throttle_t);

    approach(e, &s->live.speed_kmh, speed_t, 0.18, 0.6);
    approach(e, &s->live.rpm, rpm_t, 0.22, 28.0);
    approach(e, &s->live.load_pct, load_t, 0.20, 1.2);
    approach(e, &s->live.throttle_pct, throttle_t, 0.20, 1.0);
    s->live.load_pct = clamp(s->live.load_pct, 0.0, 100.0);
    s->live.throttle_pct = clamp(s->live.throttle_pct, 0.0, 100.0);

    /* Temperatures soak toward their working values. */
    approach(e, &s->live.coolant_c, 92.0, 0.020, 0.05);
    approach(e, &s->live.intake_c, 34.0, 0.010, 0.05);

    /* Manifold pressure follows load: near atmosphere at rest,
     * deep vacuum at idle, most of an atmosphere under power. */
    approach(e, &s->live.map_kpa, 28.0 + s->live.load_pct * 0.62,
             0.30, 0.8);

    /* Fuel pressure holds its rail value; SCN_LEAN bends this. */
    approach(e, &s->live.fuel_pressure_kpa, 350.0, 0.10, 3.0);

    /* Fuel burn follows the work the engine is doing: an idle
     * sip plus load and speed terms. At the cruise point
     * (100 km/h, 45% load) this is about 7.5 L/h - about
     * 31 mpg, the figure the economy tests check against. */
    s->live.fuel_rate_lph = 0.6 + s->live.load_pct * 0.075
                          + s->live.speed_kmh * 0.035;

    /* Charging voltage while the engine runs. */
    approach(e, &s->live.voltage, 14.1, 0.10, 0.06);

    /* The tank only ever empties; the odometer only ever climbs. */
    s->live.fuel_level_pct -= 0.0008 + s->live.speed_kmh * 0.00002;
    if (s->live.fuel_level_pct < 0.0) {
        s->live.fuel_level_pct = 0.0;
    }
    s->live.odometer_km += s->live.speed_kmh / 3600.0;

    /* Benign bench weather: dry, daylight, nobody near the car. */
    s->sensors.moisture_pct = 4;
    s->sensors.ambient_light_lux = 750.0;
    s->sensors.owner_distance_ft = 300.0;
    s->sensors.owner_key_present = 0;
}

/* ------------------------------------------------------------------ */
/* Scenario overlays                                                   */
/* ------------------------------------------------------------------ */

#define MISFIRE_START_TICK   60u
#define LEAN_DRIFT_TICK      45u
#define LEAN_FAULT_TICK      60u
#define SHOCK_TICK           30u
#define SHOCK_BUMP_TICK      90u
#define CRASH_TICK           30u
#define CRASH_BUMP_TICK      90u
#define CRASH_HALT_TICK      120u  /* SCN_CRASH: by here the car
                                      has slid to a stop, so the
                                      crash sequence's belt step
                                      can land                    */
#define DAMAGE_CONTACT_TICK  30u   /* SCN_DAMAGE                  */
#define DAMAGE_HIT_TICK      60u
#define PARKING_HIT_TICK     30u   /* SCN_PARKING                 */
#define FIRE_FLAME_TICK      30u   /* SCN_FIRE: flame at zone 3
                                      from here through tick 34   */
#define FIRE_MELT_TICK       90u   /* SCN_FIRE: the line melts
                                      at zone 7                   */
#define DISTRESS_IMPACT_TICK 30u   /* SCN_DISTRESS: the crash     */
#define DISTRESS_HALT_TICK   35u   /* SCN_DISTRESS: at rest       */
#define DISTRESS_TOW_TICK    60u   /* SCN_DISTRESS: the tow takes
                                      the wreck - the GPS starts
                                      creeping north            */
#define DISTRESS_LINK_TICK   90u   /* SCN_DISTRESS: the server
                                      link comes back           */
#define DISTRESS_ACK_TICK    110u  /* SCN_DISTRESS: the server's
                                      ack lands                 */
#define DISTRESS_TOW_STEP_DEG 0.0001 /* latitude creep per tick
                                      under tow (~11 m)         */

/* Slope (SCN_SLOPE): the parked stance, degrees off level. The
 * overlay recomputes the measured pitch/roll from the servo
 * positions - a full 100-point stance differential (one side's
 * pair at 100, the other's at 0) cancels SLOPE_FULL_DEG - so
 * the body answers its own servos and the loop closes. */
#define SLOPE_PITCH_DEG      3.5
#define SLOPE_ROLL_DEG       1.8
#define SLOPE_FULL_DEG       5.0

/* Nav (SCN_NAV): the route runs due north from this start; the
 * hazards are planted in sim_init (the table is loaded data,
 * set once, not bent per tick). The roadwork sits off the
 * route line but nearer the start; the pothole sits on it. */
#define NAV_START_LAT        45.0
#define NAV_START_LON       (-93.0)
#define NAV_ROADWORK_LAT     45.004047
#define NAV_ROADWORK_LON    (-92.996006)
#define NAV_POTHOLE_LAT      45.006296
#define NAV_POTHOLE_LON     (-93.0)
/* Metres per degree of latitude - the figure the overlay's
 * odometer-to-latitude conversion uses. */
#define NAV_M_PER_DEG_LAT    111194.9

static void overlay(sim_engine_t *e)
{
    vehicle_state_t *s = &e->state;
    uint32_t t = e->tick;

    switch (e->scenario) {
    case SCN_MISFIRE:
        if (t >= MISFIRE_START_TICK) {
            /* Cylinder 1 drops out: the fault is raised every
             * tick it persists, and the rpm trace stumbles on a
             * fixed pattern so the shake is visible in the data. */
            vs_fault_raise(s, "P0301");
            if (t % 7u == 3u) {
                s->live.rpm *= 0.82;
            }
        }
        break;

    case SCN_LEAN:
        if (t >= LEAN_DRIFT_TICK) {
            /* The pump is tiring: rail pressure sags toward a
             * floor and the throttle opens further to hold the
             * same speed - the trim drift, visible in live data
             * before any code lands. */
            double sag = 350.0 - (double)(t - LEAN_DRIFT_TICK) * 1.1;
            if (sag < 215.0) {
                sag = 215.0;
            }
            s->live.fuel_pressure_kpa = sag + rng_noise(e, 2.0);
            s->live.throttle_pct =
                clamp(s->live.throttle_pct +
                      clamp((double)(t - LEAN_DRIFT_TICK) * 0.2, 0.0, 12.0),
                      0.0, 100.0);
        }
        if (t >= LEAN_FAULT_TICK) {
            vs_fault_raise(s, "P0171");
        }
        break;

    case SCN_RAIN:
        /* Moisture climbs to a wet 88 and stays there. */
        s->sensors.moisture_pct =
            (t * 2u > 84u) ? 88 : (int)(4u + t * 2u);
        break;

    case SCN_DUSK:
        /* Daylight falls away to near dark over about a minute.
         * The ramp crosses the headlight on-threshold (60 lux)
         * on the way down, so a DUSK run ends with the dash
         * dimmed and the headlights on. */
        s->sensors.ambient_light_lux =
            (780.0 - (double)t * 13.0 < 15.0)
                ? 15.0
                : 780.0 - (double)t * 13.0;
        break;

    case SCN_SHOCK:
        if (t == SHOCK_TICK) {
            /* The hit: hard enough to be a break-in attempt. */
            s->sensors.shock_mag = 4.2;
            s->sensors.shock_tick = t;
            s->sensors.shock_pending = 1;
        } else if (t == SHOCK_BUMP_TICK) {
            /* A bump - a door slam nearby, a cart. Below the
             * threshold; the automation must let it pass. */
            s->sensors.shock_mag = 1.2;
            s->sensors.shock_tick = t;
            s->sensors.shock_pending = 1;
        }
        break;

    case SCN_CRASH:
        if (t == CRASH_TICK) {
            /* The crash: past the deployment threshold. The
             * airbags deploy; no tamper event may come out of
             * the same hit. The safety set sees the same impact
             * at the front - its crash sequence starts here. */
            s->sensors.shock_mag = 8.5;
            s->sensors.shock_tick = t;
            s->sensors.shock_pending = 1;
            e->safety_inputs.impact_mag[SAFETY_POS_FRONT] = 8.5;
            e->safety_inputs.impact_mask |=
                (1u << SAFETY_POS_FRONT);
        } else if (t == CRASH_BUMP_TICK) {
            /* The same soft bump as SCN_SHOCK: after a
             * deployment it must not add an event of either
             * kind. */
            s->sensors.shock_mag = 1.2;
            s->sensors.shock_tick = t;
            s->sensors.shock_pending = 1;
        }
        if (t >= CRASH_HALT_TICK) {
            /* The wreck has come to rest: the crash sequence's
             * belt step may land from here on. */
            e->safety_inputs.vehicle_halted = 1;
        }
        break;

    case SCN_DAMAGE:
        if (t == DAMAGE_CONTACT_TICK) {
            /* A contact on the left: a cart kissed the door.
             * Under the hit line - the diagram marks orange. */
            e->safety_inputs.impact_mag[SAFETY_POS_LEFT] = 1.2;
            e->safety_inputs.impact_mask |= (1u << SAFETY_POS_LEFT);
        } else if (t == DAMAGE_HIT_TICK) {
            /* A real hit at the rear: over the hit line, under
             * crash grade. The diagram marks red. */
            e->safety_inputs.impact_mag[SAFETY_POS_REAR] = 4.0;
            e->safety_inputs.impact_mask |= (1u << SAFETY_POS_REAR);
        }
        break;

    case SCN_PARKING:
        /* Parked the whole run: engine off, doors locked, at
         * rest - the low-power watch's posture. The base drive
         * is overridden every tick, after it runs. */
        s->actuators.engine_running = 0;
        s->actuators.doors_locked = 1;
        s->live.speed_kmh = 0.0;
        if (t == PARKING_HIT_TICK) {
            /* The parking-lot hit, on the right: hit-grade, so
             * that side's cameras wake. */
            e->safety_inputs.impact_mag[SAFETY_POS_RIGHT] = 4.5;
            e->safety_inputs.impact_mask |=
                (1u << SAFETY_POS_RIGHT);
        }
        break;

    case SCN_FIRE:
        if (t >= FIRE_FLAME_TICK && t < FIRE_FLAME_TICK + 5u) {
            /* Direct flame heat at zone 3's valve, held for a
             * few ticks: the valve fires on the first of them
             * and the spent valve cannot fire again. */
            e->safety_inputs.flame_heat[3] = 1;
        }
        if (t == FIRE_MELT_TICK) {
            /* The loop line itself melts through at zone 7:
             * the melt point becomes the nozzle. */
            e->safety_inputs.line_melt = 1;
            e->safety_inputs.melt_zone = 7;
        }
        break;

    case SCN_DISTRESS:
        if (t == DISTRESS_IMPACT_TICK) {
            /* The crash, through the safety feed only: the
             * sequence runs and the distress call is the
             * subject - the vehicle model's own shock path
             * (and its airbag push) is SCN_CRASH's story, not
             * this one's. */
            e->safety_inputs.impact_mag[SAFETY_POS_FRONT] = 8.5;
            e->safety_inputs.impact_mask |=
                (1u << SAFETY_POS_FRONT);
        }
        if (t >= DISTRESS_HALT_TICK) {
            e->safety_inputs.vehicle_halted = 1;
        }
        if (t < DISTRESS_LINK_TICK) {
            /* The crash took the link with it: the distress
             * message must store-and-forward. */
            e->safety_inputs.distress_link_up = 0;
        }
        if (t >= DISTRESS_TOW_TICK) {
            /* The tow takes the wreck north: the position the
             * beacon reports must move with it. */
            s->sensors.gps_lat_deg =
                NAV_START_LAT +
                (double)(t - DISTRESS_TOW_TICK) *
                    DISTRESS_TOW_STEP_DEG;
            s->sensors.gps_lon_deg = NAV_START_LON;
        }
        if (t == DISTRESS_ACK_TICK) {
            e->safety_inputs.distress_ack = 1;
        }
        break;

    case SCN_SLOPE: {
        /* The stance, corrected by what the servos have done:
         * the front/rear stance differential works against
         * pitch, the left/right differential against roll. */
        double pitch_lift =
            (((s->actuators.servo_rl_pct + s->actuators.servo_rr_pct)
              - (s->actuators.servo_fl_pct + s->actuators.servo_fr_pct))
             / 2.0) / 100.0 * SLOPE_FULL_DEG;
        double roll_lift =
            (((s->actuators.servo_fr_pct + s->actuators.servo_rr_pct)
              - (s->actuators.servo_fl_pct + s->actuators.servo_rl_pct))
             / 2.0) / 100.0 * SLOPE_FULL_DEG;
        s->sensors.veh_pitch_deg = SLOPE_PITCH_DEG - pitch_lift;
        s->sensors.veh_roll_deg = SLOPE_ROLL_DEG - roll_lift;
        break;
    }

    case SCN_GLARE:
        /* Midday: the light climbs to full glare, holds, and
         * falls away into dusk. The tint band (800-2500 lux)
         * is crossed both ways. */
        if (t < 60u) {
            s->sensors.ambient_light_lux = 700.0 + (double)t * 38.0;
        } else if (t < 120u) {
            s->sensors.ambient_light_lux = 3000.0;
        } else if (t < 180u) {
            s->sensors.ambient_light_lux =
                3000.0 - (double)(t - 120u) * 48.34;
        } else {
            s->sensors.ambient_light_lux = 100.0;
        }
        break;

    case SCN_NAV:
        /* Due north along the meridian: latitude is the
         * odometer in disguise. The position starts where
         * sim_init put it and rides the drive. */
        s->sensors.gps_lat_deg =
            NAV_START_LAT + s->live.odometer_km * 1000.0 / NAV_M_PER_DEG_LAT;
        s->sensors.gps_lon_deg = NAV_START_LON;
        s->sensors.gps_heading_deg = 0.0;
        break;

    case SCN_TRAFFIC:
        /* A slower vehicle ahead: no target, then a target at
         * 120 m drifting closer, then a hard close (TTC under
         * the warning line) down to 8 m, then it pulls away
         * and the range opens past the readout's reach. A
         * blind-spot pass on the left only, late in the run. */
        if (t < 40u) {
            s->sensors.radar_fwd_distance_m = VS_RADAR_NO_TARGET_M;
            s->sensors.radar_fwd_rel_speed_mps = 0.0;
        } else if (t < 80u) {
            s->sensors.radar_fwd_rel_speed_mps = 2.5;
            s->sensors.radar_fwd_distance_m =
                120.0 - 2.5 * (double)(t - 40u);
        } else if (t < 82u) {
            s->sensors.radar_fwd_rel_speed_mps = 12.0;
            s->sensors.radar_fwd_distance_m =
                20.0 - 12.0 * (double)(t - 80u);
        } else {
            s->sensors.radar_fwd_rel_speed_mps = -10.0;
            s->sensors.radar_fwd_distance_m =
                8.0 + 10.0 * (double)(t - 81u);
        }
        s->sensors.radar_blind_left = (t >= 85u && t < 110u) ? 1 : 0;
        s->sensors.radar_blind_right = 0;
        break;

    case SCN_PROXIMITY: {
        /* The owner walks the parking lot: 200 ft out, in to 18,
         * a pause at the car, back out to 200. */
        double d;
        if (t < 20u) {
            d = 200.0;
        } else if (t < 51u) {
            d = 200.0 - (double)(t - 20u) * 6.0;
            if (d < 18.0) {
                d = 18.0;
            }
        } else if (t < 110u) {
            d = 18.0;
        } else if (t < 141u) {
            d = 18.0 + (double)(t - 110u) * 6.0;
            if (d > 200.0) {
                d = 200.0;
            }
        } else {
            d = 200.0;
        }
        s->sensors.owner_distance_ft = d;
        s->sensors.owner_key_present =
            (e->owner_key_override >= 0) ? e->owner_key_override : 1;
        break;
    }

    case SCN_HEALTHY:
    case SCN_COUNT:
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Engine                                                              */
/* ------------------------------------------------------------------ */

void sim_init(sim_engine_t *e, uint32_t seed, sim_scenario_id_t scenario)
{
    if (e == NULL) {
        return;
    }
    memset(e, 0, sizeof(*e));
    vs_init(&e->state);
    safety_init(&e->safety);
    e->scenario = scenario;
    e->rng_state = (seed != 0u) ? seed : 0x9E3779B9u;
    e->tick = 0;
    e->owner_key_override = -1;

    /* The canned trip is a drive: the engine is running. */
    e->state.actuators.engine_running = 1;
    e->state.live.rpm = 820.0;
    e->state.live.map_kpa = 34.0;

    if (scenario == SCN_NAV) {
        /* The route starts here, and the hazard reports are
         * loaded once, the way the data layer will load them:
         * roadwork about 450 m along-track and ~314 m east
         * (severity 3), a pothole on the route line at 700 m
         * (severity 2). The roadwork is nearer first; the
         * pothole wins once the car draws level with it. */
        e->state.sensors.gps_lat_deg = NAV_START_LAT;
        e->state.sensors.gps_lon_deg = NAV_START_LON;
        vs_hazard_add(&e->state, VS_HAZARD_ROADWORK, 3,
                      NAV_ROADWORK_LAT, NAV_ROADWORK_LON, 20.0);
        vs_hazard_add(&e->state, VS_HAZARD_POTHOLE, 2,
                      NAV_POTHOLE_LAT, NAV_POTHOLE_LON, 10.0);
    }

    if (scenario == SCN_DISTRESS) {
        /* The wreck starts where the nav route starts: a
         * known position for the beacon tests to read. */
        e->state.sensors.gps_lat_deg = NAV_START_LAT;
        e->state.sensors.gps_lon_deg = NAV_START_LON;
    }
}

void sim_tick(sim_engine_t *e)
{
    if (e == NULL) {
        return;
    }
    /* The safety feed starts clean every tick - power on,
     * nothing else - and the overlay bends it, the same way
     * the base drive starts benign and the overlay bends it. */
    memset(&e->safety_inputs, 0, sizeof(e->safety_inputs));
    e->safety_inputs.power_available = 1;
    e->safety_inputs.distress_link_up = 1;   /* the server link
                                                stands up unless
                                                an overlay drops
                                                it              */
    base_drive(e);
    overlay(e);
    vs_tick_end(&e->state);
    vs_automations_run(&e->state);
    safety_run(&e->safety, &e->state, &e->safety_inputs);
    e->tick++;
}

void sim_run(sim_engine_t *e, uint32_t ticks)
{
    uint32_t i;

    if (e == NULL) {
        return;
    }
    for (i = 0; i < ticks; i++) {
        sim_tick(e);
    }
}

void sim_set_owner_key(sim_engine_t *e, int present)
{
    if (e == NULL) {
        return;
    }
    e->owner_key_override = present ? 1 : 0;
}

const char *sim_scenario_name(sim_scenario_id_t scenario)
{
    switch (scenario) {
    case SCN_HEALTHY:   return "HEALTHY";
    case SCN_MISFIRE:   return "MISFIRE";
    case SCN_LEAN:      return "LEAN";
    case SCN_RAIN:      return "RAIN";
    case SCN_DUSK:      return "DUSK";
    case SCN_SHOCK:     return "SHOCK";
    case SCN_PROXIMITY: return "PROXIMITY";
    case SCN_CRASH:     return "CRASH";
    case SCN_SLOPE:     return "SLOPE";
    case SCN_GLARE:     return "GLARE";
    case SCN_NAV:       return "NAV";
    case SCN_TRAFFIC:   return "TRAFFIC";
    case SCN_DAMAGE:    return "DAMAGE";
    case SCN_PARKING:   return "PARKING";
    case SCN_FIRE:      return "FIRE";
    case SCN_DISTRESS:  return "DISTRESS";
    case SCN_COUNT:     return "COUNT";
    default:            return "UNKNOWN";
    }
}

/* ------------------------------------------------------------------ */
/* State hash (FNV-1a over quantized observables)                      */
/* ------------------------------------------------------------------ */

static uint32_t hash_u32(uint32_t h, uint32_t v)
{
    int i;

    for (i = 0; i < 4; i++) {
        h ^= (v >> (i * 8)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

static uint32_t hash_q(uint32_t h, double v, double scale)
{
    return hash_u32(h, (uint32_t)(v * scale + 0.5));
}

static uint32_t hash_set(uint32_t h, const vs_dtc_set_t *set)
{
    size_t i;
    int j;

    h = hash_u32(h, (uint32_t)set->count);
    for (i = 0; i < set->count; i++) {
        for (j = 0; j < 5; j++) {
            h ^= (uint32_t)(unsigned char)set->codes[i][j];
            h *= 16777619u;
        }
    }
    return h;
}

uint32_t sim_state_hash(const sim_engine_t *e)
{
    const vehicle_state_t *s;
    uint32_t h = 2166136261u;

    if (e == NULL) {
        return 0;
    }
    s = &e->state;

    h = hash_u32(h, e->tick);
    h = hash_q(h, s->live.rpm, 10.0);
    h = hash_q(h, s->live.speed_kmh, 10.0);
    h = hash_q(h, s->live.coolant_c, 10.0);
    h = hash_q(h, s->live.intake_c, 10.0);
    h = hash_q(h, s->live.throttle_pct, 10.0);
    h = hash_q(h, s->live.load_pct, 10.0);
    h = hash_q(h, s->live.fuel_level_pct, 100.0);
    h = hash_q(h, s->live.fuel_pressure_kpa, 10.0);
    h = hash_q(h, s->live.map_kpa, 10.0);
    h = hash_q(h, s->live.voltage, 100.0);
    h = hash_q(h, s->live.odometer_km, 1000.0);

    h = hash_set(h, &s->stored);
    h = hash_set(h, &s->pending);
    h = hash_set(h, &s->permanent);

    h = hash_u32(h, (uint32_t)s->sensors.moisture_pct);
    h = hash_q(h, s->sensors.ambient_light_lux, 10.0);
    h = hash_q(h, s->sensors.owner_distance_ft, 10.0);
    h = hash_u32(h, (uint32_t)s->sensors.owner_key_present);
    h = hash_u32(h, (uint32_t)s->sensors.srs_fault);
    h = hash_q(h, s->sensors.veh_pitch_deg, 100.0);
    h = hash_q(h, s->sensors.veh_roll_deg, 100.0);
    /* Offsets keep the quantized values positive for hash_q. */
    h = hash_q(h, s->sensors.gps_lat_deg + 90.0, 10000.0);
    h = hash_q(h, s->sensors.gps_lon_deg + 180.0, 10000.0);
    h = hash_q(h, s->sensors.radar_fwd_distance_m + 2.0, 10.0);
    h = hash_q(h, s->sensors.radar_fwd_rel_speed_mps + 50.0, 10.0);
    h = hash_u32(h, (uint32_t)s->sensors.radar_blind_left);
    h = hash_u32(h, (uint32_t)s->sensors.radar_blind_right);
    h = hash_q(h, s->live.fuel_rate_lph, 100.0);

    h = hash_u32(h, (uint32_t)s->actuators.wipers);
    h = hash_u32(h, (uint32_t)s->actuators.dash_dim_pct);
    h = hash_u32(h, (uint32_t)s->actuators.headlights_on);
    h = hash_u32(h, s->actuators.tamper_count);
    h = hash_u32(h, (uint32_t)s->actuators.locator_active);
    h = hash_u32(h, (uint32_t)s->actuators.locator_seconds_left);
    h = hash_u32(h, (uint32_t)s->actuators.hazards_active);
    h = hash_u32(h, (uint32_t)s->actuators.hvac_mode);
    h = hash_u32(h, (uint32_t)s->actuators.hvac_fan_pct);
    h = hash_u32(h, (uint32_t)s->actuators.airbags_status);
    h = hash_u32(h, s->actuators.airbag_deploy_count);
    h = hash_u32(h, (uint32_t)s->actuators.fender_lights_on);
    h = hash_u32(h, (uint32_t)s->actuators.rear_tint_pct);
    h = hash_u32(h, (uint32_t)s->actuators.at_level);
    h = hash_q(h, s->actuators.servo_fl_pct, 10.0);
    h = hash_q(h, s->actuators.servo_rr_pct, 10.0);
    h = hash_q(h, s->actuators.trip_distance_km, 1000.0);
    h = hash_q(h, s->actuators.fuel_economy_mpg, 10.0);
    h = hash_u32(h, (uint32_t)s->actuators.hazard_ahead_active);
    h = hash_q(h, s->actuators.hazard_ahead_distance_m, 10.0);
    h = hash_u32(h, (uint32_t)s->actuators.fwd_obstacle_active);
    h = hash_u32(h, (uint32_t)s->actuators.collision_warning);
    h = hash_u32(h, (uint32_t)s->actuators.blind_left_active);
    h = hash_u32(h, (uint32_t)s->actuators.blind_right_active);
    h = hash_u32(h, (uint32_t)vs_event_count(s));

    return h;
}
