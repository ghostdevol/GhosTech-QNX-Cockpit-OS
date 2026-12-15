/*
 * dtc_defs.c - DTC definitions layer for GhostScan QNX.
 *
 * The starter table below holds SAE J2012 generic (second digit 0)
 * codes whose meanings are standard across makes. Meanings are
 * written in plain words on purpose: the dash shows the meaning,
 * not just the address. Manufacturer-specific codes are NOT in this
 * table - they are answered honestly by dtc_classify() instead of
 * being guessed at.
 */
#include "dtc_defs.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Starter definition table (SAE J2012 generic codes).                 */
/* ------------------------------------------------------------------ */
static const dtc_def_t dtc_table[] = {
    { "P0011", "Engine timing (variable valve timing)",
      "The intake camshaft on bank 1 is sitting more advanced than the "
      "engine computer commanded - the variable valve timing system is "
      "not landing where it was told to.",
      DTC_SEV_ATTENTION,
      "Engine oil level and condition first - low or dirty oil is the "
      "most common cause; then the camshaft actuator solenoid." },

    { "P0101", "Fuel and air metering",
      "The mass airflow sensor's reading does not match what the engine "
      "computer expects for the current speed and load - the engine is "
      "measuring its incoming air wrong.",
      DTC_SEV_ATTENTION,
      "Air filter and intake ducting for blockage or leaks, then the "
      "MAF sensor for contamination." },

    { "P0128", "Engine cooling",
      "The engine is warming up too slowly, or running cooler than it "
      "should - the thermostat is most likely stuck open.",
      DTC_SEV_ATTENTION,
      "Coolant level first, then the thermostat." },

    { "P0135", "Fuel and air metering (oxygen sensor)",
      "The heater circuit inside the bank 1 front oxygen sensor has "
      "failed, so after a cold start the sensor is slow to begin "
      "reading accurately.",
      DTC_SEV_INFO,
      "The sensor's heater-circuit fuse and wiring, then the sensor "
      "itself." },

    { "P0171", "Fuel and air metering",
      "Bank 1 is running lean - too much air, or too little fuel, for "
      "the engine computer to correct on its own.",
      DTC_SEV_ATTENTION,
      "Vacuum and intake leaks first, then fuel pressure and the MAF "
      "sensor." },

    { "P0172", "Fuel and air metering",
      "Bank 1 is running rich - too much fuel, or too little air, is "
      "reaching the cylinders.",
      DTC_SEV_ATTENTION,
      "Fuel pressure first (a leaking regulator or injector), then the "
      "air filter and MAF sensor." },

    { "P0174", "Fuel and air metering",
      "Bank 2 is running lean - too much air, or too little fuel, for "
      "the engine computer to correct on its own.",
      DTC_SEV_ATTENTION,
      "Vacuum and intake leaks first, then fuel pressure and the MAF "
      "sensor." },

    { "P0300", "Ignition and misfire",
      "Multiple cylinders are misfiring at random. The engine is "
      "skipping power strokes - expect shaking and lost power - and "
      "unburned fuel is reaching the catalytic converter, which can "
      "overheat it.",
      DTC_SEV_SERIOUS,
      "Spark plugs and ignition coils first, then fuel pressure and "
      "vacuum leaks." },

    { "P0301", "Ignition and misfire",
      "Cylinder 1 is misfiring - it is failing to produce power on "
      "some or all of its strokes.",
      DTC_SEV_SERIOUS,
      "Swap cylinder 1's coil and plug with another cylinder's and see "
      "whether the misfire follows them." },

    { "P0325", "Ignition and knock control",
      "The knock sensor circuit on bank 1 has a fault, so the engine "
      "computer cannot hear detonation. It pulls ignition timing back "
      "to protect the engine - expect reduced power and economy.",
      DTC_SEV_ATTENTION,
      "Knock sensor wiring and connector for damage or corrosion, "
      "then the sensor." },

    { "P0335", "Engine position sensing",
      "The crankshaft position sensor circuit has a fault. The engine "
      "computer is losing track of crankshaft position, which can "
      "cause hard starting, stalling, or a no-start.",
      DTC_SEV_SERIOUS,
      "The sensor's connector and wiring for damage, then the sensor "
      "itself." },

    { "P0340", "Engine position sensing",
      "The camshaft position sensor circuit has a fault. The engine "
      "computer cannot reliably tell which stroke each cylinder is "
      "on - expect long cranking and possible stalling.",
      DTC_SEV_ATTENTION,
      "The sensor's connector and wiring for damage, then the sensor "
      "itself." },

    { "P0401", "Emission control (EGR)",
      "Exhaust gas recirculation flow is too low - the EGR system is "
      "not passing as much exhaust back into the intake as commanded, "
      "which raises combustion temperatures and NOx emissions.",
      DTC_SEV_ATTENTION,
      "The EGR valve and its passages for carbon blockage." },

    { "P0420", "Emission control (catalyst)",
      "The catalytic converter on bank 1 is no longer cleaning the "
      "exhaust efficiently - its measured performance has fallen "
      "below the required threshold.",
      DTC_SEV_ATTENTION,
      "Fix anything causing misfires or rich/lean running first, and "
      "check for exhaust leaks - a converter code is often the "
      "symptom, not the disease. Then the converter itself." },

    { "P0442", "Emission control (evaporative)",
      "A small leak was detected in the evaporative emissions system - "
      "fuel vapour is escaping somewhere it should not.",
      DTC_SEV_INFO,
      "Fuel cap seal and tightness first, then the EVAP hoses and "
      "connections." },

    { "P0455", "Emission control (evaporative)",
      "A large leak was detected in the evaporative emissions system. "
      "Most often the fuel cap is loose, missing, or its seal has "
      "failed - but a disconnected hose does it too.",
      DTC_SEV_ATTENTION,
      "Fuel cap first - remove it, inspect the seal, refit it until "
      "it clicks. Then EVAP hoses." },

    { "P0500", "Vehicle speed sensing",
      "The vehicle speed sensor signal is missing or implausible. The "
      "speedometer, transmission shifting, and cruise control may all "
      "misbehave.",
      DTC_SEV_ATTENTION,
      "Speed sensor wiring and connector, then the sensor." },

    { "P0507", "Idle control",
      "The engine is idling faster than the computer commanded.",
      DTC_SEV_INFO,
      "Vacuum leaks, and a dirty or sticking throttle body." },

    { "P0562", "Electrical and charging",
      "System voltage is low - the battery is not being charged "
      "properly or is itself failing. Once the battery runs down the "
      "car can stall and will not restart.",
      DTC_SEV_SERIOUS,
      "Battery terminals and cables first, then alternator output "
      "and battery condition." },

    { "P0700", "Transmission control",
      "The transmission control module has fault codes of its own "
      "stored and is asking the engine computer to turn on the "
      "warning light. This code is a pointer, not the fault itself.",
      DTC_SEV_ATTENTION,
      "Read the transmission module's own codes with a scanner that "
      "can reach it." },

    { "C0035", "Brakes and traction (wheel speed)",
      "The left front wheel speed sensor circuit has a fault. "
      "Anti-lock braking and traction control lose sight of that "
      "wheel and may switch themselves off.",
      DTC_SEV_ATTENTION,
      "The sensor wiring at the wheel - it flexes with steering - "
      "and its connector, then the sensor." },

    { "C0040", "Brakes and traction (wheel speed)",
      "The right front wheel speed sensor circuit has a fault. "
      "Anti-lock braking and traction control lose sight of that "
      "wheel and may switch themselves off.",
      DTC_SEV_ATTENTION,
      "The sensor wiring at the wheel - it flexes with steering - "
      "and its connector, then the sensor." },

    { "U0100", "Network communication",
      "The vehicle's other modules have lost communication with the "
      "engine control module - the engine computer is not answering "
      "on the network.",
      DTC_SEV_CRITICAL,
      "Battery voltage and the engine computer's power and ground "
      "connections first, then the network wiring." },

    { "U0121", "Network communication",
      "Modules on the vehicle network have lost communication with "
      "the anti-lock brake control module - it is not answering.",
      DTC_SEV_SERIOUS,
      "The ABS module's power, grounds, and connector, then the "
      "network wiring." },
};

