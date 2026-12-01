/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

/* zstd_ddict.c :
 * concentrates all logic that needs to know the internals of ZSTD_DDict object */

/*-*******************************************************
*  Dependencies
*********************************************************/
#include "../common/allocations.h"  /* ZSTD_customMalloc, ZSTD_customFree */
#include "../common/zstd_deps.h"   /* ZSTD_memcpy, ZSTD_memmove, ZSTD_memset */
#include "../common/cpu.h"         /* bmi2 */
#include "../common/mem.h"         /* low level memory routines */
#define FSE_STATIC_LINKING_ONLY
#include "../common/fse.h"
#include "../common/huf.h"
#include "zstd_decompress_internal.h"
#include "zstd_ddict.h"

#if defined(ZSTD_LEGACY_SUPPORT) && (ZSTD_LEGACY_SUPPORT>=1)
#  include "../legacy/zstd_legacy.h"
#endif



/*-*******************************************************
*  Types
*********************************************************/
struct ZSTD_DDict_s {
    void* ZSTD_NULLABLE dictBuffer;
    const BYTE* ZSTD_NULLABLE __bidi_indexable dictContent;  /* complete dictionary, including any header; bounds: dictSize (Safe C) */
    size_t dictSize;
    size_t dictHeaderSize;    /* excluded from matchable history */
    ZSTD_entropyDTables_t entropy;
    U32 dictID;
    U32 entropyPresent;
    ZSTD_customMem cMem;
};  /* typedef'd to ZSTD_DDict within "zstd.h" */

const BYTE* ZSTD_NULLABLE __bidi_indexable ZSTD_DDict_dictContent(const ZSTD_DDict* ddict)
{
    assert(ddict != NULL);
    return ddict->dictContent;
}

size_t ZSTD_DDict_dictSize(const ZSTD_DDict* ddict)
{
    assert(ddict != NULL);
    return ddict->dictSize;
}

void ZSTD_copyDDictParameters(ZSTD_DCtx* dctx, const ZSTD_DDict* ddict)
{
    const BYTE* const dictContent = ddict->dictContent;
    DEBUGLOG(4, "ZSTD_copyDDictParameters");
    assert(dctx != NULL);
    assert(ddict != NULL);
    dctx->dictID = ddict->dictID;
    if (dictContent == NULL) {   /* an empty DDict has no content */
        dctx->prefixStart = ZSTD_NO_HISTORY;
        dctx->virtualStart = ZSTD_NO_HISTORY;
        dctx->dictEnd = ZSTD_NO_HISTORY;
    } else {
        dctx->prefixStart = dictContent + ddict->dictHeaderSize;
        dctx->virtualStart = dctx->prefixStart;
        dctx->dictEnd = dictContent + ddict->dictSize;
    }
    dctx->previousDstEnd = dctx->dictEnd;
#ifdef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
    dctx->dictContentBeginForFuzzing = dctx->prefixStart;
    dctx->dictContentEndForFuzzing = dctx->previousDstEnd;
#endif
    if (ddict->entropyPresent) {
        dctx->litEntropy = 1;
        dctx->fseEntropy = 1;
        dctx->LLTptr = ddict->entropy.LLTable;
        dctx->MLTptr = ddict->entropy.MLTable;
        dctx->OFTptr = ddict->entropy.OFTable;
        dctx->HUFptr = ddict->entropy.hufTable;
        dctx->entropy.rep[0] = ddict->entropy.rep[0];
        dctx->entropy.rep[1] = ddict->entropy.rep[1];
        dctx->entropy.rep[2] = ddict->entropy.rep[2];
    } else {
        dctx->litEntropy = 0;
        dctx->fseEntropy = 0;
    }
}


static size_t
ZSTD_loadEntropy_intoDDict(ZSTD_DDict* ddict,
                           ZSTD_dictContentType_e dictContentType)
{
    ddict->dictID = 0;
    ddict->dictHeaderSize = 0;
    ddict->entropyPresent = 0;
    if (dictContentType == ZSTD_dct_rawContent) return 0;

    if (ddict->dictSize < 8) {
        if (dictContentType == ZSTD_dct_fullDict)
            return ERROR(dictionary_corrupted);   /* only accept specified dictionaries */
        return 0;   /* pure content mode */
    }
    if (ddict->dictContent == NULL) return 0;   /* not reached: dictSize >= 8 */
    {   U32 const magic = MEM_readLE32(ddict->dictContent);
        if (magic != ZSTD_MAGIC_DICTIONARY) {
            if (dictContentType == ZSTD_dct_fullDict)
                return ERROR(dictionary_corrupted);   /* only accept specified dictionaries */
            return 0;   /* pure content mode */
        }
    }
    ddict->dictID = MEM_readLE32(ddict->dictContent + ZSTD_FRAMEIDSIZE);

    /* load entropy tables */
    {   size_t const headerSize = ZSTD_loadDEntropy(
                &ddict->entropy, ddict->dictContent, ddict->dictSize);
        RETURN_ERROR_IF(ZSTD_isError(headerSize), dictionary_corrupted, "");
        assert(headerSize <= ddict->dictSize);
        ddict->dictHeaderSize = headerSize;
    }
    ddict->entropyPresent = 1;
    return 0;
}


