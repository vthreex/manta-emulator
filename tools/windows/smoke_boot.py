"""Boot check for an installed (or staged) Windows app: runs the bundled LCD4214 engine headless with the control centre's own
command line (frontend/emulator_session.build_command, default settings) and fails unless the firmware runs until the
instruction budget is used up.

    python tools/windows/smoke_boot.py INSTALL_DIR [--instructions 1600000000]

The preset image cold-boots (no save state is bundled), so this covers the native cold boot path, including the external
interrupt lines of the CPU engine. Exit 0 = the run ended on its budget; anything else (engine stop, crash) fails.
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

here = Path(__file__).resolve()
sys.path.insert(0, str(here.parents[2] / 'frontend'))
os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
import emulator_session as es  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument('install', type=Path)
ap.add_argument('--instructions', type=int, default=1_600_000_000)
ap.add_argument('--emulator', default='', help='engine to run (default: the best one in INSTALL/bin)')
a = ap.parse_args()
inst = a.install.resolve()

emu = a.emulator
if not emu:
    for name in ('manta_native_full.exe', 'manta.exe'):
        if (inst / 'bin' / name).is_file():
            emu = str(inst / 'bin' / name)
            break
fw = inst / 'firmware' / 'manta-lcd4214-preset.bin'
if not emu or not fw.is_file():
    sys.exit('smoke boot: no engine in %s/bin or no %s' % (inst, fw))

st = es.Settings()
st.emulator, st.firmware, st.start_mode, st.snapshot = emu, str(fw), 'cold', ''
_, args = es.build_command(st, 'smoke')
i = args.index('--frontend-shm')
del args[i:i + 2]
i = args.index('--max-instructions')
args[i + 1] = str(a.instructions)
summary = Path(tempfile.gettempdir()) / 'manta-smoke-boot.json'
args += ['--headless', '--summary', str(summary)]
if '--no-audio-out' in es.binary_capabilities(emu):
    args.append('--no-audio-out')
print('smoke boot:', emu, '(%d arguments, cwd %s)' % (len(args), inst), flush=True)
r = subprocess.run([emu] + args, cwd=str(inst), capture_output=True, text=True, errors='replace', timeout=1200)
tail = (r.stdout + r.stderr)[-2500:]
try:
    d = json.loads(summary.read_text())
except Exception as e:
    print(tail)
    sys.exit('smoke boot: no run summary (exit %d): %s' % (r.returncode, e))
reason = d.get('reason', '')
print('smoke boot: exit %d, reason: %s, stop_pc %s' % (r.returncode, reason, d.get('stop_pc')))
if reason != 'instruction budget exhausted':
    print(tail)
    sys.exit('smoke boot FAILED: the engine stopped before its budget')
print('smoke boot passed')
