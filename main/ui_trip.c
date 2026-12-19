#include "ui_trip.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "clock_fmt.h"
#include "fonts.h"
#include "theme.h"
#include "trip.h"
#include "tz.h"
#include "ui.h"
#include "ui_isoms.h"
#include "ui_scale.h"

LV_IMG_DECLARE(img_isoms);

#define COL_BG    (app_theme()->bg)
#define COL_PANEL (app_theme()->panel)
#define COL_ROW   (app_theme()->row)
#define COL_TEXT  (app_theme()->text)
#define COL_DIM   (app_theme()->dim)
#define COL_GOLD  lv_color_hex(0xffd166)
#define COL_INK   lv_color_hex(0x2a1d00)

#define F_BIG   UIFONT(&lv_font_montserrat_32, &lv_font_montserrat_16)
#define F_TITLE UIFONT(&lv_font_montserrat_24, &lv_font_montserrat_14)
#define F_20    UIFONT(&font_pl_20, &font_pl_12)
#define F_16    UIFONT(&font_pl_16, &font_pl_10)
#define F_14    UIFONT(&font_pl_14, &font_pl_8)

static lv_obj_t *s_btn;
static lv_obj_t *s_page, *s_kb, *s_f_left, *s_f_bar, *s_c_msg;
static lv_obj_t *s_time_lbl, *s_take, *s_flash;
static lv_obj_t *s_amb_cd, *s_amb_clock, *s_amb_wx;   /* on the screensaver */
static lv_obj_t *s_cd_left[TRIP_CD_MAX];   /* time left on each board row */
static uint32_t  s_cd_no[TRIP_CD_MAX];
static lv_timer_t *s_flash_t;
static uint32_t  s_take_no;      /* the trip s_take is for */
static uint32_t  s_page_gen;
static bool      s_cd_form;      /* the countdown card shows the form for a new one */

/* what she is choosing; kept while the page is built anew */
static int  s_focus_min = 25;
static lv_calendar_date_t s_day;
static int  s_minute = 9 * 60;
static char s_reason[TRIP_REASON_MAX];

/* ---------- small helpers ---------- */

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t c, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_text(l, text);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, bool gold, lv_event_cb_t cb,
                        intptr_t arg, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_style_bg_color(b, gold ? COL_GOLD : COL_ROW, 0);
    lv_obj_set_style_radius(b, UISY(10), 0);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)arg);
    lv_obj_center(label(b, F_16, gold ? COL_INK : COL_TEXT, text));
    return b;
}

static void set_text(lv_obj_t *l, const char *text)
{
    if (l != NULL && strcmp(lv_label_get_text(l), text) != 0) {
        lv_label_set_text(l, text);
    }
}

static int64_t now_s(void)
{
    time_t t = time(NULL);
    return t > 1600000000 ? (int64_t)t : 0;
}

static int tz_off(void)
{
    return tz_home_known() ? tz_home_offset() : 0;
}

static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static void left_text(int left, char *out, size_t n)
{
    if (left >= 86400) {
        snprintf(out, n, "%d d %d h %d min", left / 86400, left / 3600 % 24, left / 60 % 60);
    } else if (left >= 3600) {
        snprintf(out, n, "%d h %02d min", left / 3600, left / 60 % 60);
    } else {
        snprintf(out, n, "%d:%02d", left / 60, left % 60);
    }
}

