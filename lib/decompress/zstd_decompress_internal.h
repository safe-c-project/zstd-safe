/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */


/* zstd_decompress_internal:
 * objects and definitions shared within lib/decompress modules */

 #ifndef ZSTD_DECOMPRESS_INTERNAL_H
 #define ZSTD_DECOMPRESS_INTERNAL_H


/*-*******************************************************
 *  Dependencies
 *********************************************************/
#include "../common/mem.h"             /* BYTE, U16, U32 */
#include "../common/allocations.h"     /* ZSTD_customMemStore */
#include "../common/zstd_internal.h"   /* constants : MaxLL, MaxML, MaxOff, LLFSELog, etc. */



/*-*******************************************************
 *  Constants
 *********************************************************/
static UNUSED_ATTR const U32 LL_base[MaxLL+1] = {
                 0,    1,    2,     3,     4,     5,     6,      7,
                 8,    9,   10,    11,    12,    13,    14,     15,
                16,   18,   20,    22,    24,    28,    32,     40,
                48,   64, 0x80, 0x100, 0x200, 0x400, 0x800, 0x1000,
                0x2000, 0x4000, 0x8000, 0x10000 };

static UNUSED_ATTR const U32 OF_base[MaxOff+1] = {
                 0,        1,       1,       5,     0xD,     0x1D,     0x3D,     0x7D,
                 0xFD,   0x1FD,   0x3FD,   0x7FD,   0xFFD,   0x1FFD,   0x3FFD,   0x7FFD,
                 0xFFFD, 0x1FFFD, 0x3FFFD, 0x7FFFD, 0xFFFFD, 0x1FFFFD, 0x3FFFFD, 0x7FFFFD,
                 0xFFFFFD, 0x1FFFFFD, 0x3FFFFFD, 0x7FFFFFD, 0xFFFFFFD, 0x1FFFFFFD, 0x3FFFFFFD, 0x7FFFFFFD };

static UNUSED_ATTR const U8 OF_bits[MaxOff+1] = {
                     0,  1,  2,  3,  4,  5,  6,  7,
                     8,  9, 10, 11, 12, 13, 14, 15,
                    16, 17, 18, 19, 20, 21, 22, 23,
                    24, 25, 26, 27, 28, 29, 30, 31 };

static UNUSED_ATTR const U32 ML_base[MaxML+1] = {
                     3,  4,  5,    6,     7,     8,     9,    10,
                    11, 12, 13,   14,    15,    16,    17,    18,
                    19, 20, 21,   22,    23,    24,    25,    26,
                    27, 28, 29,   30,    31,    32,    33,    34,
                    35, 37, 39,   41,    43,    47,    51,    59,
                    67, 83, 99, 0x83, 0x103, 0x203, 0x403, 0x803,
                    0x1003, 0x2003, 0x4003, 0x8003, 0x10003 };


/*-*******************************************************
 *  Decompression types
 *********************************************************/
 typedef struct {
     U32 fastMode;
     U32 tableLog;
 } ZSTD_seqSymbol_header;

 typedef struct {
     U16  nextState;
     BYTE nbAdditionalBits;
     BYTE nbBits;
     U32  baseValue;
 } ZSTD_seqSymbol;

 #define SEQSYMBOL_TABLE_SIZE(log)   (1 + (1 << (log)))

#define ZSTD_BUILD_FSE_TABLE_WKSP_SIZE (sizeof(S16) * (MaxSeq + 1) + (1u << MaxFSELog) + sizeof(U64))
#define ZSTD_BUILD_FSE_TABLE_WKSP_SIZE_U32 ((ZSTD_BUILD_FSE_TABLE_WKSP_SIZE + sizeof(U32) - 1) / sizeof(U32))
#define ZSTD_HUFFDTABLE_CAPACITY_LOG 12

typedef struct {
    ZSTD_seqSymbol LLTable[SEQSYMBOL_TABLE_SIZE(LLFSELog)];    /* Note : Space reserved for FSE Tables */
    ZSTD_seqSymbol OFTable[SEQSYMBOL_TABLE_SIZE(OffFSELog)];   /* is also used as temporary workspace while building hufTable during DDict creation */
    ZSTD_seqSymbol MLTable[SEQSYMBOL_TABLE_SIZE(MLFSELog)];    /* and therefore must be at least HUF_DECOMPRESS_WORKSPACE_SIZE large */
    HUF_DTable hufTable[HUF_DTABLE_SIZE(ZSTD_HUFFDTABLE_CAPACITY_LOG)];  /* can accommodate HUF_decompress4X */
    U32 rep[ZSTD_REP_NUM];
    U32 workspace[ZSTD_BUILD_FSE_TABLE_WKSP_SIZE_U32];
} ZSTD_entropyDTables_t;