#define DTC_TABLE_LEN (sizeof(dtc_table) / sizeof(dtc_table[0]))

/* ------------------------------------------------------------------ */
/* Implementation                                                      */
/* ------------------------------------------------------------------ */

int dtc_normalize(const char *in, char out[6])
{
    size_t i;
    size_t len;

    if (in == NULL || out == NULL) {
        return -1;
    }

    /* Trim surrounding whitespace. */
    while (*in != '\0' && isspace((unsigned char)*in)) {
        in++;
    }
    len = strlen(in);
    while (len > 0 && isspace((unsigned char)in[len - 1])) {
        len--;
    }
    if (len != 5) {
        return -1;
    }

    for (i = 0; i < 5; i++) {
        out[i] = (char)toupper((unsigned char)in[i]);
    }
    out[5] = '\0';

    /* Shape: [PCBU] [0-3] [0-9] [0-9A-F] [0-9A-F] */
    if (out[0] != 'P' && out[0] != 'C' && out[0] != 'B' && out[0] != 'U') {
        return -1;
    }
    if (out[1] < '0' || out[1] > '3') {
        return -1;
    }
    if (!isdigit((unsigned char)out[2])) {
        return -1;
    }
    if (!isxdigit((unsigned char)out[3]) || !isxdigit((unsigned char)out[4])) {
        return -1;
    }
    return 0;
}

