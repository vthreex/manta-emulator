"""Builds the emulator command line from the front end's settings and talks to the running process (stdin = remote keys,
named shared memory = the picture; protocol in docs/frontend-protocol.md)."""
import hashlib
import json
import mmap
import os
import struct
import sys
from dataclasses import dataclass, field, asdict
from pathlib import Path

from PySide6.QtCore import QObject, QProcess, QTimer, Signal
from PySide6.QtGui import QImage

HEADER = 1024
MAX_PIXELS = 1920 * 1080
_HDR = struct.Struct('<IIIIIIIIQ')   # magic version seqBegin seqEnd width height flags reserved checksum
MAGIC = 0x41544E4D


FROZEN = getattr(sys, 'frozen', False)


def find_repo_root():
    here = Path(sys.executable).resolve() if FROZEN else Path(__file__).resolve()
    for p in [here.parent] + list(here.parents):
        if (p / 'work' / 'firmware-original.bin').exists() or (p / 'firmware' / 'manta-lcd4214-original.bin').exists():
            return p
    if FROZEN and (here.parent / 'bin').is_dir():   # installed by MantaEmulator-Setup: <app>/MantaControl.exe + <app>/bin/*.exe
        return here.parent
    return here.parents[3] if len(here.parents) > 3 else here.parent


REPO = find_repo_root()
PKG = Path(getattr(sys, '_MEIPASS', '')) if FROZEN else Path(__file__).resolve().parents[1]
ORIGINAL_SHA256 = None        # computed lazily from work/firmware-original.bin (full 8 MB image)
ORIGINAL_CODE_SHA256 = None   # first 0x161258 bytes (boot ROM + stage2 + compressed runtime) — matches native_runner.cpp codeMismatch()
NATIVE_CODE_END = 0x161258
# SHA-256 of the verified Manta LCD4214 dump (firmware/README.md); used when no reference image is on disk
LCD4214_SHA256 = 'd60645b549a456d4193e7b8bf16fc892118cba9489dcabf74848336f6f1030e9'


def original_firmware():
    """The verified original LCD4214 dump (reference for the stock SHA-256 and the recompiled code region)."""
    for p in (REPO / 'work' / 'firmware-original.bin', REPO / 'firmware' / 'manta-lcd4214-original.bin',
              PKG / 'firmware' / 'manta-lcd4214-original.bin'):
        if p.is_file():
            return str(p)
    return ''


def default_firmware():
    """The image the Manta LCD4214 board boots by default: work/firmware-original.bin (developer checkout), else the preset image
    (stock code + firmware-written channel database, firmware/manta-lcd4214-preset.bin) next to the app or in the repository,
    else the original dump."""
    for p in (REPO / 'work' / 'firmware-original.bin', REPO / 'firmware' / 'manta-lcd4214-preset.bin',
              PKG / 'firmware' / 'manta-lcd4214-preset.bin'):
        if p.is_file():
            return str(p)
    return original_firmware() or str(REPO / 'work' / 'firmware-original.bin')


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def sha256_prefix(path, length):
    h = hashlib.sha256()
    rem = length
    with open(path, 'rb') as f:
        while rem > 0:
            chunk = f.read(min(rem, 1 << 20))
            if not chunk:
                break
            h.update(chunk)
            rem -= len(chunk)
    return h.hexdigest() if rem == 0 else ''


def original_sha():
    global ORIGINAL_SHA256
    if ORIGINAL_SHA256 is None:
        p = original_firmware()
        ORIGINAL_SHA256 = sha256_file(p) if p else LCD4214_SHA256
    return ORIGINAL_SHA256


def original_code_sha():
    global ORIGINAL_CODE_SHA256
    if ORIGINAL_CODE_SHA256 is None:
        p = original_firmware()
        ORIGINAL_CODE_SHA256 = sha256_prefix(p, NATIVE_CODE_END) if p else ''
    return ORIGINAL_CODE_SHA256


def settings_image_of_original(path):
    """True for a settings image of the stock LCD4214 firmware (e.g. firmware/manta-lcd4214-preset.bin): every byte below the firmware's own
    settings/channel database (0x7C0000) and the 16-byte trailer equal the stock image. The emulator accepts it as stock code (src/storage/flash.cpp)."""
    try:
        if Path(path).stat().st_size != 0x800010:
            return False
        h = hashlib.sha256()
        with open(path, 'rb') as f:
            h.update(f.read(0x7C0000))
            f.seek(0x800000)
            h.update(f.read())
        return h.hexdigest() == '9bd7463a8d062014ab07591b1e4f8278ad82c68430601106afdba6147c86e838'
    except OSError:
        return False


def code_matches_original(path):
    """True when the executable code region (0x0..0x161258) matches the verified stock image (e.g. custom boot-logo Manta firmware)."""
    try:
        ref = original_code_sha()
        return bool(ref) and sha256_prefix(path, NATIVE_CODE_END) == ref
    except OSError:
        return False


_CAP_CACHE = {}


def binary_capabilities(exe_path):
    """Inspect an emulator binary once (cached by path+mtime) to know which optional flags it supports."""
    p = Path(exe_path) if exe_path else None
    if not p or not p.is_file():
        return set()
    try:
        st = p.stat()
        key = (str(p.resolve()), st.st_mtime_ns, st.st_size)
    except OSError:
        return set()
    if key in _CAP_CACHE:
        return _CAP_CACHE[key]
    caps = set()
    try:
        blob = p.read_bytes()
        for flag in (
            '--frontend-shm', '--native-cpu', '--native-cold-boot', '--exploratory-dtv-demod', '--exploratory-pll-tuner',
            '--exploratory-ge-line', '--exploratory-bdma-crc-miu', '--exploratory-bdma-mem-copy',
            '--exploratory-fast-jit', '--exploratory-video-plane', '--exploratory-menu-no-autoexit',
            '--exploratory-skip-zui-timers', '--no-audio-out',
            '--exploratory-provenance-extensions', '--load-state-allow-extra-options',
            '--avd-dispatch-divider', '--vd-dispatch-divider', '--fast-mmio', '--sar-keymap', '--exploratory-ir-period-receiver',
            '--exploratory-copro', '--exploratory-copro-jpd', '--exploratory-copro-zero-unknown-reads',
            '--exploratory-ge-yuv-stretch', '--exploratory-copro-mips-irq', '--exploratory-mvop-plane', '--exploratory-dtv-audio',
            '--exploratory-source-sound', '--exploratory-file-audio', '--exploratory-ge-pitch-wrap', '--exploratory-output-gain',
            '--exploratory-pm51-standby', '--exploratory-bdma-kseg-addr', '--exploratory-tsp-pvr',
            '--exploratory-copro-uart-pace', '--exploratory-copro-realtime', '--exploratory-copro-media',
        ):
            if flag.encode('ascii') in blob:
                caps.add(flag)
    except OSError:
        pass
    _CAP_CACHE[key] = caps
    return caps


