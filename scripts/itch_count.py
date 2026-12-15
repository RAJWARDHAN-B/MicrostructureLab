#!/usr/bin/env python3
"""Count ITCH 5.0 messages by type, independently of the C++ parser.

Reads raw or gzip-compressed files that contain 2-byte big-endian length-prefixed
messages. The output matches `mlab-replay <file> --type-counts`, so the two can
be compared with `diff`.

Usage: scripts/itch_count.py <file[.gz]>
"""

import gzip
import struct
import sys

CHUNK = 64 * 1024 * 1024


def count(stream):
    counts = [0] * 256
    total = 0
    offset_base = 0
    tail = b""
    while True:
        chunk = stream.read(CHUNK)
        if not chunk:
            break
        data = tail + chunk
        view = memoryview(data)
        size = len(data)
        pos = 0
        while pos + 2 <= size:
            (length,) = struct.unpack_from(">H", data, pos)
            if length == 0:
                sys.exit(f"zero-length message at byte {offset_base + pos}")
            end = pos + 2 + length
            if end > size:
                break
            counts[view[pos + 2]] += 1
            total += 1
            pos = end
        tail = bytes(view[pos:])
        offset_base += pos
    if tail:
        sys.exit(f"truncated message at byte {offset_base}")
    return counts, total


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__.strip().splitlines()[-1])
    path = sys.argv[1]
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rb") as stream:
        counts, total = count(stream)
    out = sys.stdout
    for message_type, n in enumerate(counts):
        if n:
            out.write(f"{chr(message_type)} {n}\n")
    out.write(f"total {total}\n")


if __name__ == "__main__":
    main()
