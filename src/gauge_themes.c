/*
 * gauge_themes.c - the gauge-design set for GhostScan QNX.
 *
 * The set is data. Order in this table follows the id order in
 * gauge_themes.h; the integrity tests hold that line (every id
 * resolves, every entry is fully populated, names are unique).
 */
#include "gauge_themes.h"

#include <stddef.h>

static const gauge_theme_t gauge_themes[] = {
    { THEME_CLASSIC, "Classic",
      "Round factory-style dials - white numerals on black, "
      "a needle for everything." },
    { THEME_SPORT, "Sport",
      "Swept sport faces - big tach front and center, red "
      "accents, shift-light energy." },
    { THEME_GHOSTTECH_DESIGNZ, "GhostTech Designz",
      "GhostTech's own design - the house face of GhostScan, "
      "drawn our way." },
    { THEME_NIGHT, "Night",
      "Deep red on black, dimmed right down - easy on the "
      "eyes after dark." },
    { THEME_BLACKBERRY_QNX, "BlackBerry QNX",
      "The sponsor's own brand as a gauge face - a nod to "
      "the judges." }
};

#define GAUGE_THEME_TABLE_COUNT \
    (sizeof(gauge_themes) / sizeof(gauge_themes[0]))

size_t gauge_theme_count(void)
{
    return GAUGE_THEME_TABLE_COUNT;
}

const gauge_theme_t *gauge_theme_by_id(int id)
{
    size_t i;

    for (i = 0; i < GAUGE_THEME_TABLE_COUNT; i++) {
        if (gauge_themes[i].id == id) {
            return &gauge_themes[i];
        }
    }
    return NULL;
}

int gauge_theme_id_valid(int id)
{
    return gauge_theme_by_id(id) != NULL;
}

void gauge_ui_state_init(gauge_ui_state_t *ui)
{
    if (ui == NULL) {
        return;
    }
    ui->active_theme_id = (uint8_t)THEME_GHOSTTECH_DESIGNZ;
}

int gauge_ui_state_set(gauge_ui_state_t *ui, int theme_id)
{
    if (ui == NULL || !gauge_theme_id_valid(theme_id)) {
        return -1;
    }
    ui->active_theme_id = (uint8_t)theme_id;
    return 0;
}
