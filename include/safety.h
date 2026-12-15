/*
 * safety.h - the safety set for GhostScan QNX: damage sensing
 * and the diagram (build list section 9), the parking-lot hit
 * (section 10), fire suppression (section 11), and the crash
 * sequence (section 12), all of it written into one sealed
 * witness log (section 8's law, carried here as a record).
 *
 * Daniel's call, 2026-12-04: the safety features are the trophy
 * story of this build, so this set is MUST-BUILD, front of the
 * work order. The judge-facing arc is one story with the
 * already-built pieces: the section 4 radar watches the road,
 * this set watches the car itself - it witnesses what hits it
 * (parked or moving), answers fire zone by zone, and runs the
 * crash sequence in its order while the witness writes it all
 * down.
 *
 * The module is a sibling of the vehicle-state model, not a
 * part of it: it has its own state (safety_state_t) and its own
 * per-tick inputs (safety_inputs_t), and safety_run() reads the
 * few vehicle truths it needs (engine running, doors locked,
 * airbag status, the tick) from the vehicle_state_t it is
 * handed. Sensor inputs arrive through those inputs - the same
 * bench-feed split the core already uses (the resource manager
 * or the simulator fills them; the sensors themselves are a
 * platform piece, exactly as the radar unit and the GPS are).
 *
 * Presentation law, held: this module pushes NOTHING. The two
 * legal pushes in the design stay the vehicle model's tamper
 * alert and airbag deployment (vehicle_state.h). A hit-grade
 * impact while parked is tamper-grade, so the owner being told
 * about a parking-lot hit rides section 8's existing push; the
 * safety set's own outputs are state and sealed records, pulled
 * by whoever presents them. No third event type exists here.
 *
 * The witness log is append-only BY CONSTRUCTION: records are
 * written once, in order, and no function in this module (or
 * anywhere) edits, removes, or reorders one afterwards - the
 * read API hands out copies. When the log is full, an append is
 * refused and the refusal itself is counted
 * (witness_overflow), so even the loss is on the record.
 *
 * The distress layer (Daniel's addition, 2026-12-04 03:48)
 * rides the crash sequence: when a sequence completes, a
 * distress message is built from the car's own feeds - GPS
 * position, crash severity, the sealed CRASH record's
 * identity - and dispatched through a server channel. The
 * channel is modeled here as a contract feed (link up/down
 * and the server's ack are inputs), the same split as every
 * other platform piece: the server itself, its endpoint, the
 * wire format, and the recipient are NOT specified in the
 * build list and are not invented here. What this module owns
 * is the law of the call: the message is never dropped, it
 * store-and-forwards across a dead link, and once sent it
 * keeps beaconing its position until the server acknowledges.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef SAFETY_H
#define SAFETY_H

#include <stddef.h>
#include <stdint.h>

#include "vehicle_state.h"   /* vehicle_state_t, VS_SHOCK_* lines */

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Damage positions (section 9)                                        */
/*                                                                     */
/* Impact sensors all around the vehicle. The build list names        */
/* a time, a side, and a severity for a hit; it does not enumerate      */
/* the sensor positions, so the model carries the eight perimeter      */
/* positions a diagram needs to point at: the four sides, split         */
/* front/rear, plus the two ends. A future sensor layout with           */
/* more positions appends ids - ids are never renumbered.              */
/* ------------------------------------------------------------------ */

typedef enum {
    SAFETY_POS_FRONT = 0,
    SAFETY_POS_FRONT_LEFT,
    SAFETY_POS_LEFT,
    SAFETY_POS_REAR_LEFT,
    SAFETY_POS_REAR,
    SAFETY_POS_REAR_RIGHT,
    SAFETY_POS_RIGHT,
    SAFETY_POS_FRONT_RIGHT,
    SAFETY_POS_COUNT
} safety_position_t;

/* "FRONT" / "FRONT_LEFT" / ... for records and the diagram. */
const char *safety_position_name(safety_position_t pos);

/*
 * The diagram grades (section 9): orange for a contact, red for
 * a real hit. The boundary between them is the core's own
 * break-in line, VS_SHOCK_ALERT_MIN - one magnitude language
 * for the whole car: below it a touch is a contact, at or above
 * it the hit is real. Crash grade is the core's deployment
 * line, VS_SHOCK_DEPLOY_MIN. A brush under
 * SAFETY_CONTACT_MIN_MAG registers nothing at all - sensor
 * noise is not a contact.
 */
