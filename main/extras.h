#pragma once

#include <stdbool.h>

/* Optional extra radar objects: weather radiosondes, polled from a free
 * keyless API, rate-limited inside extras_poll. */

#define MAX_SONDES 6

typedef struct {
    char   serial[20];
    char   type[16];
    double lat, lon;
    float  alt_m;
    float  vel_v;      /* m/s, positive = ascending */
    float  dist_km;
} sonde_t;

/* Call from the poll loop; fetches whatever is enabled and due. */
void extras_poll(double home_lat, double home_lon);

int  extras_get_sondes(sonde_t *out, int max);
