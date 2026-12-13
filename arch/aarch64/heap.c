#include "arch.h"

#define HEAP_MAGIC 0x4152435448454150ULL /* "ARCTHEAP" */
#define HEAP_ALIGN 16ULL

typedef struct heap_blk {
    uint64_t         magic;
    size_t           size; /* usable payload bytes, 16-byte aligned */
    struct heap_blk *prev; /* physical predecessor block */
    uint32_t         free;
    uint32_t         _pad;
} heap_blk_t;

_Static_assert(sizeof(heap_blk_t) == 32, "heap_blk_t must be 32 bytes (16B aligned)");

static uintptr_t   g_heap_start = 0;
static uintptr_t   g_heap_end   = 0;
static heap_blk_t *g_first_blk  = NULL;
static size_t      g_heap_total = 0;
static size_t      g_heap_used  = 0;

static size_t align_up_16(size_t n) {
    if (n < HEAP_ALIGN) {
        return HEAP_ALIGN;
    }
    return (n + (HEAP_ALIGN - 1ULL)) & ~(HEAP_ALIGN - 1ULL);
}

static heap_blk_t *next_phys_blk(heap_blk_t *b) {
    uintptr_t nxt = (uintptr_t)b + sizeof(heap_blk_t) + b->size;
    if (nxt + sizeof(heap_blk_t) > g_heap_end) {
        return NULL;
    }
    return (heap_blk_t *)nxt;
}

void heap_init(uintptr_t start, uintptr_t end) {
    uintptr_t s = (start + (HEAP_ALIGN - 1ULL)) & ~(HEAP_ALIGN - 1ULL);
    uintptr_t e = end & ~(HEAP_ALIGN - 1ULL);
    if (e <= s + sizeof(heap_blk_t) + HEAP_ALIGN) {
        g_heap_start = 0;
        g_heap_end   = 0;
        g_first_blk  = NULL;
        g_heap_total = 0;
        g_heap_used  = 0;
        return;
    }

    g_heap_start = s;
    g_heap_end   = e;
    g_first_blk  = (heap_blk_t *)s;
    g_first_blk->magic = HEAP_MAGIC;
    g_first_blk->size  = (size_t)(e - s - sizeof(heap_blk_t));
    g_first_blk->prev  = NULL;
    g_first_blk->free  = 1U;
    g_first_blk->_pad  = 0U;

    g_heap_total = g_first_blk->size;
    g_heap_used  = 0;
}

void *kmalloc(size_t size) {
    if (!g_first_blk || size == 0) {
        return NULL;
    }
    size_t req = align_up_16(size);
    if (req < size) {
        return NULL;
    }

    for (heap_blk_t *b = g_first_blk; b != NULL; b = next_phys_blk(b)) {
        if (b->magic != HEAP_MAGIC) {
            uart_printf("[heap] CORRUPT block at %p (magic=0x%016lx)\n", b, b->magic);
            return NULL;
        }
        if (!b->free || b->size < req) {
            continue;
        }

        size_t remain = b->size - req;
        if (remain >= sizeof(heap_blk_t) + HEAP_ALIGN) {
            heap_blk_t *split = (heap_blk_t *)((uintptr_t)b + sizeof(heap_blk_t) + req);
            split->magic = HEAP_MAGIC;
            split->size  = remain - sizeof(heap_blk_t);
            split->prev  = b;
            split->free  = 1U;
            split->_pad  = 0U;

            heap_blk_t *after = next_phys_blk(split);
            if (after && after->magic == HEAP_MAGIC) {
                after->prev = split;
            }
            b->size = req;
        }

        b->free = 0U;
        g_heap_used += b->size;
        return (void *)((uintptr_t)b + sizeof(heap_blk_t));
    }
    return NULL;
}

void kfree(void *ptr) {
    if (!ptr || !g_first_blk) {
        return;
    }
    uintptr_t p = (uintptr_t)ptr;
    if (p < g_heap_start + sizeof(heap_blk_t) || p >= g_heap_end) {
        return;
    }
    heap_blk_t *b = (heap_blk_t *)(p - sizeof(heap_blk_t));
    if (b->magic != HEAP_MAGIC || b->free) {
        return;
    }

    b->free = 1U;
    if (g_heap_used >= b->size) {
        g_heap_used -= b->size;
    } else {
        g_heap_used = 0;
    }

    /* Coalesce with physical next block */
    heap_blk_t *nxt = next_phys_blk(b);
    if (nxt && nxt->magic == HEAP_MAGIC && nxt->free) {
        b->size += sizeof(heap_blk_t) + nxt->size;
        nxt->magic = 0;
        heap_blk_t *after = next_phys_blk(b);
        if (after && after->magic == HEAP_MAGIC) {
            after->prev = b;
        }
    }

    /* Coalesce with physical previous block */
    heap_blk_t *prv = b->prev;
    if (prv && prv->magic == HEAP_MAGIC && prv->free) {
        prv->size += sizeof(heap_blk_t) + b->size;
        b->magic = 0;
        heap_blk_t *after = next_phys_blk(prv);
        if (after && after->magic == HEAP_MAGIC) {
            after->prev = prv;
        }
    }
}

void *kcalloc(size_t nmemb, size_t size) {
    if (nmemb == 0 || size == 0) {
        return NULL;
    }
    if (nmemb > (SIZE_MAX / size)) {
        return NULL;
    }
    size_t total = nmemb * size;
    void *p = kmalloc(total);
    if (p) {
        kmemset(p, 0, total);
    }
    return p;
}

void *krealloc(void *ptr, size_t new_size) {
    if (!ptr) {
        return kmalloc(new_size);
    }
    if (new_size == 0) {
        kfree(ptr);
        return NULL;
    }
    uintptr_t p = (uintptr_t)ptr;
    if (p < g_heap_start + sizeof(heap_blk_t) || p >= g_heap_end) {
        return NULL;
    }
    heap_blk_t *b = (heap_blk_t *)(p - sizeof(heap_blk_t));
    if (b->magic != HEAP_MAGIC) {
        return NULL;
    }
    size_t req = align_up_16(new_size);
    if (b->size >= req) {
        return ptr;
    }

    void *np = kmalloc(new_size);
    if (!np) {
        return NULL;
    }
    kmemcpy(np, ptr, b->size);
    kfree(ptr);
    return np;
}

void heap_get_stats(size_t *total_out, size_t *used_out, size_t *free_out) {
    if (total_out) *total_out = g_heap_total;
    if (used_out)  *used_out  = g_heap_used;
    if (free_out)  *free_out  = (g_heap_total >= g_heap_used) ? (g_heap_total - g_heap_used) : 0;
}

/* Standard C allocator aliases if any library links against them */
void *malloc(size_t size) { return kmalloc(size); }
void  free(void *ptr) { kfree(ptr); }
void *calloc(size_t nmemb, size_t size) { return kcalloc(nmemb, size); }
void *realloc(void *ptr, size_t size) { return krealloc(ptr, size); }