def emulator_candidates():
    """Return existing emulator binaries ordered by capability (DTV + native first) then newest mtime."""
    found = []
    seen = set()
    for rel in (
        'work/build-mvop/manta_native_full.exe',
        'work/build-irq/manta_native_full.exe',
        'work/build/manta_native_full.exe',
        'work/build-irq/manta.exe',
        'work/build/manta.exe',
        'outputs/manta-emulator/bin/manta.exe',
        'bin/manta_native_full.exe',   # installed layout (MantaEmulator-Setup) and the release zip
        'bin/manta.exe',
    ):
        p = REPO / rel
        if p.is_file():
            rp = str(p.resolve())
            if rp not in seen:
                seen.add(rp)
                caps = binary_capabilities(rp)
                score = (
                    1 if '--exploratory-dtv-demod' in caps else 0,
                    1 if '--native-cpu' in caps else 0,
                    1 if '--frontend-shm' in caps else 0,
                    p.stat().st_mtime,
                )
                found.append((score, str(p)))
    found.sort(key=lambda x: x[0], reverse=True)
    return [p for _, p in found]


def best_emulator(current=''):
    """Keep current if it exists and supports the full frontend flag set; otherwise pick the best available binary."""
    cands = emulator_candidates()
    if current and Path(current).is_file():
        caps = binary_capabilities(current)
        if '--exploratory-dtv-demod' in caps and '--frontend-shm' in caps:
            return current
        if not cands:
            return current
        best_caps = binary_capabilities(cands[0])
        if len(best_caps) > len(caps):
            return cands[0]
        return current
    return cands[0] if cands else current


@dataclass
class Settings:
    emulator: str = ''
    firmware: str = ''
    start_mode: str = 'snapshot'        # snapshot | cold
    snapshot: str = ''
    engine: str = 'native'              # native (recompiled stock firmware) | interpreter
    cpi: int = 16                       # guest cycles per instruction (uncalibrated time scale): lower = faster emulation, 16 = the stock setting of the saved states
    video_plane: str = 'setting'        # black | blue | setting (the guest's own Blue Screen setting) | none
    analog_input: str = 'none'          # none: no input signal (NO SIGNAL, the TV with nothing connected) | pal-test: EXPLORATORY generated PAL colour-bar signal
    colour_key: str = 'edge'            # none | edge | full
    menu_stays_open: bool = False      # EXPLORATORY --exploratory-menu-no-autoexit; off: since the phantom IR key fix the original menus only close on their own 15 s timeout
    frame_rate: str = 'smooth'          # smooth | normal | economy
    budget_billions: float = 8.0
    nvram: str = ''
    extra_args: str = ''
    interpolate: bool = True
    miu1_mb: int = 128                  # second DRAM bank; 128 = the stock board
    miu0_mb: int = 128                  # first DRAM bank mapped into the guest (EXPERIMENT: 2..128); 128 = the stock board
    pm51_divider: int = 32
    or1k_divider: int = 128   # TS-processor core at 1/128 of the MIPS dispatch rate (provisional ratio); DTV is much faster than at 4
    scale_mode: str = 'fit'
    on_top: bool = False
    show_plane: bool = True
    fast_jit: bool = False              # EXPLORATORY: Unicorn JIT without per-instruction provenance/bookkeeping (any image, much faster, not strict)
    boot_logo: bool = True              # EXPLORATORY: hardware JPD + OpenRISC coprocessor for native JPEG boot logo
    sunplus_country: int = -1           # -1 = flash default, 1 = English, 11 = Russian, etc. (patches user-data byte 0x3e6da2 on temp copy)
    bringup: bool = False               # legacy bool (superseded by bringup_profile)
    bringup_profile: str = 'manta'      # manta (clean, no BP flags) | blaupunkt (OKbin bring-up flags) | none
    remote_mode: str = 'keys'
    audio_out: bool = True              # play the emulator's sound on this PC (off: --no-audio-out)
    source_sounds: dict = field(default_factory=dict)   # source id -> 'tone' or a WAV/MP3 path, for source-sound= (EXPLORATORY)
    theme: str = 'system'               # control centre look: system (follow Windows) | light | dark
    show_remote: bool = True            # remote side sheet on the TV page
    board: str = 'manta'                # manta | blaupunkt (see BOARDS)
    board_state: dict = field(default_factory=dict)   # last used machine settings per board, restored when switching back
    disabled_flags: list = field(default_factory=list)  # flag entries ("--flag" or "--flag=val") explicitly removed by user
    custom_flags: list = field(default_factory=list)    # extra flag entries ("--flag" or "--flag val") explicitly added by user

    def save(self, path):
        Path(path).parent.mkdir(parents=True, exist_ok=True)
        Path(path).write_text(json.dumps(asdict(self), indent=1))

    @staticmethod
    def load(path):
        s = Settings()
        try:
            d = json.loads(Path(path).read_text())
            for k, v in d.items():
                if hasattr(s, k):
                    setattr(s, k, v)
            if 'board' not in d and 'okbin' in (s.firmware or '').lower():
                s.board = 'blaupunkt'     # settings saved before the board switch existed: take the board's preset, not the old mix
                for k, v in board_preset('blaupunkt').items():
                    setattr(s, k, v)
            if 'bringup_profile' not in d:
                s.bringup_profile = 'blaupunkt' if s.board == 'blaupunkt' else 'manta'
        except Exception:
            pass
        s.sanitize()
        s.emulator = best_emulator(s.emulator)
        return s

    def sanitize(self):
        """Drop what does not exist on this PC (settings copied from another install or a developer checkout): an unknown board or a
        board whose image cannot be found falls back to the Manta LCD4214, missing firmware/snapshot/emulator paths to the defaults."""
        if self.board not in BOARDS or (self.board != 'manta' and not (self.firmware and Path(self.firmware).is_file()) and not board_image(self.board)):
            self.board = 'manta'
            for k, v in board_preset('manta').items():
                setattr(self, k, v)
        if self.firmware and not Path(self.firmware).is_file():
            self.firmware = '' if self.board == 'manta' else board_image(self.board)
        if self.snapshot and not Path(self.snapshot).is_file():
            self.snapshot = ''
        if self.emulator and not Path(self.emulator).is_file():
            self.emulator = ''
        if FROZEN and self.emulator:      # installed app: always its own bin/ (an old checkout's emulator may still exist on this PC)
            try:
                Path(self.emulator).resolve().relative_to(REPO.resolve())
            except ValueError:
                self.emulator = ''
        if self.nvram and not Path(self.nvram).is_file():
            self.nvram = ''
        self.board_state = {b: v for b, v in (self.board_state or {}).items()
                            if b in BOARDS and not (v.get('firmware') and not Path(v['firmware']).is_file())}
        self.source_sounds = {k: v for k, v in (self.source_sounds or {}).items() if v == 'tone' or Path(v).is_file()}
        if self.board == 'manta' and self.start_mode == 'snapshot' and not Path(self.snapshot or default_snapshot(self)).is_file():
            self.start_mode = 'cold'      # no saved states shipped with this copy: boot from reset (native engine)