static size_t ZSTD_initDDict_internal(ZSTD_DDict* ddict,
                                      const void* ZSTD_NULLABLE __sized_by_or_null(dictSize) dict, size_t dictSize,
                                      ZSTD_dictLoadMethod_e dictLoadMethod,
                                      ZSTD_dictContentType_e dictContentType)
{
    /* An empty dictionary has no referenced storage, even in by-copy mode. */
    const BYTE* const content = (dict == NULL || dictSize == 0) ? NULL : MEM_cbytes(dict, dictSize);
    size_t const contentSize = content ? dictSize : 0;
    if ((dictLoadMethod == ZSTD_dlm_byRef) || (!content)) {
        ddict->dictBuffer = NULL;
        ddict->dictContent = content;
    } else {
        void* const internalBuffer = ZSTD_customMalloc(contentSize, ddict->cMem);
        ddict->dictBuffer = internalBuffer;
        ddict->dictContent = NULL;
        if (!internalBuffer) return ERROR(memory_allocation);
        ddict->dictContent = MEM_cbytes(internalBuffer, contentSize);
        ZSTD_memcpy(internalBuffer, content, contentSize);
    }
    ddict->dictSize = contentSize;
    ddict->entropy.hufTable[0] = (HUF_DTable)((ZSTD_HUFFDTABLE_CAPACITY_LOG)*0x1000001);  /* cover both little and big endian */

    /* parse dictionary content */
    FORWARD_IF_ERROR( ZSTD_loadEntropy_intoDDict(ddict, dictContentType) , "");

    return 0;
}

/* ZSTD_DDict_alloc(), ZSTD_DDict_inPlace(), ZSTD_DDict_free() : memory for a DDict, from the allocator
 * or from the caller's static buffer (8-aligned, at least sizeof(ZSTD_DDict) bytes,
 * checked by the caller). Under Safe C the bytes are zeroed first, so no pointer field
 * starts as garbage; the in-place and free paths are unsafe (raw caller bytes become a
 * struct, a typed pointer goes back to the allocator). */
static ZSTD_DDict* ZSTD_NULLABLE ZSTD_DDict_alloc(ZSTD_customMem customMem)
{
#if defined(__SAFE_C__)
    return (ZSTD_DDict*)ZSTD_customCalloc(sizeof(ZSTD_DDict), customMem);
#else
    return (ZSTD_DDict*)ZSTD_customMalloc(sizeof(ZSTD_DDict), customMem);
#endif
}
ZSTD_SAFEC_TRUSTED static void ZSTD_DDict_free(ZSTD_DDict* ddict, ZSTD_customMem cMem)
{
    ZSTD_customFree(ddict, cMem);   /* as free(): ddict is not used after */
}
ZSTD_SAFEC_TRUSTED static ZSTD_DDict* ZSTD_DDict_inPlace(BYTE* __counted_by(size) buffer, size_t size)
{
    assert(size >= sizeof(ZSTD_DDict)); (void)size;
#if defined(__SAFE_C__)
    ZSTD_memset(buffer, 0, sizeof(ZSTD_DDict));
#endif
    return (ZSTD_DDict*)(void*)buffer;
}

size_t ZSTD_createDDict_advanced_internal(ZSTD_DDict* ZSTD_NULLABLE* ddictPtr,
                                          const void* ZSTD_NULLABLE __sized_by_or_null(dictSize) dict, size_t dictSize,
                                          ZSTD_dictLoadMethod_e dictLoadMethod,
                                          ZSTD_dictContentType_e dictContentType,
                                          ZSTD_customMem customMem)
{
    ZSTD_DDict* ddict;
    *ddictPtr = NULL;
    RETURN_ERROR_IF((!customMem.customAlloc) ^ (!customMem.customFree),
                    parameter_combination_unsupported, "Invalid custom allocator");

    ddict = ZSTD_DDict_alloc(customMem);
    RETURN_ERROR_IF(ddict == NULL, memory_allocation, "");
    ddict->cMem = customMem;
    {   size_t const initResult = ZSTD_initDDict_internal(ddict,
                                        dict, dictSize,
                                        dictLoadMethod, dictContentType);
        if (ZSTD_isError(initResult)) {
            ZSTD_freeDDict(ddict);
            return initResult;
    }   }
    *ddictPtr = ddict;
    return 0;
}

ZSTD_DDict* ZSTD_NULLABLE ZSTD_createDDict_advanced(const void* ZSTD_NULLABLE __sized_by_or_null(dictSize) dict, size_t dictSize,
                                      ZSTD_dictLoadMethod_e dictLoadMethod,
                                      ZSTD_dictContentType_e dictContentType,
                                      ZSTD_customMem customMem)
{
    ZSTD_DDict* __single ddict;
    size_t const err = ZSTD_createDDict_advanced_internal(&ddict,
                            dict, dictSize, dictLoadMethod, dictContentType, customMem);
    if (ZSTD_isError(err)) return NULL;
    return ddict;
}

