#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

typedef struct { double x, y; } Point;

typedef struct {
    const char *name;        // points into the same arena
    int age;
    Point home;
} Person;

static char *arena_strdup(SKArena *a, const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = sk_arena_alloc_aligned(a, n, 1);
    if (p != NULL) memcpy(p, s, n);
    return p;
}

// One object with SK_ARENA_NEW: correctly sized AND aligned for its type.
static Person *person_new(SKArena *a, const char *name, int age, Point home)
{
    Person *p = SK_ARENA_NEW(a, Person);
    if (p == NULL) return NULL;
    p->name = arena_strdup(a, name);
    if (p->name == NULL) return NULL;
    p->age = age;
    p->home = home;
    return p;
}

// An array of n elements, with the overflow check that n * size needs.
static void *arena_array(SKArena *a, size_t elem_size, size_t align, size_t n)
{
    if (n != 0 && elem_size > SIZE_MAX / n) return NULL;
    return sk_arena_alloc_aligned(a, elem_size * n, align);
}
#define ARENA_ARRAY(arena, type, n) ((type *)arena_array((arena), sizeof(type), alignof(type), (n)))

int main(void)
{
    SKArena *arena = sk_arena_create(4096);
    if (arena == NULL) return 1;

    Person *ada = person_new(arena, "Ada", 36, (Point){51.5, -0.1});
    Person *alan = person_new(arena, "Alan", 41, (Point){52.2, 0.1});
    if (ada == NULL || alan == NULL) { sk_arena_destroy(arena); return 1; }
    printf("%s, %d, home (%.1f, %.1f)\n", ada->name, ada->age, ada->home.x, ada->home.y);
    printf("%s, %d, home (%.1f, %.1f)\n", alan->name, alan->age, alan->home.x, alan->home.y);

    // an array of structs; the _zero variant gives zeroed memory (like calloc)
    size_t n = 4;
    Point *path = ARENA_ARRAY(arena, Point, n);
    if (path == NULL) { sk_arena_destroy(arena); return 1; }
    for (size_t i = 0; i < n; i++) path[i] = (Point){(double)i, (double)(i * i)};
    printf("path[3] = (%.0f, %.0f)\n", path[3].x, path[3].y);

    int *counters = sk_arena_alloc_zero_aligned(arena, 8 * sizeof(int), alignof(int));
    if (counters == NULL) { sk_arena_destroy(arena); return 1; }
    counters[2]++;
    printf("counters: %d %d %d (rest zero)\n", counters[0], counters[1], counters[2]);

    sk_arena_destroy(arena);
    return 0;
}