FRAME_FPS = {'smooth': 30, 'normal': 20, 'economy': 12, 'minimal': 5}


# The profile carries the EXPLORATORY generated PAL test signal (colour bars behind the OSD). With no input connected the analog front end has no
# HSYNC and no sync events: these are the absent-input options of the NO SIGNAL save states (configs/checkpoints/connected-menu-base.json).
TEST_SIGNAL_VALUED = ('--exploratory-atv-signal', '--max-avd-instructions')
TEST_SIGNAL_FLAGS = ('--exploratory-atv-picture',)
ABSENT_INPUT = ['--exploratory-avd-no-hsync', '--diagnostic-htotal-branch-join', '--exploratory-avd-no-sync-events', '--diagnostic-avd-11db-bit7', '0',
                '--exploratory-avd-htotal-constant', '0', '--exploratory-avd-noise-constant', '0']


def without_test_signal(args):
    out, i = [], 0
    while i < len(args):
        if args[i] in TEST_SIGNAL_VALUED: i += 2; continue
        if args[i] in TEST_SIGNAL_FLAGS: i += 1; continue
        out.append(args[i]); i += 1
    return out + ABSENT_INPUT


def default_snapshot(st):
    """The saved state that matches the analog input setting: NO SIGNAL (no input) or the PAL test-signal boot."""
    return str(REPO / 'work' / 'checkpoints' / ('atv-boot.snap' if st.analog_input == 'pal-test' else 'no-signal-ready-v2.snap'))


def group_args(args):
    """Group a flat argv list into [(flag, value_or_None), ...] pairs for display & add/remove editing."""
    items = []
    i = 0
    while i < len(args):
        tok = args[i]
        if tok.startswith('--') and i + 1 < len(args) and not args[i + 1].startswith('--'):
            items.append((tok, args[i + 1]))
            i += 2
        else:
            items.append((tok, None))
            i += 1
    return items


def flag_key(flag, val):
    return flag if val is None else f'{flag} {val}'


def apply_flag_overrides(args, disabled_flags, custom_flags):
    """Remove any user-disabled flags (by exact 'flag val' or bare 'flag') and append custom flags."""
    disabled = set(disabled_flags or ())
    out = []
    for flag, val in group_args(args):
        if flag in disabled or flag_key(flag, val) in disabled:
            continue
        out.append(flag)
        if val is not None:
            out.append(val)
    if custom_flags:
        import shlex
        for entry in custom_flags:
            if entry and entry.strip():
                out.extend(shlex.split(entry.strip()))
    return out


def sunplus_runner():
    for rel in ('work/build-sunplus/sunplus_run_v4.exe', 'work/build-sunplus/sunplus_run_v3.exe', 'work/build-sunplus/sunplus_run_v2.exe', 'work/build-sunplus/sunplus_run.exe', 'work/build-mvop/sunplus_run.exe', 'work/build-irq/sunplus_run.exe', 'bin/sunplus_run.exe'):
        p = REPO / rel
        if p.is_file():
            return str(p)
    return ''


def sunplus_with_country(flash_path, country):
    """If country >= 0, return a temp copy of the Sunplus flash dump with user-data country byte 0x3e6da2 set (no code touched)."""
    if country < 0:
        return flash_path
    import tempfile
    fp = Path(flash_path)
    data = bytearray(fp.read_bytes())
    if len(data) == 0x400000 and 0x3e6da2 < len(data):
        data[0x3e6da2] = country & 0xff
        out = Path(tempfile.gettempdir()) / f'sunplus_c{country}_{fp.name}'
        out.write_bytes(data)
        return str(out)
    return flash_path


def sunplus_extract_boot_logo(flash_path):
    """Extract the embedded 1920x1080 JPEG boot logo from a Sunplus CV9202 flash dump as a QImage (or None)."""
    try:
        data = Path(flash_path).read_bytes()
    except OSError:
        return None
    i = 0
    while True:
        j = data.find(b'\xff\xd8\xff', i)
        if j < 0:
            return None
        img = QImage.fromData(data[j:j + 262144])
        if not img.isNull() and img.width() >= 640 and img.height() >= 360:
            return img
        i = j + 3


