/*
 * vehicle_state.h - the vehicle-state model for GhostScan QNX.
 *
 * One struct is the whole truth about the vehicle: live data, the
 * three DTC sets, the simulator sensor inputs, the actuator and
 * automation state, and the events outbox. Every process in the
 * QNX build shares this shape - the resource manager fills it from
 * the bus (or, on the bench, the simulator fills it), the
 * diagnostics service reads it, PPS publishes it, the dash draws
 * from it. If a value matters, it lives here exactly once.
 *
 * Presentation law, encoded: diagnostics are PULL, never push.
 * The state engine emits exactly two kinds of event - the
 * tamper alert the owner asked for, and the airbag deployment
 * alert (a crash is the other thing that cannot wait to be
 * pulled). Everything else (codes, drift, live values, hazard
 * and radar readouts) is read from state by whoever wants it,
 * when they want it. There are deliberately no other event
 * types, and the tests hold that line.
 *
 * Units are OBD-II Mode 01 native: speed km/h, temperatures degC,
 * pressures kPa, distance for the odometer in km. The dash converts
 * for display; the model does not.
 *
 * Time in this model is ticks: one tick is one second. The
 * simulator advances one tick per step; on the vehicle the
 * resource manager will tick the same way.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef VEHICLE_STATE_H
#define VEHICLE_STATE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Live data (OBD-II Mode 01 style)                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    double rpm;               /* engine speed, rev/min                */
    double speed_kmh;         /* vehicle speed                        */
    double coolant_c;         /* engine coolant temperature           */
    double intake_c;          /* intake air temperature               */
    double throttle_pct;      /* throttle position, 0-100             */
    double load_pct;          /* calculated engine load, 0-100        */
    double fuel_level_pct;    /* fuel in the tank, 0-100              */
    double fuel_rate_lph;     /* fuel consumption rate, litres/hour   */
    double fuel_pressure_kpa; /* fuel rail pressure                   */
    double map_kpa;           /* manifold absolute pressure           */
    double voltage;           /* system (battery/charging) voltage    */
    double odometer_km;       /* total distance travelled             */
} vs_live_t;

/* ------------------------------------------------------------------ */
/* DTC sets                                                            */
/*                                                                     */
/* Three sets, as the standard keeps them:                             */
/*   stored    - confirmed faults; this is what lights the lamp.       */
/*   pending   - a fault seen once, not yet confirmed.                 */
/*   permanent - confirmed faults the ECU keeps until it has itself    */
/*               verified the repair; a scan tool cannot clear them.   */
/*               (At this layer the set still offers add/remove -      */
/*               the self-clear policy belongs to the service that     */
/*               owns the set, not to the container.)                  */
/*                                                                     */
/* Promotion rule (defined here, held by the tests): a pending         */
/* fault is promoted to stored when it is raised on                  */
/* VS_PROMOTE_STREAK consecutive ticks. A pending fault that is NOT    */
/* raised on the next tick is dropped from pending - it did not        */
/* repeat, so it never matures. Raise faults with vs_fault_raise()     */
/* once per tick and close every tick with vs_tick_end().              */
/* ------------------------------------------------------------------ */

#define VS_DTC_SET_MAX   16   /* codes per set                        */
#define VS_PROMOTE_STREAK 2   /* consecutive ticks pending -> stored  */

typedef struct {
    char   codes[VS_DTC_SET_MAX][6];  /* canonical 5-char codes + NUL */
    size_t count;
} vs_dtc_set_t;

/*
 * Add a code to a set. The code is validated and canonicalized
 * through dtc_normalize(), so "p0301" and "P0301" are the same
 * entry. Returns 0 if added, 1 if already present, -1 if the code
 * is malformed, -2 if the set is full.
 */
int vs_dtc_set_add(vs_dtc_set_t *set, const char *code);

/* Remove a code. Returns 0 if removed, 1 if not present, -1 malformed. */
int vs_dtc_set_remove(vs_dtc_set_t *set, const char *code);

/* 1 if the (canonicalized) code is in the set, else 0. */
int vs_dtc_set_contains(const vs_dtc_set_t *set, const char *code);

/* ------------------------------------------------------------------ */
/* Sensor inputs (simulated on the bench; wired on the vehicle)        */
/* ------------------------------------------------------------------ */

