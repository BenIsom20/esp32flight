#include "jpeg_dec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

#include "extra/libs/sjpg/tjpgd.h"

typedef struct {
    const uint8_t *data;     /* the JPEG in memory, or ... */
    FILE          *f;        /* ... read from its file a little at a time */
    size_t         size;
    size_t         pos;
    uint16_t      *out;
    int            out_w;
} jpg_ctx_t;

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
    jpg_ctx_t *c = jd->device;
    if (c->f != NULL) {
        /* buf NULL: the decoder skips n bytes */
        return buf != NULL ? fread(buf, 1, n, c->f) : fseek(c->f, (long)n, SEEK_CUR) == 0 ? n : 0;
    }
    if (n > c->size - c->pos) {
        n = c->size - c->pos;
    }
    if (buf != NULL) {
        memcpy(buf, c->data + c->pos, n);
    }
    c->pos += n;
    return n;
}

static int jpg_out(JDEC *jd, void *bitmap, JRECT *rect)
{
    jpg_ctx_t *c = jd->device;
    const uint8_t *src = bitmap;
    for (int y = rect->top; y <= rect->bottom; y++) {
        uint16_t *dst = c->out + y * c->out_w + rect->left;
        for (int x = rect->left; x <= rect->right; x++) {
            uint8_t r = src[0], g = src[1], b = src[2];
            src += 3;
            *dst++ = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
        }
    }
    return 1;
}

uint16_t *jpeg_decode_rgb565(const uint8_t *data, size_t len,
                             int max_w, int max_h, int *out_w, int *out_h)
{
    void *work = malloc(8192);
    if (work == NULL) {
        return NULL;
    }
    jpg_ctx_t ctx = { .data = data, .size = len, .pos = 0 };
    JDEC jd;
    if (jd_prepare(&jd, jpg_in, work, 8192, &ctx) != JDR_OK) {
        free(work);
        return NULL;
    }
    uint8_t scale = 0;
    while (scale < 3 && ((jd.width >> scale) > max_w || (jd.height >> scale) > max_h)) {
        scale++;
    }
    *out_w = jd.width >> scale;
    *out_h = jd.height >> scale;
    ctx.out = heap_caps_malloc((size_t)*out_w * *out_h * 2, MALLOC_CAP_SPIRAM);
    ctx.out_w = *out_w;
    if (ctx.out == NULL) {
        free(work);
        return NULL;
    }
    JRESULT rc = jd_decomp(&jd, jpg_out, scale);
    free(work);
    if (rc != JDR_OK) {
        free(ctx.out);
        return NULL;
    }
    return ctx.out;
}

bool jpeg_size_file(FILE *f, int *w, int *h)
{
    void *work = malloc(8192);
    if (work == NULL || fseek(f, 0, SEEK_SET) != 0) {
        free(work);
        return false;
    }
    jpg_ctx_t ctx = { .f = f };
    JDEC jd;
    bool ok = jd_prepare(&jd, jpg_in, work, 8192, &ctx) == JDR_OK;
    if (ok) {
        *w = jd.width;
        *h = jd.height;
    }
    free(work);
    return ok && *w > 0 && *h > 0;
}

/* The decoder delivers the picture in rows of blocks. The band holds one such
 * row plus the last line of the row before, enough to scale as it comes in:
 * the picture at its own size never exists. */
typedef struct {
    jpg_ctx_t in;      /* first: jpg_in() looks for it here */
    uint8_t  *band;    /* RGB888, line 0 = the line before the current blocks */
    int       sw, sh, tw, th, y;
} jpg_scale_t;

static void scale_row(const jpg_scale_t *c, const uint8_t *a, const uint8_t *b, int fy)
{
    uint16_t *dst = c->in.out + (size_t)c->y * c->tw;
    const int32_t step = (int32_t)(((int64_t)c->sw << 16) / c->tw);
    const int32_t last = (int32_t)(c->sw - 1) << 16;
    int32_t sx = step / 2 - 32768;
    for (int x = 0; x < c->tw; x++, sx += step) {
        int32_t p = sx < 0 ? 0 : sx > last ? last : sx;
        int i = (p >> 16) * 3, fx = (p >> 8) & 255, n = p < last ? 3 : 0, v[3];
        for (int k = 0; k < 3; k++) {
            int t = a[i + k] * (256 - fx) + a[i + n + k] * fx;
            int u = b[i + k] * (256 - fx) + b[i + n + k] * fx;
            v[k] = (t * (256 - fy) + u * fy) >> 16;
        }
        dst[x] = (uint16_t)(((v[0] & 0xF8) << 8) | ((v[1] & 0xFC) << 3) | (v[2] >> 3));
    }
}

static int scale_out(JDEC *jd, void *bitmap, JRECT *r)
{
    jpg_scale_t *c = jd->device;
    const size_t line = (size_t)c->sw * 3, n = (size_t)(r->right - r->left + 1) * 3;
    const uint8_t *src = bitmap;
    for (int y = r->top; y <= r->bottom; y++, src += n) {
        memcpy(c->band + (size_t)(y - r->top + 1) * line + (size_t)r->left * 3, src, n);
    }
    if (r->right < c->sw - 1) {
        return 1;
    }
    /* a whole row of blocks: every output line that lies in it */
    const int32_t step = (int32_t)(((int64_t)c->sh << 16) / c->th);
    const int32_t last = (int32_t)(c->sh - 1) << 16;
    for (; c->y < c->th; c->y++) {
        int32_t p = step * c->y + step / 2 - 32768;
        p = p < 0 ? 0 : p > last ? last : p;
        int y0 = p >> 16, y1 = p < last ? y0 + 1 : y0;
        if (y1 > r->bottom) {
            break;
        }
        scale_row(c, c->band + (size_t)(y0 - r->top + 1) * line,
                  c->band + (size_t)(y1 - r->top + 1) * line, (p >> 8) & 255);
    }
    memcpy(c->band, c->band + (size_t)(r->bottom - r->top + 1) * line, line);
    return 1;
}

bool jpeg_decode_file(FILE *f, int tw, int th, uint16_t *out)
{
    void *work = malloc(8192);
    jpg_scale_t c = { .in = { .f = f, .out = out }, .tw = tw, .th = th };
    JDEC jd;
    bool ok = work != NULL && fseek(f, 0, SEEK_SET) == 0 &&
              jd_prepare(&jd, jpg_in, work, 8192, &c) == JDR_OK;
    if (ok) {
        uint8_t scale = 0;
        while (scale < 3 && (jd.width >> (scale + 1)) >= tw && (jd.height >> (scale + 1)) >= th) {
            scale++;
        }
        c.sw = jd.width >> scale;
        c.sh = jd.height >> scale;
        c.band = heap_caps_malloc((size_t)c.sw * 3 * 17, MALLOC_CAP_SPIRAM);
        ok = c.band != NULL && jd_decomp(&jd, scale_out, scale) == JDR_OK && c.y == th;
    }
    free(c.band);
    free(work);
    return ok;
}
