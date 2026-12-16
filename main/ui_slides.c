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
#define FADE_MS      600              /* to black and back: one buffer */
#define XFADE_MS     1000             /* from photo to photo: two buffers */
#define CHECK_MS     1000             /* how often PSRAM is looked at */
#define RETRY_MS     (60 * 1000)      /* second buffer missing: ask again */

/* The second buffer is a luxury. It is taken only when this much PSRAM
 * stays free after it, and given back when free PSRAM falls below
 * SPARE_LOW; until the idle screen is built again the slideshow then fades
 * through black with one buffer. */
#define SPARE_TAKE   (512 * 1024)
#define SPARE_LOW    (192 * 1024)

#define F_20 UIFONT(&font_pl_20, &font_pl_12)
#define F_16 UIFONT(&font_pl_16, &font_pl_10)

/* ---------- loading ---------- */

typedef enum { LOAD_NONE, LOAD_WAIT, LOAD_READY, LOAD_FAILED } load_t;

typedef struct {
    lv_obj_t     *img;                /* NULL: nobody looks at this place */
    uint32_t      no;                 /* the flight wanted */
    int           w, h;
    load_t        state;
    int           slot;               /* buffer its picture is in, -1 none */
    lv_img_dsc_t  dsc;
} view_t;

/* the slideshow's two places (the one on the screen and the next one) and
 * the opened message */
static view_t s_show[2], s_page;
static int    s_front;                /* s_show[s_front] is on the screen */
static bool   s_job_queued;

/* Picture buffers, taken once and then kept: later, with the memory in
 * pieces, a block this big may no longer be found. The place whose picture
 * is in one owns it. The opened message goes first, then the photo on the
 * screen; the next photo only gets a buffer nobody shows. */
#define NBUF 2
static uint16_t *s_buf[NBUF];
static size_t    s_buf_size[NBUF];
static view_t   *s_owner[NBUF];
static int       s_busy = -1;         /* being written by the decoder */
static bool      s_dropped;           /* given back for want of PSRAM */

static void show_loaded(void);

/* the biggest picture there is: half the screen, the slideshow's place */
static size_t buf_default(void)
{
    return (size_t)(LV_HOR_RES / 2) * LV_VER_RES * 2;
}

static int buf_count(void)
{
    return (s_buf[0] != NULL) + (s_buf[1] != NULL);
}

/* LVGL lock held. The picture goes, the buffer stays. */
static void view_hide(view_t *v)
{
    if (v->img != NULL) {
        lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
    }
    if (v->slot >= 0) {
        if (s_owner[v->slot] == v) {
            lv_img_cache_invalidate_src(&v->dsc);   /* the app builds have an image cache */
            s_owner[v->slot] = NULL;
        }
        v->slot = -1;
    }
    if (v->state == LOAD_READY) {
        v->state = LOAD_NONE;
    }
}

/* LVGL lock held: an empty slot gets a buffer of at least size */
static bool buf_alloc(int i, size_t size)
{
    s_buf_size[i] = size > buf_default() ? size : buf_default();
    s_buf[i] = heap_caps_malloc(s_buf_size[i], MALLOC_CAP_SPIRAM);
    if (s_buf[i] == NULL) {
        ESP_LOGW(TAG, "no %u bytes for photos", (unsigned)s_buf_size[i]);
        s_buf_size[i] = 0;
    }
    return s_buf[i] != NULL;
}

