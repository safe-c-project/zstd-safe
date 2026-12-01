#!/bin/bash
# Safe C error count for the in-scope files (phase 1: lib/common + lib/decompress).
# Usage: ./safe-c-count.sh [-v]   (-v prints each error line, ownership off)
# Two columns: "front" is -mllvm -safe-c-ownership=false (bounds, null, types, casts);
# "all" is the plain -fsafe-c count, which adds the ownership rules. Ownership errors
# appear only in a file whose other errors are gone. "warn" counts warnings with -w off
# (front-end rules): -Wbounds-safety-single-to-count there is a trap at run time.
# Headers count once per .c file.
set -u
cd "$(dirname "$0")"
CC=${SAFEC_CC:-$HOME/git/llvm-safe-c/build.noindex/bin/clang}
export SDKROOT=${SDKROOT:-$(xcrun --show-sdk-path)}
FILES="lib/common/debug.c lib/common/entropy_common.c lib/common/error_private.c
lib/common/fse_decompress.c lib/common/pool.c lib/common/threading.c
lib/common/xxhash.c lib/common/zstd_common.c lib/decompress/huf_decompress.c
lib/decompress/zstd_ddict.c lib/decompress/zstd_decompress.c
lib/decompress/zstd_decompress_block.c"
FLAGS="-fsafe-c -fsyntax-only -ferror-limit=0 -w -Ilib -Ilib/common -DZSTD_LEGACY_SUPPORT=0"
tf=0; ta=0; tw=0
printf '%6s %6s %6s\n' front all warn
for f in $FILES; do
  out=$("$CC" $FLAGS -mllvm -safe-c-ownership=false "$f" 2>&1)
  nf=$(printf '%s\n' "$out" | grep -c ' error: ')
  [ "${1:-}" = -v ] && printf '%s\n' "$out" | grep ' error: '
  na=$("$CC" $FLAGS "$f" 2>&1 | grep -c ' error: ')
  nw=$("$CC" ${FLAGS/ -w / } -mllvm -safe-c-ownership=false "$f" 2>&1 | grep -c ' warning: ')
  printf '%6d %6d %6d %s\n' "$nf" "$na" "$nw" "$f"
  tf=$((tf + nf)); ta=$((ta + na)); tw=$((tw + nw))
done
printf '%6d %6d %6d total\n' "$tf" "$ta" "$tw"
