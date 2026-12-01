#!/bin/bash
# Quick behavior gate with the system compiler (Apple clang): upstream's
# decoder-heavy testers, each time-boxed. Full `make -C tests check` runs at
# milestones, in the background.
set -euo pipefail
cd "$(dirname "$0")/tests"
export SDKROOT=${SDKROOT:-$(xcrun --show-sdk-path)}
make -j10 decodecorpus fuzzer zstreamtest ZSTD_LEGACY_SUPPORT=0 >/dev/null
./decodecorpus -t -T${T:-15}s -s1 | tr "\r" "\n" | tail -1
./fuzzer -T${T:-15}s -s1 | tr "\r" "\n" | tail -1
./zstreamtest -T${T:-10}s -s1 | tr "\r" "\n" | tail -1
echo "safe-c-test: PASS"
