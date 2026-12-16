#pragma once

#include "flight_model.h"

#include "lvgl.h"

/* Full-screen route map overlay: world map with the great-circle path,
 * origin/destination markers and current aircraft position. Works without a
 * route too (position only). Call from LVGL context. */
void ui_map_open(const aircraft_t *ac, const route_info_t *rt);

/* Lazily-loaded world map image (equirectangular, 490x245), NULL if missing.
 * The full-screen map stretches it while its tiles load. */
const lv_img_dsc_t *ui_map_get_image_small(void);
