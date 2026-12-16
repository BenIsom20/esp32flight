/* Board-sized PSRAM for the desktop app: `make board` builds apkflight-board
 * with this heap, so memory runs out on the PC where it would on the device.
 *
 * One fixed arena stands in for the board's PSRAM (6,308,880 bytes on the
 * CrowPanel Advance 7.0, from /metrics; BOARD_PSRAM_KB overrides it). Like
 * ESP-IDF, it is a segregated-fit allocator, so a picture can fail for want
 * of one block big enough even when the total is there.
 *
 * Which allocations land in it follows the firmware's sdkconfig:
 *   heap_caps_* with MALLOC_CAP_SPIRAM      PSRAM only
 *   heap_caps_malloc_prefer, SPIRAM first   PSRAM, else internal
 *   plain malloc over 4096 bytes            PSRAM, else internal
 *     (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096)
 *   everything else                         internal (the PC's own heap)
 * Internal RAM is not modelled: Wi-Fi, lwIP and task stacks do not exist
 * here. A request that falls back to internal fails when it is bigger than
 * the board's largest internal block (25 KB), as it would there.
 *
 * Output on stderr, all lines start with [board-heap]: a summary every 10 s,
 * every failed allocation, and who held PSRAM each time it hit a new low. */
#ifdef BOARD_HEAP

#include <malloc.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "esp_heap_caps.h"

void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *p, size_t n);
void  __real_free(void *p);
extern char __executable_start;   /* where the program starts in memory */

#define BOARD_PSRAM_DEFAULT   6308880u      /* esp32flight_psram_total_bytes */
#define INTERNAL_LARGEST      25600u        /* esp32flight_internal_heap_largest_block */
#define ALWAYS_INTERNAL       4096u
#define TLS_SESSION_BYTES     (40u * 1024)  /* mbedTLS buffers + handshake, in PSRAM */

#define ALIGN      16u
#define MIN_BLOCK  64u
#define NBINS      64

typedef struct blk {
    size_t      prev_size;   /* the block before in memory, 0 for the first */
    size_t      size;        /* whole block with this header; bit 0 = in use */
    const char *file;        /* who asked: a source file ... */
    uintptr_t   line;        /* ... and line, or a return address when file is NULL */
} blk_t;

typedef struct fblk {        /* a free block keeps its list links after the header */
    blk_t        h;
    struct fblk *next, *prev;
} fblk_t;

#define HDR       sizeof(blk_t)
#define SIZE(b)   ((b)->size & ~(size_t)1)
#define USED(b)   ((b)->size & 1)
#define NEXT(b)   ((blk_t *)((uint8_t *)(b) + SIZE(b)))
#define PREV(b)   ((blk_t *)((uint8_t *)(b) - (b)->prev_size))

static pthread_mutex_t s_mx = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *s_base, *s_end;
static fblk_t  *s_bins[NBINS];
static size_t   s_total, s_free, s_min_free;
static size_t   s_fails;
static size_t   s_dumped_low = SIZE_MAX;

/* ---------- the arena ---------- */

static int bin_of(size_t size)
{
    return 63 - __builtin_clzll((unsigned long long)size);
}

static void bin_put(blk_t *b)
{
    fblk_t *f = (fblk_t *)b;
    int i = bin_of(SIZE(b));
    f->prev = NULL;
    f->next = s_bins[i];
    if (f->next != NULL) {
        f->next->prev = f;
    }
    s_bins[i] = f;
}

static void bin_take(blk_t *b)
{
    fblk_t *f = (fblk_t *)b;
    if (f->prev != NULL) {
        f->prev->next = f->next;
    } else {
        s_bins[bin_of(SIZE(b))] = f->next;
    }
    if (f->next != NULL) {
        f->next->prev = f->prev;
    }
}

static void arena_init(void)
{
    size_t bytes = BOARD_PSRAM_DEFAULT;
    const char *kb = getenv("BOARD_PSRAM_KB");
    if (kb != NULL && atol(kb) > 0) {
        bytes = (size_t)atol(kb) * 1024;
    }
    bytes &= ~(size_t)(ALIGN - 1);
    s_base = __real_malloc(bytes);
    if (s_base == NULL) {
        fprintf(stderr, "[board-heap] cannot reserve %zu bytes\n", bytes);
        abort();
    }
    s_end = s_base + bytes;
    blk_t *first = (blk_t *)s_base;
    first->prev_size = 0;
    first->size = bytes - HDR;
    blk_t *end = (blk_t *)(s_end - HDR);   /* a block always in use: no merging past it */
    end->prev_size = first->size;
    end->size = 1;
    bin_put(first);
    s_total = s_free = s_min_free = first->size;
}

