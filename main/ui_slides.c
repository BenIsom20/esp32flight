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
#define FADE_MS      600              /* to black and back */
#define TURN_MS      250              /* a page of words goes, or comes */
#define PAGE_MS      6000             /* a page of a long caption, at least */
#define READ_MS(n)   (2000 + 55 * (int)(n))   /* time to read n characters */
#define LINES_SHORT  3                /* up to here one page of big letters */
#define LINES_PAGE   4                /* of a long caption */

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
} view_t;

static view_t s_show, s_page;         /* the slideshow and the opened message */
static bool   s_job_queued;

/* One picture buffer for both, taken once and then kept: later, with the
 * memory in pieces, a block this big may no longer be found. The place whose
 * picture is in it owns it. */
static uint16_t *s_buf;
static size_t    s_buf_size;
static view_t   *s_owner;

static void show_loaded(void);

/* the biggest picture there is: half the screen, the slideshow's place */
static size_t buf_default(void)
{
    return (size_t)(LV_HOR_RES / 2) * LV_VER_RES * 2;
}

/* LVGL lock held. The picture goes, the buffer stays. */
static void view_hide(view_t *v)
{
    if (v->img != NULL) {
        lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_owner == v) {
        lv_img_cache_invalidate_src(&v->dsc);   /* the app builds have an image cache */
        s_owner = NULL;
    }
    if (v->state == LOAD_READY) {
        v->state = LOAD_NONE;
    }
}

/* LVGL lock held. Makes the buffer ready for a picture; whatever showed it
 * is hidden first, so a half-written picture is never drawn. */
