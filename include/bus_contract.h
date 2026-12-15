/*
 * bus_contract.h - the vehicle resource-manager contract for
 * GhostScan QNX.
 *
 * The vehicle interface is a QNX resource manager. It owns a
 * /dev path space; every other process opens those paths and
 * speaks the messages defined here. This header is the whole
 * agreement: paths, command ids, payload structs, status codes.
 * If a process talks to the bus, it includes this file and
 * nothing else needs inventing.
 *
 * How each piece maps onto QNX (comments only - no QNX headers
 * in this file, so the contract compiles and is tested anywhere):
 *
 *   - The paths below are registered by the resource manager
 *     with resmgr_attach() under /dev/vehicle/.
 *   - GET_STATE and GET_DTCS are read-side requests: on target
 *     they ride a custom _IO_MSG message (or equivalently an
 *     _IO_DEVCTL with a DCMD_BUS_* code) delivered to the path,
 *     answered in the reply struct.
 *   - SEND_COMMAND and SENSOR_SET are write-side requests on the
 *     same mechanism, against /dev/vehicle/control and
 *     /dev/vehicle/sensors respectively.
 *   - Every message, both ways, begins with bus_msg_header_t:
 *     contract version, command id, and a sequence number the
 *     reply echoes so a client can match answers to questions.
 *
 * Authorization: control commands are owner-tier. The signed
 * challenge-response check happens in the auth service BEFORE a
 * command is forwarded here (see the concept record), so this
 * contract carries no credentials - but the status set includes
 * ERR_NOT_AUTHORIZED for a resource manager that is asked to
 * enforce a tier itself.
 *
 * The gauge theme rides this contract as a control command
 * (BUS_CTL_SET_GAUGE_THEME) so the phone can switch designs,
 * but the theme itself is UI state: the resource manager does
 * not own it. The command is forwarded to the cockpit face,
 * which owns gauge_ui_state_t (see gauge_themes.h).
 *
 * Wire discipline: every struct here is fixed-size and
 * fixed-layout - explicit field widths, no pointers, no size_t.
 * vehicle_state_t itself is NOT a wire struct (it carries
 * runtime bookkeeping and size_t fields), so GET_STATE returns
 * bus_state_snapshot_t, a fixed-width mirror of the vehicle's
 * truth, converted by bus_snapshot_from_state() /
 * bus_snapshot_to_state() in bus_contract.c. The tests pin the
 * struct sizes: a silent layout change fails the build.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef BUS_CONTRACT_H
#define BUS_CONTRACT_H

#include <stdint.h>

#include "vehicle_state.h"   /* VS_DTC_SET_MAX, VS_EVENT_QUEUE_MAX */

#ifdef __cplusplus
extern "C" {
#endif

/* Bump when any struct or id in this file changes shape. Every
 * message carries it; a peer on another version is answered
 * with BUS_STATUS_ERR_BAD_VERSION, never misread.
 * History: 1 = chunk 3, as first built. 2 = chunk 4b - the
 * snapshot gained the hazards/HVAC fields (command ids are
 * append-only and never renumber; see bus_control_cmd_t).
 * 3 = auto headlights - the snapshot gained act_headlights_on
 * (a byte flag in the tail padding: the struct's size and
 * every existing field's offset are unchanged).
 * 4 = the 2026-11-22 feature set - the snapshot gained the
 * airbag state, fender lights, rear tint, leveling servos,
 * fuel readouts and trip, GPS position and the hazard-ahead
 * readout, and the radar sensors and readouts; control ids
 * 16-20 and sensor ids 5-10 appended. This one DID change
 * the struct's size (600 -> 776): the new analog fields are
 * doubles and outgrew the tail padding. */
#define BUS_CONTRACT_VERSION ((uint16_t)4)

/* ------------------------------------------------------------------ */
/* Path space                                                          */
/* ------------------------------------------------------------------ */

#define BUS_PATH_STATE   "/dev/vehicle/state"
#define BUS_PATH_DTCS    "/dev/vehicle/dtcs"
#define BUS_PATH_CONTROL "/dev/vehicle/control"
#define BUS_PATH_SENSORS "/dev/vehicle/sensors"

/* ------------------------------------------------------------------ */
/* Framing                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    uint16_t version;           /* BUS_CONTRACT_VERSION            */
    uint16_t command;           /* a BUS_CMD_* id                  */
    uint32_t seq;               /* echoed by the reply             */
} bus_msg_header_t;

