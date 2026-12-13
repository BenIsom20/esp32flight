#pragma once

#include "esp_err.h"
#include "lvgl.h"

/* Mount the "assets" SPIFFS partition (airline logo PNGs). */
esp_err_t logos_init(void);

/* Our own emblems in assets/logos, see tools/make_logos.sh */
#define LOGO_US_MIL  "_US"   /* US flag: US military */
#define LOGO_PRIVATE "_PV"   /* business jet: private, and operators without a logo */

/* The logos_get() code of an aircraft, never NULL. route_icao is the airline
 * of its route, or NULL. LVGL task; the result holds until the next call. */
const char *logos_code(const char *hex, const char *callsign, const char *route_icao);

/* Return an LVGL image descriptor for /assets/logos/<ICAO>.png, or NULL if
 * missing. Descriptors are cached; pointers stay valid until evicted from a
 * small LRU, so set on an lv_img promptly after lookup. */
const lv_img_dsc_t *logos_get(const char *airline_icao);

/* Bumped whenever a logo lands in the RAM cache: the UI polls it cheaply
 * and repaints the list as soon as fresh logos arrive. */
uint32_t logos_generation(void);
