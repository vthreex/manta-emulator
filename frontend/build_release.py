"""Builds the stand-alone MantaControl app (PyInstaller, one folder): python frontend/build_release.py [--dist DIR] [--work DIR]
Result: <dist>/MantaControl/MantaControl.exe (+ _internal/). Default dist: <repo>/dist.
The release workflow stages this folder next to bin/ (emulator exes) and wraps it in the one-file installer
(tools/windows/build_installer.ps1 -> MantaEmulator-Setup-v<VERSION>.exe). VERSION is bundled for the auto-updater (frontend/updater.py).
Run from a checkout, the frozen app finds emulators/firmware relative to the repository (see emulator_session.find_repo_root);
installed, it uses the install folder (bin/, work/)."""
import argparse
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
ap = argparse.ArgumentParser()
ap.add_argument('--dist', default=str(root / 'dist'))
ap.add_argument('--work', default=str(root / 'build' / 'pyi-build'))
a = ap.parse_args()
sep = ';' if sys.platform == 'win32' else ':'
cmd = [sys.executable, '-m', 'PyInstaller', '--noconfirm', '--clean', '--windowed', '--name', 'MantaControl', '--distpath', a.dist,
       '--workpath', a.work, '--specpath', a.work,
       '--add-data', str(root / 'configs') + sep + 'configs',
       '--add-data', str(root / 'VERSION') + sep + '.',
       '--add-data', str(root / 'tools' / 'make_dtv_ts.py') + sep + 'tools',
       '--paths', str(root / 'frontend'), '--paths', str(root / 'tools'),
       '--hidden-import', 'updater', '--hidden-import', 'make_dtv_ts',
       '--exclude-module', 'PySide6.QtQml', '--exclude-module', 'PySide6.QtQuick', '--exclude-module', 'PySide6.QtNetwork', '--exclude-module', 'PySide6.QtPdf',
       str(root / 'frontend' / 'manta_control.py')]
subprocess.run(cmd, check=True)
print('built', Path(a.dist) / 'MantaControl' / ('MantaControl.exe' if sys.platform == 'win32' else 'MantaControl'))
