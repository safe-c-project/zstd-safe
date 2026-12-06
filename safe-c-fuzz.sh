#!/bin/bash
# Mutation fuzz of compressed frames: each mutant (1 to 4 random bytes replaced, and
# a third of them also cut short) is decoded by each binary given. Outcome per binary:
#   ok     decoded (exit 0)          err    zstd reported an error (exit 1)
#   trap   Safe C stopped it (SIGTRAP, exit 133)
#   asan   AddressSanitizer report   crash  any other signal (unchecked)
# Usage: ./safe-c-fuzz.sh N SEED BIN...   (frames: safe-c-bench/fuzz/*.zst)
set -u
n=$1; seed=$2; shift 2
bins=()
for b in "$@"; do
  [ -x "$b" ] || { echo "no binary: $b" >&2; exit 2; }
  bins+=("$(cd "$(dirname "$b")" && pwd)/$(basename "$b")")
done
set -- "${bins[@]}"
cd "$(dirname "$0")/safe-c-bench"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
frames=(fuzz/*.zst)
for ((i = 0; i < n; i++)); do
  f=${frames[$(( (seed * 7919 + i) % ${#frames[@]} ))]}
  perl -e '
    my ($in, $out, $s) = @ARGV; srand($s);
    open(my $h, "<:raw", $in) or die; local $/; my $d = <$h>; close $h;
    my $len = length($d);
    for (1 .. 1 + int(rand(4))) { substr($d, int(rand($len)), 1) = chr(int(rand(256))); }
    if (rand() < 0.33) { $d = substr($d, 0, int(rand($len))); }
    open(my $o, ">:raw", $out) or die; print $o $d; close $o;' "$f" "$work/m" "$((seed * 1000003 + i))"
  for b in "$@"; do
    "$b" -dqc "$work/m" > /dev/null 2> "$work/err"; rc=$?
    if grep -q AddressSanitizer "$work/err"; then o=asan
    elif [ $rc -eq 0 ]; then o=ok
    elif [ $rc -eq 1 ]; then o=err
    elif [ $rc -eq 133 ]; then o=trap
    else o=crash; cp "$work/m" "crash-$(basename "$b")-$seed-$i.zst"; fi
    echo "$(basename "$b") $o" >> "$work/results"
  done
done
sort "$work/results" | uniq -c
