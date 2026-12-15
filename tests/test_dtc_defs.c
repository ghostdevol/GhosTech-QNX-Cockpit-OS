/*
 * test_dtc_defs.c - host tests for the DTC definitions layer.
 *
 * These tests guard the doctrine: a code is an address, the
 * definition is the meaning, and the dash never shows a bare code.
 * If a check fails, the layer is wrong - not the check.
 */
#include "dtc_defs.h"

#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failures = 0;

#define CHECK(cond) do {                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                               \
    } while (0)

static int str_contains(const char *haystack, const char *needle)
{
    if (haystack == NULL) {
        return 0;
    }
    return strstr(haystack, needle) != NULL;
}

#define CHECK_STR_CONTAINS(haystack, needle) do {                       \
        checks++;                                                       \
        if (!str_contains((haystack), (needle))) {                      \
            failures++;                                                 \
            printf("FAIL %s:%d: \"%s\" does not contain \"%s\"\n",      \
                   __FILE__, __LINE__,                                  \
                   (haystack) != NULL ? (haystack) : "(null)", needle); \
        }                                                               \
    } while (0)

int main(void)
{
    const dtc_def_t *def;
    dtc_class_t cls;
    char line[1024];
    char norm[6];

    /* --- Table sanity ------------------------------------------- */
    CHECK(dtc_table_count() >= 24);

    /* Every starter-table code resolves, is fully populated, and
     * carries a plain meaning and a check-first hint - no stubs. */
    {
        static const char *const starter[] = {
            "P0011", "P0101", "P0128", "P0135", "P0171", "P0172",
            "P0174", "P0300", "P0301", "P0325", "P0335", "P0340",
            "P0401", "P0420", "P0442", "P0455", "P0500", "P0507",
            "P0562", "P0700", "C0035", "C0040", "U0100", "U0121"
        };
        size_t i;
        CHECK(sizeof(starter) / sizeof(starter[0]) == dtc_table_count());
        for (i = 0; i < sizeof(starter) / sizeof(starter[0]); i++) {
            const dtc_def_t *d = dtc_lookup(starter[i]);
            CHECK(d != NULL);
            CHECK(d != NULL && d->system != NULL && d->system[0] != '\0');
            CHECK(d != NULL && d->meaning != NULL && strlen(d->meaning) > 40);
            CHECK(d != NULL && d->check_first != NULL && d->check_first[0] != '\0');
        }
    }

    /* --- Known codes resolve, with the right system/severity ----- */
    def = dtc_lookup("P0171");
    CHECK(def != NULL);
    CHECK(def != NULL && strcmp(def->code, "P0171") == 0);
    CHECK(def != NULL && strcmp(def->system, "Fuel and air metering") == 0);
    CHECK(def != NULL && def->severity == DTC_SEV_ATTENTION);
    CHECK_STR_CONTAINS(def != NULL ? def->meaning : NULL, "lean");

    def = dtc_lookup("P0300");
    CHECK(def != NULL && def->severity == DTC_SEV_SERIOUS);
    CHECK_STR_CONTAINS(def != NULL ? def->meaning : NULL, "misfir");

    def = dtc_lookup("P0420");
    CHECK(def != NULL && def->severity == DTC_SEV_ATTENTION);
    CHECK_STR_CONTAINS(def != NULL ? def->meaning : NULL, "catalytic converter");

    def = dtc_lookup("U0100");
    CHECK(def != NULL && def->severity == DTC_SEV_CRITICAL);
    CHECK(def != NULL && strcmp(def->system, "Network communication") == 0);

    def = dtc_lookup("C0035");
    CHECK(def != NULL);
    CHECK_STR_CONTAINS(def != NULL ? def->meaning : NULL, "wheel speed sensor");

    def = dtc_lookup("P0455");
    CHECK(def != NULL);
    CHECK_STR_CONTAINS(def != NULL ? def->check_first : NULL, "Fuel cap");

    /* --- Case-insensitivity and whitespace tolerance ------------- */
    CHECK(dtc_lookup("p0171") == dtc_lookup("P0171"));
    CHECK(dtc_lookup("p0420") != NULL);
    CHECK(dtc_lookup("  P0171 ") != NULL);
    CHECK(dtc_normalize("u0100", norm) == 0 && strcmp(norm, "U0100") == 0);

    /* --- Malformed input is rejected, never guessed -------------- */
    CHECK(dtc_lookup("P017") == NULL);
    CHECK(dtc_lookup("P01711") == NULL);
    CHECK(dtc_lookup("X0171") == NULL);
    CHECK(dtc_lookup("P4171") == NULL);   /* second digit must be 0-3 */
    CHECK(dtc_lookup("") == NULL);
    CHECK(dtc_lookup(NULL) == NULL);
    CHECK(dtc_normalize("hello", norm) == -1);
    CHECK(dtc_classify("nope", &cls) == -1);

    /* --- Unknown codes classify honestly -------------------------- */
    CHECK(dtc_lookup("P2059") == NULL);   /* the concept doc's example */
    CHECK(dtc_classify("P2059", &cls) == 0);
    CHECK(cls.letter == 'P');
    CHECK(strcmp(cls.system_name, "Powertrain") == 0);
    CHECK(cls.scope == DTC_SCOPE_GENERIC);

    CHECK(dtc_classify("P1234", &cls) == 0);
    CHECK(cls.scope == DTC_SCOPE_MANUFACTURER);

    CHECK(dtc_classify("C0561", &cls) == 0);
    CHECK(cls.letter == 'C' && cls.scope == DTC_SCOPE_GENERIC);

    CHECK(dtc_classify("B1234", &cls) == 0);
    CHECK(strcmp(cls.system_name, "Body") == 0);

    CHECK(dtc_classify("U3345", &cls) == 0);
    CHECK(cls.scope == DTC_SCOPE_MIXED);

    /* --- Formatter: meaning on the line, never a bare code -------- */
    dtc_format(line, sizeof(line), "P0171");
    CHECK_STR_CONTAINS(line, "P0171");
    CHECK_STR_CONTAINS(line, "Fuel and air metering");
    CHECK_STR_CONTAINS(line, "ATTENTION");
    CHECK_STR_CONTAINS(line, "lean");
    CHECK_STR_CONTAINS(line, "Check first:");
    CHECK(strcmp(line, "P0171") != 0);

    dtc_format(line, sizeof(line), "p0301");
    CHECK_STR_CONTAINS(line, "P0301");
    CHECK_STR_CONTAINS(line, "Cylinder 1");
    CHECK_STR_CONTAINS(line, "SERIOUS");

    /* Unknown code: honest partial answer, explicitly undefined. */
    dtc_format(line, sizeof(line), "P2059");
    CHECK_STR_CONTAINS(line, "P2059");
    CHECK_STR_CONTAINS(line, "Powertrain");
    CHECK_STR_CONTAINS(line, "No definition on file");

    dtc_format(line, sizeof(line), "P1870");
    CHECK_STR_CONTAINS(line, "manufacturer-specific");
    CHECK_STR_CONTAINS(line, "No definition on file");

    /* Malformed input: the line says so. */
    dtc_format(line, sizeof(line), "XYZ");
    CHECK_STR_CONTAINS(line, "not a well-formed DTC");

    /* Severity names cover the ladder. */
    CHECK(strcmp(dtc_severity_name(DTC_SEV_INFO), "INFO") == 0);
    CHECK(strcmp(dtc_severity_name(DTC_SEV_ATTENTION), "ATTENTION") == 0);
    CHECK(strcmp(dtc_severity_name(DTC_SEV_SERIOUS), "SERIOUS") == 0);
    CHECK(strcmp(dtc_severity_name(DTC_SEV_CRITICAL), "CRITICAL") == 0);

    printf("test_dtc_defs: %d checks, %d failures\n", checks, failures);
    if (failures == 0) {
        printf("ALL TESTS PASSED\n");
        return 0;
    }
    return 1;
}
