#pragma once

#include <stdbool.h>
#include "lvgl.h"

/* The page for the focus timer and the countdown (trip.h), the full screen
 * that greets the countdown when it lands, and the buzzer. LVGL task. */

void ui_trip_button(lv_obj_t *header, lv_coord_t x);
void ui_trip_open(void);
void ui_trip_tick(void);                 /* once a second */
/* Short beeps. at_night false: silent in the night hours. */
void ui_trip_buzz(int beeps, bool at_night);