typedef enum { ZSTDds_getFrameHeaderSize, ZSTDds_decodeFrameHeader,
               ZSTDds_decodeBlockHeader, ZSTDds_decompressBlock,
               ZSTDds_decompressLastBlock, ZSTDds_checkChecksum,
               ZSTDds_decodeSkippableHeader, ZSTDds_skipFrame } ZSTD_dStage;

typedef enum { zdss_init=0, zdss_loadHeader,
               zdss_read, zdss_load, zdss_flush } ZSTD_dStreamStage;

typedef enum {
    ZSTD_use_indefinitely = -1,  /* Use the dictionary indefinitely */
    ZSTD_dont_use = 0,           /* Do not use the dictionary (if one exists free it) */
    ZSTD_use_once = 1            /* Use the dictionary once and set to ZSTD_dont_use */
} ZSTD_dictUses_e;

/* One cell of the hash set. The set owns its table; the DDicts are the application's,
 * which keeps them alive while referenced (zstd.h), so the pointer is _Unchecked. It is
 * in a struct because Safe C does not take that mark on a pointer to a pointer. */
typedef struct { const ZSTD_DDict* _Unchecked ZSTD_NULLABLE ddict; } ZSTD_DDictSlot;

/* Hashset for storing references to multiple ZSTD_DDict within ZSTD_DCtx */
typedef struct {
    ZSTD_DDictSlot* _Owned ZSTD_NULLABLE __counted_by_or_null(ddictPtrTableSize) ddictPtrTable;
    size_t ddictPtrTableSize;
    size_t ddictPtrCount;
} ZSTD_DDictHashSet;

#ifndef ZSTD_DECODER_INTERNAL_BUFFER
#  define ZSTD_DECODER_INTERNAL_BUFFER  (1 << 16)
#endif

#define ZSTD_LBMIN 64
#define ZSTD_LBMAX (128 << 10)

/* extra buffer, compensates when dst is not large enough to store litBuffer */
#define ZSTD_LITBUFFEREXTRASIZE  BOUNDED(ZSTD_LBMIN, ZSTD_DECODER_INTERNAL_BUFFER, ZSTD_LBMAX)

/* ZSTD_NO_HISTORY : what the history pointers (previousDstEnd, prefixStart, virtualStart,
 * dictEnd) hold before there is any. Safe C: a static sentinel instead of NULL, so they
 * are never null and arithmetic on them needs no test; the window it begins is empty,
 * so no offset reaches it. Other compilers: NULL, as before. */
#if defined(__SAFE_C__)
static const BYTE ZSTD_noHistory[1] = { 0 };
#  define ZSTD_NO_HISTORY (ZSTD_noHistory)
#else
#  define ZSTD_NO_HISTORY NULL
#endif

typedef enum {
    ZSTD_not_in_dst = 0,  /* Stored entirely within litExtraBuffer */
    ZSTD_in_dst = 1,           /* Stored entirely within dst (in memory after current output write) */
    ZSTD_split = 2            /* Split between litExtraBuffer and dst */
} ZSTD_litLocation_e;

