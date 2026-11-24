// test.c - tests for the arena allocator, for both versions.
//
//   v1 (fixed capacity: alloc returns NULL when the arena is full):
//     gcc -std=c11 -Wall -Wextra -g -fsanitize=address,undefined test.c -o test && ./test
//
//   v2 (grows by chunks: alloc keeps succeeding):
//     gcc -std=c11 -Wall -Wextra -g -fsanitize=address,undefined -DARENA_V2 test.c -o test && ./test
//
// Keep the sanitizers on: they catch out-of-bounds writes (every test fills the
// blocks it gets), misaligned access, and leaks. Do NOT build with -DNDEBUG:
// it removes every assert and the tests would pass without checking anything.
//
// WHAT THE TESTS ASSUME ABOUT THE API (see arena.h):
//   sk_arena_create(n)   v1: capacity of n bytes.  v2: chunk size of n bytes.
//                        Returns NULL for 0 and for sizes that can't be allocated.
//   sk_arena_reset       void. Everything allocated before becomes invalid.
//   sk_arena_alloc*      NULL if the request can't be satisfied. Size 0 returns a
//                        non-NULL pointer and changes nothing.
//   sk_arena_used        bytes used so far, padding included, never decreasing
//                        until a reset.
//   sk_arena_capacity    v1: the capacity. v2: total reserved bytes (>= chunk size).
//   v2 only: size_t sk_arena_chunk_count(const SKArena *)  (number of chunks).
//   v2 design decisions that are tested (delete the test if you decide otherwise):
//     - reset keeps exactly ONE chunk and frees the others
//     - an oversized request gets its own chunk, linked BEHIND the current one, so
//       the current chunk keeps serving small requests from its leftover space

#ifdef NDEBUG
#error "test.c relies on assert(); do not compile it with -DNDEBUG"
#endif

#include <assert.h>
#include <stdalign.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARENA_IMPLEMENTATION
#include "arena.h"

#ifdef ARENA_V2
#define GROWS 1
#else
#define GROWS 0
#endif

// AddressSanitizer aborts when malloc is asked for an absurd size (the huge-size
// tests do that on purpose). This hook, which ASan looks for by name, makes
// malloc return NULL instead, so no environment variable is needed. ASan still
// prints a "failed to allocate ..." warning for each such call: that is expected.
const char *__asan_default_options(void)
{
    return "allocator_may_return_null=1";
}


// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static const size_t ALIGNS[] = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096};
#define N_ALIGNS (sizeof ALIGNS / sizeof ALIGNS[0])

#if GROWS
static size_t g_chunk_size = 4096;      // v2 only: chunk size used by make_arena()
#endif

// An arena for a test that needs room for about `bytes` bytes of allocations.
// v1: exactly that capacity. v2: small chunks, so the arena has to grow.
static SKArena *make_arena(size_t bytes)
{
#if GROWS
    (void)bytes;
    return sk_arena_create(g_chunk_size);
#else
    return sk_arena_create(bytes);
#endif
}

static bool is_aligned(const void *p, size_t align)
{
    return (uintptr_t)p % align == 0;
}

static bool all_bytes_equal(const void *p, size_t n, unsigned char value)
{
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++)
        if (b[i] != value) return false;
    return true;
}

static size_t rnd(size_t lo, size_t hi)     // random number in [lo, hi]
{
    return lo + (size_t)rand() % (hi - lo + 1);
}

typedef struct {
    unsigned char *p;
    size_t size;
    unsigned char pattern;
} Block;

static int cmp_blocks(const void *a, const void *b)
{
    uintptr_t pa = (uintptr_t)((const Block *)a)->p;
    uintptr_t pb = (uintptr_t)((const Block *)b)->p;
    return (pa > pb) - (pa < pb);
}

// Every block still holds its pattern, and no two blocks overlap.
static void verify_blocks(Block *blocks, size_t n)
{
    for (size_t i = 0; i < n; i++)
        assert(all_bytes_equal(blocks[i].p, blocks[i].size, blocks[i].pattern));

    Block *sorted = malloc(n * sizeof(Block) + 1);
    assert(sorted != NULL);
    memcpy(sorted, blocks, n * sizeof(Block));
    qsort(sorted, n, sizeof(Block), cmp_blocks);
    for (size_t i = 0; i + 1 < n; i++)
        assert(sorted[i].p + sorted[i].size <= sorted[i + 1].p);
    free(sorted);
}


