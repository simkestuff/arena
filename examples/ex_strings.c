#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

// A copy of `s` that lives in the arena. Alignment 1: no padding between strings.
static char *arena_strdup(SKArena *a, const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = sk_arena_alloc_aligned(a, n, 1);
    if (p != NULL) memcpy(p, s, n);
    return p;
}

// x followed by y, in one new string.
static char *arena_concat(SKArena *a, const char *x, const char *y)
{
    size_t nx = strlen(x), ny = strlen(y);
    if (nx > SIZE_MAX - ny - 1) return NULL;         // the sum would overflow
    char *p = sk_arena_alloc_aligned(a, nx + ny + 1, 1);
    if (p == NULL) return NULL;
    memcpy(p, x, nx);
    memcpy(p + nx, y, ny + 1);
    return p;
}

// printf into the arena: measure first, then allocate exactly the right size.
static char *arena_printf(SKArena *a, const char *fmt, ...)
{
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int n = vsnprintf(NULL, 0, fmt, args);           // length without the terminator
    va_end(args);
    char *p = NULL;
    if (n >= 0) {
        p = sk_arena_alloc_aligned(a, (size_t)n + 1, 1);
        if (p != NULL) vsnprintf(p, (size_t)n + 1, fmt, copy);
    }
    va_end(copy);
    return p;
}

int main(void)
{
    SKArena *arena = sk_arena_create(4096);
    if (arena == NULL) return 1;

    char *first = arena_strdup(arena, "Ada");
    char *last = arena_strdup(arena, "Lovelace");
    char *full = arena_concat(arena, first, " ");
    full = arena_concat(arena, full, last);          // the old `full` stays in the arena, unused
    char *line = arena_printf(arena, "%s was born in %d (%.1f%% done)", full, 1815, 99.5);
    if (first == NULL || last == NULL || full == NULL || line == NULL) {
        sk_arena_destroy(arena);
        return 1;
    }

    printf("%s\n%s\n", full, line);
    printf("bytes used: %zu\n", sk_arena_used(arena));

    sk_arena_destroy(arena);                         // no free() for any of the strings
    return 0;
}
