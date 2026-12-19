#pragma once

#include <stdbool.h>
#include "lvgl.h"
#include "flight_model.h"
#include "isoms.h"
#include "trip.h"

/* Screens of the Isoms airline (family messages): the gold rows on top of
 * the plane list, the opened message, the logbook and the banner. A flight
 * itself is shown on the same screens as a real aircraft, with made-up
 * figures from ui_isoms_data(). LVGL task, or with the LVGL lock held. */

#define ISOMS_ROWS 5           /* waiting flights shown on top of the list */
#define ISOMS_PLANES (1 + TRIP_CD_MAX + ISOMS_ROWS)   /* gold planes on a map */
#define ISOMS_LOGO_CODE "~IS"  /* logos_get() code; no real airline has it */

void ui_isoms_init(void);
/* "lands in 9 min"; "Dec 24, 9:00 AM" in home time */
void ui_isoms_eta_text(const isoms_flight_t *f, char *out, size_t n);
void ui_isoms_when(int64_t t, char *out, size_t n);
/* A bot is set up or there is something to read: show the header button */
bool ui_isoms_in_use(void);
void ui_isoms_button(lv_obj_t *header, lv_coord_t x);

int  ui_isoms_row_count(void);
void ui_isoms_row_fill(int i, lv_obj_t *row);
void ui_isoms_row_reset(lv_obj_t *row);   /* back to the look of a plane row */
uint32_t ui_isoms_row_no(int i);          /* 0 when there is no such row */
/* The countdowns share one row: the next one after "no", which the row
 * shows from then on */
uint32_t ui_isoms_cd_next(uint32_t no);

/* The flight as an aircraft and its route. false when it does not exist. */
bool ui_isoms_data(uint32_t no, aircraft_t *ac, route_info_t *rt, char *airline, size_t n);
const char *ui_isoms_eta(void);           /* of the last ui_isoms_data() */
/* Share of the route flown: from the clock for an Isoms flight, else from
 * the position */
double ui_isoms_route_progress(const route_info_t *rt, double lat, double lon);
const lv_img_dsc_t *ui_isoms_logo(void);  /* the badge at airline logo size */

/* Flights over a map. place() turns a position into panel pixels and says
 * whether it is in view. img holds the sprites, made on first use. */
typedef bool (*isoms_place_t)(double lat, double lon, int *x, int *y);
void ui_isoms_draw(lv_obj_t *panel, isoms_place_t place, lv_obj_t *img[ISOMS_PLANES]);
/* The flight drawn within r pixels of (x, y), 0 when none */
uint32_t ui_isoms_pick(isoms_place_t place, int x, int y, int r);

/* Opened flights show their message, others are selected on the detail view */
void ui_isoms_open_flight(uint32_t no);
/* The message of a flight that has landed; does nothing while it is sealed */
void ui_isoms_show_message(uint32_t no);
void ui_isoms_open_logbook(void);
void ui_isoms_close(void);                /* the open message or logbook, if any */
void ui_isoms_banner_close(void);
/* The gold banner; seconds 0 keeps it until it is tapped. A tap opens the flight. */
void ui_isoms_banner(uint32_t no, const char *text, int seconds);   /* it would cover the selected flight */