static bool in_arena(const void *p)
{
    return (const uint8_t *)p >= s_base && (const uint8_t *)p < s_end;
}

/* s_mx held */
static void *arena_alloc(size_t n, const char *file, uintptr_t line)
{
    if (n > s_total) {
        return NULL;
    }
    size_t need = (n + HDR + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    need = need < MIN_BLOCK ? MIN_BLOCK : need;
    blk_t *b = NULL;
    int i = bin_of(need);
    for (fblk_t *f = s_bins[i]; f != NULL; f = f->next) {   /* best fit in its own bin */
        if (SIZE(&f->h) >= need && (b == NULL || SIZE(&f->h) < SIZE(b))) {
            b = &f->h;
        }
    }
    for (i++; b == NULL && i < NBINS; i++) {                /* any one in a bigger bin */
        if (s_bins[i] != NULL) {
            b = &s_bins[i]->h;
        }
    }
    if (b == NULL) {
        return NULL;
    }
    bin_take(b);
    if (SIZE(b) - need >= MIN_BLOCK) {
        blk_t *rest = (blk_t *)((uint8_t *)b + need);
        rest->size = SIZE(b) - need;
        rest->prev_size = need;
        NEXT(rest)->prev_size = rest->size;
        b->size = need;
        bin_put(rest);
    }
    b->size |= 1;
    b->file = file;
    b->line = line;
    s_free -= SIZE(b);
    if (s_free < s_min_free) {
        s_min_free = s_free;
    }
    return (uint8_t *)b + HDR;
}

/* s_mx held */
static void arena_free(void *p)
{
    blk_t *b = (blk_t *)((uint8_t *)p - HDR);
    b->size &= ~(size_t)1;
    s_free += SIZE(b);
    blk_t *n = NEXT(b);
    if (!USED(n)) {
        bin_take(n);
        b->size += SIZE(n);
    }
    if (b->prev_size != 0 && !USED(PREV(b))) {
        blk_t *pv = PREV(b);
        bin_take(pv);
        pv->size += SIZE(b);
        b = pv;
    }
    NEXT(b)->prev_size = SIZE(b);
    bin_put(b);
}

/* s_mx held */
static size_t arena_largest(void)
{
    for (int i = NBINS - 1; i >= 0; i--) {
        size_t best = 0;
        for (fblk_t *f = s_bins[i]; f != NULL; f = f->next) {
            best = SIZE(&f->h) > best ? SIZE(&f->h) : best;
        }
        if (best > 0) {
            return best - HDR;
        }
    }
    return 0;
}

/* ---------- who holds it ---------- */

typedef struct {
    const char *file;
    uintptr_t   line;
    size_t      bytes;
    int         count;
} holder_t;

#define HOLDERS 128
static holder_t s_snap[HOLDERS];
static int      s_snap_n;

/* s_mx held: group the blocks in use by where they were asked for */
static void snapshot(void)
{
    s_snap_n = 0;
    for (blk_t *b = (blk_t *)s_base; SIZE(b) != 0; b = NEXT(b)) {
        if (!USED(b)) {
            continue;
        }
        int k = 0;
        while (k < s_snap_n && !(s_snap[k].file == b->file && s_snap[k].line == b->line)) {
            k++;
        }
        if (k == s_snap_n) {
            if (s_snap_n == HOLDERS) {
                continue;
            }
            s_snap[k] = (holder_t){ b->file, b->line, 0, 0 };
            s_snap_n++;
        }
        s_snap[k].bytes += SIZE(b);
        s_snap[k].count++;
    }
}

static int by_bytes(const void *a, const void *b)
{
    size_t x = ((const holder_t *)a)->bytes, y = ((const holder_t *)b)->bytes;
    return x < y ? 1 : x > y ? -1 : 0;
}

static void where(const holder_t *h, char *out, size_t len)
{
    if (h->file != NULL) {
        const char *f = strrchr(h->file, '/');
        snprintf(out, len, "%s:%u", f != NULL ? f + 1 : h->file, (unsigned)h->line);
        return;
    }
    /* plain malloc: its place in the program, for addr2line -f -e apkflight-board */
    snprintf(out, len, "malloc from 0x%lx", (unsigned long)(h->line - (uintptr_t)&__executable_start));
}

/* without s_mx: printing may allocate */
static void print_snapshot(const char *why, size_t free_now, size_t largest)
{
    qsort(s_snap, s_snap_n, sizeof(s_snap[0]), by_bytes);
    fprintf(stderr, "[board-heap] %s: PSRAM free %zu KB, largest block %zu KB. Biggest holders:\n",
            why, free_now / 1024, largest / 1024);
    for (int i = 0; i < s_snap_n && i < 12; i++) {
        char w[160];
        where(&s_snap[i], w, sizeof(w));
        fprintf(stderr, "[board-heap]   %7zu KB  %3d x  %s\n", s_snap[i].bytes / 1024,
                s_snap[i].count, w);
    }
}

static pthread_mutex_t s_print_mx = PTHREAD_MUTEX_INITIALIZER;

/* A new low worth a report: the first one under 1 MB, then every 64 KB lower */
static void maybe_report_low(void)
{
    pthread_mutex_lock(&s_print_mx);
    pthread_mutex_lock(&s_mx);
    bool report = s_min_free < 1024 * 1024 &&
                  (s_dumped_low == SIZE_MAX || s_min_free + 64 * 1024 <= s_dumped_low);
    size_t f = s_free, l = 0;
    if (report) {
        s_dumped_low = s_min_free;
        l = arena_largest();
        snapshot();
    }
    pthread_mutex_unlock(&s_mx);
    if (report) {
        print_snapshot("new low", f, l);
    }
    pthread_mutex_unlock(&s_print_mx);
}

static void report_fail(size_t n, uint32_t caps, const char *file, uintptr_t line)
{
    pthread_mutex_lock(&s_print_mx);
    pthread_mutex_lock(&s_mx);
    s_fails++;
    size_t f = s_free, l = arena_largest();
    snapshot();
    pthread_mutex_unlock(&s_mx);
    holder_t me = { file, line, n, 1 };
    char w[160];
    where(&me, w, sizeof(w));
    fprintf(stderr, "[board-heap] FAILED: %zu KB (%zu bytes)%s at %s\n", n / 1024, n,
            caps & MALLOC_CAP_SPIRAM ? " of PSRAM" : "", w);
    static time_t last;
    if (time(NULL) - last >= 5) {      /* the list at most every 5 s */
        last = time(NULL);
        print_snapshot("at the failure", f, l);
    }
    pthread_mutex_unlock(&s_print_mx);
}

/* ---------- PSRAM and internal ---------- */

static void *psram(size_t n, const char *file, uintptr_t line)
{
    pthread_mutex_lock(&s_mx);
    void *p = arena_alloc(n, file, line);
    pthread_mutex_unlock(&s_mx);
    if (p != NULL) {
        maybe_report_low();
    }
    return p;
}

static void *internal(size_t n)
{
    return n > INTERNAL_LARGEST ? NULL : __real_malloc(n);
}

static void release(void *p)
{
    if (p == NULL) {
        return;
    }
    if (in_arena(p)) {
        pthread_mutex_lock(&s_mx);
        arena_free(p);
        pthread_mutex_unlock(&s_mx);
    } else {
        __real_free(p);
    }
}

static size_t usable(void *p)
{
    return in_arena(p) ? SIZE((blk_t *)((uint8_t *)p - HDR)) - HDR : 0;
}

void *bh_malloc(size_t n, uint32_t caps, const char *file, int line)
{
    void *p = (caps & MALLOC_CAP_SPIRAM) ? psram(n, file, (uintptr_t)line) : __real_malloc(n);
    if (p == NULL && n > 0) {
        report_fail(n, caps, file, (uintptr_t)line);
    }
    return p;
}

void *bh_calloc(size_t n, size_t size, uint32_t caps, const char *file, int line)
{
    void *p = bh_malloc(n * size, caps, file, line);
    if (p != NULL) {
        memset(p, 0, n * size);
    }
    return p;
}

void *bh_malloc_prefer(size_t n, uint32_t first, uint32_t second, const char *file, int line)
{
    void *p = (first & MALLOC_CAP_SPIRAM) ? psram(n, file, (uintptr_t)line) : internal(n);
    if (p == NULL) {
        p = (second & MALLOC_CAP_SPIRAM) ? psram(n, file, (uintptr_t)line) : internal(n);
    }
    if (p == NULL && n > 0) {
        report_fail(n, first, file, (uintptr_t)line);
    }
    return p;
}

static void *resize(void *p, size_t n, void *fresh)
{
    if (fresh != NULL && p != NULL) {
        size_t old = in_arena(p) ? usable(p) : malloc_usable_size(p);
        memcpy(fresh, p, old < n ? old : n);
        release(p);
    }
    return fresh;
}

void *bh_realloc(void *p, size_t n, uint32_t caps, const char *file, int line)
{
    if (p != NULL && !in_arena(p) && !(caps & MALLOC_CAP_SPIRAM)) {
        return __real_realloc(p, n);
    }
    if (p != NULL && n <= usable(p)) {
        return p;
    }
    return resize(p, n, bh_malloc(n, caps, file, line));
}

void bh_free(void *p)
{
    release(p);
}

size_t bh_free_size(uint32_t caps)
{
    if (!(caps & MALLOC_CAP_SPIRAM)) {
        return 61019;              /* internal: the board's reading, not modelled */
    }
    pthread_mutex_lock(&s_mx);
    size_t f = s_free;
    pthread_mutex_unlock(&s_mx);
    return f;
}

size_t bh_total_size(uint32_t caps)
{
    return (caps & MALLOC_CAP_SPIRAM) ? s_total : 266851;
}

size_t bh_largest_free_block(uint32_t caps)
{
    if (!(caps & MALLOC_CAP_SPIRAM)) {
        return INTERNAL_LARGEST;
    }
    pthread_mutex_lock(&s_mx);
    size_t l = arena_largest();
    pthread_mutex_unlock(&s_mx);
    return l;
}

size_t bh_minimum_free_size(uint32_t caps)
{
    if (!(caps & MALLOC_CAP_SPIRAM)) {
        return 23000;
    }
    pthread_mutex_lock(&s_mx);
    size_t m = s_min_free;
    pthread_mutex_unlock(&s_mx);
    return m;
}

/* What mbedTLS takes in PSRAM for one HTTPS request: curl on the PC uses
 * its own memory, so each request holds this much of the arena meanwhile. */
void *bh_tls_begin(void)
{
    return bh_malloc(TLS_SESSION_BYTES, MALLOC_CAP_SPIRAM, "(TLS session)", 0);
}

void bh_tls_end(void *p)
{
    release(p);
}

/* ---------- plain malloc (linked with --wrap) ---------- */

void *__wrap_malloc(size_t n)
{
    if (n <= ALWAYS_INTERNAL) {
        return __real_malloc(n);
    }
    uintptr_t from = (uintptr_t)__builtin_return_address(0);
    void *p = psram(n, NULL, from);
    if (p == NULL) {
        p = internal(n);
    }
    if (p == NULL) {
        report_fail(n, MALLOC_CAP_SPIRAM, NULL, from);
    }
    return p;
}

void *__wrap_calloc(size_t n, size_t size)
{
    size_t total = n * size;
    if (total <= ALWAYS_INTERNAL) {
        return __real_calloc(n, size);
    }
    uintptr_t from = (uintptr_t)__builtin_return_address(0);
    void *p = psram(total, NULL, from);
    if (p != NULL) {
        memset(p, 0, total);
        return p;
    }
    p = total > INTERNAL_LARGEST ? NULL : __real_calloc(n, size);
    if (p == NULL) {
        report_fail(total, MALLOC_CAP_SPIRAM, NULL, from);
    }
    return p;
}

void *__wrap_realloc(void *p, size_t n)
{
    if (p == NULL) {
        return __wrap_malloc(n);
    }
    if (!in_arena(p)) {
        if (n <= ALWAYS_INTERNAL) {
            return __real_realloc(p, n);
        }
        /* growing past 4 KB moves it to PSRAM, as on the board; the old
         * size is unknown here, so copy what the new one can hold from it */
        size_t old = malloc_usable_size(p);
        void *fresh = __wrap_malloc(n);
        if (fresh != NULL) {
            memcpy(fresh, p, old < n ? old : n);
            __real_free(p);
        }
        return fresh;
    }
    if (n <= usable(p)) {
        return p;
    }
    void *fresh = __wrap_malloc(n);
    return resize(p, n, fresh);
}

void __wrap_free(void *p)
{
    release(p);
}

/* ---------- summary ---------- */

static void *reporter(void *arg)
{
    (void)arg;
    for (;;) {
        sleep(10);
        pthread_mutex_lock(&s_mx);
        size_t f = s_free, l = arena_largest(), m = s_min_free, fails = s_fails;
        pthread_mutex_unlock(&s_mx);
        fprintf(stderr, "[board-heap] PSRAM free %zu KB of %zu KB, largest block %zu KB, "
                        "lowest %zu KB, failed allocations %zu\n",
                f / 1024, s_total / 1024, l / 1024, m / 1024, fails);
    }
    return NULL;
}

__attribute__((constructor)) static void board_heap_start(void)
{
    arena_init();
    fprintf(stderr, "[board-heap] PSRAM limited to %zu KB like the board\n", s_total / 1024);
    pthread_t t;
    pthread_create(&t, NULL, reporter, NULL);
    pthread_detach(t);
}

#endif /* BOARD_HEAP */