typedef enum {
    SAFETY_MARK_NONE = 0,     /* nothing on the diagram here      */
    SAFETY_MARK_CONTACT,      /* orange                           */
    SAFETY_MARK_HIT           /* red                              */
} safety_mark_t;

#define SAFETY_CONTACT_MIN_MAG 0.5

/* Per-position damage truth: the diagram mark and the last
 * registered impact at that spot. The full history lives in
 * the witness log; this is the current picture. */
typedef struct {
    uint8_t  mark;            /* a safety_mark_t value              */
    uint32_t last_tick;       /* tick of the last registered hit  */
    double   last_magnitude;  /* its magnitude                    */
    unsigned hit_count;       /* registered impacts here, total   */
} safety_damage_t;

/* ------------------------------------------------------------------ */
/* The sealed witness log (sections 8-12)                              */
/*                                                                     */
/* One record per thing the witness saw, sealed at the tick it        */
/* happened. Kinds:                                                   */
/*   DAMAGE       a registered impact (section 9); while parked       */
/*                and hit-grade it is ALSO the parking-lot            */
/*                record (section 10: diagram + footage on the        */
/*                SAME sealed event - the SAFETY_WF_CAMERA flag       */
/*                and the camera state are that attachment).          */
/*   GAP_OPEN /   the owner-tier sensor shutdown and its end          */
/*   GAP_CLOSE    (section 9): two records, one gap_id, so            */
/*                neither is ever edited to complete the other.       */
/*   SUPPRESSION  a discharge (section 11): one zone's valve,         */
/*                or the melt dump (SAFETY_WF_MELT).                  */
/*   CRASH        the crash sequence, whole (section 12): the         */
/*                five step outcomes in order, each with the          */
/*                tick it landed.                                     */
/*   DISTRESS     a distress dispatch transition (section 12's        */
/*                tail): queued, sent, beacon re-send, or ack -       */
/*                the flag bit says which.                            */
/* ------------------------------------------------------------------ */

#define SAFETY_WITNESS_MAX 32   /* sealed records held at once      */

typedef enum {
    SAFETY_WITNESS_DAMAGE = 1,
    SAFETY_WITNESS_GAP_OPEN,
    SAFETY_WITNESS_GAP_CLOSE,
    SAFETY_WITNESS_SUPPRESSION,
    SAFETY_WITNESS_CRASH,
    SAFETY_WITNESS_DISTRESS   /* a distress dispatch transition:
                                 its flag bit says which one      */
} safety_witness_kind_t;

/* Record flag bits. */
#define SAFETY_WF_CAMERA 0x01  /* parking flow: the struck side's
                                  cameras woke and are recording   */
#define SAFETY_WF_MELT   0x02  /* suppression: the melt dump, not
                                  a single valve                   */
/* DISTRESS records: exactly one of these per record - the
 * transition the record seals. A DISTRESS record also carries
 * the crash's position and magnitude, and its gap_id field
 * carries the witness-log index of the CRASH record the
 * message serves (0xFF when that record itself was refused -
 * the log was full; the call for help does not depend on log
 * space). */
#define SAFETY_WF_QUEUED 0x04  /* distress: the message is built
                                  and waiting on the link        */
#define SAFETY_WF_SENT   0x08  /* distress: the message went out */
#define SAFETY_WF_BEACON 0x10  /* distress: a beacon re-send     */
#define SAFETY_WF_ACKED  0x20  /* distress: the server acked     */

/* Crash-sequence step outcomes (section 12, in step order). */
typedef enum {
    SAFETY_STEP_PENDING = 0,  /* not reached yet                  */
    SAFETY_STEP_DONE,         /* the step ran                     */
    SAFETY_STEP_SKIPPED_NO_POWER, /* windows: no power to run them */
    SAFETY_STEP_DISCHARGED,   /* suppression: flame was answered  */
    SAFETY_STEP_NO_FLAME      /* suppression: nothing to answer   */
} safety_step_outcome_t;

#define SAFETY_CRASH_STEPS 5    /* windows, belt, battery,
                                   suppression, witness             */

