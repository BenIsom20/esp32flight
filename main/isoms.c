#include "isoms.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "geo_math.h"
#include "settings.h"
#include "tilemap.h"
#include "trip.h"

static const char *TAG = "isoms";

/* One append-only file: a record per flight, then a small record whenever
 * its state changes. A power cut can only damage the last record, which the
 * checksum finds. Once it is mostly old news the file is written afresh. */
#define STORE_PATH  "/assets/isoms.log"
#define STORE_TMP   "/assets/isoms.tmp"
#define STORE_SLACK (32 * 1024)
#define REC_MAGIC   0x314D5349u   /* "ISM1" */
#define REC_FLIGHT  1u
#define REC_STATE   2u
#define SUM_SEED    2166136261u
#define TEXT_MAX    (16 * 1024)   /* 4096 characters never need this much */

#define F_LANDED    1u
#define F_OPENED    2u
#define F_DEP_SENT  4u            /* "has departed" went out */
#define F_OPEN_SENT 8u            /* "opened your message" went out */
#define F_FAV       16u           /* keep the photo */
#define F_NO_PHOTO  32u           /* the photo made room for a newer one */

#define PHOTO_PATH  "/assets/ph%u.jpg"

typedef struct {
    uint32_t magic, type, len, sum;
} rec_head_t;

typedef struct {                  /* on flash; the text with its NUL follows */
    int64_t  dep, update_id, chat_id, msg_id;
    uint32_t no, flags;
    int32_t  dur_s;
    char     sender[24];
    uint32_t photo;               /* size of its JPEG, 0 = none */
} rec_flight_t;

typedef struct {
    uint32_t no, flags;
} rec_state_t;

typedef struct {
    rec_flight_t r;
    uint32_t     saved_flags;
    char        *text;
} entry_t;

static entry_t *s_e;              /* oldest first, PSRAM */
static int      s_n;
static uint32_t s_last_no;
static volatile uint32_t s_gen;
static double   s_home_lat, s_home_lon;
static bool     s_home_ok;
static char     s_city[32];

/* s_mux guards the list and is only held for moments, the UI takes it.
 * s_file guards the file and every change of s_n or a text pointer; it may
 * be held through slow flash writes. Order: s_file, then s_mux. */
static SemaphoreHandle_t s_mux, s_file;
static size_t s_file_size;
static bool   s_rewrite;          /* the file has to be written afresh */
static bool   s_loading;
static size_t s_photo_quota;

static void lock(void)   { xSemaphoreTake(s_mux, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mux); }

static int64_t clock_now(void)
{
    time_t t = time(NULL);
    return t > 1600000000 ? (int64_t)t : 0;
}

/* ---------- storage ---------- */

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n-- > 0) {
        h = (h ^ *b++) * 16777619u;
    }
    return h;
}

static bool put_rec(FILE *f, uint32_t type, const void *a, size_t na, const void *b, size_t nb)
{
    rec_head_t h = { REC_MAGIC, type, (uint32_t)(na + nb), SUM_SEED };
    h.sum = fnv(fnv(h.sum, a, na), b, nb);
    return fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(a, na, 1, f) == 1 &&
           (nb == 0 || fwrite(b, nb, 1, f) == 1);
}

/* s_file held */
static bool rewrite_file(void)
{
    FILE *f = fopen(STORE_TMP, "wb");
    if (f == NULL) {
        return false;
    }
    bool ok = true;
    size_t size = 0;
    for (int i = 0; i < s_n && ok; i++) {
        lock();
        rec_flight_t r = s_e[i].r;
        unlock();
        size_t tl = strlen(s_e[i].text) + 1;
        ok = put_rec(f, REC_FLIGHT, &r, sizeof(r), s_e[i].text, tl);
        size += sizeof(rec_head_t) + sizeof(r) + tl;
        s_e[i].saved_flags = r.flags;
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        unlink(STORE_TMP);
        for (int i = 0; i < s_n; i++) {
            s_e[i].saved_flags = ~0u;   /* unknown: save them again */
        }
        return false;
    }
    unlink(STORE_PATH);   /* SPIFFS does not rename over a file */
    if (rename(STORE_TMP, STORE_PATH) != 0) {
        return false;     /* load_file() picks up the temporary file */
    }
    s_file_size = size;
    s_rewrite = false;
    return true;
}