typedef struct {
    int    moisture_pct;       /* rain/moisture sensor, 0-100          */
    double ambient_light_lux;  /* LDR: ambient light level             */
    double shock_mag;          /* magnitude of the most recent shock   */
    uint32_t shock_tick;       /* tick the most recent shock landed    */
    int    shock_pending;      /* a shock landed and the tamper
                                  automation has not consumed it yet   */
    double owner_distance_ft;  /* owner's device distance, feet        */
    int    owner_key_present;  /* the device nearby holds the
                                  authorized owner's key - proximity
                                  alone never counts without this      */
    int    srs_fault;          /* the SRS module reports a fault
                                  (its own sensor/module self-check);
                                  feeds the airbag status, below     */
    double veh_pitch_deg;      /* body attitude: pitch, degrees;
                                  positive = nose up                   */
    double veh_roll_deg;       /* body attitude: roll, degrees;
                                  positive = right side down           */
    double gps_lat_deg;        /* position: latitude, degrees          */
    double gps_lon_deg;        /* position: longitude, degrees         */
    double gps_heading_deg;    /* direction of travel, degrees         */
    double radar_fwd_distance_m; /* forward radar target range, m;
                                  VS_RADAR_NO_TARGET_M = no target
                                  tracked (see the radar constants)  */
    double radar_fwd_rel_speed_mps; /* forward target relative
                                  speed, m/s; positive = closing
                                  (the gap is shrinking)             */
    int    radar_blind_left;   /* blind-spot occupancy, left         */
    int    radar_blind_right;  /* blind-spot occupancy, right        */
} vs_sensors_t;

/* ------------------------------------------------------------------ */
/* Actuators and automations                                           */
/* ------------------------------------------------------------------ */

typedef enum {
    VS_WIPERS_OFF = 0,
    VS_WIPERS_INTERMITTENT,
    VS_WIPERS_LOW,
    VS_WIPERS_HIGH
} vs_wipers_t;

/* Cabin HVAC mode - what the climate system is doing, as
 * opposed to the setpoint it aims at (climate_setpoint_c) and
 * the blower level (hvac_fan_pct). Three separate pieces of
 * state, three separate controls; see the manual-controls
 * functions below. */
typedef enum {
    VS_HVAC_OFF = 0,
    VS_HVAC_HEAT,
    VS_HVAC_AC
} vs_hvac_mode_t;

/* Airbag (SRS) system status. OK is the only quiet state:
 * FAULT means the module's own self-check is unhappy (the
 * sensors' srs_fault input), DEPLOYED means a crash fired the
 * bags. DEPLOYED latches - nothing in the model un-deploys a
 * bag; the module gets replaced, off-model. The status is
 * state, never a DTC: manufacturer SRS codes are a separate
 * table this project classifies but does not guess at. */
typedef enum {
    VS_AIRBAGS_OK = 0,
    VS_AIRBAGS_FAULT,
    VS_AIRBAGS_DEPLOYED
} vs_airbags_status_t;

/* Fender-light override: how the roadside coupling and the
 * owner's manual commands share one pair of lamps. FOLLOW =
 * the coupling drives the lamps; FORCE_ON / FORCE_OFF = a
 * manual command holds them until the roadside episode ends
 * (see the Fender rule in the automations block below). */
typedef enum {
    VS_FENDER_FOLLOW = 0,
    VS_FENDER_FORCE_ON,
    VS_FENDER_FORCE_OFF
} vs_fender_override_t;

