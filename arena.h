#ifndef ARENA_H_
#define ARENA_H_

#include <stddef.h>
#include <stdalign.h>

// A fixed-size arena (bump allocator): one block of memory, handed out in
// order, freed all at once with reset or destroy. Individual allocations
// can't be freed.
//
// The struct and the memory it manages are ONE allocation: the struct is
// followed directly by `capacity` bytes. The fields are private; use the
// functions below.
typedef struct sk_arena {
    void *base;      // ptr to begin of memory where allocations will start
    size_t capacity; // size of that memory in bytes
    size_t offset;   // bytes used so far, including alignment padding
} SKArena;

// API
// Create an arena with room for `capacity` bytes. Returns NULL if capacity is
// 0, if the size computation would overflow, or if the allocation fails.
// Padding (due to the alignment) counts against the capacity.
// Free it with sk_arena_destroy().
SKArena *sk_arena_create(size_t capacity);

// Free the arena and all its memory. Every pointer handed out by it becomes
// invalid. sk_arena_destroy(NULL) does nothing.
void sk_arena_destroy(SKArena *arenap);

// Make all the memory available again, without freeing it. Every pointer
// handed out before becomes invalid, and the old contents are not cleared.
void sk_arena_reset(SKArena *arenap);

// Allocate `size` bytes aligned to `align` (a power of two, not 0).
// When compiled with -DNDEBUG and arenap is NULL or `align` is not correct
// function will fail silently. Caller must ensure these parameters are correct.
// The memory is NOT initialized. Returns NULL if there is not enough room left
// (padding included). Size 0 succeeds without using any room, and the result
// must not be dereferenced.
void *sk_arena_alloc_aligned(SKArena *arenap, size_t size, size_t align);

// Same, wrapper, aligned for any standard type (alignof(max_align_t)).
void *sk_arena_alloc(SKArena *arenap, size_t size);

// Like the two above, but the memory is zeroed.
void *sk_arena_alloc_zero_aligned(SKArena *arenap, size_t size, size_t align);
void *sk_arena_alloc_zero(SKArena *arenap, size_t size);

// Bytes used so far (padding included) and total capacity in bytes.
size_t sk_arena_used(const SKArena *arenap);
size_t sk_arena_capacity(const SKArena *arenap);

// Allocate one object of `type`, correctly sized and aligned.
#define SK_ARENA_NEW(arena, type) \
    ((type *)sk_arena_alloc_aligned((arena), sizeof(type), alignof(type)))

#endif // ARENA_H_

// Arena implementation
#ifdef ARENA_IMPLEMENTATION
#ifndef ARENA_IMPLEMENTATION_DONE
#define ARENA_IMPLEMENTATION_DONE

#include <stdlib.h>
#include <stdint.h>
#include <assert.h>
#include <string.h>

SKArena *sk_arena_create(size_t capacity)
{
    if (capacity == 0 || capacity > SIZE_MAX - sizeof(SKArena)) return NULL;
    
    SKArena *arenap = malloc(sizeof(SKArena) + capacity);
    if (arenap == NULL) return NULL;

    arenap->base	= (char *)arenap + sizeof(SKArena);
    arenap->capacity	= capacity;
    arenap->offset	= 0;

    return arenap;
}

void sk_arena_destroy(SKArena *arenap)
{
    if (arenap != NULL) free(arenap);
}

void sk_arena_reset(SKArena *arenap)
{
    assert(arenap != NULL);
    arenap->offset = 0;
}

void *sk_arena_alloc_aligned(SKArena *arenap, size_t size, size_t align)
{
    assert(arenap != NULL);
    // align is not 0 and is power of 2
    assert(align != 0 && (align & (align - 1)) == 0);

    if (size == 0)
	return (char *)arenap->base + arenap->offset;
    
    uintptr_t address	= (uintptr_t)arenap->base + arenap->offset;
    size_t rem	        = address & (align - 1); // how far from last multiple
    size_t pad	        = (align - rem) & (align - 1); // bytes to reach next multiple

    // check if there is enough space
    size_t remaining = arenap->capacity - arenap->offset;
    if (pad > remaining) return NULL;
    if (size > remaining - pad) return NULL;
    
    address = address + pad; // allocation start here
    arenap->offset = arenap->offset + pad + size;

    return (void *)address;
}

void *sk_arena_alloc(SKArena *arenap, size_t size)
{
    return sk_arena_alloc_aligned(arenap, size, alignof(max_align_t));
}

void *sk_arena_alloc_zero_aligned(SKArena *arenap, size_t size, size_t align)
{
    void *p = sk_arena_alloc_aligned(arenap, size, align);
    if (p != NULL && size != 0) memset(p, 0, size);
    return p;
}

void *sk_arena_alloc_zero(SKArena *arenap, size_t size)
{
    return sk_arena_alloc_zero_aligned(arenap, size, alignof(max_align_t));
}

size_t sk_arena_used(const SKArena *arenap)
{
    assert(arenap != NULL);
    return arenap->offset;
}

size_t sk_arena_capacity(const SKArena *arenap)
{
    assert(arenap != NULL);
    return arenap->capacity;
}

#endif // ARENA_IMPLEMENTATION_DONE
#endif // ARENA_IMPLEMENTATION
