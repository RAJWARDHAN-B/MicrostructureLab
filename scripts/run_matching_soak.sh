#!/usr/bin/env bash
# Phase 3 gate: compare the fast matcher with the ReferenceBook matcher.
# Defaults give 10 seeds x 1,000,000 requests = 10^7 requests per index policy.
#
# Usage: scripts/run_matching_soak.sh <build-dir> [seeds] [operations] [jobs]
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "usage: $0 <build-dir> [seeds=10] [operations=1000000] [jobs=all cores]" >&2
    exit 2
fi

build_dir=$1
seeds=${2:-10}
operations=${3:-1000000}
jobs=${4:-$(getconf _NPROCESSORS_ONLN)}
binary="$build_dir/matching_engine_differential_test"

if [[ ! -x "$binary" ]]; then
    echo "missing $binary; build the preset first" >&2
    exit 2
fi

export ASAN_OPTIONS="${ASAN_OPTIONS:-halt_on_error=1:detect_leaks=1}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:print_stacktrace=1}"

echo "matching soak: binary=$binary seeds=1..$seeds operations=$operations jobs=$jobs"
start=$(date +%s)
seq 1 "$seeds" | xargs -P "$jobs" -I{} \
    "$binary" --seed {} --operations "$operations" --dump-interval 10000
end=$(date +%s)
echo "matching soak passed: $seeds seeds x $operations requests per index policy in $((end - start))s"
