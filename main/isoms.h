#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* The Isoms airline: every family message is a flight that carries it to
 * the owner's home. The flights live in their own list and never enter the
 * list of real aircraft, so billed lookups, statistics, logs and
 * alerts cannot see them.
 *
 * A message is sealed until its flight has landed: isoms_text() is the only
 * way to its words and answers NULL before that. Never log a text.
 *
 * A flight can carry a photo, kept as a JPEG file of its own. When the room
 * for photos runs out the oldest opened one that is not a favorite goes,
 * and its message with it; an unopened one loses only its photo. */

#define ISOMS_OWNER     "Cady"
#define ISOMS_ORIGIN    "Isoms International"
#define ISOMS_MAX       100         /* flights kept in the logbook */
#define ISOMS_FLIGHT_S  (15 * 60)   /* unless the sender has a time of their own */

#define ISOMS_PHOTOS     40                  /* kept at once */
#define ISOMS_PHOTO_ROOM (4 * 1024 * 1024)   /* for all of them together */
#define ISOMS_PHOTO_MAX  (400 * 1024)        /* one */
/* Favorites may take five eighths of the photos and of the room, so that
 * new ones always find a place. */
#define ISOMS_FAVS       (ISOMS_PHOTOS * 5 / 8)

typedef enum { ISOMS_AIR, ISOMS_LANDED, ISOMS_OPENED } isoms_state_t;

typedef struct {
    uint32_t      no;               /* counts up for ever; shown as isoms_flight_number() */
    int64_t       dep;              /* departure, UTC epoch */
    int32_t       dur_s;
    isoms_state_t state;
    char          sender[24];
    bool          photo;            /* carries one that is still there */
    bool          fav;
} isoms_flight_t;

/* Read the stored flights. Call once, after the file system is up. */
void isoms_init(void);

/* Where the flights go. The name may be NULL when it is not known yet. */
void isoms_set_home(double lat, double lon, const char *city);
const char *isoms_home_name(void);

/* Changes whenever a flight is added, lands or is opened. */
uint32_t isoms_generation(void);

/* Land what is due. Cheap; any task. */
void isoms_tick(void);

/* Newest first. waiting: only flights not opened yet. Returns the count. */
int  isoms_list(isoms_flight_t *out, int max, bool waiting);
bool isoms_get(uint32_t no, isoms_flight_t *out);

/* Seconds until landing, 0 when down, -1 while the clock is not set. */
int   isoms_seconds_left(const isoms_flight_t *f);
float isoms_progress(const isoms_flight_t *f);
/* End points of the route; false while home is unknown. */
bool  isoms_route(double *olat, double *olon, double *dlat, double *dlon);
/* Position and heading right now; false while home is unknown. */
bool  isoms_position(const isoms_flight_t *f, double *lat, double *lon, float *track);

/* The number she sees: scrambled, so it looks like a real flight number */
unsigned isoms_flight_number(uint32_t no);

/* The message as a fresh heap copy (free() it), NULL while it is sealed. */
char *isoms_text(uint32_t no);
/* She opened it. Refused before landing. Saved in the background. */
bool  isoms_open(uint32_t no);
/* Gone for good, with its photo. Writes flash: not from a PSRAM stack. */
bool  isoms_delete(uint32_t no);

/* The photos of opened flights, newest first: the next one before flight
 * "before", 0 to begin. False at the end. */
bool  isoms_photo_next(uint32_t before, isoms_flight_t *out);
/* The JPEG file, to be read a little at a time; NULL while it is sealed.
 * Reads flash: from a worker, not from the LVGL task. Close it soon with
 * isoms_photo_close(): no photo can be added or removed while it is open. */
FILE *isoms_photo_open(uint32_t no);
void  isoms_photo_close(FILE *f);
/* Keep it when room is made. False when there are too many favorites. */
bool  isoms_photo_fav(uint32_t no, bool on);
/* Flash the photos may still take: other caches have to leave it free. */
size_t isoms_photo_room(void);

/* ---- for telegram.c; these write flash, so not from a PSRAM stack ---- */

typedef enum { ISOMS_ADDED, ISOMS_DUPLICATE, ISOMS_FAILED } isoms_add_t;
/* Where telegram.c downloads a photo, straight to flash: the whole JPEG is
 * never in RAM. isoms_add() moves it to its flight. */
#define ISOMS_PHOTO_NEW "/assets/phnew.tmp"
/* Stored in flash before it returns ISOMS_ADDED. jpg_len 0: no photo, else
 * ISOMS_PHOTO_NEW holds the JPEG. */
isoms_add_t isoms_add(const char *sender, const char *text, int64_t dep, int32_t dur_s,
                      int64_t update_id, int64_t chat_id, int64_t msg_id, size_t jpg_len);
void isoms_save(void);             /* write what changed since the last save */

typedef struct {
    isoms_flight_t f;
    bool           opened;         /* false: "has departed" */
    int64_t        chat_id, msg_id;
} isoms_reply_t;
bool isoms_next_reply(isoms_reply_t *out);
void isoms_reply_done(uint32_t no, bool opened);

/* Keep what the fonts can draw: emoji go, curly quotes and dashes become
 * plain ones, spaces at the ends are trimmed. Returns the length. */
int isoms_clean_text(const char *in, char *out, int size);
