#include "ui_slides.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "fonts.h"
#include "jpeg_dec.h"
#include "lvgl_port.h"
#include "theme.h"
#include "tilemap.h"
#include "ui.h"

static const char *TAG = "slides";

#define STEP_MS      100
#define DWELL_MS     10000            /* each photo stays this long */
#define EMPTY_MS     (30 * 1000)      /* nothing to show: look again */
#define PSRAM_SPARE  (768 * 1024)     /* left for map tiles and downloads */

#define F_20 UIFONT(&font_pl_20, &font_pl_12)
#define F_16 UIFONT(&font_pl_16, &font_pl_10)

/* ---------- loading ---------- */

typedef enum { LOAD_NONE, LOAD_WAIT, LOAD_READY, LOAD_FAILED } load_t;

typedef struct {
    lv_obj_t     *img;                /* NULL: nobody looks at this place */
    uint32_t      no;                 /* the flight wanted */
    int           w, h;
    load_t        state;
    lv_img_dsc_t  dsc;
    uint8_t      *px;
} view_t;

static view_t s_show, s_page;         /* slideshow, opened message */
static bool   s_job_queued;

static void step_cb(lv_timer_t *t);

static void view_free(view_t *v)
{
    if (v->img != NULL) {
        lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
    }
    lv_img_cache_invalidate_src(&v->dsc);   /* the app builds have an image cache */
    free(v->px);
    v->px = NULL;
}

/* Size on the screen: the whole picture, fitted into the box. Its memory is
 * width x height x 2, so filling a box and cutting off the rest costs too much. */
static void view_size(const view_t *v, int iw, int ih, int *tw, int *th)
{
    float k = fminf((float)v->w / iw, (float)v->h / ih);
    *tw = (int)(iw * k + 0.5f);
    *th = (int)(ih * k + 0.5f);
    *tw = *tw < 1 ? 1 : *tw;
    *th = *th < 1 ? 1 : *th;
}

