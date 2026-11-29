#include <stdio.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

static void stats(const char *what, const SKArena *a)
{
    printf("%-28s chunks %2zu   used %5zu   capacity %5zu\n",
           what, sk_arena_chunk_count(a), sk_arena_used(a), sk_arena_capacity(a));
}

int main(void)
{
    SKArena *arena = sk_arena_create(1024);          // each normal chunk holds 1024 bytes
    if (arena == NULL) return 1;
    stats("new arena", arena);

    for (int i = 0; i < 20; i++) sk_arena_alloc(arena, 100);     // 20 x 112 bytes (100 + padding)
    stats("after 20 x 100 bytes", arena);

    sk_arena_alloc(arena, 5000);                     // bigger than a chunk: its own chunk
    stats("after one 5000-byte block", arena);

    sk_arena_alloc(arena, 100);                      // the current chunk still serves small requests
    stats("after one more 100 bytes", arena);

    sk_arena_reset(arena);                           // keeps the first chunk, frees the others
    stats("after reset", arena);

    sk_arena_destroy(arena);
    return 0;
}
