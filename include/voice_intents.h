/*
 * voice_intents.h - the voice-command INTENT layer for
 * GhostScan QNX.
 *
 * This module is deliberately only half of voice control: the
 * half that is portable and testable. It maps an already-
 * recognized phrase ("turn on the hazards") to one of the
 * EXISTING owner control commands in bus_contract.h, with its
 * argument already in the command's arg0 units, ready to drop
 * into a bus_send_command_req_t. Turning audio into phrases -
 * the speech recognizer - is a later platform piece; nothing
 * here listens to anything.
 *
 * Voice changes nothing about authorization: the intent lands
 * on the same signed control path as the phone and the dash
 * (see bus_contract.h), and is authorized there, the same way.
 * This layer only translates.
 *
 * Matching discipline: a phrase matches when, after
 * normalization (case folded, whitespace collapsed, trailing
 * sentence punctuation dropped), it equals a table entry
 * exactly, or fits an entry's "%d" number slot exactly.
 * Anything else is VOICE_INTENT_NONE - NO_MATCH. The layer
 * never guesses: a phrase it does not know is refused, not
 * approximated to the nearest command. A parameter outside
 * the range its command would accept is also NO_MATCH - the
 * layer cannot form a command the bus would reject.
 *
 * Units at the human surface: the climate setpoint is spoken
 * in Fahrenheit (the driver's units) and converted here to
 * the bus's tenths of a degree C. The model stays metric; the
 * interface speaks human. Fan levels are percent, as on the
 * bus.
 *
 * There is deliberately NO headlight intent: the command set
 * has no headlight override - the headlights are the LDR
 * automation's, full stop - so there is nothing legal for a
 * voice light command to land on. "Lights" phrases resolve
 * only where a command exists: the fender work lights.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef VOICE_INTENTS_H
#define VOICE_INTENTS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VOICE_INTENT_NONE = 0,      /* no match - never a guess      */
    VOICE_INTENT_HAZARDS_ON,
    VOICE_INTENT_HAZARDS_OFF,
    VOICE_INTENT_LOCATOR_PING,
    VOICE_INTENT_LOCATOR_OFF,
    VOICE_INTENT_HVAC_OFF,
    VOICE_INTENT_HVAC_HEAT,
    VOICE_INTENT_HVAC_AC,
    VOICE_INTENT_CLIMATE_SET,   /* arg0: setpoint, tenths degC   */
    VOICE_INTENT_HVAC_FAN_SET,  /* arg0: blower percent 0-100    */
    VOICE_INTENT_SET_GAUGE_THEME, /* arg0: a THEME_* id          */
    VOICE_INTENT_FENDER_LIGHTS_ON,
    VOICE_INTENT_FENDER_LIGHTS_OFF,
    VOICE_INTENT_COUNT          /* not an intent: the set size   */
} voice_intent_t;

/* What a recognized phrase resolves to: the intent, the bus
 * control command it lands on, and the command's argument
 * (has_arg 0 for commands that take none; arg0 is then 0). */
typedef struct {
    voice_intent_t intent;
    int            control_cmd; /* a bus_control_cmd_t value,
                                   or -1 when intent is NONE     */
    int            has_arg;
    int32_t        arg0;
} voice_result_t;

/*
 * Resolve a recognized phrase to its intent and command.
 * Returns 0 on a match (out filled), -1 on NO_MATCH (out
 * filled with VOICE_INTENT_NONE and control_cmd -1). NULL
 * arguments are NO_MATCH.
 */
int voice_parse(const char *phrase, voice_result_t *out);

/*
 * The bus control command an intent lands on (a
 * bus_control_cmd_t value), or -1 for VOICE_INTENT_NONE and
 * out-of-set values. voice_parse() fills its result from this
 * same mapping - the two can never disagree.
 */
int voice_intent_control_cmd(voice_intent_t intent);

/* "HAZARDS_ON" / "CLIMATE_SET" / ... / "NONE" / "UNKNOWN". */
const char *voice_intent_name(voice_intent_t intent);

#ifdef __cplusplus
}
#endif

#endif /* VOICE_INTENTS_H */