typedef struct {
    vs_wipers_t wipers;
    int    dash_dim_pct;        /* dash dim level, 0-100              */
    int    headlights_on;       /* auto headlights, driven by the
                                   LDR with hysteresis (see the
                                   Headlights rule below). The flag
                                   is also the rule's memory: it
                                   holds between the thresholds, so
                                   it is state, not a derivation.   */
    int    tamper_raised;       /* tamper alert currently up          */
    unsigned tamper_count;      /* tamper alerts raised, total        */
    int    airbags_status;      /* a vs_airbags_status_t value        */
    int    airbag_fault_lamp;   /* the dash SRS lamp: lit for FAULT
                                   and for DEPLOYED, dark for OK      */
    unsigned airbag_deploy_count; /* deployments, total               */
    int    locator_active;      /* parking-lot locator blink running  */
    int    locator_seconds_left;/* blink time remaining, seconds      */
    int    locator_armed;       /* internal: blink may trigger again
                                   only after the owner has left the
                                   radius (edge-trigger bookkeeping)  */
    /* Remote-feature state (owner tier, set by signed commands). */
    int    doors_locked;
    int    windows_pct;         /* window opening as ONE aggregate:
                                   0 = all closed, 100 = all fully
                                   open. Decision: the model tracks
                                   the aggregate the driver commands;
                                   per-window detail, if a vehicle
                                   offers it, is a display concern.   */
    double climate_setpoint_c;  /* climate target temperature         */
    int    hvac_mode;           /* a vs_hvac_mode_t value: what the
                                   climate is doing (off/heat/AC) -
                                   the mode the setpoint belongs to  */
    int    hvac_fan_pct;        /* blower level, 0-100                */
    int    engine_running;      /* remote start state                 */
    int    hazards_active;      /* hazard flashers on. Manual only:
                                   no automation sets or clears this,
                                   and it shares nothing with the
                                   locator blink - separate lamps,
                                   separate state.                     */
    int    fender_lights_on;    /* inner fender well work lights -
                                   the tire-service lamps. Driven by
                                   the roadside coupling, or held by
                                   a manual command (see below).      */
    int    fender_override;     /* a vs_fender_override_t value: how
                                   the lamps are currently governed   */
    int    rear_tint_pct;       /* rear window tint, 0-100            */
    int    rear_tint_auto;      /* 1 = the tint rule drives the
                                   level; 0 = a manual level holds
                                   until AUTO is reselected           */
    double servo_fl_pct;        /* leveling servos, percent of travel,
                                   50 = neutral stance; one per corner */
    double servo_fr_pct;
    double servo_rl_pct;
    double servo_rr_pct;
    int    at_level;            /* pitch and roll both inside the
                                   leveling deadband                  */
    double fuel_economy_mpg;    /* instant readout: this tick's
                                   speed over this tick's fuel rate   */
    double trip_distance_km;    /* trip accumulators: integrated one
                                   tick at a time by the automations
                                   run, reset by vs_trip_reset()      */
    double trip_fuel_used_l;
    double trip_economy_mpg;    /* trip average, from the two
                                   accumulators above                 */
    int    hazard_ahead_active; /* GPS hazard layer: a reported
                                   hazard is inside the warning
                                   distance (see the hazard table)    */
    int    hazard_ahead_kind;   /* a vs_hazard_kind_t value;
                                   meaningful only when active        */
    int    hazard_ahead_severity; /* 1-3; only when active            */
    double hazard_ahead_distance_m; /* metres to the hazard centre;
                                   only when active                   */
    int    fwd_obstacle_active; /* radar: a forward target inside
                                   VS_RADAR_RANGE_M                   */
    double fwd_obstacle_distance_m; /* its range, m; VS_RADAR_NO_
                                   TARGET_M when no readout           */
    int    collision_warning;   /* radar: closing into danger (see
                                   the Radar rule below)              */
    int    blind_left_active;   /* blind-spot readouts, carried
                                   as-is from the radar sensors       */
    int    blind_right_active;
} vs_actuators_t;

/* ------------------------------------------------------------------ */
/* Events outbox - the push channel, and its two legal messages        */
/*                                                                     */
/* Exactly two event types exist: VS_EVENT_TAMPER (the owner asked     */
/* to be told about a break-in attempt) and VS_EVENT_AIRBAG_DEPLOYED   */
/* (a crash fired the bags - the other thing that cannot wait to       */
/* be pulled). Diagnostics never travel this queue: they are pulled    */
/* from state. The queue is written only by the shock handling in      */
/* vs_automations_run().                                               */
/* ------------------------------------------------------------------ */

#define VS_EVENT_QUEUE_MAX 8

typedef enum {
    VS_EVENT_TAMPER = 1,      /* a break-in-grade shock               */
    VS_EVENT_AIRBAG_DEPLOYED  /* a crash-grade shock: bags fired      */
} vs_event_type_t;

typedef struct {
    vs_event_type_t type;
    uint32_t        tick;       /* tick the event was raised          */
    double          shock_mag;  /* the shock that raised it (the
                                   crash magnitude, for a deployment) */
} vs_event_t;