typedef struct {
    uint32_t tick;            /* tick the record was sealed       */
    uint16_t kind;            /* a safety_witness_kind_t value    */
    uint8_t  position;        /* damage position; for SUPPRESSION
                                 the zone index; for GAP records
                                 unused (0)                       */
    uint8_t  flags;           /* SAFETY_WF_* bits                 */
    double   magnitude;       /* impact magnitude (DAMAGE kinds);
                                 0 otherwise                      */
    uint8_t  gap_id;          /* pairs GAP_OPEN with GAP_CLOSE    */
    uint8_t  step_outcome[SAFETY_CRASH_STEPS]; /* CRASH only: a
                                 safety_step_outcome_t per step,
                                 in the section 12 order          */
    uint32_t step_tick[SAFETY_CRASH_STEPS];    /* CRASH only: the
                                 tick each step landed            */
} safety_witness_t;

/* "DAMAGE" / "GAP_OPEN" / "GAP_CLOSE" / "SUPPRESSION" /
 * "CRASH" / "DISTRESS" / "UNKNOWN". */
const char *safety_witness_kind_name(safety_witness_kind_t kind);

/* ------------------------------------------------------------------ */
/* Fire suppression (section 11)                                       */
/*                                                                     */
/* One hidden tank; a flexible loop line circles the perimeter        */
/* with about ten tiny valves, each with its own sensor. The          */
/* build list says "about ten" - the model fixes the count at         */
/* SAFETY_SUPPRESSION_ZONES and the ids are append-only if a          */
/* real loop carries more. No volumes are modelled: the list          */
/* gives no tank size and no per-zone share, so the tank's state       */
/* is the honest three-way truth - FULL (nothing discharged),          */
/* PARTIAL (some zones spent, agent remains), EMPTY (the melt         */
/* dump, or every zone spent).                                        */
/* ------------------------------------------------------------------ */

#define SAFETY_SUPPRESSION_ZONES 10

typedef enum {
    SAFETY_TANK_FULL = 0,
    SAFETY_TANK_PARTIAL,
    SAFETY_TANK_EMPTY
} safety_tank_t;

/* ------------------------------------------------------------------ */
/* Parking-lot cameras (section 10)                                    */
/*                                                                     */
/* The camera state the flow owns: asleep, or awake and                 */
/* recording, with the auto-zoom targets the design names - the         */
/* face and the plate in frame. The cameras themselves, and the         */
/* vision that finds a face or a plate, are a platform piece            */
/* (the same split as the radar unit); this is the state the            */
/* flow drives and the record carries. Recording stops when the         */
/* owner acknowledges the hit - the vs_tamper_ack() pattern: the        */
/* flag clears, the sealed record does not.                             */
/* ------------------------------------------------------------------ */

typedef struct {
    uint8_t recording;        /* this side's cameras are rolling  */
    uint8_t face_zoom;        /* auto-zoom holds a face target    */
    uint8_t plate_zoom;       /* auto-zoom holds a plate target   */
} safety_camera_t;

/* ------------------------------------------------------------------ */
/* The crash sequence (section 12)                                     */
/*                                                                     */
/* The order is the design's, and the machine holds it strictly:       */
/* a step runs only when every step before it has landed. The          */
/* belt step is the proof of the ordering: while the car is            */
/* still moving the sequence WAITS at the belt step - during           */
/* the crash the belt is untouched - and only the halt lets it         */
/* through. One step lands per safety_run() after the first            */
/* (the windows step lands on the trigger tick itself: "while           */
/* power still exists" is a now-or-never step).                         */
/*                                                                     */
/* The steps' actuators split the way the model always splits:          */
/* the windows land on real state (the vehicle model's                 */
/* windows_pct goes to 100 when power exists); the belt release         */
/* and the battery isolation are flags here - their mechanisms           */
/* are vehicle hardware, and the flag is the model's truth              */
/* that the sequence reached them, in order.                             */
/* ------------------------------------------------------------------ */

typedef enum {
    SAFETY_CRASH_IDLE = 0,    /* no sequence running              */
    SAFETY_CRASH_BELT,        /* windows landed; waiting for halt */
    SAFETY_CRASH_BATTERY,     /* belt released; cutoff is next    */
    SAFETY_CRASH_SUPPRESSION, /* cutoff done; flame check next    */
    SAFETY_CRASH_WITNESS,     /* answered; the write is next      */
    SAFETY_CRASH_DONE         /* sealed; the record is the proof  */
} safety_crash_phase_t;