struct ZSTD_DCtx_s
{
    /* Safe C: the pointers below carry their bounds (__bidi_indexable); the DCtx is
     * opaque, and only decoder code, all compiled alike, reads its layout.
     * Those marked _Unchecked point at memory the DCtx does not own: the caller's
     * output and dictionary, a DDict, the default tables, or the DCtx's own tables
     * and buffers. They are stored and compared freely, and read through the
     * ZSTD_DCtx_xxx() accessors below. */
    const ZSTD_seqSymbol* _Unchecked __bidi_indexable LLTptr;
    const ZSTD_seqSymbol* _Unchecked __bidi_indexable MLTptr;
    const ZSTD_seqSymbol* _Unchecked __bidi_indexable OFTptr;
    const HUF_DTable* _Unchecked __counted_by(HUF_DTABLE_CAPACITY) HUFptr;
    ZSTD_entropyDTables_t entropy;
    U32 workspace[HUF_DECOMPRESS_WORKSPACE_SIZE_U32];   /* space needed when building huffman tables */
    const BYTE* _Unchecked __bidi_indexable previousDstEnd;   /* detect continuity */
    const BYTE* _Unchecked __bidi_indexable prefixStart;      /* start of current segment */
    const BYTE* _Unchecked __bidi_indexable virtualStart;     /* virtual start of previous segment if it was just before current one; never dereferenced */
    const BYTE* _Unchecked __bidi_indexable dictEnd;          /* end of previous segment */
    size_t expected;
    ZSTD_FrameHeader fParams;
    U64 processedCSize;
    U64 decodedSize;
    blockType_e bType;            /* used in ZSTD_decompressContinue(), store blockType between block header decoding and block decompression stages */
    ZSTD_dStage stage;
    U32 litEntropy;
    U32 fseEntropy;
    XXH64_state_t xxhState;
    size_t headerSize;
    ZSTD_format_e format;
    ZSTD_forceIgnoreChecksum_e forceIgnoreChecksum;   /* User specified: if == 1, will ignore checksums in compressed frame. Default == 0 */
    U32 validateChecksum;         /* if == 1, will validate checksum. Is == 1 if (fParams.checksumFlag == 1) and (forceIgnoreChecksum == 0). */
    const BYTE* _Unchecked __bidi_indexable litPtr;
    ZSTD_customMemStore customMem;
    size_t litSize;
    size_t rleSize;
    size_t staticSize;
    int isFrameDecompression;
#if DYNAMIC_BMI2
    int bmi2;                     /* == 1 if the CPU supports BMI2 and 0 otherwise when CPU state
                                   * is cached per context. Never read this directly: use ZSTD_DCtx_get_bmi2(),
                                   * which also handles builds
                                   * where cached CPU state is not used. */
#endif

    /* dictionary */
    ZSTD_DDict* _Owned ZSTD_NULLABLE ddictLocal;
    const ZSTD_DDict* _Unchecked ZSTD_NULLABLE ddict;     /* single-DDict state; NULL while ddictSet exists */
    U32 dictID;
    int ddictIsCold;             /* if == 1 : dictionary is "new" for working context, and presumed "cold" (not in cpu cache) */
    ZSTD_dictUses_e dictUses;
    ZSTD_DDictHashSet* _Owned ZSTD_NULLABLE ddictSet;                    /* Hash set for multiple ddicts */
    ZSTD_refMultipleDDicts_e refMultipleDDicts;     /* User specified: if == 1, will allow references to multiple DDicts. Default == 0 (disabled) */
    int disableHufAsm;
    int maxBlockSizeParam;

    /* streaming */
    ZSTD_dStreamStage streamStage;
    char* _Owned ZSTD_NULLABLE __bidi_indexable inBuff;   /* one allocation: input buffer, then the output buffer (see ZSTD_DCtx_outBuff()) */
    size_t inBuffSize;
    size_t inPos;
    size_t maxWindowSize;
    size_t outBuffSize;
    size_t outStart;
    size_t outEnd;
    size_t lhSize;
#if defined(ZSTD_LEGACY_SUPPORT) && (ZSTD_LEGACY_SUPPORT>=1)
    void* legacyContext;
    U32 previousLegacyVersion;
    U32 legacyVersion;
#endif
    U32 hostageByte;
    int noForwardProgress;
    ZSTD_bufferMode_e outBufferMode;
    /* what ZSTD_outBuffer held at the end of the last call, kept only to compare */
    size_t expectedOutDst;   /* the address, to compare: never followed */
    size_t expectedOutSize;
    size_t expectedOutPos;

    /* workspace */
    BYTE* _Unchecked __bidi_indexable litBuffer;
    const BYTE* _Unchecked __bidi_indexable litBufferEnd;
    ZSTD_litLocation_e litBufferLocation;
    BYTE litExtraBuffer[ZSTD_LITBUFFEREXTRASIZE + WILDCOPY_OVERLENGTH]; /* literal buffer can be split between storage within dst and within this scratch buffer */
    BYTE headerBuffer[ZSTD_FRAMEHEADERSIZE_MAX];

    size_t oversizedDuration;

#ifdef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
    BYTE const* ZSTD_NULLABLE __bidi_indexable dictContentBeginForFuzzing;
    BYTE const* ZSTD_NULLABLE __bidi_indexable dictContentEndForFuzzing;
#endif