typedef struct {
    vs_event_t items[VS_EVENT_QUEUE_MAX];
    size_t     head;            /* index of the oldest queued event   */
    size_t     count;
} vs_event_queue_t;

/* ------------------------------------------------------------------ */
/* GPS hazard table                                                    */
/*                                                                     */
/* Road hazards reported for the area the vehicle drives in:           */
/* potholes, bad tar, dangerous stretches, roadwork. Reports are       */
/* DATA loaded into the model (vs_hazard_add) - where reports come     */
/* from (a data feed, the owner's own marks) is a later data           */
/* piece, exactly as turn-by-turn routing and map data are a           */
/* later platform piece. The portable piece here is the model: a       */
/* fixed-capacity table, the distance math, and the hazard-ahead       */
/* readout the automations derive from it. The readout is PULLED       */
/* from state like every other readout - a hazard ahead is not a       */
/* push; the pushes stay tamper and airbag deployment.                 */
/* ------------------------------------------------------------------ */

#define VS_HAZARD_TABLE_MAX 16  /* reported hazards held at once      */
#define VS_HAZARD_WARN_M    500.0 /* warning distance, metres         */

typedef enum {
    VS_HAZARD_POTHOLE = 0,
    VS_HAZARD_BAD_TAR,          /* a rough tar patch                    */
    VS_HAZARD_DANGEROUS,        /* a dangerous stretch                  */
    VS_HAZARD_ROADWORK
} vs_hazard_kind_t;

typedef struct {
    int    kind;                /* a vs_hazard_kind_t value           */
    int    severity;            /* 1-3: 3 is the worst                */
    double lat_deg;
    double lon_deg;
    double radius_m;            /* the hazard's extent: the warning
                                   zone is VS_HAZARD_WARN_M plus
                                   this, so a wide hazard warns
                                   before its edge                    */
} vs_hazard_t;

/* The table's functions are declared with the rest of the
 * model API, below the state struct they operate on. */

/* ------------------------------------------------------------------ */
/* The state itself                                                    */
/* ------------------------------------------------------------------ */

/* Promotion bookkeeping for one pending fault. */
typedef struct {
    char code[6];
    int  streak;              /* consecutive ticks raised             */
    int  raised_this_tick;
} vs_pending_track_t;

typedef struct {
    vs_live_t          live;
    vs_dtc_set_t       stored;
    vs_dtc_set_t       pending;
    vs_dtc_set_t       permanent;
    vs_pending_track_t pending_track[VS_DTC_SET_MAX];
    size_t             pending_track_count;
    vs_sensors_t       sensors;
    vs_actuators_t     actuators;
    vs_hazard_t        hazards[VS_HAZARD_TABLE_MAX];
    size_t             hazard_count;
    vs_event_queue_t   events;
    uint32_t           tick;  /* ticks since init; 1 tick = 1 second  */
} vehicle_state_t;

/* Zero the state and set sane parked defaults. */
void vs_init(vehicle_state_t *s);

/*
 * Load one reported hazard into the table. Returns 0 if added,
 * -1 on a bad argument (severity outside 1-3, negative radius),
 * -2 if the table is full.
 */
int vs_hazard_add(vehicle_state_t *s, vs_hazard_kind_t kind,
                  int severity, double lat_deg, double lon_deg,
                  double radius_m);

/* "POTHOLE" / "BAD_TAR" / "DANGEROUS" / "ROADWORK" / "UNKNOWN". */
const char *vs_hazard_kind_name(vs_hazard_kind_t kind);

/*
 * Great-circle distance in metres between two positions
 * (haversine, mean earth radius). This is the exact math the
 * hazard readout uses - exposed so the tests can hold it
 * against known coordinate pairs.
 */
double vs_distance_m(double lat1_deg, double lon1_deg,
                     double lat2_deg, double lon2_deg);

/*
 * Raise a fault for this tick. Call once per tick for every fault
 * the vehicle currently exhibits. Returns 0 if the fault is now
 * pending, 1 if it was already stored, 2 if this raise promoted it
 * to stored, -1 if the code is malformed, -2 if a set is full.
 */
int vs_fault_raise(vehicle_state_t *s, const char *code);

/*
 * Scan-tool clear: remove a code from pending and stored.
 * Permanent codes are not touched (the ECU clears those itself).
 * Returns 0 if the code was removed from either set, 1 if it was
 * in neither, -1 if malformed.
 */