// ---------------------------------------------------------------------------
// Creation and destruction
// ---------------------------------------------------------------------------

static void test_create_invalid(void)
{
    assert(sk_arena_create(0) == NULL);
    assert(sk_arena_create(SIZE_MAX) == NULL);
    // sizes where header + size would overflow, or where malloc has to fail
    size_t near_max[] = {1, 2, 7, 16, 23, 24, 25, 31, 32, 33, 48, 64};
    for (size_t i = 0; i < sizeof near_max / sizeof near_max[0]; i++)
        assert(sk_arena_create(SIZE_MAX - near_max[i]) == NULL);
}

static void test_create_and_destroy(void)
{
    size_t sizes[] = {1, 100, 4096, 1u << 20};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        SKArena *a = sk_arena_create(sizes[i]);
        assert(a != NULL);
        assert(sk_arena_used(a) == 0);
#if GROWS
        assert(sk_arena_capacity(a) >= sizes[i]);
        assert(sk_arena_chunk_count(a) == 1);
#else
        assert(sk_arena_capacity(a) == sizes[i]);
#endif
        sk_arena_destroy(a);
    }
    sk_arena_destroy(NULL);                   // must do nothing
}


// ---------------------------------------------------------------------------
// Alignment
// ---------------------------------------------------------------------------

static void test_alignment_sweep(void)
{
    size_t sizes[] = {1, 2, 3, 5, 7, 8, 13, 16, 31, 64, 100, 257};
    size_t n_sizes = sizeof sizes / sizeof sizes[0];
    SKArena *a = make_arena(4u << 20);
    assert(a != NULL);

    for (size_t ai = 0; ai < N_ALIGNS; ai++)
        for (size_t si = 0; si < n_sizes; si++)
            for (int rep = 0; rep < 3; rep++) {
                // a 1-byte allocation first, so the cursor is rarely aligned
                unsigned char *odd = sk_arena_alloc_aligned(a, 1, 1);
                assert(odd != NULL);
                *odd = 0x5A;

                unsigned char *p = sk_arena_alloc_aligned(a, sizes[si], ALIGNS[ai]);
                assert(p != NULL);
                assert(is_aligned(p, ALIGNS[ai]));
                memset(p, 0xCD, sizes[si]);   // the sanitizer checks the whole block
                assert(*odd == 0x5A);         // and the writes did not reach the neighbor
            }
    sk_arena_destroy(a);
}

static void test_default_alignment(void)
{
    SKArena *a = make_arena(1u << 20);
    assert(a != NULL);

    // two 1-byte default allocations are alignof(max_align_t) apart: the waste
    // of the default alignment, written down as a test
    unsigned char *p1 = sk_arena_alloc(a, 1);
    unsigned char *p2 = sk_arena_alloc(a, 1);
    assert(p1 != NULL && p2 != NULL);
    assert(is_aligned(p1, alignof(max_align_t)));
    assert((uintptr_t)p2 - (uintptr_t)p1 == alignof(max_align_t));

    for (size_t size = 1; size <= 100; size++) {
        void *p = sk_arena_alloc(a, size);
        assert(p != NULL);
        assert(is_aligned(p, alignof(max_align_t)));
        memset(p, 0x11, size);
    }
    sk_arena_destroy(a);
}

typedef struct {
    _Alignas(64) char bytes[10];
} Aligned64;

static void test_typed_new(void)
{
    SKArena *a = make_arena(1u << 16);
    assert(a != NULL);

    // char has alignment 1, so two of them sit next to each other: tight packing
    char *c1 = SK_ARENA_NEW(a, char);
    char *c2 = SK_ARENA_NEW(a, char);
    assert(c1 != NULL && c2 != NULL);
    assert(c2 == c1 + 1);
    *c1 = 'x';
    *c2 = 'y';

    int *i = SK_ARENA_NEW(a, int);
    double *d = SK_ARENA_NEW(a, double);
    long long *ll = SK_ARENA_NEW(a, long long);
    Aligned64 *big = SK_ARENA_NEW(a, Aligned64);
    assert(i != NULL && d != NULL && ll != NULL && big != NULL);
    assert(is_aligned(i, alignof(int)));
    assert(is_aligned(d, alignof(double)));
    assert(is_aligned(ll, alignof(long long)));
    assert(is_aligned(big, 64));
    *i = 42;
    *d = 2.5;
    *ll = -7;
    memset(big->bytes, 1, sizeof big->bytes);

    assert(*c1 == 'x' && *c2 == 'y' && *i == 42 && *d == 2.5 && *ll == -7);
    sk_arena_destroy(a);
}