/* s_file held */
static bool append_rec(uint32_t type, const void *a, size_t na, const void *b, size_t nb)
{
    if (s_rewrite && !rewrite_file()) {
        return false;     /* a record behind a damaged one would be lost */
    }
    FILE *f = fopen(STORE_PATH, "ab");
    if (f == NULL) {
        return false;
    }
    bool ok = put_rec(f, type, a, na, b, nb);
    ok = fclose(f) == 0 && ok;
    if (ok) {
        s_file_size += sizeof(rec_head_t) + na + nb;
    } else {
        s_rewrite = true;
    }
    return ok;
}

/* ---------- photos ---------- */

static bool has_photo(const rec_flight_t *r)
{
    return r->photo > 0 && !(r->flags & F_NO_PHOTO);
}

/* s_mux held */
static int photo_count(bool favs, size_t *bytes)
{
    int n = 0;
    *bytes = 0;
    for (int i = 0; i < s_n; i++) {
        if (has_photo(&s_e[i].r) && (!favs || (s_e[i].r.flags & F_FAV))) {
            n++;
            *bytes += s_e[i].r.photo;
        }
    }
    return n;
}

static void photo_unlink(uint32_t no)
{
    char path[32];
    snprintf(path, sizeof(path), PHOTO_PATH, (unsigned)no);
    unlink(path);
}

/* Takes flight i off the list and its photo off the flash; the file is
 * written afresh before the next record. s_file held */
static void drop(int i)
{
    if (has_photo(&s_e[i].r)) {
        photo_unlink(s_e[i].r.no);
    }
    lock();
    char *text = s_e[i].text;
    memmove(&s_e[i], &s_e[i + 1], (size_t)(s_n - i - 1) * sizeof(*s_e));
    s_n--;
    s_gen++;
    unlock();
    free(text);
    s_rewrite = true;
}

/* The oldest one she has opened goes first, with its words; then the
 * photo of the oldest sealed one, whose words stay. Never a favorite.
 * s_file held */
static bool photo_make_room(size_t need)
{
    for (;;) {
        size_t bytes, total = 0, used = 0;
        lock();
        int n = photo_count(false, &bytes), hit = -1;
        for (int i = 0; i < s_n; i++) {
            const rec_flight_t *r = &s_e[i].r;
            if (has_photo(r) && !(r->flags & F_FAV)) {
                if (r->flags & F_OPENED) {
                    hit = i;
                    break;
                }
                if (hit < 0) {
                    hit = i;
                }
            }
        }
        unlock();
        /* the file system stalls for seconds once it is nearly full */
        esp_spiffs_info("assets", &total, &used);
        if (n < ISOMS_PHOTOS && bytes + need <= s_photo_quota &&
            (total == 0 || used + need <= total / 20 * 17)) {
            return true;
        }
        if (hit < 0) {
            return false;
        }
        ESP_LOGI(TAG, "photo of flight %u makes room", (unsigned)s_e[hit].r.no);
        if (s_e[hit].r.flags & F_OPENED) {
            drop(hit);
            continue;
        }
        photo_unlink(s_e[hit].r.no);
        lock();
        s_e[hit].r.flags |= F_NO_PHOTO;
        s_gen++;
        unlock();
    }
}

/* The downloaded photo becomes the flight's own file */
static bool photo_move(uint32_t no)
{
    char path[32];
    snprintf(path, sizeof(path), PHOTO_PATH, (unsigned)no);
    unlink(path);
    return rename(ISOMS_PHOTO_NEW, path) == 0;
}

/* After a power cut: files without a flight go, flights whose file is gone
 * lose their photo. Once at boot. */
