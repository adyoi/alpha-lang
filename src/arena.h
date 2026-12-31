/* arena.h - simple bump allocator.
 *
 * All memory used by the interpreter (tokens, AST, strings, runtime values,
 * environments) is allocated from a single arena and released at once with
 * arena_free_all(). No individual free() is needed.
 */
#ifndef ALPHA_ARENA_H
#define ALPHA_ARENA_H

#include <stddef.h>

typedef struct ArenaBlock {
    struct ArenaBlock *next;
    size_t cap;
    size_t used;
    /* data bytes follow this header */
} ArenaBlock;

typedef struct Arena {
    ArenaBlock *head;
} Arena;

void  arena_init(Arena *a);
void *arena_alloc(Arena *a, size_t size);       /* uninitialized */
void *arena_alloc_zero(Arena *a, size_t size);  /* zeroed */
char *arena_strdup(Arena *a, const char *s);
char *arena_strndup(Arena *a, const char *s, size_t n);
void  arena_free_all(Arena *a);

#endif /* ALPHA_ARENA_H */
