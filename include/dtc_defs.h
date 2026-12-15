/*
 * dtc_defs.h - DTC definitions layer for GhostScan QNX.
 *
 * Doctrine: a diagnostic trouble code is an address, not an answer.
 * The definition is the meaning. This layer turns a raw code string
 * ("P0171") into the system it belongs to, what it means in plain
 * words a driver can act on, how serious it is, and what to check
 * first. Output is never a bare code.
 *
 * This layer is portable C99: no QNX headers, no OS calls. It is
 * shared verbatim by the QNX services and the host-side tests/tools.
 */
#ifndef DTC_DEFS_H
#define DTC_DEFS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Severity ladder, lowest to highest. */
typedef enum {
    DTC_SEV_INFO = 0,   /* worth knowing; car is fine to drive        */
    DTC_SEV_ATTENTION,  /* get it looked at; don't ignore it           */
    DTC_SEV_SERIOUS,    /* drivability or safety is affected now       */
    DTC_SEV_CRITICAL    /* a core system is offline or unreachable     */
} dtc_severity_t;

/* One definition. All strings are static; do not free. */
typedef struct {
    const char    *code;        /* canonical 5-char code, e.g. "P0171"  */
    const char    *system;      /* e.g. "Fuel and air metering"         */
    const char    *meaning;     /* plain words: what is actually wrong  */
    dtc_severity_t severity;
    const char    *check_first; /* first thing to check, and why        */
} dtc_def_t;

/* Scope of a code per SAE J2012, from its second character. */
typedef enum {
    DTC_SCOPE_GENERIC = 0,      /* second char '0' or '2': SAE-defined,
                                   same meaning on every make          */
    DTC_SCOPE_MANUFACTURER,     /* second char '1': defined by the maker    */
    DTC_SCOPE_MIXED             /* second char '3': split between SAE and
                                   manufacturer definitions            */
} dtc_scope_t;

/* Classification of any well-formed code, defined or not. */
typedef struct {
    char         letter;       /* 'P', 'C', 'B' or 'U'                    */
    const char  *system_name;  /* "Powertrain", "Chassis", "Body",
                                  "Network communication"                 */
    dtc_scope_t  scope;
} dtc_class_t;

/*
 * Normalize a user-supplied code into canonical form (upper case,
 * surrounding whitespace trimmed) in out[6]. Returns 0 on success,
 * -1 if the input is not a well-formed 5-character DTC.
 */
int dtc_normalize(const char *in, char out[6]);

/*
 * Look up a definition by code. Case-insensitive. Returns NULL when
 * the code is not in the table (use dtc_classify for an honest
 * partial answer in that case).
 */
const dtc_def_t *dtc_lookup(const char *code);

/* Number of definitions in the built-in table. */
size_t dtc_table_count(void);

/*
 * Classify any well-formed code by its first two characters.
 * Returns 0 and fills *out on success, -1 if the code is malformed.
 * This is what lets an undefined code still get an honest answer:
 * "manufacturer-specific powertrain code - no definition on file."
 */
int dtc_classify(const char *code, dtc_class_t *out);

/* "INFO" / "ATTENTION" / "SERIOUS" / "CRITICAL" / "UNKNOWN". */
const char *dtc_severity_name(dtc_severity_t sev);

/*
 * Render one code as a single human-readable line for the dash.
 * Known code:   code, system, severity, plain meaning, check-first.
 * Unknown code: code, classified system and scope, and an explicit
 *               "no definition on file" - never silence, never a
 *               bare code.
 * Malformed:    says so, and shows the expected shape.
 * snprintf semantics: returns the length that would have been
 * written, excluding the NUL.
 */
int dtc_format(char *buf, size_t buflen, const char *code);

#ifdef __cplusplus
}
#endif

#endif /* DTC_DEFS_H */