static void photo_sweep(void)
{
    unlink(ISOMS_PHOTO_NEW);   /* a download cut short */
    DIR *d = opendir("/assets");
    if (d == NULL) {
        return;
    }
    static const uint32_t seen = 1u << 31;   /* only in memory, only in here */
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "ph", 2) != 0 || strstr(de->d_name, ".jpg") == NULL) {
            continue;
        }
        uint32_t no = (uint32_t)strtoul(de->d_name + 2, NULL, 10);
        bool used = false;
        for (int i = 0; i < s_n; i++) {
            if (s_e[i].r.no == no && has_photo(&s_e[i].r)) {
                s_e[i].r.flags |= seen;
                used = true;
            }
        }
        if (!used && no > 0) {
            photo_unlink(no);
        }
    }
    closedir(d);
    for (int i = 0; i < s_n; i++) {
        rec_flight_t *r = &s_e[i].r;
        if (has_photo(r) && !(r->flags & seen)) {
            r->flags |= F_NO_PHOTO;
        }
        r->flags &= ~seen;
    }
}

/* Full logbook: the oldest flight she has read makes room, one that still
 * has its photo only when there is no other. s_file held */
static bool make_room(void)
{
    if (s_n < ISOMS_MAX) {
        return true;
    }
    for (int k = 0; k < 2 * s_n; k++) {
        int i = k % s_n;
        const rec_flight_t *r = &s_e[i].r;
        if ((r->flags & F_OPENED) &&
            (!has_photo(r) || (k >= s_n && !(r->flags & F_FAV)))) {
            if (has_photo(r) && !s_loading) {
                photo_unlink(r->no);
            }
            lock();
            char *text = s_e[i].text;
            memmove(&s_e[i], &s_e[i + 1], (size_t)(s_n - i - 1) * sizeof(*s_e));
            s_n--;
            s_gen++;
            unlock();
            free(text);
            return true;
        }
    }
    return false;
}

static char *psram_copy(const char *text)
{
    size_t n = strlen(text) + 1;
    char *p = heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT);
    if (p != NULL) {
        memcpy(p, text, n);
    }
    return p;
}

/* s_file held */
static bool push_entry(const rec_flight_t *r, const char *text)
{
    if (!make_room()) {
        return false;
    }
    char *copy = psram_copy(text);
    if (copy == NULL) {
        return false;
    }
    lock();
    entry_t *e = &s_e[s_n++];
    e->r = *r;
    e->r.sender[sizeof(e->r.sender) - 1] = '\0';
    e->saved_flags = r->flags;
    e->text = copy;
    if (r->no > s_last_no) {
        s_last_no = r->no;
    }
    s_gen++;
    unlock();
    return true;
}

static void load_file(void)
{
    FILE *f = fopen(STORE_PATH, "rb");
    if (f == NULL) {
        /* the power went between the two steps of rewrite_file() */
        if (rename(STORE_TMP, STORE_PATH) != 0 || (f = fopen(STORE_PATH, "rb")) == NULL) {
            return;
        }
    }
    const size_t cap = sizeof(rec_flight_t) + TEXT_MAX;
    uint8_t *buf = heap_caps_malloc_prefer(cap, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                           MALLOC_CAP_8BIT);
    rec_head_t h;
    size_t got;
    while (buf != NULL && (got = fread(&h, 1, sizeof(h), f)) > 0) {
        if (got != sizeof(h) || h.magic != REC_MAGIC || h.len > cap ||
            fread(buf, 1, h.len, f) != h.len || fnv(SUM_SEED, buf, h.len) != h.sum) {
            ESP_LOGW(TAG, "damaged record at the end of the store, dropped");
            s_rewrite = true;
            break;
        }
        s_file_size += sizeof(h) + h.len;
        if (h.type == REC_FLIGHT && h.len > sizeof(rec_flight_t) && buf[h.len - 1] == '\0') {
            rec_flight_t r;
            memcpy(&r, buf, sizeof(r));
            push_entry(&r, (const char *)buf + sizeof(r));
        } else if (h.type == REC_STATE && h.len == sizeof(rec_state_t)) {
            rec_state_t st;
            memcpy(&st, buf, sizeof(st));
            for (int i = 0; i < s_n; i++) {
                if (s_e[i].r.no == st.no) {
                    s_e[i].r.flags = s_e[i].saved_flags = st.flags;
                }
            }
        }
    }
    free(buf);
    fclose(f);
    ESP_LOGI(TAG, "%d flights in the logbook, last number %u", s_n, (unsigned)s_last_no);
}

