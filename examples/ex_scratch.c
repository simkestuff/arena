#include <stdio.h>
#include <string.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

static char *arena_strdup(SKArena *a, const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = sk_arena_alloc_aligned(a, n, 1);
    if (p != NULL) memcpy(p, s, n);
    return p;
}

int main(void)
{
    const char *lines[] = {
        "the quick brown fox",
        "jumps over",
        "the lazy dog again and again",
    };

    SKArena *scratch = sk_arena_create(1024);
    if (scratch == NULL) return 1;

    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        // everything for ONE line is allocated from the scratch arena ...
        char *copy = arena_strdup(scratch, lines[i]);
        char **words = sk_arena_alloc_aligned(scratch, 16 * sizeof(char *), alignof(char *));
        if (copy == NULL || words == NULL) { sk_arena_destroy(scratch); return 1; }

        size_t n = 0;
        for (char *tok = strtok(copy, " "); tok != NULL && n < 16; tok = strtok(NULL, " "))
            words[n++] = tok;

        printf("line %zu: %zu words, last \"%s\", scratch used %zu of %zu bytes\n",
               i + 1, n, words[n - 1], sk_arena_used(scratch), sk_arena_capacity(scratch));

        // ... and ONE call releases all of it, so the memory is reused for the next line
        sk_arena_reset(scratch);
    }

    sk_arena_destroy(scratch);
    return 0;
}