const dtc_def_t *dtc_lookup(const char *code)
{
    char norm[6];
    size_t i;

    if (dtc_normalize(code, norm) != 0) {
        return NULL;
    }
    for (i = 0; i < DTC_TABLE_LEN; i++) {
        if (strcmp(dtc_table[i].code, norm) == 0) {
            return &dtc_table[i];
        }
    }
    return NULL;
}

size_t dtc_table_count(void)
{
    return DTC_TABLE_LEN;
}

int dtc_classify(const char *code, dtc_class_t *out)
{
    char norm[6];

    if (out == NULL || dtc_normalize(code, norm) != 0) {
        return -1;
    }

    out->letter = norm[0];
    switch (norm[0]) {
    case 'P': out->system_name = "Powertrain";            break;
    case 'C': out->system_name = "Chassis";               break;
    case 'B': out->system_name = "Body";                  break;
    default:  out->system_name = "Network communication"; break;
    }

    switch (norm[1]) {
    case '0':
    case '2':  out->scope = DTC_SCOPE_GENERIC;      break;
    case '1':  out->scope = DTC_SCOPE_MANUFACTURER; break;
    default:   out->scope = DTC_SCOPE_MIXED;        break;
    }
    return 0;
}

const char *dtc_severity_name(dtc_severity_t sev)
{
    switch (sev) {
    case DTC_SEV_INFO:      return "INFO";
    case DTC_SEV_ATTENTION: return "ATTENTION";
    case DTC_SEV_SERIOUS:   return "SERIOUS";
    case DTC_SEV_CRITICAL:  return "CRITICAL";
    default:                return "UNKNOWN";
    }
}

int dtc_format(char *buf, size_t buflen, const char *code)
{
    char norm[6];
    const dtc_def_t *def;
    dtc_class_t cls;

    if (buf == NULL) {
        return -1;
    }

    if (dtc_normalize(code, norm) != 0) {
        return snprintf(buf, buflen,
            "%s - not a well-formed DTC (expected a letter P, C, B or U "
            "followed by four characters, e.g. P0171).",
            code != NULL ? code : "(null)");
    }

    def = dtc_lookup(norm);
    if (def != NULL) {
        return snprintf(buf, buflen,
            "%s - %s [%s]: %s Check first: %s",
            def->code, def->system, dtc_severity_name(def->severity),
            def->meaning, def->check_first);
    }

    /* Well-formed but undefined: answer honestly from the shape. */
    dtc_classify(norm, &cls);
    {
        const char *scope_words;
        switch (cls.scope) {
        case DTC_SCOPE_GENERIC:
            scope_words = "a generic code, the same on every make";
            break;
        case DTC_SCOPE_MANUFACTURER:
            scope_words = "a manufacturer-specific code - its meaning "
                          "is defined by the maker and varies by vehicle";
            break;
        default:
            scope_words = "a partly manufacturer-specific code";
            break;
        }
        return snprintf(buf, buflen,
            "%s - %s: %s. No definition on file for this code.",
            norm, cls.system_name, scope_words);
    }
}