/* Status codes, carried by every reply. */
typedef enum {
    BUS_STATUS_OK = 0,
    BUS_STATUS_ERR_UNKNOWN_COMMAND,
    BUS_STATUS_ERR_BAD_ARGUMENT,
    BUS_STATUS_ERR_OUT_OF_RANGE,
    BUS_STATUS_ERR_NOT_AUTHORIZED,
    BUS_STATUS_ERR_BAD_VERSION
} bus_status_t;

/* A reply that is only a status (the SENSOR_SET answer). */
typedef struct {
    bus_msg_header_t hdr;
    uint16_t         status;    /* a bus_status_t value            */
    uint16_t         reserved;
} bus_status_reply_t;

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

typedef enum {
    BUS_CMD_GET_STATE = 1,      /* state path: read the vehicle    */
    BUS_CMD_GET_DTCS,           /* dtcs path: read one DTC set     */
    BUS_CMD_SEND_COMMAND,       /* control path: an owner command  */
    BUS_CMD_SENSOR_SET          /* sensors path: bench input feed  */
} bus_command_t;

/* --- GET_STATE ---------------------------------------------------- */

typedef struct {
    bus_msg_header_t hdr;
} bus_get_state_req_t;

/*
 * The fixed-width mirror of vehicle_state_t. Analog values stay
 * double (IEEE 754 binary64 on every QNX target); counts and
 * flags are explicit widths; the DTC sets travel as counts plus
 * canonical code arrays. Runtime bookkeeping that is not vehicle
 * truth - pending-promotion streaks, the event queue's head
 * index - is not on the wire; bus_snapshot_to_state() rebuilds
 * it (see bus_contract.c for the exact rules).
 *
 * The GPS hazard TABLE is not on the wire either, for a
 * different reason: it is loaded reference data, like the DTC
 * definition table - it lives beside the model, not in the
 * vehicle's live truth. What the snapshot carries is the
 * position and the derived hazard-ahead readout; a restore
 * rebuilds a state with an empty table, and the data layer
 * loads its reports again.
 */
typedef struct {
    /* Analog values first: 8-byte aligned, no padding waste. */
    double   live_rpm;
    double   live_speed_kmh;
    double   live_coolant_c;
    double   live_intake_c;
    double   live_throttle_pct;
    double   live_load_pct;
    double   live_fuel_level_pct;
    double   live_fuel_pressure_kpa;
    double   live_map_kpa;
    double   live_voltage;
    double   live_odometer_km;
    double   sens_ambient_light_lux;
    double   sens_shock_mag;
    double   sens_owner_distance_ft;
    double   climate_setpoint_c;
    double   event_shock_mag[VS_EVENT_QUEUE_MAX];
    double   live_fuel_rate_lph;
    double   sens_pitch_deg;
    double   sens_roll_deg;
    double   sens_gps_lat_deg;
    double   sens_gps_lon_deg;
    double   sens_gps_heading_deg;
    double   sens_radar_fwd_distance_m;
    double   sens_radar_fwd_rel_speed_mps;
    double   act_servo_fl_pct;
    double   act_servo_fr_pct;
    double   act_servo_rl_pct;
    double   act_servo_rr_pct;
    double   act_trip_distance_km;
    double   act_trip_fuel_used_l;
    double   act_fuel_economy_mpg;
    double   act_trip_economy_mpg;
    double   act_hazard_ahead_distance_m;
    double   act_fwd_obstacle_distance_m;
    /* 32-bit scalars. */
    uint32_t tick;
    uint32_t stored_count;
    uint32_t pending_count;
    uint32_t permanent_count;
    int32_t  sens_moisture_pct;
    uint32_t sens_shock_tick;
    int32_t  act_dash_dim_pct;
    uint32_t act_tamper_count;
    int32_t  act_locator_seconds_left;
    int32_t  act_windows_pct;
    int32_t  act_hvac_fan_pct;
    uint32_t event_count;
    uint32_t event_type[VS_EVENT_QUEUE_MAX];
    uint32_t event_tick[VS_EVENT_QUEUE_MAX];
    uint32_t act_airbag_deploy_count;
    int32_t  act_rear_tint_pct;
    int32_t  act_hazard_ahead_kind;     /* a vs_hazard_kind_t value */
    int32_t  act_hazard_ahead_severity;
    /* DTC sets: canonical 5-char codes + NUL. */
    char     stored_codes[VS_DTC_SET_MAX][6];
    char     pending_codes[VS_DTC_SET_MAX][6];
    char     permanent_codes[VS_DTC_SET_MAX][6];
    /* Byte flags. */
    uint8_t  sens_shock_pending;
    uint8_t  sens_owner_key_present;
    uint8_t  act_wipers;            /* a vs_wipers_t value         */
    uint8_t  act_tamper_raised;
    uint8_t  act_locator_active;
    uint8_t  act_hazards_active;
    uint8_t  act_headlights_on;
    uint8_t  act_hvac_mode;         /* a vs_hvac_mode_t value      */
    uint8_t  act_doors_locked;
    uint8_t  act_engine_running;
    uint8_t  sens_srs_fault;
    uint8_t  sens_radar_blind_left;
    uint8_t  sens_radar_blind_right;
    uint8_t  act_airbags_status;    /* a vs_airbags_status_t value */
    uint8_t  act_airbag_fault_lamp;
    uint8_t  act_fender_lights_on;
    uint8_t  act_fender_override;   /* a vs_fender_override_t value */
    uint8_t  act_rear_tint_auto;
    uint8_t  act_at_level;
    uint8_t  act_hazard_ahead_active;
    uint8_t  act_fwd_obstacle_active;
    uint8_t  act_collision_warning;
    uint8_t  act_blind_left_active;
    uint8_t  act_blind_right_active;
    uint8_t  reserved_tail;
} bus_state_snapshot_t;

