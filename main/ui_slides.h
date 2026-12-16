#pragma once

#include <stdbool.h>
#include "lvgl.h"
#include "isoms.h"

/* Family photos on the screen: the slideshow of the idle screen, the photo
 * next to an opened message, and the heart that keeps a photo. Pictures are
 * read and decoded in the tile worker into one or two reserved buffers: with
 * two, the next slideshow photo is decoded while one shows and they
 * crossfade; with one, the slideshow fades through black.
 * LVGL task, or with the LVGL lock held. */

typedef enum {
    IDLE_MAP,        /* no photos */
    IDLE_SPLIT,      /* photos on the left half, map on the right */
} idle_mode_t;

/* Start the slideshow on top of the map in the idle screen; it ends when the
 * parent is deleted. Whatever is created in the parent afterwards (clock,
 * weather) stays visible on the photos. changed() is called when the photos
 * appear or go; without any photo the map stays. */
void ui_slides_start(lv_obj_t *parent, idle_mode_t mode, void (*changed)(void));
int  ui_slides_map_shift(void);   /* pixels the map has to move to the right */

/* The photo of a flight, fitted into the box */
void ui_slides_photo(lv_obj_t *parent, uint32_t no, int x, int y, int w, int h);

/* Picture buffers held, 0 to 2. Any task (for /metrics). */
int ui_slides_buffers(void);

/* Button that makes the photo a favourite */
lv_obj_t *ui_slides_heart(lv_obj_t *parent, const isoms_flight_t *f);
