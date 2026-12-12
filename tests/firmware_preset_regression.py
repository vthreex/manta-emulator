"""firmware/manta-lcd4214-preset.bin is the stock LCD4214 image with only the firmware's own settings/channel database changed.

Checks (no emulator needed): the preset is rebuilt byte-for-byte from the overlay the stock firmware wrote (configs/presets/lcd4214-preset.nvram,
tools/make_firmware_preset.py); every byte below 0x7C0000 and the 16-byte trailer equal the stock image; the code-region hash that
src/storage/flash.cpp and frontend/emulator_session.py accept matches. How the overlay was made: docs/firmware-preset.md.
"""
import hashlib, subprocess, sys, tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
stock = (root / 'firmware/manta-lcd4214-original.bin').read_bytes()
preset = (root / 'firmware/manta-lcd4214-preset.bin').read_bytes()
assert hashlib.sha256(stock).hexdigest() == 'd60645b549a456d4193e7b8bf16fc892118cba9489dcabf74848336f6f1030e9'
assert len(preset) == len(stock) == 0x800010
assert preset[:0x7C0000] == stock[:0x7C0000] and preset[0x800000:] == stock[0x800000:], 'preset must only differ in the settings area'
assert preset != stock
assert hashlib.sha256(preset[:0x7C0000] + preset[0x800000:]).hexdigest() == '9bd7463a8d062014ab07591b1e4f8278ad82c68430601106afdba6147c86e838'
with tempfile.TemporaryDirectory() as d:
    out = Path(d) / 'p.bin'
    subprocess.run([sys.executable, str(root / 'tools/make_firmware_preset.py'), str(root / 'configs/presets/lcd4214-preset.nvram'), str(out)], check=True, capture_output=True)
    assert out.read_bytes() == preset, 'preset is not reproducible from the recorded overlay'
print('PASS: preset = stock code + the firmware-written settings database (reproducible from the overlay)')