def sunplus_unpack_kernel(flash_path, board='sunplus_manta'):
    """Return path to the unpacked ~10 MB LZMA kernel blob for a Sunplus flash dump (cached in temp if custom)."""
    import lzma, tempfile
    fp = Path(flash_path)
    if board == 'sunplus_manta':
        pre = REPO / 'work' / 'sunplus-led4202' / 'blobs' / 'lzma_059070.bin'
        if pre.is_file() and fp.name.lower() in ('manta_en_country1.bin', 'manta_led4202_cv9202h-a39_25q32fv.bin', 'sunplus-manta-led4202-cv9202h.bin'):
            return str(pre)
    elif board == 'sunplus_shivaki':
        pre = REPO / 'work' / 'sunplus-stv' / 'blobs' / 'lzma_054070.bin'
        if pre.is_file() and fp.name.lower() in ('stv-24led14.bin', 'sunplus-shivaki-stv-24led14.bin'):
            return str(pre)
    cache = Path(tempfile.gettempdir()) / f'sunplus_kernel_{sha256_prefix(fp, 0x100000)[:12]}.bin'
    if cache.is_file() and cache.stat().st_size > 1_000_000:
        return str(cache)
    img = fp.read_bytes()
    best = b''
    i = 0x40000
    while i < min(len(img) - 13, 0x120000):
        if img[i] == 0x5d and img[i + 1:i + 3] == b'\x00\x00' and img[i + 8:i + 13] == b'\x00\x00\x00\x00\x00':
            try:
                d = lzma.LZMADecompressor(lzma.FORMAT_ALONE)
                r = d.decompress(img[i:i + 0x400000])
                if d.eof and len(r) > len(best):
                    best = r
                    if len(best) > 8_000_000:
                        break
            except Exception:
                pass
        i += 1
    if best:
        cache.write_bytes(best)
        return str(cache)
    return ''


# Opaque-read policies the profile names relative to the working directory (REPO), and the copies shipped in configs/ for a copy
# (installed app, fresh checkout) that does not have them there. Without the file the emulator stops at the first matching read
# ("unmodeled MMIO read"), e.g. on the AFEC reads of a source switch.
POLICY_FALLBACKS = {
    'outputs/manta-emulator/configs/diagnostics/opaque-afec-indirect-port.tsv': ('configs/diagnostics/opaque-afec-indirect-port.tsv',),
    'work/pm-ir-fifo-replay-policy.tsv': ('site/live/files/pm-ir-fifo-replay-policy.tsv', 'configs/diagnostics/pm-ir-fifo-replay-policy.tsv'),
}


def resolve_policy_paths(args):
    out = list(args)
    for i, a in enumerate(out[:-1]):
        if a != '--opaque-read-policy' or (REPO / out[i + 1]).is_file():
            continue
        for rel in POLICY_FALLBACKS.get(out[i + 1], ()):
            for base in (PKG, REPO):
                if (base / rel).is_file():
                    out[i + 1] = (base / rel).as_posix()
                    break
            else:
                continue
            break
    return out