// ---------------------------------------------------------------------------
// Contents: no overlap, nothing corrupted
// ---------------------------------------------------------------------------

#define NBLOCKS 3000

static void test_no_overlap_patterns(void)
{
    SKArena *a = make_arena(4u << 20);
    assert(a != NULL);
    Block *blocks = calloc(NBLOCKS, sizeof(Block));
    assert(blocks != NULL);

    srand(1);
    for (size_t i = 0; i < NBLOCKS; i++) {
        size_t size = rnd(1, 300);
        size_t align = ALIGNS[rnd(0, 8)];          // 1 .. 256
        unsigned char *p = sk_arena_alloc_aligned(a, size, align);
        assert(p != NULL);
        assert(is_aligned(p, align));
        blocks[i] = (Block){ p, size, (unsigned char)(i * 31 + 7) };
        memset(p, blocks[i].pattern, size);
    }
    verify_blocks(blocks, NBLOCKS);

    free(blocks);
    sk_arena_destroy(a);
}


// ---------------------------------------------------------------------------
// Zeroing
// ---------------------------------------------------------------------------

static void test_alloc_zero(void)
{
    SKArena *a = make_arena(1u << 20);
    assert(a != NULL);

    // dirty the memory, reset, and check that alloc_zero really zeroes it
    for (size_t round = 0; round < 3; round++) {
        for (size_t size = 1; size <= 300; size += 7) {
            unsigned char *p = sk_arena_alloc_aligned(a, size, 1);
            assert(p != NULL);
            memset(p, 0xAB, size);
        }
        sk_arena_reset(a);

        for (size_t size = 1; size <= 300; size += 7)
            for (size_t ai = 0; ai < 8; ai++) {
                unsigned char *z = sk_arena_alloc_zero_aligned(a, size, ALIGNS[ai]);
                assert(z != NULL);
                assert(is_aligned(z, ALIGNS[ai]));
                assert(all_bytes_equal(z, size, 0));
                memset(z, 0xAB, size);       // dirty it again for the next round
            }
        unsigned char *dz = sk_arena_alloc_zero(a, 100);
        assert(dz != NULL && all_bytes_equal(dz, 100, 0));
        sk_arena_reset(a);
    }
    sk_arena_destroy(a);
}


// ---------------------------------------------------------------------------
// Sizes: zero, huge
// ---------------------------------------------------------------------------

static void test_zero_size(void)
{
    SKArena *a = make_arena(1u << 16);
    assert(a != NULL);

    for (int phase = 0; phase < 2; phase++) {
        size_t before = sk_arena_used(a);
        for (size_t ai = 0; ai < N_ALIGNS; ai++) {
            assert(sk_arena_alloc_aligned(a, 0, ALIGNS[ai]) != NULL);
            assert(sk_arena_alloc_zero_aligned(a, 0, ALIGNS[ai]) != NULL);
            assert(sk_arena_used(a) == before);       // nothing is used
        }
        assert(sk_arena_alloc(a, 0) != NULL);
        assert(sk_arena_used(a) == before);

        void *p = sk_arena_alloc(a, 3);               // and the arena still works
        assert(p != NULL);
        memset(p, 1, 3);
    }
    sk_arena_destroy(a);
}

static void test_huge_sizes(void)
{
    SKArena *a = make_arena(1000);
    assert(a != NULL);

    // sizes near SIZE_MAX must fail cleanly: adding the padding (or a chunk
    // header) to them wraps around, which is the classic overflow bug
    for (size_t ai = 0; ai < N_ALIGNS; ai++)
        for (size_t k = 0; k <= 64; k++) {
            size_t before = sk_arena_used(a);
            assert(sk_arena_alloc_aligned(a, SIZE_MAX - k, ALIGNS[ai]) == NULL);
            assert(sk_arena_alloc_zero_aligned(a, SIZE_MAX - k, ALIGNS[ai]) == NULL);
            assert(sk_arena_used(a) == before);       // nothing was consumed
        }
    assert(sk_arena_alloc(a, SIZE_MAX) == NULL);
    assert(sk_arena_alloc_zero(a, SIZE_MAX) == NULL);

    void *p = sk_arena_alloc_aligned(a, 16, 16);      // still usable afterwards
    assert(p != NULL && is_aligned(p, 16));
    memset(p, 2, 16);
    sk_arena_destroy(a);
}