typedef struct {
    bus_msg_header_t     hdr;
    uint16_t             status;    /* a bus_status_t value        */
    uint16_t             reserved;
    uint32_t             reserved2; /* keeps the snapshot aligned  */
    bus_state_snapshot_t snapshot;
} bus_get_state_reply_t;

/* --- GET_DTCS ------------------------------------------------------ */

/* Which DTC set a GET_DTCS asks for. */
typedef enum {
    BUS_DTC_STORED = 0,
    BUS_DTC_PENDING,
    BUS_DTC_PERMANENT
} bus_dtc_set_id_t;

typedef struct {
    bus_msg_header_t hdr;
    uint16_t         set_id;        /* a bus_dtc_set_id_t value    */
    uint16_t         reserved;
} bus_get_dtcs_req_t;

typedef struct {
    bus_msg_header_t hdr;
    uint16_t         status;        /* a bus_status_t value        */
    uint16_t         set_id;        /* echoes the request          */
    uint32_t         count;
    char             codes[VS_DTC_SET_MAX][6];
} bus_get_dtcs_reply_t;

/* --- SEND_COMMAND -------------------------------------------------- */

/*
 * The owner-tier control commands - Daniel's remote feature set
 * (concept record, 2026-11-21 addendum), one id each:
 * lock, unlock, windows, climate, start, locator - plus the
 * gauge-theme switch, and (chunk 4b, Daniel 2026-11-21) the
 * locator shut-off, the hazard flashers, and the HVAC mode/fan
 * controls. The live camera feed is deliberately NOT here: a
 * feed is a stream on the phone link, not a vehicle-bus
 * control, and it is authorized and carried there.
 *
 * Ids are APPEND-ONLY: an id, once assigned, keeps its value
 * forever - these numbers travel on the wire and in the PPS
 * theme object, so renumbering would silently rewire a peer.
 * New commands go at the end, before the closing brace.
 *
 * The cabin climate is three controls, not one:
 *   HVAC_HEAT / HVAC_AC / HVAC_OFF  the mode - what the
 *                    climate is doing (vs_hvac_set_mode);
 *   CLIMATE_SET      the temperature setpoint both HEAT and
 *                    AC aim at;
 *   HVAC_FAN_SET     the blower level.
 * Mode, setpoint, and fan are independent state: changing one
 * never rewrites the others, and all three survive a mode
 * change.
 *
 * arg0 carries the command's one argument:
 *   WINDOWS_SET      window opening, aggregate percent 0-100
 *   CLIMATE_SET      setpoint in tenths of a degree C (215 = 21.5)
 *   SET_GAUGE_THEME  a THEME_* id from gauge_themes.h
 *   HVAC_FAN_SET     blower level, percent 0-100. Out-of-range
 *                    is REJECTED with BUS_STATUS_ERR_OUT_OF_RANGE
 *                    and the level is left unchanged - the value
 *                    is never clamped into range.
 *   REAR_TINT_SET    tint level, percent 0-100; same REJECT
 *                    rule as HVAC_FAN_SET.
 *   all others       ignored, send 0
 */
