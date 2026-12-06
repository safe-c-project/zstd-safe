# zstd under Safe C

Branch `safe-c` of zstd v1.6.0 (916e8e70b) ports the decoder, `lib/common` and
`lib/decompress`, to Safe C. `lib/compress` (phase 2) is not started.

**Status: the decoder is at zero Safe C errors, ownership checks on, and decodes at
upstream speed.** Every file of `lib/common` and `lib/decompress` compiles under `-fsafe-c`
with 0 errors and 0 warnings (it was 232 ownership errors), and zstd's own fuzzer and
zstreamtest pass when linked with the Safe C decoder (`tests/safec-gate.sh`). Decode
at level 3 takes 0.96x the cycles of upstream v1.6.0 built by the same compiler without
`-fsafe-c` (1.04x its speed; it was 0.88x): the sequence copy is one hand-checked kernel,
`ZSTD_execSequenceFast()`, compiled without run-time checks and proved in bounds by
ESBMC under preconditions that checked code tests once per block (see "Speed, kernel
round" and "Kernels proved by ESBMC"). 3.5% of the decoder's lines are in `__unsafe`
functions (3.3% before this round), plus 23 `__unsafe { }` blocks of a line or two.
Compiler: `~/git/llvm-safe-c-fam/build.snap-main/bin/clang` (safe-c main 3fdd13e,
a frozen copy; the scripts default to it, `SAFEC_CC` overrides).

## How the counts are taken

```
./safe-c-count.sh        # per file: front, all, warn
```

`all` is `-fsafe-c -fsyntax-only -ferror-limit=0 -w -Ilib -Ilib/common
-DZSTD_LEGACY_SUPPORT=0`: every rule, ownership included. `front` adds
`-mllvm -safe-c-ownership=false` (bounds, null, types, casts only). `warn` is `all`
without `-w`. Headers count once per `.c` file that includes them. The count is the
single-threaded build: with `-DZSTD_MULTITHREAD`, `pool.c` and `threading.c` (the
compressor's worker pool) have 57 errors and belong to the compressor phase.

## Gates

| Gate | Command | Result at the last commit |
|---|---|---|
| All of the Safe C gate, one script | `tests/safec-gate.sh` (`T=20` seconds per tester) | PASS: count `0 0 0`; single-to-indexable + single-to-count 0; `fuzzer -T20s -s1` 1326 tests; `zstreamtest -T20s -s1` 1381 tests; golden-decompression 4 decoded, golden-decompression-errors 3 refused; round trip 35 ok; ESBMC PASS |
| Error count | `./safe-c-count.sh` | front 0, all 0, warn 0 |
| Plain builds unchanged | `make -C lib libzstd.a MOREFLAGS=-Werror`, with and without `ZSTD_LEGACY_SUPPORT=0` | clean (Apple clang 21) |
| zstd's own tests, system clang | `./safe-c-test.sh` (decodecorpus, fuzzer, zstreamtest; 10 s each, seed 1) | PASS |
| Byte-identical decode | `./safe-c-build.sh safec`, then `zstd-safec -dc` of 5 files x levels 1..19 and `--ultra -22` | 100 / 100 identical |
| Mutation fuzz | `./safe-c-fuzz.sh 3000 1 stock asan safec` | see "Fuzz" |
| Speed | `./safe-c-bench.sh 3 stock fork safec` | see "Speed" |
| ESBMC proofs of the kernels | `tests/safec-esbmc.sh` (also the last step of `tests/safec-gate.sh`) | PASS: `exec_sequence_fast` proved in 47 s, its planted bug found in 84 s |

`safe-c-build.sh` builds a single-threaded `zstd` CLI with the decoder compiled as
Safe C (`-fsafe-c -O3`, ownership on), and the compressor,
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
| `ZSTD_copyMatch()` (zstd_decompress_block.c) | kernel | out and match each hold `matchLength + WILDCOPY_OVERLENGTH` bytes, checked at the call or given by the kernel that calls it |
| `ZSTD_execSequenceFast()` (zstd_decompress_block.c) | kernel | its own tests of each sequence plus block preconditions tested in checked code; proved by ESBMC (see "Kernels proved by ESBMC") |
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

### Speed, ownership round

One run, `zstd -b -d -i1` of the 5 level-3 files, best of 8 rounds with the binaries
interleaved, load average 2.9 (other jobs on the machine), all three built by
`build.snap-main` clang with `safe-c-build.sh`:

| Build | MB/s | vs fork |
|---|---|---|
| fork: this tree, no `-fsafe-c` (`NAME=r2fork ./safe-c-build.sh fork`) | 2128.0 | 1.000x |
| Safe C, previous port state 8d6e33f4a, ownership off | 2008.1 | 0.944x |
| Safe C, this round, ownership on | 1844.8 | 0.867x |

The round lost 8.1% against the previous state, which breaks the 3% rule; it is
recorded here and not yet fixed (the budget ran out before the cause was isolated).
What is known: linking this round's objects with the previous `huf_decompress.o`
recovered about half (0.90x to 0.95x of the previous state in a noisier run), so
about half is in the Huffman decoder and half in `zstd_decompress_block.c`.
Candidates, in the order to test them:

1. HUF fast loops: they were `__unsafe _No_bounds_checks` kernels; such functions are
   still ownership-checked and may not hold local arrays of pointers, so they became
   plain `__unsafe` functions over `__unsafe_indexable` locals read from `_Unchecked
   __bidi_indexable` args fields through accessors. Compare the loops' assembly.
2. Sequence stage: `seqState_t` no longer holds the tables and the bit stream (no
   nested views), the three tables are a `__counted_by` view, `litPtr` is passed by
   value and advanced by the caller, DCtx pointer fields are read through accessors.
3. The match copy of a dictionary-spanning match is now `ZSTD_safecopy()` (rare).

This is compiler work or a different typing of those structures, not a hand-checked
kernel.

### Speed, kernel round

The user's call (2026-12-06): hand-checked `__unsafe _No_bounds_checks` kernels are
allowed for hot loops, proved safe by ESBMC; target 0.97x of upstream built by the same
compiler without `-fsafe-c`.

Where the time went: `sample` of the level-3 decode put 85% of the gap in
`ZSTD_decompressSequences` (Huffman, XXH64 and the FSE table build were within a few
percent of fork). Marking `ZSTD_execSequence()` `_No_bounds_checks` as a measurement
closed all of it, so the checks were the conversions of output, literals and match to
`__counted_by` at the `ZSTD_copySequence()` call, every sequence.

The kernel: `ZSTD_execSequenceFast()` does zstd's own tests of a sequence (literals end by
`litLimit`, the sequence ends `WILDCOPY_OVERLENGTH` before `oend`, the match is in the
prefix, or in the extDict segment and then the prefix) in integer form that cannot wrap,
and copies with `ZSTD_copySequence()` / `ZSTD_copyMatch()`; anything else returns 0 and
takes the checked `ZSTD_execSequence()`, now out of line. Its preconditions are about the
bounds of the pointers it is given (op's bounds hold `[prefixStart, oend)`, litPtr's hold
`[litPtr, litLimit + WILDCOPY_OVERLENGTH)`, dictEnd's hold `[dictEnd - dictSize,
dictEnd)`); `ZSTD_seqFastBlockOk()` reads them with `__builtin_get_pointer_lower_bound()`
/ `_upper_bound()` before each block, and a block that fails them is decoded by
`ZSTD_decompressSequences_checked()`, the same body with the kernel off (constant
`seqFast` = 0). No block of the corpus or of the gate fails them; the fuzzer found the
one case that does (an empty `dst` with history elsewhere, no sequences), which is why
it falls back instead of returning an error.

Bench: `zstd -qdc` of the 5 level-3 files concatenated 300 times (640 MB of frames),
best of 9 interleaved runs, user time and `cycles elapsed` from `/usr/bin/time -l`
(cycles are the steadier number: another agent kept the load at 4 to 8). Upstream is
v1.6.0, built by `build.snap-main` clang without `-fsafe-c`.

| Build | user | cycles (G) | instructions (G) | upstream cycles / cycles |
|---|---|---|---|---|
| upstream v1.6.0, no `-fsafe-c` | 1.48 s | 6.112 | 26.64 | 1.000x |
| port, plain (`fork`, no `-fsafe-c`) | 1.49 s | 6.128 | 26.65 | 0.997x |
| port, `-fsafe-c`, start of round (4a478dcb0) | 1.68 s | 6.907 | 36.95 | 0.885x |
| port, `-fsafe-c`, this round | 1.42 s | 5.866 | 31.40 | 1.042x |

Steps (each against upstream in the same interleaved run; the hot loop's register
allocation moved by up to 15% on small changes, so the order matters less than the end):

| Step | cycles (G) | vs upstream |
|---|---|---|
| kernel for prefix matches, block test in the body before the loop | 6.578 | 0.93x |
| the same with the block test replaced by a constant (measurement only) | 6.061 | 1.01x |
| extDict matches in the kernel, checked path out of line, test in the body | 6.781 | 0.90x |
| block test moved out of the body into `ZSTD_decompressSequences()` | 5.879 | 1.04x |
| checked fallback instance for a block that fails the test | 5.866 | 1.04x |

Any test before the sequence loop, even a call to a `noinline` function, made the loop
spill the bit container and the repeat offsets (about 10%); in the caller it costs
nothing. Streaming decode sends about 5% of sequences through extDict (the window wraps
in the ring buffer), which is why the kernel covers them: out of line, the checked path
for those cost 10%.

Plain builds: unchanged. The new code is under `__SAFE_C__` (or `ZSTD_ESBMC`, for the
proof), except that `ZSTD_copySequence()` calls the new `ZSTD_copyMatch()` for its match
half; the system compiler's and the fork compiler's code for `zstd_decompress_block.c`
are byte-identical to r2's (`otool -tX` of the object, both compilers).
`make -C lib libzstd.a MOREFLAGS=-Werror` is clean.

## Kernels proved by ESBMC

`tests/safec-esbmc.sh` (run by `tests/safec-gate.sh`): ESBMC 8.5.0, `--i386-linux --64
--overflow-check --memory-leak-check`, bounds and pointer checks and unwinding
assertions on (ESBMC's defaults; an `--unwind` too small fails the proof, checked: 8
fails). The harness includes the shipped `zstd_decompress_block.c` with
`-DZSTD_ESBMC` (which keeps the Safe C build's `ZSTD_copy16()`, a 16-byte memmove).
Each buffer is `malloc`ed at exactly the size the preconditions allow, so any access
past it is a violation; lengths and offset are unconstrained `size_t`. The script then
plants a one-off bound in a copy of `lib/` and requires ESBMC to fail.

| Kernel | Lines | Preconditions | Where established | ESBMC bounds | Time |
|---|---|---|---|---|---|
| `ZSTD_execSequenceFast()`, with `ZSTD_copySequence()`, `ZSTD_copyMatch()`, `ZSTD_wildcopy()`, `ZSTD_overlapCopy8()` in it (zstd_decompress_block.c, zstd_internal.h) | 39 + 11 + 19 + 33 + 23 | op's bounds hold `[prefixStart, oend)`, `prefixStart <= op`; litPtr's hold `[litPtr, litLimit + 32)`; dictEnd's hold `[dictEnd - dictSize, dictEnd)`. The kernel tests `op <= oend` and `litPtr <= litLimit` itself | `ZSTD_seqFastBlockOk()` in `ZSTD_decompressSequences()`, per block, from the pointers' own bounds; the loop only moves op and litPtr forward | output 1..80 bytes, literals 32..64, dictionary 0..16, any lengths and offset; `--unwind 18` | 47 s; planted `room - WILDCOPY_OVERLENGTH + 1`: FAILED in 84 s |

Not proved, and why: the Huffman 4X fast loops (`HUF_decompress4X?_usingDTable_internal_fast_c_loop()`)
stay plain `__unsafe` functions over raw pointers, as before; they are within a few percent
of fork, so they were not touched this round. Their safety rests on table contents
(every cell's length) built elsewhere, which needs a model of `HUF_readDTableX?` before
ESBMC can say anything.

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
| 0554af103, 28b2db6f4 | 0 | 0 | ownership: DCtx/DDict fields `_Owned` or `_Unchecked` behind accessors, `ZSTD_customMem` a view, bit stream / FSE state / seq tables as views, no pointer-to-pointer parameters; `tests/safec-gate.sh`; 4 run-time traps and 1 ABI crash found by zstd's fuzzer on the Safe C build and fixed |
| 7a2c22229 | 0 | 0 | `ZSTD_execSequenceFast()` kernel, block preconditions tested once per block, ESBMC proof in the gate (0.885x to 1.04x of upstream at level 3) |

## Ownership (done for the decoder)

How the 232 errors went away:

| Was | Now |
|---|---|
| DCtx fields that point into the caller's buffers or the DCtx itself (tables, window, literals, `ddict`) | `_Unchecked`, read only through `ZSTD_DCtx_<field>()` accessors (`ZSTD_DCTX_ACCESSOR`, one `__unsafe { }` each); zstd.h's contract keeps the window and a referenced DDict alive |
| `ddictLocal`, `ddictSet`, `inBuff`, the hash set's table, `DDict.dictBuffer` | `_Owned`; moved out with `ZSTD_TAKE()` to free; `outBuff` is computed from `inBuff` |
| `ZSTD_customMem` by value (73 sites) | a `_View`; contexts keep a `ZSTD_customMemStore` (`_Unchecked` opaque) with load/store helpers |
| `ZSTD_inBuffer.src`, `ZSTD_outBuffer.dst` | `_Unchecked` (a function may change one view; `ZSTD_decompressStream()` changes two); two trusted accessors |
| `BIT_DStream_t`, `BIT_CStream_t`, `FSE_DState_t`, the sequence tables | `_View` structs with `__counted_by` fields, set by macros in the function that declares them |
| pointer-to-pointer parameters | results returned, or a count the caller adds |
| casts between table and header types | `ZSTD_CAST_FN` functions (function-level `__unsafe`, bounds kept) |

`__unsafe` in `lib/common`, `lib/decompress`, `zstd.h`: 62 sites, 284 of 24,509 lines
(1.16%), counted as each function-level `__unsafe` body, each `__unsafe { }` block and
each cast function. Lines changed against v1.6.0 in those directories: 2768 added,
1338 removed of 25,677 (about 11%).

Traps the Safe C build had that only zstd's own testers found (all fixed):
`&entropy->LLTable` used as a workspace over three tables; `XXH_memcpy()` returning
memcpy's result with length 0; `_Take()` of the counted hash set table; a zero-size
`output->dst` stored in a one-object pointer; and `ZSTD_DDict_dictContent()` returning
a bounded pointer to test code compiled without `-fsafe-c` (a crash, not a trap).

## Compiler asks (this round)

Standalone repros, one per file, in
`/private/tmp/claude-501/s/814337870465/scratchpad/asks/zstd/` (not committed):

| File | What |
|---|---|
| `01-paren-arg-is-a-pointer-cast.c` | a parenthesized pointer argument is treated as a cast |
| `02-cast-between-pointer-free-types.c` | a cast between types that hold no pointers has no ownership rule (14 cast functions) |
| `03-struct-with-function-pointer-by-value.c` | a struct of function pointers "owns memory" and cannot be passed by value (73 sites) |
| `04-one-changed-view-per-function.c` | only one `_View` may change per function (in/out buffers became `_Unchecked`) |
| `12-pointer-into-either-of-two-buffers.c` | a pointer that is in one borrowed parameter or another by path is rejected (6 sites) |
| `13-return-memcpy-result-traps-on-zero-length.c` | accepted, traps at run time |
| `14-take-of-counted-field-loses-count.c` | `_Take()` of a counted field gives one element; indexing it compiles and traps |
| `15-wide-pointer-result-changes-abi-silently.c` | an extern function with a wide-pointer result links with plain callers and crashes |

Seen, no repro written yet: no nested views or arrays of borrows; a view with a
`__bidi_indexable` field has no layout rule; a callee cannot set a view's pointer from
another parameter; arithmetic on `_Unchecked` pointers counts as following them;
`(&x)->p` count-group assignment is rejected; `_Unchecked` is not honored on
pointer-to-pointer fields; `__unsafe _No_bounds_checks` functions keep ownership
checks, so a kernel cannot hold a local array of pointers (probably part of the
speed loss); `-Wunused-unsafe` fires on a `__unsafe static` that the race rule needs.

## Left

1. Speed: done at level 3 (1.04x of upstream). Rerun the all-levels table (`./safe-c-bench.sh 3 ...`) on a quiet machine.
2. `lib/compress` (not started; `FSE_CState_t` is behind `ZSTD_SAFEC_COMPRESSOR`),
   and `pool.c` / `threading.c` with `ZSTD_MULTITHREAD`.
3. Legacy decoders (`ZSTD_LEGACY_SUPPORT`) are outside the count.

## Repros (`safe-c-repros/`, not committed)

| File | What |
|---|---|
| `01-wide-field-copies-block-sroa.c` | run-time overlap checks on the compiler's copies of `__bidi_indexable` fields keep a small struct on the stack |
| `02-single-void-to-sized-param.c` | an unannotated `const void*` (size 0) passed to `__sized_by(n)` is a warning, not an error, and traps at run time |
| `03-fsafe-c-codegen-cost.md` | the numbers above |
| `04-pointer-form-checks-not-folded.c` | pointer-form bounds checks survive `-O3` unless an integer index check dominates them; an `__ended_by` pair folds |
