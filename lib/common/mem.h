/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */

#ifndef MEM_H_MODULE
#define MEM_H_MODULE

/*-****************************************
*  Dependencies
******************************************/
#include <stddef.h>  /* size_t, ptrdiff_t */
#include "compiler.h"  /* __has_builtin */
#include "debug.h"  /* DEBUG_STATIC_ASSERT */
#include "zstd_deps.h"  /* ZSTD_memcpy */


/*-****************************************
*  Compiler specifics
******************************************/
#if defined(_MSC_VER)   /* Visual Studio */
#   include <stdlib.h>  /* _byteswap_ulong */
#   include <intrin.h>  /* _byteswap_* */
#elif defined(__ICCARM__)
#   include <intrinsics.h>
#endif

/*-**************************************************************
*  Basic Types
*****************************************************************/
#if  !defined (__VMS) && (defined (__cplusplus) || (defined (__STDC_VERSION__) && (__STDC_VERSION__ >= 199901L) /* C99 */) )
#  if defined(_AIX)
#    include <inttypes.h>
#  else
#    include <stdint.h> /* intptr_t */
#  endif
  typedef   uint8_t BYTE;
  typedef   uint8_t U8;
  typedef    int8_t S8;
  typedef  uint16_t U16;
  typedef   int16_t S16;
  typedef  uint32_t U32;
  typedef   int32_t S32;
  typedef  uint64_t U64;
  typedef   int64_t S64;
#else
# include <limits.h>
#if CHAR_BIT != 8
#  error "this implementation requires char to be exactly 8-bit type"
#endif
  typedef unsigned char      BYTE;
  typedef unsigned char      U8;
  typedef   signed char      S8;
#if USHRT_MAX != 65535
#  error "this implementation requires short to be exactly 16-bit type"
#endif
  typedef unsigned short      U16;
  typedef   signed short      S16;
#if UINT_MAX != 4294967295
#  error "this implementation requires int to be exactly 32-bit type"
#endif
  typedef unsigned int        U32;
  typedef   signed int        S32;
/* note : there are no limits defined for long long type in C90.
 * limits exist in C99, however, in such case, <stdint.h> is preferred */
  typedef unsigned long long  U64;
  typedef   signed long long  S64;
#endif

/*-**************************************************************
*  Memory I/O API
*****************************************************************/
/*=== Static platform detection ===*/
MEM_STATIC unsigned MEM_32bits(void);
MEM_STATIC unsigned MEM_64bits(void);
MEM_STATIC unsigned MEM_isLittleEndian(void);

/*=== Native unaligned read/write ===*/
MEM_STATIC U16 MEM_read16(const void* __sized_by(2) memPtr);
MEM_STATIC U32 MEM_read32(const void* __sized_by(4) memPtr);
MEM_STATIC U64 MEM_read64(const void* __sized_by(8) memPtr);
MEM_STATIC size_t MEM_readST(const void* __sized_by(sizeof(size_t)) memPtr);

MEM_STATIC void MEM_write16(void* __sized_by(2) memPtr, U16 value);
MEM_STATIC void MEM_write32(void* __sized_by(4) memPtr, U32 value);
MEM_STATIC void MEM_write64(void* __sized_by(8) memPtr, U64 value);

/*=== Little endian unaligned read/write ===*/
MEM_STATIC U16 MEM_readLE16(const void* __sized_by(2) memPtr);
MEM_STATIC U32 MEM_readLE24(const void* __sized_by(3) memPtr);
MEM_STATIC U32 MEM_readLE32(const void* __sized_by(4) memPtr);
MEM_STATIC U64 MEM_readLE64(const void* __sized_by(8) memPtr);
MEM_STATIC size_t MEM_readLEST(const void* __sized_by(sizeof(size_t)) memPtr);

MEM_STATIC void MEM_writeLE16(void* __sized_by(2) memPtr, U16 val);
MEM_STATIC void MEM_writeLE24(void* __sized_by(3) memPtr, U32 val);
MEM_STATIC void MEM_writeLE32(void* __sized_by(4) memPtr, U32 val32);
MEM_STATIC void MEM_writeLE64(void* __sized_by(8) memPtr, U64 val64);
MEM_STATIC void MEM_writeLEST(void* __sized_by(sizeof(size_t)) memPtr, size_t val);

