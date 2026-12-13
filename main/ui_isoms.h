#pragma once

#include <stdbool.h>
#include "lvgl.h"

/* Screens of the Isoms airline (family messages): the gold rows on top of
 * the plane list, the flight screen, the opened message, the logbook and
 * the banner. LVGL task, or with the LVGL lock held. */

#define ISOMS_ROWS 5           /* waiting flights shown on top of the list */

void ui_isoms_init(void);
/* A bot is set up or there is something to read: show the header button */
bool ui_isoms_in_use(void);
void ui_isoms_button(lv_obj_t *header, lv_coord_t x);

int  ui_isoms_row_count(void);
void ui_isoms_row_fill(int i, lv_obj_t *row);
void ui_isoms_row_reset(lv_obj_t *row);   /* back to the look of a plane row */
void ui_isoms_row_open(int i);

/* Flights over the radar. place() turns a position into panel pixels and
 * says whether it is in view. */
typedef bool (*isoms_place_t)(double lat, double lon, int *x, int *y);
void ui_isoms_draw(lv_obj_t *panel, isoms_place_t place);

void ui_isoms_open_flight(uint32_t no);
void ui_isoms_open_logbook(void);
