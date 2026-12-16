#include "trip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "geo_math.h"
#include "tilemap.h"

#define STORE_PATH  "/assets/trip.bin"
#define STORE_MAGIC 0x31505254u   /* "TRP1" */

typedef struct {
    char  iata[4];
    char  city[14];
    float lat, lon;
} place_t;

/* Where a focus flight goes, picked by how far the session flies; the far
 * ones are where a countdown comes from. */
static const place_t k_places[] = {
    { "GJT", "Grand Junction", 39.12f, -108.53f }, { "SGU", "St. George", 37.04f, -113.51f },
    { "IDA", "Idaho Falls", 43.51f, -112.07f },    { "JAC", "Jackson Hole", 43.61f, -110.74f },
    { "LAS", "Las Vegas", 36.08f, -115.15f },      { "BOI", "Boise", 43.56f, -116.22f },
    { "DEN", "Denver", 39.86f, -104.67f },         { "BZN", "Bozeman", 45.78f, -111.15f },
    { "ABQ", "Albuquerque", 35.04f, -106.61f },    { "RNO", "Reno", 39.50f, -119.77f },
    { "PHX", "Phoenix", 33.43f, -112.01f },        { "LAX", "Los Angeles", 33.94f, -118.41f },
    { "SFO", "San Francisco", 37.62f, -122.38f },  { "SAN", "San Diego", 32.73f, -117.19f },
    { "PDX", "Portland", 45.59f, -122.60f },       { "SEA", "Seattle", 47.45f, -122.31f },
    { "DFW", "Dallas", 32.90f, -97.04f },          { "MSP", "Minneapolis", 44.88f, -93.22f },
    { "ORD", "Chicago", 41.98f, -87.90f },         { "ATL", "Atlanta", 33.64f, -84.43f },
    { "MCO", "Orlando", 28.43f, -81.31f },         { "JFK", "New York", 40.64f, -73.78f },
    { "HNL", "Honolulu", 21.32f, -157.92f },       { "LHR", "London", 51.47f, -0.45f },
    { "CDG", "Paris", 49.01f, 2.55f },             { "FCO", "Rome", 41.80f, 12.25f },
    { "NRT", "Tokyo", 35.77f, 140.39f },           { "SYD", "Sydney", -33.94f, 151.18f },
};
#define N_PLACES ((int)(sizeof(k_places) / sizeof(k_places[0])))

typedef struct {
    uint32_t magic;
    uint8_t  f_to, c_from;
    int32_t  f_dur;
    int64_t  f_dep, c_dep, c_at;
    char     reason[TRIP_REASON_MAX];
} store_t;

static store_t  s;
static uint32_t s_gen = 1;

static int64_t now_s(void)
{
    time_t t = time(NULL);
    return t > 1600000000 ? (int64_t)t : 0;
}

static void save_job(void)
{
    store_t copy = s;
    FILE *f = fopen(STORE_PATH, "wb");
    if (f != NULL) {
        fwrite(&copy, sizeof(copy), 1, f);
        fclose(f);
    }
}

static void changed(void)
{
    s_gen++;
    tilemap_worker_submit(save_job);
}

void trip_init(void)
{
    FILE *f = fopen(STORE_PATH, "rb");
    if (f != NULL) {
        if (fread(&s, sizeof(s), 1, f) != 1 || s.magic != STORE_MAGIC ||
            s.f_to >= N_PLACES || s.c_from >= N_PLACES) {
            memset(&s, 0, sizeof(s));
        }
        s.reason[TRIP_REASON_MAX - 1] = '\0';
        fclose(f);
    }
    s.magic = STORE_MAGIC;
    srand((unsigned)time(NULL));
}

bool trip_is(uint32_t no)
{
    return no == TRIP_FOCUS || no == TRIP_CD;
}

uint32_t trip_generation(void)
{
    return s_gen;
}

static bool home(double *lat, double *lon)
{
    double a, b;
    return isoms_route(&a, &b, lat, lon);
}

