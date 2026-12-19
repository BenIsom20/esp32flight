#include "ui_isoms.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_heap_caps.h"

#include "clock_fmt.h"
#include "fonts.h"
#include "geo_math.h"
#include "isoms.h"
#include "lvgl_port.h"
#include "settings.h"
#include "telegram.h"
#include "theme.h"
#include "tilemap.h"
#include "trip.h"
#include "tz.h"
#include "ui.h"
#include "ui_settings.h"
#include "ui_slides.h"
#include "ui_trip.h"

#define LOGO_PX 90             /* the size of the airline logos */

LV_IMG_DECLARE(img_plane);
LV_IMG_DECLARE(img_isoms);

#define COL_BG     (app_theme()->bg)
#define COL_PANEL  (app_theme()->panel)
#define COL_ROW    (app_theme()->row)
#define COL_TEXT   (app_theme()->text)
#define COL_DIM    (app_theme()->dim)
#define COL_GOLD   lv_color_hex(0xffd166)
#define COL_INK    lv_color_hex(0x2a1d00)   /* text on gold */

#define F_TITLE UIFONT(&lv_font_montserrat_24, &lv_font_montserrat_14)
#define F_BIG   UIFONT(&lv_font_montserrat_32, &lv_font_montserrat_16)
#define F_20    UIFONT(&font_pl_20, &font_pl_12)
#define F_16    UIFONT(&font_pl_16, &font_pl_10)
#define F_14    UIFONT(&font_pl_14, &font_pl_8)

#define HEAD_H  UISY(56)

/* waiting flights, newest first; refreshed by the one-second timer */
static isoms_flight_t s_wait[24];
static int      s_wait_n;
/* the rows on top of the plane list: focus, one countdown, then s_wait */
static isoms_flight_t s_rows[ISOMS_ROWS];
static int      s_rows_n;
/* what the maps draw: focus, every countdown, then s_wait */
static isoms_flight_t s_planes[ISOMS_PLANES];
static int      s_planes_n;
static uint32_t s_cd[TRIP_CD_MAX];  /* soonest first */
static int      s_cd_n;
static uint32_t s_cd_shown;         /* the countdown on its row */
static uint32_t s_trip_gen;
static uint32_t s_gen_seen;
static int      s_rows_minute = -1;

static lv_obj_t *s_btn, *s_btn_label;

/* ---------- small helpers ---------- */

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, text);
    return l;
}

static void set_text(lv_obj_t *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text) != 0) {
        lv_label_set_text(l, text);
    }
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, const lv_font_t *font,
                        lv_color_t bg, lv_color_t fg, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_radius(b, UISY(10), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, arg);
    lv_obj_center(label(b, font, fg, text));
    return b;
}