static void load_view(view_t *v)
{
    lvgl_port_lock(-1);
    view_t want = *v;
    lvgl_port_unlock();
    if (want.img == NULL || want.state != LOAD_WAIT) {
        return;
    }
    int64_t t0 = esp_timer_get_time();
    size_t len;
    int iw, ih, tw = 0, th = 0;
    uint16_t *px = NULL;
    uint8_t *jpg = isoms_photo_read(want.no, &len);
    if (jpg != NULL && jpeg_size(jpg, len, &iw, &ih)) {
        view_size(&want, iw, ih, &tw, &th);
        if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < (size_t)tw * th * 2 ||
            heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < (size_t)tw * th * 2 + PSRAM_SPARE) {
            /* not both at once: the old picture goes before the new one comes */
            lvgl_port_lock(-1);
            view_free(v);
            lvgl_port_unlock();
        }
        px = jpeg_decode_scaled(jpg, len, tw, th);
    }
    free(jpg);
    if (px == NULL) {
        ESP_LOGW(TAG, "PSRAM free %u, largest block %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
    ESP_LOGI(TAG, "photo %u: %s, %dx%d, %d ms", (unsigned)want.no, px ? "ok" : "FAILED", tw, th,
             (int)((esp_timer_get_time() - t0) / 1000));

    lvgl_port_lock(-1);
    if (v->img != NULL && v->state == LOAD_WAIT && v->no == want.no) {
        if (px != NULL) {
            view_free(v);
            v->px = (uint8_t *)px;
            px = NULL;
            v->dsc.header.always_zero = 0;
            v->dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
            v->dsc.header.w = tw;
            v->dsc.header.h = th;
            v->dsc.data = v->px;
            v->dsc.data_size = (uint32_t)tw * th * 2;
            lv_img_set_src(v->img, &v->dsc);
            lv_obj_set_pos(v->img, (v->w - tw) / 2, (v->h - th) / 2);
            lv_obj_clear_flag(v->img, LV_OBJ_FLAG_HIDDEN);
            v->state = LOAD_READY;
        } else {
            v->state = LOAD_FAILED;
        }
        if (v == &s_show) {
            step_cb(NULL);            /* photo and words change together */
        }
    }
    lvgl_port_unlock();
    free(px);
}

static void load_job(void)
{
    lvgl_port_lock(-1);
    s_job_queued = false;             /* what is wanted from here on needs a new job */
    lvgl_port_unlock();
    load_view(&s_page);               /* she is waiting for this one */
    load_view(&s_show);
}

static void queue_job(void)
{
    if (!s_job_queued) {
        s_job_queued = tilemap_worker_submit(load_job);   /* full: the caller asks again */
    }
}

static void view_want(view_t *v, uint32_t no)
{
    v->no = no;
    v->state = LOAD_WAIT;
    queue_job();
}

static void view_gone_cb(lv_event_t *e)
{
    view_t *v = lv_event_get_user_data(e);
    if (v->img == lv_event_get_target(e)) {
        v->img = NULL;
        v->state = LOAD_NONE;
        view_free(v);
    }
}

/* an empty place in a clipping box, for one picture */
static lv_obj_t *view_new(view_t *v, lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_set_size(box, w, h);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_style_bg_color(box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    v->img = NULL;
    view_free(v);
    memset(v, 0, sizeof(*v));
    v->w = w;
    v->h = h;
    v->img = lv_img_create(box);
    lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(v->img, view_gone_cb, LV_EVENT_DELETE, v);
    return box;
}

/* ---------- heart ---------- */

static const uint8_t k_heart_px[28 * 28] = {
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,4,88,164,196,200,176,116,28,0,0,0,0,28,116,176,200,196,164,88,4,0,0,0,0,
    0,0,0,48,216,255,255,255,255,255,255,252,144,12,12,144,252,255,255,255,255,255,255,216,48,0,0,0,
    0,0,48,244,255,255,255,255,255,255,255,255,255,192,192,255,255,255,255,255,255,255,255,255,244,48,0,0,
    0,4,216,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,216,4,0,
    0,92,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,92,0,
    0,184,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,184,0,
    0,240,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,240,0,
    8,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,8,
    16,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,16,
    0,252,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,252,0,
    0,212,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,212,0,
    0,152,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,152,0,
    0,68,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,68,0,
    0,4,224,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,224,4,0,
    0,0,108,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,108,0,0,
    0,0,4,216,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,216,4,0,0,
    0,0,0,56,252,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,252,56,0,0,0,
    0,0,0,0,128,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,128,0,0,0,0,
    0,0,0,0,0,172,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,172,0,0,0,0,0,
    0,0,0,0,0,4,196,255,255,255,255,255,255,255,255,255,255,255,255,255,255,196,4,0,0,0,0,0,
    0,0,0,0,0,0,4,172,255,255,255,255,255,255,255,255,255,255,255,255,172,4,0,0,0,0,0,0,
    0,0,0,0,0,0,0,4,132,255,255,255,255,255,255,255,255,255,255,132,4,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,76,236,255,255,255,255,255,255,236,76,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,20,180,255,255,255,255,180,20,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,100,244,244,100,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,60,60,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
};

static const lv_img_dsc_t k_heart = {
    .header.always_zero = 0,
    .header.cf = LV_IMG_CF_ALPHA_8BIT,
    .header.w = 28,
    .header.h = 28,
    .data_size = sizeof(k_heart_px),
    .data = k_heart_px,
};

static void heart_paint(lv_obj_t *btn, bool fav)
{
    lv_obj_t *img = lv_obj_get_child(btn, 0);
    lv_obj_set_style_img_recolor(img, fav ? lv_color_hex(0xff4d6d) : lv_color_white(), 0);
    lv_obj_set_style_img_opa(img, fav ? LV_OPA_COVER : LV_OPA_50, 0);
}

static void heart_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    isoms_flight_t f;
    if (ui_screen_dark()) {
        ui_input_action("screen_on");   /* the first tap only wakes the screen */
        return;
    }
    if (!isoms_get((uint32_t)(uintptr_t)lv_obj_get_user_data(btn), &f) || !f.photo) {
        return;
    }
    if (isoms_photo_fav(f.no, !f.fav)) {
        heart_paint(btn, !f.fav);
    } else {
        ui_notice("Favourites are full, so that new photos still fit. Take a heart off another one first.");
    }
}

static void heart_set(lv_obj_t *btn, const isoms_flight_t *f)
{
    lv_obj_set_user_data(btn, (void *)(uintptr_t)f->no);
    heart_paint(btn, f->fav);
}

lv_obj_t *ui_slides_heart(lv_obj_t *parent, const isoms_flight_t *f)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, UISX(52), UISY(40));
    lv_obj_set_style_bg_color(b, app_theme()->panel, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t *img = lv_img_create(b);
    lv_img_set_src(img, &k_heart);
    lv_img_set_zoom(img, UIZOOM(256));
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_center(img);
    lv_obj_add_event_cb(b, heart_cb, LV_EVENT_CLICKED, NULL);
    heart_set(b, f);
    return b;
}

void ui_slides_photo(lv_obj_t *parent, uint32_t no, int x, int y, int w, int h)
{
    lv_obj_t *box = view_new(&s_page, parent, x, y, w, h);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    view_want(&s_page, no);
}

/* ---------- slideshow ---------- */

static lv_obj_t   *s_pane, *s_text, *s_from, *s_heart;
static lv_timer_t *s_timer;
static void      (*s_changed)(void);
static bool        s_loading;         /* the next photo is on its way */
static uint32_t    s_cur;             /* shown or asked for last, 0 = start of a round */
static uint32_t    s_seen;            /* the one on the screen */
static int         s_round_n;         /* shown in this round */
static int64_t     s_resume_ms;       /* pane hidden: when to begin a round */
static int64_t     s_since_ms;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static bool pane_visible(void)
{
    return s_pane != NULL && !lv_obj_has_flag(s_pane, LV_OBJ_FLAG_HIDDEN);
}

int ui_slides_map_shift(void)
{
    return pane_visible() ? LV_HOR_RES / 4 : 0;
}

static void pane_show(bool show)
{
    if (show == pane_visible()) {
        return;
    }
    if (show) {
        lv_obj_clear_flag(s_pane, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_pane, LV_OBJ_FLAG_HIDDEN);
        view_free(&s_show);
        s_seen = 0;
    }
    s_changed();
}

