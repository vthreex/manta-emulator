#!/usr/bin/env python3
"""Bake a flash overlay written by the stock LCD4214 firmware (--nvram / manta_save_flash format "MANTACOW") into a full firmware image.

    python tools/make_firmware_preset.py OVERLAY OUT.bin [--firmware firmware/manta-lcd4214-original.bin]

Only sectors inside the firmware's own settings/channel database area (0x7C0000..0x7FFFFF) are accepted: everything else stays byte-identical
to the stock image, so the result is the stock code with a different saved database (src/storage/flash.cpp accepts it as stock code).
How firmware/manta-lcd4214-preset.bin was made: docs/firmware-preset.md.
"""
import argparse, hashlib, sys
from pathlib import Path

STOCK_SHA = 'd60645b549a456d4193e7b8bf16fc892118cba9489dcabf74848336f6f1030e9'
SETTINGS = (0x7C0000, 0x800000)

p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument('overlay')
p.add_argument('out')
p.add_argument('--firmware', default=str(Path(__file__).resolve().parents[1] / 'firmware' / 'manta-lcd4214-original.bin'))
a = p.parse_args()

stock = Path(a.firmware).read_bytes()
if len(stock) != 0x800010 or hashlib.sha256(stock).hexdigest() != STOCK_SHA:
    sys.exit('not the verified stock LCD4214 image: ' + a.firmware)
b = Path(a.overlay).read_bytes()
if b[:8] != b'MANTACOW' or b[8:72].decode() != hashlib.sha256(stock[:0x800000]).hexdigest():
    sys.exit('overlay does not belong to the stock image')
if hashlib.sha256(b[:-64]).hexdigest().encode() != b[-64:]:
    sys.exit('overlay integrity mismatch')
count = int.from_bytes(b[72:76], 'little')
if len(b) != 140 + count * 4100:
    sys.exit('invalid overlay records')
img = bytearray(stock)
off = 76
for _ in range(count):
    n = int.from_bytes(b[off:off + 4], 'little')
    data = b[off + 4:off + 4100]
    off += 4100
    addr = n * 4096
    if not SETTINGS[0] <= addr < SETTINGS[1]:
        sys.exit('overlay sector 0x%06X is outside the settings area; refusing to change firmware code' % addr)
    changed = sum(x != y for x, y in zip(stock[addr:addr + 4096], data))
    img[addr:addr + 4096] = data
    print('sector 0x%06X: %d bytes changed' % (addr, changed))
Path(a.out).write_bytes(img)
print('%s: %d bytes, SHA-256 %s' % (a.out, len(img), hashlib.sha256(img).hexdigest()))
