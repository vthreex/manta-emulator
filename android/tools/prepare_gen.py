#!/usr/bin/env python3
"""Generate native/gen (the statically recompiled firmware) from firmware/manta-lcd4214-original.bin, as for the desktop and web builds.

    python3 android/tools/prepare_gen.py [FIRMWARE]

runtime image = stub flash[0x20080:0x23880] + the inflated main image (tools/avd_register_ownership.runtime_image), recompiled with
native/tools/mips_recomp.py (base 0x803B0180), then the cold-boot regions with native/tools/gen_boot.py. native/gen is git-ignored.
"""
import os, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
repo = os.path.abspath(os.path.join(here, '..', '..'))
fw = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(repo, 'firmware', 'manta-lcd4214-original.bin')
gen = os.path.join(repo, 'native', 'gen')
sys.path.insert(0, os.path.join(repo, 'tools'))
from avd_register_ownership import runtime_image  # noqa: E402
with tempfile.TemporaryDirectory() as tmp:
    img = os.path.join(tmp, 'runtime_image.bin')
    open(img, 'wb').write(runtime_image(fw))
    subprocess.run([sys.executable, os.path.join(repo, 'native', 'tools', 'mips_recomp.py'), img, gen], check=True)
subprocess.run([sys.executable, os.path.join(repo, 'native', 'tools', 'gen_boot.py'), fw, gen], check=True)
print('native/gen ready')
