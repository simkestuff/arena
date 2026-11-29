#include <stdint.h>
#include <stdio.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

typedef struct { _Alignas(32) float lanes[8]; } Vec8;      // needs a 32-byte aligned address

int main(void)
{
    SKArena *arena = sk_arena_create(4096);
    if (arena == NULL) return 1;

    // default alignment (alignof(max_align_t), 16 on 64-bit Linux): safe for anything, but each
    // 1-byte request is rounded up, so two of them end up 16 bytes apart
    char *a = sk_arena_alloc(arena, 1);
    char *b = sk_arena_alloc(arena, 1);
    printf("default alignment: second char is %td bytes after the first\n", b - a);

    // the type's own alignment: for char it is 1, so they sit next to each other
    char *c = SK_ARENA_NEW(arena, char);
    char *d = SK_ARENA_NEW(arena, char);
    printf("alignof(char):     second char is %td bytes after the first\n", d - c);

    // a type that needs more than max_align_t: the arena skips bytes to reach a good address
    Vec8 *v = SK_ARENA_NEW(arena, Vec8);
    printf("Vec8 address %% 32 = %lu\n", (unsigned long)((uintptr_t)v % 32));

    sk_arena_destroy(arena);
    return 0;
}