// ---------------------------------------------------------------------------
// Reset and accounting
// ---------------------------------------------------------------------------

static void test_reset(void)
{
    SKArena *a = make_arena(1u << 16);
    assert(a != NULL);

    void *first = sk_arena_alloc(a, 100);
    assert(first != NULL);
    assert(sk_arena_used(a) >= 100);

    for (int round = 0; round < 50; round++) {
        for (size_t i = 0; i < 20; i++) {
            void *p = sk_arena_alloc(a, 100);
            assert(p != NULL);
            memset(p, round, 100);
        }
        sk_arena_reset(a);
        assert(sk_arena_used(a) == 0);

        void *again = sk_arena_alloc(a, 100);         // memory is reused from the start
        assert(again == first);
    }
    sk_arena_reset(a);
    sk_arena_reset(a);                                // twice in a row is fine
    assert(sk_arena_used(a) == 0);
    sk_arena_destroy(a);
}

static void test_used_accounting(void)
{
    SKArena *a = make_arena(4u << 20);
    assert(a != NULL);

    srand(2);
    size_t sum_sizes = 0, sum_slack = 0, last_used = 0;
    for (int i = 0; i < 1000; i++) {
        size_t size = rnd(1, 200);
        size_t align = ALIGNS[rnd(0, 7)];             // 1 .. 128
        void *p = sk_arena_alloc_aligned(a, size, align);
        assert(p != NULL);
        memset(p, 3, size);

        sum_sizes += size;
        sum_slack += align - 1;
        size_t used = sk_arena_used(a);
        assert(used >= last_used);                    // never decreases
        assert(used >= sum_sizes);                    // padding only adds to it
#if !GROWS
        assert(used <= sum_sizes + sum_slack);        // at most align - 1 bytes of padding each
#endif
        last_used = used;
    }
    sk_arena_destroy(a);
}


// ---------------------------------------------------------------------------
// Randomized test: random requests and resets, checked against a simple model
// (a list of live blocks, each filled with its own pattern)
// ---------------------------------------------------------------------------

#define MAX_LIVE 400

static void random_test_seed(unsigned seed, int steps)
{
    SKArena *a = make_arena(2u << 20);
    assert(a != NULL);
    Block live[MAX_LIVE];
    size_t n_live = 0;
    size_t successes = 0;

    srand(seed);
    for (int step = 0; step < steps; step++) {
        size_t op = rnd(0, 99);

        if (op < 4 || n_live == MAX_LIVE) {           // reset (also when the model is full)
            verify_blocks(live, n_live);
            sk_arena_reset(a);
            assert(sk_arena_used(a) == 0);
            n_live = 0;
            continue;
        }

        size_t size = rnd(1, 400);
        size_t align = ALIGNS[rnd(0, 7)];             // 1 .. 128
        bool zero = (op >= 4 && op < 12);
        unsigned char *p = zero ? sk_arena_alloc_zero_aligned(a, size, align)
                                : sk_arena_alloc_aligned(a, size, align);
        if (p == NULL) {
#if GROWS
            assert(!"a growing arena must not fail for a request this small");
#else
            // a fixed arena may be full: check the model, start over
            verify_blocks(live, n_live);
            sk_arena_reset(a);
            n_live = 0;
            continue;
#endif
        }

        assert(is_aligned(p, align));
        if (zero) assert(all_bytes_equal(p, size, 0));
        for (size_t i = 0; i < n_live; i++)           // no overlap with any live block
            assert(p + size <= live[i].p || live[i].p + live[i].size <= p);

        unsigned char pattern = (unsigned char)(step * 13 + 1);
        memset(p, pattern, size);
        live[n_live++] = (Block){ p, size, pattern };
        successes++;

        if (step % 64 == 0) verify_blocks(live, n_live);
    }
    verify_blocks(live, n_live);
    assert(successes > (size_t)steps / 2);
    sk_arena_destroy(a);
}

static void test_randomized(void)
{
    for (unsigned seed = 1; seed <= 5; seed++)
        random_test_seed(seed, 20000);
}