static lv_obj_t *card(lv_coord_t x, lv_coord_t w, const char *title)
{
    lv_obj_t *c = lv_obj_create(s_page);
    lv_obj_set_pos(c, x, UISY(60));
    lv_obj_set_size(c, w, LV_VER_RES - UISY(72));
    lv_obj_set_style_bg_color(c, COL_PANEL, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_radius(c, UISY(14), 0);
    lv_obj_set_style_pad_all(c, UISY(12), 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    label(c, F_20, COL_GOLD, title);
    return c;
}

static lv_obj_t *bar(lv_obj_t *parent, lv_coord_t y)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_size(b, LV_PCT(100), UISY(14));
    lv_obj_set_pos(b, 0, y);
    lv_bar_set_range(b, 0, 1000);
    lv_obj_set_style_bg_color(b, COL_ROW, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, COL_GOLD, LV_PART_INDICATOR);
    return b;
}

/* ---------- the page ---------- */

static void build(void);

static void close_cb(lv_event_t *e)
{
    (void)e;
    if (s_page != NULL) {
        lv_obj_del_async(s_page);      /* from the events of its own buttons */
        s_page = s_kb = s_f_left = s_f_bar = s_c_msg = s_time_lbl = NULL;
        memset(s_cd_left, 0, sizeof(s_cd_left));
    }
}

static void focus_cb(lv_event_t *e)
{
    int v = (int)(intptr_t)lv_event_get_user_data(e);
    if (v == 0) {
        trip_focus_start(s_focus_min);
        isoms_flight_t f;
        if (!trip_get(TRIP_FOCUS, &f)) {
            ui_toast("The clock is not set yet");
        }
    } else if (v == -1) {
        trip_focus_stop();
    } else {
        s_focus_min = v > 1000 ? v - 1000 : s_focus_min + (v == 1 ? 5 : -5);
        s_focus_min = s_focus_min < 5 ? 5 : s_focus_min > 240 ? 240 : s_focus_min;
    }
    build();
}

static void time_label(void)
{
    char buf[16];
    clock_fmt(buf, sizeof(buf), s_minute / 60, s_minute % 60);
    set_text(s_time_lbl, buf);
}

static void time_cb(lv_event_t *e)
{
    s_minute = (s_minute + (int)(intptr_t)lv_event_get_user_data(e) + 1440) % 1440;
    time_label();
}

static void cal_cb(lv_event_t *e)
{
    lv_obj_t *cal = lv_event_get_current_target(e);
    lv_calendar_date_t d;
    if (lv_calendar_get_pressed_date(cal, &d) == LV_RES_OK) {
        s_day = d;
        lv_calendar_set_highlighted_dates(cal, &s_day, 1);
    }
}

static void kb_close(void)
{
    if (s_kb != NULL) {
        lv_obj_del_async(s_kb);
        s_kb = NULL;
    }
}

static void kb_cb(lv_event_t *e)
{
    (void)e;
    kb_close();
}

static void ta_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        strlcpy(s_reason, lv_textarea_get_text(ta), sizeof(s_reason));
        return;
    }
    if (s_kb == NULL) {
        s_kb = lv_keyboard_create(s_page);
        lv_obj_set_size(s_kb, LV_HOR_RES, LV_VER_RES / 2);
        lv_obj_align(s_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_event_cb(s_kb, kb_cb, LV_EVENT_READY, NULL);
        lv_obj_add_event_cb(s_kb, kb_cb, LV_EVENT_CANCEL, NULL);
    }
    lv_keyboard_set_textarea(s_kb, ta);
}

static void cd_cb(lv_event_t *e)
{
    int64_t at = (days_from_civil(s_day.year, s_day.month, s_day.day) * 86400 +
                  s_minute * 60) - tz_off();
    (void)e;
    if (s_reason[0] == '\0') {
        set_text(s_c_msg, "Write what it counts down to.");
    } else if (!trip_cd_add(at, s_reason)) {
        set_text(s_c_msg, now_s() == 0 ? "The clock is not set yet."
                                       : "Pick a day and time in the future.");
    } else {
        s_reason[0] = '\0';
        s_cd_form = false;
        kb_close();
        build();
    }
}

static void cd_stop_cb(lv_event_t *e)
{
    trip_cd_stop((uint32_t)(uintptr_t)lv_event_get_user_data(e));
    build();
}

static void cd_form_cb(lv_event_t *e)
{
    s_cd_form = lv_event_get_user_data(e) != NULL;
    kb_close();
    build();
}