static bool buf_take(size_t size)
{
    if (s_owner != NULL) {
        view_hide(s_owner);
    }
    if (s_buf == NULL || s_buf_size < size) {
        free(s_buf);
        s_buf_size = size > buf_default() ? size : buf_default();
        s_buf = heap_caps_malloc(s_buf_size, MALLOC_CAP_SPIRAM);
        if (s_buf == NULL) {
            ESP_LOGW(TAG, "no %u bytes for photos", (unsigned)s_buf_size);
            s_buf_size = 0;
        }
    }
    return s_buf != NULL;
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
    int iw, ih, tw = 0, th = 0;
    bool ok = false;
    FILE *f = isoms_photo_open(want.no);
    if (f != NULL && jpeg_size_file(f, &iw, &ih)) {
        view_size(&want, iw, ih, &tw, &th);
        lvgl_port_lock(-1);
        ok = buf_take((size_t)tw * th * 2);
        lvgl_port_unlock();
        ok = ok && jpeg_decode_file(f, tw, th, s_buf);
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
    if (v->img != NULL && v->state == LOAD_WAIT && v->no == want.no) {
        if (ok) {
            s_owner = v;
            v->dsc.header.always_zero = 0;
            v->dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
            v->dsc.header.w = tw;
            v->dsc.header.h = th;
            v->dsc.data = (const uint8_t *)s_buf;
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
        if (v == &s_show) {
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
        ui_notice("Favorites are full, so that new photos still fit. Take a heart off another one first.");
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

/* Photo after photo. The next one can only be decoded once this one is gone
 * from the buffer, so the pane fades to black and back. The pane's children:
 * the photo, then the strip, the words and the heart. */
typedef enum {
    SH_OFF,        /* pane hidden until s_resume_ms */
    SH_SHOW,       /* a photo on the screen since s_since_ms */
    SH_FADE_OUT,
    SH_LOAD,       /* black: the next one is being decoded */
    SH_FADE_IN,
} phase_t;

#define FIRST_WORDS 1                 /* the child before it is the photo */

static lv_obj_t     *s_pane, *s_strip, *s_text, *s_from, *s_heart;
static lv_timer_t   *s_timer;
static void        (*s_changed)(void);
static phase_t       s_phase;
static uint32_t      s_cur;           /* shown or asked for last, 0 = start of a round */
static uint32_t      s_seen;          /* the one on the screen */
static int           s_round_n;       /* shown in this round */
static int64_t       s_resume_ms;     /* pane hidden: when to begin a round */
static int64_t       s_since_ms;      /* this photo, or this page of its words */
static char         *s_words;         /* all the words of the photo on the screen */
static const char   *s_rest;          /* those after the page that is shown */
static const lv_font_t *s_font;
static int           s_page_w, s_page_lines, s_page_ms;
static int           s_page_i, s_pages;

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
        view_hide(&s_show);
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

/* Everything in the pane at once. The photo through img_opa, which LVGL blends
 * directly; opa would draw it into a layer first. */
static void fade_cb(void *pane, int32_t v)
{
    (void)pane;
    lv_obj_set_style_img_opa(s_show.img, (lv_opa_t)v, 0);
    for (uint32_t i = FIRST_WORDS; i < lv_obj_get_child_cnt(s_pane); i++) {
        lv_obj_set_style_opa(lv_obj_get_child(s_pane, i), (lv_opa_t)v, 0);
    }
}

/* Where the next "lines" lines of t end; *got counts those that are there */
static const char *lines_end(const char *t, int lines, int *got)
{
    int n = 0;
    while (n < lines && *t != '\0') {
        uint32_t len = _lv_txt_get_next_line(t, s_font, 0, s_page_w, NULL, LV_TEXT_FLAG_NONE);
        if (len == 0) {
            break;
        }
        t += len;
        n++;
    }
    if (got != NULL) {
        *got = n;
    }
    return t;
}

/* a page does not begin with the gap before it */
static const char *skip_gap(const char *t)
{
    return t + strspn(t, " \n");
}

static void page_show(const char *from, int i)
{
    const char *end = lines_end(from, s_page_lines, NULL);
    char *cut = s_words + (end - s_words), was = *cut;
    *cut = '\0';
    lv_label_set_text(s_text, from);
    s_page_ms = READ_MS(strlen(from));
    *cut = was;
    s_rest = skip_gap(end);
    s_page_i = i;
    int least = s_pages > 1 ? PAGE_MS : DWELL_MS;
    s_page_ms = s_page_ms < least ? least : s_page_ms;
    isoms_flight_t f;
    if (isoms_get(s_cur, &f)) {
        if (s_pages > 1) {
            lv_label_set_text_fmt(s_from, "from %s   %d/%d", f.sender, i + 1, s_pages);
        } else {
            lv_label_set_text_fmt(s_from, "from %s", f.sender);
        }
    }
}

/* A short caption stands in big letters beside the heart. A longer one takes
 * the whole width in smaller letters, page by page while the photo stays. */
static void words_set(const isoms_flight_t *f)
{
    const int w = s_show.w, h = s_show.h;
    const int edge = UISX(12), heart = UISX(64), space = UISY(4);

    lv_anim_del(s_text, NULL);        /* a page that was turning */
    free(s_words);
    s_words = isoms_text(f->no);
    const char *words = s_words != NULL ? s_words : "";
    int y = h - edge - lv_font_get_line_height(F_16);
    lv_obj_set_pos(s_from, edge, y);
    y -= space;

    int lines;
    s_pages = 1;
    s_font = F_20;
    s_page_w = w - 2 * edge - heart;
    s_page_lines = LINES_SHORT;
    if (*lines_end(words, LINES_SHORT, &lines) != '\0') {
        s_font = F_16;
        s_page_w = w - 2 * edge;
        y = h - UISY(50);             /* above the heart */
        lines_end(words, INT16_MAX, &lines);
        /* about as many lines on each page, not one lost word on the last */
        int pages = (lines + LINES_PAGE - 1) / LINES_PAGE;
        s_page_lines = lines = (lines + pages - 1) / pages;
        s_pages = 0;
        for (const char *t = words; *t != '\0'; s_pages++) {
            t = skip_gap(lines_end(t, s_page_lines, NULL));
        }
    }
    int bh = lines * (lv_font_get_line_height(s_font) + space);
    lv_obj_set_style_text_font(s_text, s_font, 0);
    lv_obj_set_size(s_text, s_page_w, bh);
    lv_obj_set_pos(s_text, edge, y - bh);
    int top = y - bh - UISY(10);
    lv_obj_set_pos(s_strip, 0, top);
    lv_obj_set_size(s_strip, w, h - top);
    heart_set(s_heart, f);
    if (s_words != NULL) {
        page_show(s_words, 0);
    } else {
        lv_label_set_text(s_text, "");
        lv_label_set_text_fmt(s_from, "from %s", f->sender);
        s_page_ms = DWELL_MS;
        s_rest = "";
    }
}

/* ---- the next page of a long caption ---- */

static void turn_cb(void *text, int32_t v)
{
    lv_obj_set_style_opa(text, (lv_opa_t)v, 0);
}

static void turn(bool in, lv_anim_ready_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_text);      /* goes with the label when it is deleted */
    lv_anim_set_exec_cb(&a, turn_cb);
    lv_anim_set_values(&a, in ? LV_OPA_TRANSP : LV_OPA_COVER, in ? LV_OPA_COVER : LV_OPA_TRANSP);
    lv_anim_set_time(&a, TURN_MS);
    lv_anim_set_ready_cb(&a, done);
    lv_anim_start(&a);
}

static void turned_cb(lv_anim_t *a)
{
    (void)a;
    bool more = s_rest[0] != '\0';    /* else back to the first page */
    page_show(more ? s_rest : s_words, more ? s_page_i + 1 : 0);
    s_since_ms = now_ms();
    turn(true, NULL);
}

static void next_photo(void);

static void fade_done(lv_anim_t *a)
{
    (void)a;
    if (s_phase == SH_FADE_OUT) {
        next_photo();
    } else if (s_phase == SH_FADE_IN) {
        s_phase = SH_SHOW;
        s_since_ms = now_ms();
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

/* From black: s_show holds the picture of f */
static void present(const isoms_flight_t *f)
{
    words_set(f);
    fade_cb(s_pane, LV_OPA_TRANSP);
    words_show(true);
    lv_obj_clear_flag(s_show.img, LV_OBJ_FLAG_HIDDEN);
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
    view_t *v = &s_show;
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

/* Begin anywhere among the photos, not always with the newest; from there on
 * they come in their order. The moment the idle screen came up is the dice. */
static void start_anywhere(void)
{
    isoms_flight_t f;
    int n = 0;
    for (uint32_t no = 0; isoms_photo_next(no, &f); no = f.no) {
        n++;
    }
    s_cur = 0;
    for (int skip = n > 0 ? (int)(esp_timer_get_time() % n) : 0;
         skip > 0 && isoms_photo_next(s_cur, &f); skip--) {
        s_cur = f.no;
    }
}

/* LVGL lock held: the decode of the photo for the black pane has ended */
static void show_loaded(void)
{
    isoms_flight_t f;
    if (s_phase != SH_LOAD || s_show.state == LOAD_WAIT) {
        return;
    }
    if (s_show.state == LOAD_READY && isoms_get(s_cur, &f)) {
        present(&f);
    } else {
        next_photo();                 /* that one failed: the one after it */
    }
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
    if (s_show.state != LOAD_READY) {
        next_photo();                 /* a message took its buffer meanwhile */
        return;
    }
    if (now - s_since_ms < s_page_ms) {
        return;
    }
    bool only = only_one();
    if (s_rest[0] != '\0' || (only && s_pages > 1)) {
        s_since_ms = now;             /* not again while it turns */
        turn(false, turned_cb);
    } else if (only) {
        s_since_ms = now;             /* nothing else to show: try again later */
    } else {
        s_phase = SH_FADE_OUT;
        fade(false);
    }
}

static void step_cb(lv_timer_t *t)
{
    (void)t;
    int64_t now = now_ms();
    if (ui_screen_dark() || s_page.img != NULL) {
        return;                       /* an opened message goes first */
    }
    switch (s_phase) {
    case SH_OFF:
        if (now >= s_resume_ms) {
            start_anywhere();
            next_photo();
        }
        break;
    case SH_LOAD:
        if (s_show.state == LOAD_WAIT) {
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
    free(s_words);
    s_words = NULL;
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
    s_resume_ms = now_ms();
    buf_take(buf_default());          /* early, while big blocks are still there */

    const int w = LV_HOR_RES / 2, h = LV_VER_RES;
    s_pane = box_new(parent, 0, 0, w, h);
    view_add(&s_show, s_pane, w, h);              /* child 0 */
    lv_obj_add_flag(s_pane, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(s_pane, pane_gone_cb, LV_EVENT_DELETE, NULL);

    s_strip = lv_obj_create(s_pane);              /* makes the words readable */
    lv_obj_set_style_bg_color(s_strip, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_strip, LV_OPA_50, 0);
    lv_obj_set_style_border_width(s_strip, 0, 0);
    lv_obj_set_style_radius(s_strip, 0, 0);
    lv_obj_clear_flag(s_strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    s_text = pane_label(F_20, 0xffffff);
    lv_label_set_long_mode(s_text, LV_LABEL_LONG_WRAP);   /* page_show() cuts it to fit */
    lv_obj_set_style_text_line_space(s_text, UISY(4), 0);
    s_from = pane_label(F_16, 0xffd166);
    isoms_flight_t none = { 0 };
    s_heart = ui_slides_heart(s_pane, &none);
    lv_obj_set_style_bg_opa(s_heart, LV_OPA_TRANSP, 0);
    lv_obj_align(s_heart, LV_ALIGN_BOTTOM_RIGHT, -UISX(8), -UISY(6));
    s_timer = lv_timer_create(step_cb, STEP_MS, NULL);
}