void isoms_init(void)
{
    if (s_e != NULL) {
        return;
    }
    s_mux = xSemaphoreCreateMutex();
    s_file = xSemaphoreCreateMutex();
    s_e = heap_caps_calloc(ISOMS_MAX, sizeof(*s_e), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_e != NULL) {
        size_t total = 0, used = 0;
        esp_spiffs_info("assets", &total, &used);
        s_photo_quota = total > 0 && total * 2 / 5 < ISOMS_PHOTO_ROOM ? total * 2 / 5
                                                                      : ISOMS_PHOTO_ROOM;
        s_loading = true;
        load_file();
        s_loading = false;
        photo_sweep();
    } else {
        ESP_LOGE(TAG, "out of memory");
    }
}

/* s_file held */
static bool save_states(size_t *live_out)
{
    size_t live = 0;
    for (int i = 0; i < s_n; i++) {
        live += sizeof(rec_head_t) + sizeof(rec_flight_t) + strlen(s_e[i].text) + 1;
        lock();
        rec_state_t st = { s_e[i].r.no, s_e[i].r.flags };
        unlock();
        if (st.flags != s_e[i].saved_flags) {
            if (!append_rec(REC_STATE, &st, sizeof(st), NULL, 0)) {
                return false;   /* the next call tries again */
            }
            s_e[i].saved_flags = st.flags;
        }
    }
    *live_out = live;
    return true;
}

void isoms_save(void)
{
    if (s_e == NULL) {
        return;
    }
    size_t live;
    xSemaphoreTake(s_file, portMAX_DELAY);
    if (save_states(&live) && s_file_size > 2 * live + STORE_SLACK) {
        rewrite_file();
    }
    xSemaphoreGive(s_file);
}

isoms_add_t isoms_add(const char *sender, const char *text, int64_t dep, int32_t dur_s,
                      int64_t update_id, int64_t chat_id, int64_t msg_id, size_t jpg_len)
{
    if (s_e == NULL || strlen(text) >= TEXT_MAX || jpg_len > ISOMS_PHOTO_MAX) {
        return ISOMS_FAILED;
    }
    isoms_add_t res = ISOMS_FAILED;
    xSemaphoreTake(s_file, portMAX_DELAY);
    /* Telegram repeats what was stored but not confirmed before a restart */
    for (int i = 0; i < s_n; i++) {
        if (s_e[i].r.update_id == update_id && s_e[i].r.chat_id == chat_id &&
            s_e[i].r.msg_id == msg_id) {
            xSemaphoreGive(s_file);
            return ISOMS_DUPLICATE;
        }
    }
    rec_flight_t r = { .dep = dep, .update_id = update_id, .chat_id = chat_id, .msg_id = msg_id,
                       .no = s_last_no + 1, .dur_s = dur_s, .photo = (uint32_t)jpg_len };
    strlcpy(r.sender, sender, sizeof(r.sender));
    /* The states go to the file before anything makes room: reading it back
     * has to come to the same choice. The photo is there before its record. */
    size_t live;
    bool ok = jpg_len == 0 || photo_make_room(jpg_len);
    ok = save_states(&live) && ok;
    ok = ok && (jpg_len == 0 || photo_move(r.no));
    if (ok && make_room() && append_rec(REC_FLIGHT, &r, sizeof(r), text, strlen(text) + 1)) {
        if (push_entry(&r, text)) {
            ESP_LOGI(TAG, "flight %u departed", (unsigned)r.no);
            res = ISOMS_ADDED;
        } else {
            s_rewrite = true;   /* not in memory: take it off the file as well */
        }
    }
    if (res != ISOMS_ADDED && jpg_len > 0) {
        photo_unlink(r.no);
    }
    xSemaphoreGive(s_file);
    return res;
}

/* ---------- flights ---------- */

/* s_mux held */
static entry_t *find(uint32_t no)
{
    for (int i = 0; i < s_n; i++) {
        if (s_e[i].r.no == no) {
            return &s_e[i];
        }
    }
    return NULL;
}