static void build_focus(lv_obj_t *c)
{
    isoms_flight_t f;
    char buf[64];
    s_f_left = s_f_bar = NULL;
    if (trip_get(TRIP_FOCUS, &f)) {
        snprintf(buf, sizeof(buf), "Isoms %u, a loop over home", isoms_flight_number(TRIP_FOCUS));
        lv_obj_set_pos(label(c, F_16, COL_TEXT, buf), 0, UISY(34));
        s_f_left = label(c, F_BIG, COL_TEXT, "");
        lv_obj_align(s_f_left, LV_ALIGN_TOP_MID, 0, UISY(90));
        s_f_bar = bar(c, UISY(150));
        char when[32];
        ui_isoms_when(f.dep + f.dur_s, when, sizeof(when));
        snprintf(buf, sizeof(buf), "Lands %s", when);
        lv_obj_set_pos(label(c, F_14, COL_DIM, buf), 0, UISY(176));
        button(c, f.state == ISOMS_AIR ? "End session" : "Done", false, focus_cb, -1, 0,
               UISY(320), LV_PCT(100), UISY(52));
        return;
    }
    lv_obj_t *d = label(c, F_14, COL_DIM,
                        "Study while a plane flies a loop over home. When it lands, take a break.");
    lv_obj_set_width(d, LV_PCT(100));
    lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(d, 0, UISY(32));
    snprintf(buf, sizeof(buf), "%d min", s_focus_min);
    lv_obj_align(label(c, F_BIG, COL_TEXT, buf), LV_ALIGN_TOP_MID, 0, UISY(112));
    button(c, LV_SYMBOL_MINUS, false, focus_cb, 2, 0, UISY(104), UISX(52), UISY(48));
    lv_obj_align(button(c, LV_SYMBOL_PLUS, false, focus_cb, 1, 0, 0, UISX(52), UISY(48)),
                 LV_ALIGN_TOP_RIGHT, 0, UISY(104));
    static const int k_pre[3] = { 25, 50, 90 };
    for (int i = 0; i < 3; i++) {
        snprintf(buf, sizeof(buf), "%d", k_pre[i]);
        button(c, buf, false, focus_cb, 1000 + k_pre[i], i * UISX(94), UISY(180), UISX(82),
               UISY(44));
    }
    button(c, LV_SYMBOL_UPLOAD "  Depart", true, focus_cb, 0, 0, UISY(320), LV_PCT(100),
           UISY(52));
}

static int text_height(const char *text, const lv_font_t *font, int w)
{
    lv_point_t sz;
    lv_txt_get_size(&sz, text, font, 0, 0, w, LV_TEXT_FLAG_NONE);
    return sz.y;
}

/* the departure board: every countdown, soonest first. The reason has two
 * lines, enough for all of it. */