int vs_fault_clear(vehicle_state_t *s, const char *code);

/*
 * Close the tick: pending faults not raised this tick are dropped
 * (they did not repeat), streaks reset, and the tick counter
 * advances. Call exactly once per tick, after all vs_fault_raise()
 * calls for that tick.
 */
void vs_tick_end(vehicle_state_t *s);

/* ------------------------------------------------------------------ */
/* Automations - pure functions of state                               */
/*                                                                     */
/* These are the same rules the QNX services will run; the          */
/* simulator runs them inside its tick so the bench exercises the   */
/* real logic, not a copy of it:                                    */
/*                                                                     */
/*   Wipers:  moisture >= VS_WIPER_MOISTURE_ON turns them on; the   */
/*            level scales with moisture (intermittent / low /      */
/*            high at the thresholds below).                        */
/*   Dim:     dash dim is a direct function of ambient light -      */
/*            0 at VS_DIM_LUX_FULL or above, 100 at                 */
/*            VS_DIM_LUX_DARK or below, linear between.             */
/*   Headlights: auto headlights read the same LDR, with            */
/*            hysteresis - on at VS_HEADLIGHT_LUX_ON or below,     */
/*            off at VS_HEADLIGHT_LUX_OFF or above, and between    */
/*            the two the state holds, so a streetlight or a       */
/*            tunnel mouth cannot flicker them. The thresholds     */
/*            sit inside the dim band: the lights are on well      */
/*            before the dash is fully dim, and they stay on       */
/*            until the light is clearly back.                     */
/*   Tamper:  a pending shock at or above VS_SHOCK_ALERT_MIN        */
/*            raises the alert and emits exactly one event. A       */
/*            shock below the threshold is a bump, not a break-in:  */
/*            it is consumed silently.                              */
/*   Airbags: a pending shock at or above VS_SHOCK_DEPLOY_MIN is    */
/*            a crash, not a break-in: the bags DEPLOY (latched),   */
/*            the fault lamp lights, and exactly one                */
/*            VS_EVENT_AIRBAG_DEPLOYED is emitted - the design's    */
/*            second push. A crash is never also counted as a       */
/*            tamper. Below crash grade, the SRS module's own       */
/*            fault input (sensors.srs_fault) sets FAULT and the    */
/*            lamp; clear input returns the status to OK.           */
/*   Fender:  the tire-service lamps follow the roadside            */
/*            coupling - on while the hazards are on AND it is      */
/*            dark (the same LDR threshold that turns the           */
/*            headlights on) - unless a manual command holds        */
/*            them (vs_fender_override). A hazards on-to-off        */
/*            transition ends the episode and releases any hold     */
/*            back to FOLLOW.                                       */
/*   Level:   servo leveling (Daniel's spec: servos, not air).      */
/*            The servo positions are state, like the headlights    */
/*            flag: outside the deadband each run walks the         */
/*            corners toward level by a step proportional to the    */
/*            attitude error, clamped to travel; inside the         */
/*            deadband (at_level) the positions HOLD - the stance   */
/*            that leveled the vehicle is kept, and nothing         */
/*            hunts.                                                */
/*   Fuel:    the instant economy is this tick's speed over this    */
/*            tick's fuel rate, in mpg (the dash's units - the      */
/*            model converts this once, here). At a standstill,     */
/*            or with no fuel flow measured, the readout is 0:      */
/*            burning fuel and going nowhere IS 0 mpg, and an       */
/*            unmeasured flow claims nothing. The trip average      */
/*            integrates distance and fuel one tick at a time       */
/*            and divides the totals.                               */
/*   Tint:    rear window tint is a direct function of the LDR      */
/*            like the dash dim, but in the bright band: clear      */
/*            at VS_TINT_LUX_START or below, full at                */
/*            VS_TINT_LUX_FULL or above, linear between. A manual   */
/*            level (vs_rear_tint_set) holds against the rule       */
/*            until AUTO is reselected (vs_rear_tint_set_auto).     */
/*   Hazard:  the GPS hazard layer. The nearest reported hazard     */
/*            whose centre is within VS_HAZARD_WARN_M plus its      */
/*            own radius becomes the hazard-ahead readout; the      */
/*            readout distance is to the hazard centre. Nothing     */
/*            ahead: the readout is inactive. Pulled, never         */
/*            pushed.                                               */
/*   Radar:   the model consumes radar target reports (the sensor   */
/*            unit itself is a platform piece). A forward target    */
/*            inside VS_RADAR_RANGE_M is the forward-obstacle       */
/*            readout. The collision warning is for a gap that is   */
/*            CLOSING (relative speed positive) into danger:        */
/*            range under VS_RADAR_MIN_GAP_M, or time-to-collision  */
/*            (range / closing speed) under VS_RADAR_TTC_WARN_S.    */
/*            Blind-spot readouts carry the occupancy flags as-is.  */
/*            All radar readouts are pulled, never pushed.          */
/*   Locator: owner inside VS_LOCATOR_RADIUS_FT *with the           */
/*            authorized key* starts a blink of                     */
/*            VS_LOCATOR_BLINK_SECONDS. Daniel's window was         */
/*            20-30 s; 25 is the picked value. Edge-triggered:      */
/*            the owner must leave the radius before it can         */
/*            trigger again. Proximity without the key: nothing.    */
/*                                                                   */
/* Manual controls (the functions after vs_automations_run) are    */
/* the other way state changes: an owner command lands and the     */
/* matching function applies it. The locator can be started by     */
/* command (vs_locator_ping) and stopped early (vs_locator_off);   */
/* the hazards and the HVAC mode/fan are manual-only - no          */
/* automation ever touches them.                                   */
/* ------------------------------------------------------------------ */