static void to_flight(const entry_t *e, isoms_flight_t *f)
{
    f->no = e->r.no;
    f->dep = e->r.dep;
    f->dur_s = e->r.dur_s;
    f->state = (e->r.flags & F_OPENED) ? ISOMS_OPENED :
               (e->r.flags & F_LANDED) ? ISOMS_LANDED : ISOMS_AIR;
    memcpy(f->sender, e->r.sender, sizeof(f->sender));
    f->photo = has_photo(&e->r);
    f->fav = f->photo && (e->r.flags & F_FAV);
}

uint32_t isoms_generation(void)
{
    return s_gen;
}

void isoms_tick(void)
{
    int64_t now = clock_now();
    if (s_e == NULL || now == 0) {
        return;
    }
    lock();
    for (int i = 0; i < s_n; i++) {
        rec_flight_t *r = &s_e[i].r;
        if (!(r->flags & F_LANDED) && now >= r->dep + r->dur_s) {
            r->flags |= F_LANDED;
            s_gen++;
        }
    }
    unlock();
}

int isoms_list(isoms_flight_t *out, int max, bool waiting)
{
    if (s_e == NULL) {
        return 0;
    }
    int n = 0;
    lock();
    for (int i = s_n - 1; i >= 0 && n < max; i--) {
        if (!waiting || !(s_e[i].r.flags & F_OPENED)) {
            to_flight(&s_e[i], &out[n++]);
        }
    }
    unlock();
    return n;
}

bool isoms_get(uint32_t no, isoms_flight_t *out)
{
    if (trip_is(no)) {
        return trip_get(no, out);
    }
    if (s_e == NULL) {
        return false;
    }
    lock();
    const entry_t *e = find(no);
    if (e != NULL) {
        to_flight(e, out);
    }
    unlock();
    return e != NULL;
}

char *isoms_text(uint32_t no)
{
    if (s_e == NULL) {
        return NULL;
    }
    char *copy = NULL;
    lock();
    const entry_t *e = find(no);
    if (e != NULL && (e->r.flags & F_LANDED)) {
        copy = psram_copy(e->text);
    }
    unlock();
    return copy;
}

bool isoms_open(uint32_t no)
{
    if (s_e == NULL) {
        return false;
    }
    bool ok = false, fresh = false;
    lock();
    entry_t *e = find(no);
    if (e != NULL && (e->r.flags & F_LANDED)) {
        ok = true;
        if (!(e->r.flags & F_OPENED)) {
            e->r.flags |= F_OPENED;
            s_gen++;
            fresh = true;
        }
    }
    unlock();
    if (fresh) {
        tilemap_worker_submit(isoms_save);   /* when the queue is full the poll saves it */
    }
    return ok;
}

bool isoms_delete(uint32_t no)
{
    if (s_e == NULL || trip_is(no)) {
        return false;
    }
    xSemaphoreTake(s_file, portMAX_DELAY);
    int hit = -1;
    for (int i = 0; i < s_n && hit < 0; i++) {
        if (s_e[i].r.no == no) {
            hit = i;
        }
    }
    if (hit >= 0) {
        drop(hit);
        rewrite_file();   /* when it fails, the next record tries again */
        ESP_LOGI(TAG, "flight %u deleted", (unsigned)no);
    }
    xSemaphoreGive(s_file);
    return hit >= 0;
}

bool isoms_photo_next(uint32_t before, isoms_flight_t *out)
{
    if (s_e == NULL) {
        return false;
    }
    bool hit = false;
    lock();
    for (int i = s_n - 1; i >= 0 && !hit; i--) {
        const rec_flight_t *r = &s_e[i].r;
        if (has_photo(r) && (r->flags & F_OPENED) && (before == 0 || r->no < before)) {
            to_flight(&s_e[i], out);
            hit = true;
        }
    }
    unlock();
    return hit;
}

FILE *isoms_photo_open(uint32_t no)
{
    if (s_e == NULL) {
        return NULL;
    }
    xSemaphoreTake(s_file, portMAX_DELAY);   /* it must not be deleted meanwhile */
    lock();
    const entry_t *e = find(no);
    bool there = e != NULL && has_photo(&e->r) && (e->r.flags & F_LANDED);
    unlock();
    FILE *f = NULL;
    if (there) {
        char path[32];
        snprintf(path, sizeof(path), PHOTO_PATH, (unsigned)no);
        f = fopen(path, "rb");
    }
    if (f == NULL) {
        xSemaphoreGive(s_file);
    }
    return f;
}

