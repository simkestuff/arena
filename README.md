# skarena: a growing arena allocator for C (single header)

An arena (also called a bump allocator) hands out memory by moving a pointer
forward, and gives it all back at once. Allocating is a few instructions, there
is no per-object bookkeeping, and there is no `free` for each object. This one
grows by adding chunks when it runs out of room, so allocation does not fail
just because the first block was too small. It is a single header, and a
learning project, so the code is short and meant to be read.

This README is also a reminder to future me: how it works, how to use it, and
what it can't do.

## Contents

- [Project layout](#project-layout)
- [Using the library](#using-the-library)
- [API reference](#api-reference)
- [Examples](#examples)
- [How it works](#how-it-works)
- [Limitations](#limitations)
- [Tests](#tests)
- [Development notes](#development-notes)
- [Possible next steps](#possible-next-steps)

## Project layout

```
.
├── src/
│   ├── arena.h       # the whole library: declarations and implementation
│   └── test.c        # tests, with their own main(); not part of the library
├── examples/         # the programs shown in this README
└── README.md
```

The library is the single file `arena.h`. It needs only the C standard library,
never prints anything, and requires **C11** (`stdalign.h`, `max_align_t`). Built
and tested with GCC 13 on 64-bit Linux, with `-std=c11 -Wall -Wextra -pedantic`.

## Using the library

### The one rule: where the implementation goes

`arena.h` is both the header and the implementation. The function bodies are
only compiled where you ask for them:

- In **exactly one** `.c` file, define `ARENA_IMPLEMENTATION` before including
  the header.
- In **every other** file, include it without the define.

```c
#define ARENA_IMPLEMENTATION      // only in ONE .c file
#include "arena.h"
```

| Mistake | What you see |
|---|---|
| `ARENA_IMPLEMENTATION` defined in two files | "multiple definition" errors when linking |
| `ARENA_IMPLEMENTATION` defined in no file | "undefined reference to `sk_arena_create`" when linking |

Including the header twice in the file that has the define is harmless, because
the implementation part has its own guard (`ARENA_IMPLEMENTATION_DONE`). A
dedicated file that contains only the define and the include is still the tidiest
way:

```c
// arena_impl.c
#define ARENA_IMPLEMENTATION
#include "arena.h"
```

### Quick example

```c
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
```

Output:

```
hello: 0 1 4 9 16
```

Build it from the repository root (the compiler finds `arena.h` through `-Isrc`):

```
gcc -std=c11 -Wall -Wextra -Isrc examples/ex_quickstart.c -o ex_quickstart
```

### Rules of use

- **Pointers stay valid until `sk_arena_reset` or `sk_arena_destroy`.** After that
  every pointer the arena gave out is invalid. Growing the arena never moves
  anything already handed out.
- **Never `free` or `realloc` a pointer from the arena.** Individual blocks can't
  be released; only the whole arena can (see `reset` and `destroy`).
- **Allocation failure** (out of memory, or a request too big to represent) returns
  `NULL` and leaves the arena exactly as it was. Check for it.
- **Memory is not initialized**, unless you use the `_zero` functions. After a
  `reset`, old contents are still there.
- **The arena doesn't know your types.** It never runs destructors, so an object
  that owns a file, a socket, or `malloc`ed memory must be cleaned up by you
  before the arena goes away.

### Which alignment to ask for

Every allocation has an alignment: the returned address is a multiple of it, and
the arena skips bytes to get there. Ask for what the data needs, no more:

| What you allocate | Call |
|---|---|
| characters, strings, raw bytes | `sk_arena_alloc_aligned(a, n, 1)` |
| one object of type `T` | `SK_ARENA_NEW(a, T)` |
| an array of `n` objects of type `T` | `sk_arena_alloc_aligned(a, n * sizeof(T), alignof(T))` (check the multiplication for overflow) |
| anything, when you don't want to think | `sk_arena_alloc(a, n)`, which aligns to `alignof(max_align_t)` (16 on 64-bit Linux) |
| any of the above, zeroed | the `_zero` versions |

The default is safe for every type but wasteful for small objects: a 1-byte request
takes 16 bytes of address space. See [the measured cost](#limitations).

## API reference

All declarations are in `arena.h`.

| Function | What it does |
|---|---|
| `sk_arena_create(size)` | Create an arena whose chunks hold `size` data bytes each (must be greater than 0). The first chunk is allocated now. Returns `NULL` if `size` is 0, if the size can't be represented, or if allocation fails. |
| `sk_arena_destroy(arena)` | Free all memory the arena owns. `sk_arena_destroy(NULL)` does nothing. |
| `sk_arena_reset(arena)` | Make the memory reusable: frees every chunk except the first, and marks the first one empty. Old contents are not cleared. |
| `sk_arena_alloc_aligned(arena, size, align)` | `size` bytes at an address that is a multiple of `align` (a power of two, not 0: it is asserted). Uninitialized. Returns `NULL` if the request can't be satisfied. Size 0 returns a non-`NULL` pointer that must not be dereferenced and uses no memory. |
| `sk_arena_alloc(arena, size)` | The same with `align = alignof(max_align_t)`. |
| `sk_arena_alloc_zero_aligned(arena, size, align)`, `sk_arena_alloc_zero(arena, size)` | The same, with the memory set to zero. |
| `SK_ARENA_NEW(arena, type)` | One object of `type`, sized and aligned for it. Evaluates to a `type *` (or `NULL`). |
| `sk_arena_used(arena)` | Bytes handed out so far, including the padding that alignment needed. |
| `sk_arena_capacity(arena)` | Total data bytes reserved from `malloc` across all chunks. |
| `sk_arena_chunk_count(arena)` | Number of chunks (useful for tests and tuning). |

The struct fields in `arena.h` are visible, but private by convention: use the
functions.

## Examples

Each example below is a complete program in `examples/`. They compile without
warnings and run clean under AddressSanitizer and UBSan (no leaks). Build any of
them with:

```
gcc -std=c11 -Wall -Wextra -Isrc examples/NAME.c -o NAME
```

### Strings

The arena has no string functions, but they are short to write on top of it.
Strings need no alignment, so they use alignment 1 and sit one after another with
no padding.

`examples/ex_strings.c`:

```c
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
```

Output:

```
Ada Lovelace
Ada Lovelace was born in 1815 (99.5% done)
bytes used: 74
```

`bytes used: 74` is exactly `4 + 9 + 5 + 13 + 43`, the five strings with their
terminators. Notice that the arena never frees the first `full` (`"Ada "`): it
stays until the arena goes away, which is fine for short-lived data and the reason
arenas fit best where the lifetime is "until this job is done".

### Structs, arrays, and zeroed memory

`SK_ARENA_NEW` gives a correctly aligned object, and strings inside the struct
can live in the same arena. An array needs `n * sizeof(T)`, and that
multiplication can overflow, so it is checked.

`examples/ex_structs.c`:

```c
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
```

Output:

```
Ada, 36, home (51.5, -0.1)
Alan, 41, home (52.2, 0.1)
path[3] = (3, 9)
counters: 0 0 1 (rest zero)
```

### Linked lists and trees

Nodes of a list or tree are the classic arena use: lots of small objects with the
same lifetime. There is no per-node `free` and no traversal to release them.

`examples/ex_containers.c`:

```c
#include <stdio.h>
#include <string.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

// ---- a linked list: nodes come from the arena, nothing is ever freed one by one ----
typedef struct ListNode {
    int value;
    struct ListNode *next;
} ListNode;

static int list_push_front(SKArena *a, ListNode **head, int value)
{
    ListNode *n = SK_ARENA_NEW(a, ListNode);
    if (n == NULL) return 0;
    n->value = value;
    n->next = *head;
    *head = n;
    return 1;
}

// ---- a binary search tree of words ----
typedef struct TreeNode {
    const char *word;
    struct TreeNode *left, *right;
} TreeNode;

static int tree_insert(SKArena *a, TreeNode **root, const char *word)
{
    while (*root != NULL) {
        int cmp = strcmp(word, (*root)->word);
        if (cmp == 0) return 1;                      // already there
        root = cmp < 0 ? &(*root)->left : &(*root)->right;
    }
    TreeNode *n = SK_ARENA_NEW(a, TreeNode);
    if (n == NULL) return 0;
    n->word = word;                                  // the caller keeps the string alive
    n->left = n->right = NULL;
    *root = n;
    return 1;
}

static void tree_print(const TreeNode *n)
{
    if (n == NULL) return;
    tree_print(n->left);
    printf(" %s", n->word);
    tree_print(n->right);
}

int main(void)
{
    SKArena *arena = sk_arena_create(1024);
    if (arena == NULL) return 1;

    ListNode *list = NULL;
    for (int i = 1; i <= 5; i++)
        if (!list_push_front(arena, &list, i * 10)) { sk_arena_destroy(arena); return 1; }
    printf("list:");
    for (const ListNode *n = list; n != NULL; n = n->next) printf(" %d", n->value);
    printf("\n");

    const char *words[] = {"pear", "apple", "fig", "banana", "apple", "cherry"};
    TreeNode *root = NULL;
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (!tree_insert(arena, &root, words[i])) { sk_arena_destroy(arena); return 1; }
    printf("tree (sorted, no duplicates):");
    tree_print(root);
    printf("\n");

    sk_arena_destroy(arena);       // the whole list and the whole tree disappear together
    return 0;
}
```

Output:

```
list: 50 40 30 20 10
tree (sorted, no duplicates): apple banana cherry fig pear
```

### Scratch memory, reused with `reset`

For work done in rounds (a line of input, a request, a frame), allocate everything
for one round from a scratch arena and call `sk_arena_reset` at the end. The same
memory is used again, and the arena stays the same size no matter how many rounds
run.

`examples/ex_scratch.c`:

```c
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
```

Output:

```
line 1: 4 words, last "fox", scratch used 152 of 1024 bytes
line 2: 2 words, last "over", scratch used 144 of 1024 bytes
line 3: 6 words, last "again", scratch used 160 of 1024 bytes
```

Capacity stays 1024 for all three lines. Anything that has to outlive a round must
be copied somewhere else first, because `reset` invalidates every pointer.

### Alignment

`examples/ex_alignment.c`:

```c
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
```

Output:

```
default alignment: second char is 16 bytes after the first
alignof(char):     second char is 1 bytes after the first
Vec8 address % 32 = 0
```

The default alignment puts two 1-byte allocations 16 bytes apart. With the type's
own alignment they are adjacent. A type that needs 32-byte alignment gets it,
because the arena measures padding on the real address, not on an offset.

### Growth and statistics

`examples/ex_growth.c`:

```c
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
```

Output (on 64-bit Linux with glibc; the exact numbers depend on `malloc`):

```
new arena                    chunks  1   used     0   capacity  1024
after 20 x 100 bytes         chunks  3   used  2204   capacity  3072
after one 5000-byte block    chunks  4   used  7204   capacity  8087
after one more 100 bytes     chunks  4   used  7316   capacity  8087
after reset                  chunks  1   used     0   capacity  1024
```

What happened:

- 20 requests of 100 bytes take 112 bytes each at the default alignment (100 plus
  padding), so nine fit in a 1024-byte chunk, and the arena added two chunks.
- A 5000-byte request is bigger than a chunk, so it gets a **dedicated chunk** of
  its own, linked behind the current one. The current chunk is unchanged, so the
  next small request is served from it (the last line before the reset).
- `sk_arena_reset` freed all chunks except the first.

## How it works

### Why an arena

`malloc` and `free` keep a record for every block, so each allocation does work and
leaves overhead, and each block must be released separately. An arena gives up the
ability to free individual blocks. In exchange, allocation is moving one pointer,
related objects end up next to each other in memory, and cleanup is one call.

### Memory layout

```
SKArena
  cur ────► chunk C ──prev──► chunk B ──prev──► first chunk A ──► NULL
  first ───────────────────────────────────────► (A)
  default_size    data bytes of each normal chunk
  capacity        data bytes reserved in all chunks
  requested       bytes the callers asked for
  used            bytes handed out, padding included

chunk = header { prev, data, capacity, used } followed by `capacity` bytes of data
```

- The arena struct and the first chunk are **one** `malloc`: the chunk sits right
  after the struct. So the first chunk is never freed on its own; `destroy`
  releases it together with the arena. That is why `destroy` and `reset` skip
  `arena->first` when they walk the chain.
- `cur` is the chunk currently being filled. Each normal chunk added later becomes
  `cur`, and links back to the previous one through `prev`.
- A **dedicated chunk** (below) is linked *behind* `cur`, in the middle of the
  chain, so `cur` doesn't change. This is why the first chunk is not necessarily
  the last one in the chain, and why `reset` has to clear `first->prev`.

### Allocation, step by step

For a request of `size` bytes with alignment `align`:

1. **Size 0:** return the current position and change nothing.
2. **Too big to compute:** if `size + align - 1` would overflow, return `NULL`.
3. **Try the current chunk** (`chunk_take`): measure the padding needed to align
   the address, check that padding and size fit in what is left, and if so move
   the chunk's `used` forward and return the address.
4. **Doesn't fit.** Work out the worst case, `max_need = size + align - 1`:
   - If `max_need` is bigger than `default_size`, no normal chunk could hold it:
     allocate a **dedicated chunk** of exactly `max_need` data bytes, link it
     behind `cur`, and take the block from it. `cur` stays as it is.
   - Otherwise allocate a **new normal chunk**, make it the current one, and take
     the block from it. The unused tail of the old chunk is abandoned (that is the
     space cost, see below).
5. If a `malloc` fails, return `NULL` before changing anything.

There is no search through older chunks: looking for leftover space would make
each allocation slower as the number of chunks grows. Measured while building it,
with and without such a search: 100-byte blocks took 23 to 38 ns per allocation
without it, against up to 455 ns with it; 3000-byte blocks (one per chunk) took
about 1.3 µs without it, against 340 µs with it at 32,000 blocks.

### Alignment

The returned address must be divisible by `align`, a power of two. The padding is
computed from the real address of the next free byte (`base + used`), not from the
offset, because the offset is only meaningful when the chunk's base is itself
aligned:

```
rem = address & (align - 1);          // how far past the last multiple
pad = (align - rem) & (align - 1);    // bytes to skip to reach the next one
```

The final mask makes `pad` 0 when the address is already aligned. A new chunk
needs `size + align - 1` bytes in the worst case, because the padding can be
anything up to `align - 1`, and that is also the capacity given to a dedicated
chunk.

### Overflow

Every size comparison is written as a subtraction against what is left, never as
an addition (`size > remaining - pad`, not `pad + size > remaining`), so a huge
`size` can't wrap around to a small number and pass the check. `create` rejects
sizes for which the arena struct, the chunk header, and the data can't be added
without overflow, and the allocation functions return `NULL` for sizes where
`size + align - 1`, or adding a chunk header, would overflow.

### Reset and destroy

- `reset` frees every chunk except the first (including dedicated ones), sets
  `first->prev` to `NULL`, and marks the first chunk empty. It does not touch the
  contents, so it costs only as much as the number of chunks it frees, not the
  size of the arena.
- `destroy` frees every chunk except the first, then the arena block, which
  releases the first chunk with it.

### Counters

`capacity` is memory reserved, `requested` is what the callers asked for, and
`used` is what was handed out including padding. The gap between `requested` and
`capacity` is the price of the design (alignment padding, abandoned chunk tails,
dedicated chunks' slack), and is what the table below measures.

## Limitations

**What the design costs**

- **No individual frees.** Memory is only returned by `reset` and `destroy`. A
  long-running arena that allocates and drops things all the time only grows.
- **Wasted tails.** When a request doesn't fit the current chunk, the rest of that
  chunk is abandoned. The wasted tail is always smaller than the request that
  didn't fit, so the loss is limited by the size of the biggest *normal* request
  (anything up to the chunk size). Measured on the real arena with 4096-byte
  chunks and 1000 requests of each kind:

  | requests | chunks | unused |
  |---|---:|---:|
  | 100 bytes, default alignment (16) | 28 | 12.8% |
  | 100 bytes, alignment 1 | 25 | 2.3% |
  | 2048 bytes (exactly half a chunk) | 500 | 0.0% |
  | 2049 bytes (just over half) | 1000 | **50.0%** |
  | 3000 bytes | 1000 | 26.8% |
  | 5000 bytes (bigger than a chunk) | 1001 | 0.1% |

  "Unused" is `(capacity - requested) / capacity`: it includes alignment padding
  and abandoned tails, and leaves out the chunk headers and `malloc`'s own
  bookkeeping. **Choose a chunk size that is much larger than the typical
  request**: the loss is bounded by the largest request divided by the chunk size,
  so with requests of at most a few hundred bytes in 64 KiB chunks it is small.
- **The default alignment is wasteful for small objects** (see the first two rows).
  Use `alignof(T)` or 1 when you can.
- **Chunk size is fixed** at creation. There is no growth policy such as doubling.
- **Dedicated chunks stay until `reset` or `destroy`.** A large block can't be
  returned early.
- **The first chunk can't be resized or freed alone,** because it shares a
  `malloc` with the arena struct.

**Safety**

- **Use after `reset` is not detected.** The memory is still there, so a stale
  pointer reads old data. Nothing poisons it yet (AddressSanitizer can do this,
  see the next steps).
- **No destructors.** Objects that own outside resources must be cleaned up by you.
- **Not thread-safe.** One arena per thread, or your own locking.
- **An invalid `align`** (0 or not a power of two) is a caller bug, checked only by
  `assert`, which `-DNDEBUG` removes.

**Single-header limits**

- The struct fields are visible and can be misused.
- The type names `SKArena` and `SKArena_chunk`, and the static helper `chunk_take`
  in the file that defines `ARENA_IMPLEMENTATION`, can clash with names in your
  code.
- Needs C11 (`stdalign.h`, `max_align_t`).

**Speed**

- It has **not been benchmarked against `malloc` yet**, so there are no numbers
  here. Allocation is a pointer bump in the common case, a `malloc` when a chunk
  is added.

## Tests

`src/test.c` has its own `main()` and defines `ARENA_IMPLEMENTATION` itself. It has
two modes: this is the growing arena, so build it with `-DARENA_V2` (the
fixed-capacity tests it also contains are for an arena that returns `NULL` when
full, and are compiled only without that flag).

```
mkdir -p build
gcc -std=c11 -Wall -Wextra -g -fsanitize=address,undefined -DARENA_V2 src/test.c -o build/test
./build/test
```

Keep the sanitizers on: every test fills the blocks it receives, so a write past
the end of a block is reported, and LeakSanitizer reports anything not freed.
`test.c` refuses to compile with `-DNDEBUG`, because that removes every `assert`
and the tests would pass without checking anything.

`test_huge_sizes` deliberately asks for sizes close to `SIZE_MAX`. The largest ones
that pass the overflow checks reach `malloc`, which can't provide them and returns
`NULL`, as the test expects. AddressSanitizer prints a `failed to allocate ...
bytes` warning for each (hundreds per run). They are expected, and can't be turned
off, so filter them out and keep the exit code:

```
set -o pipefail
./build/test 2>&1 | grep -v 'failed to allocate'
```

What it covers (the whole suite runs with chunk sizes 512, 4096, and 65536):

- `create` with 0, `SIZE_MAX`, and sizes near it; `destroy(NULL)`
- alignment for every size and alignment from 1 to 4096, with a misaligned cursor
  each time; the default alignment; `SK_ARENA_NEW` for several types
- 3000 blocks of random sizes and alignments that must not overlap and must keep
  their own byte patterns
- zeroing memory that was dirtied before a `reset`
- zero-size requests, and sizes near `SIZE_MAX`, which must return `NULL`
  without consuming anything
- `reset` returning the same first address, and `used` accounting
- a randomized test with random requests and resets, checked against a model
- growth that never moves or damages earlier blocks; oversized requests; the
  dedicated chunk being linked behind the current one; `reset` keeping exactly one
  chunk; alignment across chunk boundaries; a new chunk whose padding differs from
  the old one's; a request that exactly fills a chunk staying in it; `destroy`
  after dedicated chunks and a `reset`

I also checked that the suite catches the bugs it is meant to catch by planting
them back one at a time (overflow in the size check, aligning the offset instead
of the address, `memset` on a `NULL` result, missing overflow check in `create`,
off-by-one in the fit check, an oversized chunk becoming current, `destroy`
skipping the current chunk, `reset` leaving a dangling pointer, and others): every
one made a test fail.

Not covered: `malloc` failing (the failure paths can only be checked by reading
the code), and use after `reset`.

## Development notes

Mistakes that cost time, kept as a reminder (most gave wrong results with no
error message):

- **Aligning the offset instead of the address.** It only works if the chunk's
  base is already aligned. With a 24-byte header it never was.
- **`pad + size > remaining` overflows.** A huge size wrapped to a small number and
  the request "succeeded". Compare each quantity against the space left instead.
- **`capacity > SIZE_MAX` can never be true.** The real overflow was in
  `header + capacity`, which wrapped to a small `malloc` while the arena claimed a
  huge capacity.
- **`reset` zeroing the whole arena** made it cost as much as the capacity
  (100 to 130 ms for 256 MiB), when the point of an arena is a free `reset`.
- **`memset` on a `NULL` result** in the zeroing variants crashed on a full arena.
- **Returning the chunk header instead of the data area**, which corrupted the
  chain as soon as the caller wrote to its block.
- **No normal growth:** every request after the first chunk filled became its own
  `malloc`, and a scan over all chunks made it quadratic (340 µs per allocation at
  32,000 large blocks, against about 1 µs without the scan).
- **`used > capacity` in a dedicated chunk** (capacity `size`, used `size + pad`)
  made `capacity - used` wrap around, so the scan handed out memory past the end.
- **A stale padding value** used for a new chunk's `used` made the next block
  overlap the previous one. Computing the padding in one helper (`chunk_take`)
  that takes the chunk makes that impossible.
- **`<` instead of `<=`** put a request that exactly fills a chunk into a second
  chunk.
- **`destroy` started at `cur->prev`,** so it leaked the current chunk and freed
  the first one, which lives inside the arena's own block (an invalid `free`). It
  also crashed on `NULL`.
- **`reset` didn't clear `first->prev`,** which can point at a freed dedicated
  chunk, so the next dedicated allocation copied a dangling pointer.
- **A missing `#include <string.h>`** for `memset` was hidden because `test.c`
  included it first. Compile a file that includes only the header to check.
- **Building a test with the wrong header:** `#include "arena.h"` finds the file
  next to the including file before any `-I` path.

## Possible next steps

- a benchmark against `malloc` (small blocks, mixed sizes, and the large-block
  pattern that exposed the scan), reporting the waste from `requested`, `used`,
  and `capacity`
- an accessor for `requested`, and a small `sk_arena_stats` struct
- AddressSanitizer poisoning: poison the memory on `reset` and unpoison it on
  allocation, so use after `reset` is reported like a use after `free`
- a threshold for dedicated chunks below the chunk size (for example a quarter),
  which should cut the wasted tails a lot (a model suggested a mixed workload
  dropping from about 26% to about 5%, to be measured on the real arena)
- checkpoints: remember a position and later roll the arena back to it, to free
  everything allocated since, like a scratch area for one function
- a growth policy for the chunk size (doubling up to a limit)
- replaceable `malloc` and `free` hooks, to test the allocation-failure paths
- string helpers (`strdup`, `printf`) as an optional part of the library