/* LVGL lock held: the second buffer, only while PSRAM has room to spare */
static void buf_extra(void)
{
    int i = s_buf[0] == NULL ? 0 : 1;
    size_t need = buf_default();
    if (buf_count() != 1 || s_dropped ||
        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < need ||
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < need + SPARE_TAKE) {
        return;
    }
    if (buf_alloc(i, need)) {
        ESP_LOGI(TAG, "second photo buffer taken, PSRAM free %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    }
}

/* LVGL lock held: PSRAM short, so a buffer nobody shows goes back */
static void buf_pressure(void)
{
    if (buf_count() < 2 || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= SPARE_LOW) {
        return;
    }
    for (int i = 0; i < NBUF; i++) {
        if (s_owner[i] == NULL && s_busy != i) {
            free(s_buf[i]);
            s_buf[i] = NULL;
            s_buf_size[i] = 0;
            s_dropped = true;
            ESP_LOGW(TAG, "PSRAM low, second photo buffer given back, free %u",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            return;
        }
    }
}

/* LVGL lock held. The buffer v's picture is decoded into; whatever showed
 * it is hidden first, so a half-written picture is never drawn. -1: none. */
static int buf_take(view_t *v, size_t size)
{
    view_t *keep = &s_show[s_front];  /* the photo on the screen */
    bool next = v == &s_show[!s_front];
    int pick = -1;
    for (int i = 0; i < NBUF && pick < 0; i++) {   /* one nobody uses */
        if (s_buf[i] != NULL && (s_owner[i] == NULL || s_owner[i] == v)) {
            pick = i;
        }
    }
    for (int i = 0; i < NBUF && pick < 0; i++) {   /* one not on the screen */
        if (s_buf[i] != NULL && s_owner[i] != keep) {
            pick = i;
        }
    }
    if (pick < 0 && next) {
        return -1;                    /* the next photo never pushes this one off */
    }
    if (pick < 0) {
        pick = s_buf[0] != NULL ? 0 : s_buf[1] != NULL ? 1 : -1;
    }
    if (pick < 0) {                   /* none yet: photo messages without a slideshow */
        return buf_alloc(0, size) ? 0 : -1;
    }
    if (s_owner[pick] != NULL) {
        view_hide(s_owner[pick]);
    }
    if (s_buf_size[pick] < size) {
        free(s_buf[pick]);
        s_buf[pick] = NULL;
        if (!buf_alloc(pick, size)) {
            return -1;
        }
    }
    return pick;
}

/* Size on the screen: the whole picture, fitted into the box. */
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
    bool later = v != &s_page && s_page.img != NULL;   /* the opened message goes first */
    lvgl_port_unlock();
    if (want.img == NULL || want.state != LOAD_WAIT || later) {
        return;
    }
    int64_t t0 = esp_timer_get_time();
    int iw, ih, tw = 0, th = 0, slot = -1;
    bool ok = false;
    FILE *f = isoms_photo_open(want.no);
    if (f != NULL && jpeg_size_file(f, &iw, &ih)) {
        view_size(&want, iw, ih, &tw, &th);
        lvgl_port_lock(-1);
        slot = buf_take(v, (size_t)tw * th * 2);
        if (v->slot >= 0) {
            view_hide(v);             /* its old picture is about to be overwritten */
        }
        s_busy = slot;
        uint16_t *buf = slot >= 0 ? s_buf[slot] : NULL;
        lvgl_port_unlock();
        ok = buf != NULL && jpeg_decode_file(f, tw, th, buf);
    }
    isoms_photo_close(f);
    if (!ok) {
        ESP_LOGW(TAG, "PSRAM free %u, largest block %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
    ESP_LOGI(TAG, "photo %u: %s, %dx%d, %d ms", (unsigned)want.no, ok ? "ok" : "FAILED", tw, th,
             (int)((esp_timer_get_time() - t0) / 1000));

    lvgl_port_lock(-1);
    s_busy = -1;
    if (v->img != NULL && v->state == LOAD_WAIT && v->no == want.no) {
        if (ok) {
            s_owner[slot] = v;
            v->slot = slot;
            v->dsc.header.always_zero = 0;
            v->dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
            v->dsc.header.w = tw;
            v->dsc.header.h = th;
            v->dsc.data = (const uint8_t *)s_buf[slot];
            v->dsc.data_size = (uint32_t)tw * th * 2;
            lv_img_cache_invalidate_src(&v->dsc);
            lv_img_set_src(v->img, &v->dsc);
            lv_obj_set_pos(v->img, (v->w - tw) / 2, (v->h - th) / 2);
            if (v == &s_page) {
                lv_obj_clear_flag(v->img, LV_OBJ_FLAG_HIDDEN);
            }                         /* the slideshow shows its own when it is time */
            v->state = LOAD_READY;
        } else {
            v->state = LOAD_FAILED;
        }
        if (v == &s_show[s_front]) {
            show_loaded();            /* photo and words come together */
        }
    }
    lvgl_port_unlock();
}

static void load_job(void)
{
    lvgl_port_lock(-1);
    s_job_queued = false;             /* what is wanted from here on needs a new job */
    lvgl_port_unlock();
    load_view(&s_page);               /* she is waiting for this one */
    load_view(&s_show[0]);
    load_view(&s_show[1]);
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
        view_hide(v);
        v->img = NULL;
        v->state = LOAD_NONE;
    }
}

/* an empty place for one picture in box */
static void view_add(view_t *v, lv_obj_t *box, int w, int h)
{
    view_hide(v);                     /* an old place still on its way out */
    memset(v, 0, sizeof(*v));
    v->slot = -1;
    v->w = w;
    v->h = h;
    v->img = lv_img_create(box);
    lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(v->img, view_gone_cb, LV_EVENT_DELETE, v);
}

/* a clipping box, black */
static lv_obj_t *box_new(lv_obj_t *parent, int x, int y, int w, int h)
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
    return box;
}

int ui_slides_buffers(void)
{
    return buf_count();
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
    lv_obj_t *box = box_new(parent, x, y, w, h);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    view_add(&s_page, box, w, h);
    view_want(&s_page, no);
}

/* ---------- slideshow ---------- */

/* Photo after photo. With two buffers the next photo is decoded while this
 * one is on the screen, and one fades into the other. With one buffer the
 * next one can only be decoded once this one is gone, so the pane fades to
 * black and back. The pane's children: 0 and 1 the two photos (the one on
 * top is the newer), then the strip, the words and the heart. */
typedef enum {
    SH_OFF,        /* pane hidden until s_resume_ms */
    SH_SHOW,       /* a photo on the screen since s_since_ms */
    SH_FADE_OUT,
    SH_LOAD,       /* black: the next one is being decoded */
    SH_FADE_IN,
    SH_XFADE,      /* from s_show[s_front] to the other one */
} phase_t;

#define FIRST_WORDS 2                 /* children before it are photos */

static lv_obj_t     *s_pane, *s_strip, *s_text, *s_from, *s_heart;
static lv_timer_t   *s_timer;
static void        (*s_changed)(void);
static phase_t       s_phase;
static uint32_t      s_cur;           /* shown or asked for last, 0 = start of a round */
static uint32_t      s_seen;          /* the one on the screen */
static int           s_round_n;       /* shown in this round */
static int64_t       s_resume_ms;     /* pane hidden: when to begin a round */
static int64_t       s_since_ms;
static int64_t       s_check_ms, s_retry_ms;
static bool          s_next_done;     /* nothing more to decode for this photo */
static isoms_flight_t s_xf;           /* the one faded in */
static bool          s_xf_words;      /* its words are up */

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
        view_hide(&s_show[0]);
        view_hide(&s_show[1]);
        s_seen = 0;
        s_phase = SH_OFF;
    }
    s_changed();
}