/* ------------------------------------------------------------------ */
/* The distress call (section 12's tail; Daniel, 2026-12-04)           */
/*                                                                     */
/* When a crash sequence completes, the car calls for help.            */
/* The message is built once, from the car's own feeds at that         */
/* moment: the GPS position, the crash's severity, and the             */
/* identity of the sealed CRASH record that proves it - plus an        */
/* opaque vehicle descriptor handed in as a contract input             */
/* (whatever the platform puts on the wire to say which car            */
/* this is; its content is not this module's business and no            */
/* value is invented here).                                            */
/*                                                                     */
/* Dispatch is a small state machine over the server channel:          */
/*   IDLE    no crash is waiting for help.                             */
/*   QUEUED  the message is built and held. While the link is          */
/*           down it is retried on an interval (attempts are           */
/*           counted, not recorded - the count is the record)          */
/*           and it is NEVER dropped: store-and-forward.               */
/*           The send, when the link returns, carries the              */
/*           position as of the send tick, not the queue tick.         */
/*   SENT    the message is out. Until the server acknowledges,        */
/*           the locator beacon re-sends on its interval,              */
/*           each re-send carrying the position as of that             */
/*           tick - a car that moves (a tow, a roll) reports           */
/*           where it is now.                                          */
/*   ACKED   the server has the message. The beacon stops.             */
/* Every transition (queue, send, beacon, ack) seals a                 */
/* DISTRESS witness record; the message itself persists in             */
/* state through all of it, readable through the API below.            */
/*                                                                     */
/* Arming law: a completed sequence arms the flow from IDLE or         */
/* ACKED. A second crash completing while a message stands             */
/* QUEUED refreshes that message in place (same serial; the            */
/* newest crash is the one the call describes). A second crash          */
/* completing while a message stands SENT does not displace it         */
/* - the first call for help is the one being beaconed, and the         */
/* newer crash's own CRASH record stands on its own.                   */
/*                                                                     */
/* The intervals are bench constants, in ticks (1 tick = 1               */
/* second in the core's time language). Where a deployment             */
/* takes its retry and beacon intervals FROM is not specified          */
/* in the build list, so they live here as named constants,            */
/* not as invented configuration.                                      */
/* ------------------------------------------------------------------ */

#define SAFETY_DISTRESS_RETRY_TICKS  10u  /* queued: re-attempt
                                             the send every so
                                             often while the link
                                             is down               */
#define SAFETY_DISTRESS_BEACON_TICKS 30u  /* sent: beacon re-send
                                             interval until acked  */
#define SAFETY_DISTRESS_DESC_MAX     32   /* vehicle descriptor
                                             bytes carried, max    */

typedef enum {
    SAFETY_DISTRESS_IDLE = 0,
    SAFETY_DISTRESS_QUEUED,
    SAFETY_DISTRESS_SENT,
    SAFETY_DISTRESS_ACKED
} safety_distress_state_t;

/* "IDLE" / "QUEUED" / "SENT" / "ACKED" / "UNKNOWN". */
const char *safety_distress_state_name(safety_distress_state_t state);

/* The severity grade the payload carries. The distress flow
 * arms only on a completed crash sequence, so the grade is
 * the crash grade; the raw magnitude rides alongside it. */
typedef enum {
    SAFETY_DISTRESS_GRADE_NONE = 0,
    SAFETY_DISTRESS_GRADE_CRASH
} safety_distress_grade_t;

/* The distress message - the contract-level payload. */
typedef struct {
    uint32_t serial;          /* this message's id: 1 for the
                                 first call for help, counting up */
    double   lat_deg;         /* position: latitude, degrees    */
    double   lon_deg;         /* position: longitude, degrees   */
    uint32_t position_tick;   /* tick the position was taken    */
    uint32_t queued_tick;     /* tick the message was built     */
    uint32_t sent_tick;       /* tick it went out; 0 until sent */
    uint32_t ack_tick;        /* tick the ack landed; 0 until   */
    double   severity_mag;    /* the crash's magnitude          */
    uint8_t  severity_grade;  /* a safety_distress_grade_t      */
    uint8_t  crash_position;  /* a safety_position_t value      */
    int32_t  crash_witness_index; /* witness-log index of the
                                 CRASH record this message
                                 serves; -1 when that record
                                 was refused (log full)         */
    uint8_t  vehicle_desc[SAFETY_DISTRESS_DESC_MAX];
    uint8_t  vehicle_desc_len; /* descriptor bytes carried;
                                  0 when the platform handed
                                  none in                        */
} safety_distress_msg_t;