typedef enum {
    BUS_CTL_LOCK = 1,
    BUS_CTL_UNLOCK,
    BUS_CTL_WINDOWS_SET,
    BUS_CTL_CLIMATE_SET,
    BUS_CTL_ENGINE_START,
    BUS_CTL_ENGINE_STOP,
    BUS_CTL_LOCATOR_PING,
    BUS_CTL_SET_GAUGE_THEME,
    BUS_CTL_LOCATOR_OFF,        /* chunk 4b: stop the blink now  */
    BUS_CTL_HAZARDS_ON,         /* chunk 4b: hazard flashers     */
    BUS_CTL_HAZARDS_OFF,
    BUS_CTL_HVAC_OFF,           /* chunk 4b: climate mode + fan  */
    BUS_CTL_HVAC_HEAT,
    BUS_CTL_HVAC_AC,
    BUS_CTL_HVAC_FAN_SET,
    BUS_CTL_FENDER_LIGHTS_ON,   /* 2026-11-22: fender work lights */
    BUS_CTL_FENDER_LIGHTS_OFF,
    BUS_CTL_REAR_TINT_SET,      /* 2026-11-22: rear tint level   */
    BUS_CTL_REAR_TINT_AUTO,     /* 2026-11-22: tint back to AUTO */
    BUS_CTL_TRIP_RESET          /* 2026-11-22: trip accumulators */
} bus_control_cmd_t;

typedef struct {
    bus_msg_header_t hdr;
    uint16_t         control_cmd;   /* a bus_control_cmd_t value   */
    uint16_t         reserved;
    int32_t          arg0;
} bus_send_command_req_t;

typedef struct {
    bus_msg_header_t hdr;
    uint16_t         status;        /* a bus_status_t value        */
    uint16_t         applied_cmd;   /* echoes the control command  */
    int32_t          result;        /* command-specific; 0 = done  */
} bus_send_command_reply_t;

/* --- SENSOR_SET ---------------------------------------------------- */

/*
 * Bench feed: on the simulator build the resource manager takes
 * its sensor inputs from these messages instead of a bus, so a
 * demo (or a test) can dial the rain up and watch the wipers
 * answer. On a vehicle build this command is refused - sensors
 * there come from the car.
 *
 * value / aux per sensor:
 *   MOISTURE       value = moisture percent 0-100
 *   AMBIENT_LIGHT  value = ambient light, lux
 *   SHOCK          value = shock magnitude
 *   PROXIMITY      value = owner distance, feet
 *                  aux   = 1 if the nearby device holds the
 *                          authorized owner's key, else 0
 *   SRS_FAULT      value = 1 while the SRS module reports a
 *                          fault, else 0
 *   PITCH_ROLL     value = pitch, degrees (positive nose up)
 *                  aux   = roll, degrees (positive right down)
 *   GPS_POSITION   value = latitude, degrees
 *                  aux   = longitude, degrees
 *   GPS_HEADING    value = heading, degrees
 *   RADAR_FWD      value = forward target range, metres
 *                          (VS_RADAR_NO_TARGET_M for none)
 *                  aux   = relative speed, m/s (positive =
 *                          closing)
 *   RADAR_BLIND    value = 1 if the left blind spot is
 *                          occupied, else 0
 *                  aux   = same for the right
 * Ids are append-only, like the control commands.
 */
typedef enum {
    BUS_SENSOR_MOISTURE = 1,
    BUS_SENSOR_AMBIENT_LIGHT,
    BUS_SENSOR_SHOCK,
    BUS_SENSOR_PROXIMITY,
    BUS_SENSOR_SRS_FAULT,       /* 2026-11-22 feature set        */
    BUS_SENSOR_PITCH_ROLL,
    BUS_SENSOR_GPS_POSITION,
    BUS_SENSOR_GPS_HEADING,
    BUS_SENSOR_RADAR_FWD,
    BUS_SENSOR_RADAR_BLIND
} bus_sensor_id_t;

typedef struct {
    bus_msg_header_t hdr;
    uint16_t         sensor_id;     /* a bus_sensor_id_t value     */
    uint16_t         reserved;
    double           value;
    double           aux;
} bus_sensor_set_req_t;

/* ------------------------------------------------------------------ */
/* Snapshot conversion (bus_contract.c)                                */
/* ------------------------------------------------------------------ */

/* Fill a wire snapshot from the live state. */
void bus_snapshot_from_state(const vehicle_state_t *s,
                             bus_state_snapshot_t *out);

/*
 * Rebuild a state from a wire snapshot. The result starts from
 * vs_init() and every snapshot field is applied over it, so what
 * the wire does not carry keeps parked defaults. Two pieces of
 * runtime bookkeeping are reconstructed, not restored:
 *   - pending-promotion streaks restart at 0 (a restored pending
 *     code must repeat to mature, same as a fresh sighting);
 *   - locator_armed is re-derived from the proximity rule: the
 *     blink is armed exactly when the owner is outside the
 *     locator radius.
 */
void bus_snapshot_to_state(const bus_state_snapshot_t *snap,
                           vehicle_state_t *out);

#ifdef __cplusplus
}
#endif

#endif /* BUS_CONTRACT_H */
