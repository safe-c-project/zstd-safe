# zstd under Safe C

Branch `safe-c` of zstd v1.6.0 (916e8e70b) ports the decoder, `lib/common` and
`lib/decompress`, to Safe C. `lib/compress` (phase 2) is not started.

**Status: stopped on speed.** Every in-scope file compiles under `-fsafe-c` with 0
front-end errors, the Safe C decoder decodes the corpus byte-identically at every
level, and it never crashes unchecked on 3,000 mutated frames. With the newest fork
compiler it decodes level 3 at about 0.915x of the fork compiler without `-fsafe-c`
(it was 0.895x at the start of this round), still outside the ~3% budget. What is
left is mostly the sequence stage (about 6 of the 8.5 points), and there the cost is
the pointer-form bounds checks that `-O3` does not fold and the registers that wide
pointers take (see "Where the time goes"). Ownership (the `all` column) is not done:
232 errors.

## How the counts are taken

```
./safe-c-count.sh        # per file: front, all, warn
```

`front` is `-fsafe-c -fsyntax-only -ferror-limit=0 -w -Ilib -Ilib/common
-DZSTD_LEGACY_SUPPORT=0 -mllvm -safe-c-ownership=false`: bounds, null, types, casts.
`all` is the same without the ownership flag, the command of the brief; ownership
errors appear only in a file whose front-end errors are gone. `warn` is `front`
without `-w`: `-Wbounds-safety-single-to-count` is only a warning there, and every
one is a trap at run time (two were, see the repros). Headers count once per `.c`
file that includes them.

## Gates

| Gate | Command | Result at the last commit |
|---|---|---|
| Error count | `./safe-c-count.sh` | front 0, warn 0, all 232 |
| Plain builds unchanged | `make -C lib libzstd.a MOREFLAGS=-Werror`, with and without `ZSTD_LEGACY_SUPPORT=0` | clean (Apple clang 21) |
| zstd's own tests, system clang | `./safe-c-test.sh` (decodecorpus, fuzzer, zstreamtest; 10 s each, seed 1) | PASS |
| Byte-identical decode | `./safe-c-build.sh safec`, then `zstd-safec -dc` of 5 files x levels 1..19 and `--ultra -22` | 100 / 100 identical |
| Mutation fuzz | `./safe-c-fuzz.sh 3000 1 stock asan safec` | see "Fuzz" |
| Speed | `./safe-c-bench.sh 3 stock fork safec` | see "Speed" |

`safe-c-build.sh` builds a single-threaded `zstd` CLI with the decoder compiled as
Safe C (`-fsafe-c -mllvm -safe-c-ownership=false -O3`), and the compressor,
dictBuilder and programs by the system compiler with upstream's flags. Safe C
objects link with stock objects: stock code calling Safe C code is fine. The other
direction is refused at link time: a Safe C file that calls a function compiled
without `-fsafe-c` leaves `___safec_type_differs_or_defined_without_safe_c.<fn>.<hash>`
undefined. That is why `lib/common` and `lib/decompress` must be Safe C together.

## Design