def build_command(st: Settings, shm_name: str, apply_user_removals: bool = True):
    """Returns (program, args). Supports MStar MSD309 (Manta/Blaupunkt) and Sunplus SPHE8600 (LED4202/Shivaki)."""
    if st.board in ('sunplus_manta', 'sunplus_shivaki'):
        program = sunplus_runner()
        fw = st.firmware or board_image(st.board)
        fw = sunplus_with_country(fw, st.sunplus_country)
        hyp = REPO / 'work' / 'sunplus-stv' / 'hyp-v2.tsv'
        if not hyp.is_file():
            hyp = PKG / 'configs' / 'sunplus' / 'hyp-003-boot-kind-b.tsv'
        args = [
            fw, '--cold-boot', '--cpu', '24kec', '--flash-xip', '0x18000000',
            '--readback', '--unknown-zero', '--map-iop',
            '--iop-set', '0x1eec=0x98000000', '--iop-set', '0x0=0', '--iop-set', '0x8=1',
            '--irq-vec', '0x48', '--poll-limit', '50000000', '--max-idle', '400000000',
            '--max-blocks', '400000000000', '--gpu', '--hyp', str(hyp),
            '--realtime-after', '20000', '--frontend-shm', shm_name,
        ]
        if st.board == 'sunplus_shivaki':
            args += ['--key-fn', '0x80d42c34', '--bg-fn', '0x80050dec', '--clut-addr', '0x85b217b0',
                     '--state-follow', '0x80dd80e4:0xBFFE1DB0', '--state-default', '1',
                     '--hle-udelay', '0x8007d0e0', '--hle-udelay', '0x80181bdc']
        else:
            args += ['--key-fn', '0x80cee834', '--bg-fn', '0x800502b8', '--clut-addr', '0x85cbf4b8',
                     '--hle-udelay', '0x8007bfb0', '--hle-udelay', '0x80181008',
                     '--factory-fn', '0x8004fab0']
        if st.nvram:
            args += ['--nvram', st.nvram]
        if st.extra_args.strip():
            import shlex
            args += shlex.split(st.extra_args)
        if apply_user_removals:
            args = apply_flag_overrides(args, st.disabled_flags, st.custom_flags)
        return program, args
    program = best_emulator(st.emulator)
    caps = binary_capabilities(program)
    prof = json.loads((PKG / 'configs' / 'frontend' / 'profile-original.json').read_text())
    # Drop broken literal <repo-root> --summary path from profile-original.json (crashes on Windows)
    raw_prof = list(prof['args'])
    args = []
    i = 0
    while i < len(raw_prof):
        if raw_prof[i] == '--summary' and i + 1 < len(raw_prof) and '<repo-root>' in raw_prof[i + 1]:
            i += 2
            continue
        args.append(raw_prof[i])
        i += 1
    if st.analog_input != 'pal-test':
        args = without_test_signal(args)
    # Only append optional exploratory flags that the target binary actually supports
    if '--exploratory-ge-line' in caps and '--exploratory-ge-line' not in args:
        args.append('--exploratory-ge-line')
    # HYPOTHESIS B5 (EXPLORATORY): Factory Setting opened from the Input Source window (SOURCE 2 5 8 0) copies rows past the pitch.
    if '--exploratory-ge-pitch-wrap' in caps and '--exploratory-ge-blend-copy' in args and '--exploratory-ge-pitch-wrap' not in args:
        args.append('--exploratory-ge-pitch-wrap')
    if '--exploratory-bdma-crc-miu' in caps and '--exploratory-bdma-crc-miu' not in args:
        args.append('--exploratory-bdma-crc-miu')
    # EXPLORATORY standby: POWER puts the set into the firmware's own standby (panel off); POWER again wakes it (the app restarts the TV)
    if '--exploratory-pm51-standby' in caps and '--exploratory-pm51-standby' not in args:
        args.append('--exploratory-pm51-standby')
    if '--exploratory-bdma-mem-copy' in caps and '--exploratory-bdma-mem-copy' not in args:
        args.append('--exploratory-bdma-mem-copy')
    if '--exploratory-pll-tuner' in caps and '--exploratory-pll-tuner' not in args:
        args.append('--exploratory-pll-tuner')
    if '--exploratory-dtv-demod' in caps and '--exploratory-dtv-demod' not in args:
        args += ['--exploratory-dtv-demod', '--exploratory-dtv-stations', '682|8|' + (PKG / 'configs' / 'dtv' / 'example-mux.ts').as_posix(),
                 '--candidate-tsp-packets', '--exploratory-tsp-packet-cycles', '60000']
        if '--exploratory-dtv-audio' in caps and '--exploratory-dtv-audio' not in args:
            args.append('--exploratory-dtv-audio')   # EXPLORATORY: the firmware-routed DTV audio PID, decoded on the host (src/audio/mpeg_audio.hpp)
        if '--exploratory-output-gain' in caps and '--exploratory-output-gain' not in args and \
                ('--exploratory-dtv-audio' in args or '--exploratory-source-sound' in caps):
            args.append('--exploratory-output-gain')   # EXPLORATORY: the firmware's own speaker volume/mute applied to the sound (src/audio/output_gain.hpp)
        if '--exploratory-provenance-extensions' in caps and '--exploratory-provenance-extensions' not in args:
            args.append('--exploratory-provenance-extensions')
        # EXPLORATORY REC (docs/pvr-record.md): the firmware's own PVR writes _MSTPVR/*.ts to the USB stick
        for f in ('--exploratory-bdma-kseg-addr', '--exploratory-tsp-pvr'):
            if f in caps and f not in args:
                args.append(f)
        if '--exploratory-source-sound' in caps and '--exploratory-source-sound' not in args:
            args.append('--exploratory-source-sound')   # EXPLORATORY: source-sound=SRC[=FILE|tone] remote function (src/audio/source_sound.hpp); silent until plugged
        if '--exploratory-file-audio' in caps and '--exploratory-file-audio' not in args:
            args.append('--exploratory-file-audio')   # EXPLORATORY: decoder DSP model for mp3 files in the MUSIC tab (src/audio/file_audio.hpp)
        use_real_copro = st.boot_logo and '--exploratory-copro' in caps and '--exploratory-copro-jpd' in caps
        for h in ['1f225dd8:ff:00+init', '1f225cbc:ff:00+init', '1f206728:ff:00+ack', '1f206729:ff:00+ack', '1f004074:ff:00+init', '1f004075:ff:00+init', '1f203600:ff:00+init', '1f203601:ff:00+init', '1f225cb0:ff:00+init', '1f205e78:ff:00+init@1', '1f205e79:f4:00+init@1', '1f203fe1:01:01+rmw', '1f206700:01:00+ack']:
            if use_real_copro and h.startswith(('1f206700:', '1f206728:', '1f206729:')):
                continue
            args += ['--exploratory-mmio-bits', h]
    fw = st.firmware or default_firmware()
    args = ['--firmware', fw] + args
    if st.board == 'manta' and '--ir-keymap' not in args and (PKG / 'configs' / 'input' / 'ir-keymap.tsv').is_file():
        # The emulator only finds its default key map relative to its working directory (configs/input/ir-keymap.tsv), which the
        # installed app does not have: without it every function that is not built in (SOURCE_AV1, SOURCE_HDMI1 ...) is undeliverable.
        args += ['--ir-keymap', (PKG / 'configs' / 'input' / 'ir-keymap.tsv').as_posix()]
    args = resolve_policy_paths(args)
    try:
        if sha256_file(fw) != original_sha() and not settings_image_of_original(fw):
            args.append('--unverified-firmware')
            bp_mode = st.bringup_profile or ('blaupunkt' if st.board == 'blaupunkt' else 'manta')
            if bp_mode == 'manta':
                args += ['--stuck-poll-limit', '20000000']
            elif bp_mode == 'blaupunkt':
                # The no-ACK scenario requires the original IDMA path (machine.cpp rejects it otherwise), so drop both together.
                args = [a for a in args if a not in ('--candidate-audio-idma', '--exploratory-audio-no-ack')]
                args += [
                    '--stuck-poll-limit', '20000000',
                    '--exploratory-mstar-timer', '50', '--exploratory-miu1-done', '2000', '--exploratory-spi-status', '0',
                    '--exploratory-miu1-alias-at', '60000000', '--exploratory-pm51-register-storage',
                    '--pm51-instruction-budget', '100000000000',
                    '--exploratory-mmio-bits', '1f001d84:08:08', '--exploratory-mmio-bits', '1f006008:01:01',
                    '--exploratory-self-clearing-bit', '1f260d85:01', '--exploratory-self-clearing-bit', '1f2631e9:01',
                    '--exploratory-self-clearing-bit', '1f2631f9:01', '--exploratory-self-clearing-bit', '1f264705:01',
                    '--exploratory-tsp-dma-shift', '8', '--exploratory-bdma-mem-copy',
                    '--max-or1k-instructions', '100000000000', '--exploratory-ge-fill-ignore-reg00', '0x8006',
                    '--pm51-dispatch-divider', '256',
                    # 1f206728/9 (the 0x5678 handshake bytes) are NOT self-clearing any more: the original coprocessor firmware polls them for 0x78/0x56 and
                    # acknowledges by clearing them itself; clearing them on every guest write hid the handshake from it and left every later MIPS->coprocessor
                    # mailbox request (e.g. the first-install scan start) unanswered.
                    '--exploratory-gop-surface', 'r1f240684:952x700:1904', '--exploratory-fast-jit',
                ]
                if '--sar-keymap' in caps:
                    args += ['--sar-keymap', (PKG / 'configs' / 'input' / 'sar-keymap.tsv').as_posix()]
                if '--exploratory-ir-period-receiver' in caps:
                    # Remote keys (SOURCE ...) arrive as NEC pulse periods; custom code 0x007F is what the firmware accepts.
                    args += ['--exploratory-ir-period-receiver', '0x7f', '--ir-keymap', (PKG / 'configs' / 'input' / 'okbin-ir-keymap.tsv').as_posix()]
    except OSError:
        pass
    def override(flag, value):
        if flag in args:
            args[args.index(flag) + 1] = str(value)
        else:
            args.extend([flag, str(value)])
    stock = (st.miu1_mb == 128 and st.miu0_mb == 128 and st.pm51_divider == 32)   # the OR1K divider may be changed on a snapshot load
    cold = st.start_mode != 'snapshot' or not stock
    if cold:
        override('--exploratory-cpi', st.cpi)
        if '--avd-dispatch-divider' in caps and '--avd-dispatch-divider' not in args:
            args += ['--avd-dispatch-divider', '256']
        if '--vd-dispatch-divider' in caps and '--vd-dispatch-divider' not in args:
            args += ['--vd-dispatch-divider', '256']
    if '--fast-mmio' in caps and '--fast-mmio' not in args:
        args.append('--fast-mmio')
    if st.miu1_mb != 128:
        args += ['--miu1-mb', str(st.miu1_mb)]
    if st.miu0_mb != 128:
        args += ['--miu0-mb', str(st.miu0_mb)]
    if st.pm51_divider != 32:
        override('--pm51-dispatch-divider', st.pm51_divider)
    if st.or1k_divider != 4:
        override('--or1k-dispatch-divider', st.or1k_divider)
    unverified_image = '--unverified-firmware' in args
    if st.start_mode == 'snapshot' and st.snapshot and (stock or unverified_image):
        args += ['--load-state', st.snapshot, '--load-state-allow-extra-options']
        if st.cpi != 16:
            args += ['--exploratory-cpi-after-load', str(max(2, st.cpi))]
    if st.fast_jit and st.engine != 'native' and '--exploratory-fast-jit' in caps:
        if '--exploratory-fast-jit' not in args:
            args += ['--exploratory-fast-jit']
        # Fast JIT disables per-instruction bit provenance, which trips --candidate-gop-palette at 0x8053A210
        args = [a for a in args if a != '--candidate-gop-palette']
    if st.engine == 'native' and '--native-cpu' in caps:
        if not cold:
            args += ['--native-cpu']
        elif (not unverified_image or code_matches_original(fw)) and '--native-cold-boot' in caps:
            args += ['--native-cpu', '--native-cold-boot']
    if st.boot_logo and '--exploratory-copro' in caps and '--exploratory-copro-jpd' in caps:
        # --exploratory-copro-uart-pace / --exploratory-copro-realtime: needed for USB photos (the decoder's version check and the media player's
        # 300 ms coprocessor heartbeat); --exploratory-ge-pitch-wrap covers the photo slideshow's wipe transition.
        for fl in ('--exploratory-copro', '--exploratory-copro-jpd', '--exploratory-copro-zero-unknown-reads', '--exploratory-ge-yuv-stretch', '--exploratory-mvop-plane',
                   '--exploratory-copro-uart-pace', '--exploratory-copro-realtime', '--exploratory-ge-pitch-wrap',
                   '--exploratory-copro-media'):   # movies and recordings from USB (docs/usb-movie.md)
            if fl in caps and fl not in args:
                args.append(fl)
        if '--exploratory-copro-mips-irq' in caps and '--exploratory-copro-mips-irq' not in args:
            args += ['--exploratory-copro-mips-irq', '104']
    if '--exploratory-video-plane' in caps:
        vp = st.video_plane if st.video_plane != 'none' else ('black' if st.colour_key != 'none' else 'none')
        if vp != 'none':
            args += ['--exploratory-video-plane', vp]
            if st.colour_key == 'edge':
                args += ['--exploratory-gop-black-colorkey-edge']
            elif st.colour_key == 'full':
                args += ['--exploratory-gop-black-colorkey']
    if st.menu_stays_open and '--exploratory-menu-no-autoexit' in caps:
        args += ['--exploratory-menu-no-autoexit']
        if '--exploratory-skip-zui-timers' in caps:
            args += ['--exploratory-skip-zui-timers']
    if st.nvram:
        args += ['--nvram', st.nvram]
    if not st.audio_out and '--no-audio-out' in caps:
        args.append('--no-audio-out')   # sound off on this PC (the firmware still runs its audio path)
    args += ['--max-instructions', str(int(st.budget_billions * 1e9)), '--preview-interval-log2', '18', '--preview-max-fps', str(FRAME_FPS.get(st.frame_rate, 20)),
             '--frontend-shm', shm_name]
    if st.extra_args.strip():
        import shlex
        args += shlex.split(st.extra_args)
    if apply_user_removals:
        args = apply_flag_overrides(args, st.disabled_flags, st.custom_flags)
    return program, args