/* the words, the strip behind them and the heart */
static void words_show(bool show)
{
    for (uint32_t i = 1; i < lv_obj_get_child_cnt(s_pane); i++) {   /* 0 is the photo */
        lv_obj_t *o = lv_obj_get_child(s_pane, i);
        if (show) {
            lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void present(const isoms_flight_t *f)
{
    const int w = s_show.w, h = s_show.h;
    const int edge = UISX(12), heart = UISX(64);

    char *text = isoms_text(f->no);
    const char *words = text != NULL ? text : "";
    int bw = w - 2 * edge - heart;
    lv_point_t sz;
    lv_txt_get_size(&sz, words, F_20, 0, UISY(4), bw, LV_TEXT_FLAG_NONE);
    int line_h = lv_font_get_line_height(F_20) + UISY(4);
    int bh = words[0] == '\0' ? 0 : sz.y > 3 * line_h ? 3 * line_h : sz.y;
    lv_label_set_text(s_text, words);
    free(text);
    lv_obj_set_size(s_text, bw, bh);
    lv_label_set_text_fmt(s_from, "from %s", f->sender);
    int y = h - edge - lv_font_get_line_height(F_16);
    lv_obj_set_pos(s_from, edge, y);
    lv_obj_set_pos(s_text, edge, y - bh - UISY(4));
    lv_obj_t *strip = lv_obj_get_child(s_pane, 1);
    int top = y - bh - UISY(14);
    lv_obj_set_pos(strip, 0, top);
    lv_obj_set_size(strip, w, h - top);
    words_show(true);
    heart_set(s_heart, f);
    s_seen = f->no;
    s_since_ms = now_ms();
    s_round_n++;
    pane_show(true);
}

static void next_photo(void)
{
    isoms_flight_t f;
    s_loading = false;
    if (isoms_photo_next(s_cur, &f)) {
        s_cur = f.no;
        if (f.no == s_seen && s_show.px != NULL) {
            present(&f);              /* the only one there is */
            return;
        }
        s_loading = true;
        /* cut to black: the old photo goes before the next one is decoded */
        view_free(&s_show);
        words_show(false);
        s_seen = 0;
        view_want(&s_show, f.no);
        return;
    }
    /* end of a round */
    bool any = s_round_n > 0;
    s_cur = 0;
    s_round_n = 0;
    if (any) {
        return;                       /* the next step begins again */
    }
    pane_show(false);
    s_resume_ms = now_ms() + EMPTY_MS;
}

static void step_cb(lv_timer_t *t)
{
    (void)t;
    if (ui_screen_dark()) {
        return;
    }
    int64_t now = now_ms();
    if (s_loading) {
        isoms_flight_t f;
        if (s_show.state == LOAD_WAIT) {
            queue_job();              /* in case the queue was full */
        } else if (s_show.state == LOAD_READY && isoms_get(s_cur, &f)) {
            s_loading = false;
            present(&f);
        } else {
            next_photo();
        }
        return;
    }
    if (!pane_visible()) {
        if (now >= s_resume_ms) {
            next_photo();
        }
        return;
    }
    if (now - s_since_ms >= DWELL_MS) {
        next_photo();
    }
}

static void pane_gone_cb(lv_event_t *e)
{
    (void)e;
    lv_timer_del(s_timer);
    s_timer = NULL;
    s_pane = NULL;
}

static lv_obj_t *pane_label(const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(s_pane);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, "");
    return l;
}

void ui_slides_start(lv_obj_t *parent, idle_mode_t mode, void (*changed)(void))
{
    if (mode != IDLE_SPLIT || s_pane != NULL) {
        return;
    }
    s_changed = changed;
    s_loading = false;
    s_cur = s_seen = 0;
    s_round_n = 0;
    s_resume_ms = now_ms();

    s_pane = view_new(&s_show, parent, 0, 0, LV_HOR_RES / 2, LV_VER_RES);
    lv_obj_add_flag(s_pane, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(s_pane, pane_gone_cb, LV_EVENT_DELETE, NULL);

    lv_obj_t *strip = lv_obj_create(s_pane);      /* child 1: makes the words readable */
    lv_obj_set_style_bg_color(strip, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(strip, LV_OPA_50, 0);
    lv_obj_set_style_border_width(strip, 0, 0);
    lv_obj_set_style_radius(strip, 0, 0);
    lv_obj_clear_flag(strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_text = pane_label(F_20, 0xffffff);
    lv_label_set_long_mode(s_text, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_line_space(s_text, UISY(4), 0);
    s_from = pane_label(F_16, 0xffd166);
    isoms_flight_t none = { 0 };
    s_heart = ui_slides_heart(s_pane, &none);
    lv_obj_set_style_bg_opa(s_heart, LV_OPA_TRANSP, 0);
    lv_obj_align(s_heart, LV_ALIGN_BOTTOM_RIGHT, -UISX(8), -UISY(6));
    s_timer = lv_timer_create(step_cb, STEP_MS, NULL);
}