/* ------------------------------------------------------------------ */
/* Inputs - one tick of sensor feed                                    */
/*                                                                     */
/* Filled by whoever feeds the bench (the simulator) or the car         */
/* (the resource manager), consumed by safety_run(). Impact             */
/* inputs are one-shot, like the vehicle model's shock_pending:         */
/* impact_mask bit i says an impact landed at position i this           */
/* tick, with impact_mag[i] its magnitude; safety_run() clears          */
/* the mask it consumed. Flame heat and the melt are LEVELS -             */
/* set on every tick they hold; the valves and the tank latch             */
/* their own outcomes. power_available and vehicle_halted are             */
/* levels the crash sequence reads.                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    double   impact_mag[SAFETY_POS_COUNT];
    uint32_t impact_mask;     /* bit i: impact at position i      */
    uint8_t  flame_heat[SAFETY_SUPPRESSION_ZONES]; /* 1 = direct
                                 flame heat at that valve         */
    uint8_t  line_melt;       /* the loop line has melted through */
    uint8_t  melt_zone;       /* where: the melt point's zone     */
    uint8_t  power_available; /* the crash sequence's power feed  */
    uint8_t  vehicle_halted;  /* the car has come to a halt       */
    /* The distress channel (the server link, modeled as a
     * contract feed - the server itself is a platform piece):
     * distress_link_up is a LEVEL, read every tick the flow
     * runs; distress_ack is ONE-SHOT - the server's
     * acknowledgement landed this tick - and safety_run()
     * clears it, consumed or not, like the impact mask. */
    uint8_t  distress_link_up; /* the server channel is up      */
    uint8_t  distress_ack;     /* one-shot: the server acked    */
    /* The vehicle descriptor: an opaque contract input, read
     * only at the tick a distress message is built and copied
     * into it verbatim. NULL (or a zero length) means the
     * platform handed none in; the message then carries none. */
    const uint8_t *vehicle_desc;
    uint8_t  vehicle_desc_len;
} safety_inputs_t;

/* ------------------------------------------------------------------ */
/* The safety state                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    /* Section 9: damage sensing + the diagram. */
    uint8_t         sensors_enabled;  /* owner-tier shutdown state;
                                         starts enabled              */
    uint8_t         gap_open;         /* a shutdown gap is open   */
    uint8_t         gap_id;           /* the open gap's id (gaps
                                         are numbered from 1)      */
    safety_damage_t damage[SAFETY_POS_COUNT];
    uint8_t         suppression_shown[SAFETY_SUPPRESSION_ZONES];
                        /* the diagram's suppression marks: 1 =
                           this zone discharged and shows until
                           the owner clears it (section 11)     */

    /* Section 10: the parking-lot watch. */
    uint8_t         parking_hit_active; /* an unacknowledged
                                           parking hit stands     */
    safety_camera_t cameras[SAFETY_POS_COUNT];

    /* Section 11: suppression. */
    uint8_t         zone_discharged[SAFETY_SUPPRESSION_ZONES];
    uint8_t         melt_dumped;      /* the melt dump has fired  */
    uint8_t         tank;             /* a safety_tank_t value    */
    unsigned        discharge_count;  /* discharges, total        */

    /* Section 12: the crash sequence. */
    uint8_t         crash_phase;      /* a safety_crash_phase_t   */
    uint8_t         belt_released;    /* the secondary buckle has
                                         detached                 */
    uint8_t         battery_isolated; /* the battery is cut off   */
    unsigned        crash_count;      /* sequences completed      */
    /* The in-progress record, assembled step by step and sealed
     * into the witness log at the witness step. */
    uint32_t        crash_start_tick;
    uint8_t         crash_position;   /* where the crash landed   */
    double          crash_magnitude;
    uint8_t         crash_step_outcome[SAFETY_CRASH_STEPS];
    uint32_t        crash_step_tick[SAFETY_CRASH_STEPS];
    unsigned        crash_discharges_at_start; /* discharge_count
                                         when the sequence began:
                                         the suppression step's
                                         before/after               */

    /* The distress call (section 12's tail). */
    uint8_t         distress_state;   /* a safety_distress_state_t */
    safety_distress_msg_t distress;   /* the standing message -
                                         valid in every state but
                                         IDLE                      */
    unsigned        distress_count;   /* messages armed, total -
                                         also the standing
                                         message's serial          */
    unsigned        distress_armed_for; /* the crash_count the
                                         standing message serves */
    unsigned        distress_retry_count; /* send attempts the
                                         dead link refused, for
                                         the standing message    */
    unsigned        distress_beacon_count; /* beacon re-sends,
                                         for the standing message */
    uint32_t        distress_last_attempt_tick; /* last queued
                                         send attempt (arming
                                         counts as the first)     */
    uint32_t        distress_last_beacon_tick; /* last beacon
                                         re-send (the send itself
                                         starts the clock)        */

    /* The sealed witness log. */
    safety_witness_t witness[SAFETY_WITNESS_MAX];
    size_t           witness_count;
    unsigned         witness_overflow; /* appends refused (log
                                          full) - counted, never
                                          silent                   */
} safety_state_t;

