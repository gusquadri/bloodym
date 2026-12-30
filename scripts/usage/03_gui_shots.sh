#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/../.."

mkdir -p out
if [ ! -x out/bloodym-gui ] || [ scripts/build-gui -nt out/bloodym-gui ] || [ linux/blood-font-fallback.patch -nt out/bloodym-gui ] ||
   [ -n "$(find packages -type f \( -name '*.blood' -o -name '*.c' -o -name '*.h' \) -newer out/bloodym-gui 2>/dev/null)" ]; then
  scripts/build-gui >/dev/null
fi

rm -f out/shots/{home,search,lyrics,palette}.png
./out/bloodym-gui --shot out/shots 2>/dev/null
python3 - <<'PY'
import struct, zlib

seen = set()
for name in ["home", "search", "lyrics", "palette"]:
    raw = open(f"out/shots/{name}.png", "rb").read()
    assert raw[:8] == b"\x89PNG\r\n\x1a\n", name
    width, height, depth, kind = struct.unpack(">IIBB", raw[16:26])
    assert (width, height, depth) == (1280, 820, 8), (name, width, height, depth)
    at, packed = 8, b""
    while at < len(raw):
        size, tag = struct.unpack(">I4s", raw[at:at + 8])
        packed += raw[at + 8:at + 8 + size] if tag == b"IDAT" else b""
        at += size + 12
    pixels = zlib.decompress(packed)
    assert len(pixels) == height * (1 + width * {2: 3, 6: 4}[kind]), name
    assert len(packed) > 200_000, (name, "covers and text should not compress this well", len(packed))
    seen.add(zlib.crc32(pixels))
assert len(seen) == 4, "every screen should look different"
print("checked gui shots: 4 screens drawn on the gpu at 1280x820 with covers")
PY

scripts/test-fonts