/*=== Big endian unaligned read/write ===*/
MEM_STATIC U32 MEM_readBE32(const void* __sized_by(4) memPtr);
MEM_STATIC U64 MEM_readBE64(const void* __sized_by(8) memPtr);
MEM_STATIC size_t MEM_readBEST(const void* __sized_by(sizeof(size_t)) memPtr);

MEM_STATIC void MEM_writeBE32(void* __sized_by(4) memPtr, U32 val32);
MEM_STATIC void MEM_writeBE64(void* __sized_by(8) memPtr, U64 val64);
MEM_STATIC void MEM_writeBEST(void* __sized_by(sizeof(size_t)) memPtr, size_t val);

/*=== Byteswap ===*/
MEM_STATIC U32 MEM_swap32(U32 in);
MEM_STATIC U64 MEM_swap64(U64 in);
MEM_STATIC size_t MEM_swapST(size_t in);


/*-**************************************************************
*  Memory I/O Implementation
*****************************************************************/
/* MEM_FORCE_MEMORY_ACCESS : For accessing unaligned memory:
 * Method 0 : always use `memcpy()`. Safe and portable.
 * Method 1 : Use compiler extension to set unaligned access.
 * Method 2 : direct access. This method is portable but violate C standard.
 *            It can generate buggy code on targets depending on alignment.
 * Default  : method 1 if supported, else method 0
 */
#ifndef MEM_FORCE_MEMORY_ACCESS   /* can be defined externally, on command line for example */
#  if defined(__GNUC__) && !defined(__SAFE_C__) /* Safe C: method 0, a checked memcpy */
#    define MEM_FORCE_MEMORY_ACCESS 1
#  endif
#endif

MEM_STATIC unsigned MEM_32bits(void) { return sizeof(size_t)==4; }
MEM_STATIC unsigned MEM_64bits(void) { return sizeof(size_t)==8; }

MEM_STATIC unsigned MEM_isLittleEndian(void)
{
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    return 1;
#elif defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
    return 0;
#elif defined(__clang__) && __LITTLE_ENDIAN__
    return 1;
#elif defined(__clang__) && __BIG_ENDIAN__
    return 0;
#elif defined(_MSC_VER) && (_M_X64 || _M_IX86)
    return 1;
#elif defined(__DMC__) && defined(_M_IX86)
    return 1;
#elif defined(__IAR_SYSTEMS_ICC__) && __LITTLE_ENDIAN__
    return 1;
#else
    const union { U32 u; BYTE c[4]; } one = { 1 };   /* don't use static : performance detrimental  */
    return one.c[0];
#endif
}

#if defined(MEM_FORCE_MEMORY_ACCESS) && (MEM_FORCE_MEMORY_ACCESS==2)

/* violates C standard, by lying on structure alignment.
Only use if no other choice to achieve best performance on target platform */
MEM_STATIC U16 MEM_read16(const void* __sized_by(2) memPtr) { return *(const U16*) memPtr; }
MEM_STATIC U32 MEM_read32(const void* __sized_by(4) memPtr) { return *(const U32*) memPtr; }
MEM_STATIC U64 MEM_read64(const void* __sized_by(8) memPtr) { return *(const U64*) memPtr; }
MEM_STATIC size_t MEM_readST(const void* __sized_by(sizeof(size_t)) memPtr) { return *(const size_t*) memPtr; }

MEM_STATIC void MEM_write16(void* __sized_by(2) memPtr, U16 value) { *(U16*)memPtr = value; }
MEM_STATIC void MEM_write32(void* __sized_by(4) memPtr, U32 value) { *(U32*)memPtr = value; }
MEM_STATIC void MEM_write64(void* __sized_by(8) memPtr, U64 value) { *(U64*)memPtr = value; }

#elif defined(MEM_FORCE_MEMORY_ACCESS) && (MEM_FORCE_MEMORY_ACCESS==1)

