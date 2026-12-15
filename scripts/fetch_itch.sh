#!/usr/bin/env bash
# Download a NASDAQ TotalView-ITCH 5.0 sample day, verify its published MD5,
# and decompress it for mlab-replay (which memory-maps raw files).
#
# Usage: scripts/fetch_itch.sh [file=12302019.NASDAQ_ITCH50.gz] [data-dir=data]
#
# The default is the smallest full day listed on emi.nasdaq.com
# (~3.5 GB compressed, roughly 3x larger once decompressed).
# Downloads resume after interruption; finished steps are skipped on rerun.
set -euo pipefail

file=${1:-12302019.NASDAQ_ITCH50.gz}
data_dir=${2:-data}
base_url="https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH"

if [[ $file != *.gz ]]; then
    echo "expected a .gz file name from $base_url/" >&2
    exit 2
fi

mkdir -p "$data_dir"
archive="$data_dir/$file"
raw="${archive%.gz}"

md5_of() {
    if command -v md5sum >/dev/null; then
        md5sum "$1" | cut -d' ' -f1
    else
        md5 -q "$1"
    fi
}

if [[ ! -f $archive ]]; then
    echo "downloading $base_url/$file"
    curl -fL --retry 5 --retry-delay 10 -C - -o "$archive.part" "$base_url/$file"
    mv "$archive.part" "$archive"
fi

if curl -fsSL -o "$archive.md5sum" "$base_url/$file.md5sum"; then
    expected=$(tr -d '\r' <"$archive.md5sum" | awk '{print tolower($1); exit}')
    actual=$(md5_of "$archive")
    if [[ $expected != "$actual" ]]; then
        echo "MD5 mismatch for $archive: expected $expected, got $actual" >&2
        echo "delete $archive and rerun" >&2
        exit 1
    fi
    echo "MD5 verified: $actual"
else
    echo "warning: no published MD5 for $file; integrity not verified" >&2
fi

if [[ ! -f $raw ]]; then
    echo "decompressing to $raw"
    gzip -dc "$archive" >"$raw.part"
    mv "$raw.part" "$raw"
fi
echo "ready: $raw"
