/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

/* This file provides custom allocation primitives
 */

#define ZSTD_DEPS_NEED_MALLOC
#include "zstd_deps.h"   /* ZSTD_malloc, ZSTD_calloc, ZSTD_free, ZSTD_memset */

#include "compiler.h" /* MEM_STATIC */
#define ZSTD_STATIC_LINKING_ONLY
#include "../zstd.h" /* ZSTD_customMem */

#ifndef ZSTD_ALLOCATIONS_H
#define ZSTD_ALLOCATIONS_H

/* custom memory allocation functions */

/* Safe C: alloc_size gives each caller a pointer with the bounds it asked for. The
 * bodies are trusted: the application's customAlloc returns `size` bytes or NULL
 * (zstd.h's contract for it), as malloc does. */
#if defined(__SAFE_C__)
#  define ZSTD_ALLOC_SIZE(n) __attribute__((alloc_size(n)))
#else
#  define ZSTD_ALLOC_SIZE(n)
#endif

/* ZSTD_customMemStore : a ZSTD_customMem as a context keeps it.
 * Safe C: ZSTD_customMem is a view and cannot be a field, so the context holds its
 * three values, `opaque` as _Unchecked (zstd never follows it: it only hands it back
 * to the two functions). ZSTD_customMem_load() makes the view again; reading `opaque`
 * there is trusted: zstd.h asks that it outlive the context. */
#if defined(__SAFE_C__)
typedef struct {
    ZSTD_allocFunction ZSTD_NULLABLE customAlloc;
    ZSTD_freeFunction ZSTD_NULLABLE customFree;
    void* _Unchecked ZSTD_NULLABLE opaque;
} ZSTD_customMemStore;
#else
typedef ZSTD_customMem ZSTD_customMemStore;
#endif

MEM_STATIC ZSTD_customMem ZSTD_customMem_load(const ZSTD_customMemStore* store)
{
    ZSTD_customMem customMem;
    customMem.customAlloc = store->customAlloc;
    customMem.customFree = store->customFree;
    __unsafe { customMem.opaque = store->opaque; }
    return customMem;
}

MEM_STATIC void ZSTD_customMem_store(ZSTD_customMemStore* store, ZSTD_customMem customMem)
{
    store->customAlloc = customMem.customAlloc;
    store->customFree = customMem.customFree;
    store->opaque = customMem.opaque;
}

ZSTD_SAFEC_TRUSTED MEM_STATIC ZSTD_ALLOC_SIZE(1)
void* _Owned ZSTD_NULLABLE ZSTD_customMalloc(size_t size, ZSTD_customMem customMem)
{
    if (customMem.customAlloc)
        return customMem.customAlloc(customMem.opaque, size);
    return ZSTD_malloc(size);
}

ZSTD_SAFEC_TRUSTED MEM_STATIC ZSTD_ALLOC_SIZE(1)
void* _Owned ZSTD_NULLABLE ZSTD_customCalloc(size_t size, ZSTD_customMem customMem)
{
    if (customMem.customAlloc) {
        /* calloc implemented as malloc+memset */
        void* const ptr = __unsafe_forge_bidi_indexable(void*, customMem.customAlloc(customMem.opaque, size), size);

        if (ptr == NULL) {
            return NULL;
        }

        ZSTD_memset(ptr, 0, size);
        return ptr;
    }
    return ZSTD_calloc(1, size);
}

ZSTD_SAFEC_TRUSTED MEM_STATIC void ZSTD_customFree(void* _Owned ZSTD_NULLABLE ptr, ZSTD_customMem customMem)
{
    if (ptr!=NULL) {
        if (customMem.customFree)
            customMem.customFree(customMem.opaque, ptr);
        else
            ZSTD_free(ptr);
    }
}

#endif /* ZSTD_ALLOCATIONS_H */