# The TV's own side-panel buttons (Manta LCD4214 local keypad). The machine reads the channel and threshold level of each one from the stock
# firmware's keypad table and holds that SAR ADC channel like a pressed button (src/input/front_panel.hpp, docs/front-panel-keys.md; the
# ladder voltage is EXPLORATORY). Top to bottom as drawn on the side strip: (function, label, tooltip).
PANEL_KEYS = [
    ('PANEL_MENU', 'MENU', 'Side button MENU'),
    ('PANEL_SOURCE', 'SRC', 'Side button SOURCE (input list)'),
    ('PANEL_CH+', 'CH+', 'Side button CH+'),
    ('PANEL_CH-', 'CH\u2212', 'Side button CH\u2212'),
    ('PANEL_VOL+', 'VOL+', 'Side button VOL+'),
    ('PANEL_VOL-', 'VOL\u2212', 'Side button VOL\u2212'),
]


# Board presets: what "switch board" changes. The firmware image, how the machine starts, the engine and every hypothesis flag follow from the image
# (build_command adds the labelled bring-up profile for any non-stock image); the remote's mapped keys follow from the board's key source.
BOARDS = {
    'manta': {
        'label': 'Manta LCD4214 (stock firmware)',
        'keymap': 'ir-keymap.tsv',
        'preset': {'firmware': '', 'start_mode': 'snapshot', 'snapshot': '', 'engine': 'native', 'cpi': 16, 'miu1_mb': 128, 'miu0_mb': 128, 'pm51_divider': 32,
                   'or1k_divider': 128, 'budget_billions': 8.0, 'bringup_profile': 'manta', 'fast_jit': False},
        'remote_hint': 'IR remote (original firmware key path). Dotted outline = no verified IR code yet.',
        'side_panel': True,
    },
    'blaupunkt': {
        'label': 'Blaupunkt TP.MSD309.BP85 (OKbin, exploratory)',
        'keymap': 'sar-keymap.tsv',
        'image_candidates': ['work/firmware-okbin.bin', '<downloads>/OKbin.bin'],
        'preset': {'start_mode': 'snapshot', 'snapshot': 'work/checkpoints/okbin-nosignal.snap', 'engine': 'interpreter', 'cpi': 16, 'miu1_mb': 128, 'miu0_mb': 128,
                   'pm51_divider': 32, 'or1k_divider': 128, 'budget_billions': 0.0, 'bringup_profile': 'blaupunkt', 'fast_jit': True},
        'remote_hint': 'Local keypad (ADC) keys: arrows, VOL+/-, CH+/-, MENU, EXIT, OK, POWER. Each press is held ~20 M dispatches, so expect a short delay. Starts at the NO SIGNAL screen; MENU opens the main menu. SOURCE is sent as an IR frame (opens the Eingangsquelle popup, which closes itself after a few seconds); dotted outline = not mapped.',
    },
    'sunplus_manta': {
        'label': 'Manta LED4202 (Sunplus SPHE8600, CV9202H)',
        'keymap': 'sunplus',
        'image_candidates': [
            'work/sunplus-led4202/Manta_en_country1.bin',
            'work/sunplus-led4202/Manta_LED4202_CV9202H-A39_25Q32FV.bin',
            'outputs/manta-emulator/firmware/sunplus-manta-led4202-cv9202h.bin',
            'firmware/sunplus-manta-led4202-cv9202h.bin',
        ],
        'preset': {'start_mode': 'cold', 'snapshot': '', 'engine': 'interpreter', 'cpi': 16, 'miu1_mb': 128, 'miu0_mb': 128,
                   'pm51_divider': 32, 'or1k_divider': 128, 'budget_billions': 0.0, 'bringup_profile': 'none', 'fast_jit': False, 'boot_logo': True},
        'remote_hint': 'Sunplus SPHE8600 event keys: MENU, arrows, OK, EXIT, SOURCE, VOL+/-, CH+/-, POWER (~9s cold boot).',
    },
    'sunplus_shivaki': {
        'label': 'Shivaki STV-24LED14 (Sunplus SPHE8600, CV9202)',
        'keymap': 'sunplus',
        'image_candidates': [
            'work/sunplus-stv/STV-24LED14.BIN',
            'outputs/manta-emulator/firmware/sunplus-shivaki-stv-24led14.bin',
            'firmware/sunplus-shivaki-stv-24led14.bin',
        ],
        'preset': {'start_mode': 'cold', 'snapshot': '', 'engine': 'interpreter', 'cpi': 16, 'miu1_mb': 128, 'miu0_mb': 128,
                   'pm51_divider': 32, 'or1k_divider': 128, 'budget_billions': 0.0, 'bringup_profile': 'none', 'fast_jit': False, 'boot_logo': True},
        'remote_hint': 'Sunplus SPHE8600 (Shivaki STV-24LED14) event keys: MENU, arrows, OK, EXIT, SOURCE, VOL+/-, POWER.',
    },
}


