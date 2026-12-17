#pragma once

#include <stdbool.h>

/* Winds aloft, from the Open-Meteo call the header weather already makes. */

typedef struct {
    bool  wind_valid;
    int   wind_kt;          /* 250 hPa (~FL340) wind speed */
    int   wind_dir;         /* direction it blows from, degrees */
} sky_state_t;

/* Winds aloft from the weather fetch (speed km/h as Open-Meteo returns it). */
void sky_set_wind(float kmh, int dir_deg);

bool sky_get(sky_state_t *out);
