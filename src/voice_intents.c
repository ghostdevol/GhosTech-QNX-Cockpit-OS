/*
 * voice_intents.c - the phrase table and the matcher. See
 * voice_intents.h for the doctrine: exact match after
 * normalization, NO_MATCH rather than a guess, parameters
 * validated to the range their command accepts.
 */
#include "voice_intents.h"

#include "bus_contract.h"   /* BUS_CTL_* - the landing commands */
#include "gauge_themes.h"   /* THEME_* - the theme arguments    */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* Spoken climate setpoints are Fahrenheit; the sane band a
 * driver can ask for. Outside it the phrase is NO_MATCH -
 * the layer will not form a setpoint nobody meant. */
#define VOICE_CLIMATE_MIN_F 40
#define VOICE_CLIMATE_MAX_F 95

/* One row of the phrase table. pattern is matched exactly,
 * except that a single "%d" marks the number slot: the phrase
 * must then be prefix + integer + suffix, exactly. fixed_arg /
 * has_fixed_arg carry the argument for intents whose argument
 * is chosen by WHICH phrase matched (the gauge themes). */
typedef struct {
    voice_intent_t intent;
    const char    *pattern;
    int            has_fixed_arg;
    int32_t        fixed_arg;
} voice_phrase_t;

static const voice_phrase_t PHRASES[] = {
    /* Hazards. */
    { VOICE_INTENT_HAZARDS_ON,  "hazards on",              0, 0 },
    { VOICE_INTENT_HAZARDS_ON,  "turn on the hazards",     0, 0 },
    { VOICE_INTENT_HAZARDS_ON,  "hazard lights on",        0, 0 },
    { VOICE_INTENT_HAZARDS_OFF, "hazards off",             0, 0 },
    { VOICE_INTENT_HAZARDS_OFF, "turn off the hazards",    0, 0 },
    { VOICE_INTENT_HAZARDS_OFF, "hazard lights off",       0, 0 },

    /* Locator. */
    { VOICE_INTENT_LOCATOR_PING, "find my car",            0, 0 },
    { VOICE_INTENT_LOCATOR_PING, "where is my car",        0, 0 },
    { VOICE_INTENT_LOCATOR_PING, "ping the locator",       0, 0 },
    { VOICE_INTENT_LOCATOR_OFF,  "stop the locator",       0, 0 },
    { VOICE_INTENT_LOCATOR_OFF,  "locator off",            0, 0 },
    { VOICE_INTENT_LOCATOR_OFF,  "stop flashing",          0, 0 },

    /* HVAC mode. */
    { VOICE_INTENT_HVAC_OFF,  "climate off",               0, 0 },
    { VOICE_INTENT_HVAC_OFF,  "turn off the climate",      0, 0 },
    { VOICE_INTENT_HVAC_OFF,  "hvac off",                  0, 0 },
    { VOICE_INTENT_HVAC_HEAT, "heat on",                   0, 0 },
    { VOICE_INTENT_HVAC_HEAT, "turn on the heat",          0, 0 },
    { VOICE_INTENT_HVAC_HEAT, "heater on",                 0, 0 },
    { VOICE_INTENT_HVAC_AC,   "ac on",                     0, 0 },
    { VOICE_INTENT_HVAC_AC,   "turn on the ac",            0, 0 },
    { VOICE_INTENT_HVAC_AC,   "air conditioning on",       0, 0 },

    /* Climate setpoint: the number is spoken Fahrenheit. */
    { VOICE_INTENT_CLIMATE_SET, "set temperature to %d",          0, 0 },
    { VOICE_INTENT_CLIMATE_SET, "set the temperature to %d",      0, 0 },
    { VOICE_INTENT_CLIMATE_SET, "set temperature to %d degrees",  0, 0 },
    { VOICE_INTENT_CLIMATE_SET, "temperature to %d",              0, 0 },

    /* Blower level: the number is percent. */
    { VOICE_INTENT_HVAC_FAN_SET, "fan to %d",                0, 0 },
    { VOICE_INTENT_HVAC_FAN_SET, "set fan to %d",            0, 0 },
    { VOICE_INTENT_HVAC_FAN_SET, "set the fan to %d",        0, 0 },
    { VOICE_INTENT_HVAC_FAN_SET, "fan to %d percent",        0, 0 },
    { VOICE_INTENT_HVAC_FAN_SET, "fan speed to %d",          0, 0 },

    /* Gauge themes: the phrase picks the design. */
    { VOICE_INTENT_SET_GAUGE_THEME, "classic gauges",
      1, THEME_CLASSIC },
    { VOICE_INTENT_SET_GAUGE_THEME, "gauge theme classic",
      1, THEME_CLASSIC },
    { VOICE_INTENT_SET_GAUGE_THEME, "sport gauges",
      1, THEME_SPORT },
    { VOICE_INTENT_SET_GAUGE_THEME, "gauge theme sport",
      1, THEME_SPORT },
    { VOICE_INTENT_SET_GAUGE_THEME, "ghosttech designz gauges",
      1, THEME_GHOSTTECH_DESIGNZ },
    { VOICE_INTENT_SET_GAUGE_THEME, "gauge theme ghosttech designz",
      1, THEME_GHOSTTECH_DESIGNZ },
    { VOICE_INTENT_SET_GAUGE_THEME, "night gauges",
      1, THEME_NIGHT },
    { VOICE_INTENT_SET_GAUGE_THEME, "gauge theme night",
      1, THEME_NIGHT },
    { VOICE_INTENT_SET_GAUGE_THEME, "blackberry qnx gauges",
      1, THEME_BLACKBERRY_QNX },
    { VOICE_INTENT_SET_GAUGE_THEME, "gauge theme blackberry qnx",
      1, THEME_BLACKBERRY_QNX },

    /* Fender work lights. */
    { VOICE_INTENT_FENDER_LIGHTS_ON,  "fender lights on",  0, 0 },
    { VOICE_INTENT_FENDER_LIGHTS_ON,  "tire lights on",    0, 0 },
    { VOICE_INTENT_FENDER_LIGHTS_ON,  "work lights on",    0, 0 },
    { VOICE_INTENT_FENDER_LIGHTS_OFF, "fender lights off", 0, 0 },
    { VOICE_INTENT_FENDER_LIGHTS_OFF, "tire lights off",   0, 0 },
    { VOICE_INTENT_FENDER_LIGHTS_OFF, "work lights off",   0, 0 },
};

