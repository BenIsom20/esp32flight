#pragma once

#include <stdbool.h>
#include "lvgl.h"

/* The page for the focus timer and the countdown (trip.h), the full screen
 * that flashes when a timer lands, and the countdown on the screensaver.
 * LVGL task. */

void ui_trip_button(lv_obj_t *header, lv_coord_t x);
void ui_trip_open(void);
void ui_trip_tick(void);                 /* once a second */
/* The screensaver opened (its clock and weather labels) or closed (all NULL). */
void ui_trip_ambient(lv_obj_t *parent, lv_obj_t *clock, lv_obj_t *weather);
