#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "isoms.h"

/* Isoms flights that carry no message: a focus session that flies a loop
 * from home back home for as long as she studies, and up to TRIP_CD_MAX
 * countdowns that fly home from far away and land at the moment they count
 * to. They are shown like a message flight (list, radar, detail view) under
 * these numbers, which no message reaches. Saved in a small file, so they
 * survive a restart. LVGL task only, except trip_init(). */

#define TRIP_FOCUS  99990u
#define TRIP_CD     99991u              /* countdown slot i is TRIP_CD + i */
#define TRIP_CD_MAX 4
#define TRIP_REASON_MAX 64
#define TRIP_FOCUS_LINGER_S (10 * 60)   /* a landed focus flight stays this long */

void     trip_init(void);
bool     trip_is(uint32_t no);
bool     trip_is_cd(uint32_t no);
uint32_t trip_generation(void);
/* false when there is no such flight now */
bool     trip_get(uint32_t no, isoms_flight_t *f);
unsigned trip_number(uint32_t no);
/* Both ends; names may be NULL. false while home is unknown. */
bool     trip_ends(uint32_t no, double *olat, double *olon, double *dlat, double *dlon,
                   const char **o_iata, const char **o_city,
                   const char **d_iata, const char **d_city);
/* The focus loop at progress p (0..1): starts and ends at home and stays
 * inside the radar circle. false while home is unknown. */
bool     trip_loop_point(double p, double *lat, double *lon, float *track);

void trip_focus_start(int minutes);
void trip_focus_stop(void);

/* at: UTC epoch in the future. false when it is not, or all slots are used. */
bool        trip_cd_add(int64_t at, const char *reason);
void        trip_cd_stop(uint32_t no);
/* countdown numbers, soonest landing first */
int         trip_cd_list(uint32_t *out, int max);
int64_t     trip_cd_at(uint32_t no);          /* 0: none */
const char *trip_cd_reason(uint32_t no);
