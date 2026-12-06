#!/bin/bash
# ESBMC proofs of the Safe C kernels (functions marked ZSTD_SAFEC_KERNEL, compiled
# without run-time checks). Each harness in tests/esbmc includes the shipped source,
# assumes only the kernel's documented preconditions over nondet inputs, and must
# verify with bounds, pointer, overflow and leak checks, and unwinding assertions on
# (an unwind bound too small for the loops fails the proof).
# Then a self-test: each harness is run again on a copy of lib/ with one bound in the
# kernel planted one byte off; ESBMC must find it, or the harness proves nothing.
# Usage: tests/safec-esbmc.sh      ESBMC=path  ESBMC_TIMEOUT=seconds (default 600)
set -euo pipefail
cd "$(dirname "$0")/.."
ESBMC=${ESBMC:-$HOME/.local/bin/esbmc}
TMO=${ESBMC_TIMEOUT:-600}
# x86-64 Linux: ESBMC's frontend has no arm_neon.h types; the kernels' code is the same
FLAGS="--i386-linux --64 -DXXH_NAMESPACE=ZSTD_ -DDEBUGLEVEL=0 -DZSTD_LEGACY_SUPPORT=0
       --overflow-check --memory-leak-check"
fail() { echo "safec-esbmc: FAIL: $*" >&2; exit 1; }

# harness | --unwind | file of the planted bug | text | planted text
proofs=(
  "exec_sequence_fast|18|lib/decompress/zstd_decompress_block.c|sequence.litLength > room - WILDCOPY_OVERLENGTH\n|sequence.litLength > room - WILDCOPY_OVERLENGTH + 1\n"
)

run() {   # dir harness unwind -> prints the verdict line
  local log=$1/esbmc-$2.log
  ( cd "$1/tests/esbmc" && timeout "$TMO" "$ESBMC" "$2.c" -I ../../lib -I ../../lib/common $FLAGS --unwind "$3" ) > "$log" 2>&1 || true
  grep -E '^VERIFICATION (SUCCESSFUL|FAILED)' "$log" | tail -1 || echo "no verdict (timeout or error), see $log"
}

work=$(mktemp -d "${TMPDIR:-/tmp}/safec-esbmc.XXXXXX")
trap 'rm -rf "$work"' EXIT
for p in "${proofs[@]}"; do
  IFS='|' read -r h unwind file text planted <<< "$p"
  t0=$SECONDS
  v=$(run . "$h" "$unwind"); mv "esbmc-$h.log" "$work/" 2>/dev/null || true
  echo "$h: $v (--unwind $unwind, $((SECONDS - t0)) s)"
  [ "$v" = "VERIFICATION SUCCESSFUL" ] || fail "$h"
  mkdir -p "$work/$h/tests/esbmc"
  cp -R lib "$work/$h/"
  cp "tests/esbmc/$h.c" "$work/$h/tests/esbmc/"
  T="$text" P="$planted" perl -0pi -e 'my ($t, $p) = ($ENV{T}, $ENV{P}); s/\\n/\n/g for $t, $p; s/\Q$t\E/$p/ or die "planted text not found\n"' "$work/$h/$file" \
    || fail "$h: could not plant the bug"
  t0=$SECONDS
  v=$(run "$work/$h" "$h" "$unwind")
  echo "$h, planted bug: $v ($((SECONDS - t0)) s)"
  [ "$v" = "VERIFICATION FAILED" ] || fail "$h: the planted bug was not found"
done
echo "safec-esbmc: PASS"
