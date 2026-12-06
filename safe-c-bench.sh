#!/bin/bash
# Decompression speed gate: decode-only benchmark (zstd -b -d) of a fixed corpus,
# precompressed by the stock binary at levels 1..19 and --ultra -22.
# Usage: ./safe-c-bench.sh ROUNDS BIN... ; prints best MB/s per level per binary.
# Corpus (safe-c-bench/corpus, not committed): datagen -g20MB -P50 -s1, a tar of
# /usr/share/dict, /bin/zsh, llvm-safe-c README.md, git archive 916e8e70b lib.
# SHA-256 sums are in safe-c-bench/corpus/SHA256SUMS.
set -eu
bins=(); for b in "${@:2}"; do bins+=("$(cd "$(dirname "$b")" && pwd)/$(basename "$b")"); done; set -- "$1" "${bins[@]}"
cd "$(dirname "$0")/safe-c-bench"
rounds=$1; shift
levels="$(seq 1 19) 22"
tmp=$(mktemp -d)
for r in $(seq 1 "$rounds"); do
  for l in $levels; do
    for b in "$@"; do
      s=$("$b" -b -d -i1 zst/*.$l.zst 2>&1 | tr '\r' '\n' | grep 'MB/s' | tail -1 |
          sed 's/.*, *\([0-9.]*\) MB\/s *$/\1/')
      echo "$s" >> "$tmp/$(basename "$b").$l"
    done
  done
done
printf '%-6s' level; for b in "$@"; do printf ' %14s' "$(basename "$b" | cut -c1-14)"; done; echo
for l in $levels; do
  printf '%-6s' "$l"
  for b in "$@"; do printf ' %14s' "$(sort -g "$tmp/$(basename "$b").$l" | tail -1)"; done; echo
done
rm -rf "$tmp"