| Where | What |
|---|---|
| `lib/common/safec.h` | copy of `safe-c-std/safec.h`; `compiler.h` and `xxhash.h` include it. Annotations are empty for other compilers |
| `zstd_errors.h` | `ZSTD_SIZED(n)`, `ZSTD_SIZED_OR_NULL(n)`, `ZSTD_NULLABLE`, `ZSTD_STATIC_STR`: the public headers' spellings, empty unless `__SAFE_C__` |
| `zstd.h` | every `void* p, size_t n` pair is `ZSTD_NULLABLE ZSTD_SIZED_OR_NULL(n)`, as are `ZSTD_inBuffer.src`, `ZSTD_outBuffer.dst`, `ZSTD_customMem`'s fields; constructors return `ZSTD_NULLABLE`. API and ABI unchanged |
| `mem.h` | `MEM_read*`/`MEM_write*` take `__sized_by(N)`; memcpy method under Safe C (`MEM_copyFixed` is memmove there: Safe C checks memcpy for overlap at run time) |
| byte views | `MEM_bytes()`, `MEM_cbytes()`, `MEM_u32s()`: a `void*` buffer or workspace given its byte or U32 type and its bounds once, where it comes in |
| `bitstream.h` | under Safe C, `BIT_DStream_t` is a counted `start`, `size` and a `pos`; other compilers keep `ptr`, `start`, `limitPtr`. Accessor macros keep one body |
| `fse.h`, `huf.h` | tables passed with their size: FSE decode tables `__bidi_indexable`, Huffman DTables `__counted_by(HUF_DTABLE_CAPACITY)` (every DTable zstd uses holds 2^12 + 1 cells) |
| `FSE_readNCount_bounded()` | new: takes the size of `normalizedCounter`; zstd's decoder uses it. `FSE_readNCount[_bmi2]()` keep their API as trusted shims |
| `ZSTD_DCtx` | pointer fields `__bidi_indexable` (the DCtx is opaque; only decoder code sees its layout); `ddict`, `ddictLocal`, `ddictSet`, `inBuff`, `outBuff` `_Nullable` |
| history | `previousDstEnd`, `prefixStart`, `virtualStart`, `dictEnd` start at `ZSTD_NO_HISTORY`, a static sentinel under Safe C (NULL elsewhere), so they are never null |
| windows | per block, `ZSTD_outWithHistory()` makes the output pointer whose bounds start at `prefixStart` (earlier output in the same buffer), and `ZSTD_dictEndWithHistory()` the extDict window. Matches are checked against them. When literals sit in `dst` after the output, the output's bounds end where they start |
| `ZSTD_fseState` | under Safe C a counted table (`1 << tableLog`, checked against the table when set) |
| asm | `ZSTD_DISABLE_ASM` under Safe C (the x86-64 Huffman loop reads `HUF_DecompressFastArgs`, whose layout changes); the C loops run |
| index checks | `ZSTD_SAFEC_INDEX_CHECK(i, n)` (compiler.h): traps unless `i < n`. Written before array accesses in hot loops (FSE table build): `-O3` drops the pointer-form checks of an access that an integer index check dominates, and folds them in no other case found (`safe-c-repros/04-...`) |
| XXH64 stripes | `XXH64_stripe()` reads a 32-byte stripe as one `__counted_by(32)` pointer: one check per stripe, not per 8-byte read, with the accumulators in registers |

## Trusted sites

`ZSTD_SAFEC_TRUSTED` is a function-level `__unsafe` (Safe C's rules off in the body,
ownership included; `_Trusted` no longer exists); `ZSTD_SAFEC_KERNEL` is `__unsafe
_No_bounds_checks`. Both are empty for other compilers. Where only a line or two needs
it, the site is an `__unsafe { }` block instead (a function-level `__unsafe` whose body
would pass the ownership checks is an error). Each site has its reason in a comment
above it.

