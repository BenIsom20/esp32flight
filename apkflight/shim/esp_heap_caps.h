#pragma once

#include <stdint.h>
#include <stdlib.h>

#ifdef BOARD_HEAP
/* `make board`: PSRAM is a fixed arena the size of the board's
 * (platform/board_heap.c), so allocations fail here as they would there. */

#define MALLOC_CAP_8BIT     (1 << 2)
#define MALLOC_CAP_DMA      (1 << 3)
#define MALLOC_CAP_SPIRAM   (1 << 10)
#define MALLOC_CAP_INTERNAL (1 << 11)

void  *bh_malloc(size_t n, uint32_t caps, const char *file, int line);
void  *bh_calloc(size_t n, size_t size, uint32_t caps, const char *file, int line);
void  *bh_realloc(void *p, size_t n, uint32_t caps, const char *file, int line);
void  *bh_malloc_prefer(size_t n, uint32_t first, uint32_t second, const char *file, int line);
void   bh_free(void *p);
size_t bh_free_size(uint32_t caps);
size_t bh_total_size(uint32_t caps);
size_t bh_largest_free_block(uint32_t caps);
size_t bh_minimum_free_size(uint32_t caps);

#define heap_caps_malloc(size, caps)          bh_malloc(size, caps, __FILE__, __LINE__)
#define heap_caps_calloc(n, size, caps)       bh_calloc(n, size, caps, __FILE__, __LINE__)
#define heap_caps_free(p)                     bh_free(p)
#define heap_caps_realloc(p, size, caps)      bh_realloc(p, size, caps, __FILE__, __LINE__)
#define heap_caps_malloc_prefer(size, n, first, second, ...) \
    bh_malloc_prefer(size, first, second, __FILE__, __LINE__)
#define heap_caps_realloc_prefer(p, size, n, first, ...) \
    bh_realloc(p, size, first, __FILE__, __LINE__)

#define heap_caps_get_free_size(caps)          bh_free_size(caps)
#define heap_caps_get_total_size(caps)         bh_total_size(caps)
#define heap_caps_get_largest_free_block(caps) bh_largest_free_block(caps)
#define heap_caps_get_minimum_free_size(caps)  bh_minimum_free_size(caps)

/* one HTTPS request: what mbedTLS would hold in PSRAM meanwhile */
void *bh_tls_begin(void);
void  bh_tls_end(void *p);
#define BOARD_TLS_BEGIN() void *board_tls_ = bh_tls_begin()
#define BOARD_TLS_END()   bh_tls_end(board_tls_)

#else

/* Desktop has one heap; the caps flags are decoration. */

#define MALLOC_CAP_SPIRAM   0
#define MALLOC_CAP_INTERNAL 0
#define MALLOC_CAP_8BIT     0
#define MALLOC_CAP_DMA      0

#define heap_caps_malloc(size, caps)              malloc(size)
#define heap_caps_calloc(n, size, caps)           calloc(n, size)
#define heap_caps_free(p)                         free(p)
#define heap_caps_realloc(p, size, caps)          realloc(p, size)
#define heap_caps_malloc_prefer(size, n, ...)     malloc(size)
#define heap_caps_realloc_prefer(p, size, n, ...) realloc(p, size)

#define heap_caps_get_free_size(caps)           (64u * 1024 * 1024)
#define heap_caps_get_total_size(caps)          (64u * 1024 * 1024)
#define heap_caps_get_largest_free_block(caps)  (64u * 1024 * 1024)

#define BOARD_TLS_BEGIN() do { } while (0)
#define BOARD_TLS_END()   do { } while (0)

static inline size_t heap_caps_get_minimum_free_size(uint32_t caps)
{
    (void)caps;
    return 0;
}

#endif
