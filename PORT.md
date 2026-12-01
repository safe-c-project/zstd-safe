# zstd under Safe C

Branch `safe-c` of zstd v1.6.0 (916e8e70b) ports the decoder, `lib/common` and
`lib/decompress`, to Safe C. `lib/compress` (phase 2) is not started.

**Status: stopped on speed.** Every in-scope file compiles under `-fsafe-c` with 0
front-end errors, the Safe C decoder decodes the corpus byte-identically at every
level, and it never crashes unchecked on 3,000 mutated frames. But it decodes at
0.47x to 0.58x of stock (table below), far outside the ~3% budget. The Huffman
stage is now within 7% of stock; the sequence stage is about 2x slower, and most
of that cost is not run-time checks (see "Where the time goes"). Ownership (the
`all` column) is not done: 232 errors.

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

## Trusted sites

`ZSTD_SAFEC_TRUSTED` is `__unsafe _Trusted`; `ZSTD_SAFEC_KERNEL` is `__unsafe
_No_bounds_checks`. Both are empty for other compilers. Each site has its reason in
a comment above it.

| Site | Kind | Why it is in bounds / safe |
|---|---|---|
| `MEM_bytes()`, `MEM_cbytes()` (mem.h) | trusted | the API passes byte buffers as `void*` with their size; a `void*` could point at memory holding pointers, the API says these hold bytes. NULL (size 0) becomes an empty buffer |
| `MEM_u32s()` (mem.h) | trusted | workspaces are zstd's own 4-byte aligned integer scratch memory (documented); typed views of them are then ordinary checked casts |
| `XXH_bytes()` (xxhash.h) | trusted | the same, for xxHash's `input` |
| `ZSTD_customMalloc/Calloc/Free()` (allocations.h) | trusted, `alloc_size` | the application's allocator returns `size` bytes or NULL (zstd.h's contract); callers get the bounds they asked for |
| `FSE_readNCount_bmi2()` (entropy_common.c) | trusted shim | fse.h asks for `*maxSVPtr+1` cells, a size behind a pointer; zstd's own callers use the checked `FSE_readNCount_bounded()` |
| `ZSTD_outWithHistory()`, `ZSTD_dictEndWithHistory()` (zstd_decompress_block.c) | trusted | earlier output and the extDict are not in this call's `dst`; `ZSTD_checkContinuity()` keeps `prefixStart` only while each `dst` continues the last output, and sets `dictEnd`/`virtualStart` together; the API asks the caller to keep both in place |
| `ZSTD_DDict_alloc/inPlace/free()` (zstd_ddict.c), `ZSTD_DCtx_alloc/inPlace/free()`, `ZSTD_DDictHashSet_alloc/free()`, `ZSTD_DDictTable_alloc/free()` (zstd_decompress.c) | trusted | raw allocator or caller bytes become structs that hold pointers; under Safe C they are zeroed first, so no pointer field starts as garbage |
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

`./safe-c-bench.sh 3 safe-c-bench/bin/zstd-stock safe-c-bench/bin/zstd-fork safe-c-bench/bin/zstd-safec`:
decode-only benchmark (`zstd -b -d -i1`, best of 3 rounds, interleaved) of 5 files
precompressed by stock `zstd` at each level: `datagen -g20MB -P50 -s1`, a tar of
`/usr/share/dict`, `/bin/zsh`, llvm-safe-c `README.md`, `git archive 916e8e70b lib`
(SHA-256 sums in `safe-c-bench/corpus/SHA256SUMS`). Apple M4, all three
single-threaded and built by `safe-c-build.sh` from this branch: stock = decoder by
Apple clang 21, fork = decoder by the fork's clang without `-fsafe-c`, Safe C =
decoder under `-fsafe-c`. MB/s of decompressed output.

