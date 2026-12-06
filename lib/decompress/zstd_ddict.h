/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 *
 * This source code is licensed under both the BSD-style license (found in the
 * LICENSE file in the root directory of this source tree) and the GPLv2 (found
 * in the COPYING file in the root directory of this source tree).
 * You may select, at your option, one of the above-listed licenses.
 */


#ifndef ZSTD_DDICT_H
#define ZSTD_DDICT_H

/*-*******************************************************
 *  Dependencies
 *********************************************************/
#include "../common/zstd_deps.h"   /* size_t */
#include "../zstd.h"     /* ZSTD_DDict, and several public functions */


/*-*******************************************************
 *  Interface
 *********************************************************/

/* note: several prototypes are already published in `zstd.h` :
 * ZSTD_createDDict()
 * ZSTD_createDDict_byReference()
 * ZSTD_createDDict_advanced()
 * ZSTD_freeDDict()
 * ZSTD_initStaticDDict()
 * ZSTD_sizeof_DDict()
 * ZSTD_estimateDDictSize()
 * ZSTD_getDictID_fromDict()
 */

/* The complete dictionary blob, including its header. Legacy decoders need
 * the original bytes; ZSTD_copyDDictParameters() excludes the header from
 * modern match history. */
/* ZSTD_DDict_content() is for the decoder: its result carries bounds, which changes
 * how it is returned under Safe C. ZSTD_DDict_dictContent() is the same pointer
 * without bounds, for callers the Safe C compiler does not compile. */
const BYTE* ZSTD_NULLABLE __bidi_indexable ZSTD_DDict_content(const ZSTD_DDict* ddict);
const void* ZSTD_NULLABLE __unsafe_indexable ZSTD_DDict_dictContent(const ZSTD_DDict* ddict);
size_t ZSTD_DDict_dictSize(const ZSTD_DDict* ddict);

void ZSTD_copyDDictParameters(ZSTD_DCtx* dctx, const ZSTD_DDict* ddict);

/* Same as ZSTD_createDDict_advanced(), and sets *errorPtr: 0, or the error code
 * when the result is NULL. */
ZSTD_DDict* ZSTD_OWNED ZSTD_NULLABLE ZSTD_createDDict_advanced_internal(size_t* errorPtr,
                                          const void* ZSTD_NULLABLE __sized_by_or_null(dictSize) dict, size_t dictSize,
                                          ZSTD_dictLoadMethod_e dictLoadMethod,
                                          ZSTD_dictContentType_e dictContentType,
                                          ZSTD_customMem customMem);



#endif /* ZSTD_DDICT_H */
