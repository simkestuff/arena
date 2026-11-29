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
size_t sk_arena_chunk_count(const SKArena *arenap);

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
    if (arenap == NULL) return;
    SKArena_chunk *cur = arenap->cur;
    while (cur != NULL) {
	SKArena_chunk *prev = cur->prev;
	if (cur != arenap->first) {
	    free(cur);
	}
	cur = prev;
    }
    free(arenap);
}

void sk_arena_reset(SKArena *arenap)
{
    if (arenap == NULL) return;
    SKArena_chunk *cur = arenap->cur;
    while (cur != NULL) {
	SKArena_chunk *prev = cur->prev;
	if (cur != arenap->first) {
	    free(cur);
	}
	cur = prev;
    }
    
    arenap->cur = arenap->first;
    arenap->cur->prev = NULL;
    arenap->cur->used = 0;
    arenap->capacity = arenap->first->capacity;
    arenap->used = 0;
    arenap->requested = 0;
}

// Gave memory address from ONE chunk; NULL if it doesn't fit.
static void *chunk_take(SKArena_chunk *c, size_t size, size_t align)
{
    uintptr_t address = (uintptr_t)c->data + c->used;
    size_t rem = address & (align - 1); // how far from last multiple align
    size_t pad = (align - rem) & (align - 1); // bytes to reach next multiple align
    size_t remaining = c->capacity - c->used;
    if (pad > remaining || size > remaining - pad) return NULL;
    c->used += pad;
    void *result = (char *)c->data + c->used;
    c->used += size;
    return result;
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
    
    // try if fits inside current chunk
    size_t used_before = cur->used;
    void *res = chunk_take(cur, size, align);
    if (res != NULL) {
	arenap->used += (cur->used - used_before);
	arenap->requested += size;
	return res;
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
	// set new fields
	new->capacity = max_need;
	new->used = 0;
	new->data = (char *)new + sizeof(SKArena_chunk);
	res = chunk_take(new, size, align);
	if (res != NULL) {
	    // update arena structs members
	    arenap->capacity += new->capacity;
	    arenap->requested += size;
	    arenap->used += new->used;
	    
	    return res;
	}
    }

    // if no sufficient space in current chunk but fits into regular chunks
    // create new chunk
    // in create() there is check that default_size will not overflow
    SKArena_chunk *new = malloc(sizeof(SKArena_chunk) + arenap->default_size);
    if (new == NULL) return NULL;
    // this will become current chunk
    new->prev = cur;
    arenap->cur = new;
    // set new fields
    new->capacity = arenap->default_size;
    new->used = 0;
    new->data = (char *)new + sizeof(SKArena_chunk);
    res = chunk_take(new, size, align);
    if (res != NULL) {
	// update arena struct members
	arenap->capacity += new->capacity;
	arenap->requested += size;
	arenap->used += new->used;
	return res;
    }

    return NULL;
}

void *sk_arena_alloc(SKArena *arenap, size_t size)
{
    return sk_arena_alloc_aligned(arenap, size, alignof(max_align_t));
}

void *sk_arena_alloc_zero_aligned(SKArena *arenap, size_t size, size_t align)
{
    void *p = sk_arena_alloc_aligned(arenap, size, align);
    if (p != NULL && size != 0) {
	memset(p, 0, size);
    }
    return p;
}

void *sk_arena_alloc_zero(SKArena *arenap, size_t size)
{
    return sk_arena_alloc_zero_aligned(arenap, size, alignof(max_align_t));
}

size_t sk_arena_used(const SKArena *arenap)
{
    return arenap->used;
}

size_t sk_arena_capacity(const SKArena *arenap)
{
    return arenap->capacity;
}

size_t sk_arena_chunk_count(const SKArena *arenap)
{
    SKArena_chunk *cur = arenap->cur;
    size_t count = 0;
    while (cur != NULL) {
	count++;
	cur = cur->prev;
    }
    return count;
}


#endif // ARENA_IMPLEMENTATION_DONE
#endif // ARENA_IMPLEMENTATION
