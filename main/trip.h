#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "isoms.h"

/* Two Isoms flights that carry no message: a focus session that flies from
 * home to a destination for as long as she studies, and a countdown that
 * flies home and lands at the moment it counts to. They are shown like a
 * message flight (list, radar, detail view) under these two numbers, which
 * no message reaches. Saved in a small file, so they survive a restart.
 * LVGL task only, except trip_init(). */

#define TRIP_FOCUS 99990u
#define TRIP_CD    99991u
#define TRIP_REASON_MAX 64
#define TRIP_FOCUS_LINGER_S (10 * 60)   /* a landed focus flight stays this long */

void     trip_init(void);
bool     trip_is(uint32_t no);
uint32_t trip_generation(void);
/* false when there is no such flight now */
bool     trip_get(uint32_t no, isoms_flight_t *f);
unsigned trip_number(uint32_t no);
/* Both ends; names may be NULL. false while home is unknown. */
bool     trip_ends(uint32_t no, double *olat, double *olon, double *dlat, double *dlon,
                   const char **o_iata, const char **o_city,
                   const char **d_iata, const char **d_city);

void trip_focus_start(int minutes);
void trip_focus_stop(void);

/* at: UTC epoch in the future. false when it is not. */
bool        trip_cd_set(int64_t at, const char *reason);
void        trip_cd_stop(void);
int64_t     trip_cd_at(void);          /* 0: none */
const char *trip_cd_reason(void);