def board_image(board):
    """Firmware image path for a board preset ('' = the stock default). The Blaupunkt dump is copied into work/ the first time it is found."""
    b = BOARDS.get(board, {})
    for c in b.get('image_candidates', []):
        p = Path(c) if os.path.isabs(c) else REPO / c
        if p.exists():
            if board == 'blaupunkt':
                dest = REPO / 'work' / 'firmware-okbin.bin'
                if not dest.exists() and p != dest:
                    try:
                        dest.write_bytes(p.read_bytes())
                    except OSError:
                        return str(p)
                return str(dest if dest.exists() else p)
            return str(p)
    return ''


def board_preset(board):
    p = dict(BOARDS[board]['preset'])
    if 'firmware' not in p:
        p['firmware'] = board_image(board)
    if p.get('snapshot') and not os.path.isabs(p['snapshot']):
        p['snapshot'] = str(REPO / p['snapshot'])
    return p


def load_keymap_functions(board='manta'):
    km = BOARDS.get(board, BOARDS['manta'])['keymap']
    if km == 'sunplus':
        return {'MENU', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'OK', 'EXIT', 'SOURCE', 'VOL+', 'VOL-', 'CH+', 'CH-', 'POWER', 'MUTE', 'INFO', 'EPG', 'SMART_P', 'SMART_S', 'SLEEP', 'TTX'} | {'DIGIT_%d' % i for i in range(10)}
    fns = set()
    for name in ([km, 'okbin-ir-keymap.tsv'] if board == 'blaupunkt' else [km]):
        p = PKG / 'configs' / 'input' / name
        try:
            for line in p.read_text().splitlines():
                line = line.strip()
                if line and not line.startswith('#'):
                    fns.add(line.split()[0])
        except OSError:
            pass
    return fns


