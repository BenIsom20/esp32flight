#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The Isoms airline: every family message is a flight that carries it to
 * the owner's home. The flights live in their own list and never enter the
 * list of real aircraft, so billed lookups, statistics, logs, MQTT and
 * alerts cannot see them.
 *
 * A message is sealed until its flight has landed: isoms_text() is the only
 * way to its words and answers NULL before that. Never log a text. */

#define ISOMS_OWNER     "Cady"
#define ISOMS_ORIGIN    "Isoms International"
#define ISOMS_MAX       100         /* flights kept in the logbook */
#define ISOMS_FLIGHT_S  (15 * 60)
#define ISOMS_URGENT_S  60

typedef enum { ISOMS_AIR, ISOMS_LANDED, ISOMS_OPENED } isoms_state_t;

typedef struct {
    uint32_t      no;               /* flight number, counts up for ever */
    int64_t       dep;              /* departure, UTC epoch */
    int32_t       dur_s;
    isoms_state_t state;
    char          sender[24];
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

/* The message as a fresh heap copy (free() it), NULL while it is sealed. */
char *isoms_text(uint32_t no);
/* She opened it. Refused before landing. Saved in the background. */
bool  isoms_open(uint32_t no);

/* ---- for telegram.c; these write flash, so not from a PSRAM stack ---- */

typedef enum { ISOMS_ADDED, ISOMS_DUPLICATE, ISOMS_FAILED } isoms_add_t;
/* Stored in flash before it returns ISOMS_ADDED. */
isoms_add_t isoms_add(const char *sender, const char *text, int64_t dep, int32_t dur_s,
                      int64_t update_id, int64_t chat_id, int64_t msg_id);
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
