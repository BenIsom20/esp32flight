#include "ui_isoms.h"

#include <math.h>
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
#include "theme.h"
#include "tilemap.h"
#include "tz.h"
#include "ui.h"
#include "ui_settings.h"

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
#define FOOT_H  UISY(124)
#define MAP_W   LV_HOR_RES
#define MAP_H   (LV_VER_RES - HEAD_H - FOOT_H)
#define PATH_PTS 33

/* waiting flights, newest first; refreshed by the one-second timer */
static isoms_flight_t s_wait[24];
static int      s_wait_n;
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
static void eta_text(const isoms_flight_t *f, char *out, size_t n)
{
    int left = isoms_seconds_left(f);
    if (f->state == ISOMS_LANDED) {
        snprintf(out, n, "tap to open");
    } else if (left < 0) {
        snprintf(out, n, "in the air");
    } else if (left < 60) {
        snprintf(out, n, "landing now");
    } else {
        snprintf(out, n, "lands in %d min", (left + 59) / 60);
    }
}

static void when_text(int64_t t, char *out, size_t n)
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
    return s_wait_n < ISOMS_ROWS ? s_wait_n : ISOMS_ROWS;
}

static void font_if_changed(lv_obj_t *l, const lv_font_t *font)
{
    if (lv_obj_get_style_text_font(l, 0) != font) {
        lv_obj_set_style_text_font(l, font, 0);
    }
}

static void color_if_changed(lv_obj_t *l, lv_color_t c)
{
    if (lv_obj_get_style_text_color(l, 0).full != c.full) {
        lv_obj_set_style_text_color(l, c, 0);
    }
}

void ui_isoms_row_fill(int i, lv_obj_t *row)
{
    const isoms_flight_t *f = &s_wait[i];
    char buf[64], eta[32];
    lv_obj_clear_flag(row, LV_OBJ_FLAG_HIDDEN);

    snprintf(buf, sizeof(buf), "Isoms %u", (unsigned)f->no);
    set_text(lv_obj_get_child(row, 0), buf);
    color_if_changed(lv_obj_get_child(row, 0), COL_GOLD);
    set_text(lv_obj_get_child(row, 1), f->state == ISOMS_LANDED ? "LANDED" : "SEALED");
    color_if_changed(lv_obj_get_child(row, 1), f->state == ISOMS_LANDED ? COL_GOLD : COL_DIM);

    eta_text(f, eta, sizeof(eta));
    snprintf(buf, sizeof(buf), "%s  -  %s", f->sender, eta);
    /* the plane rows use an ASCII font, a name may need more */
    font_if_changed(lv_obj_get_child(row, 2), F_14);
    set_text(lv_obj_get_child(row, 2), buf);
    lv_obj_add_flag(lv_obj_get_child(row, 3), LV_OBJ_FLAG_HIDDEN);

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
    font_if_changed(lv_obj_get_child(row, 2),
                    UIFONT(&lv_font_montserrat_12, &lv_font_montserrat_8));
    lv_img_set_zoom(lv_obj_get_child(row, 4), (uint16_t)(256 * UISY(40) / 90));
}

void ui_isoms_row_open(int i)
{
    if (i >= 0 && i < s_wait_n) {
        ui_isoms_open_flight(s_wait[i].no);
    }
}

/* ---------- gold planes on the radar ---------- */

