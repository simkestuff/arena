#include <stdio.h>
#include <string.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

int main(void)
{
    SKArena *arena = sk_arena_create(4096);          // chunks of 4096 data bytes
    if (arena == NULL) return 1;

    int *squares = sk_arena_alloc_aligned(arena, 5 * sizeof(int), alignof(int));
    char *greeting = sk_arena_alloc_aligned(arena, 6, 1);   // chars need no alignment
    if (squares == NULL || greeting == NULL) {
        sk_arena_destroy(arena);
        return 1;                                    // out of memory
    }

    for (int i = 0; i < 5; i++) squares[i] = i * i;
    memcpy(greeting, "hello", 6);
    printf("%s: %d %d %d %d %d\n", greeting,
           squares[0], squares[1], squares[2], squares[3], squares[4]);

    sk_arena_destroy(arena);                         // one call frees everything
    return 0;
}
