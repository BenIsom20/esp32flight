#include "sky.h"

#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t s_mux;
static sky_state_t s_st;

static void lock(void)
{
    if (s_mux == NULL) {
        s_mux = xSemaphoreCreateMutex();
    }
    xSemaphoreTake(s_mux, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_mux);
}

void sky_set_wind(float kmh, int dir_deg)
{
    lock();
    s_st.wind_valid = true;
    s_st.wind_kt = (int)lroundf(kmh / 1.852f);
    s_st.wind_dir = dir_deg;
    unlock();
}

bool sky_get(sky_state_t *out)
{
    lock();
    *out = s_st;
    unlock();
    return out->wind_valid;
}