int voice_intent_control_cmd(voice_intent_t intent)
{
    switch (intent) {
    case VOICE_INTENT_HAZARDS_ON:        return BUS_CTL_HAZARDS_ON;
    case VOICE_INTENT_HAZARDS_OFF:       return BUS_CTL_HAZARDS_OFF;
    case VOICE_INTENT_LOCATOR_PING:      return BUS_CTL_LOCATOR_PING;
    case VOICE_INTENT_LOCATOR_OFF:       return BUS_CTL_LOCATOR_OFF;
    case VOICE_INTENT_HVAC_OFF:          return BUS_CTL_HVAC_OFF;
    case VOICE_INTENT_HVAC_HEAT:         return BUS_CTL_HVAC_HEAT;
    case VOICE_INTENT_HVAC_AC:           return BUS_CTL_HVAC_AC;
    case VOICE_INTENT_CLIMATE_SET:       return BUS_CTL_CLIMATE_SET;
    case VOICE_INTENT_HVAC_FAN_SET:      return BUS_CTL_HVAC_FAN_SET;
    case VOICE_INTENT_SET_GAUGE_THEME:   return BUS_CTL_SET_GAUGE_THEME;
    case VOICE_INTENT_FENDER_LIGHTS_ON:  return BUS_CTL_FENDER_LIGHTS_ON;
    case VOICE_INTENT_FENDER_LIGHTS_OFF: return BUS_CTL_FENDER_LIGHTS_OFF;
    case VOICE_INTENT_NONE:
    case VOICE_INTENT_COUNT:
    default:                             return -1;
    }
}

const char *voice_intent_name(voice_intent_t intent)
{
    switch (intent) {
    case VOICE_INTENT_NONE:              return "NONE";
    case VOICE_INTENT_HAZARDS_ON:        return "HAZARDS_ON";
    case VOICE_INTENT_HAZARDS_OFF:       return "HAZARDS_OFF";
    case VOICE_INTENT_LOCATOR_PING:      return "LOCATOR_PING";
    case VOICE_INTENT_LOCATOR_OFF:       return "LOCATOR_OFF";
    case VOICE_INTENT_HVAC_OFF:          return "HVAC_OFF";
    case VOICE_INTENT_HVAC_HEAT:         return "HVAC_HEAT";
    case VOICE_INTENT_HVAC_AC:           return "HVAC_AC";
    case VOICE_INTENT_CLIMATE_SET:       return "CLIMATE_SET";
    case VOICE_INTENT_HVAC_FAN_SET:      return "HVAC_FAN_SET";
    case VOICE_INTENT_SET_GAUGE_THEME:   return "SET_GAUGE_THEME";
    case VOICE_INTENT_FENDER_LIGHTS_ON:  return "FENDER_LIGHTS_ON";
    case VOICE_INTENT_FENDER_LIGHTS_OFF: return "FENDER_LIGHTS_OFF";
    case VOICE_INTENT_COUNT:             return "COUNT";
    default:                             return "UNKNOWN";
    }
}