void isoms_photo_close(FILE *f)
{
    if (f != NULL) {
        fclose(f);
        xSemaphoreGive(s_file);
    }
}

bool isoms_photo_fav(uint32_t no, bool on)
{
    if (s_e == NULL) {
        return false;
    }
    bool ok = false;
    size_t bytes;
    lock();
    entry_t *e = find(no);
    if (e != NULL && has_photo(&e->r)) {
        ok = !on || (e->r.flags & F_FAV) ||
             (photo_count(true, &bytes) < ISOMS_FAVS &&
              bytes + e->r.photo <= s_photo_quota / 8 * 5);
        if (ok) {
            e->r.flags = on ? e->r.flags | F_FAV : e->r.flags & ~F_FAV;
            s_gen++;
        }
    }
    unlock();
    if (ok) {
        tilemap_worker_submit(isoms_save);
    }
    return ok;
}

size_t isoms_photo_room(void)
{
    if (s_e == NULL) {
        return 0;
    }
    size_t bytes;
    lock();
    photo_count(false, &bytes);
    unlock();
    return bytes < s_photo_quota ? s_photo_quota - bytes : 0;
}

int isoms_seconds_left(const isoms_flight_t *f)
{
    if (f->state != ISOMS_AIR) {
        return 0;
    }
    int64_t now = clock_now();
    if (now == 0) {
        return -1;
    }
    int64_t left = f->dep + f->dur_s - now;
    return left < 0 ? 0 : left > f->dur_s ? (int)f->dur_s : (int)left;
}

float isoms_progress(const isoms_flight_t *f)
{
    if (f->state != ISOMS_AIR) {
        return 1.0f;
    }
    int left = isoms_seconds_left(f);
    return left < 0 || f->dur_s <= 0 ? 0.0f : 1.0f - (float)left / (float)f->dur_s;
}

void isoms_set_home(double lat, double lon, const char *city)
{
    if (s_mux == NULL) {
        return;
    }
    lock();
    s_home_lat = lat;
    s_home_lon = lon;
    s_home_ok = true;
    if (city != NULL && city[0] != '\0') {
        strlcpy(s_city, city, sizeof(s_city));
    }
    s_gen++;
    unlock();
}

const char *isoms_home_name(void)
{
    return s_city[0] != '\0' ? s_city : "home";
}

bool isoms_route(double *olat, double *olon, double *dlat, double *dlon)
{
    const settings_t *cfg = settings_get();
    if (s_home_ok) {
        *dlat = s_home_lat;
        *dlon = s_home_lon;
    } else if (cfg->use_fixed_loc) {
        *dlat = cfg->lat;   /* no internet yet, but home is in the settings */
        *dlon = cfg->lon;
    } else {
        return false;
    }
    /* "lat, lon" from the settings; without it the Appleton area */
    char *end = NULL;
    double la = strtod(cfg->isoms_from, &end), lo = 0;
    bool set = end != cfg->isoms_from;
    if (set) {
        const char *second = end + strspn(end, " ,;");
        lo = strtod(second, &end);
        set = end != second && fabs(la) <= 85.0 && fabs(lo) <= 180.0 &&
              geo_haversine_km(la, lo, *dlat, *dlon) > 1.0;
    }
    if (!set) {
        la = 44.26;     /* the Appleton area, Wisconsin */
        lo = -88.41;
    }
    *olat = la;
    *olon = lo;
    return true;
}

bool isoms_position(const isoms_flight_t *f, double *lat, double *lon, float *track)
{
    if (f->no == TRIP_FOCUS) {
        return trip_loop_point(isoms_progress(f), lat, lon, track);
    }
    double ola, olo, dla, dlo;
    if (trip_is(f->no) ? !trip_ends(f->no, &ola, &olo, &dla, &dlo, NULL, NULL, NULL, NULL)
                       : !isoms_route(&ola, &olo, &dla, &dlo)) {
        return false;
    }
    double p = isoms_progress(f);
    geo_gc_point(ola, olo, dla, dlo, p, lat, lon);
    /* at the very end the heading of the last stretch still counts */
    double a = p > 0.99 ? 0.99 : p, la1, lo1, la2, lo2;
    geo_gc_point(ola, olo, dla, dlo, a, &la1, &lo1);
    geo_gc_point(ola, olo, dla, dlo, a + 0.01, &la2, &lo2);
    *track = (float)geo_bearing_deg(la1, lo1, la2, lo2);
    return true;
}

