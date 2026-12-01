#!/bin/bash
# Build a single-threaded `zstd` CLI with the decoder (lib/common, lib/decompress)
# compiled one of three ways; everything else (compressor, dictBuilder, programs)
# is compiled by the system compiler with upstream's flags.
#   ./safe-c-build.sh safec   decoder under -fsafe-c (ownership off), the fork's clang
#   ./safe-c-build.sh fork    decoder by the fork's clang without -fsafe-c
#   ./safe-c-build.sh stock   decoder by the system compiler
# Output: safe-c-bench/bin/zstd-<mode>, or zstd-$NAME. EXTRA="..." adds flags to every
# compile and the link (EXTRA="-fsanitize=address -g" NAME=asan for the ASan oracle).
set -euo pipefail
cd "$(dirname "$0")"
mode=${1:-safec}
SAFEC=${SAFEC_CC:-$HOME/git/llvm-safe-c/build.noindex/bin/clang}
export SDKROOT=${SDKROOT:-$(xcrun --show-sdk-path)}
name=${NAME:-$mode}
out=safe-c-bench/build-$name
mkdir -p "$out" safe-c-bench/bin
FLAGS="-O3 -DXXH_NAMESPACE=ZSTD_ -DDEBUGLEVEL=0 -DZSTD_LEGACY_SUPPORT=0 -Ilib -Ilib/common ${EXTRA:-}"
case $mode in
  safec) DCC="$SAFEC -fsafe-c -mllvm -safe-c-ownership=false" ;;
  fork)  DCC="$SAFEC" ;;
  stock) DCC=cc ;;
  *) echo "mode: safec|fork|stock" >&2; exit 2 ;;
esac
pids=()
for f in lib/common/*.c lib/decompress/*.c; do
  $DCC $FLAGS ${DEXTRA:-} -c "$f" -o "$out/$(basename "$f" .c).o" & pids+=($!)
done
for f in lib/compress/*.c lib/dictBuilder/*.c programs/*.c; do
  cc $FLAGS -Iprograms -c "$f" -o "$out/$(basename "$f" .c).o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
cc -O3 ${EXTRA:-} "$out"/*.o -o "safe-c-bench/bin/zstd-$name"
echo "built safe-c-bench/bin/zstd-$name"