typedef __attribute__((aligned(1))) U16 unalign16;
typedef __attribute__((aligned(1))) U32 unalign32;
typedef __attribute__((aligned(1))) U64 unalign64;
typedef __attribute__((aligned(1))) size_t unalignArch;

MEM_STATIC U16 MEM_read16(const void* __sized_by(2) ptr) { return *(const unalign16*)ptr; }
MEM_STATIC U32 MEM_read32(const void* __sized_by(4) ptr) { return *(const unalign32*)ptr; }
MEM_STATIC U64 MEM_read64(const void* __sized_by(8) ptr) { return *(const unalign64*)ptr; }
MEM_STATIC size_t MEM_readST(const void* __sized_by(sizeof(size_t)) ptr) { return *(const unalignArch*)ptr; }

MEM_STATIC void MEM_write16(void* __sized_by(2) memPtr, U16 value) { *(unalign16*)memPtr = value; }
MEM_STATIC void MEM_write32(void* __sized_by(4) memPtr, U32 value) { *(unalign32*)memPtr = value; }
MEM_STATIC void MEM_write64(void* __sized_by(8) memPtr, U64 value) { *(unalign64*)memPtr = value; }

#else

/* default method, safe and standard.
   can sometimes prove slower */

#if defined(__SAFE_C__)
/* Safe C checks a memcpy for overlap at run time; these copy into or out of a local */
#  define MEM_copyFixed ZSTD_memmove
#else
#  define MEM_copyFixed ZSTD_memcpy
#endif

MEM_STATIC U16 MEM_read16(const void* __sized_by(2) memPtr)
{
    U16 val; MEM_copyFixed(&val, memPtr, sizeof(val)); return val;
}

MEM_STATIC U32 MEM_read32(const void* __sized_by(4) memPtr)
{
    U32 val; MEM_copyFixed(&val, memPtr, sizeof(val)); return val;
}

MEM_STATIC U64 MEM_read64(const void* __sized_by(8) memPtr)
{
    U64 val; MEM_copyFixed(&val, memPtr, sizeof(val)); return val;
}

MEM_STATIC size_t MEM_readST(const void* __sized_by(sizeof(size_t)) memPtr)
{
    size_t val; MEM_copyFixed(&val, memPtr, sizeof(val)); return val;
}

MEM_STATIC void MEM_write16(void* __sized_by(2) memPtr, U16 value)
{
    MEM_copyFixed(memPtr, &value, sizeof(value));
}

MEM_STATIC void MEM_write32(void* __sized_by(4) memPtr, U32 value)
{
    MEM_copyFixed(memPtr, &value, sizeof(value));
}

MEM_STATIC void MEM_write64(void* __sized_by(8) memPtr, U64 value)
{
    MEM_copyFixed(memPtr, &value, sizeof(value));
}

#endif /* MEM_FORCE_MEMORY_ACCESS */

MEM_STATIC U32 MEM_swap32_fallback(U32 in)
{
    return  ((in << 24) & 0xff000000 ) |
            ((in <<  8) & 0x00ff0000 ) |
            ((in >>  8) & 0x0000ff00 ) |
            ((in >> 24) & 0x000000ff );
}

MEM_STATIC U32 MEM_swap32(U32 in)
{
#if defined(_MSC_VER)     /* Visual Studio */
    return _byteswap_ulong(in);
#elif (defined (__GNUC__) && (__GNUC__ * 100 + __GNUC_MINOR__ >= 403)) \
  || (defined(__clang__) && __has_builtin(__builtin_bswap32))
    return __builtin_bswap32(in);
#elif defined(__ICCARM__)
    return __REV(in);
#else
    return MEM_swap32_fallback(in);
#endif
}

MEM_STATIC U64 MEM_swap64_fallback(U64 in)
{
     return  ((in << 56) & 0xff00000000000000ULL) |
            ((in << 40) & 0x00ff000000000000ULL) |
            ((in << 24) & 0x0000ff0000000000ULL) |
            ((in << 8)  & 0x000000ff00000000ULL) |
            ((in >> 8)  & 0x00000000ff000000ULL) |
            ((in >> 24) & 0x0000000000ff0000ULL) |
            ((in >> 40) & 0x000000000000ff00ULL) |
            ((in >> 56) & 0x00000000000000ffULL);
}