#if !GROWS
// ---------------------------------------------------------------------------
// v1 only: a fixed arena fills up
// ---------------------------------------------------------------------------

static void test_v1_full_arena(void)
{
    SKArena *a = sk_arena_create(256);
    assert(a != NULL);

    unsigned char *p = sk_arena_alloc_aligned(a, 256, 1);   // exactly the capacity
    assert(p != NULL);
    memset(p, 0x77, 256);                                   // all of it is really ours
    assert(sk_arena_used(a) == 256);

    assert(sk_arena_alloc_aligned(a, 1, 1) == NULL);        // full now
    assert(sk_arena_alloc_zero_aligned(a, 1, 1) == NULL);   // must not crash on NULL
    assert(sk_arena_alloc(a, 16) == NULL);
    assert(sk_arena_alloc_aligned(a, 0, 8) != NULL);        // size 0 still succeeds
    assert(sk_arena_used(a) == 256);
    assert(all_bytes_equal(p, 256, 0x77));                  // the failures changed nothing

    sk_arena_reset(a);                                      // reset makes it usable again
    assert(sk_arena_alloc_aligned(a, 256, 1) == p);
    sk_arena_destroy(a);
}

static void test_v1_padding_counts_against_capacity(void)
{
    SKArena *a = sk_arena_create(1000);
    assert(a != NULL);

    void *one = sk_arena_alloc_aligned(a, 1, 1);            // cursor is now misaligned
    assert(one != NULL);
    size_t before = sk_arena_used(a);
    size_t left = sk_arena_capacity(a) - before;

    // the block would fit without the padding, but not with it
    assert(sk_arena_alloc_aligned(a, left, 64) == NULL);
    assert(sk_arena_used(a) == before);                     // and nothing was consumed

    // with the worst case padding (63 bytes) set aside, it fits
    unsigned char *p = sk_arena_alloc_aligned(a, left - 63, 64);
    assert(p != NULL && is_aligned(p, 64));
    memset(p, 9, left - 63);
    sk_arena_destroy(a);
}

static void test_v1_fill_with_small_blocks(void)
{
    SKArena *a = sk_arena_create(1000);
    assert(a != NULL);

    size_t count = 0;
    unsigned char *p;
    while ((p = sk_arena_alloc_aligned(a, 8, 8)) != NULL) {
        memset(p, 0xEE, 8);
        count++;
    }
    assert(count >= (1000 - 8) / 8 - 1 && count <= 1000 / 8);   // nearly all of it was usable
    assert(sk_arena_used(a) <= sk_arena_capacity(a));
    sk_arena_destroy(a);
}
#endif


#if GROWS
// ---------------------------------------------------------------------------
// v2 only: growth by chunks
// ---------------------------------------------------------------------------

static void test_v2_growth_keeps_old_blocks(void)
{
    SKArena *a = sk_arena_create(g_chunk_size);
    assert(a != NULL);

    // allocate about 40 chunks' worth of memory, in blocks that cross boundaries
    size_t size = g_chunk_size / 5 + 1;
    size_t n = 200;
    Block *blocks = calloc(n, sizeof(Block));
    assert(blocks != NULL);
    for (size_t i = 0; i < n; i++) {
        unsigned char *p = sk_arena_alloc(a, size);
        assert(p != NULL);
        blocks[i] = (Block){ p, size, (unsigned char)(i + 1) };
        memset(p, blocks[i].pattern, size);
    }
    assert(sk_arena_chunk_count(a) > 1);
    assert(sk_arena_capacity(a) >= g_chunk_size * sk_arena_chunk_count(a) / 2);

    // growing never moved or damaged anything handed out earlier
    verify_blocks(blocks, n);

    free(blocks);
    sk_arena_destroy(a);
}

static void test_v2_oversized_request(void)
{
    SKArena *a = sk_arena_create(g_chunk_size);
    assert(a != NULL);

    for (size_t ai = 0; ai < N_ALIGNS; ai++) {
        size_t size = g_chunk_size * 3 + 5;                 // bigger than one chunk
        unsigned char *p = sk_arena_alloc_aligned(a, size, ALIGNS[ai]);
        assert(p != NULL);
        assert(is_aligned(p, ALIGNS[ai]));
        memset(p, 0x42, size);                              // all of it is ours
    }
    sk_arena_destroy(a);
}

