#!/bin/bash
# Safe C gate for the decoder port: exits non-zero on the first failure.
#   1. lib/common + lib/decompress compile under -fsafe-c with 0 errors and 0 warnings,
#      and 0 single-to-indexable / single-to-count conversions (those trap at run time)
#   2. zstd's fuzzer and zstreamtest, linked with the Safe C decoder, pass
#   3. tests/golden-decompression decodes, golden-decompression-errors is refused
#      with an error (not a trap)
#   4. a corpus round-trips through the Safe C decoder at several levels
#   5. tests/safec-esbmc.sh: the ESBMC proofs of the Safe C kernels
# Usage: tests/safec-gate.sh        T=seconds per tester (default 20)
# Only the decoder is compiled by the Safe C compiler; the compressor, dictBuilder,
# programs and testers are compiled by the system compiler. No legacy formats (the
# configuration the port covers), asserts on. The testers need ZSTD_MULTITHREAD (the
# compressor's worker pool): pool.c and threading.c, which only the compressor uses
# when that is set, are then compiled by the system compiler. They pass Safe C in the
# single-threaded build, which step 1 checks.
set -euo pipefail
cd "$(dirname "$0")/.."
SAFEC=${SAFEC_CC:-$HOME/git/llvm-safe-c-fam/build.snap-main/bin/clang}
export SAFEC_CC=$SAFEC
export SDKROOT=${SDKROOT:-$(xcrun --show-sdk-path)}
T=${T:-20}
out=${SAFEC_GATE_DIR:-tests/safec-gate.build}
fail() { echo "safec-gate: FAIL: $*" >&2; exit 1; }

total=$(./safe-c-count.sh | tail -1)
echo "count (front all warn): $total"
[ "$(echo $total)" = "0 0 0 total" ] || fail "Safe C errors or warnings left"
single=0
for f in lib/common/*.c lib/decompress/*.c; do
  n=$("$SAFEC" -fsafe-c -fsyntax-only -Ilib -Ilib/common -DZSTD_LEGACY_SUPPORT=0 -Wno-everything \
      -Wbounds-attributes-implicit-conversion-single-to-explicit-indexable \
      -Wbounds-safety-single-to-count "$f" 2>&1 | grep -c ' warning: ' || true)
  single=$((single + n))
done
echo "single-to-indexable + single-to-count: $single"
[ "$single" = 0 ] || fail "single pointer conversions"

rm -rf "$out"; mkdir -p "$out/lib" "$out/prog"
FLAGS="-O3 -g -DXXH_NAMESPACE=ZSTD_ -DDEBUGLEVEL=1 -DZSTD_MULTITHREAD -DZSTD_LEGACY_SUPPORT=0 -Ilib -Ilib/common -Ilib/compress -Ilib/dictBuilder -Ilib/deprecated -Iprograms"
pids=()
for f in lib/common/*.c lib/decompress/*.c; do
  case $f in */pool.c|*/threading.c) continue ;; esac
  "$SAFEC" -fsafe-c $FLAGS -c "$f" -o "$out/lib/$(basename "$f" .c).o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p" || fail "Safe C compile"; done
pids=()
for f in lib/common/pool.c lib/common/threading.c lib/compress/*.c lib/dictBuilder/*.c; do
  cc $FLAGS -c "$f" -o "$out/lib/$(basename "$f" .c).o" & pids+=($!)
done
for f in programs/*.c; do
  cc $FLAGS -c "$f" -o "$out/prog/$(basename "$f" .c).o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p" || fail "compile"; done
cc -O3 -pthread "$out"/lib/*.o "$out"/prog/*.o -o "$out/zstd"
cc $FLAGS -pthread -Wno-deprecated-declarations "$out"/lib/*.o programs/util.c programs/timefn.c programs/datagen.c \
   tests/fuzzer.c -o "$out/fuzzer"
cc $FLAGS -pthread -Wno-deprecated-declarations "$out"/lib/*.o programs/util.c programs/timefn.c programs/datagen.c \
   tests/seqgen.c tests/external_matchfinder.c tests/zstreamtest.c -o "$out/zstreamtest"

"$out/fuzzer" -T"$T"s -s1 > "$out/fuzzer.log" 2>&1 || { tr '\r' '\n' < "$out/fuzzer.log" | tail -5; fail "fuzzer"; }
echo "fuzzer -T${T}s -s1: $(tr '\r' '\n' < "$out/fuzzer.log" | tail -1)"
"$out/zstreamtest" -T"$T"s -s1 > "$out/zstreamtest.log" 2>&1 || { tr '\r' '\n' < "$out/zstreamtest.log" | tail -5; fail "zstreamtest"; }
echo "zstreamtest -T${T}s -s1: $(tr '\r' '\n' < "$out/zstreamtest.log" | tail -1)"

n=0
for f in tests/golden-decompression/*.zst; do
  "$out/zstd" -t -q "$f" || fail "golden decode: $f"; n=$((n + 1))
done
echo "golden-decompression: $n decoded"
n=0
for f in tests/golden-decompression-errors/*.zst; do
  rc=0; "$out/zstd" -t -q "$f" 2>/dev/null || rc=$?
  [ "$rc" = 1 ] || fail "golden error file $f: exit $rc, expected 1"; n=$((n + 1))
done
echo "golden-decompression-errors: $n refused"

n=0
tar cf "$out/lib.tar" lib programs
for f in "$out/lib.tar" "$out/zstd" tests/golden-compression/* tests/golden-dictionaries/*; do
  for l in 1 3 9 19; do
    "$out/zstd" -q -c -$l "$f" | "$out/zstd" -q -d -c | cmp -s - "$f" || fail "round trip: $f level $l"
    n=$((n + 1))
  done
  "$out/zstd" -q -c --long=27 -3 "$f" | "$out/zstd" -q -d -c --long=27 | cmp -s - "$f" || fail "round trip: $f --long"
  n=$((n + 1))
done
echo "round trip: $n ok"
rm -rf "$out"

# the run-time-check-free kernels, proved by ESBMC (and each proof shown to catch a planted bug)
tests/safec-esbmc.sh || fail "ESBMC proofs"
echo "safec-gate: PASS"