| Level | stock | fork | Safe C | Safe C / stock |
|---|---|---|---|---|
| 1 | 2439.1 | 2457.2 | 1506.2 | 0.62x |
| 2 | 2323.3 | 2340.4 | 1349.8 | 0.58x |
| 3 | 2032.0 | 2054.3 | 1128.7 | 0.56x |
| 4 | 1936.5 | 1949.6 | 992.2 | 0.51x |
| 5 | 1890.3 | 1909.7 | 950.9 | 0.50x |
| 6 | 1948.2 | 1966.9 | 988.8 | 0.51x |
| 7 | 1895.5 | 1912.2 | 922.3 | 0.49x |
| 8 | 1921.4 | 1932.0 | 941.1 | 0.49x |
| 9 | 1849.8 | 1858.0 | 875.0 | 0.47x |
| 10 | 1813.9 | 1821.5 | 846.0 | 0.47x |
| 11 | 1816.8 | 1825.7 | 847.4 | 0.47x |
| 12 | 1816.7 | 1818.6 | 831.9 | 0.46x |
| 13 | 1813.1 | 1822.9 | 832.7 | 0.46x |
| 14 | 1816.8 | 1821.0 | 844.8 | 0.46x |
| 15 | 1817.1 | 1820.7 | 843.3 | 0.46x |
| 16 | 2224.6 | 2246.0 | 1297.7 | 0.58x |
| 17 | 2005.1 | 2024.5 | 1118.6 | 0.56x |
| 18 | 1920.5 | 1940.8 | 1058.8 | 0.55x |
| 19 | 1924.5 | 1945.7 | 1067.7 | 0.55x |
| 22 (--ultra) | 1927.7 | 1944.6 | 1064.4 | 0.55x |

Before this branch's speed work (the decoder only made to compile): 0.32x to 0.42x.

Plain builds: this branch against upstream 916e8e70b, both by `safe-c-build.sh stock`
(Apple clang, same flags and corpus, `safe-c-bench/speed-plain.txt`): 0.983x to
0.999x, mean 0.992x. Every level is a little slower, so the plain-code changes
(`ZSTD_copySequence()` split out of `ZSTD_execSequence()`, forced inlining in
bitstream.h, element copies in the Huffman loops, literals by value to the end path)
are worth a closer look before this goes further.

The fork column is the fork's clang without `-fsafe-c` on the source of a01c12ef7.


## Where the time goes

Profiles (`sample`) of level-3 decoding, per unit of work against the fork's clang
without `-fsafe-c`: Huffman 1.07x (it was 1.9x before its fast loop kept its state in
registers), sequences about 2.1x, XXH64 about 2x (`XXH_read64` is not even inlined).

The sequence stage is not slow because of its checks:

| Build of the same source (sequence stage, level 3) | MB/s |
|---|---|
| fork clang, no `-fsafe-c` | 2050 |
| `-fbounds-safety -D__SAFE_C__` (Apple's bounds checks, all on) | 1494 |
| `-fsafe-c` | 1133 |
| `-fsafe-c`, every inline helper `__unsafe _No_bounds_checks` (measurement only) | 1194 |

One cause found and worked around: Safe C checks memcpy for overlap at run time,
and that check is applied to the copies the compiler itself makes of
`__bidi_indexable` struct fields; comparing the addresses of stack slots keeps the
whole struct in memory (`safe-c-repros/01-...`). Moving `BIT_DStream_t` and
`ZSTD_fseState` to counted pointers under Safe C, inlining the bitstream
functions, and passing literals by value took sequences from 0.38x to 0.55x of
stock. What remains is in the code `-fsafe-c` generates beyond its checks; the next
step is in the compiler, not here.

## Log

| Commit | front | all | Change |
|---|---|---|---|
| 916e8e70b | 1187 | 1187 | upstream v1.6.0 |
| 186618230 | 642 | 642 | safec.h vendored; mem, bitstream, fse, copy primitives annotated; scripts |
| 9f3fcf959 | 484 | 551 | common files clean: allocations, entropy_common, fse_decompress, xxhash |
| a01c12ef7 | 0 | 248 | decoder clean: huf, block, ddict, frame decoding |
| f1ee0247e | 0 | 232 | decoder runs under `-fsafe-c`; Huffman kernels in registers; sequence copy kernel; counted bitstream and FSE state |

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