static void build_board(lv_obj_t *c, const uint32_t *no, int n)
{
    char buf[96], when[32];
    const int w = UISX(376), two = 2 * lv_font_get_line_height(F_16);
    const int line_y = two + UISY(2), row_h = line_y + lv_font_get_line_height(F_16) + UISY(10);
    for (int i = 0; i < n; i++) {
        lv_obj_t *row = lv_obj_create(c);
        lv_obj_set_pos(row, 0, UISY(36) + i * (row_h + UISY(5)));
        lv_obj_set_size(row, LV_PCT(100), row_h);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x10141c), 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, UISY(8), 0);
        lv_obj_set_style_pad_hor(row, UISY(8), 0);
        lv_obj_set_style_pad_ver(row, UISY(5), 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        const char *reason = trip_cd_reason(no[i]);
        const lv_font_t *font = text_height(reason, F_16, w) > two ? F_14 : F_16;
        int h = text_height(reason, font, w);
        h = h > two ? two : h;                  /* only for a reason of nothing but Ws */
        lv_obj_t *r = label(row, font, COL_GOLD, reason);
        lv_label_set_long_mode(r, LV_LABEL_LONG_DOT);
        lv_obj_set_size(r, w, h);
        lv_obj_set_pos(r, 0, (two - h) / 2);
        ui_isoms_when(trip_cd_at(no[i]), when, sizeof(when));
        snprintf(buf, sizeof(buf), "ISM%u, %s", isoms_flight_number(no[i]), when);
        lv_obj_set_pos(label(row, F_14, lv_color_hex(0xb8c0cc), buf), 0, line_y + UISY(1));
        s_cd_left[i] = label(row, F_16, lv_color_hex(0xffffff), "");
        lv_obj_align(s_cd_left[i], LV_ALIGN_TOP_RIGHT, -UISX(48), line_y);
        s_cd_no[i] = no[i];
        lv_obj_t *x_btn = button(row, LV_SYMBOL_CLOSE, false, cd_stop_cb, (intptr_t)no[i], 0, 0,
                                 UISX(40), UISY(40));
        lv_obj_align(x_btn, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (n < TRIP_CD_MAX) {
        button(c, LV_SYMBOL_PLUS "  New countdown", true, cd_form_cb, 1, 0, UISY(320),
               LV_PCT(100), UISY(52));
    } else {
        lv_obj_t *full = label(c, F_14, COL_DIM, "Four at most: cancel one for a new one");
        lv_obj_align(full, LV_ALIGN_TOP_RIGHT, 0, UISY(4));
    }
}

static void build_cd(lv_obj_t *c)
{
    uint32_t no[TRIP_CD_MAX];
    int n = trip_cd_list(no, TRIP_CD_MAX);
    s_c_msg = s_time_lbl = NULL;
    memset(s_cd_left, 0, sizeof(s_cd_left));
    if (n == 0) {
        s_cd_form = false;
    }
    if (n > 0 && !s_cd_form) {
        build_board(c, no, n);
        return;
    }
    if (n > 0) {
        lv_obj_align(button(c, "Back", false, cd_form_cb, 0, 0, 0, UISX(90), UISY(36)),
                     LV_ALIGN_TOP_RIGHT, 0, -UISY(4));
    }
    lv_obj_t *ta = lv_textarea_create(c);
    lv_obj_set_pos(ta, 0, UISY(36));
    lv_obj_set_size(ta, LV_PCT(100), UISY(44));
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, TRIP_REASON_MAX - 1);
    lv_textarea_set_placeholder_text(ta, "What is it counting down to?");
    lv_obj_set_style_text_font(ta, F_16, 0);
    lv_textarea_set_text(ta, s_reason);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_VALUE_CHANGED, NULL);

    int64_t now = now_s();
    time_t l = (time_t)(now != 0 ? now : 1767225600) + tz_off();
    struct tm tm;
    gmtime_r(&l, &tm);
    if (s_day.year == 0) {
        s_day.year = (uint16_t)(tm.tm_year + 1900);
        s_day.month = (int8_t)(tm.tm_mon + 1);
        s_day.day = (int8_t)tm.tm_mday;
    }
    lv_obj_t *cal = lv_calendar_create(c);
    lv_obj_set_pos(cal, 0, UISY(84));
    lv_obj_set_size(cal, UISX(270), UISY(290));
    lv_calendar_set_today_date(cal, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    lv_calendar_set_showed_date(cal, s_day.year, s_day.month);
    lv_calendar_set_highlighted_dates(cal, &s_day, 1);
    lv_calendar_header_arrow_create(cal);
    lv_obj_add_event_cb(cal, cal_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_coord_t x = UISX(282), w = UISX(70);
    s_time_lbl = label(c, F_TITLE, COL_TEXT, "");
    lv_obj_set_pos(s_time_lbl, x, UISY(96));
    time_label();
    button(c, "-1 h", false, time_cb, -60, x, UISY(140), w, UISY(44));
    button(c, "+1 h", false, time_cb, 60, x + w + UISX(8), UISY(140), w, UISY(44));
    button(c, "-15", false, time_cb, -15, x, UISY(192), w, UISY(44));
    button(c, "+15", false, time_cb, 15, x + w + UISX(8), UISY(192), w, UISY(44));
    s_c_msg = label(c, F_14, COL_GOLD, "");
    lv_obj_set_width(s_c_msg, 2 * w + UISX(8));
    lv_label_set_long_mode(s_c_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_c_msg, x, UISY(246));
    button(c, LV_SYMBOL_DOWNLOAD "  Set", true, cd_cb, 0, x, UISY(320), 2 * w + UISX(8),
           UISY(52));
}

static void build(void)
{
    if (s_page != NULL) {
        lv_obj_del_async(s_page);
        s_kb = NULL;
    }
    s_page_gen = trip_generation();
    s_page = lv_obj_create(lv_scr_act());
    lv_obj_set_size(s_page, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(s_page, 0, 0);
    lv_obj_set_style_bg_color(s_page, COL_BG, 0);
    lv_obj_set_style_border_width(s_page, 0, 0);
    lv_obj_set_style_radius(s_page, 0, 0);
    lv_obj_set_style_pad_all(s_page, 0, 0);
    lv_obj_clear_flag(s_page, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_set_pos(label(s_page, F_TITLE, COL_GOLD, "Isoms timers"), UISX(16), UISY(14));
    lv_obj_t *x = button(s_page, LV_SYMBOL_CLOSE, false, close_cb, 0, 0, 0, UISX(52), UISY(40));
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, -UISX(12), UISY(8));

    build_focus(card(UISX(12), UISX(300), "Focus flight"));
    build_cd(card(UISX(324), UISX(464), "Countdowns"));
    ui_trip_tick();
}

void ui_trip_open(void)
{
    ui_input_action("wake");
    build();
}

static void btn_cb(lv_event_t *e)
{
    (void)e;
    ui_trip_open();
}

void ui_trip_button(lv_obj_t *header, lv_coord_t x)
{
    s_btn = lv_btn_create(header);
    lv_obj_set_size(s_btn, UISX(46), UISY(36));
    lv_obj_align(s_btn, LV_ALIGN_RIGHT_MID, x, 0);
    lv_obj_set_style_bg_color(s_btn, COL_ROW, 0);
    lv_obj_add_event_cb(s_btn, btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(label(s_btn, UIFONT(&lv_font_montserrat_16, &lv_font_montserrat_10), COL_TEXT,
                        LV_SYMBOL_BELL));
}

/* ---------- a timer ends: the whole screen flashes, then stays until a tap ---------- */

#define FLASH_TOGGLES 60               /* half a second each: 30 s of flashing */

static void flash_cb(lv_timer_t *t)
{
    int n = (int)(intptr_t)t->user_data + 1;
    t->user_data = (void *)(intptr_t)n;
    if (n >= FLASH_TOGGLES) {          /* settle on the message */
        lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
        lv_timer_del(t);
        s_flash_t = NULL;
    } else if (n % 2) {
        lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
    }
}

static void take_close(void)
{
    if (s_flash_t != NULL) {
        lv_timer_del(s_flash_t);
        s_flash_t = NULL;
    }
    if (s_take != NULL) {
        lv_obj_del_async(s_take);
        s_take = s_flash = NULL;
    }
}

static void take_cb(lv_event_t *e)
{
    (void)e;
    uint32_t no = s_take_no;
    take_close();
    if (trip_is_cd(no)) {
        trip_cd_stop(no);
    }
}

static void take_show(uint32_t no)
{
    char buf[96];
    take_close();
    s_take_no = no;
    s_take = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_take, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(s_take, 0, 0);
    lv_obj_set_style_bg_color(s_take, COL_BG, 0);
    lv_obj_set_style_border_color(s_take, COL_GOLD, 0);
    lv_obj_set_style_border_width(s_take, UISY(6), 0);
    lv_obj_set_style_radius(s_take, 0, 0);
    lv_obj_clear_flag(s_take, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_take, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_take, take_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *logo = lv_img_create(s_take);
    lv_img_set_src(logo, &img_isoms);
    lv_img_set_zoom(logo, (uint16_t)(512 * UISY(40) / 40));
    lv_obj_align(logo, LV_ALIGN_TOP_MID, 0, UISY(50));
    double a, b, x, y;
    const char *from = "", *to = "";
    trip_ends(no, &a, &b, &x, &y, NULL, &from, NULL, &to);
    if (trip_is_cd(no)) {
        snprintf(buf, sizeof(buf), "Isoms %u from %s has landed in %s",
                 isoms_flight_number(no), from, to);
    } else {
        snprintf(buf, sizeof(buf), "Isoms %u is back home in %s", isoms_flight_number(no), to);
    }
    lv_obj_align(label(s_take, F_20, COL_GOLD, buf), LV_ALIGN_TOP_MID, 0, UISY(120));
    lv_obj_t *r = label(s_take, F_BIG, COL_TEXT,
                        trip_is_cd(no) ? trip_cd_reason(no) : "Time for a break!");
    lv_obj_set_width(r, LV_HOR_RES - UISX(80));
    lv_label_set_long_mode(r, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(r, LV_ALIGN_CENTER, 0, UISY(30));
    lv_obj_align(label(s_take, F_16, COL_DIM, "Tap anywhere to close"), LV_ALIGN_BOTTOM_MID, 0,
                 -UISY(24));

    /* a gold sheet over it all, blinking; taps fall through to s_take */
    s_flash = lv_obj_create(s_take);
    lv_obj_remove_style_all(s_flash);
    lv_obj_set_size(s_flash, LV_HOR_RES, LV_VER_RES);
    lv_obj_align(s_flash, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_flash, COL_GOLD, 0);
    lv_obj_set_style_bg_opa(s_flash, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_flash, LV_OBJ_FLAG_CLICKABLE);
    s_flash_t = lv_timer_create(flash_cb, 500, NULL);
}

/* ---------- the countdown on the screensaver, beside its clock ---------- */

/* The time left, and under it all of the reason, in what the clock and the
 * weather leave free. Only touches what changed. */
static void amb_layout(const char *left, const char *reason)
{
    const lv_font_t *font = F_16;
    const int gap = UISX(8), pad = 2 * UISY(6);
    lv_obj_t *t = lv_obj_get_child(s_amb_cd, 0), *r = lv_obj_get_child(s_amb_cd, 1);
    lv_obj_update_layout(s_amb_cd);
    int x = lv_obj_get_x2(s_amb_clock) + gap, y = lv_obj_get_y(s_amb_clock);
    int w = lv_obj_get_x(s_amb_wx) - gap - x - pad;
    if (w < UISX(200)) {               /* a long weather text: under the clock */
        x = lv_obj_get_x(s_amb_clock);
        y = lv_obj_get_y2(s_amb_clock) + gap;
        w = UISX(360);
    }
    lv_point_t a, b;
    lv_txt_get_size(&a, left, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_txt_get_size(&b, reason, font, 0, 0, w, LV_TEXT_FLAG_NONE);
    w = (a.x > b.x ? a.x : b.x) + 1;
    set_text(t, left);
    set_text(r, reason);
    if (lv_obj_get_width(r) != w) {
        lv_obj_set_width(r, w);
    }
    if (lv_obj_get_x(s_amb_cd) != x || lv_obj_get_y(s_amb_cd) != y ||
        lv_obj_get_width(s_amb_cd) != w + pad || lv_obj_get_height(s_amb_cd) != a.y + b.y + pad) {
        lv_obj_set_pos(s_amb_cd, x, y);
        lv_obj_set_size(s_amb_cd, w + pad, a.y + b.y + pad);
    }
}

void ui_trip_ambient(lv_obj_t *parent, lv_obj_t *clock, lv_obj_t *weather)
{
    s_amb_cd = NULL;                   /* the old one died with its screensaver */
    s_amb_clock = clock;
    s_amb_wx = weather;
    if (parent == NULL) {
        return;
    }
    s_amb_cd = lv_obj_create(parent);
    lv_obj_remove_style_all(s_amb_cd);
    lv_obj_clear_flag(s_amb_cd, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    label(s_amb_cd, F_16, COL_GOLD, "");
    lv_obj_t *r = label(s_amb_cd, F_16, lv_color_hex(0xffffff), "");
    lv_label_set_long_mode(r, LV_LABEL_LONG_WRAP);
    lv_obj_set_y(r, lv_font_get_line_height(F_16));
    lv_obj_set_style_bg_color(s_amb_cd, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_amb_cd, LV_OPA_40, 0);
    lv_obj_set_style_pad_all(s_amb_cd, UISY(6), 0);
    lv_obj_add_flag(s_amb_cd, LV_OBJ_FLAG_HIDDEN);
    ui_trip_tick();
}

/* ---------- every second ---------- */

void ui_trip_tick(void)
{
    static isoms_state_t s_focus_was = (isoms_state_t)-1;
    isoms_flight_t f;
    bool focus = trip_get(TRIP_FOCUS, &f);
    char buf[96];

    /* a focus session ends */
    isoms_state_t st = focus ? f.state : (isoms_state_t)-1;
    if (st == ISOMS_LANDED && s_focus_was == ISOMS_AIR) {
        ui_input_action("wake");
        take_show(TRIP_FOCUS);
    }
    s_focus_was = st;
    if (s_f_left != NULL && focus) {
        int left = isoms_seconds_left(&f);
        if (f.state == ISOMS_LANDED) {
            strlcpy(buf, "Landed", sizeof(buf));
        } else {
            left_text(left < 0 ? 0 : left, buf, sizeof(buf));
        }
        set_text(s_f_left, buf);
        lv_bar_set_value(s_f_bar, (int32_t)(isoms_progress(&f) * 1000), LV_ANIM_OFF);
    }

    /* the countdowns: one that lands takes over the screen */
    uint32_t cds[TRIP_CD_MAX];
    int n = trip_cd_list(cds, TRIP_CD_MAX);
    isoms_flight_t c;
    for (int i = 0; i < n; i++) {
        if (trip_get(cds[i], &c) && c.state == ISOMS_LANDED) {
            if (s_take == NULL || !trip_is_cd(s_take_no)) {
                take_show(cds[i]);
            }
            ui_isoms_banner_close();
            break;
        }
    }
    if (s_take != NULL) {
        ui_input_action("wake");       /* no screensaver, no dark screen */
        if (lv_obj_get_index(s_take) + 1 < (int32_t)lv_obj_get_child_cnt(lv_layer_top())) {
            lv_obj_move_foreground(s_take);
        }
    }
    if (s_amb_cd != NULL) {           /* the soonest beside the screensaver clock */
        bool show = n > 0 && trip_get(cds[0], &c) && c.state != ISOMS_LANDED;
        if (show) {
            int left = isoms_seconds_left(&c);
            left_text(left < 0 ? 0 : left, buf, sizeof(buf));
            amb_layout(buf, trip_cd_reason(cds[0]));
            lv_obj_clear_flag(s_amb_cd, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_amb_cd, LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (int i = 0; i < TRIP_CD_MAX; i++) {
        if (s_cd_left[i] != NULL && trip_get(s_cd_no[i], &c)) {
            int left = isoms_seconds_left(&c);
            left_text(left < 0 ? 0 : left, buf, sizeof(buf));
            set_text(s_cd_left[i], c.state == ISOMS_LANDED ? "Landed" : buf);
        }
    }
    bool cd = n > 0;

    if (s_btn != NULL) {
        lv_color_t want = focus || cd ? COL_GOLD : COL_ROW;
        if (lv_obj_get_style_bg_color(s_btn, 0).full != want.full) {
            lv_obj_set_style_bg_color(s_btn, want, 0);
            lv_obj_set_style_text_color(lv_obj_get_child(s_btn, 0),
                                        focus || cd ? COL_INK : COL_TEXT, 0);
        }
    }
    if (s_page != NULL && s_kb == NULL && trip_generation() != s_page_gen) {
        build();                       /* the focus flight left the list, or such */
    }
}