MEM_STATIC U64 MEM_swap64(U64 in)
{
#if defined(_MSC_VER)     /* Visual Studio */
    return _byteswap_uint64(in);
#elif (defined (__GNUC__) && (__GNUC__ * 100 + __GNUC_MINOR__ >= 403)) \
  || (defined(__clang__) && __has_builtin(__builtin_bswap64))
    return __builtin_bswap64(in);
#else
    return MEM_swap64_fallback(in);
#endif
}

MEM_STATIC size_t MEM_swapST(size_t in)
{
    if (MEM_32bits())
        return (size_t)MEM_swap32((U32)in);
    else
        return (size_t)MEM_swap64((U64)in);
}

/*=== Little endian r/w ===*/

MEM_STATIC U16 MEM_readLE16(const void* __sized_by(2) memPtr)
{
    if (MEM_isLittleEndian())
        return MEM_read16(memPtr);
    else {
        U16 const v = MEM_read16(memPtr);
        return (U16)((v >> 8) | (v << 8));
    }
}

MEM_STATIC void MEM_writeLE16(void* __sized_by(2) memPtr, U16 val)
{
    if (MEM_isLittleEndian()) {
        MEM_write16(memPtr, val);
    } else {
        MEM_write16(memPtr, (U16)((val >> 8) | (val << 8)));
    }
}

MEM_STATIC U32 MEM_readLE24(const void* __sized_by(3) memPtr)
{
    BYTE b[3];
    ZSTD_memcpy(b, memPtr, 3);
    return (U32)b[0] + ((U32)b[1] << 8) + ((U32)b[2] << 16);
}

MEM_STATIC void MEM_writeLE24(void* __sized_by(3) memPtr, U32 val)
{
    BYTE b[3];
    b[0] = (BYTE)val; b[1] = (BYTE)(val >> 8); b[2] = (BYTE)(val >> 16);
    ZSTD_memcpy(memPtr, b, 3);
}

MEM_STATIC U32 MEM_readLE32(const void* __sized_by(4) memPtr)
{
    if (MEM_isLittleEndian())
        return MEM_read32(memPtr);
    else
        return MEM_swap32(MEM_read32(memPtr));
}

MEM_STATIC void MEM_writeLE32(void* __sized_by(4) memPtr, U32 val32)
{
    if (MEM_isLittleEndian())
        MEM_write32(memPtr, val32);
    else
        MEM_write32(memPtr, MEM_swap32(val32));
}

MEM_STATIC U64 MEM_readLE64(const void* __sized_by(8) memPtr)
{
    if (MEM_isLittleEndian())
        return MEM_read64(memPtr);
    else
        return MEM_swap64(MEM_read64(memPtr));
}

MEM_STATIC void MEM_writeLE64(void* __sized_by(8) memPtr, U64 val64)
{
    if (MEM_isLittleEndian())
        MEM_write64(memPtr, val64);
    else
        MEM_write64(memPtr, MEM_swap64(val64));
}

MEM_STATIC size_t MEM_readLEST(const void* __sized_by(sizeof(size_t)) memPtr)
{
    if (MEM_32bits())
        return (size_t)MEM_readLE32(memPtr);
    else
        return (size_t)MEM_readLE64(memPtr);
}

MEM_STATIC void MEM_writeLEST(void* __sized_by(sizeof(size_t)) memPtr, size_t val)
{
    if (MEM_32bits())
        MEM_writeLE32(memPtr, (U32)val);
    else
        MEM_writeLE64(memPtr, (U64)val);
}

/*=== Big endian r/w ===*/

MEM_STATIC U32 MEM_readBE32(const void* __sized_by(4) memPtr)
{
    if (MEM_isLittleEndian())
        return MEM_swap32(MEM_read32(memPtr));
    else
        return MEM_read32(memPtr);
}

MEM_STATIC void MEM_writeBE32(void* __sized_by(4) memPtr, U32 val32)
{
    if (MEM_isLittleEndian())
        MEM_write32(memPtr, MEM_swap32(val32));
    else
        MEM_write32(memPtr, val32);
}

