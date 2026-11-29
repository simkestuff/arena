#ifndef ARENA_H_
#define ARENA_H_

#include <stddef.h>
#include <stdalign.h>

typedef struct sk_chunk SKArena_chunk;

struct sk_chunk {
    struct sk_chunk *prev;
    void *data;
    size_t capacity;
    size_t used; // actually used, include padding due to alignment
};

typedef struct sk_arena SKArena;

struct sk_arena {
    SKArena_chunk *cur;
    SKArena_chunk *first; // chunk created when arena is created
    size_t default_size;
    size_t capacity; 
    size_t requested; // user requested
    size_t used; // actually used because of requestes
};

// `size` default chunk size
SKArena *sk_arena_create(size_t size);
void sk_arena_destroy(SKArena *arenap);
void sk_arena_reset(SKArena *arenap);
void *sk_arena_alloc_aligned(SKArena *arenap, size_t size, size_t align);
void *sk_arena_alloc(SKArena *arenap, size_t size);
void *sk_arena_alloc_zero_aligned(SKArena *arenap, size_t size, size_t align);
void *sk_arena_alloc_zero(SKArena *arenap, size_t size);
size_t sk_arena_used(const SKArena *arenap);
size_t sk_arena_capacity(const SKArena *arenap);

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

SKArena *sk_arena_create(size_t size)
{
    if (size == 0) return NULL;

    if (size > SIZE_MAX - sizeof(SKArena) - sizeof(SKArena_chunk)) return NULL;
    SKArena *p = malloc(sizeof(SKArena) + sizeof(SKArena_chunk) + size);
    if (p == NULL) return NULL;

    p->default_size = size;
    p->capacity = size;
    p->requested = 0;
    p->used = 0;
    SKArena_chunk *chunk = (SKArena_chunk *)((char *)p + sizeof(SKArena));
    p->cur = chunk;
    p->first = chunk;

    chunk->data = (char *)chunk + sizeof(SKArena_chunk);
    chunk->capacity = size;
    chunk->used = 0;
    chunk->prev = NULL;

    return p;
}

void sk_arena_destroy(SKArena *arenap)
{
    SKArena_chunk *chunk = arenap->cur->prev;
    while (chunk != NULL) {
	SKArena_chunk *tmp = chunk->prev;
	free(chunk);
	chunk = tmp;
    }
    free(arenap);
}

// address returned must be divisible by align
void *sk_arena_alloc_aligned(SKArena *arenap, size_t size, size_t align)
{
    assert(arenap != NULL);
    // align is not 0 and is power of 2
    assert(align != 0 && (align & (align - 1)) == 0);

    SKArena_chunk *cur = arenap->cur;
    // is size overflow size_t then allocation will be wrong
    if (size == 0) return (char *)cur->data + cur->used;
    if (size > SIZE_MAX - (align - 1)) return NULL;
    
    uintptr_t address = (uintptr_t)cur->data + cur->used;
    size_t rem = address & (align - 1); // how far from last multiple align
    size_t pad = (align - rem) & (align - 1); // bytes to reach next multiple align

    // check if fits inside current chunk
    if (size > SIZE_MAX - pad) return NULL; // if overflow
    size_t need = size + pad;
    size_t remaining = cur->capacity - cur->used;
    if (need < remaining) { 
	address += pad; // align address
	cur->used += need;
	arenap->requested += size;
	arenap->used += need;
	return (void *)address;
    }

    // check if request actually bigger than default chunk capacity
    // then it will need its own dedicated chunk
    // actual space needed in worst case scenario (due to alignment)
    size_t max_need = size + align - 1;
    if (max_need > SIZE_MAX - sizeof(SKArena_chunk)) return NULL; // if overflow
    if (max_need > arenap->default_size) {
	SKArena_chunk *new = malloc(sizeof(SKArena_chunk) + max_need);
	if (new == NULL) return NULL;
	// place new dedicated chunk behind current one
	new->prev = cur->prev;
	cur->prev = new;
	// find address where object will be stored
	new->data = (char *)new + sizeof(SKArena_chunk);
	address = (uintptr_t)new->data;
	rem	= address & (align - 1);
	pad	= (align - rem) & (align - 1);
	address += pad;
	// update structs members
	new->capacity = max_need;
	new->used = max_need;
	arenap->capacity += new->capacity;
	arenap->requested += size;
	arenap->used += new->used;
	return (void *)address;
    }

    // if no sufficient space in current chunk but fits into regular chunks
    // create new chunk
    // in create() there is check that default_size will not overflow
    SKArena_chunk *new = malloc(sizeof(SKArena_chunk) + arenap->default_size);
    if (new == NULL) return NULL;
    // this will become current chunk
    new->prev = cur;
    arenap->cur = new;
    
    new->data = (char *)new + sizeof(SKArena_chunk);
    // find address where object will be stored
    address   = (uintptr_t)new->data;
    rem	      = address & (align - 1);
    pad	      = (align - rem) & (align - 1);
    address += pad;
    // update struct members
    new->capacity = arenap->default_size;
    new->used = need;
    arenap->capacity += new->capacity;
    arenap->requested += size;
    arenap->used += new->used;
    return (void *)address;
}

#endif // ARENA_IMPLEMENTATION_DONE
#endif // ARENA_IMPLEMENTATION
