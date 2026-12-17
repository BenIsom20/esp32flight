#include "trip.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "settings.h"
#include "tilemap.h"

#define STORE_PATH  "/assets/trip.bin"
#define STORE_MAGIC 0x32505254u   /* "TRP2" */
#define OLD_MAGIC   0x31505254u   /* "TRP1": one countdown */

typedef struct {
    char  iata[4];
    char  city[14];
    float lat, lon;
} place_t;

/* Where a countdown comes from: always one far enough to take a while. */
static const place_t k_places[] = {
    { "DFW", "Dallas", 32.90f, -97.04f },          { "MSP", "Minneapolis", 44.88f, -93.22f },
    { "ORD", "Chicago", 41.98f, -87.90f },         { "ATL", "Atlanta", 33.64f, -84.43f },
    { "MCO", "Orlando", 28.43f, -81.31f },         { "JFK", "New York", 40.64f, -73.78f },
    { "HNL", "Honolulu", 21.32f, -157.92f },       { "LHR", "London", 51.47f, -0.45f },
    { "CDG", "Paris", 49.01f, 2.55f },             { "FCO", "Rome", 41.80f, 12.25f },
    { "NRT", "Tokyo", 35.77f, 140.39f },           { "SYD", "Sydney", -33.94f, 151.18f },
};
#define N_PLACES ((int)(sizeof(k_places) / sizeof(k_places[0])))

typedef struct {
    int64_t dep, at;              /* dep 0: free slot */
    uint8_t from;
    char    reason[TRIP_REASON_MAX];
} cd_t;

typedef struct {
    uint32_t magic;
    int32_t  f_dur;
    int64_t  f_dep;
    cd_t     cd[TRIP_CD_MAX];
} store_t;

typedef struct {                  /* the file before several countdowns */
    uint32_t magic;
    uint8_t  f_to, c_from;
    int32_t  f_dur;
    int64_t  f_dep, c_dep, c_at;
    char     reason[TRIP_REASON_MAX];
} old_store_t;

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
    union {
        store_t     now;
        old_store_t old;
    } u;
    memset(&u, 0, sizeof(u));
    FILE *f = fopen(STORE_PATH, "rb");
    size_t got = f != NULL ? fread(&u, 1, sizeof(u), f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    if (got == sizeof(u.now) && u.now.magic == STORE_MAGIC) {
        s = u.now;
    } else if (got == sizeof(u.old) && u.old.magic == OLD_MAGIC) {
        s.f_dur = u.old.f_dur;
        s.f_dep = u.old.f_dep;
        s.cd[0].dep = u.old.c_dep;
        s.cd[0].at = u.old.c_at;
        memcpy(s.cd[0].reason, u.old.reason, TRIP_REASON_MAX);
    }
    for (int i = 0; i < TRIP_CD_MAX; i++) {
        s.cd[i].reason[TRIP_REASON_MAX - 1] = '\0';
        if (s.cd[i].from >= N_PLACES) {
            s.cd[i].from = 0;
        }
    }
    s.magic = STORE_MAGIC;
    srand((unsigned)time(NULL));
}

bool trip_is_cd(uint32_t no)
{
    return no >= TRIP_CD && no < TRIP_CD + TRIP_CD_MAX;
}