unsigned isoms_flight_number(uint32_t no)
{
    /* 7919 shares no factor with 9900: the first 9900 flights all differ */
    return trip_is(no) ? trip_number(no) : 100u + (no * 7919u + 4241u) % 9900u;
}

/* ---------- replies to the senders ---------- */

bool isoms_next_reply(isoms_reply_t *out)
{
    if (s_e == NULL) {
        return false;
    }
    bool hit = false;
    lock();
    for (int i = 0; i < s_n && !hit; i++) {
        const entry_t *e = &s_e[i];
        bool dep = !(e->r.flags & F_DEP_SENT);
        if (dep || (e->r.flags & (F_OPENED | F_OPEN_SENT)) == F_OPENED) {
            to_flight(e, &out->f);
            out->opened = !dep;
            out->chat_id = e->r.chat_id;
            out->msg_id = e->r.msg_id;
            hit = true;
        }
    }
    unlock();
    return hit;
}

void isoms_reply_done(uint32_t no, bool opened)
{
    lock();
    entry_t *e = find(no);
    if (e != NULL) {
        e->r.flags |= opened ? F_OPEN_SENT : F_DEP_SENT;
    }
    unlock();
}

/* ---------- text ---------- */

/* Next UTF-8 character; a broken byte counts as one to skip. */
static const char *utf8_next(const char *s, uint32_t *cp)
{
    const uint8_t *u = (const uint8_t *)s;
    int n = u[0] < 0x80 ? 0 : (u[0] & 0xE0) == 0xC0 ? 1 : (u[0] & 0xF0) == 0xE0 ? 2 :
            (u[0] & 0xF8) == 0xF0 ? 3 : -1;
    *cp = 0;
    if (n < 0) {
        return s + 1;
    }
    uint32_t c = n == 0 ? u[0] : u[0] & (0x3Fu >> n);
    for (int i = 1; i <= n; i++) {
        if ((u[i] & 0xC0) != 0x80) {
            return s + 1;
        }
        c = (c << 6) | (u[i] & 0x3Fu);
    }
    *cp = c;
    return s + n + 1;
}

int isoms_clean_text(const char *in, char *out, int size)
{
    int o = 0;
    while (*in != '\0') {
        const char *from = in;
        uint32_t c;
        in = utf8_next(in, &c);
        const char *put = NULL;
        int len = 0;                        /* 0: up to the NUL of put */
        if (c == '\n' || (c >= 0x20 && c < 0x7F) || (c > 0xA0 && c <= 0x24F && c != 0xAD)) {
            put = from;                     /* the fonts have these */
            len = (int)(in - from);
        } else if (c == '\t' || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F) {
            put = " ";
        } else if (c == 0x2018 || c == 0x2019 || c == 0x2032 || c == 0x2BC) {
            put = "'";
        } else if (c >= 0x201C && c <= 0x201E) {
            put = "\"";
        } else if ((c >= 0x2010 && c <= 0x2015) || c == 0x2022) {
            put = "-";
        } else if (c == 0x2026) {
            put = "...";
        } else if (c == 0x20AC) {
            put = "EUR";
        }
        if (put == NULL || (o == 0 && (*put == ' ' || *put == '\n')) ||
            (*put == ' ' && out[o - 1] == ' ')) {   /* an emoji left a double space */
            continue;
        }
        if (len == 0) {
            len = (int)strlen(put);
        }
        if (o + len >= size) {
            break;
        }
        memcpy(out + o, put, (size_t)len);
        o += len;
    }
    while (o > 0 && (out[o - 1] == ' ' || out[o - 1] == '\n')) {
        o--;
    }
    out[o] = '\0';
    return o;
}