#define VS_WIPER_MOISTURE_ON   30
#define VS_WIPER_MOISTURE_LOW  50
#define VS_WIPER_MOISTURE_HIGH 75
#define VS_DIM_LUX_FULL        400.0
#define VS_DIM_LUX_DARK        40.0
#define VS_HEADLIGHT_LUX_ON    60.0
#define VS_HEADLIGHT_LUX_OFF   120.0
#define VS_SHOCK_ALERT_MIN     2.5
#define VS_SHOCK_DEPLOY_MIN    6.0   /* crash grade: bags fire        */
#define VS_LEVEL_DEADBAND_DEG  0.5   /* at_level inside this          */
#define VS_LEVEL_STEP_GAIN     0.5   /* servo step per degree of
                                        error, per run              */
#define VS_LEVEL_STEP_MAX_PCT  20.0  /* largest servo step per run    */
#define VS_SERVO_NEUTRAL_PCT   50.0  /* servo mid-travel = level      */
#define VS_TINT_LUX_START      800.0 /* tint begins: bright band      */
#define VS_TINT_LUX_FULL       2500.0 /* full tint: midday glare      */
#define VS_RADAR_NO_TARGET_M   (-1.0) /* range value: nothing tracked */
#define VS_RADAR_RANGE_M       150.0 /* forward readout range         */
#define VS_RADAR_MIN_GAP_M     8.0   /* closing under this warns      */
#define VS_RADAR_TTC_WARN_S    3.0   /* closing TTC under this warns  */
#define VS_LOCATOR_RADIUS_FT   50.0
#define VS_LOCATOR_BLINK_SECONDS 25

/* Run every automation once against the current state. */
void vs_automations_run(vehicle_state_t *s);

/* Owner acknowledges the tamper alert: the raised flag clears.
 * (The count and the queued event stay - history is history.) */
void vs_tamper_ack(vehicle_state_t *s);

/* ------------------------------------------------------------------ */
/* Manual controls - one function per owner command                    */
/*                                                                     */
/* These are how the bus control commands (bus_contract.h,           */
/* SEND_COMMAND) land on the state; the resource manager calls       */
/* the matching function when a command arrives. Authorization       */
/* happens before the command ever gets here (see bus_contract.h).   */
/* ------------------------------------------------------------------ */

/*
 * Start the locator blink by command (BUS_CTL_LOCATOR_PING):
 * the same blink the proximity automation fires - full
 * VS_LOCATOR_BLINK_SECONDS, ended by the automation's countdown.
 * No key or radius is consulted here: the command is the owner's,
 * already authorized upstream. A ping while a blink is running
 * restarts the full window.
 */
void vs_locator_ping(vehicle_state_t *s);