bool trip_is(uint32_t no)
{
    return no == TRIP_FOCUS || trip_is_cd(no);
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

static const cd_t *cd_of(uint32_t no)
{
    return trip_is_cd(no) && s.cd[no - TRIP_CD].dep != 0 ? &s.cd[no - TRIP_CD] : NULL;
}

bool trip_get(uint32_t no, isoms_flight_t *f)
{
    bool focus = no == TRIP_FOCUS;
    const cd_t *c = cd_of(no);
    if (!focus && c == NULL) {
        return false;
    }
    int64_t dep = focus ? s.f_dep : c->dep;
    if (dep == 0) {
        return false;
    }
    int64_t dur = focus ? s.f_dur : c->at - c->dep;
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
    strlcpy(f->sender, focus ? "Focus" : c->reason, sizeof(f->sender));
    return true;
}

unsigned trip_number(uint32_t no)
{
    const cd_t *c = cd_of(no);
    int64_t dep = no == TRIP_FOCUS ? s.f_dep : c != NULL ? c->dep + (no - TRIP_CD) : 0;
    return 100u + (unsigned)((uint64_t)dep * 7919u % 9900u);
}

bool trip_ends(uint32_t no, double *olat, double *olon, double *dlat, double *dlon,
               const char **o_iata, const char **o_city, const char **d_iata, const char **d_city)
{
    double hla, hlo;
    if (!trip_is(no) || !home(&hla, &hlo)) {
        return false;
    }
    const cd_t *c = cd_of(no);
    const place_t *p = c != NULL ? &k_places[c->from] : NULL;
    const char *hi = "PVU", *hc = isoms_home_name();
    *olat = p != NULL ? p->lat : hla;
    *olon = p != NULL ? p->lon : hlo;
    *dlat = hla;
    *dlon = hlo;
    if (o_iata) *o_iata = p != NULL ? p->iata : hi;
    if (o_city) *o_city = p != NULL ? p->city : hc;
    if (d_iata) *d_iata = hi;
    if (d_city) *d_city = hc;
    return true;
}

bool trip_loop_point(double p, double *lat, double *lon, float *track)
{
    double hla, hlo;
    if (!home(&hla, &hlo)) {
        return false;
    }
    /* a circle through home, north of it: 0.7 of the radius across */
    double r = settings_get()->radius_nm * 1.852 * 0.35;
    double phi = M_PI + 2.0 * M_PI * (p < 0 ? 0 : p > 1 ? 1 : p);   /* clockwise from home */
    double x = r * sin(phi), y = r + r * cos(phi);
    double c = cos(hla * M_PI / 180.0);
    *lat = hla + y / 111.32;
    *lon = hlo + x / (111.32 * (c < 0.05 ? 0.05 : c));
    *track = (float)fmod(phi * 180.0 / M_PI + 90.0, 360.0);
    return true;
}

void trip_focus_start(int minutes)
{
    int64_t now = now_s();
    if (now == 0 || minutes <= 0) {
        return;
    }
    s.f_dep = now;
    s.f_dur = minutes * 60;
    changed();
}

void trip_focus_stop(void)
{
    s.f_dep = 0;
    changed();
}

bool trip_cd_add(int64_t at, const char *reason)
{
    int64_t now = now_s();
    if (now == 0 || at <= now + 60) {
        return false;
    }
    for (int i = 0; i < TRIP_CD_MAX; i++) {
        if (s.cd[i].dep == 0) {
            s.cd[i].dep = now;
            s.cd[i].at = at;
            s.cd[i].from = (uint8_t)(rand() % N_PLACES);
            strlcpy(s.cd[i].reason, reason, sizeof(s.cd[i].reason));
            changed();
            return true;
        }
    }
    return false;
}

void trip_cd_stop(uint32_t no)
{
    if (cd_of(no) != NULL) {
        s.cd[no - TRIP_CD].dep = 0;
        changed();
    }
}

int trip_cd_list(uint32_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < TRIP_CD_MAX && n < max; i++) {
        if (s.cd[i].dep == 0) {
            continue;
        }
        int k = n++;
        while (k > 0 && s.cd[out[k - 1] - TRIP_CD].at > s.cd[i].at) {
            out[k] = out[k - 1];
            k--;
        }
        out[k] = TRIP_CD + (uint32_t)i;
    }
    return n;
}

int64_t trip_cd_at(uint32_t no)
{
    const cd_t *c = cd_of(no);
    return c != NULL ? c->at : 0;
}

const char *trip_cd_reason(uint32_t no)
{
    const cd_t *c = cd_of(no);
    return c != NULL ? c->reason : "";
}