/* the words, the strip behind them and the heart */
static void words_show(bool show)
{
    for (uint32_t i = FIRST_WORDS; i < lv_obj_get_child_cnt(s_pane); i++) {
        lv_obj_t *o = lv_obj_get_child(s_pane, i);
        if (show) {
            lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void words_opa(lv_opa_t v)
{
    for (uint32_t i = FIRST_WORDS; i < lv_obj_get_child_cnt(s_pane); i++) {
        lv_obj_set_style_opa(lv_obj_get_child(s_pane, i), v, 0);
    }
}

/* Everything in the pane at once. Photos through img_opa, which LVGL blends
 * directly; opa would draw them into a layer first. */
static void fade_cb(void *pane, int32_t v)
{
    (void)pane;
    lv_obj_set_style_img_opa(s_show[0].img, (lv_opa_t)v, 0);
    lv_obj_set_style_img_opa(s_show[1].img, (lv_opa_t)v, 0);
    words_opa((lv_opa_t)v);
}

static void words_set(const isoms_flight_t *f)
{
    const int w = s_show[0].w, h = s_show[0].h;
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
    int top = y - bh - UISY(14);
    lv_obj_set_pos(s_strip, 0, top);
    lv_obj_set_size(s_strip, w, h - top);
    heart_set(s_heart, f);
}

static void next_photo(void);

static void show_begin(void)
{
    s_phase = SH_SHOW;
    s_since_ms = now_ms();
    s_next_done = false;
}

static void fade_done(lv_anim_t *a)
{
    (void)a;
    if (s_phase == SH_FADE_OUT) {
        next_photo();
    } else if (s_phase == SH_FADE_IN) {
        show_begin();
    } else if (s_phase == SH_XFADE) {
        if (!s_xf_words) {
            words_set(&s_xf);
        }
        words_opa(LV_OPA_COVER);
        view_hide(&s_show[s_front]);  /* its buffer is free for the one after */
        s_front = !s_front;
        s_cur = s_seen = s_xf.no;
        s_round_n++;
        show_begin();
    }
}

static void fade(bool in)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_pane);      /* goes with the pane when it is deleted */
    lv_anim_set_exec_cb(&a, fade_cb);
    lv_anim_set_values(&a, in ? LV_OPA_TRANSP : LV_OPA_COVER, in ? LV_OPA_COVER : LV_OPA_TRANSP);
    lv_anim_set_time(&a, FADE_MS);
    lv_anim_set_ready_cb(&a, fade_done);
    lv_anim_start(&a);
}

/* The new photo comes up over the old one, which stays whole until halfway
 * and then goes. The words dip out and back in with the new ones. */
static void xfade_cb(void *pane, int32_t v)
{
    (void)pane;
    int old = 2 * (LV_OPA_COVER - v);
    int words = v < 128 ? LV_OPA_COVER - 2 * v : 2 * v - LV_OPA_COVER;
    lv_obj_set_style_img_opa(s_show[!s_front].img, (lv_opa_t)v, 0);
    lv_obj_set_style_img_opa(s_show[s_front].img, old > LV_OPA_COVER ? LV_OPA_COVER : old, 0);
    if (v >= 128 && !s_xf_words) {
        words_set(&s_xf);
        s_xf_words = true;
    }
    words_opa(words < 0 ? 0 : words > LV_OPA_COVER ? LV_OPA_COVER : (lv_opa_t)words);
}

static void xfade(void)
{
    view_t *next = &s_show[!s_front];
    if (!isoms_get(next->no, &s_xf) || !s_xf.photo) {
        view_hide(next);              /* gone meanwhile: decode another */
        show_begin();
        return;
    }
    s_xf_words = false;
    lv_obj_move_to_index(next->img, 1);   /* above the old one, below the words */
    lv_obj_set_style_img_opa(next->img, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(next->img, LV_OBJ_FLAG_HIDDEN);
    s_phase = SH_XFADE;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_pane);
    lv_anim_set_exec_cb(&a, xfade_cb);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_time(&a, XFADE_MS);
    lv_anim_set_ready_cb(&a, fade_done);
    lv_anim_start(&a);
}

/* From black: s_show[s_front] holds the picture of f */
static void present(const isoms_flight_t *f)
{
    words_set(f);
    fade_cb(s_pane, LV_OPA_TRANSP);
    words_show(true);
    lv_obj_clear_flag(s_show[s_front].img, LV_OBJ_FLAG_HIDDEN);
    s_seen = f->no;
    s_round_n++;
    pane_show(true);
    s_phase = SH_FADE_IN;
    fade(true);
}

/* The pane is black (or hidden): on to the next photo */
static void next_photo(void)
{
    isoms_flight_t f;
    view_t *v = &s_show[s_front];
    if (isoms_photo_next(s_cur, &f)) {
        s_cur = f.no;
        if (f.no == s_seen && v->state == LOAD_READY) {
            present(&f);              /* still in the buffer */
            return;
        }
        view_hide(v);
        words_show(false);
        s_seen = 0;
        s_phase = SH_LOAD;
        view_want(v, f.no);
        return;
    }
    /* end of a round */
    bool any = s_round_n > 0;
    s_cur = 0;
    s_round_n = 0;
    if (any) {
        next_photo();                 /* the next round begins */
        return;
    }
    pane_show(false);
    s_resume_ms = now_ms() + EMPTY_MS;
}

/* LVGL lock held: the decode of the photo for the black pane has ended */
static void show_loaded(void)
{
    isoms_flight_t f;
    if (s_phase != SH_LOAD || s_show[s_front].state == LOAD_WAIT) {
        return;
    }
    if (s_show[s_front].state == LOAD_READY && isoms_get(s_cur, &f)) {
        present(&f);
    } else {
        next_photo();                 /* that one failed: the one after it */
    }
}

/* Two buffers: decode the photo after the one on the screen into the other
 * place. One that fails is skipped; back at the one on the screen, there
 * is nothing else to show. */
static void decode_next(void)
{
    view_t *next = &s_show[!s_front];
    if (next->state == LOAD_WAIT) {
        queue_job();                  /* in case the queue was full */
        return;
    }
    if (s_next_done || next->state == LOAD_READY) {
        return;
    }
    isoms_flight_t f;
    uint32_t after = next->state == LOAD_FAILED ? next->no : s_seen;
    if ((!isoms_photo_next(after, &f) && !isoms_photo_next(0, &f)) || f.no == s_seen) {
        next->state = LOAD_NONE;
        s_next_done = true;
        return;
    }
    view_want(next, f.no);
}

/* The one that would come next is the one on the screen: nothing to change */
static bool only_one(void)
{
    isoms_flight_t f;
    bool any = isoms_photo_next(s_cur, &f) || isoms_photo_next(0, &f);
    return any && f.no == s_seen;
}

static void show_step(int64_t now)
{
    view_t *next = &s_show[!s_front];
    if (s_show[s_front].state != LOAD_READY) {
        next_photo();                 /* a message took its buffer meanwhile */
        return;
    }
    if (buf_count() == 2) {
        decode_next();
    }
    if (now - s_since_ms < DWELL_MS) {
        return;
    }
    if (next->state == LOAD_READY) {
        xfade();
    } else if (next->state == LOAD_WAIT) {
        /* not decoded yet: this one stays a little longer */
    } else if (buf_count() == 2 || only_one()) {
        s_since_ms = now;             /* nothing else to show: try again later */
        s_next_done = false;
    } else {
        s_phase = SH_FADE_OUT;
        fade(false);
    }
}

static void step_cb(lv_timer_t *t)
{
    (void)t;
    int64_t now = now_ms();
    if (now - s_check_ms >= CHECK_MS) {
        s_check_ms = now;
        buf_pressure();
    }
    if (buf_count() < 2 && now - s_retry_ms >= RETRY_MS) {
        s_retry_ms = now;
        buf_extra();
    }
    if (ui_screen_dark() || s_page.img != NULL) {
        return;                       /* an opened message goes first */
    }
    switch (s_phase) {
    case SH_OFF:
        if (now >= s_resume_ms) {
            next_photo();
        }
        break;
    case SH_LOAD:
        if (s_show[s_front].state == LOAD_WAIT) {
            queue_job();              /* in case the queue was full or a message was open */
        } else {
            show_loaded();
        }
        break;
    case SH_SHOW:
        show_step(now);
        break;
    default:
        break;                        /* fading */
    }
}

static void pane_gone_cb(lv_event_t *e)
{
    (void)e;
    lv_timer_del(s_timer);
    s_timer = NULL;
    s_pane = NULL;
    s_phase = SH_OFF;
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
    s_phase = SH_OFF;
    s_cur = s_seen = 0;
    s_round_n = 0;
    s_front = 0;
    s_resume_ms = s_check_ms = s_retry_ms = now_ms();
    if (buf_count() == 0) {           /* early, while big blocks are still there */
        buf_alloc(0, buf_default());
    }
    s_dropped = false;
    buf_extra();

    const int w = LV_HOR_RES / 2, h = LV_VER_RES;
    s_pane = box_new(parent, 0, 0, w, h);
    view_add(&s_show[0], s_pane, w, h);           /* children 0 and 1 */
    view_add(&s_show[1], s_pane, w, h);
    lv_obj_add_flag(s_pane, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(s_pane, pane_gone_cb, LV_EVENT_DELETE, NULL);

    s_strip = lv_obj_create(s_pane);              /* makes the words readable */
    lv_obj_set_style_bg_color(s_strip, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_strip, LV_OPA_50, 0);
    lv_obj_set_style_border_width(s_strip, 0, 0);
    lv_obj_set_style_radius(s_strip, 0, 0);
    lv_obj_clear_flag(s_strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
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
