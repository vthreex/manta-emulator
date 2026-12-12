"""Auto-update for the installed Windows app (MantaEmulator-Setup-v<X>.exe from GitHub Releases).

Only active in the installed (PyInstaller-frozen) build on Windows: on start-up it asks the GitHub API for the latest release, and if
its tag is newer than the bundled VERSION it offers to install it. Installing downloads the release's setup exe, checks its SHA-256
against the digest GitHub publishes for the asset (when present), runs it silently (per-user install, no admin prompt) and quits;
the installer starts the app again when it is done. Help > Check for updates runs the same check by hand.
Set MANTA_NO_UPDATE_CHECK=1 to skip the start-up check.
"""
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import urllib.request
from pathlib import Path

REPO_SLUG = 'vthreex/manta-emulator'
API_LATEST = 'https://api.github.com/repos/%s/releases/latest' % REPO_SLUG
ASSET_RE = re.compile(r'^MantaEmulator-Setup-v(\d+\.\d+\.\d+)\.exe$', re.I)
FROZEN = getattr(sys, 'frozen', False)


def current_version():
    """The version this build was made from: VERSION bundled by PyInstaller, else the repository's VERSION file."""
    for base in (Path(getattr(sys, '_MEIPASS', '')) if FROZEN else None, Path(__file__).resolve().parents[1]):
        if base and (base / 'VERSION').is_file():
            return (base / 'VERSION').read_text(encoding='utf-8').strip()
    return '0.0.0'


def parse_version(text):
    m = re.search(r'(\d+)\.(\d+)\.(\d+)', text or '')
    return tuple(int(x) for x in m.groups()) if m else (0, 0, 0)


def _get(url, timeout=15):
    req = urllib.request.Request(url, headers={'Accept': 'application/vnd.github+json', 'User-Agent': 'manta-emulator-updater'})
    return urllib.request.urlopen(req, timeout=timeout)


def find_update(release, have):
    """Given a GitHub release JSON, return (version, asset) when it carries a setup exe newer than `have`, else None."""
    if not release or release.get('draft') or release.get('prerelease'):
        return None
    for asset in release.get('assets', []):
        m = ASSET_RE.match(asset.get('name', ''))
        if m and parse_version(m.group(1)) > parse_version(have):
            return m.group(1), asset
    return None


def check_latest(have=None):
    """Returns (version, asset, release_notes) or None. Raises on network errors."""
    with _get(API_LATEST) as r:
        rel = json.load(r)
    hit = find_update(rel, have or current_version())
    return (hit[0], hit[1], rel.get('body') or '') if hit else None


def download(asset, progress=None):
    """Download the setup exe into the temp folder and verify it; returns its path."""
    dest = Path(tempfile.gettempdir()) / asset['name']
    h = hashlib.sha256()
    total = asset.get('size') or 0
    done = 0
    with _get(asset['browser_download_url'], timeout=60) as r, open(dest, 'wb') as f:
        while True:
            chunk = r.read(1 << 16)
            if not chunk:
                break
            f.write(chunk)
            h.update(chunk)
            done += len(chunk)
            if progress:
                progress(done, total)
    if total and done != total:
        raise IOError('download incomplete (%d of %d bytes)' % (done, total))
    digest = asset.get('digest') or ''
    if digest.startswith('sha256:') and digest[7:].lower() != h.hexdigest():
        dest.unlink(missing_ok=True)
        raise IOError('checksum mismatch for %s' % asset['name'])
    return dest


def run_installer(path):
    """Start the installer silently; it closes this app, updates in place and relaunches it (/RELAUNCH, see the .iss)."""
    flags = 0x00000008 | 0x00000200   # DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP
    subprocess.Popen([str(path), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/CLOSEAPPLICATIONS', '/RELAUNCH'],
                     creationflags=flags if os.name == 'nt' else 0, close_fds=True)


# ---------------------------------------------------------------- Qt glue

def install(window, help_menu=None, auto=True):
    """Add 'Check for updates' to the window's Help menu and start a quiet background check (installed build only)."""
    from PySide6.QtCore import QObject, Signal
    from PySide6.QtGui import QAction

    class _Bridge(QObject):
        result = Signal(object, bool)   # (version, asset, notes) | Exception | None, manual

    bridge = _Bridge(window)
    window._updater_bridge = bridge

    def worker(manual):
        try:
            res = check_latest()
        except Exception as e:   # offline, rate-limited ...: only a manual check says so
            res = e
        bridge.result.emit(res, manual)

    def start(manual=False):
        threading.Thread(target=worker, args=(manual,), daemon=True).start()

    bridge.result.connect(lambda res, manual: _show_result(window, res, manual))
    window._updater_start = start

    if help_menu is not None:
        act = QAction('Check for &updates…', window)
        act.triggered.connect(lambda: start(True))
        help_menu.addAction(act)
    if auto and FROZEN and os.name == 'nt' and not os.environ.get('MANTA_NO_UPDATE_CHECK'):
        start(False)


def check_for_updates(parent_widget):
    """Manual check, for a "Check for updates" button: same flow as Help > Check for updates."""
    if getattr(parent_widget, '_updater_bridge', None) is None:
        install(parent_widget, None, auto=False)
    parent_widget._updater_start(True)


def _show_result(window, res, manual):
    from PySide6.QtWidgets import QApplication, QMessageBox, QProgressDialog
    from PySide6.QtCore import Qt
    if isinstance(res, Exception):
        if manual:
            QMessageBox.warning(window, 'Updates', 'Could not check for updates:\n%s' % res)
        return
    if res is None:
        if manual:
            QMessageBox.information(window, 'Updates', 'You are on the latest version (%s).' % current_version())
        return
    version, asset, notes = res
    if not FROZEN or os.name != 'nt':
        QMessageBox.information(window, 'Updates', 'Version %s is out. This copy runs from source: pull the repository, or install '
                                'MantaEmulator-Setup-v%s.exe from GitHub Releases.' % (version, version))
        return
    box = QMessageBox(window)
    box.setWindowTitle('Update available')
    box.setText('Manta emulator %s is available (you have %s).' % (version, current_version()))
    box.setInformativeText('Install it now? The app closes, updates and opens again.')
    if notes:
        box.setDetailedText(notes)
    box.setStandardButtons(QMessageBox.Yes | QMessageBox.No)
    box.button(QMessageBox.Yes).setText('Install now')
    box.button(QMessageBox.No).setText('Later')
    if box.exec() != QMessageBox.Yes:
        return
    dlg = QProgressDialog('Downloading %s…' % asset['name'], None, 0, 100, window)
    dlg.setWindowModality(Qt.WindowModal)
    dlg.setMinimumDuration(0)

    def progress(done, total):
        if total:
            dlg.setValue(int(done * 100 / total))
        QApplication.processEvents()
    try:
        path = download(asset, progress)
    except Exception as e:
        dlg.close()
        QMessageBox.warning(window, 'Updates', 'Download failed:\n%s' % e)
        return
    dlg.close()
    run_installer(path)
    QApplication.quit()