| Site | Kind | Why it is in bounds / safe |
|---|---|---|
| `MEM_bytes()`, `MEM_cbytes()` (mem.h) | `__unsafe { }` | the API passes byte buffers as `void*` with their size; a `void*` could point at memory holding pointers, the API says these hold bytes. NULL (size 0) becomes an empty buffer |
| `MEM_u32s()` (mem.h) | `__unsafe { }` | workspaces are zstd's own 4-byte aligned integer scratch memory (documented); typed views of them are then ordinary checked casts |
| `XXH_bytes()` (xxhash.h) | `__unsafe { }` | the same, for xxHash's `input` |
| `ZSTD_customMalloc/Calloc/Free()` (allocations.h) | trusted, `alloc_size` | the application's allocator returns `size` bytes or NULL (zstd.h's contract); callers get the bounds they asked for |
| `FSE_readNCount_bmi2()` (entropy_common.c) | `__unsafe { }` shim | fse.h asks for `*maxSVPtr+1` cells, a size behind a pointer; zstd's own callers use the checked `FSE_readNCount_bounded()` |
| `ZSTD_outWithHistory()`, `ZSTD_dictEndWithHistory()` (zstd_decompress_block.c) | `__unsafe { }` | earlier output and the extDict are not in this call's `dst`; `ZSTD_checkContinuity()` keeps `prefixStart` only while each `dst` continues the last output, and sets `dictEnd`/`virtualStart` together; the API asks the caller to keep both in place |
| `ZSTD_DDict_inPlace/free()` (zstd_ddict.c), `ZSTD_DCtx_inPlace/free()`, `ZSTD_DDictHashSet_free()`, `ZSTD_DDictTable_free()` (zstd_decompress.c) | trusted | caller bytes become a struct that holds pointers (zeroed first under Safe C), and typed pointers go back to the allocator. The `_alloc()` functions are checked: their bodies pass Safe C (calloc under Safe C) |
| `ZSTD_wildcopy()` (zstd_internal.h) | kernel | its `dst` and `src` are checked at the call to hold `length + WILDCOPY_OVERLENGTH` bytes; its loops touch fewer |
| `ZSTD_copySequence()` (zstd_decompress_block.c) | kernel | output, literals and match source are each checked at the call against `length + WILDCOPY_OVERLENGTH`; the copies stay within them |
| `HUF_decompress4X1_usingDTable_internal_fast_c_loop()`, `..._4X2_...()` (huf_decompress.c) | kernel | the loops' own limits, recomputed before each pass from pointers `HUF_DecompressFastArgs_init()` made (checked): `olimit` keeps `op[3] <= oend` and `ip[0] >= ilowest`, `ip[s] >= ip[s-1]` is tested, segments are laid out in order. Raw pointers inside; on exit the checked pointers move on by the same distance, keeping their bounds |
| `g_debuglevel` (debug.c) | `__unsafe` global | a debug knob, set before threads start |

## Fuzz

`safe-c-fuzz.sh`: 32 frames (4 inputs: 32 KB of the zstd source tar, 64 KB of
`/bin/zsh`, the llvm-safe-c README, 16 KB of datagen; levels 1, 3, 9, 19; with and
without checksum), each mutant 1 to 4 random bytes replaced, a third also cut short.
Oracle: the stock build with ASan (`EXTRA="-fsanitize=address -g -O1" NAME=asan`).

| Build | decoded | zstd error | Safe C trap | ASan report | unchecked crash |
|---|---|---|---|---|---|
| stock (Apple clang) | 509 | 2,491 | - | - | 0 |
| stock + ASan | 509 | 2,491 | - | 0 | 0 |
| Safe C decoder | 509 | 2,491 | 0 | - | 0 |

3,000 mutants, seed 1. The three builds agree on every count: no mutant reached a
memory error in stock zstd, and Safe C neither trapped nor crashed.


## Speed

Level 3, the gate used while working: `safe-c-bench/bin/zstd-<mode> -qdc` of the 5
level-3 files concatenated 48 times (446 MB of frames), user CPU time, best of 9 runs,
the order of the binaries rotating each round. `zstd -b` is too noisy for steps of
1-2% on this machine (other jobs run on it; a binary's slot in the round moved it by
3%). Apple M4, built by `safe-c-build.sh`, decoder by the fork's clang
(`.../agent-a7dae952200b1ba13/build.noindex/bin/clang`) with and without `-fsafe-c`.

| Build | user time | vs fork |
|---|---|---|
| fork (no `-fsafe-c`) | 751 ms | 1.000x |
| Safe C at 6e9b42c2b (start of this round) | 840 ms | 0.895x |
| Safe C at 18056a6f2 (XXH64 stripes, FSE build index checks) | 821 ms | 0.915x |
| measurement only: `ZSTD_execSequence()` and `ZSTD_overlapCopy8()` as `_No_bounds_checks` | 787 ms | 0.955x |

All levels, `./safe-c-bench.sh 3 ... zstd-stock zstd-fork zstd-safec` at 6e9b42c2b
(start of this round, MB/s of decompressed output; corpus as before: `datagen
-g20MB -P50 -s1`, a tar of `/usr/share/dict`, `/bin/zsh`, llvm-safe-c `README.md`,
`git archive 916e8e70b lib`):

