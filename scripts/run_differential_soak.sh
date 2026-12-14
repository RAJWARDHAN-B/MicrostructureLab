#!/usr/bin/env bash
# Phase 2 exit gate: run the differential test for many seeds against one build directory.
# Defaults give 100 seeds x 1,000,000 operations = 10^8 operations per index policy.
#
# Usage: scripts/run_differential_soak.sh <build-dir> [seeds] [operations] [jobs]
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "usage: $0 <build-dir> [seeds=100] [operations=1000000] [jobs=all cores]" >&2
    exit 2
fi

build_dir=$1
seeds=${2:-100}
operations=${3:-1000000}
jobs=${4:-$(getconf _NPROCESSORS_ONLN)}
binary="$build_dir/order_book_differential_test"

if [[ ! -x "$binary" ]]; then
    echo "missing $binary; build the preset first" >&2
    exit 2
fi

export ASAN_OPTIONS="${ASAN_OPTIONS:-halt_on_error=1:detect_leaks=1}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:print_stacktrace=1}"

echo "differential soak: binary=$binary seeds=1..$seeds operations=$operations jobs=$jobs"
start=$(date +%s)
# xargs exits non-zero if any seed fails; the failing seed's mismatch is printed to stderr.
seq 1 "$seeds" | xargs -P "$jobs" -I{} \
    "$binary" --seed {} --operations "$operations" --dump-interval 10000
end=$(date +%s)
echo "differential soak passed: $seeds seeds x $operations operations in $((end - start))s"