class Session(QObject):
    log = Signal(str)
    state = Signal(str)            # idle | starting | running | stopped
    power_on = Signal()            # the firmware asked for a whole-chip reset (PM51 wake after standby, or after a USB update): start again
    frame = Signal(QImage)
    info = Signal(str, str, int)   # label, description, flags
    speed = Signal(float)          # guest dispatches per second (millions)

    def __init__(self):
        super().__init__()
        self.proc = None
        self.shm = None
        self._frame_buf = bytearray()
        self.seq = 0
        self.frames = 0
        self.flags = 0
        self.shm_name = ''
        self.timer = QTimer(self)
        self.timer.setInterval(33)
        self.timer.timeout.connect(self._poll)
        self.last_disp = (0, 0.0)
        self.paused = False

    def running(self):
        return self.proc is not None and self.proc.state() != QProcess.NotRunning

    def start(self, st: Settings):
        if self.running():
            return
        self.shm_name = 'MantaFrame_%d' % os.getpid()
        program, args = build_command(st, self.shm_name)
        self.log.emit('> ' + program + ' ' + ' '.join(('"%s"' % a if ' ' in a else a) for a in args[:12]) + ' ... (%d arguments)' % len(args))
        self.proc = QProcess(self)
        self.proc.setWorkingDirectory(str(REPO))
        self.proc.setProcessChannelMode(QProcess.MergedChannels)
        self.proc.readyReadStandardOutput.connect(self._read_out)
        self.proc.finished.connect(self._finished)
        self.proc.errorOccurred.connect(lambda e: self.log.emit('process error: %s' % e))
        self.seq = 0
        self.frames = 0
        self.reset_requested = False
        self.state.emit('starting')
        self.proc.start(program, args)
        self.timer.start()

    def stop(self):
        if not self.running():
            return
        self.proc.write(b'QUIT\n')
        self.proc.closeWriteChannel()
        QTimer.singleShot(2500, self._kill_if_running)

    def _kill_if_running(self):
        if self.running():
            self.proc.kill()

    def send_key(self, fn):
        if self.running():
            self.proc.write(('KEY %s\n' % fn).encode())

    def send_command(self, text):
        if self.running():
            self.proc.write((text + '\n').encode())

    def set_paused(self, on):
        self.paused = on
        self.send_command('PAUSE' if on else 'RESUME')

    def send_raw(self, value):
        if self.running():
            self.proc.write(('RAW 0x%02x\n' % value).encode())

    def _read_out(self):
        data = bytes(self.proc.readAllStandardOutput()).decode('utf-8', 'replace')
        for line in data.splitlines():
            if line.startswith('FRONTEND_READY'):
                self._open_shm()
                self.state.emit('running')
            if len(line) > 400:
                line = line[:400] + ' ...'
            if 'whole-chip reset' in line:
                self.reset_requested = True
            if line.strip():
                self.log.emit(line)

    def _open_shm(self):
        try:
            self.shm = mmap.mmap(-1, HEADER + MAX_PIXELS * 4, tagname=self.shm_name)
        except OSError as e:
            self.log.emit('cannot open shared memory: %s' % e)

    def _finished(self, code, status):
        self.timer.stop()
        if self.shm:
            self.shm.close()
            self.shm = None
        self.log.emit('emulator exited with code %s' % code)
        self.state.emit('stopped')
        if getattr(self, 'reset_requested', False):
            self.reset_requested = False
            self.log.emit('the TV restarted itself (whole-chip reset): powering it back on')
            self.power_on.emit()

    def _poll(self):
        m = self.shm
        if m is None:
            return
        magic, ver, sb, se, w, h, flags, _r, checksum = _HDR.unpack_from(m, 0)
        if magic != MAGIC:
            return
        if flags != self.flags:
            self.flags = flags
            self.info.emit('', '', flags)
        st = bytes(m[776:776 + 64]).split(b'\0', 1)[0].decode('ascii', 'replace')
        if st.startswith('MIPS dispatches '):
            import time as _t
            try:
                n = int(st.split()[-1])
                now = _t.time()
                if now - self.last_disp[1] >= 1.0:
                    if self.last_disp[1] and n >= self.last_disp[0] and not self.paused:
                        self.speed.emit((n - self.last_disp[0]) / (now - self.last_disp[1]) / 1e6)
                    self.last_disp = (n, now)
            except ValueError:
                pass
        if sb != se or se == self.seq or w == 0 or h == 0 or w * h > MAX_PIXELS:
            return
        nbytes = w * h * 4
        if len(self._frame_buf) != nbytes:
            self._frame_buf = bytearray(nbytes)
        mv = memoryview(m)
        self._frame_buf[:] = mv[HEADER:HEADER + nbytes]
        mv.release()
        magic, ver, sb2, se2, *_ = _HDR.unpack_from(m, 0)
        if sb2 != se or se2 != se:        # the writer started the next frame while we copied: try again next tick
            return
        self.seq = se
        self.frames += 1
        img = QImage(self._frame_buf, w, h, w * 4, QImage.Format_RGB32).copy()
        raw = bytes(m[40:40 + 256]).split(b'\0', 1)[0].decode('utf-8', 'replace')
        desc = bytes(m[296:296 + 480]).split(b'\0', 1)[0].decode('utf-8', 'replace')
        self.frame.emit(img)
        self.info.emit(raw, desc, flags)