bool trip_get(uint32_t no, isoms_flight_t *f)
{
    bool focus = no == TRIP_FOCUS;
    int64_t dep = focus ? s.f_dep : s.c_dep;
    if (!trip_is(no) || dep == 0) {
        return false;
    }
    int64_t dur = focus ? s.f_dur : s.c_at - s.c_dep;
    int64_t now = now_s();
    bool down = now != 0 && now >= dep + dur;
    if (focus && down && now >= dep + dur + TRIP_FOCUS_LINGER_S) {
        return false;
    }
    memset(f, 0, sizeof(*f));
    f->no = no;
    f->dep = dep;
    f->dur_s = dur > INT32_MAX ? INT32_MAX : (int32_t)dur;
    f->state = down ? ISOMS_LANDED : ISOMS_AIR;
    strlcpy(f->sender, focus ? "Focus" : s.reason, sizeof(f->sender));
    return true;
}

unsigned trip_number(uint32_t no)
{
    int64_t dep = no == TRIP_FOCUS ? s.f_dep : s.c_dep;
    return 100u + (unsigned)((uint64_t)dep * 7919u % 9900u);
}

bool trip_ends(uint32_t no, double *olat, double *olon, double *dlat, double *dlon,
               const char **o_iata, const char **o_city, const char **d_iata, const char **d_city)
{
    double hla, hlo;
    if (!trip_is(no) || !home(&hla, &hlo)) {
        return false;
    }
    bool focus = no == TRIP_FOCUS;
    const place_t *p = &k_places[focus ? s.f_to : s.c_from];
    const char *hi = "PVU", *hc = isoms_home_name();
    *olat = focus ? hla : p->lat;
    *olon = focus ? hlo : p->lon;
    *dlat = focus ? p->lat : hla;
    *dlon = focus ? p->lon : hlo;
    if (o_iata) *o_iata = focus ? hi : p->iata;
    if (o_city) *o_city = focus ? hc : p->city;
    if (d_iata) *d_iata = focus ? p->iata : hi;
    if (d_city) *d_city = focus ? p->city : hc;
    return true;
}

/* A place about as far as the flight goes at 450 kt, one of the close
 * matches at random. Far ones only for the countdown. */
static uint8_t pick(double want_nm, bool far)
{
    double hla = 40.3, hlo = -111.7, d[N_PLACES];
    home(&hla, &hlo);
    int best = 0, hits[N_PLACES], n = 0;
    for (int i = 0; i < N_PLACES; i++) {
        d[i] = geo_haversine_km(hla, hlo, k_places[i].lat, k_places[i].lon) / 1.852;
        bool ok = far ? d[i] > 1500.0 : d[i] > want_nm * 0.7 && d[i] < want_nm * 1.4;
        if (ok) {
            hits[n++] = i;
        }
        double off = d[i] - want_nm, boff = d[best] - want_nm;
        if (off * off < boff * boff) {
            best = i;
        }
    }
    return (uint8_t)(n > 0 ? hits[rand() % n] : best);
}

void trip_focus_start(int minutes)
{
    int64_t now = now_s();
    if (now == 0 || minutes <= 0) {
        return;
    }
    s.f_dep = now;
    s.f_dur = minutes * 60;
    s.f_to = pick(minutes * 7.5, false);
    changed();
}

void trip_focus_stop(void)
{
    s.f_dep = 0;
    changed();
}

bool trip_cd_set(int64_t at, const char *reason)
{
    int64_t now = now_s();
    if (now == 0 || at <= now + 60) {
        return false;
    }
    s.c_dep = now;
    s.c_at = at;
    s.c_from = pick(0, true);
    strlcpy(s.reason, reason, sizeof(s.reason));
    changed();
    return true;
}

void trip_cd_stop(void)
{
    s.c_dep = 0;
    changed();
}

int64_t trip_cd_at(void)
{
    return s.c_dep != 0 ? s.c_at : 0;
}

const char *trip_cd_reason(void)
{
    return s.reason;
}
