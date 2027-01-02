#include "arena.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define ARENA_ALIGN 16u
#define ARENA_BLOCK_MIN 8192u

static size_t align_up(size_t n, size_t align) {
    size_t rem = n % align;
    if (rem == 0) return n;
    size_t pad = align - rem;
    if (n > SIZE_MAX - pad) return SIZE_MAX; /* overflow sentinel */
    return n + pad;
}

void arena_init(Arena *a) {
    a->head = NULL;
}

static ArenaBlock *arena_block_new(ArenaBlock *next, size_t cap) {
    ArenaBlock *b = (ArenaBlock *)malloc(sizeof(ArenaBlock) + cap);
    if (!b) return NULL;
    b->next = next;
    b->cap = cap;
    b->used = 0;
    return b;
}

void *arena_alloc(Arena *a, size_t size) {
    if (!a) return NULL;
    size_t need = align_up(size ? size : 1, ARENA_ALIGN);
    if (need == SIZE_MAX) return NULL; /* requested size too large */

    int need_new = !a->head;
    if (!need_new) {
        if (a->head->used > a->head->cap) {
            need_new = 1; /* invariant broken; do not underflow cap-used */
        } else {
            size_t avail = a->head->cap - a->head->used;
            if (need > avail) need_new = 1;
        }
    }
    if (need_new) {
        size_t cap = need > ARENA_BLOCK_MIN ? need : ARENA_BLOCK_MIN;
        if (cap > SIZE_MAX - sizeof(ArenaBlock)) return NULL;
        ArenaBlock *b = arena_block_new(a->head, cap);
        if (!b) return NULL; /* out of memory */
        a->head = b;
    }

    void *p = (void *)((unsigned char *)(a->head + 1) + a->head->used);
    a->head->used += need;
    return p;
}

void *arena_alloc_zero(Arena *a, size_t size) {
    void *p = arena_alloc(a, size);
    if (p) memset(p, 0, size);
    return p;
}

char *arena_strdup(Arena *a, const char *s) {
    size_t n = strlen(s);
    char *p = (char *)arena_alloc(a, n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

char *arena_strndup(Arena *a, const char *s, size_t n) {
    char *p = (char *)arena_alloc(a, n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

void arena_free_all(Arena *a) {
    ArenaBlock *b = a->head;
    while (b) {
        ArenaBlock *next = b->next;
        free(b);
        b = next;
    }
    a->head = NULL;
}