| Level | stock | fork | Safe C | Safe C / fork |
|---|---|---|---|---|
| 1 | 2444.3 | 2428.0 | 2178.2 | 0.90x |
| 2 | 2324.8 | 2307.0 | 2083.1 | 0.90x |
| 3 | 2031.4 | 2012.8 | 1804.5 | 0.90x |
| 4 | 1930.9 | 1917.3 | 1723.9 | 0.90x |
| 5 | 1891.2 | 1875.1 | 1677.5 | 0.89x |
| 6 | 1938.4 | 1927.9 | 1724.0 | 0.89x |
| 7 | 1894.7 | 1872.5 | 1697.6 | 0.91x |
| 8 | 1918.3 | 1896.0 | 1718.5 | 0.91x |
| 9 | 1844.5 | 1822.1 | 1655.8 | 0.91x |
| 10 | 1814.8 | 1789.5 | 1635.7 | 0.91x |
| 11 | 1816.4 | 1789.9 | 1634.1 | 0.91x |
| 12 | 1815.6 | 1787.3 | 1634.5 | 0.91x |
| 13 | 1814.5 | 1790.5 | 1631.6 | 0.91x |
| 14 | 1815.1 | 1791.8 | 1630.6 | 0.91x |
| 15 | 1813.5 | 1786.4 | 1635.7 | 0.92x |
| 16 | 2222.8 | 2190.0 | 1939.3 | 0.89x |
| 17 | 2004.2 | 1968.3 | 1745.0 | 0.89x |
| 18 | 1919.6 | 1896.3 | 1668.1 | 0.88x |
| 19 | 1923.4 | 1901.9 | 1675.3 | 0.88x |
| 22 (--ultra) | 1927.6 | 1903.3 | 1669.9 | 0.88x |

The same table at 18056a6f2 is not in yet: the machine was loaded by other jobs when
it ran (stock and fork moved by up to 30% between levels), so those numbers were
dropped. Rerun `./safe-c-bench.sh 3 ...` on a quiet machine.

Plain builds: this round's changes are under `__SAFE_C__` (or `XXH_SAFEC_BUILD`),
except one declaration split in the FSE table build; the system compiler's code for
`zstd_decompress_block.c` is byte-identical to that of 568e75cd1.

## Where the time goes

PC samples (`SIGPROF` in the process, level-3 corpus) against the fork compiler
without `-fsafe-c`, as time per unit of work, at the start of this round:

| Stage | Safe C / fork | Points of the gap |
|---|---|---|
| sequences (`ZSTD_decompressSequences`) | 1.11x | 6.7 |
| FSE table build (`ZSTD_buildFSETable`) | 1.63x | 2.1 |
| XXH64 (`XXH64_update`) | 1.24x | 2.0 |
| Huffman (`HUF_decompress4X2`) | 1.02x | 0.4 |

What worked (fixed-work gate above):

| Change | Gain |
|---|---|
| `XXH64_stripe()`: one `__counted_by(32)` conversion per 32-byte stripe, accumulators in locals | +1.4 points |
| `ZSTD_SAFEC_INDEX_CHECK()` before the FSE table build's array accesses | +1 point |

What did not (measured and reverted):

| Change | Result | Why |
|---|---|---|
| FSE state lookups: explicit `state < tableSize` before the cell access | 0.836x (from 0.893x) | in the loop the pointer checks stayed; the explicit check was added on top |
| FSE tables as fixed `const ZSTD_seqSymbol (*)[512]` (every table, defaults included, padded to 513 cells under Safe C) with a constant index check | 0.865x | the table bounds left the registers and the 9 checks became 3 compares to a constant, but the loop got slower (the short-offset path, which spills, took twice the samples) |
| decode side as `_No_bounds_checks` (measurement only) | slower than with checks | as above: removing checks in `ZSTD_decodeSequence()` changes the loop's register allocation for the worse |
| `ZSTD_SPAN_FITS()`: the three conversion checks of the `ZSTD_copySequence()` call written out ahead, in the compiler's form | 0.894x (no change) | the compiler drops its copies, so the count stays the same; zstd's own checks cannot be dropped for it |
| `ZSTD_overlapCopy8()` body inside the copy kernel | 0.897x (no change) | the short-offset path is a mispredicted branch to code that spills, in fork too |