static void test_v2_oversized_chunk_linked_behind(void)
{
    // DESIGN DECISION 4: an oversized request gets its own chunk, but the current
    // chunk stays current, so small requests keep using its leftover space.
    SKArena *a = sk_arena_create(g_chunk_size);
    assert(a != NULL);

    unsigned char *s1 = sk_arena_alloc(a, 8);
    assert(s1 != NULL);
    assert(sk_arena_chunk_count(a) == 1);

    void *big = sk_arena_alloc(a, g_chunk_size * 4);        // does not fit in any normal chunk
    assert(big != NULL);
    assert(sk_arena_chunk_count(a) == 2);

    unsigned char *s2 = sk_arena_alloc(a, 8);               // comes from the first chunk
    assert(s2 != NULL);
    assert(s2 == s1 + alignof(max_align_t));
    assert(sk_arena_chunk_count(a) == 2);                   // no third chunk was needed

    sk_arena_destroy(a);
}

static void test_v2_reset_keeps_one_chunk(void)
{
    SKArena *a = sk_arena_create(g_chunk_size);
    assert(a != NULL);

    void *first = sk_arena_alloc(a, 16);
    assert(first != NULL);

    for (int round = 0; round < 5; round++) {
        for (size_t i = 0; i < 100; i++) {
            void *p = sk_arena_alloc(a, g_chunk_size / 3);
            assert(p != NULL);
            memset(p, round, g_chunk_size / 3);
        }
        void *big = sk_arena_alloc(a, g_chunk_size * 2);    // add an oversized chunk too
        assert(big != NULL);
        assert(sk_arena_chunk_count(a) > 2);

        sk_arena_reset(a);
        assert(sk_arena_chunk_count(a) == 1);               // the others were freed
        assert(sk_arena_used(a) == 0);
        assert(sk_arena_alloc(a, 16) == first);             // and the first one is reused
        sk_arena_reset(a);
    }
    sk_arena_destroy(a);                                    // LeakSanitizer checks the rest
}

static void test_v2_alignment_across_chunks(void)
{
    SKArena *a = sk_arena_create(g_chunk_size);
    assert(a != NULL);

    srand(3);
    for (int i = 0; i < 2000; i++) {
        size_t size = rnd(1, g_chunk_size / 2);
        size_t align = ALIGNS[rnd(0, N_ALIGNS - 1)];        // 1 .. 4096
        unsigned char *p = sk_arena_alloc_aligned(a, size, align);
        assert(p != NULL);
        assert(is_aligned(p, align));
        memset(p, 0x33, size);
    }
    assert(sk_arena_chunk_count(a) > 1);
    sk_arena_destroy(a);
}
#endif


// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

#define RUN(test) do { printf("  %-48s", #test); fflush(stdout); \
                       test(); puts("ok"); } while (0)

static void run_all(void)
{
    RUN(test_create_invalid);
    RUN(test_create_and_destroy);
    RUN(test_alignment_sweep);
    RUN(test_default_alignment);
    RUN(test_typed_new);
    RUN(test_no_overlap_patterns);
    RUN(test_alloc_zero);
    RUN(test_zero_size);
    RUN(test_huge_sizes);
    RUN(test_reset);
    RUN(test_used_accounting);
    RUN(test_randomized);
#if !GROWS
    RUN(test_v1_full_arena);
    RUN(test_v1_padding_counts_against_capacity);
    RUN(test_v1_fill_with_small_blocks);
#else
    RUN(test_v2_growth_keeps_old_blocks);
    RUN(test_v2_oversized_request);
    RUN(test_v2_oversized_chunk_linked_behind);
    RUN(test_v2_reset_keeps_one_chunk);
    RUN(test_v2_alignment_across_chunks);
#endif
}

int main(void)
{
#if GROWS
    // the whole suite runs with several chunk sizes: small chunks force many
    // chunk changes, large ones exercise the normal path
    size_t chunk_sizes[] = {512, 4096, 65536};
    for (size_t i = 0; i < sizeof chunk_sizes / sizeof chunk_sizes[0]; i++) {
        g_chunk_size = chunk_sizes[i];
        printf("chunk size %zu:\n", g_chunk_size);
        run_all();
    }
#else
    puts("fixed-capacity arena (v1):");
    run_all();
#endif
    puts("all tests passed");
    return 0;
}
