/*
 * pps_layout.h - the PPS object layout for GhostScan QNX, and
 * the portable formatter/parser that produces and reads it.
 *
 * Live vehicle state is published through QNX PPS (Persistent
 * Publish/Subscribe): the diagnostics service writes these
 * objects, the dash and the phone link subscribe, and state
 * changes arrive as object updates. This file fixes which
 * objects exist, what attributes each carries, and the exact
 * text encoding - and implements that encoding portably, so
 * the bench and the tests speak byte-identical PPS to the
 * target build.
 *
 * The objects:
 *
 *   /pps/vehicle/state   live values, sensor inputs, actuator
 *                        state (wipers, dim, headlights, locks,
 *                        windows, climate, engine, locator,
 *                        hazards, hvac mode and fan, airbags,
 *                        fender lights, rear tint, leveling
 *                        servos, fuel readouts and trip, GPS
 *                        position, the hazard-ahead readout,
 *                        radar sensors and readouts).
 *   /pps/vehicle/dtcs    the three DTC sets: a count and one
 *                        attribute per code (stored_0, ...).
 *   /pps/vehicle/alerts  the tamper state and the airbag
 *                        state, and ONLY those. This is the
 *                        pull-not-push law made structural:
 *                        the two pushes in the system
 *                        (MSG_PULSE_TAMPER_CODE and
 *                        MSG_PULSE_AIRBAG_CODE) point here,
 *                        and there is nothing else in the
 *                        object to push about. No codes, no
 *                        live values, no diagnostics - those
 *                        are pulled from the objects above.
 *                        (The hazard table itself is not
 *                        published: it is loaded data, like the
 *                        DTC definitions. Its derived readout
 *                        rides the state object.)
 *   /pps/vehicle/theme   the active gauge design: theme_id and
 *                        theme_name, from gauge_themes.h.
 *
 * Encoding: QNX PPS plain string encoding - one attribute per
 * line, "key::value". Doubles are printed with %.17g, which
 * guarantees a strtod() round-trip to the identical value;
 * PPS values are strings, so the round-trip has to be earned
 * in the format, not assumed.
 *
 * Illegal characters: a PPS value in string encoding cannot
 * carry a raw newline or carriage return (the line IS the
 * record). The rule in this layer is REJECT, not escape:
 * pps_append_attr() refuses a key or value containing '\n' or
 * '\r' (and a key containing ':'), writes nothing, and returns
 * -1. That is safe here by design - every value this layer
 * publishes is machine-generated from a safe alphabet (numbers,
 * canonical DTC codes, enum values, our own theme names). Free
 * text never crosses PPS in this system; definitions travel by
 * message passing (msg_proto.h), where they belong.
 *
 * Parsers: each parse function applies ONLY the attributes its
 * object owns, starting from whatever state the caller passes
 * (call vs_init() first for a clean slate). Unknown attributes
 * are ignored - a newer publisher never breaks an older reader.
 * A non-empty line without "::" is malformed and fails the
 * parse. The events outbox is not published: events are
 * consumed from the state owner, not broadcast.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef PPS_LAYOUT_H
#define PPS_LAYOUT_H

#include <stddef.h>

#include "gauge_themes.h"
#include "vehicle_state.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PPS_PATH_STATE  "/pps/vehicle/state"
#define PPS_PATH_DTCS   "/pps/vehicle/dtcs"
#define PPS_PATH_ALERTS "/pps/vehicle/alerts"
#define PPS_PATH_THEME  "/pps/vehicle/theme"

/*
 * The building block every formatter below is made of: append
 * one "key::value\n" line to buf at *used. Returns 0 on
 * success; -1 (writing nothing, *used unchanged) if the line
 * would not fit or the key/value carries an illegal character
 * (see the encoding rule above).
 */
int pps_append_attr(char *buf, size_t buflen, size_t *used,
                    const char *key, const char *value);

/*
 * Formatters. Each writes a NUL-terminated PPS object into buf
 * and returns the number of bytes written (excluding the NUL),
 * or -1 if the buffer is too small or a value is illegal. On
 * -1 the buffer contents are unspecified - never publish a
 * failed format.
 */
int pps_format_state(const vehicle_state_t *s, char *buf, size_t buflen);
int pps_format_dtcs(const vehicle_state_t *s, char *buf, size_t buflen);
int pps_format_alerts(const vehicle_state_t *s, char *buf, size_t buflen);
int pps_format_theme(const gauge_ui_state_t *ui, char *buf, size_t buflen);

/*
 * Parsers. Each returns 0 on success, -1 on malformed input.
 * Each applies only its own object's attributes (see above).
 */
int pps_parse_state(const char *text, vehicle_state_t *out);
int pps_parse_dtcs(const char *text, vehicle_state_t *out);
int pps_parse_alerts(const char *text, vehicle_state_t *out);
int pps_parse_theme(const char *text, gauge_ui_state_t *out);

#ifdef __cplusplus
}
#endif

#endif /* PPS_LAYOUT_H */