void ui_isoms_draw(lv_obj_t *panel, isoms_place_t place)
{
    static lv_obj_t *img[ISOMS_ROWS];
    for (int i = 0; i < ISOMS_ROWS; i++) {
        double lat, lon;
        float trk;
        int x, y;
        bool show = i < s_wait_n && s_wait[i].state == ISOMS_AIR &&
                    isoms_seconds_left(&s_wait[i]) >= 0 &&
                    isoms_position(&s_wait[i], &lat, &lon, &trk) && place(lat, lon, &x, &y);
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

/* ---------- the overlay: flight, message or logbook ---------- */

static lv_obj_t *s_ov;
static uint32_t  s_ov_no;            /* flight on the flight screen, 0 = another page */
static isoms_state_t s_ov_state;
static lv_obj_t *s_plane, *s_bar, *s_count, *s_note, *s_map_img;
static lv_obj_t *s_line, *s_mark[2], *s_code[2];
static lv_point_t s_path[PATH_PTS];

/* route map behind the flight screen; the buffer lives as long as the screen */
static uint16_t     *s_tiles;
static lv_img_dsc_t  s_tiles_dsc;
static tile_view_t   s_view;
static bool          s_view_ok;
static bool          s_job_busy;
static int           s_map_tries;
static unsigned      s_map_gen;      /* bumped whenever the screen goes away */

static void ov_close(void)
{
    s_map_gen++;
    s_ov_no = 0;
    if (s_ov != NULL) {
        lv_obj_del(s_ov);
        s_ov = NULL;
    }
    s_view_ok = false;
    free(s_tiles);
    s_tiles = NULL;
}

static void ov_close_cb(lv_event_t *e)
{
    (void)e;
    ov_close();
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

static void show_message(uint32_t no)
{
    isoms_flight_t f;
    char *text;
    if (!isoms_open(no) || !isoms_get(no, &f) || (text = isoms_text(no)) == NULL) {
        return;
    }
    char title[48], when[32], sub[80];
    snprintf(title, sizeof(title), "Isoms Flight %u", (unsigned)no);
    when_text(f.dep, when, sizeof(when));
    snprintf(sub, sizeof(sub), "departed %s", when);
    ov_new(title, sub, true);

    lv_obj_t *card = lv_obj_create(s_ov);
    lv_obj_set_size(card, LV_HOR_RES - UISX(28), LV_VER_RES - HEAD_H - UISY(22));
    lv_obj_set_pos(card, UISX(14), HEAD_H + UISY(8));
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
    lv_label_set_text(body, text);
    free(text);
}

static void open_msg_cb(lv_event_t *e)
{
    show_message((uint32_t)(uintptr_t)lv_event_get_user_data(e));
}

/* ---- flight page ---- */

static double merc(double lat)
{
    return log(tan(M_PI / 4.0 + lat * M_PI / 360.0)) * 180.0 / M_PI;
}

/* Position on the flight screen. Without map tiles (no internet, no
 * memory) the route is simply fitted into the empty map area. */
static void project(double lat, double lon, lv_coord_t *x, lv_coord_t *y)
{
    double ola, olo, dla, dlo;
    isoms_route(&ola, &olo, &dla, &dlo);
    lon = geo_lon_unwrap(dlo, lon);
    if (s_view_ok) {
        int xx, yy;
        tilemap_project(&s_view, lat, lon, &xx, &yy);
        *x = (lv_coord_t)xx;
        *y = (lv_coord_t)(yy + HEAD_H);
        return;
    }
    olo = geo_lon_unwrap(dlo, olo);
    double cx = (olo + dlo) / 2, cy = (merc(ola) + merc(dla)) / 2;
    double kx = MAP_W * 0.7 / fmax(fabs(olo - dlo), 0.01);
    double ky = MAP_H * 0.6 / fmax(fabs(merc(ola) - merc(dla)), 0.01);
    double k = fmin(kx, ky);
    *x = (lv_coord_t)(MAP_W / 2 + (lon - cx) * k);
    *y = (lv_coord_t)(HEAD_H + MAP_H / 2 - (merc(lat) - cy) * k);
}

static void place_code(lv_obj_t *l, lv_coord_t x, lv_coord_t y)
{
    lv_obj_update_layout(l);
    lv_coord_t w = lv_obj_get_width(l), h = lv_obj_get_height(l);
    x -= w / 2;
    y += UISY(10);
    if (x < UISX(6)) x = UISX(6);
    if (x > MAP_W - w - UISX(6)) x = MAP_W - w - UISX(6);
    if (y > HEAD_H + MAP_H - h) y -= h + UISY(20);
    lv_obj_set_pos(l, x, y);
}

static void layout_route(void)
{
    double ola, olo, dla, dlo;
    if (!isoms_route(&ola, &olo, &dla, &dlo)) {
        return;
    }
    for (int i = 0; i < PATH_PTS; i++) {
        double lat, lon;
        geo_gc_point(ola, olo, dla, dlo, (double)i / (PATH_PTS - 1), &lat, &lon);
        project(lat, lon, &s_path[i].x, &s_path[i].y);
    }
    lv_line_set_points(s_line, s_path, PATH_PTS);
    for (int i = 0; i < 2; i++) {
        lv_point_t p = s_path[i == 0 ? 0 : PATH_PTS - 1];
        lv_obj_set_pos(s_mark[i], p.x - 6, p.y - 6);
        place_code(s_code[i], p.x, p.y);
    }
}

/* runs in the tile worker */
static void map_job(void)
{
    unsigned gen = 0;
    double ola = 0, olo = 0, dla = 0, dlo = 0;
    bool go = false;
    if (lvgl_port_lock(-1)) {
        gen = s_map_gen;
        go = s_ov != NULL && s_ov_no != 0 && isoms_route(&ola, &olo, &dla, &dlo);
        lvgl_port_unlock();
    }
    uint16_t *px = NULL;
    tile_view_t view;
    bool ok = false;
    if (go) {
        olo = geo_lon_unwrap(dlo, olo);
        double mlat = fabs(ola - dla) * 0.2 + 0.4, mlon = fabs(olo - dlo) * 0.15 + 0.8;
        px = heap_caps_malloc((size_t)MAP_W * MAP_H * 2, MALLOC_CAP_SPIRAM);
        ok = px != NULL && tilemap_render(px, MAP_W, MAP_H, fmin(ola, dla) - mlat,
                                          fmax(ola, dla) + mlat, fmin(olo, dlo) - mlon,
                                          fmax(olo, dlo) + mlon, &view);
    }
    if (lvgl_port_lock(-1)) {
        if (ok && gen == s_map_gen && s_map_img != NULL) {
            s_tiles = px;
            px = NULL;
            s_view = view;
            s_view_ok = true;
            s_tiles_dsc.header.always_zero = 0;
            s_tiles_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
            s_tiles_dsc.header.w = MAP_W;
            s_tiles_dsc.header.h = MAP_H;
            s_tiles_dsc.data = (const uint8_t *)s_tiles;
            s_tiles_dsc.data_size = (uint32_t)MAP_W * MAP_H * 2;
            lv_img_set_src(s_map_img, &s_tiles_dsc);
            layout_route();
        }
        s_job_busy = false;
        lvgl_port_unlock();
    }
    free(px);
}

/* countdown, bar and plane; once a second */
static void update_flight(const isoms_flight_t *f)
{
    int left = isoms_seconds_left(f);
    char buf[32];
    if (f->state != ISOMS_AIR) {
        strlcpy(buf, "LANDED", sizeof(buf));
    } else if (left < 0) {
        strlcpy(buf, "--:--", sizeof(buf));
    } else {
        snprintf(buf, sizeof(buf), "%d:%02d", left / 60, left % 60);
    }
    set_text(s_count, buf);
    lv_bar_set_value(s_bar, (int)(isoms_progress(f) * 1000.0f), LV_ANIM_OFF);

    double lat, lon;
    float trk;
    if (isoms_position(f, &lat, &lon, &trk)) {
        lv_coord_t x, y;
        project(lat, lon, &x, &y);
        if (lv_obj_get_style_x(s_plane, 0) != x - 14 || lv_obj_get_style_y(s_plane, 0) != y - 14) {
            lv_obj_set_pos(s_plane, x - 14, y - 14);
        }
        lv_img_set_angle(s_plane, (int16_t)(trk * 10));
        lv_obj_clear_flag(s_plane, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_isoms_open_flight(uint32_t no)
{
    isoms_flight_t f;
    if (!isoms_get(no, &f)) {
        return;
    }
    if (f.state == ISOMS_OPENED) {
        show_message(no);
        return;
    }
    char buf[96];
    snprintf(buf, sizeof(buf), "Isoms Flight %u", (unsigned)no);
    ov_new(buf, "The Isoms airline", true);
    s_ov_no = no;
    s_ov_state = f.state;

    double ola, olo, dla, dlo;
    bool have_route = isoms_route(&ola, &olo, &dla, &dlo);

    lv_obj_t *sea = lv_obj_create(s_ov);
    lv_obj_set_size(sea, MAP_W, MAP_H);
    lv_obj_set_pos(sea, 0, HEAD_H);
    lv_obj_set_style_bg_color(sea, COL_PANEL, 0);
    plain(sea);
    s_map_img = lv_img_create(s_ov);
    lv_obj_set_pos(s_map_img, 0, HEAD_H);

    s_line = lv_line_create(s_ov);
    lv_obj_set_style_line_width(s_line, 3, 0);
    lv_obj_set_style_line_color(s_line, COL_GOLD, 0);
    lv_obj_set_style_line_opa(s_line, LV_OPA_70, 0);
    lv_obj_set_style_line_rounded(s_line, true, 0);
    const char *ends[2] = { ISOMS_ORIGIN, isoms_home_name() };
    for (int i = 0; i < 2; i++) {
        s_mark[i] = lv_obj_create(s_ov);
        plain(s_mark[i]);
        lv_obj_set_size(s_mark[i], 12, 12);
        lv_obj_set_style_radius(s_mark[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_mark[i], COL_GOLD, 0);
        lv_obj_set_style_border_width(s_mark[i], 2, 0);
        lv_obj_set_style_border_color(s_mark[i], COL_BG, 0);
        s_code[i] = label(s_ov, F_14, COL_TEXT, ends[i]);
        lv_obj_set_style_bg_color(s_code[i], COL_BG, 0);
        lv_obj_set_style_bg_opa(s_code[i], LV_OPA_70, 0);
        lv_obj_set_style_pad_hor(s_code[i], UISX(6), 0);
    }
    s_plane = lv_img_create(s_ov);
    lv_img_set_src(s_plane, &img_plane);
    lv_obj_set_style_img_recolor(s_plane, COL_GOLD, 0);
    lv_obj_set_style_img_recolor_opa(s_plane, LV_OPA_COVER, 0);
    lv_img_set_zoom(s_plane, UIZOOM(450));
    lv_obj_add_flag(s_plane, LV_OBJ_FLAG_HIDDEN);
    if (have_route) {
        layout_route();
        lv_obj_t *cr = label(s_ov, F_14, lv_color_hex(0x9a9a9a), tilemap_source_credit());
        lv_obj_align(cr, LV_ALIGN_BOTTOM_RIGHT, -UISX(8), -FOOT_H);
    } else {
        lv_obj_add_flag(s_line, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < 2; i++) {
            lv_obj_add_flag(s_mark[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_code[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    lv_obj_t *foot = lv_obj_create(s_ov);
    lv_obj_set_size(foot, LV_HOR_RES, FOOT_H);
    lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(foot, COL_BG, 0);
    plain(foot);
    snprintf(buf, sizeof(buf), "From %s", f.sender);
    lv_obj_set_pos(label(foot, F_20, COL_TEXT, buf), UISX(18), UISY(12));
    snprintf(buf, sizeof(buf), "%s " LV_SYMBOL_RIGHT " %s", ISOMS_ORIGIN, isoms_home_name());
    lv_obj_t *rt = label(foot, F_16, COL_DIM, buf);
    lv_obj_set_pos(rt, UISX(18), UISY(42));
    lv_obj_set_width(rt, UISX(430));
    lv_label_set_long_mode(rt, LV_LABEL_LONG_DOT);

    s_bar = lv_bar_create(foot);
    lv_obj_set_size(s_bar, UISX(430), UISY(12));
    lv_obj_set_pos(s_bar, UISX(18), UISY(84));
    lv_bar_set_range(s_bar, 0, 1000);
    lv_obj_set_style_bg_color(s_bar, COL_ROW, 0);
    lv_obj_set_style_bg_color(s_bar, COL_GOLD, LV_PART_INDICATOR);

    s_count = label(foot, F_BIG, COL_GOLD, "");
    s_note = label(foot, F_14, COL_DIM, LV_SYMBOL_ENVELOPE "  Sealed until landing");
    if (f.state == ISOMS_LANDED) {
        lv_obj_align(s_count, LV_ALIGN_TOP_RIGHT, -UISX(98), UISY(8));
        lv_obj_add_flag(s_note, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *b = button(foot, LV_SYMBOL_ENVELOPE "  Open message", F_20, COL_GOLD, COL_INK,
                             open_msg_cb, (void *)(uintptr_t)no);
        lv_obj_set_size(b, UISX(290), UISY(62));
        lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, -UISX(18), -UISY(12));
    } else {
        lv_obj_align(s_count, LV_ALIGN_TOP_RIGHT, -UISX(98), UISY(26));
        lv_obj_align(s_note, LV_ALIGN_TOP_RIGHT, -UISX(60), UISY(76));
    }
    update_flight(&f);
    s_map_tries = 0;
}

/* ---- logbook page ---- */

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
        snprintf(buf, sizeof(buf), "Isoms %u", (unsigned)f->no);
        lv_obj_align(label(row, F_20, waiting ? COL_GOLD : COL_TEXT, buf),
                     LV_ALIGN_LEFT_MID, UISX(14), 0);
        lv_obj_align(label(row, F_20, COL_TEXT, f->sender), LV_ALIGN_LEFT_MID, UISX(170), 0);
        when_text(f->dep, buf, sizeof(buf));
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

static void ban_show(uint32_t no, const char *text, int seconds)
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
                     (unsigned)s_wait[land].no, s_wait[land].sender);
        } else {
            snprintf(text, sizeof(text), "%d Isoms flights have landed. Tap to open.", landed);
        }
        ban_show(s_wait[land].no, text, 0);
    } else if (s_started && any && newest.no > s_last_no && newest.state == ISOMS_AIR) {
        char eta[32];
        eta_text(&newest, eta, sizeof(eta));
        snprintf(text, sizeof(text), "Flight %u from %s has departed, %s.", (unsigned)newest.no,
                 newest.sender, eta);
        if (s_ban == NULL || s_ban_left > 0) {
            ban_show(newest.no, text, 20);
        }
    } else if (landed == 0 && s_ban != NULL && s_ban_left == 0) {
        ban_close();
    }
    if (any) {
        s_last_no = newest.no;
    }
    s_landed_before = landed;
    s_started = true;

    isoms_flight_t f;
    if (s_ov_no != 0 && isoms_get(s_ov_no, &f) && f.state != s_ov_state) {
        ui_isoms_open_flight(s_ov_no);   /* it landed: show the button */
    }
}

static void second_cb(lv_timer_t *t)
{
    (void)t;
    isoms_tick();
    uint32_t gen = isoms_generation();
    bool changed = gen != s_gen_seen;
    if (changed) {
        s_gen_seen = gen;
        on_change();
    }
    int minute = (int)(time(NULL) / 15);   /* the rows count in minutes */
    if (changed || (s_wait_n > 0 && minute != s_rows_minute)) {
        s_rows_minute = minute;
        ui_list_refresh();
    }

    isoms_flight_t f;
    if (s_ov_no != 0 && isoms_get(s_ov_no, &f)) {
        update_flight(&f);
        /* the map comes from the worker; a failed try is repeated calmly */
        if (!s_view_ok && !s_job_busy && s_map_tries < 120 && s_map_tries++ % 30 == 0) {
            s_job_busy = tilemap_worker_submit(map_job);
        }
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
    isoms_tick();
    lv_timer_create(second_cb, 1000, NULL);
}