/*
 * Stop the locator blink NOW (BUS_CTL_LOCATOR_OFF, Daniel
 * 2026-11-21): the blink ends immediately, seconds-left zeroed.
 * With no blink running it is a harmless no-op.
 *
 * It deliberately does NOT touch locator_armed. A proximity-
 * fired blink already consumed its edge (armed is 0), so a
 * cancelled blink cannot re-fire while the owner stays inside
 * the radius - the edge rule covers the shut-off for free.
 * Leaving the radius re-arms, exactly as after a natural end.
 */
void vs_locator_off(vehicle_state_t *s);

/*
 * Hazard flashers (BUS_CTL_HAZARDS_ON / BUS_CTL_HAZARDS_OFF).
 * Manual only: no automation reads or writes this flag, and it
 * is independent of the locator blink - separate lamps,
 * separate state; either can run without the other noticing.
 * One side effect, by design: switching the hazards OFF ends
 * the roadside episode, so it releases any manual fender-light
 * hold back to VS_FENDER_FOLLOW (see vs_fender_lights_set).
 */
void vs_hazards_set(vehicle_state_t *s, int on);

/*
 * HVAC mode (BUS_CTL_HVAC_OFF / BUS_CTL_HVAC_HEAT /
 * BUS_CTL_HVAC_AC): sets the mode and ONLY the mode. The
 * temperature setpoint (climate_setpoint_c, BUS_CTL_CLIMATE_SET)
 * and the blower level (hvac_fan_pct) are separate state and
 * survive every mode change - the mode says what the climate
 * is doing, the setpoint is what HEAT and AC both aim at.
 */
void vs_hvac_set_mode(vehicle_state_t *s, vs_hvac_mode_t mode);

/*
 * Blower level (BUS_CTL_HVAC_FAN_SET): percent, 0-100.
 * The range rule is REJECT, never clamp: an out-of-range level
 * returns -1 and the current level is left exactly as it was
 * (the bus layer reports BUS_STATUS_ERR_OUT_OF_RANGE). Returns
 * 0 on success. Independent of the HVAC mode: the level can be
 * set while the mode is OFF and is still there when HEAT or AC
 * is picked.
 */
int vs_hvac_set_fan(vehicle_state_t *s, int pct);

/*
 * Fender well lights (BUS_CTL_FENDER_LIGHTS_ON /
 * BUS_CTL_FENDER_LIGHTS_OFF): the manual side of the roadside
 * coupling. The command takes effect immediately AND records
 * the hold: ON sets VS_FENDER_FORCE_ON, OFF sets
 * VS_FENDER_FORCE_OFF, and while a hold stands the automation
 * does not move the lamps. The hold releases when the hazards
 * go off (vs_hazards_set with 0 - the episode is over), which
 * returns the override to VS_FENDER_FOLLOW for the next
 * episode. A manual ON outside any episode simply lights the
 * lamps until a manual OFF.
 */
void vs_fender_lights_set(vehicle_state_t *s, int on);

/*
 * Rear tint level (BUS_CTL_REAR_TINT_SET): percent, 0-100.
 * Same range rule as the fan: REJECT, never clamp - an
 * out-of-range level returns -1 and the state is left exactly
 * as it was. A successful set holds the level manually:
 * rear_tint_auto clears and the tint rule stops driving the
 * level until AUTO is reselected.
 */
int vs_rear_tint_set(vehicle_state_t *s, int pct);

/*
 * Rear tint back to AUTO (BUS_CTL_REAR_TINT_AUTO): the tint
 * rule resumes driving the level from the LDR on the next
 * automations run.
 */
void vs_rear_tint_set_auto(vehicle_state_t *s);

/*
 * Trip reset (BUS_CTL_TRIP_RESET): both accumulators and the
 * average back to zero. The instant readout is a per-tick
 * derivation and is not touched.
 */
void vs_trip_reset(vehicle_state_t *s);

/* Pop the oldest queued event into *out. Returns 0, or -1 if empty. */
int vs_event_poll(vehicle_state_t *s, vs_event_t *out);

/* Number of events waiting in the outbox. */
size_t vs_event_count(const vehicle_state_t *s);

/* "TAMPER" or "AIRBAG_DEPLOYED" - the only two names. */
const char *vs_event_type_name(vs_event_type_t type);

#ifdef __cplusplus
}
#endif

#endif /* VEHICLE_STATE_H */
