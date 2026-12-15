/*
 * gauge_themes.h - the switchable gauge-design contract for
 * GhostScan QNX.
 *
 * Daniel's requirement (2026-11-21): the cockpit's gauges are
 * SWITCHABLE DESIGNS. The driver flips between gauge faces, and
 * every process in the system - dash, phone, services - has to
 * agree on which design is active. That agreement is this file:
 * the theme set is data (an id, a display name, a one-line
 * description per design), the active theme is carried by the
 * bus control command BUS_CTL_SET_GAUGE_THEME and published in
 * the PPS theme object (see pps_layout.h).
 *
 * One of the designs is GhostTech Designz - Daniel's brand, his
 * spelling - a first-class design in the set, not a splash
 * screen. Another is BlackBerry QNX, the sponsor's own brand as
 * a gauge face: a nod to the judges.
 *
 * The active theme is UI state. It deliberately does NOT live in
 * vehicle_state_t - the vehicle does not have a gauge face, the
 * cockpit does. It lives in gauge_ui_state_t below, beside the
 * vehicle state, owned by the face and settable from the dash
 * or the phone.
 *
 * This chunk is the contract only. Rendering each design is the
 * cockpit-face chunk's work.
 *
 * Portable C99: no QNX headers, no OS calls.
 */
#ifndef GAUGE_THEMES_H
#define GAUGE_THEMES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Theme ids. The numeric values are part of the contract: they
 * travel in BUS_CTL_SET_GAUGE_THEME and in the PPS theme object,
 * so they never change once assigned. New designs append. */
typedef enum {
    THEME_CLASSIC = 0,          /* the factory look                  */
    THEME_SPORT,                /* swept, tach-first                 */
    THEME_GHOSTTECH_DESIGNZ,    /* Daniel's brand, his spelling      */
    THEME_NIGHT,                /* dim red, after dark               */
    THEME_BLACKBERRY_QNX,       /* the sponsor's brand, for the judges */
    THEME_COUNT                 /* not a theme: the size of the set  */
} gauge_theme_id_t;

/* One design in the set. All strings are static; do not free. */
typedef struct {
    int         id;             /* a THEME_* value                   */
    const char *name;           /* display name, e.g. "Night"        */
    const char *description;    /* one line: what the face is        */
} gauge_theme_t;

/* Number of designs in the set (THEME_COUNT). */
size_t gauge_theme_count(void);

/* The design for an id, or NULL if the id is not in the set. */
const gauge_theme_t *gauge_theme_by_id(int id);

/* 1 if the id names a design in the set, else 0. */
int gauge_theme_id_valid(int id);

/* ------------------------------------------------------------------ */
/* UI state - where the active theme lives                             */
/* ------------------------------------------------------------------ */

typedef struct {
    uint8_t active_theme_id;    /* a THEME_* value                   */
} gauge_ui_state_t;

/* Power-on state: the GhostTech Designz face. It is Daniel's
 * product, so his design is the home face; the rest are a flip
 * away. */
void gauge_ui_state_init(gauge_ui_state_t *ui);

/*
 * Switch the active design. Returns 0 on success, -1 if the id
 * is not in the set (state left unchanged). This is the one
 * function both switch paths - dash and phone - end up calling,
 * the phone path arriving via BUS_CTL_SET_GAUGE_THEME.
 */
int gauge_ui_state_set(gauge_ui_state_t *ui, int theme_id);

#ifdef __cplusplus
}
#endif

#endif /* GAUGE_THEMES_H */
