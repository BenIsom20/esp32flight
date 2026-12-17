#include "extras.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "geo_math.h"
#include "http_util.h"
#include "settings.h"

static const char *TAG = "extras";

#define SONDE_PERIOD_US (240LL * 1000 * 1000)
#define SONDE_RANGE_M   250000

static SemaphoreHandle_t s_mux;
static sonde_t s_sondes[MAX_SONDES];
static int s_sonde_count;
static int64_t s_sonde_last = -SONDE_PERIOD_US;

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

static void fetch_sondes(double home_lat, double home_lon)
{
    char url[160];
    snprintf(url, sizeof(url),
             "https://api.v2.sondehub.org/sondes?lat=%.4f&lon=%.4f&distance=%d&last=7200",
             home_lat, home_lon, SONDE_RANGE_M);
    char *buf = malloc(24 * 1024);
    if (buf == NULL) {
        return;
    }
    sonde_t found[MAX_SONDES];
    int n = 0;
    if (http_get_to_buffer_t(url, buf, 24 * 1024, NULL, 5000) == ESP_OK) {
        cJSON *root = cJSON_Parse(buf);
        for (cJSON *e = root != NULL ? root->child : NULL;
             e != NULL && n < MAX_SONDES; e = e->next) {
            const cJSON *la = cJSON_GetObjectItem(e, "lat");
            const cJSON *lo = cJSON_GetObjectItem(e, "lon");
            const cJSON *al = cJSON_GetObjectItem(e, "alt");
            if (!cJSON_IsNumber(la) || !cJSON_IsNumber(lo) || !cJSON_IsNumber(al)) {
                continue;
            }
            sonde_t *s = &found[n];
            memset(s, 0, sizeof(*s));
            strlcpy(s->serial, e->string != NULL ? e->string : "?", sizeof(s->serial));
            const cJSON *ty = cJSON_GetObjectItem(e, "subtype");
            if (!cJSON_IsString(ty)) {
                ty = cJSON_GetObjectItem(e, "type");
            }
            if (cJSON_IsString(ty)) {
                strlcpy(s->type, ty->valuestring, sizeof(s->type));
            }
            s->lat = la->valuedouble;
            s->lon = lo->valuedouble;
            s->alt_m = (float)al->valuedouble;
            const cJSON *vv = cJSON_GetObjectItem(e, "vel_v");
            s->vel_v = cJSON_IsNumber(vv) ? (float)vv->valuedouble : 0;
            s->dist_km = (float)geo_haversine_km(home_lat, home_lon, s->lat, s->lon);
            n++;
        }
        if (root != NULL) {
            cJSON_Delete(root);
        }
    }
    free(buf);
    lock();
    memcpy(s_sondes, found, sizeof(found));
    s_sonde_count = n;
    unlock();
    if (n > 0) {
        ESP_LOGI(TAG, "%d radiosonde(s) in range, nearest %.0f km", n, found[0].dist_km);
    }
}

void extras_poll(double home_lat, double home_lon)
{
    const settings_t *cfg = settings_get();
    int64_t now = esp_timer_get_time();

    if (cfg->sonde_enabled) {
        if (now - s_sonde_last >= SONDE_PERIOD_US) {
            s_sonde_last = now;
            fetch_sondes(home_lat, home_lon);
        }
    } else if (s_sonde_count > 0) {
        lock();
        s_sonde_count = 0;
        unlock();
    }
}

int extras_get_sondes(sonde_t *out, int max)
{
    lock();
    int n = s_sonde_count < max ? s_sonde_count : max;
    memcpy(out, s_sondes, n * sizeof(sonde_t));
    unlock();
    return n;
}