MEM_STATIC U64 MEM_readBE64(const void* __sized_by(8) memPtr)
{
    if (MEM_isLittleEndian())
        return MEM_swap64(MEM_read64(memPtr));
    else
        return MEM_read64(memPtr);
}

MEM_STATIC void MEM_writeBE64(void* __sized_by(8) memPtr, U64 val64)
{
    if (MEM_isLittleEndian())
        MEM_write64(memPtr, MEM_swap64(val64));
    else
        MEM_write64(memPtr, val64);
}

MEM_STATIC size_t MEM_readBEST(const void* __sized_by(sizeof(size_t)) memPtr)
{
    if (MEM_32bits())
        return (size_t)MEM_readBE32(memPtr);
    else
        return (size_t)MEM_readBE64(memPtr);
}

MEM_STATIC void MEM_writeBEST(void* __sized_by(sizeof(size_t)) memPtr, size_t val)
{
    if (MEM_32bits())
        MEM_writeBE32(memPtr, (U32)val);
    else
        MEM_writeBE64(memPtr, (U64)val);
}

/* code only tested on 32 and 64 bits systems */
MEM_STATIC void MEM_check(void) { DEBUG_STATIC_ASSERT((sizeof(size_t)==4) || (sizeof(size_t)==8)); }

/* MEM_bytes(), MEM_cbytes() : zstd passes byte buffers as `void*` with a size. These
 * give one its byte type and its bounds, once, where it comes in. A null pointer,
 * allowed with size 0, becomes an empty buffer that no access can reach, so callers
 * need no null test.
 * MEM_u32s() : a workspace, passed as `void*` with its size in bytes, as U32 cells;
 * typed views of it (U16, BYTE, tables of integer structs) are then ordinary checked
 * casts.
 * Trusted (Safe C): a `void*` could point at memory that holds pointers. The API says
 * these buffers hold bytes, and zstd's workspaces are its own integer scratch memory,
 * 4-byte aligned as documented. Other compilers: casts. */
/* ZSTD_CAST_FN(name, To, From) defines `name(p)`: p as a To*, with p's bounds.
 * Safe C: its ownership checker has no rule for a cast between pointers to different
 * types, even ones that hold no pointers, and asks for the cast to be in a function
 * marked __unsafe. Use it only between types that hold no pointers and where From is
 * aligned for To (zstd's tables and workspaces are U32 or wider). */
#define ZSTD_CAST_FN(name, To, From) \
    ZSTD_SAFEC_TRUSTED MEM_STATIC To* __bidi_indexable name(From* __bidi_indexable p) { return (To*)p; }

#if defined(__SAFE_C__)
MEM_STATIC BYTE* __counted_by(size)
MEM_bytes(void* _Nullable __sized_by_or_null(size) p, size_t size)
{
    /* never read or written: the view of it is empty */
    static const BYTE MEM_noBytes[1] = { 0 };
    if (p == NULL) __unsafe { return __unsafe_forge_bidi_indexable(BYTE*, MEM_noBytes, 0); }
    __unsafe { return __unsafe_forge_bidi_indexable(BYTE*, p, size); }
}
MEM_STATIC const BYTE* __counted_by(size)
MEM_cbytes(const void* _Nullable __sized_by_or_null(size) p, size_t size)
{
    static const BYTE MEM_noBytes[1] = { 0 };
    if (p == NULL) __unsafe { return __unsafe_forge_bidi_indexable(const BYTE*, MEM_noBytes, 0); }
    __unsafe { return __unsafe_forge_bidi_indexable(const BYTE*, p, size); }
}
MEM_STATIC U32* __counted_by(size / sizeof(U32))
MEM_u32s(void* __sized_by(size) p, size_t size)
{
    __unsafe { return __unsafe_forge_bidi_indexable(U32*, p, size / sizeof(U32) * sizeof(U32)); }
}
#else
#  define MEM_bytes(p, size) ((BYTE*)(p))
#  define MEM_cbytes(p, size) ((const BYTE*)(p))
#  define MEM_u32s(p, size) ((U32*)(p))
#endif

#endif /* MEM_H_MODULE */