/* Zero the safety state: sensors enabled, tank full, diagram
 * clear, no gap, no sequence, empty log. */
void safety_init(safety_state_t *sf);

/*
 * Run the safety set once against the current inputs. Call
 * once per tick, after the vehicle model's own automations
 * (the crash trigger reads the airbag state they settle).
 * Order inside the run: damage impacts (which may open the
 * parking flow and start the crash sequence), the airbag
 * trigger, the suppression answer, the crash sequence's next
 * step, and the distress dispatch (which arms on the tick a
 * sequence completes). Consumed one-shot inputs are cleared
 * in *in.
 *
 * vs may be NULL: the run then sees no parked state, no airbag
 * trigger, and writes no windows - the bench's bare-logic mode.
 */
void safety_run(safety_state_t *sf, vehicle_state_t *vs,
                safety_inputs_t *in);

/* ------------------------------------------------------------------ */
/* Owner commands - the manual side, mirroring the vehicle model's     */
/* manual controls. Authorization (owner tier, signed) happens         */
/* upstream, before the command ever gets here - the same split         */
/* as bus_contract.h.                                                   */
/* ------------------------------------------------------------------ */

/*
 * Shut the damage sensors down or bring them back (section 9:
 * owner tier, signed). The shutdown itself is a witness event:
 * disabling seals a GAP_OPEN record; re-enabling seals the
 * GAP_CLOSE record carrying the same gap_id - the pair is the
 * gap's open and close times, and neither record is ever
 * edited to complete the other. While the sensors are down,
 * impacts register NOTHING - no mark, no record; the gap
 * records are the account of that window.
 * Returns 0 if the state changed, 1 if it already stood as
 * asked (no record written for a no-op).
 */
int safety_sensors_set_enabled(safety_state_t *sf,
                               const vehicle_state_t *vs,
                               int enabled);

/*
 * Clear one position's diagram mark (section 9: marks stay
 * until the owner clears). History is untouched - the witness
 * log keeps what the diagram forgets. Returns 0 if a mark was
 * cleared, 1 if the position stood clear already, -1 on a bad
 * position.
 */
int safety_diagram_clear_damage(safety_state_t *sf,
                                safety_position_t pos);

/*
 * Clear one zone's suppression mark on the diagram. Returns 0
 * if a mark was cleared, 1 if it stood clear, -1 on a bad
 * zone.
 */
int safety_diagram_clear_suppression(safety_state_t *sf, int zone);

/* Clear every mark on the diagram, damage and suppression. */
void safety_diagram_clear_all(safety_state_t *sf);

/*
 * Acknowledge the parking-lot hit (section 10): the struck
 * side's cameras stop recording and the active flag clears.
 * The sealed record is not touched - the vs_tamper_ack()
 * pattern.
 */
void safety_parking_ack(safety_state_t *sf);

/* ------------------------------------------------------------------ */
/* The distress call - read side                                       */
/* ------------------------------------------------------------------ */

/*
 * Copy the standing distress message into *out. Returns 0,
 * or -1 while the flow stands IDLE (no call for help has
 * been built). The message persists through QUEUED, SENT,
 * and ACKED - store-and-forward means it is never dropped -
 * until a later crash's message replaces it.
 */
int safety_distress_get(const safety_state_t *sf,
                        safety_distress_msg_t *out);

/* ------------------------------------------------------------------ */
/* The witness log - read side only                                    */
/*                                                                     */
/* There is deliberately no write, edit, or remove API here:           */
/* the log is written only by the flows above, and a record,           */
/* once sealed, is history.                                            */
/* ------------------------------------------------------------------ */

/* Number of sealed records held. */
size_t safety_witness_count(const safety_state_t *sf);

/* Copy record i (0 = oldest) into *out. Returns 0, or -1 if i
 * is out of range. */
int safety_witness_get(const safety_state_t *sf, size_t i,
                       safety_witness_t *out);

#ifdef __cplusplus
}
#endif

#endif /* SAFETY_H */