/*! ZSTD_createDDict() :
*   Create a digested dictionary, to start decompression without startup delay.
*   `dict` content is copied inside DDict.
*   Consequently, `dict` can be released after `ZSTD_DDict` creation */
ZSTD_DDict* ZSTD_NULLABLE ZSTD_createDDict(const void* ZSTD_NULLABLE __sized_by_or_null(dictSize) dict, size_t dictSize)
{
    ZSTD_customMem const allocator = { NULL, NULL, NULL };
    return ZSTD_createDDict_advanced(dict, dictSize, ZSTD_dlm_byCopy, ZSTD_dct_auto, allocator);
}

/*! ZSTD_createDDict_byReference() :
 *  Create a digested dictionary, to start decompression without startup delay.
 *  Dictionary content is simply referenced, it will be accessed during decompression.
 *  Warning : dictBuffer must outlive DDict (DDict must be freed before dictBuffer) */
ZSTD_DDict* ZSTD_NULLABLE ZSTD_createDDict_byReference(const void* ZSTD_NULLABLE __sized_by_or_null(dictSize) dictBuffer, size_t dictSize)
{
    ZSTD_customMem const allocator = { NULL, NULL, NULL };
    return ZSTD_createDDict_advanced(dictBuffer, dictSize, ZSTD_dlm_byRef, ZSTD_dct_auto, allocator);
}


const ZSTD_DDict* ZSTD_NULLABLE ZSTD_initStaticDDict(
                                void* ZSTD_NULLABLE __sized_by_or_null(sBufferSize) sBuffer, size_t sBufferSize,
                                const void* ZSTD_NULLABLE __sized_by_or_null(dictSize) dict, size_t dictSize,
                                ZSTD_dictLoadMethod_e dictLoadMethod,
                                ZSTD_dictContentType_e dictContentType)
{
    size_t const neededSpace = ZSTD_estimateDDictSize(dictSize, dictLoadMethod);
    ZSTD_DDict* ddict;
    BYTE* const sBytes = MEM_bytes(sBuffer, sBufferSize);
    const BYTE* content = MEM_cbytes(dict, dictSize);
    assert(sBuffer != NULL);
    assert(dict != NULL || dictSize == 0);
    if ((size_t)sBuffer & 7) return NULL;   /* 8-aligned */
    if (ZSTD_isError(neededSpace) || sBufferSize < neededSpace) return NULL;
    ddict = ZSTD_DDict_inPlace(sBytes, sBufferSize);
    if (dictLoadMethod == ZSTD_dlm_byCopy && dictSize != 0) {
        ZSTD_memcpy(sBytes + sizeof(ZSTD_DDict), content, dictSize);  /* local copy */
        content = sBytes + sizeof(ZSTD_DDict);
    }
    if (ZSTD_isError( ZSTD_initDDict_internal(ddict,
                                              content, dictSize,
                                              ZSTD_dlm_byRef, dictContentType) ))
        return NULL;
    return ddict;
}


size_t ZSTD_freeDDict(ZSTD_DDict* ZSTD_NULLABLE ddict)
{
    if (ddict==NULL) return 0;   /* support free on NULL */
    {   ZSTD_customMem const cMem = ddict->cMem;
        ZSTD_customFree(ddict->dictBuffer, cMem);
        ZSTD_DDict_free(ddict, cMem);
        return 0;
    }
}

/*! ZSTD_estimateDDictSize() :
 *  Estimate amount of memory that will be needed to create a dictionary for decompression.
 *  Note : dictionary created by reference using ZSTD_dlm_byRef are smaller */
size_t ZSTD_estimateDDictSize(size_t dictSize, ZSTD_dictLoadMethod_e dictLoadMethod)
{
    if (dictLoadMethod == ZSTD_dlm_byRef) return sizeof(ZSTD_DDict);
    RETURN_ERROR_IF(dictSize > (size_t)-1 - sizeof(ZSTD_DDict),
                    memory_allocation, "DDict size overflow");
    return sizeof(ZSTD_DDict) + dictSize;
}

size_t ZSTD_sizeof_DDict(const ZSTD_DDict* ZSTD_NULLABLE ddict)
{
    if (ddict==NULL) return 0;   /* support sizeof on NULL */
    return sizeof(*ddict) + (ddict->dictBuffer ? ddict->dictSize : 0) ;
}

/*! ZSTD_getDictID_fromDDict() :
 *  Provides the dictID of the dictionary loaded into `ddict`.
 *  If @return == 0, the dictionary is not conformant to Zstandard specification, or empty.
 *  Non-conformant dictionaries can still be loaded, but as content-only dictionaries. */
unsigned ZSTD_getDictID_fromDDict(const ZSTD_DDict* ZSTD_NULLABLE ddict)
{
    if (ddict==NULL) return 0;
    return ddict->dictID;
}