static void plain(lv_obj_t *o)
{
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

/* "lands in 9 min", for the list and the banner */
void ui_isoms_eta_text(const isoms_flight_t *f, char *out, size_t n)
{
    int left = isoms_seconds_left(f);
    if (f->state == ISOMS_LANDED) {
        snprintf(out, n, "tap to open");
    } else if (left < 0) {
        snprintf(out, n, "in the air");
    } else if (left < 60) {
        snprintf(out, n, "landing now");
    } else if (left < 2 * 3600) {
        snprintf(out, n, "lands in %d min", (left + 59) / 60);
    } else if (left < 2 * 86400) {
        snprintf(out, n, "lands in %d h %d min", left / 3600, left / 60 % 60);
    } else {
        snprintf(out, n, "lands in %d d %d h", left / 86400, left / 3600 % 24);
    }
}

static void rows_build(void)
{
    s_cd_n = trip_cd_list(s_cd, TRIP_CD_MAX);
    int shown = 0;
    for (int i = 0; i < s_cd_n; i++) {
        if (s_cd[i] == s_cd_shown) {
            shown = i;
        }
    }
    s_rows_n = s_planes_n = 0;
    if (trip_get(TRIP_FOCUS, &s_planes[s_planes_n])) {
        s_rows[s_rows_n++] = s_planes[s_planes_n++];
    }
    for (int i = 0; i < s_cd_n; i++) {
        if (trip_get(s_cd[i], &s_planes[s_planes_n])) {
            if (i == shown) {
                s_rows[s_rows_n++] = s_planes[s_planes_n];
            }
            s_planes_n++;
        }
    }
    s_cd_shown = s_cd_n > 0 ? s_cd[shown] : 0;
    for (int i = 0; i < s_wait_n && s_rows_n < ISOMS_ROWS; i++) {
        s_rows[s_rows_n++] = s_wait[i];
        if (s_planes_n < ISOMS_PLANES) {
            s_planes[s_planes_n++] = s_wait[i];
        }
    }
}

uint32_t ui_isoms_cd_next(uint32_t no)
{
    for (int i = 0; i < s_cd_n; i++) {
        if (s_cd[i] == no) {
            s_cd_shown = s_cd[(i + 1) % s_cd_n];
            rows_build();
            return s_cd_shown;
        }
    }
    return no;
}

void ui_isoms_when(int64_t t, char *out, size_t n)
{
    static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    time_t l = (time_t)t + (tz_home_known() ? tz_home_offset() : 0);
    struct tm tm;
    gmtime_r(&l, &tm);
    char clock[16];
    clock_fmt(clock, sizeof(clock), tm.tm_hour, tm.tm_min);
    snprintf(out, n, "%.3s %d, %s", mon + 3 * (tm.tm_mon % 12), tm.tm_mday, clock);
}

/* ---------- rows of the plane list ---------- */

int ui_isoms_row_count(void)
{
    return s_rows_n;
}

static void color_if_changed(lv_obj_t *l, lv_color_t c)
{
    if (lv_obj_get_style_text_color(l, 0).full != c.full) {
        lv_obj_set_style_text_color(l, c, 0);
    }
}

static char s_row_txt[ISOMS_ROWS][112];   /* what the info lines say in full */

void ui_isoms_row_fill(int i, lv_obj_t *row)
{
    const isoms_flight_t *f = &s_rows[i];
    char buf[128], eta[32];
    lv_obj_clear_flag(row, LV_OBJ_FLAG_HIDDEN);
    bool down = f->state == ISOMS_LANDED, trip = trip_is(f->no);

    snprintf(buf, sizeof(buf), "Isoms %u", isoms_flight_number(f->no));
    set_text(lv_obj_get_child(row, 0), buf);
    color_if_changed(lv_obj_get_child(row, 0), COL_GOLD);
    set_text(lv_obj_get_child(row, 1), down ? "LANDED" : !trip ? "SEALED" :
                                        f->no == TRIP_FOCUS ? "FOCUS" : "COUNTDOWN");
    color_if_changed(lv_obj_get_child(row, 1), down || trip ? COL_GOLD : COL_DIM);

    ui_isoms_eta_text(f, eta, sizeof(eta));
    if (trip_is_cd(f->no)) {           /* the reason may be long: the time goes first */
        const char *t = strncmp(eta, "lands in ", 9) == 0 ? eta + 9 : eta;
        snprintf(buf, sizeof(buf), "%s  -  %s", down ? "landed" : t, trip_cd_reason(f->no));
    } else {
        snprintf(buf, sizeof(buf), "%s  -  %s", trip ? "a loop over home" : f->sender,
                 down && trip ? "landed" : eta);
    }
    /* the plane rows use an ASCII font, a name may need more; one line only */
    lv_obj_t *info = lv_obj_get_child(row, 2);
    if (lv_obj_get_style_text_font(info, 0) != F_14) {
        lv_obj_set_style_text_font(info, F_14, 0);
        lv_label_set_long_mode(info, LV_LABEL_LONG_DOT);
        lv_obj_set_size(info, UISX(220), lv_font_get_line_height(F_14));
    }
    if (strcmp(s_row_txt[i], buf) != 0) {     /* the label itself holds the dots */
        strlcpy(s_row_txt[i], buf, sizeof(s_row_txt[i]));
        lv_label_set_text(info, buf);
    }
    /* which of several countdowns, below the word: beside it there is no room */
    lv_obj_t *nth = lv_obj_get_child(row, 3);
    lv_obj_add_flag(nth, LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < s_cd_n && s_cd_n > 1; k++) {
        if (s_cd[k] == f->no) {
            snprintf(buf, sizeof(buf), "%d/%d", k + 1, s_cd_n);
            set_text(nth, buf);
            lv_obj_clear_flag(nth, LV_OBJ_FLAG_HIDDEN);
        }
    }

    lv_obj_t *logo = lv_obj_get_child(row, 4);
    uint16_t zoom = (uint16_t)(256 * UISY(40) / 40);
    if (lv_img_get_src(logo) != &img_isoms || lv_img_get_zoom(logo) != zoom) {
        lv_img_set_zoom(logo, zoom);   /* first: only set_src updates the size */
        lv_img_set_src(logo, &img_isoms);
    }
    lv_obj_clear_flag(logo, LV_OBJ_FLAG_HIDDEN);
}

void ui_isoms_row_reset(lv_obj_t *row)
{
    lv_obj_t *info = lv_obj_get_child(row, 2);
    const lv_font_t *font = UIFONT(&lv_font_montserrat_12, &lv_font_montserrat_8);
    if (lv_obj_get_style_text_font(info, 0) != font) {
        lv_obj_set_style_text_font(info, font, 0);
        lv_label_set_long_mode(info, LV_LABEL_LONG_WRAP);
        lv_obj_set_size(info, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    }
    lv_img_set_zoom(lv_obj_get_child(row, 4), (uint16_t)(256 * UISY(40) / 90));
}

uint32_t ui_isoms_row_no(int i)
{
    return i >= 0 && i < s_rows_n ? s_rows[i].no : 0;
}

/* ---------- a flight as an aircraft ---------- */

static char s_eta[32];

const char *ui_isoms_eta(void)
{
    return s_eta;
}

double ui_isoms_route_progress(const route_info_t *rt, double lat, double lon)
{
    isoms_flight_t f;
    if (strcmp(rt->airline_icao, ISOMS_LOGO_CODE) == 0 && isoms_get((uint32_t)rt->fetched_ms, &f)) {
        return isoms_progress(&f);
    }
    return geo_progress(rt->origin.lat, rt->origin.lon, rt->destination.lat,
                        rt->destination.lon, lat, lon);
}

bool ui_isoms_data(uint32_t no, aircraft_t *ac, route_info_t *rt, char *airline, size_t n)
{
    isoms_flight_t f;
    if (!isoms_get(no, &f)) {
        return false;
    }
    bool down = f.state != ISOMS_AIR;
    if (down) {
        strlcpy(s_eta, "landed", sizeof(s_eta));
    } else {
        ui_isoms_eta_text(&f, s_eta, sizeof(s_eta));
    }

    memset(ac, 0, sizeof(*ac));
    snprintf(ac->hex, sizeof(ac->hex), "!%u", (unsigned)no);
    snprintf(ac->callsign, sizeof(ac->callsign), "ISM%u", isoms_flight_number(no));
    strlcpy(ac->reg, "N150MS", sizeof(ac->reg));
    strlcpy(ac->type_icao, "B789", sizeof(ac->type_icao));
    strlcpy(ac->type_desc, "BOEING 787-9", sizeof(ac->type_desc));
    strlcpy(ac->category, "A5", sizeof(ac->category));
    strlcpy(ac->squawk, "1500", sizeof(ac->squawk));

    /* climb, cruise, descent */
    float p = isoms_progress(&f);
    int phase = p < 0.15f ? 0 : p < 0.8f ? 1 : 2;
    static const int k_alt[3] = { 18000, 37000, 9000 };
    static const int k_gs[3] = { 340, 488, 262 };
    static const int k_vr[3] = { 2240, 0, -1600 };
    ac->on_ground = down;
    ac->alt_baro_ft = down ? 0 : k_alt[phase];
    ac->gs_kts = down ? 0 : k_gs[phase];
    ac->baro_rate_fpm = down ? 0 : k_vr[phase];

    memset(rt, 0, sizeof(*rt));
    strlcpy(rt->callsign, ac->callsign, sizeof(rt->callsign));
    strlcpy(rt->airline_icao, ISOMS_LOGO_CODE, sizeof(rt->airline_icao));
    rt->fetched_ms = no;   /* never cached: carries the flight for its progress */
    const char *oi = "ISM", *oc = ISOMS_ORIGIN, *di = "PVU", *dc = isoms_home_name();
    if (trip_is(no)) {
        rt->valid = trip_ends(no, &rt->origin.lat, &rt->origin.lon, &rt->destination.lat,
                              &rt->destination.lon, &oi, &oc, &di, &dc);
    } else {
        rt->valid = isoms_route(&rt->origin.lat, &rt->origin.lon,
                                &rt->destination.lat, &rt->destination.lon);
    }
    /* the trip places are known by their IATA code alone */
    strlcpy(rt->origin.icao, trip_is(no) ? oi : "ISOM", sizeof(rt->origin.icao));
    strlcpy(rt->origin.iata, oi, sizeof(rt->origin.iata));
    strlcpy(rt->origin.city, oc, sizeof(rt->origin.city));
    strlcpy(rt->destination.icao, trip_is(no) ? di : "KPVU", sizeof(rt->destination.icao));
    strlcpy(rt->destination.iata, di, sizeof(rt->destination.iata));
    strlcpy(rt->destination.city, dc, sizeof(rt->destination.city));

    float trk;
    ac->has_pos = isoms_position(&f, &ac->lat, &ac->lon, &trk);
    if (ac->has_pos) {
        double hlat = rt->destination.lat, hlon = rt->destination.lon;
        ac->track_deg = trk;
        ac->dist_nm = (float)(geo_haversine_km(hlat, hlon, ac->lat, ac->lon) / 1.852);
        ac->dir_deg = (float)geo_bearing_deg(hlat, hlon, ac->lat, ac->lon);
    }
    if (down && ac->has_pos) {
        ac->lat = rt->destination.lat;   /* exactly, or it reads 99% */
        ac->lon = rt->destination.lon;
        ac->dist_nm = 0;
    }
    if (no == TRIP_FOCUS) {
        snprintf(airline, n, "Focus session");
    } else if (trip_is_cd(no)) {
        snprintf(airline, n, "%s", trip_cd_reason(no));
    } else {
        snprintf(airline, n, "From %s", f.sender);
    }
    return true;
}

const lv_img_dsc_t *ui_isoms_logo(void)
{
    static lv_img_dsc_t dsc;
    static uint8_t *px;
    const int bpp = LV_IMG_PX_SIZE_ALPHA_BYTE;
    if (px == NULL) {
        px = heap_caps_malloc(LOGO_PX * LOGO_PX * bpp, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (px == NULL) {
            return NULL;
        }
        int w = img_isoms.header.w;
        for (int y = 0; y < LOGO_PX; y++) {
            for (int x = 0; x < LOGO_PX; x++) {
                memcpy(px + (y * LOGO_PX + x) * bpp,
                       img_isoms.data + (y * w / LOGO_PX * w + x * w / LOGO_PX) * bpp,
                       (size_t)bpp);
            }
        }
        dsc.header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
        dsc.header.w = LOGO_PX;
        dsc.header.h = LOGO_PX;
        dsc.data = px;
        dsc.data_size = (uint32_t)LOGO_PX * LOGO_PX * bpp;
    }
    return &dsc;
}

/* ---------- gold planes on the radar ---------- */

/* plane i of s_planes, when it flies and is in view */
static bool plane_at(int i, isoms_place_t place, int *x, int *y, float *trk)
{
    double lat, lon;
    return i < s_planes_n && s_planes[i].state == ISOMS_AIR &&
           isoms_seconds_left(&s_planes[i]) >= 0 &&
           isoms_position(&s_planes[i], &lat, &lon, trk) && place(lat, lon, x, y);
}

uint32_t ui_isoms_pick(isoms_place_t place, int px, int py, int r)
{
    uint32_t best = 0;
    int best_d2 = r * r + 1;
    for (int i = 0; i < s_planes_n; i++) {
        int x, y;
        float trk;
        if (plane_at(i, place, &x, &y, &trk)) {
            int d2 = (px - x) * (px - x) + (py - y) * (py - y);
            if (d2 < best_d2) {
                best_d2 = d2;
                best = s_planes[i].no;
            }
        }
    }
    return best;
}

void ui_isoms_draw(lv_obj_t *panel, isoms_place_t place, lv_obj_t *img[ISOMS_PLANES])
{
    for (int i = 0; i < ISOMS_PLANES; i++) {
        float trk;
        int x, y;
        bool show = plane_at(i, place, &x, &y, &trk);
        if (!show) {
            if (img[i] != NULL) {
                lv_obj_add_flag(img[i], LV_OBJ_FLAG_HIDDEN);
            }
            continue;
        }
        if (img[i] == NULL) {
            img[i] = lv_img_create(panel);
            lv_img_set_src(img[i], &img_plane);
            lv_obj_set_style_img_recolor(img[i], COL_GOLD, 0);
            lv_obj_set_style_img_recolor_opa(img[i], LV_OPA_COVER, 0);
            lv_img_set_zoom(img[i], UIZOOM(340));
        }
        lv_img_set_angle(img[i], (int16_t)(trk * 10));
        lv_obj_set_pos(img[i], x - 14, y - 14);
        lv_obj_clear_flag(img[i], LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------- the overlay: message or logbook ---------- */

static lv_obj_t *s_ov;

static void ov_close(void)
{
    if (s_ov != NULL) {
        lv_obj_del(s_ov);
        s_ov = NULL;
    }
}

static void ov_close_cb(lv_event_t *e)
{
    (void)e;
    ov_close();
    ui_clear_isoms();   /* back on the main screen without that flight */
}

void ui_isoms_close(void)
{
    if (s_ov != NULL) {
        ov_close_cb(NULL);
    }
}

/* ---- delete, after an "are you sure" ---- */

static lv_obj_t *s_ask;
static uint32_t  s_del_no;

static void del_job(void)
{
    isoms_delete(s_del_no);
}

static void ask_cb(lv_event_t *e)
{
    bool yes = lv_event_get_user_data(e) != NULL;
    lv_obj_del_async(s_ask);
    s_ask = NULL;
    if (yes && tilemap_worker_submit(del_job)) {
        ov_close();
        ui_clear_isoms();
        ui_toast("Deleted");
    }
}

static void del_cb(lv_event_t *e)
{
    s_del_no = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    s_ask = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_ask, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(s_ask, 0, 0);
    plain(s_ask);
    lv_obj_set_style_bg_color(s_ask, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_ask, LV_OPA_60, 0);
    lv_obj_t *card = lv_obj_create(s_ask);
    plain(card);
    lv_obj_set_size(card, UISX(440), UISY(190));
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, COL_PANEL, 0);
    lv_obj_set_style_radius(card, UISY(14), 0);
    lv_obj_t *t = label(card, F_20, COL_TEXT, "Delete this message and its photo? This cannot be undone.");
    lv_obj_set_width(t, UISX(400));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, UISY(22));
    lv_obj_t *keep = button(card, "Keep", F_16, COL_ROW, COL_TEXT, ask_cb, NULL);
    lv_obj_set_size(keep, UISX(180), UISY(52));
    lv_obj_align(keep, LV_ALIGN_BOTTOM_LEFT, UISX(20), -UISY(18));
    lv_obj_t *del = button(card, LV_SYMBOL_TRASH "  Delete", F_16, lv_color_hex(0xc0392b),
                           lv_color_hex(0xffffff), ask_cb, (void *)1);
    lv_obj_set_size(del, UISX(180), UISY(52));
    lv_obj_align(del, LV_ALIGN_BOTTOM_RIGHT, -UISX(20), -UISY(18));
}

static void logbook_cb(lv_event_t *e)
{
    (void)e;
    ui_isoms_open_logbook();
}

/* empty page with the badge, a title and the two buttons at the top right */
static void ov_new(const char *title, const char *sub, bool book_btn)
{
    ov_close();
    s_ov = lv_obj_create(lv_scr_act());
    lv_obj_set_size(s_ov, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(s_ov, 0, 0);
    lv_obj_set_style_bg_color(s_ov, COL_BG, 0);
    plain(s_ov);

    lv_obj_t *logo = lv_img_create(s_ov);
    lv_img_set_src(logo, &img_isoms);
    lv_img_set_pivot(logo, 0, 0);
    lv_img_set_zoom(logo, (uint16_t)(256 * UISY(40) / 40));
    lv_obj_set_pos(logo, UISX(14), UISY(8));
    lv_obj_t *t = label(s_ov, F_TITLE, COL_GOLD, title);
    lv_obj_set_pos(t, UISX(66), sub[0] ? UISY(4) : UISY(14));
    lv_obj_t *s = label(s_ov, F_14, COL_DIM, sub);
    lv_obj_set_pos(s, UISX(66), UISY(34));

    lv_obj_t *x = button(s_ov, LV_SYMBOL_CLOSE, F_16, COL_PANEL, COL_TEXT, ov_close_cb, NULL);
    lv_obj_set_size(x, UISX(52), UISY(40));
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, -UISX(12), UISY(8));
    if (book_btn) {
        lv_obj_t *b = button(s_ov, LV_SYMBOL_LIST "  Logbook", F_16, COL_PANEL, COL_TEXT,
                             logbook_cb, NULL);
        lv_obj_set_size(b, UISX(130), UISY(40));
        lv_obj_align(b, LV_ALIGN_TOP_RIGHT, -UISX(76), UISY(8));
    }
}

/* ---- message page ---- */

void ui_isoms_show_message(uint32_t no)
{
    isoms_flight_t f;
    char *text;
    if (trip_is(no)) {
        ov_close();
        ui_trip_open();
        return;
    }
    if (!isoms_open(no) || !isoms_get(no, &f) || (text = isoms_text(no)) == NULL) {
        return;
    }
    char title[48], when[32], sub[80];
    snprintf(title, sizeof(title), "Isoms Flight %u", isoms_flight_number(no));
    ui_isoms_when(f.dep, when, sizeof(when));
    snprintf(sub, sizeof(sub), "departed %s", when);
    ov_new(title, sub, true);

    const int page_h = LV_VER_RES - HEAD_H - UISY(22);
    int left = UISX(14);
    if (f.photo) {
        ui_slides_photo(s_ov, no, left, HEAD_H + UISY(8), UISX(440), page_h);
        left += UISX(452);
        lv_obj_align(ui_slides_heart(s_ov, &f), LV_ALIGN_TOP_RIGHT, -UISX(218), UISY(8));
    }
    lv_obj_t *del = button(s_ov, LV_SYMBOL_TRASH, F_16, COL_PANEL, COL_TEXT, del_cb,
                           (void *)(uintptr_t)no);
    lv_obj_set_style_shadow_width(del, 0, 0);
    lv_obj_set_size(del, UISX(52), UISY(40));
    lv_obj_align(del, LV_ALIGN_TOP_RIGHT, -UISX(f.photo ? 282 : 218), UISY(8));
    lv_obj_t *card = lv_obj_create(s_ov);
    lv_obj_set_size(card, LV_HOR_RES - left - UISX(14), page_h);
    lv_obj_set_pos(card, left, HEAD_H + UISY(8));
    lv_obj_set_style_bg_color(card, COL_PANEL, 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_border_color(card, COL_GOLD, 0);
    lv_obj_set_style_radius(card, UISY(14), 0);
    lv_obj_set_style_pad_all(card, UISY(22), 0);
    lv_obj_set_scroll_dir(card, LV_DIR_VER);

    char from[40];
    snprintf(from, sizeof(from), "From %s", f.sender);
    label(card, F_20, COL_GOLD, from);
    lv_obj_t *body = label(card, F_20, COL_TEXT, "");
    lv_obj_set_width(body, LV_PCT(100));
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(body, UISY(6), 0);
    lv_obj_set_pos(body, 0, UISY(40));
    lv_label_set_text(body, text[0] != '\0' || f.photo
                                ? text : "The photo has made room for newer ones.");
    free(text);
}

void ui_isoms_open_flight(uint32_t no)
{
    isoms_flight_t f;
    if (!isoms_get(no, &f)) {
        return;
    }
    if (f.state == ISOMS_OPENED || (trip_is(no) && f.state == ISOMS_LANDED)) {
        ui_isoms_show_message(no);
        return;
    }
    ov_close();
    ui_show_isoms(no, true);
}

/* ---- flight times: how long messages from each person take ---- */

static const int16_t k_times[] = { 0, 1, 5, 10, 15, 30, 45, 60, 120, 240, 480, 720, 1440 };
#define N_TIMES ((int)(sizeof(k_times) / sizeof(k_times[0])))

static bool s_times_dirty;           /* second_cb() has them saved */

static void settings_job(void)
{
    settings_save();
}

static void time_text(lv_obj_t *l, int min)
{
    if (min == 0) {
        lv_label_set_text(l, "right away");
    } else if (min < 60 || min % 60 != 0) {
        lv_label_set_text_fmt(l, "%d min", min);
    } else {
        lv_label_set_text_fmt(l, "%d h", min / 60);
    }
}

/* user data: sender i for the plus button, -1 - i for the minus button */
static void time_step_cb(lv_event_t *e)
{
    int arg = (int)(intptr_t)lv_event_get_user_data(e);
    int who = arg < 0 ? -1 - arg : arg, min, k;
    char name[24];
    if (!telegram_sender(who, name, sizeof(name), &min)) {
        return;
    }
    if (arg >= 0) {                  /* the next step above, or below */
        for (k = 0; k < N_TIMES - 1 && k_times[k] <= min; k++) {
        }
    } else {
        for (k = N_TIMES - 1; k > 0 && k_times[k] >= min; k--) {
        }
    }
    if (k_times[k] == min) {
        return;
    }
    if (!telegram_set_minutes(who, k_times[k])) {
        ui_notice("The list of senders in the settings is full. Shorten a name there first.");
        return;
    }
    s_times_dirty = true;
    time_text(lv_obj_get_child(lv_obj_get_parent(lv_event_get_current_target(e)), 1), k_times[k]);
}

static lv_obj_t *page_list(void);

static void times_cb(lv_event_t *e)
{
    (void)e;
    ov_new("Flight times", "For new messages. Add people in the settings, Integrations.", true);
    lv_obj_t *box = page_list();
    char name[24], from[40];
    int min, n = 0;
    for (; telegram_sender(n, name, sizeof(name), &min); n++) {
        lv_obj_t *row = lv_obj_create(box);
        plain(row);
        lv_obj_set_size(row, LV_PCT(100), UISY(60));
        lv_obj_set_style_radius(row, UISY(8), 0);
        lv_obj_set_style_bg_color(row, COL_ROW, 0);
        snprintf(from, sizeof(from), "From %s", name);
        lv_obj_align(label(row, F_20, COL_TEXT, from), LV_ALIGN_LEFT_MID, UISX(14), 0);
        lv_obj_t *t = label(row, F_20, COL_GOLD, "");
        lv_obj_set_width(t, UISX(140));
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(t, LV_ALIGN_RIGHT_MID, -UISX(86), 0);
        time_text(t, min);
        lv_obj_t *less = button(row, LV_SYMBOL_MINUS, F_16, COL_PANEL, COL_TEXT, time_step_cb,
                                (void *)(intptr_t)(-1 - n));
        lv_obj_set_size(less, UISX(64), UISY(46));
        lv_obj_align(less, LV_ALIGN_RIGHT_MID, -UISX(234), 0);
        lv_obj_t *more = button(row, LV_SYMBOL_PLUS, F_16, COL_PANEL, COL_TEXT, time_step_cb,
                                (void *)(intptr_t)n);
        lv_obj_set_size(more, UISX(64), UISY(46));
        lv_obj_align(more, LV_ALIGN_RIGHT_MID, -UISX(14), 0);
    }
    if (n == 0) {
        label(box, F_20, COL_DIM, "No one can send messages yet.");
    }
}

/* ---- logbook page ---- */

/* the scrolling column of rows below the header */
static lv_obj_t *page_list(void)
{
    lv_obj_t *box = lv_obj_create(s_ov);
    lv_obj_set_size(box, LV_HOR_RES, LV_VER_RES - HEAD_H);
    lv_obj_set_pos(box, 0, HEAD_H);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    plain(box);
    lv_obj_set_style_pad_all(box, UISY(10), 0);
    lv_obj_set_style_pad_row(box, UISY(6), 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    return box;
}

static void book_row_cb(lv_event_t *e)
{
    ui_isoms_open_flight((uint32_t)(uintptr_t)lv_event_get_user_data(e));
}

void ui_isoms_open_logbook(void)
{
    isoms_flight_t *all = heap_caps_malloc(ISOMS_MAX * sizeof(*all),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (all == NULL) {
        return;
    }
    int n = isoms_list(all, ISOMS_MAX, false);
    ov_new("Logbook", "The Isoms airline", false);
    lv_obj_t *times = button(s_ov, "Flight times", F_16, COL_PANEL, COL_TEXT, times_cb, NULL);
    lv_obj_set_size(times, UISX(130), UISY(40));
    lv_obj_align(times, LV_ALIGN_TOP_RIGHT, -UISX(76), UISY(8));

    lv_obj_t *box = page_list();
    if (n == 0) {
        label(box, F_20, COL_DIM, "No flights yet. Messages from the family arrive here.");
    }
    for (int i = 0; i < n; i++) {
        const isoms_flight_t *f = &all[i];
        bool waiting = f->state != ISOMS_OPENED;
        lv_obj_t *row = lv_obj_create(box);
        plain(row);
        lv_obj_set_size(row, LV_PCT(100), UISY(52));
        lv_obj_set_style_radius(row, UISY(8), 0);
        lv_obj_set_style_bg_color(row, COL_ROW, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, book_row_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)f->no);
        char buf[48];
        snprintf(buf, sizeof(buf), "Isoms %u", isoms_flight_number(f->no));
        lv_obj_align(label(row, F_20, waiting ? COL_GOLD : COL_TEXT, buf),
                     LV_ALIGN_LEFT_MID, UISX(14), 0);
        lv_obj_align(label(row, F_20, COL_TEXT, f->sender), LV_ALIGN_LEFT_MID, UISX(170), 0);
        if (f->photo) {
            lv_obj_align(label(row, F_16, f->fav ? lv_color_hex(0xff4d6d) : COL_DIM,
                               LV_SYMBOL_IMAGE), LV_ALIGN_LEFT_MID, UISX(385), 0);
        }
        ui_isoms_when(f->dep, buf, sizeof(buf));
        lv_obj_align(label(row, F_16, COL_DIM, buf), LV_ALIGN_LEFT_MID, UISX(420), 0);
        lv_obj_align(label(row, F_16, waiting ? COL_GOLD : COL_DIM,
                           f->state == ISOMS_AIR ? "in the air" :
                           f->state == ISOMS_LANDED ? "tap to open" : "opened"),
                     LV_ALIGN_RIGHT_MID, -UISX(14), 0);
    }
    free(all);
}

/* ---------- banner ---------- */

static lv_obj_t *s_ban;
static uint32_t  s_ban_no;
static int       s_ban_left;         /* seconds to live, 0 = until it is tapped */

static void ban_close(void)
{
    if (s_ban != NULL) {
        lv_obj_del_async(s_ban);     /* also called from its own events */
        s_ban = NULL;
    }
}

void ui_isoms_banner_close(void)
{
    ban_close();
}

static void ban_close_cb(lv_event_t *e)
{
    (void)e;
    ban_close();
}

static void ban_click_cb(lv_event_t *e)
{
    (void)e;
    uint32_t no = s_ban_no;
    ban_close();
    ui_input_action("wake");         /* the screensaver would hide the page */
    ui_isoms_open_flight(no);
}

void ui_isoms_banner(uint32_t no, const char *text, int seconds)
{
    ban_close();
    s_ban_no = no;
    s_ban_left = seconds;
    s_ban = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_ban, UISX(560), UISY(60));
    lv_obj_align(s_ban, LV_ALIGN_TOP_MID, 0, UISY(54));
    plain(s_ban);
    lv_obj_set_style_bg_color(s_ban, COL_GOLD, 0);
    lv_obj_set_style_radius(s_ban, UISY(12), 0);
    lv_obj_add_flag(s_ban, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ban, ban_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *logo = lv_img_create(s_ban);
    lv_img_set_src(logo, &img_isoms);
    lv_img_set_zoom(logo, (uint16_t)(256 * UISY(40) / 40));
    lv_obj_align(logo, LV_ALIGN_LEFT_MID, UISX(10), 0);
    lv_obj_t *l = label(s_ban, F_16, COL_INK, text);
    lv_obj_set_width(l, UISX(430));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, UISX(62), 0);
    lv_obj_t *x = button(s_ban, LV_SYMBOL_CLOSE, F_16, COL_GOLD, COL_INK, ban_close_cb, NULL);
    lv_obj_set_style_shadow_width(x, 0, 0);
    lv_obj_set_size(x, UISX(52), UISY(52));
    lv_obj_align(x, LV_ALIGN_RIGHT_MID, -UISX(4), 0);
}

/* ---------- header button ---------- */

bool ui_isoms_in_use(void)
{
    isoms_flight_t f;
    return settings_get()->tg_token[0] != '\0' || isoms_list(&f, 1, false) > 0;
}

static void btn_cb(lv_event_t *e)
{
    (void)e;
    ui_isoms_open_logbook();
}

void ui_isoms_button(lv_obj_t *header, lv_coord_t x)
{
    s_btn = lv_btn_create(header);
    lv_obj_set_size(s_btn, UISX(46), UISY(36));
    lv_obj_align(s_btn, LV_ALIGN_RIGHT_MID, x, 0);
    lv_obj_set_style_bg_color(s_btn, COL_ROW, 0);
    lv_obj_add_event_cb(s_btn, btn_cb, LV_EVENT_CLICKED, NULL);
    s_btn_label = label(s_btn, UIFONT(&lv_font_montserrat_16, &lv_font_montserrat_10), COL_TEXT,
                        LV_SYMBOL_ENVELOPE);
    lv_obj_center(s_btn_label);
}

/* ---------- the one-second timer ---------- */

static void on_change(void)
{
    static uint32_t s_last_no;       /* newest flight already announced */
    static int s_landed_before;
    static bool s_started;

    s_wait_n = isoms_list(s_wait, (int)(sizeof(s_wait) / sizeof(s_wait[0])), true);
    int landed = 0, land = 0;
    for (int i = 0; i < s_wait_n; i++) {
        if (s_wait[i].state == ISOMS_LANDED) {
            landed++;
            land = i;                /* ends on the one that waits longest */
        }
    }
    if (s_btn != NULL) {
        lv_obj_set_style_bg_color(s_btn, landed > 0 ? COL_GOLD : COL_ROW, 0);
        lv_obj_set_style_text_color(s_btn_label, landed > 0 ? COL_INK : COL_TEXT, 0);
    }

    char text[96];
    isoms_flight_t newest;
    bool any = isoms_list(&newest, 1, false) > 0;
    if (landed > s_landed_before) {
        if (landed == 1) {
            snprintf(text, sizeof(text), "Flight %u from %s has landed. Tap to open.",
                     isoms_flight_number(s_wait[land].no), s_wait[land].sender);
        } else {
            snprintf(text, sizeof(text), "%d Isoms flights have landed. Tap to open.", landed);
        }
        ui_isoms_banner(s_wait[land].no, text, 0);
    } else if (s_started && any && newest.no > s_last_no && newest.state == ISOMS_AIR) {
        char eta[32];
        ui_isoms_eta_text(&newest, eta, sizeof(eta));
        snprintf(text, sizeof(text), "Flight %u from %s has departed, %s.",
                 isoms_flight_number(newest.no), newest.sender, eta);
        if (s_ban == NULL || s_ban_left > 0) {
            ui_isoms_banner(newest.no, text, 20);
        }
    } else if (landed == 0 && s_ban != NULL && s_ban_left == 0 && !trip_is(s_ban_no)) {
        ban_close();
    }
    if (any) {
        s_last_no = newest.no;
    }
    s_landed_before = landed;
    s_started = true;
}

static void second_cb(lv_timer_t *t)
{
    (void)t;
    isoms_tick();
    if (s_times_dirty && tilemap_worker_submit(settings_job)) {
        s_times_dirty = false;
    }
    uint32_t gen = isoms_generation();
    bool changed = gen != s_gen_seen;
    if (changed) {
        s_gen_seen = gen;
        on_change();
    }
    ui_trip_tick();
    if (changed || trip_generation() != s_trip_gen || (s_rows_n > 0 && s_rows[0].no == TRIP_FOCUS &&
                                                       time(NULL) % 15 == 0)) {
        s_trip_gen = trip_generation();
        rows_build();             /* a landed focus flight leaves after a while */
        changed = true;
    }
    int minute = (int)(time(NULL) / 15);   /* the rows count in minutes */
    if (changed || (s_rows_n > 0 && minute != s_rows_minute)) {
        s_rows_minute = minute;
        ui_list_refresh();
    }

    /* a selected flight moves, and its screens change when it lands */
    if (changed || time(NULL) % 5 == 0) {
        ui_isoms_refresh();
    }

    if (s_ban != NULL) {
        if (s_ban_left > 0 && --s_ban_left == 0) {
            ban_close();
        } else if (ui_settings_is_open()) {
            lv_obj_add_flag(s_ban, LV_OBJ_FLAG_HIDDEN);   /* it would cover the tabs */
        } else if (lv_obj_has_flag(s_ban, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_clear_flag(s_ban, LV_OBJ_FLAG_HIDDEN);
        } else if (!ui_screen_dark() &&
                   lv_obj_get_index(s_ban) + 1 < lv_obj_get_child_cnt(lv_layer_top())) {
            lv_obj_move_foreground(s_ban);   /* a screensaver opened over it */
        }
    }
}

void ui_isoms_init(void)
{
    isoms_init();
    trip_init();
    isoms_tick();
    lv_timer_create(second_cb, 1000, NULL);
}