The remaining gap: removing every check in `ZSTD_execSequence()` (measurement only)
gives 0.955x, so about 5.5 points are the checks of the copy path, chiefly the three
conversions to `__counted_by()` at the `ZSTD_copySequence()` call (a range test and a
size test each, about 9 branches and 27 instructions a sequence, against zstd's own
3). The other 4.5 points are spread: register pressure in the sequence loop (Safe C
keeps the bounds of `op`, `litPtr`, `prefixStart`, `virtualStart`, `dictEnd` and the
FSE tables live; the bitstream container is spilled to the stack in the hot loop),
the rest of the FSE table build, XXH64's tail.

Why the checks stay: `-fsafe-c` emits its checks in pointer form (`p + i + 1 <=
upper`, `lower <= p + i`) on GEPs without `nuw`, and `-O3` folds them only where an
integer index check dominates the access (`safe-c-repros/04-...`). A fixed array with
a masked index, or a window plus a position checked against its size, keeps all of
them. An `(op, oend)` pair with `__ended_by` folds completely, but the match pointer
must reach back below `op`, so the output cannot be an `__ended_by` pointer. Getting
under 3% looks like compiler work: index-form checks for subscripts of counted
pointers, `nuw` on their GEPs, or constraint elimination after the checks are
emitted. The other way, a copy kernel taking a window and positions and checking
them itself, moves its safety from types to hand-written checks; not done, that
needs the user's call.

Earlier rounds (other compiler builds): moving `BIT_DStream_t` and `ZSTD_fseState`
to counted pointers, inlining the bitstream functions and passing literals by value
took sequences from 0.38x to 0.55x of stock; the run-time overlap check on memcpy
keeps small structs in memory (`safe-c-repros/01-...`).

## Log

| Commit | front | all | Change |
|---|---|---|---|
| 916e8e70b | 1187 | 1187 | upstream v1.6.0 |
| 186618230 | 642 | 642 | safec.h vendored; mem, bitstream, fse, copy primitives annotated; scripts |
| 9f3fcf959 | 484 | 551 | common files clean: allocations, entropy_common, fse_decompress, xxhash |
| a01c12ef7 | 0 | 248 | decoder clean: huf, block, ddict, frame decoding |
| f1ee0247e | 0 | 232 | decoder runs under `-fsafe-c`; Huffman kernels in registers; sequence copy kernel; counted bitstream and FSE state |
| 6e9b42c2b | 0 | 232 | `_Trusted` gone: function-level `__unsafe` or `__unsafe { }` blocks; safec.h updated; the struct allocators checked again |
| 18056a6f2 | 0 | 232 | XXH64 one check per 32-byte stripe; index checks in the FSE table build (0.895x to 0.915x of fork at level 3) |

## Ownership (not done)

232 errors in the `all` column: 127 pointer fields that store borrows (the DCtx,
DDict, HUF args), 73 `ZSTD_customMem` passed by value (it holds the allocator's
`opaque`), 12 pointer-to-pointer parameters, 8 pointer casts, 6 globals holding
pointers (the default tables), the rest single cases. They are a design decision
(which DCtx fields are `_Owned`, `_Unchecked` or indices), not mechanical.

## Repros (`safe-c-repros/`, not committed)

| File | What |
|---|---|
| `01-wide-field-copies-block-sroa.c` | run-time overlap checks on the compiler's copies of `__bidi_indexable` fields keep a small struct on the stack |
| `02-single-void-to-sized-param.c` | an unannotated `const void*` (size 0) passed to `__sized_by(n)` is a warning, not an error, and traps at run time |
| `03-fsafe-c-codegen-cost.md` | the numbers above |
| `04-pointer-form-checks-not-folded.c` | pointer-form bounds checks survive `-O3` unless an integer index check dominates them; an `__ended_by` pair folds |