/*
 * Normalize a phrase for matching: lowercase, collapse every
 * whitespace run to one space, trim the ends, and drop
 * trailing sentence punctuation (".", "!", "?"). Returns 0,
 * or -1 if the phrase does not fit the buffer (a phrase that
 * long is not in the table anyway).
 */
#define VOICE_PHRASE_MAX 128

static int normalize(const char *phrase, char *out, size_t outlen)
{
    size_t i;
    size_t n = 0;
    int pending_space = 0;

    if (phrase == NULL) {
        return -1;
    }
    for (i = 0; phrase[i] != '\0'; i++) {
        unsigned char c = (unsigned char)phrase[i];

        if (isspace(c)) {
            pending_space = (n > 0);
            continue;
        }
        if (pending_space) {
            if (n + 1 >= outlen) {
                return -1;
            }
            out[n++] = ' ';
            pending_space = 0;
        }
        if (n + 1 >= outlen) {
            return -1;
        }
        out[n++] = (char)tolower(c);
    }
    while (n > 0 && (out[n - 1] == '.' || out[n - 1] == '!' ||
                     out[n - 1] == '?')) {
        n--;
    }
    while (n > 0 && out[n - 1] == ' ') {
        n--;
    }
    out[n] = '\0';
    return 0;
}

/*
 * Match one table pattern against a normalized phrase. Plain
 * patterns must equal the phrase. A "%d" pattern splits into
 * prefix and suffix: the phrase must be exactly prefix +
 * integer + suffix, and the integer lands in *num.
 * Returns 1 on a match, 0 otherwise.
 */
static int pattern_match(const char *pattern, const char *phrase,
                         long *num)
{
    const char *slot = strstr(pattern, "%d");
    size_t plen;
    size_t slen;
    size_t phlen;

    if (slot == NULL) {
        return strcmp(pattern, phrase) == 0;
    }
    plen = (size_t)(slot - pattern);
    slen = strlen(slot + 2);
    phlen = strlen(phrase);
    if (phlen < plen + slen + 1) {
        return 0;   /* no room for even one digit */
    }
    if (memcmp(phrase, pattern, plen) != 0) {
        return 0;
    }
    if (slen > 0 && memcmp(phrase + phlen - slen, slot + 2, slen) != 0) {
        return 0;
    }
    {
        char   mid[24];
        size_t mlen = phlen - plen - slen;
        char  *end;
        long   v;

        if (mlen == 0 || mlen >= sizeof(mid)) {
            return 0;
        }
        memcpy(mid, phrase + plen, mlen);
        mid[mlen] = '\0';
        v = strtol(mid, &end, 10);
        if (end == mid || *end != '\0') {
            return 0;
        }
        *num = v;
    }
    return 1;
}

int voice_parse(const char *phrase, voice_result_t *out)
{
    char   norm[VOICE_PHRASE_MAX];
    size_t i;

    if (out == NULL) {
        return -1;
    }
    out->intent = VOICE_INTENT_NONE;
    out->control_cmd = -1;
    out->has_arg = 0;
    out->arg0 = 0;

    if (phrase == NULL || normalize(phrase, norm, sizeof(norm)) != 0) {
        return -1;
    }

    for (i = 0; i < sizeof(PHRASES) / sizeof(PHRASES[0]); i++) {
        const voice_phrase_t *row = &PHRASES[i];
        long num = 0;

        if (!pattern_match(row->pattern, norm, &num)) {
            continue;
        }
        out->intent = row->intent;
        out->control_cmd = voice_intent_control_cmd(row->intent);
        if (row->has_fixed_arg) {
            out->has_arg = 1;
            out->arg0 = row->fixed_arg;
        } else if (row->intent == VOICE_INTENT_CLIMATE_SET) {
            /* Spoken Fahrenheit -> the bus's tenths of a
             * degree C, rounded to the nearest tenth. */
            double c;

            if (num < VOICE_CLIMATE_MIN_F || num > VOICE_CLIMATE_MAX_F) {
                out->intent = VOICE_INTENT_NONE;
                out->control_cmd = -1;
                return -1;
            }
            c = ((double)num - 32.0) * 5.0 / 9.0;
            out->has_arg = 1;
            out->arg0 = (int32_t)(c * 10.0 + (c >= 0.0 ? 0.5 : -0.5));
        } else if (row->intent == VOICE_INTENT_HVAC_FAN_SET) {
            if (num < 0 || num > 100) {
                out->intent = VOICE_INTENT_NONE;
                out->control_cmd = -1;
                return -1;
            }
            out->has_arg = 1;
            out->arg0 = (int32_t)num;
        }
        return 0;
    }
    return -1;
}