    /* Tracing */
#if ZSTD_TRACE
    ZSTD_TraceCtx traceCtx;
    size_t traceDictSize;       /* size of the dictionary installed for this frame */
#endif
};  /* typedef'd to ZSTD_DCtx within "zstd.h" */

/* Accessors for the DCtx's _Unchecked pointers. Under Safe C the read is in an
 * `__unsafe` block: nothing checks that what they point at is still there. It is,
 * because zstd.h asks the caller to keep the previous output, the dictionary and any
 * referenced DDict in place while decoding continues, and the rest points into the
 * DCtx itself or at static tables. The result is a borrow that ends with the DCtx's. */
#define ZSTD_DCTX_ACCESSOR(type, bounds, field, qual) \
    MEM_STATIC type bounds ZSTD_DCtx_##field(qual ZSTD_DCtx* dctx) { __unsafe { return dctx->field; } }
ZSTD_DCTX_ACCESSOR(const ZSTD_seqSymbol*, __bidi_indexable, LLTptr, const)
ZSTD_DCTX_ACCESSOR(const ZSTD_seqSymbol*, __bidi_indexable, MLTptr, const)
ZSTD_DCTX_ACCESSOR(const ZSTD_seqSymbol*, __bidi_indexable, OFTptr, const)
ZSTD_DCTX_ACCESSOR(const HUF_DTable*, __counted_by(HUF_DTABLE_CAPACITY), HUFptr, const)
ZSTD_DCTX_ACCESSOR(const BYTE*, __bidi_indexable, previousDstEnd, const)
ZSTD_DCTX_ACCESSOR(const BYTE*, __bidi_indexable, prefixStart, const)
ZSTD_DCTX_ACCESSOR(const BYTE*, __bidi_indexable, virtualStart, const)
ZSTD_DCTX_ACCESSOR(const BYTE*, __bidi_indexable, dictEnd, const)
ZSTD_DCTX_ACCESSOR(const BYTE*, __bidi_indexable, litPtr, const)
ZSTD_DCTX_ACCESSOR(const BYTE*, __bidi_indexable, litBufferEnd, const)
ZSTD_DCTX_ACCESSOR(BYTE*, __bidi_indexable, litBuffer, )
ZSTD_DCTX_ACCESSOR(const ZSTD_DDict*, ZSTD_NULLABLE, ddict, const)

/**
 * @returns the cached per-context BMI2 dispatch hint, or 0 when the build does
 *          not use cached CPU state.
 *
 * Beware: this is *not* a "does the CPU support BMI2" test. When BMI2 is enabled
 * at compile time, DYNAMIC_BMI2 is 0: the whole library is already compiled with
 * BMI2, no separate variant exists, and this returns 0 even though the CPU does
 * support BMI2. Only use the result as a dispatch hint passed to a lower-level
 * BMI2/default selector. Integrations may ignore the cached hint and consult
 * their own CPU-feature policy at that selector.
 */
MEM_STATIC int ZSTD_DCtx_get_bmi2(const struct ZSTD_DCtx_s *dctx) {
#if DYNAMIC_BMI2
    return dctx->bmi2;
#else
    (void)dctx;
    return 0;
#endif
}

/*-*******************************************************
 *  Shared internal functions
 *********************************************************/

/*! ZSTD_loadDEntropy() :
 *  dict : must point at beginning of a valid zstd dictionary.
 * @return : size of dictionary header (size of magic number + dict ID + entropy tables) */
size_t ZSTD_loadDEntropy(ZSTD_entropyDTables_t* entropy,
                   const void* ZSTD_NULLABLE const __sized_by_or_null(dictSize) dict, size_t const dictSize);

/*! ZSTD_checkContinuity() :
 *  check if next `dst` follows previous position, where decompression ended.
 *  If yes, do nothing (continue on current segment).
 *  If not, classify previous segment as "external dictionary", and start a new segment.
 *  A zero dstSize leaves history unchanged. Callers must only advance
 *  previousDstEnd when bytes are actually produced or inserted.
 *  This function cannot fail. */
void ZSTD_checkContinuity(ZSTD_DCtx* dctx, const void* ZSTD_NULLABLE __sized_by_or_null(dstSize) dst, size_t dstSize);


#endif /* ZSTD_DECOMPRESS_INTERNAL_H */
