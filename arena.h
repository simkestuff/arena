#ifndef ARENA_H_
#define ARENA_H_

#include <stddef.h>
#include <stdalign.h>

typedef struct sk_chunk SKArena_chunk;

struct sk_chunk {
    struct sk_chunk *prev;
    void *data;
    size_t capacity;
    size_t used;
};

typedef struct sk_arena SKArena;

struct sk_arena {
    SKArena_chunk *cur;
    size_t default_size;
    size_t capacity;
    size_t used;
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
    p->used = 0;
    SKArena_chunk *chunk = (SKArena_chunk *)((char *)p + sizeof(SKArena));
    p->cur = chunk;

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
    uintptr_t address;
    size_t rem; // how far from last multiple align
    size_t pad; // bytes to reach next multiple align
    
    if (size == 0) return (char *)cur->data + cur->used;

    // bigger than default_size
    if (size > arenap->default_size) {
	SKArena_chunk *new = malloc(sizeof(SKArena_chunk) + size);
	new->prev = cur->prev;
	cur->prev = new;
	new->data = (char *)new + sizeof(SKArena_chunk);
	address = (uintptr_t)new->data;
	rem	= address & (align - 1);
	pad	= (align - rem) & (align - 1);
	new->capacity = size;
	new->used = size + pad;
	address += pad;
	arenap->capacity += new->capacity;
	arenap->used += new->used;
	return (void *)address;
    }

    SKArena_chunk *chunk = cur; 
    while (chunk != NULL) {
	size_t remaining = chunk->capacity - chunk->used; // free space
	if (pad > remaining || size > remaining - pad) { // not enough space in chunk
	    chunk = chunk->prev;
	    if (chunk != NULL) {
		address = (uintptr_t)chunk->data + chunk->used;
		rem	      = address & (align - 1); // how far from last multiple align
		pad	      = (align - rem) & (align - 1); // bytes to reach next multiple align
	    }
	} else {
	    address += pad; // align address
	    chunk->used = chunk->used + pad + size;
	    arenap->used += chunk->used;
	    return (void *)address;
	}
    }

    // no sufficient space in any chunk
    SKArena_chunk *new = malloc(sizeof(SKArena_chunk) + arenap->default_size);
    new->prev = cur;
    arenap->cur = new;
    new->data = (char *)new + sizeof(SKArena_chunk);
    address   = (uintptr_t)new->data;
    rem	      = address & (align - 1); // how far from last multiple align
    pad	      = (align - rem) & (align - 1); // bytes to reach next multiple align
    address += pad;
    new->capacity = arenap->default_size;
    new->used = size + pad;
    arenap->capacity += new->capacity;
    arenap->used += new->used;
    return (void *)address;
}

#endif // ARENA_IMPLEMENTATION_DONE
#endif // ARENA_IMPLEMENTATION
