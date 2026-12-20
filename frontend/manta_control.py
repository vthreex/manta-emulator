"""TV Firmware Emulator — desktop control centre (PySide6, Material 3 look).

    python frontend/manta_control.py

Layout (Material 3): a navigation rail on the left and one page per destination.
- TV: the live picture with run controls in the top app bar and the remote in a side sheet
- Inputs: virtual USB stick, HDMI, line inputs (AV/S-Video/SCART/YPbPr/VGA/HDMI 2), antenna (ATV), DTV, source keys, with a live preview
- Machine: board, firmware, boot, display and Sunplus options, view and appearance
- Flags: every command-line flag the session will use, to remove or add any
- Hardware: emulator binary, memory and clocks, performance flags
- Log, About (version, keyboard bindings, updates)
Every signal model behind Inputs is EXPLORATORY in the emulator and labelled so here.
"""
import os
import sys
import tempfile
import time
from pathlib import Path

from PySide6.QtCore import QEvent, QRectF, QSize, Qt, QTimer
from PySide6.QtGui import QAction, QColor, QFont, QGuiApplication, QImage, QKeySequence, QPainter, QPainterPath
from PySide6.QtWidgets import (
    QAbstractSpinBox, QApplication, QButtonGroup, QComboBox, QDoubleSpinBox, QFileDialog, QFrame, QGridLayout,
    QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem, QMainWindow, QMenu, QMessageBox, QPlainTextEdit, QPushButton,
    QSizePolicy, QSpinBox, QStackedWidget, QTabWidget, QVBoxLayout, QWidget,
)

_DisplayBase = QWidget
_GPU_VIEWPORT = False

sys.path.insert(0, str(Path(__file__).resolve().parent))
import m3  # noqa: E402
from m3 import Card, FormRow, Switch, button, label  # noqa: E402
from emulator_session import (  # noqa: E402
    BOARDS, PANEL_KEYS, PKG, REPO, Session, Settings, best_emulator, binary_capabilities, board_image, board_preset,
    build_command, code_matches_original, default_firmware, default_snapshot, emulator_candidates, flag_key,
    group_args, load_keymap_functions, original_sha, sha256_file, sunplus_extract_boot_logo,
)
from remote_widget import BINDINGS, KEYS, RemoteWidget  # noqa: E402
from usb_builder import build_fat32_image  # noqa: E402

try:
    import updater  # noqa: E402  (auto-update from GitHub Releases, installed build)
except Exception:   # pragma: no cover - the UI must start even if the updater cannot load
    updater = None


def _version():
    if updater is not None:
        return updater.current_version()
    for base in (Path(getattr(sys, '_MEIPASS', '')), Path(__file__).resolve().parents[1]):
        if (base / 'VERSION').is_file():
            return (base / 'VERSION').read_text(encoding='utf-8').strip()
    return '0.0.0'


VERSION = _version()
SETTINGS_FILE = (   # the installed app keeps its own file, so a developer checkout's paths and board never leak into it
    Path(os.environ['MANTA_SETTINGS_FILE'])
    if os.environ.get('MANTA_SETTINGS_FILE')
    else Path.home() / 'AppData' / 'Roaming' / 'MantaEmulator' / ('settings-app.json' if getattr(sys, 'frozen', False) else 'settings.json')
)

HDMI_MODES = [
    ('Off (unplugged)', 'off'),
    ('1920x1080 @ 60 Hz', '1920x1080@60'),
    ('1920x1080 @ 50 Hz', '1920x1080@50'),
    ('1920x1080 @ 30 Hz', '1920x1080@30'),
    ('1920x1080 @ 25 Hz', '1920x1080@25'),
    ('1920x1080 @ 24 Hz', '1920x1080@24'),
    ('1920x1080i @ 60 Hz', '1920x1080i@60'),
    ('1920x1080i @ 50 Hz', '1920x1080i@50'),
    ('1280x720 @ 60 Hz', '1280x720@60'),
    ('1280x720 @ 50 Hz', '1280x720@50'),
    ('1360x768 @ 60 Hz', '1360x768@60'),
    ('1024x768 @ 60 Hz', '1024x768@60'),
    ('800x600 @ 60 Hz', '800x600@60'),
    ('720x576 @ 50 Hz (PAL)', '720x576@50'),
    ('720x480 @ 60 Hz (NTSC)', '720x480@60'),
    ('640x480 @ 60 Hz', '640x480@60'),
]

# The firmware's line inputs and the runtime functions that plug them (same wiring as the Android app, android/.../ui/InputSources.kt).
# (id, label, kind, has_mode, plug(mode, picture) -> [functions], unplug -> [functions]). All EXPLORATORY signal models.
LINE_INPUTS = [
    ('hdmi2', 'HDMI 2', 'HDMI port 2', True,
     lambda m, p: ['input-picture=2:' + p, 'hdmi-signal=2:' + m], ['hdmi-signal=2:off']),
    ('av1', 'AV 1', 'Composite video (PAL)', False, lambda m, p: ['line-signal=av1' + ('=' + p if p else '')], ['line-signal=av1=off']),
    ('av2', 'AV 2', 'Composite video (PAL)', False, lambda m, p: ['line-signal=av2' + ('=' + p if p else '')], ['line-signal=av2=off']),
    ('svideo', 'S-Video', 'Y/C video (PAL)', False, lambda m, p: ['line-signal=svideo' + ('=' + p if p else '')], ['line-signal=svideo=off']),
    ('scart', 'SCART', 'SCART line input (PAL)', False, lambda m, p: ['line-signal=scart' + ('=' + p if p else '')], ['line-signal=scart=off']),
    ('ypbpr', 'YPbPr', 'Component video', True, lambda m, p: ['input-picture=' + p, 'ypbpr-signal=' + m], ['ypbpr-signal=off']),
    ('vga', 'VGA', 'PC analogue RGB', True, lambda m, p: ['input-picture=' + p, 'vga-signal=' + m], ['vga-signal=off']),
]

# Sources with a host-side sound model: source-sound=SRC[=FILE|tone] (docs/source-sound-model.md, EXPLORATORY).
# HDMI names are accepted by the emulator but stay silent until HDMI audio is modelled.
SOUND_SOURCES = [
    ('atv', 'ATV', 'Antenna (needs a tuned station)'), ('av1', 'AV 1', 'Composite'), ('av2', 'AV 2', 'Composite'),
    ('svideo', 'S-Video', 'Y/C'), ('scart', 'SCART', 'Line input'), ('ypbpr', 'YPbPr', 'Needs the YPbPr signal plugged'),
    ('vga', 'VGA', 'Needs the VGA signal plugged'), ('hdmi1', 'HDMI 1', 'Silent for now: HDMI audio not modelled'),
    ('hdmi2', 'HDMI 2', 'Silent for now: HDMI audio not modelled'),
]

# Direct source keys of the remote (configs/input/ir-keymap.tsv); other sources are reached through the firmware's SOURCE list.
# The firmware's Input Source list in order (docs/source-switching.md), with the remote's direct source key where one exists (raw IR byte).
# Sources without one are reached like the Android app does it (ui/InputSources.kt SourceSwitcher): the nearest direct-key source, then
# SOURCE, UP/DOWN to the target and OK. Delays are in guest dispatches (the list hides itself ~100 M dispatches after a key) and are turned
# into wall time with the measured emulation speed.
SOURCES = [   # (label, list index, direct raw key or None)
    ('DTV', 0, None), ('ATV', 1, None), ('AV 1', 2, 0x4E), ('AV 2', 3, None), ('S-Video', 4, 0xF3), ('SCART', 5, None),
    ('YPbPr', 6, 0xEF), ('HDMI 1', 7, 0xF7), ('HDMI 2', 8, None), ('VGA', 9, 0xF5),
]
SRC_ANCHORS = [s for s in SOURCES if s[0] in ('AV 1', 'S-Video', 'HDMI 1')]
IR_SOURCE, IR_UP, IR_DOWN, IR_OK = 0x41, 0x0B, 0x0E, 0x0D
SWITCH_SETTLE, SWITCH_LIST_OPEN, SWITCH_STEP = 20e6, 15e6, 4e6


class Display(_DisplayBase):
    """The TV viewport: draws the latest frame (fit / integer / stretch) on black, or a message while there is no picture."""

    def __init__(self, compact=False):
        super().__init__()
        self.image = None
        self.smooth = True
        self.scale_mode = 'fit'
        self.compact = compact
        self.message = 'Press Start (F5) to turn the TV on'
        self.submessage = 'The original firmware boots on emulated hardware'
        self.setMinimumSize(240, 135) if compact else self.setMinimumSize(480, 270)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Expanding)
        self.setFocusPolicy(Qt.StrongFocus if not compact else Qt.NoFocus)
        self.setAttribute(Qt.WA_TranslucentBackground, True)

    def set_image(self, img):
        self.image = img
        self.update()

    def set_message(self, text, sub=''):
        self.message = text
        self.submessage = sub
        self.update()

    def paintEvent(self, _e):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        radius = 12 if self.compact else 16
        clip = QPainterPath()
        clip.addRoundedRect(QRectF(self.rect()), radius, radius)
        p.setClipPath(clip)
        p.fillRect(self.rect(), QColor('#000000'))
        if self.image is None or self.image.isNull():
            box = self.rect().adjusted(24, 24, -24, -24)
            cx, cy = self.width() / 2, self.height() / 2
            if not self.compact:
                p.drawPixmap(int(cx - 24), int(cy - 70), m3.pixmap('tv', '#5b6770', 48))
            p.setPen(QColor('#e3e8ec'))
            f = QFont(self.font())
            f.setPixelSize(15 if self.compact else 20)
            f.setWeight(QFont.DemiBold)
            p.setFont(f)
            p.drawText(box.adjusted(0, -10, 0, -10) if self.compact else box.adjusted(0, 0, 0, 0), Qt.AlignCenter | Qt.TextWordWrap,
                       self.message if not self.compact else 'No picture yet')
            if self.submessage and not self.compact:
                p.setPen(QColor('#8d989f'))
                f.setPixelSize(13)
                f.setWeight(QFont.Normal)
                p.setFont(f)
                p.drawText(box.adjusted(0, 54, 0, 54), Qt.AlignCenter | Qt.TextWordWrap, self.submessage)
            p.end()
            return
        iw, ih = self.image.width(), self.image.height()
        avail_w, avail_h = max(1, self.width()), max(1, self.height())
        s = min(avail_w / iw, avail_h / ih)
        if self.scale_mode == 'integer' and s >= 1:
            s = float(int(s))
        w, h = (float(avail_w), float(avail_h)) if self.scale_mode == 'stretch' else (iw * s, ih * s)
        target = QRectF((self.width() - w) / 2, (self.height() - h) / 2, w, h)
        p.setRenderHint(QPainter.SmoothPixmapTransform, self.smooth)
        p.drawImage(target, self.image)
        p.end()


def _set_badge(label: QLabel, kind: str, text: str):
    label.setObjectName('badge_' + kind)
    label.setText(text)
    label.setVisible(bool(text))
    label.style().unpolish(label)
    label.style().polish(label)


def _ensure_bmp(path: str) -> str:
    """Convert PNG/JPG to a temporary 24-bit BMP if needed (emulator's input-picture= expects BMP)."""
    if not path:
        return ''
    p = Path(path)
    if p.suffix.lower() == '.bmp':
        return str(p)
    img = QImage(str(p))
    if img.isNull():
        return str(p)
    out = os.path.join(tempfile.gettempdir(), f'manta_pic_{p.stem}.bmp')
    img.convertToFormat(QImage.Format_RGB888).save(out, 'BMP')
    return out


class MainWindow(QMainWindow):
    BOARD_KEYS = (
        'firmware', 'start_mode', 'snapshot', 'engine', 'cpi', 'miu1_mb', 'miu0_mb',
        'pm51_divider', 'or1k_divider', 'budget_billions', 'bringup_profile', 'fast_jit',
    )
    PAGES = ('tv', 'inputs', 'machine', 'flags', 'hardware', 'log', 'about')

    def __init__(self):
        super().__init__()
        self.setWindowTitle('TV Firmware Emulator %s' % VERSION)
        self.resize(1480, 900)
        self.setMinimumSize(1024, 640)
        self.settings = Settings.load(SETTINGS_FILE)
        self.session = Session()
        self.run_cpi = self.settings.cpi
        self.keymap_fns = load_keymap_functions(self.settings.board)
        self.last_fps_t = time.time()
        self.last_fps_frames = 0
        self.fps = 0.0
        self.osk_flag = False
        self.usb_files = []
        self.usb_folder = None
        self.line_rows = {}
        self.sound_rows = {}
        self._flag_refreshing = False

        root = QWidget()
        root.setObjectName('root')
        h = QHBoxLayout(root)
        h.setContentsMargins(0, 0, 0, 0)
        h.setSpacing(0)
        self.rail = m3.NavRail()
        h.addWidget(self.rail)
        self.stack = QStackedWidget()
        h.addWidget(self.stack, 1)
        self.setCentralWidget(root)

        self.display = Display()
        self.preview = Display(compact=True)
        self._build_rail_header()
        self.stack.addWidget(self._build_tv_page())
        self.inputs_panel = self._build_inputs_panel()
        self.stack.addWidget(self._build_inputs_page())
        self.stack.addWidget(self._build_machine_page())
        self.stack.addWidget(self._build_flags_page())
        self.stack.addWidget(self._build_hardware_page())
        self.stack.addWidget(self._build_log_page())
        self.stack.addWidget(self._build_about_page())
        for icon_name, text in (('tv', 'TV'), ('input', 'Inputs'), ('tune', 'Machine'), ('flag', 'Flags'), ('memory', 'Hardware'), ('article', 'Log')):
            self.rail.add(icon_name, text)
        self.btn_theme = button('', 'icon', 'dark', 'Switch light / dark theme')
        self.btn_theme.clicked.connect(self.cycle_theme)
        self.rail.bottom.addWidget(self.btn_theme, 0, Qt.AlignHCenter)
        self.rail.add('info', 'About', bottom=True)
        self.nav_inputs = self.rail.items[1]
        self.rail.currentChanged.connect(self.show_page)
        self.snackbar = m3.Snackbar(self)

        self._build_actions()
        if updater is not None:
            updater.install(self, None)

        self.session.speed.connect(self._on_speed)
        self.session.log.connect(self.log_line)
        self.session.state.connect(self.on_state)
        self.session.power_on.connect(lambda: QTimer.singleShot(300, self.start))   # POWER after standby / firmware reset: boot the TV again
        self.session.frame.connect(self.on_frame)
        self.session.info.connect(self.on_info)

        self.fps_timer = QTimer(self)
        self.fps_timer.timeout.connect(self._fps)
        self.fps_timer.start(1000)

        m3.on_theme_changed(self._theme_changed)
        QApplication.instance().installEventFilter(self)
        self.apply_settings_to_ui()
        self.on_state('idle')
        self._theme_changed()

    # ------------------------------------------------------------------ navigation & shell
    def _build_rail_header(self):
        self.btn_rail_power = button('', 'fab', 'power', 'Start / stop the TV (F5)')
        self.btn_rail_power.setFixedSize(56, 56)
        self.btn_rail_power.setStyleSheet('padding: 0;')
        self.btn_rail_power.clicked.connect(lambda: self.session.stop() if self.session.running() else self.start())
        self.rail.top.addWidget(self.btn_rail_power, 0, Qt.AlignHCenter)

    def show_page(self, i):
        self.stack.setCurrentIndex(i)
        if self.PAGES[i] == 'flags':
            self.refresh_flags_ui()

    def go(self, name):
        self.rail.set_current(self.PAGES.index(name))

    def _page(self, title, subtitle='', trailing=None):
        """A scrollable page with an M3 large title; returns (scroll area, content layout)."""
        host = QWidget()
        lay = QVBoxLayout(host)
        lay.setContentsMargins(32, 24, 32, 32)
        lay.setSpacing(16)
        head = QHBoxLayout()
        col = QVBoxLayout()
        col.setSpacing(4)
        col.addWidget(label(title, 'display'))
        if subtitle:
            col.addWidget(label(subtitle, 'supporting', wrap=True))
        head.addLayout(col, 1)
        if trailing is not None:
            head.addWidget(trailing, 0, Qt.AlignBottom)
        lay.addLayout(head)
        return m3.scroll_page(host), lay

    def _theme_changed(self):
        dark = m3.is_dark()
        m3.set_button_icon(self.btn_theme, 'light' if dark else 'dark')
        self.btn_theme.setToolTip('Theme: %s (click to change)' % {'system': 'follow Windows', 'dark': 'dark', 'light': 'light'}.get(
            self.settings.theme, 'follow Windows'))
        if hasattr(self, 'list_flags') and self.list_flags.count():
            self.refresh_flags_ui()
        self._set_state_chip(getattr(self, '_last_state', 'idle'))

    def cycle_theme(self):
        order = ['system', 'dark', 'light']
        cur = self.settings.theme if self.settings.theme in order else 'system'
        self.set_theme(order[(order.index(cur) + 1) % 3])
        self.snackbar.show_message('Theme: %s' % {'system': 'follows Windows', 'dark': 'dark', 'light': 'light'}[self.settings.theme], ms=1800)

    def set_theme(self, mode):
        self.settings.theme = mode
        if hasattr(self, 'seg_theme'):
            for b in self.seg_theme.buttons():
                b.setChecked(b.property('mode') == mode)
        m3.apply(QApplication.instance(), mode)

    # ------------------------------------------------------------------ TV page
    def _build_tv_page(self):
        page = QWidget()
        page.setObjectName('page')
        v = QVBoxLayout(page)
        v.setContentsMargins(24, 12, 24, 16)
        v.setSpacing(12)
        self.tv_page_layout = v

        # top app bar
        bar_w = QWidget()
        bar = QHBoxLayout(bar_w)
        bar.setContentsMargins(0, 0, 0, 0)
        bar.setSpacing(8)
        titles = QVBoxLayout()
        titles.setSpacing(0)
        self.lbl_tv_title = label('Manta LCD4214', 'headline')
        self.lbl_tv_sub = label('', 'supporting')
        titles.addWidget(self.lbl_tv_title)
        titles.addWidget(self.lbl_tv_sub)
        bar.addLayout(titles, 1)

        self.btn_start = button('Start', 'filled', 'play', 'Turn the TV on (F5)')
        self.btn_start.clicked.connect(self.start)
        self.btn_pause = button('Pause', '', 'pause', 'Pause / resume emulation (Ctrl+P)')
        self.btn_pause.setCheckable(True)
        self.btn_pause.toggled.connect(self.toggle_pause)
        self.btn_restart = button('Restart', '', 'restart', 'Stop and start again (Ctrl+F5)')
        self.btn_restart.clicked.connect(self.restart)
        self.btn_stop = button('Stop', 'danger', 'stop', 'Turn the TV off (Shift+F5)')
        self.btn_stop.clicked.connect(self.session.stop)
        for b in (self.btn_start, self.btn_pause, self.btn_restart, self.btn_stop):
            bar.addWidget(b)
        bar.addSpacing(8)
        b = button('', 'icon', 'camera', 'Save screenshot (Ctrl+S)')
        b.clicked.connect(self.save_picture)
        bar.addWidget(b)
        b = button('', 'icon', 'fullscreen', 'Full screen (F11)')
        b.clicked.connect(self.toggle_fullscreen)
        bar.addWidget(b)
        self.btn_remote_sheet = button('', 'icon', 'remote', 'Show / hide the remote')
        self.btn_remote_sheet.setCheckable(True)
        self.btn_remote_sheet.setChecked(True)
        self.btn_remote_sheet.toggled.connect(self._toggle_remote_sheet)
        bar.addWidget(self.btn_remote_sheet)
        self.btn_more = button('', 'icon', 'more', 'More')
        bar.addWidget(self.btn_more)
        v.addWidget(bar_w)

        # picture + remote side sheet
        body = QHBoxLayout()
        body.setSpacing(16)
        body.addWidget(self.display, 1)
        self.side_panel = self._build_side_panel()
        body.addWidget(self.side_panel)
        self.remote_sheet = self._build_remote_sheet()
        body.addWidget(self.remote_sheet)
        v.addLayout(body, 1)

        # status chips + view options
        st_w = QWidget()
        st = QHBoxLayout(st_w)
        st.setContentsMargins(0, 0, 0, 0)
        st.setSpacing(8)
        self.state_label = QLabel('Idle')
        self.state_label.setObjectName('statusChip')
        self.fps_label = label('', 'statusChip')
        self.speed_label = label('', 'statusChip')
        self.frame_label = label('', 'supporting')
        self.frame_label.setSizePolicy(QSizePolicy.Ignored, QSizePolicy.Preferred)
        st.addWidget(self.state_label)
        st.addWidget(self.fps_label)
        st.addWidget(self.speed_label)
        st.addWidget(self.frame_label, 1)
        self.cb_scale = QComboBox()
        for lbl, val in (('Fit', 'fit'), ('Integer scale', 'integer'), ('Stretch', 'stretch')):
            self.cb_scale.addItem(lbl, val)
        self.cb_scale.setToolTip('How the picture is scaled')
        self.cb_scale.currentIndexChanged.connect(self._scale)
        self.chk_smooth = QPushButton('Smooth')
        self.chk_smooth.setObjectName('chip')
        self.chk_smooth.setCheckable(True)
        self.chk_smooth.setChecked(True)
        self.chk_smooth.setToolTip('Smooth (bilinear) scaling')
        self.chk_smooth.setCursor(Qt.PointingHandCursor)
        self.chk_smooth.toggled.connect(self._smooth)
        st.addWidget(self.chk_smooth)
        st.addWidget(self.cb_scale)
        v.addWidget(st_w)
        self._tv_chrome = (bar_w, st_w)
        return page

    def _build_side_panel(self):
        """The buttons on the side of the TV (local keypad). They go through the TV's own keypad ADC, not the IR receiver."""
        strip = QFrame()
        strip.setObjectName('sheet')
        strip.setFixedWidth(76)
        strip.setToolTip('Buttons on the side of the TV: read by the firmware through its keypad ADC (EXPLORATORY ladder voltage). '
                         'A press is held for a moment, like a finger on the button, so expect a short delay.')
        lay = QVBoxLayout(strip)
        lay.setContentsMargins(8, 14, 8, 14)
        lay.setSpacing(8)
        cap = label('Side', 'supporting')
        cap.setAlignment(Qt.AlignHCenter)
        lay.addWidget(cap)
        lay.addStretch(1)
        for fn, text, tip in PANEL_KEYS:
            b = button(text, 'chip', tip=tip)
            b.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)
            b.clicked.connect(lambda _=False, f=fn: self.session.send_key(f))
            lay.addWidget(b)
        lay.addStretch(1)
        return strip

    def _build_remote_sheet(self):
        sheet = QFrame()
        sheet.setObjectName('sheet')
        sheet.setFixedWidth(300)
        lay = QVBoxLayout(sheet)
        lay.setContentsMargins(16, 14, 16, 14)
        lay.setSpacing(10)
        head = QHBoxLayout()
        head.addWidget(label('Remote', 'title'), 1)
        lay.addLayout(head)

        seg = QHBoxLayout()
        seg.setSpacing(0)
        self.btn_keys = button('Keyboard', 'segmentLeft', 'keyboard', 'The computer keyboard drives the remote')
        self.btn_mouse = button('Mouse', 'segmentRight', 'mouse', 'Click the keys on the remote')
        for b in (self.btn_keys, self.btn_mouse):
            b.setCheckable(True)
            b.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)
            seg.addWidget(b)
        self.btn_keys.clicked.connect(lambda: self.set_remote_mode('keys'))
        self.btn_mouse.clicked.connect(lambda: self.set_remote_mode('mouse'))
        lay.addLayout(seg)

        self.remote = RemoteWidget(self.keymap_fns)
        self.remote.keyPressed.connect(self.remote_key)
        lay.addWidget(self.remote, 1)

        self.lbl_remote = label('', 'supporting', wrap=True)
        lay.addWidget(self.lbl_remote)

        self.mstar_pages_widget = QWidget()
        row = QHBoxLayout(self.mstar_pages_widget)
        row.setContentsMargins(0, 0, 0, 0)
        row.setSpacing(6)
        for text, fn, tip in (('OSK', 'OSK', 'On-screen keyboard (K)'), ('Net', 'NET', 'Network page (N)'), ('Web', 'BROWSER', 'Browser (B)')):
            b = button(text, 'chip', tip=tip)
            b.clicked.connect(lambda _=False, f=fn: self.remote_key(f))
            row.addWidget(b)
        row.addStretch(1)
        lay.addWidget(self.mstar_pages_widget)
        return sheet

    def _toggle_remote_sheet(self, on):
        self.remote_sheet.setVisible(on)
        self.settings.show_remote = on

    # ------------------------------------------------------------------ Inputs page
    def _build_inputs_page(self):
        host = QWidget()
        lay = QHBoxLayout(host)
        lay.setContentsMargins(32, 24, 24, 24)
        lay.setSpacing(24)

        left = QVBoxLayout()
        left.setSpacing(12)
        left.addWidget(label('Inputs', 'display'))
        left.addWidget(label('Plug signals into the emulated TV while it runs, then pick the source on the TV (SOURCE key or the buttons on the right). '
                             'Every signal model here is EXPLORATORY: generated by the emulator, not captured from real hardware.', 'supporting', wrap=True))
        left.addWidget(self.inputs_panel, 1)
        lay.addLayout(left, 1)

        right = QVBoxLayout()
        right.setSpacing(12)
        prev = Card('Live picture', kind='cardOutlined', icon_name='tv')
        self.preview.setFixedHeight(190)
        prev.body.addWidget(self.preview)
        right.addWidget(prev)

        src = Card('Switch source', 'Plug a signal in first, then switch: the TV shows NO SIGNAL (blue) on a source with nothing plugged.',
                   icon_name='input')
        grid = QGridLayout()
        grid.setSpacing(8)
        self.source_buttons = []
        for i, (text, idx, raw) in enumerate(SOURCES):
            b = button(text, 'chip', tip=self._source_route(text, idx, raw))
            b.clicked.connect(lambda _=False, t=text, n=idx, r=raw: self.switch_source(t, n, r))
            grid.addWidget(b, i // 3, i % 3)
            self.source_buttons.append(b)
        b = button('Source list', '', 'input', 'Press SOURCE: the firmware\'s own input list')
        b.clicked.connect(lambda: self.remote_key('SOURCE'))
        grid.addWidget(b, 4, 0, 1, 3)
        src.body.addLayout(grid)
        self.lbl_switch = label('', 'supporting', wrap=True)
        src.body.addWidget(self.lbl_switch)
        right.addWidget(src)
        right.addStretch(1)
        wrap = QWidget()
        wrap.setLayout(right)
        wrap.setFixedWidth(360)
        lay.addWidget(wrap)
        return m3.scroll_page(host)

    def _build_inputs_panel(self):
        tabs = QTabWidget()
        tabs.setDocumentMode(True)
        tabs.setIconSize(QSize(18, 18))
        self._input_tab_icons = []

        def add_tab(w, icon_name, text):
            tabs.addTab(w, text)
            self._input_tab_icons.append((tabs.count() - 1, icon_name))

        def tab_page():
            w = QWidget()
            w.setObjectName('page')
            v = QVBoxLayout(w)
            v.setContentsMargins(0, 16, 0, 0)
            v.setSpacing(12)
            return w, v

        def exp_pill():
            return label('EXPLORATORY', 'pill_exp')

        # 1. USB stick
        usb_w, ul = tab_page()
        c = Card('Virtual USB stick', 'Pick files or a folder and plug it in. Then SOURCE → USB (media) or Software Update on the TV. '
                 'A folder goes in as a 2 GiB stick: what the TV writes (REC recordings in _MSTPVR) is copied back into it on Eject.',
                 icon_name='usb', trailing=exp_pill())
        btns = QHBoxLayout()
        btns.setSpacing(8)
        b_files = button('Choose files…', '', 'file')
        b_files.clicked.connect(self._usb_choose_files)
        b_dir = button('Choose folder…', '', 'folder')
        b_dir.clicked.connect(self._usb_choose_folder)
        b_clear = button('Clear', 'text')
        b_clear.clicked.connect(self._usb_clear)
        self.btn_usb_plug = button('Plug in', 'filled', 'usb')
        self.btn_usb_plug.clicked.connect(self._usb_plug_in)
        self.btn_usb_eject = button('Eject', '', 'usb')
        self.btn_usb_eject.clicked.connect(self._usb_eject)
        for b in (b_files, b_dir, b_clear):
            btns.addWidget(b)
        btns.addStretch(1)
        btns.addWidget(self.btn_usb_eject)
        btns.addWidget(self.btn_usb_plug)
        c.body.addLayout(btns)
        self.chk_usb_merge = Switch('Prepare MERGE.BIN for Software Update',
                                    'A plain 8 MB dump called MERGE.BIN is cut to 0x7E0000 and gets the BDMA CRC32 appended')
        self.chk_usb_merge.setChecked(True)
        c.body.addWidget(self.chk_usb_merge)
        self.lbl_usb_status = label('No files selected yet.', 'supporting', wrap=True)
        c.body.addWidget(self.lbl_usb_status)
        ul.addWidget(c)
        ul.addStretch(1)
        add_tab(usb_w, 'usb', 'USB')

        # 2. HDMI 1
        hdmi_w, hl = tab_page()
        c = Card('HDMI 1', 'Generated HDMI/DVI timing on port 1, hot-plugged live. Switch the TV to HDMI 1 to see it.', icon_name='hdmi',
                 trailing=exp_pill())
        self.cb_hdmi_mode = QComboBox()
        for lbl, code in HDMI_MODES:
            self.cb_hdmi_mode.addItem(lbl, code)
        self.cb_hdmi_mode.setCurrentIndex(1)
        c.body.addWidget(FormRow('Signal', self.cb_hdmi_mode))
        self.ed_hdmi_pic = QLineEdit()
        self.ed_hdmi_pic.setPlaceholderText('Built-in test picture (or pick .bmp / .png / .jpg)')
        c.body.addWidget(FormRow('Picture', self._path_row(self.ed_hdmi_pic, self._hdmi_browse_pic)))
        act = QHBoxLayout()
        self.lbl_hdmi_status = label('Start the TV, then Apply to hot-plug the signal.', 'supporting', wrap=True)
        act.addWidget(self.lbl_hdmi_status, 1)
        b_happly = button('Apply', 'filled', 'check')
        b_happly.clicked.connect(self._hdmi_apply)
        act.addWidget(b_happly)
        c.body.addLayout(act)
        hl.addWidget(c)
        hl.addStretch(1)
        add_tab(hdmi_w, 'hdmi', 'HDMI')

        # 3. Line inputs (HDMI 2, AV, S-Video, SCART, YPbPr, VGA)
        line_w, ll = tab_page()
        c = Card('Line inputs', 'Plug a generated signal into any other connector. Several can be plugged at once; only the selected source shows. '
                 'The picture is shared with HDMI 1 (one input picture in the emulator), except HDMI 2 which has its own.',
                 icon_name='input', trailing=exp_pill())
        for i, (sid, text, kind, has_mode, plug, unplug) in enumerate(LINE_INPUTS):
            if i:
                c.body.addWidget(m3.divider())
            row = QHBoxLayout()
            row.setSpacing(12)
            col = QVBoxLayout()
            col.setSpacing(0)
            col.addWidget(label(text, 'titleSmall'))
            col.addWidget(label(kind, 'supporting'))
            hold = QWidget()
            hold.setLayout(col)
            hold.setFixedWidth(150)
            row.addWidget(hold)
            mode = None
            if has_mode:
                mode = QComboBox()
                for lbl, code in HDMI_MODES[1:]:
                    mode.addItem(lbl, code)
                mode.setFixedWidth(220)
                row.addWidget(mode)
            pic = QLineEdit()
            pic.setPlaceholderText('Built-in picture')
            row.addLayout(self._path_row(pic, lambda _=False, e=pic: self._browse_picture_into(e)), 1)
            sw = Switch('')
            sw.setFixedWidth(60)
            sw.setToolTip('Plugged in')
            sw.toggled.connect(lambda on, s=sid: self._line_toggle(s, on))
            row.addWidget(sw)
            self.line_rows[sid] = (mode, pic, sw, plug, unplug, text)
            c.body.addLayout(row)
        self.lbl_line_status = label('Toggle a connector to plug or unplug it (the TV must be running).', 'supporting', wrap=True)
        c.body.addWidget(self.lbl_line_status)
        ll.addWidget(c)
        ll.addStretch(1)
        add_tab(line_w, 'input', 'Line inputs')

        # 4. Sound per source
        snd_w, sl = tab_page()
        c = Card('Sound', 'What each source sounds like: a WAV/MP3 file in a loop, or a 1 kHz test tone. It plays only while the TV itself selects '
                 'that source, has a signal and is not muted, so the firmware\'s own mute and NO SIGNAL decisions are what you hear. '
                 'Volume, balance and sound modes of the TV are not applied.', icon_name='volume', trailing=exp_pill())
        for i, (sid, text, note) in enumerate(SOUND_SOURCES):
            if i:
                c.body.addWidget(m3.divider())
            row = QHBoxLayout()
            row.setSpacing(12)
            col = QVBoxLayout()
            col.setSpacing(0)
            col.addWidget(label(text, 'titleSmall'))
            col.addWidget(label(note, 'supporting', wrap=True))
            hold = QWidget()
            hold.setLayout(col)
            hold.setFixedWidth(220)
            row.addWidget(hold)
            ed = QLineEdit()
            ed.setPlaceholderText('1 kHz test tone (or pick a .wav / .mp3)')
            ed.editingFinished.connect(self._sound_paths_changed)
            row.addLayout(self._path_row(ed, lambda _=False, e=ed: self._browse_sound_into(e), clear=True), 1)
            sw = Switch('')
            sw.setFixedWidth(60)
            sw.setToolTip('Sound on')
            sw.toggled.connect(lambda on, s_=sid: self._sound_toggle(s_, on))
            row.addWidget(sw)
            self.sound_rows[sid] = (ed, sw, text)
            c.body.addLayout(row)
        self.lbl_sound_status = label('Turn a source\'s sound on while the TV runs. Sound on this PC can be switched off under Machine → Sound.',
                                      'supporting', wrap=True)
        c.body.addWidget(self.lbl_sound_status)
        sl.addWidget(c)
        sl.addStretch(1)
        add_tab(snd_w, 'volume', 'Sound')

        # 5. Antenna (ATV)
        atv_w, al = tab_page()
        self.atv_stations = []   # list of {'mhz': float, 'level': int, 'pic': str}
        c = Card('Antenna (analogue)', 'Generated PAL stations on the RF input. Add one or more, Apply, then auto-tune in Menu → Channel.',
                 icon_name='antenna', trailing=exp_pill())
        self.cb_atv_ch = QComboBox()
        for lbl, mhz in [
            ('VHF E5 (175.25 MHz)', 175.25), ('VHF E6 (182.25 MHz)', 182.25),
            ('VHF E7 (189.25 MHz)', 189.25), ('VHF E8 (196.25 MHz)', 196.25),
            ('VHF E9 (203.25 MHz)', 203.25), ('VHF E10 (210.25 MHz)', 210.25),
            ('VHF E11 (217.25 MHz)', 217.25), ('UHF 21 (471.25 MHz)', 471.25),
            ('UHF 30 (543.25 MHz)', 543.25), ('UHF 40 (623.25 MHz)', 623.25),
            ('UHF 50 (703.25 MHz)', 703.25),
        ]:
            self.cb_atv_ch.addItem(lbl, mhz)
        self.sp_atv_mhz = QDoubleSpinBox()
        self.sp_atv_mhz.setRange(45.0, 862.0)
        self.sp_atv_mhz.setDecimals(2)
        self.sp_atv_mhz.setSingleStep(0.25)
        self.sp_atv_mhz.setValue(175.25)
        self.sp_atv_mhz.setSuffix(' MHz')
        self.cb_atv_ch.currentIndexChanged.connect(lambda: self.sp_atv_mhz.setValue(float(self.cb_atv_ch.currentData())))
        self.sp_atv_lvl = QSpinBox()
        self.sp_atv_lvl.setRange(0, 100)
        self.sp_atv_lvl.setSingleStep(5)
        self.sp_atv_lvl.setValue(100)
        self.sp_atv_lvl.setSuffix(' %')
        r = QHBoxLayout()
        r.setSpacing(8)
        r.addWidget(self.cb_atv_ch, 2)
        r.addWidget(self.sp_atv_mhz, 1)
        c.body.addWidget(FormRow('Channel', r))
        c.body.addWidget(FormRow('Signal level', self.sp_atv_lvl))
        self.ed_atv_pic = QLineEdit()
        self.ed_atv_pic.setPlaceholderText('Built-in test pattern (or pick .bmp / .png / .jpg)')
        c.body.addWidget(FormRow('Picture', self._path_row(self.ed_atv_pic, self._atv_browse_pic, clear=True)))
        act = QHBoxLayout()
        act.setSpacing(8)
        b_atv_add = button('Add / update', '', 'add')
        b_atv_add.clicked.connect(self._atv_add_station)
        b_atv_rem = button('Remove', 'text', 'delete')
        b_atv_rem.clicked.connect(self._atv_remove_station)
        b_atv_unplug = button('Unplug antenna', 'outlined')
        b_atv_unplug.clicked.connect(self._atv_unplug)
        b_atv_apply = button('Apply', 'filled', 'check')
        b_atv_apply.clicked.connect(lambda: self._atv_apply(True))
        for b in (b_atv_add, b_atv_rem, b_atv_unplug):
            act.addWidget(b)
        act.addStretch(1)
        act.addWidget(b_atv_apply)
        c.body.addLayout(act)
        c.body.addWidget(label('Stations', 'label'))
        self.list_atv = QListWidget()
        self.list_atv.setMinimumHeight(90)
        self.list_atv.setMaximumHeight(160)
        self.list_atv.currentRowChanged.connect(self._atv_select_row)
        c.body.addWidget(self.list_atv)
        self.lbl_atv_status = label('No stations yet.', 'supporting', wrap=True)
        c.body.addWidget(self.lbl_atv_status)
        al.addWidget(c)
        al.addStretch(1)
        add_tab(atv_w, 'antenna', 'Antenna')

        # 6. DTV (DVB-T)
        dtv_w, dl = tab_page()
        c = Card('Digital (DVB-T)', 'One generated multiplex with a channel name, EPG title and picture. Apply, then re-tune in Menu → Channel.',
                 icon_name='dtv', trailing=exp_pill())
        self.cb_dtv_ch = QComboBox()
        for lbl, mhz in [
            ('UHF Ch 47 (682 MHz)', 682.0), ('UHF Ch 21 (474 MHz)', 474.0),
            ('UHF Ch 25 (506 MHz)', 506.0), ('UHF Ch 32 (562 MHz)', 562.0),
            ('UHF Ch 38 (610 MHz)', 610.0), ('UHF Ch 42 (642 MHz)', 642.0),
            ('UHF Ch 50 (706 MHz)', 706.0),
        ]:
            self.cb_dtv_ch.addItem(lbl, mhz)
        self.sp_dtv_mhz = QDoubleSpinBox()
        self.sp_dtv_mhz.setRange(170.0, 862.0)
        self.sp_dtv_mhz.setDecimals(1)
        self.sp_dtv_mhz.setSingleStep(8.0)
        self.sp_dtv_mhz.setValue(682.0)
        self.sp_dtv_mhz.setSuffix(' MHz')
        self.cb_dtv_ch.currentIndexChanged.connect(lambda: self.sp_dtv_mhz.setValue(float(self.cb_dtv_ch.currentData())))
        r = QHBoxLayout()
        r.setSpacing(8)
        r.addWidget(self.cb_dtv_ch, 2)
        r.addWidget(self.sp_dtv_mhz, 1)
        c.body.addWidget(FormRow('Channel', r))
        self.ed_dtv_name = QLineEdit('Manta HD')
        self.ed_dtv_name.setPlaceholderText('Channel name (e.g. TVP 1)')
        c.body.addWidget(FormRow('Service name', self.ed_dtv_name))
        self.ed_dtv_prog = QLineEdit('Live Broadcast')
        self.ed_dtv_prog.setPlaceholderText('EPG programme title')
        c.body.addWidget(FormRow('EPG title', self.ed_dtv_prog))
        self.ed_dtv_pic = QLineEdit()
        self.ed_dtv_pic.setPlaceholderText('Decoded from the .ts (or pick .bmp / .png / .jpg)')
        c.body.addWidget(FormRow('Picture', self._path_row(self.ed_dtv_pic, self._dtv_browse_pic, clear=True)))
        self.ed_dtv_ts = QLineEdit()
        self.ed_dtv_ts.setPlaceholderText('Generated from name + EPG (or pick your own .ts)')
        c.body.addWidget(FormRow('Transport stream', self._path_row(self.ed_dtv_ts, self._dtv_browse_ts, clear=True)))
        act = QHBoxLayout()
        self.lbl_dtv_status = label('Edit the service, Apply, then re-tune in Menu → Channel.', 'supporting', wrap=True)
        act.addWidget(self.lbl_dtv_status, 1)
        b_dtv_apply = button('Apply', 'filled', 'check')
        b_dtv_apply.clicked.connect(self._dtv_apply)
        act.addWidget(b_dtv_apply)
        c.body.addLayout(act)
        dl.addWidget(c)
        dl.addStretch(1)
        add_tab(dtv_w, 'dtv', 'DTV')

        self._input_tabs = tabs
        m3.on_theme_changed(self._refresh_tab_icons)
        self._refresh_tab_icons()
        return tabs

    def _refresh_tab_icons(self):
        for i, name in self._input_tab_icons:
            self._input_tabs.setTabIcon(i, m3.icon(name, m3.S['on_surface_variant'], 18))

    def _path_row(self, edit, browse, clear=False):
        r = QHBoxLayout()
        r.setSpacing(6)
        r.addWidget(edit, 1)
        if clear:
            bc = button('', 'icon', 'close', 'Clear')
            bc.clicked.connect(edit.clear)
            r.addWidget(bc)
        b = button('Browse…', 'outlined')
        b.clicked.connect(browse)
        r.addWidget(b)
        return r

    def _browse_picture_into(self, edit):
        p, _ = QFileDialog.getOpenFileName(self, 'Input picture', str(REPO), 'Images (*.bmp *.png *.jpg *.jpeg);;All files (*)')
        if p:
            edit.setText(p)

    def _line_toggle(self, sid, on):
        mode, pic, sw, plug, unplug, text = self.line_rows[sid]
        if not self.session.running():
            if on:
                sw.blockSignals(True)
                sw.setChecked(False)
                sw.blockSignals(False)
                self.lbl_line_status.setText('Start the TV first, then plug %s.' % text)
            return
        if on:
            bmp = _ensure_bmp(pic.text().strip()).replace('\\', '/')
            fns = plug(mode.currentData() if mode is not None else '', bmp)
        else:
            fns = unplug
        for fn in fns:
            self.session.send_key(fn)
        self.lbl_line_status.setText('%s %s: %s' % (text, 'plugged' if on else 'unplugged', ', '.join(fns)))
        self.log_line('[UI] Sent ' + ', '.join(fns))

    def _browse_sound_into(self, edit):
        p, _ = QFileDialog.getOpenFileName(self, 'Source sound', str(Path.home()), 'Sound (*.wav *.mp3);;All files (*)')
        if p:
            edit.setText(p)
            self._sound_paths_changed()

    def _sound_paths_changed(self):
        self.settings.source_sounds = {sid: (ed.text().strip() or 'tone') for sid, (ed, _sw, _t) in self.sound_rows.items()
                                       if ed.text().strip()}

    def _sound_toggle(self, sid, on):
        ed, sw, text = self.sound_rows[sid]
        if not self.session.running():
            if on:
                sw.blockSignals(True)
                sw.setChecked(False)
                sw.blockSignals(False)
                self.lbl_sound_status.setText('Start the TV first, then turn on the sound of %s.' % text)
            return
        path = ed.text().strip()
        fn = 'source-sound=%s=%s' % (sid, path.replace('\\', '/') if path else 'tone') if on else 'source-sound=%s=off' % sid
        self.session.send_key(fn)
        self.lbl_sound_status.setText('%s sound %s.' % (text, ('on: ' + (Path(path).name if path else '1 kHz tone')) if on else 'off'))
        self.log_line('[UI] Sent ' + fn)

    def _reset_live_switches(self):
        """A new emulator process starts with nothing plugged: show the line-input and sound switches as off."""
        for rows in (self.line_rows.values(), self.sound_rows.values()):
            for r in rows:
                sw = r[2] if len(r) > 3 else r[1]
                sw.blockSignals(True)
                sw.setChecked(False)
                sw.blockSignals(False)

    # ------------------------------------------------------------------ Machine page
    def _build_machine_page(self):
        sa, lay = self._page('Machine', 'Which TV to emulate and how it boots. Changes apply at the next Start.')

        cols = QHBoxLayout()
        cols.setSpacing(16)
        left = QVBoxLayout()
        left.setSpacing(16)
        right = QVBoxLayout()
        right.setSpacing(16)
        cols.addLayout(left, 1)
        cols.addLayout(right, 1)
        lay.addLayout(cols)

        g = Card('Board & firmware', 'The original firmware image runs unmodified.', icon_name='tv')
        self.cb_board = QComboBox()
        for key, b in BOARDS.items():
            self.cb_board.addItem(b['label'], key)
        self.cb_board.currentIndexChanged.connect(self.board_changed)
        g.body.addWidget(FormRow('Board', self.cb_board, label_width=110))
        self.ed_fw = QLineEdit()
        self.ed_fw.setPlaceholderText('Manta LCD4214 original firmware (default)')
        self.ed_fw.editingFinished.connect(self.firmware_changed)
        g.body.addWidget(FormRow('Firmware', self._path_row(self.ed_fw, self.browse_firmware), label_width=110))
        self.lbl_fw = QLabel('')
        self.lbl_fw.setWordWrap(True)
        g.body.addWidget(self.lbl_fw)
        left.addWidget(g)

        self.grp_mstar_boot = Card('Boot & speed', icon_name='power')
        g = self.grp_mstar_boot
        self.cb_mode = QComboBox()
        self.cb_mode.addItem('Instant (saved state)', 'snapshot')
        self.cb_mode.addItem('Cold boot (from reset)', 'cold')
        self.cb_mode.currentIndexChanged.connect(self.refresh_enabled)
        g.body.addWidget(FormRow('Start', self.cb_mode, label_width=110))
        self.cb_snap = QComboBox()
        self.cb_snap.setEditable(True)
        for s in sorted((REPO / 'work' / 'checkpoints').glob('*.snap')):
            self.cb_snap.addItem(s.name, str(s))
        rr = QHBoxLayout()
        rr.setSpacing(6)
        rr.addWidget(self.cb_snap, 1)
        bs = button('Browse…', 'outlined')
        bs.clicked.connect(self.browse_snapshot)
        rr.addWidget(bs)
        g.body.addWidget(FormRow('Saved state', rr, label_width=110))
        self.cb_engine = QComboBox()
        self.cb_engine.addItem('Native (recompiled, fastest)', 'native')
        self.cb_engine.addItem('Interpreter (any firmware)', 'interpreter')
        self.cb_engine.currentIndexChanged.connect(self.refresh_enabled)
        g.body.addWidget(FormRow('Engine', self.cb_engine, label_width=110))
        self.cb_cpi = QComboBox()
        for n, speed in (
            (16, 'fastest TV clock · ~4x real-time'),
            (8, 'fast TV clock · ~2x real-time'),
            (4, '1x real-time'),
            (2, 'slow TV clock'),
            (1, 'very slow (16x slower TV clock)'),
        ):
            self.cb_cpi.addItem('%d cpi (%s)' % (n, speed), n)
        g.body.addWidget(FormRow('Clock', self.cb_cpi, label_width=110))
        self.sp_budget = QComboBox()
        for gig in (1, 2, 4, 8, 16, 32, 64, 128):
            self.sp_budget.addItem('%d G instructions' % gig, float(gig))
        self.sp_budget.addItem('Unlimited', 0.0)
        g.body.addWidget(FormRow('Run limit', self.sp_budget, label_width=110))
        self.chk_boot_logo = Switch('Boot logo', 'Hardware JPEG decoder shows the native JPD boot logo')
        self.chk_boot_logo.setChecked(True)
        g.body.addWidget(self.chk_boot_logo)
        self.lbl_stock = QLabel('')
        self.lbl_stock.setWordWrap(True)
        self.lbl_stock.hide()
        g.body.addWidget(self.lbl_stock)
        left.addWidget(g)

        self.grp_sunplus = Card('Sunplus SPHE8600', 'Options for the Sunplus boards.', icon_name='tune')
        sf = self.grp_sunplus
        self.cb_sp_lang = QComboBox()
        for lbl, code in (
            ('Flash default', -1),
            ('English (Country 1)', 1),
            ('Polish (Country 6)', 6),
            ('Russian (Country 11)', 11),
            ('German (Country 2)', 2),
            ('French (Country 3)', 3),
            ('Italian (Country 4)', 4),
            ('Spanish (Country 5)', 5),
        ):
            self.cb_sp_lang.addItem(lbl, code)
        sf.body.addWidget(FormRow('OSD language', self.cb_sp_lang, label_width=110))
        self.chk_sp_logo = Switch('Boot logo', 'Show the flash JPEG boot logo while booting')
        self.chk_sp_logo.setChecked(True)
        sf.body.addWidget(self.chk_sp_logo)
        sf.body.addWidget(label('Tip: press EXIT to close the first menu, then SOURCE for Input Select (DTV/ATV/HDMI/Media). '
                                'The live UART output streams into Log.', 'supporting', wrap=True))
        left.addWidget(self.grp_sunplus)
        left.addStretch(1)

        self.grp_mstar_disp = Card('Picture', icon_name='image')
        g = self.grp_mstar_disp
        self.cb_signal = QComboBox()
        self.cb_signal.addItem('No signal (stock TV)', 'none')
        self.cb_signal.addItem('PAL colour-bar test signal (EXPLORATORY)', 'pal-test')
        self.cb_signal.currentIndexChanged.connect(self._signal_changed)
        g.body.addWidget(FormRow('Boot ATV', self.cb_signal, label_width=110))
        self.cb_plane = QComboBox()
        for lbl, val in (
            ('Follow the TV\'s Blue Screen setting', 'setting'),
            ('Black', 'black'),
            ('Blue', 'blue'),
            ('Checker (OSD only)', 'none'),
        ):
            self.cb_plane.addItem(lbl, val)
        g.body.addWidget(FormRow('Video plane', self.cb_plane, label_width=110))
        self.cb_key = QComboBox()
        for lbl, val in (('Edge only', 'edge'), ('Off (opaque)', 'none'), ('All black', 'full')):
            self.cb_key.addItem(lbl, val)
        g.body.addWidget(FormRow('Colour key', self.cb_key, label_width=110))
        self.cb_rate = QComboBox()
        for lbl, val in (('60 fps', 'smooth'), ('30 fps', 'normal'), ('15 fps', 'economy'), ('5 fps (fastest CPU)', 'minimal')):
            self.cb_rate.addItem(lbl, val)
        g.body.addWidget(FormRow('Frame cap', self.cb_rate, label_width=110))
        self.chk_menu = Switch('Keep OSD menus open', 'EXPLORATORY: disables the menus\' own auto-exit')
        g.body.addWidget(self.chk_menu)
        right.addWidget(g)

        g = Card('Sound', 'The TV\'s sound comes out of this PC\'s default audio device.', icon_name='volume')
        self.chk_audio_out = Switch('Play sound on this PC', 'Off: the emulator runs silent (--no-audio-out)')
        self.chk_audio_out.setChecked(True)
        g.body.addWidget(self.chk_audio_out)
        g.body.addWidget(label('DTV sound (the firmware\'s own audio PID, decoded on this PC) and per-source sounds are EXPLORATORY; '
                               'set the source sounds under Inputs → Sound.', 'supporting', wrap=True))
        b = button('Source sounds…', 'text', 'volume')
        b.clicked.connect(lambda: (self.go('inputs'), self._input_tabs.setCurrentIndex(3)))
        g.body.addWidget(b, 0, Qt.AlignLeft)
        right.addWidget(g)

        g = Card('Appearance', 'How this app looks. Saved with your settings.', icon_name='dark')
        seg = QHBoxLayout()
        seg.setSpacing(0)
        self.seg_theme = QButtonGroup(self)
        for i, (mode, text) in enumerate((('system', 'Follow Windows'), ('light', 'Light'), ('dark', 'Dark'))):
            b = button(text, ('segmentLeft', 'segment', 'segmentRight')[i])
            b.setCheckable(True)
            b.setProperty('mode', mode)
            b.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)
            b.clicked.connect(lambda _=False, md=mode: self.set_theme(md))
            self.seg_theme.addButton(b)
            seg.addWidget(b)
        self.seg_theme.setExclusive(True)
        g.body.addWidget(FormRow('Theme', seg, label_width=110))
        right.addWidget(g)
        right.addStretch(1)
        return sa

    # ------------------------------------------------------------------ Flags page
    def _build_flags_page(self):
        sa, lay = self._page('Flags', 'Every command-line flag the next Start will pass to the emulator. Switch one off to remove it, or add your own.')
        c = Card()
        top = QHBoxLayout()
        top.setSpacing(8)
        self.ed_flag_filter = QLineEdit()
        self.ed_flag_filter.setObjectName('search')
        self.ed_flag_filter.setPlaceholderText('Search flags (e.g. dtv, miu, avd)')
        self.ed_flag_filter.addAction(m3.icon('search', m3.S['on_surface_variant'], 18), QLineEdit.LeadingPosition)
        self.ed_flag_filter.textChanged.connect(self._filter_flags_list)
        b_fl_refresh = button('Refresh', 'text', 'restart')
        b_fl_refresh.clicked.connect(self.refresh_flags_ui)
        top.addWidget(self.ed_flag_filter, 1)
        top.addWidget(b_fl_refresh)
        c.body.addLayout(top)
        self.lbl_flag_summary = label('', 'supporting')
        c.body.addWidget(self.lbl_flag_summary)
        self.list_flags = QListWidget()
        self.list_flags.setMinimumHeight(360)
        self.list_flags.itemChanged.connect(self._on_flag_toggled)
        c.body.addWidget(self.list_flags, 1)
        add_row = QHBoxLayout()
        add_row.setSpacing(8)
        self.ed_flag_add = QLineEdit()
        self.ed_flag_add.setPlaceholderText('Add a custom flag (e.g. --my-flag value)')
        self.ed_flag_add.returnPressed.connect(self._add_custom_flag)
        b_add = button('Add', 'filled', 'add')
        b_add.clicked.connect(self._add_custom_flag)
        add_row.addWidget(self.ed_flag_add, 1)
        add_row.addWidget(b_add)
        c.body.addLayout(add_row)
        bot = QHBoxLayout()
        b_rm = button('Remove selected', 'outlined', 'delete')
        b_rm.clicked.connect(self._remove_selected_custom_flag)
        b_rst = button('Reset all overrides', 'text')
        b_rst.clicked.connect(self._reset_flag_overrides)
        bot.addWidget(b_rm)
        bot.addWidget(b_rst)
        bot.addStretch(1)
        c.body.addLayout(bot)
        c.setSizePolicy(QSizePolicy.Preferred, QSizePolicy.Expanding)
        lay.addWidget(c, 1)
        return sa

    # ------------------------------------------------------------------ Hardware page
    def _build_hardware_page(self):
        sa, lay = self._page('Hardware', 'The emulator binary and the emulated board\'s memory and clocks. Non-stock values ignore saved states.')
        cols = QHBoxLayout()
        cols.setSpacing(16)
        left = QVBoxLayout()
        left.setSpacing(16)
        right = QVBoxLayout()
        right.setSpacing(16)
        cols.addLayout(left, 1)
        cols.addLayout(right, 1)
        lay.addLayout(cols)

        g = Card('Emulator binary', 'Picked automatically; the flags shown on Flags are filtered to what it supports.', icon_name='memory')
        emu_row = QHBoxLayout()
        emu_row.setSpacing(6)
        self.cb_emu = QComboBox()
        self.cb_emu.setEditable(True)
        for cnd in emulator_candidates():
            self.cb_emu.addItem(cnd)
        self.cb_emu.currentTextChanged.connect(self.update_binary_badge)
        b_auto = button('Auto', 'outlined')
        b_auto.clicked.connect(self._auto_pick_emulator)
        b_br = button('Browse…', 'outlined')
        b_br.clicked.connect(self._browse_emulator)
        emu_row.addWidget(self.cb_emu, 1)
        emu_row.addWidget(b_auto)
        emu_row.addWidget(b_br)
        g.body.addLayout(emu_row)
        self.lbl_emu = QLabel('')
        self.lbl_emu.setWordWrap(True)
        g.body.addWidget(self.lbl_emu)
        left.addWidget(g)

        g = Card('Performance & board flags', icon_name='flag')
        self.chk_fastjit = Switch('Fast JIT', 'EXPLORATORY: 3-5x faster interpreter on custom firmware, not strict')
        g.body.addWidget(self.chk_fastjit)
        self.cb_bringup = QComboBox()
        self.cb_bringup.addItem('Manta (clean, no Blaupunkt flags)', 'manta')
        self.cb_bringup.addItem('Blaupunkt / OKbin (exploratory BP flags)', 'blaupunkt')
        self.cb_bringup.addItem('None (raw profile only)', 'none')
        g.body.addWidget(FormRow('Bring-up flags', self.cb_bringup, label_width=120))
        self.ed_nv = QLineEdit()
        self.ed_nv.setPlaceholderText('Optional NVRAM file')
        g.body.addWidget(FormRow('NVRAM', self.ed_nv, label_width=120))
        left.addWidget(g)
        left.addStretch(1)

        g = Card('Memory & clocks', icon_name='tune')
        self.cb_ram = QComboBox()
        for mb in (0, 64, 128, 192, 256, 352):
            self.cb_ram.addItem('%d MB%s' % (128 + mb, ' (stock)' if mb == 128 else ''), mb)
        self.cb_ram.currentIndexChanged.connect(self.refresh_enabled)
        g.body.addWidget(FormRow('Total RAM', self.cb_ram, label_width=120))
        self.cb_ram0 = QComboBox()
        for mb in (2, 4, 8, 16, 32, 48, 64, 96, 128):
            self.cb_ram0.addItem('%d MB%s' % (mb, ' (stock)' if mb == 128 else ''), mb)
        self.cb_ram0.currentIndexChanged.connect(self.refresh_enabled)
        g.body.addWidget(FormRow('MIU0 bank', self.cb_ram0, label_width=120))
        self.sp_pm = QSpinBox()
        self.sp_pm.setRange(1, 4096)
        self.sp_pm.valueChanged.connect(self.refresh_enabled)
        g.body.addWidget(FormRow('PM51 divider', self.sp_pm, label_width=120))
        self.sp_or = QSpinBox()
        self.sp_or.setRange(1, 4096)
        self.sp_or.valueChanged.connect(self.refresh_enabled)
        g.body.addWidget(FormRow('OR1K divider', self.sp_or, label_width=120))
        right.addWidget(g)
        right.addStretch(1)
        return sa

    def _browse_emulator(self):
        p, _ = QFileDialog.getOpenFileName(self, 'Emulator binary', str(REPO), 'Programs (*.exe);;All files (*)')
        if p:
            self.cb_emu.setEditText(p)
            self.update_binary_badge()

    # ------------------------------------------------------------------ Log page
    def _build_log_page(self):
        page = QWidget()
        page.setObjectName('page')
        lay = QVBoxLayout(page)
        lay.setContentsMargins(32, 24, 32, 24)
        lay.setSpacing(12)
        head = QHBoxLayout()
        col = QVBoxLayout()
        col.setSpacing(4)
        col.addWidget(label('Log', 'display'))
        col.addWidget(label('Emulator output, UART and what this app sent.', 'supporting'))
        head.addLayout(col, 1)
        b = button('Copy', 'outlined', 'copy')
        b.clicked.connect(lambda: QGuiApplication.clipboard().setText(self.log.toPlainText()))
        head.addWidget(b, 0, Qt.AlignBottom)
        b = button('Save…', 'outlined', 'save')
        b.clicked.connect(self.save_log)
        head.addWidget(b, 0, Qt.AlignBottom)
        b = button('Clear', 'text', 'delete')
        b.clicked.connect(lambda: self.log.clear())
        head.addWidget(b, 0, Qt.AlignBottom)
        lay.addLayout(head)
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(5000)
        f = QFont('Cascadia Mono')
        f.setStyleHint(QFont.Monospace)
        f.setFamilies(['Cascadia Mono', 'Consolas', 'DejaVu Sans Mono', 'monospace'])
        f.setPointSize(9)
        self.log.setFont(f)
        lay.addWidget(self.log, 1)
        return page

    def save_log(self):
        p, _ = QFileDialog.getSaveFileName(self, 'Save log', 'manta-log-%s.txt' % time.strftime('%Y%m%d-%H%M%S'), 'Text (*.txt)')
        if p:
            Path(p).write_text(self.log.toPlainText(), encoding='utf-8')

    # ------------------------------------------------------------------ About page
    def _build_about_page(self):
        sa, lay = self._page('About')
        hero = QFrame()
        hero.setObjectName('hero')
        hv = QVBoxLayout(hero)
        hv.setContentsMargins(28, 24, 28, 24)
        hv.setSpacing(6)
        hv.addWidget(label('TV Firmware Emulator', 'headline'))
        hv.addWidget(label('Version %s' % VERSION, 'titleSmall'))
        hv.addWidget(label('Boots the original, unmodified firmware of Manta and related TVs (MStar MSD309, Sunplus SPHE8600) on emulated '
                           'hardware. Strict by default: unknown hardware stays unknown, and every guessed model is labelled EXPLORATORY.', '', wrap=True))
        row = QHBoxLayout()
        row.setSpacing(8)
        self.btn_update = button('Check for updates', 'filled', 'update')
        self.btn_update.clicked.connect(self.check_updates)
        self.btn_update.setEnabled(updater is not None)
        row.addWidget(self.btn_update)
        b = button('Keyboard bindings', '', 'keyboard')
        b.clicked.connect(self.show_bindings)
        row.addWidget(b)
        row.addStretch(1)
        hv.addSpacing(8)
        hv.addLayout(row)
        lay.addWidget(hero)

        c = Card('Keyboard shortcuts', icon_name='keyboard')
        grid = QGridLayout()
        grid.setHorizontalSpacing(24)
        grid.setVerticalSpacing(6)
        for i, (k, d) in enumerate((
            ('F5', 'Start'), ('Shift+F5', 'Stop'), ('Ctrl+F5', 'Restart'), ('Ctrl+P', 'Pause / resume'),
            ('F11', 'Full screen'), ('Ctrl+S', 'Save screenshot'), ('Ctrl+Shift+C', 'Copy screenshot'), ('Ctrl+O', 'Open firmware'),
            ('Ctrl+1 … 7', 'Go to a page'), ('Esc', 'EXIT on the remote (keyboard mode)'),
        )):
            grid.addWidget(label(k, 'titleSmall'), i // 2, (i % 2) * 2)
            grid.addWidget(label(d, 'supporting'), i // 2, (i % 2) * 2 + 1)
        grid.setColumnMinimumWidth(1, 220)
        grid.setColumnStretch(4, 1)
        c.body.addLayout(grid)
        lay.addWidget(c)
        c = Card('Viewport', 'GPU (QOpenGLWidget)' if _GPU_VIEWPORT else 'Software rendering (QPainter)', icon_name='tv')
        lay.addWidget(c)
        lay.addStretch(1)
        return sa

    def check_updates(self):
        if updater is not None:
            updater.check_for_updates(self)

    # ------------------------------------------------------------------ actions (shortcuts + overflow menu; no menu bar in M3)
    def _build_actions(self):
        def act(text, fn, sc=None, menu=None, checkable=False):
            a = QAction(text, self)
            if sc:
                a.setShortcut(QKeySequence(sc))
                a.setShortcutContext(Qt.ApplicationShortcut)
            a.setCheckable(checkable)
            a.triggered.connect(fn)
            self.addAction(a)
            if menu is not None:
                menu.addAction(a)
            return a

        m = QMenu(self)
        act('Open firmware image…', self.browse_firmware, 'Ctrl+O', m)
        act('Save screenshot…', self.save_picture, 'Ctrl+S', m)
        act('Copy screenshot', self.copy_picture, 'Ctrl+Shift+C', m)
        m.addSeparator()
        act('Save profile…', self.save_profile, None, m)
        act('Load profile…', self.load_profile, None, m)
        m.addSeparator()
        act('Always on top', self.toggle_on_top, None, m, checkable=True)
        act('Full screen', self.toggle_fullscreen, 'F11', m)
        m.addSeparator()
        act('Check for updates…', self.check_updates, None, m).setEnabled(updater is not None)
        act('About', lambda: self.go('about'), None, m)
        m.addSeparator()
        act('Quit', self.close, 'Ctrl+Q', m)
        self.btn_more.setMenu(m)

        act('Start', self.start, 'F5')
        act('Stop', self.session.stop, 'Shift+F5')
        act('Restart', self.restart, 'Ctrl+F5')
        act('Pause / Resume', lambda: self.btn_pause.toggle() if self.btn_pause.isEnabled() else None, 'Ctrl+P')
        for i in range(len(self.PAGES)):
            act('Page %d' % (i + 1), lambda _=False, n=i: self.rail.set_current(n), 'Ctrl+%d' % (i + 1))

    @staticmethod
    def _source_route(text, idx, raw):
        if raw is not None:
            return 'Direct source key (raw 0x%02X)' % raw
        a = min(SRC_ANCHORS, key=lambda s: abs(s[1] - idx))
        steps = idx - a[1]
        return '%s key, then SOURCE › %s ×%d › OK' % (a[0], 'DOWN' if steps > 0 else 'UP', abs(steps))

    def switch_source(self, text, idx, raw):
        """Switch the TV to a source the way a person would (see SOURCES). Only remote keys are sent; the firmware does the switching."""
        if not self.session.running():
            self.lbl_switch.setText('Start the TV first.')
            return
        if raw is not None:
            self.session.send_raw(raw)
            self.lbl_switch.setText('%s: direct source key sent.' % text)
            return
        if getattr(self, '_switching', False):
            return
        a = min(SRC_ANCHORS, key=lambda s: abs(s[1] - idx))
        steps = idx - a[1]
        keys = [(0, a[2]), (SWITCH_SETTLE, IR_SOURCE)]
        keys += [((SWITCH_LIST_OPEN if i == 0 else SWITCH_STEP), IR_DOWN if steps > 0 else IR_UP) for i in range(abs(steps))]
        keys.append((SWITCH_STEP, IR_OK))
        mips = max(1.0, getattr(self, '_last_speed', 0.0) or 20.0)     # M dispatches per second, measured
        self._switching = True
        for b in self.source_buttons:
            b.setEnabled(False)
        self.lbl_switch.setText('Switching to %s… (%s)' % (text, self._source_route(text, idx, raw)))
        t = 0.0
        for delay, k in keys:
            t += delay / (mips * 1e6) * 1000.0 * 1.25 + (60 if delay else 0)   # 25 % margin: the speed varies while the list is open
            QTimer.singleShot(int(t), lambda k=k: self.session.send_raw(k) if self.session.running() else None)

        def done():
            self._switching = False
            for b in self.source_buttons:
                b.setEnabled(True)
            self.lbl_switch.setText('%s: keys sent. If the list was still closing, press it again.' % text)
        QTimer.singleShot(int(t) + 300, done)

    def _on_speed(self, v):
        self._last_speed = v
        if not self.btn_pause.isChecked():
            self.speed_label.setText('%.1f M instr/s · ~%.0f MHz' % (v, v * self.run_cpi))
            self.speed_label.show()

    # ------------------------------------------------------------------ Live Inputs handlers
    def _usb_choose_files(self):
        files, _ = QFileDialog.getOpenFileNames(self, 'Choose files for virtual USB stick', str(REPO))
        if files:
            self.usb_files = list(files)
            self.usb_folder = None
            self._usb_refresh_label()

    def _usb_choose_folder(self):
        folder = QFileDialog.getExistingDirectory(self, 'Choose folder for virtual USB stick', str(REPO))
        if folder:
            self.usb_files = [str(p) for p in sorted(Path(folder).iterdir()) if p.is_file()]
            self.usb_folder = folder
            self._usb_refresh_label()

    def _usb_clear(self):
        self.usb_files = []
        self.usb_folder = None
        self._usb_refresh_label()

    def _usb_refresh_label(self):
        if not self.usb_files:
            self.lbl_usb_status.setText('No files selected yet.')
            return
        total = sum(Path(f).stat().st_size for f in self.usb_files if Path(f).is_file())
        names = ', '.join(Path(f).name for f in self.usb_files[:4])
        if len(self.usb_files) > 4:
            names += f' (+{len(self.usb_files) - 4} more)'
        self.lbl_usb_status.setText(f'{len(self.usb_files)} file(s), {total / (1024 * 1024):.2f} MB: {names}')

    def _usb_plug_in(self):
        folder = getattr(self, 'usb_folder', None)
        has_merge = any(Path(f).name.upper() == 'MERGE.BIN' for f in self.usb_files)
        if folder and not (has_merge and self.chk_usb_merge.isChecked()):
            # The emulator builds the stick from the folder itself (whole tree, 2 GiB, sparse) and copies new files back on Eject.
            if self.session.running():
                self.session.send_key('usb-insert=' + folder.replace('\\', '/'))
                self.lbl_usb_status.setText(f'Plugged in live: folder {folder} (new files the TV writes come back here on Eject)')
                self.log_line(f'[UI] Sent KEY usb-insert={folder}')
            else:
                self.lbl_usb_status.setText('Start the emulator first, then click Plug in.')
            return
        if not self.usb_files:
            QMessageBox.information(self, 'USB stick', 'Choose at least one file or folder first.')
            return
        try:
            img_path = build_fat32_image(self.usb_files, merge_bin_fix=self.chk_usb_merge.isChecked())
        except Exception as e:
            QMessageBox.warning(self, 'USB stick', f'Failed to build virtual USB image:\n{e}')
            return
        if self.session.running():
            self.session.send_key('usb-insert=' + img_path.replace('\\', '/'))
            self.lbl_usb_status.setText(f'Plugged in live: {Path(img_path).name} ({len(self.usb_files)} file(s))')
            self.log_line(f'[UI] Sent KEY usb-insert={img_path}')
        else:
            self.lbl_usb_status.setText(f'Built {img_path} — start the emulator first, then click Plug in.')

    def _usb_eject(self):
        if not self.session.running():
            self.lbl_usb_status.setText('The emulator is not running.')
            return
        self.session.send_key('usb-eject')
        folder = getattr(self, 'usb_folder', None)
        self.lbl_usb_status.setText('Ejected.' + (f' New files from the TV are copied into {folder}.' if folder else ''))
        self.log_line('[UI] Sent KEY usb-eject')

    def _hdmi_browse_pic(self):
        p, _ = QFileDialog.getOpenFileName(self, 'HDMI input picture', str(REPO), 'Images (*.bmp *.png *.jpg *.jpeg);;All files (*)')
        if p:
            self.ed_hdmi_pic.setText(p)

    def _hdmi_apply(self):
        mode = self.cb_hdmi_mode.currentData()
        pic = _ensure_bmp(self.ed_hdmi_pic.text().strip())
        if not self.session.running():
            self.lbl_hdmi_status.setText('Start the emulator first to apply HDMI signal live.')
            return
        self.session.send_key('input-picture=' + pic.replace('\\', '/'))
        self.session.send_key('hdmi-signal=' + mode)
        self.lbl_hdmi_status.setText(f'Applied live: hdmi-signal={mode}' + (f' ({Path(pic).name})' if pic else ''))
        self.log_line(f'[UI] Sent HDMI signal={mode}, picture={pic or "(built-in)"}')

    def _atv_browse_pic(self):
        p, _ = QFileDialog.getOpenFileName(self, 'ATV station picture', str(REPO), 'Images (*.bmp *.png *.jpg *.jpeg);;All files (*)')
        if p:
            self.ed_atv_pic.setText(p)

    def _atv_refresh_list(self):
        self.list_atv.clear()
        for st in self.atv_stations:
            pic_lbl = Path(st['pic']).name if st['pic'] else 'built-in test pattern'
            self.list_atv.addItem(f"{st['mhz']:.2f} MHz  ·  Signal {st['level']}%  ·  {pic_lbl}")

    def _atv_select_row(self, row):
        if 0 <= row < len(self.atv_stations):
            st = self.atv_stations[row]
            self.sp_atv_mhz.setValue(st['mhz'])
            self.sp_atv_lvl.setValue(st['level'])
            self.ed_atv_pic.setText(st['pic'])

    def _atv_upsert_current(self):
        mhz = round(self.sp_atv_mhz.value(), 2)
        lvl = self.sp_atv_lvl.value()
        pic = self.ed_atv_pic.text().strip()
        for st in self.atv_stations:
            if abs(st['mhz'] - mhz) < 0.05:
                st['level'] = lvl
                st['pic'] = pic
                break
        else:
            self.atv_stations.append({'mhz': mhz, 'level': lvl, 'pic': pic})
            self.atv_stations.sort(key=lambda x: x['mhz'])
        self._atv_refresh_list()

    def _atv_add_station(self):
        self._atv_upsert_current()
        if self.session.running():
            self._atv_apply(upsert=False)

    def _atv_remove_station(self):
        row = self.list_atv.currentRow()
        if 0 <= row < len(self.atv_stations):
            self.atv_stations.pop(row)
            self._atv_refresh_list()
            if self.session.running():
                self._atv_apply(upsert=False)

    def _atv_unplug(self):
        self.atv_stations.clear()
        self._atv_refresh_list()
        if self.session.running():
            self.session.send_key('atv-stations=')
            self.lbl_atv_status.setText('Antenna unplugged (0 stations).')
            self.log_line('[UI] Sent atv-stations= (unplugged)')

    def _atv_apply(self, upsert=True):
        if upsert:
            self._atv_upsert_current()
        if not self.atv_stations:
            if self.session.running():
                self.session.send_key('atv-stations=')
                self.lbl_atv_status.setText('Antenna unplugged (0 stations).')
            return
        parts = []
        for st in self.atv_stations:
            bmp = _ensure_bmp(st['pic']) if st['pic'] else ''
            lvl = st['level'] / 100.0
            if bmp:
                parts.append(f"{st['mhz']:.2f}={bmp.replace(chr(92), '/')}@{lvl:.2f}")
            else:
                parts.append(f"{st['mhz']:.2f}@{lvl:.2f}")
        spec = ','.join(parts)
        if not self.session.running():
            self.lbl_atv_status.setText(f'Ready ({len(self.atv_stations)} station(s)) — start the emulator, then click Apply ATV.')
            return
        self.session.send_key('atv-stations=' + spec)
        self.lbl_atv_status.setText(f'Applied live: {len(self.atv_stations)} station(s) (' + ', '.join(f"{s['mhz']:.2f} MHz" for s in self.atv_stations) + ')')
        self.log_line(f'[UI] Sent atv-stations={spec}')

    def _dtv_browse_ts(self):
        p, _ = QFileDialog.getOpenFileName(self, 'DVB-T transport stream (.ts)', str(PKG / 'configs' / 'dtv'), 'MPEG-TS (*.ts);;All files (*)')
        if p:
            self.ed_dtv_ts.setText(p)

    def _dtv_browse_pic(self):
        p, _ = QFileDialog.getOpenFileName(self, 'DTV video picture', str(REPO), 'Images (*.bmp *.png *.jpg *.jpeg);;All files (*)')
        if p:
            self.ed_dtv_pic.setText(p)

    def _dtv_build_custom_ts(self, name, prog):
        import datetime
        tools_dir = str(PKG / 'tools')
        if tools_dir not in sys.path:
            sys.path.insert(0, tools_dir)
        import make_dtv_ts
        now = datetime.datetime.now().replace(second=0, microsecond=0)
        start = now.replace(minute=0)
        nxt = start + datetime.timedelta(hours=1)
        default_av = PKG / 'configs' / 'dtv' / 'example-mux.ts'
        cfg = {
            'network': 'Manta',
            'tsid': 1,
            'onid': 0x20FA,
            'utc': now.strftime('%Y-%m-%dT%H:%M:%S'),
            'services': [{
                'id': 1,
                'name': (name or 'Manta HD')[:24],
                'provider': 'Manta',
                'lcn': 1,
                'events': [
                    {'title': (prog or 'Live Broadcast')[:60], 'text': prog or 'Live', 'start': start.strftime('%Y-%m-%dT%H:%M:%S'), 'minutes': 60},
                    {'title': 'Up Next', 'text': 'Next programme', 'start': nxt.strftime('%Y-%m-%dT%H:%M:%S'), 'minutes': 60},
                ],
            }],
        }
        if default_av.is_file():
            cfg['av'] = str(default_av)
        out = Path(tempfile.gettempdir()) / f'manta_dtv_custom_{os.getpid()}.ts'
        out.write_bytes(make_dtv_ts.build(cfg))
        return str(out)

    def _dtv_apply(self):
        ts = self.ed_dtv_ts.text().strip()
        mhz = self.sp_dtv_mhz.value()
        name = self.ed_dtv_name.text().strip() or 'Manta HD'
        prog = self.ed_dtv_prog.text().strip() or 'Live Broadcast'
        pic = _ensure_bmp(self.ed_dtv_pic.text().strip())
        if ts:
            if not Path(ts).is_file():
                QMessageBox.warning(self, 'DTV', 'Selected .ts transport stream file does not exist.')
                return
            ts_label = Path(ts).name
        else:
            try:
                ts = self._dtv_build_custom_ts(name, prog)
                ts_label = f'{name} ({prog})'
            except Exception as e:
                QMessageBox.warning(self, 'DTV', f'Failed to generate custom DVB-T stream:\n{e}')
                return
        if not self.session.running():
            self.lbl_dtv_status.setText(f'Ready ({mhz:g} MHz · {ts_label}) — start the emulator, then click Apply DTV.')
            return
        self.session.send_key('input-picture=' + pic.replace('\\', '/'))
        spec = f'{mhz:g}|8|{ts.replace(chr(92), "/")}'
        self.session.send_key('dtv-stations=' + spec)
        pic_note = f' · {Path(pic).name}' if pic else ''
        self.lbl_dtv_status.setText(f'Applied live: {mhz:g} MHz · {ts_label}{pic_note}')
        self.log_line(f'[UI] Sent input-picture={pic or "(built-in)"}, dtv-stations={spec}')

    # ------------------------------------------------------------------ Flags Tab logic (Add & Remove!)
    def refresh_flags_ui(self):
        st = self.collect_settings()
        _, raw_args = build_command(st, 'MantaFrame_preview', apply_user_removals=False)
        pairs = group_args(raw_args)
        disabled = set(st.disabled_flags or ())
        customs = list(st.custom_flags or ())

        self._flag_refreshing = True
        self.list_flags.clear()

        for flag, val in pairs:
            key = flag_key(flag, val)
            item = QListWidgetItem(key)
            item.setFlags(item.flags() | Qt.ItemIsUserCheckable)
            is_off = (flag in disabled) or (key in disabled)
            item.setCheckState(Qt.Unchecked if is_off else Qt.Checked)
            item.setData(Qt.UserRole, ('base', key))
            if is_off:
                item.setForeground(m3.alpha_hex(m3.S['on_surface'], 0.38))
            self.list_flags.addItem(item)

        for entry in customs:
            item = QListWidgetItem('[custom] ' + entry)
            item.setFlags(item.flags() | Qt.ItemIsUserCheckable)
            item.setCheckState(Qt.Checked)
            item.setForeground(QColor(m3.S['primary']))
            item.setData(Qt.UserRole, ('custom', entry))
            self.list_flags.addItem(item)

        self._flag_refreshing = False
        self._filter_flags_list(self.ed_flag_filter.text())
        active_n = sum(1 for f, v in pairs if f not in disabled and flag_key(f, v) not in disabled) + len(customs)
        self.lbl_flag_summary.setText(
            f'Uncheck any flag to REMOVE it · Active: {active_n} · Removed: {len(disabled)} · Custom: {len(customs)}'
        )

    def _filter_flags_list(self, text: str):
        q = text.strip().lower()
        for i in range(self.list_flags.count()):
            it = self.list_flags.item(i)
            it.setHidden(bool(q) and q not in it.text().lower())

    def _on_flag_toggled(self, item: QListWidgetItem):
        if self._flag_refreshing:
            return
        kind, key = item.data(Qt.UserRole)
        checked = item.checkState() == Qt.Checked
        if kind == 'base':
            dis = set(self.settings.disabled_flags or ())
            if checked:
                dis.discard(key)
                dis.discard(key.split()[0])
                item.setForeground(QColor(m3.S['on_surface']))
            else:
                dis.add(key)
                item.setForeground(m3.alpha_hex(m3.S['on_surface'], 0.38))
            self.settings.disabled_flags = sorted(dis)
        elif kind == 'custom' and not checked:
            self.settings.custom_flags = [c for c in (self.settings.custom_flags or []) if c != key]
            self.refresh_flags_ui()
            return
        self.lbl_flag_summary.setText(
            f'Uncheck any flag to REMOVE it · Removed: {len(self.settings.disabled_flags)} · Custom: {len(self.settings.custom_flags)}'
        )

    def _add_custom_flag(self):
        txt = self.ed_flag_add.text().strip()
        if not txt:
            return
        if txt not in self.settings.custom_flags:
            self.settings.custom_flags.append(txt)
        self.ed_flag_add.clear()
        self.refresh_flags_ui()

    def _remove_selected_custom_flag(self):
        it = self.list_flags.currentItem()
        if not it:
            return
        kind, key = it.data(Qt.UserRole)
        if kind == 'custom':
            self.settings.custom_flags = [c for c in self.settings.custom_flags if c != key]
        else:
            dis = set(self.settings.disabled_flags or ())
            dis.add(key)
            self.settings.disabled_flags = sorted(dis)
        self.refresh_flags_ui()

    def _reset_flag_overrides(self):
        self.settings.disabled_flags = []
        self.settings.custom_flags = []
        self.refresh_flags_ui()

    # ------------------------------------------------------------------ settings <-> UI
    def _auto_pick_emulator(self):
        best = best_emulator('')
        if best:
            self.cb_emu.setEditText(best)
            self.update_binary_badge()

    def update_binary_badge(self):
        exe = self.cb_emu.currentText().strip()
        if not exe or not Path(exe).is_file():
            _set_badge(self.lbl_emu, 'bad', 'Binary not found — click Auto')
            return
        caps = binary_capabilities(exe)
        has_dtv = '--exploratory-dtv-demod' in caps
        has_nat = '--native-cpu' in caps
        has_shm = '--frontend-shm' in caps
        if has_shm and has_nat and has_dtv:
            _set_badge(self.lbl_emu, 'good', 'Synced: Native CPU + DTV + Live SHM')
        elif has_shm:
            missing = [n for n, ok in (('Native CPU', has_nat), ('DTV', has_dtv)) if not ok]
            _set_badge(self.lbl_emu, 'warn', 'Compatible (auto-filters: %s)' % ', '.join(missing))
        else:
            _set_badge(self.lbl_emu, 'bad', 'Unsupported binary (missing --frontend-shm)')

    def _signal_changed(self):
        sig = self.cb_signal.currentData()
        self.settings.analog_input = sig
        if self.settings.board == 'manta':
            snap = default_snapshot(self.settings)
            i = self.cb_snap.findData(snap)
            if i >= 0:
                self.cb_snap.setCurrentIndex(i)

    def board_changed(self, _index=None):
        new = self.cb_board.currentData()
        s = self.settings
        if new is None or new == s.board:
            return
        old = s.board
        s.board = old
        self.cb_board.blockSignals(True)
        self._set_combo(self.cb_board, old)
        self.collect_settings()
        self.cb_board.blockSignals(False)
        s.board_state[old] = {k: getattr(s, k) for k in self.BOARD_KEYS}
        s.board = new
        values = s.board_state.get(new) or board_preset(new)
        for k, v in values.items():
            setattr(s, k, v)
        self.keymap_fns = load_keymap_functions(new)
        self.remote.set_mapped(self.keymap_fns)
        self.apply_settings_to_ui()
        self._update_remote_label()
        self._update_titles()

    def apply_settings_to_ui(self):
        s = self.settings
        self.cb_board.blockSignals(True)
        self._set_combo(self.cb_board, s.board)
        self.cb_board.blockSignals(False)
        self.ed_fw.setText(s.firmware)
        self._set_combo(self.cb_mode, s.start_mode)
        snap = s.snapshot or default_snapshot(s)
        i = self.cb_snap.findData(snap)
        if i >= 0:
            self.cb_snap.setCurrentIndex(i)
        else:
            self.cb_snap.setEditText(snap)
        self._set_combo(self.cb_engine, s.engine)
        self._set_combo(self.cb_cpi, s.cpi)
        self._set_combo(self.cb_ram, s.miu1_mb)
        self._set_combo(self.cb_ram0, s.miu0_mb)
        self.sp_pm.setValue(s.pm51_divider)
        self.sp_or.setValue(s.or1k_divider)
        want = s.budget_billions
        best = min(
            range(self.sp_budget.count()),
            key=lambda idx: (
                abs(self.sp_budget.itemData(idx) - want)
                if want > 0 and self.sp_budget.itemData(idx) > 0
                else (0 if want <= 0 and self.sp_budget.itemData(idx) == 0 else 1e9)
            ),
        )
        self.sp_budget.setCurrentIndex(best)
        self.cb_signal.blockSignals(True)
        self._set_combo(self.cb_signal, s.analog_input)
        self.cb_signal.blockSignals(False)
        self._set_combo(self.cb_plane, s.video_plane)
        self._set_combo(self.cb_key, s.colour_key)
        self._set_combo(self.cb_rate, s.frame_rate)
        self.chk_menu.setChecked(s.menu_stays_open)
        self.chk_boot_logo.setChecked(s.boot_logo)
        self.chk_sp_logo.setChecked(s.boot_logo)
        self._set_combo(self.cb_sp_lang, s.sunplus_country)
        self._set_combo(self.cb_bringup, s.bringup_profile or 'manta')
        self.chk_fastjit.setChecked(s.fast_jit)
        self.cb_emu.setEditText(best_emulator(s.emulator))
        self.ed_nv.setText(s.nvram)
        self.chk_smooth.setChecked(s.interpolate)
        self._set_combo(self.cb_scale, s.scale_mode)
        self.set_remote_mode(s.remote_mode)
        self.btn_remote_sheet.setChecked(s.show_remote)
        self.chk_audio_out.setChecked(s.audio_out)
        for sid, (ed, _sw, _t) in self.sound_rows.items():
            v = (s.source_sounds or {}).get(sid, '')
            ed.setText('' if v == 'tone' else v)
        for b in self.seg_theme.buttons():
            b.setChecked(b.property('mode') == s.theme)
        self.update_binary_badge()
        self.firmware_changed()

    @staticmethod
    def _set_combo(cb, data):
        i = cb.findData(data)
        if i >= 0:
            cb.setCurrentIndex(i)

    def collect_settings(self):
        s = self.settings
        s.firmware = self.ed_fw.text().strip()
        s.start_mode = self.cb_mode.currentData()
        sd = self.cb_snap.currentData()
        s.snapshot = (
            self.cb_snap.currentText()
            if self.cb_snap.currentText() != self.cb_snap.itemText(self.cb_snap.currentIndex())
            else (sd or self.cb_snap.currentText())
        )
        s.engine = self.cb_engine.currentData()
        s.cpi = self.cb_cpi.currentData()
        s.miu1_mb = self.cb_ram.currentData()
        s.miu0_mb = self.cb_ram0.currentData()
        s.pm51_divider = self.sp_pm.value()
        s.or1k_divider = self.sp_or.value()
        s.budget_billions = float(self.sp_budget.currentData())
        s.analog_input = self.cb_signal.currentData()
        s.video_plane = self.cb_plane.currentData()
        s.colour_key = self.cb_key.currentData()
        s.frame_rate = self.cb_rate.currentData()
        s.menu_stays_open = self.chk_menu.isChecked()
        s.boot_logo = self.chk_sp_logo.isChecked() if s.board.startswith('sunplus_') else self.chk_boot_logo.isChecked()
        s.sunplus_country = int(self.cb_sp_lang.currentData()) if self.cb_sp_lang.currentData() is not None else -1
        s.bringup_profile = self.cb_bringup.currentData()
        s.fast_jit = self.chk_fastjit.isChecked()
        s.emulator = self.cb_emu.currentText().strip()
        s.nvram = self.ed_nv.text().strip()
        s.interpolate = self.chk_smooth.isChecked()
        s.scale_mode = self.cb_scale.currentData()
        s.remote_mode = self.remote.mode
        s.audio_out = self.chk_audio_out.isChecked()
        self._sound_paths_changed()
        return s

    def is_original(self):
        fw = self.ed_fw.text().strip() or default_firmware()
        try:
            return original_sha() != '' and sha256_file(fw) == original_sha()
        except OSError:
            return False

    def has_stock_code(self):
        fw = self.ed_fw.text().strip() or default_firmware()
        return code_matches_original(fw)

    def firmware_changed(self):
        fw = self.ed_fw.text().strip() or default_firmware()
        try:
            sha = sha256_file(fw)
            size = Path(fw).stat().st_size
        except OSError:
            _set_badge(self.lbl_fw, 'bad', 'Cannot read firmware file')
            self.refresh_enabled()
            return
        if self.settings.board.startswith('sunplus_'):
            _set_badge(self.lbl_fw, 'good', 'Sunplus SPHE8600 flash (%d KB · %s) — live GPU + boot logo ready' % (size // 1024, sha[:10]))
        elif sha == original_sha():
            _set_badge(self.lbl_fw, 'good', 'Stock Manta firmware (%d KB · %s)' % (size // 1024, sha[:10]))
        elif code_matches_original(fw):
            _set_badge(self.lbl_fw, 'good', 'Patched Manta firmware (%d KB · %s) — Native cold boot ready' % (size // 1024, sha[:10]))
            self._set_combo(self.cb_engine, 'native')
            self._set_combo(self.cb_mode, 'cold')
            if self.chk_fastjit.isChecked():
                self.chk_fastjit.setChecked(False)
        else:
            _set_badge(self.lbl_fw, 'warn', 'Custom image (%d KB · %s) — Fast JIT recommended' % (size // 1024, sha[:10]))
            if not self.chk_fastjit.isChecked():
                self.chk_fastjit.setChecked(True)
        self.refresh_enabled()

    def refresh_enabled(self):
        is_sunplus = self.settings.board.startswith('sunplus_')
        self.grp_mstar_boot.setVisible(not is_sunplus)
        self.grp_mstar_disp.setVisible(not is_sunplus)
        self.grp_sunplus.setVisible(is_sunplus)
        self.mstar_pages_widget.setVisible(not is_sunplus)
        self.side_panel.setVisible(self._side_panel_on())
        if hasattr(self, 'nav_inputs'):
            self.nav_inputs.setVisible(not is_sunplus)
            if is_sunplus and self.stack.currentIndex() == self.PAGES.index('inputs'):
                self.go('tv')
        self._update_titles()
        orig = self.is_original()
        stock_code = orig or self.has_stock_code()
        board_image = self.settings.board != 'manta'
        can_resume = orig or board_image
        if not orig:
            if not board_image:
                self._set_combo(self.cb_mode, 'cold')
            if not stock_code:
                self._set_combo(self.cb_engine, 'interpreter')
        self.cb_mode.setEnabled(can_resume)
        self.cb_engine.setEnabled(stock_code)
        stock = self.cb_ram.currentData() == 128 and self.cb_ram0.currentData() == 128 and self.sp_pm.value() == 32
        snapshot = self.cb_mode.currentData() == 'snapshot'
        if board_image or stock:
            self.lbl_stock.hide()
        else:
            _set_badge(self.lbl_stock, 'warn', 'Non-stock RAM or PM51 divider: saved states ignored (cold boot).')
        self.cb_snap.setEnabled(snapshot and can_resume)
        self.cb_cpi.model().item(4).setEnabled(not snapshot or not stock)

    def browse_firmware(self):
        p, _ = QFileDialog.getOpenFileName(self, 'Firmware image', str(REPO / 'work'), 'SPI flash images (*.bin);;All files (*)')
        if p:
            self.ed_fw.setText(p)
            self.firmware_changed()

    def browse_snapshot(self):
        p, _ = QFileDialog.getOpenFileName(self, 'Machine state', str(REPO / 'work' / 'checkpoints'), 'Machine states (*.snap);;All files (*)')
        if p:
            self.cb_snap.setEditText(p)

    # ------------------------------------------------------------------ run control
    def start(self):
        if self.session.running():
            return
        st = self.collect_settings()
        st.emulator = best_emulator(st.emulator)
        self.cb_emu.setEditText(st.emulator)
        self.update_binary_badge()
        if not st.emulator or not Path(st.emulator).is_file():
            QMessageBox.warning(self, 'Emulator', 'Emulator binary not found. Check Hardware → Emulator Binary.')
            return
        if st.start_mode == 'snapshot' and not Path(st.snapshot).is_file():
            QMessageBox.warning(self, 'Snapshot', 'State file not found:\n%s' % st.snapshot)
            return
        st.save(SETTINGS_FILE)
        self.run_cpi = st.cpi
        if st.board.startswith('sunplus_'):
            logo = sunplus_extract_boot_logo(st.firmware or board_image(st.board)) if st.boot_logo else None
            if logo is not None:
                self.display.set_image(logo)
            else:
                self.display.set_image(None)
                self.display.set_message('Booting Sunplus SPHE8600…', 'Loading eCos + DirectFB (~9s)')
        else:
            self.display.set_image(None)
            self.display.set_message(
                'Booting Manta LCD4214…',
                'Resuming snapshot' if st.start_mode == 'snapshot' else 'Cold booting from reset',
            )
        self.session.start(st)

    def restart(self):
        if self.session.running():
            self.session.stop()
            QTimer.singleShot(2000, self.start)
        else:
            self.start()

    def _set_state_chip(self, state):
        kinds = {'idle': ('Off', 'statusChip'), 'starting': ('Starting…', 'badge_warn'), 'running': ('Running', 'badge_good'),
                 'stopped': ('Stopped', 'badge_bad')}
        txt, kind = kinds.get(state, (state, 'statusChip'))
        if self.btn_pause.isChecked() and state == 'running':
            txt, kind = 'Paused', 'badge_info'
        self.state_label.setText('●  ' + txt)
        self.state_label.setObjectName(kind)
        self.state_label.style().unpolish(self.state_label)
        self.state_label.style().polish(self.state_label)

    def _update_titles(self):
        b = BOARDS.get(self.settings.board, {})
        name = b.get('label', 'TV')
        short = name.split(' (')[0]
        self.lbl_tv_title.setText(short)
        sub = name[len(short):].strip(' ()') or 'original firmware'
        self.lbl_tv_sub.setText(sub[:1].upper() + sub[1:])
        self.setWindowTitle('TV Firmware Emulator %s — %s' % (VERSION, short))

    def on_state(self, state):
        self._last_state = state
        self._set_state_chip(state)
        running = state in ('starting', 'running')
        self.btn_start.setEnabled(not running)
        self.btn_stop.setEnabled(running)
        self.btn_pause.setEnabled(running)
        if not running and self.btn_pause.isChecked():
            self.btn_pause.setChecked(False)
        self.btn_restart.setEnabled(True)
        m3.set_button_icon(self.btn_rail_power, 'stop' if running else 'power')
        self.btn_rail_power.setToolTip('Stop the TV (Shift+F5)' if running else 'Start the TV (F5)')
        if state in ('starting', 'stopped', 'idle'):
            self._reset_live_switches()
        if not running:
            self.speed_label.hide()
            self.fps_label.hide()
        else:
            self.fps_label.show()
        if state == 'stopped' and self.display.image is None:
            self.display.set_message('The emulator stopped before showing a picture', 'The log says why')
            self.snackbar.show_message('The emulator stopped before showing a picture.', 'Open log', lambda: self.go('log'), ms=8000)

    def on_frame(self, img):
        self.display.smooth = self.chk_smooth.isChecked()
        self.display.set_image(img)
        if self.stack.currentIndex() == self.PAGES.index('inputs'):
            self.preview.smooth = True
            self.preview.set_image(img)

    def on_info(self, label, desc, flags):
        if label:
            self.frame_label.setText('  ' + (label if len(label) < 140 else label[:137] + '…'))
            self.frame_label.setToolTip(desc)
        self.osk_flag = bool(flags & 2)
        self._update_remote_label()

    def _fps(self):
        now = time.time()
        n = self.session.frames
        self.fps = (n - self.last_fps_frames) / max(0.001, now - self.last_fps_t)
        self.last_fps_frames, self.last_fps_t = n, now
        res = '' if not self.display.image else ' · %dx%d' % (self.display.image.width(), self.display.image.height())
        self.fps_label.setText('%.0f fps%s' % (self.fps, res))

    def log_line(self, text):
        self.log.appendPlainText(text)

    def _smooth(self, on):
        self.display.smooth = on
        self.display.update()

    def toggle_pause(self, on):
        self.session.set_paused(on)
        self.btn_pause.setText('Resume' if on else 'Pause')
        m3.set_button_icon(self.btn_pause, 'play' if on else 'pause')
        if on:
            self.speed_label.hide()
        self._set_state_chip(getattr(self, '_last_state', 'idle'))

    def _scale(self):
        self.display.scale_mode = self.cb_scale.currentData()
        self.display.update()

    def toggle_on_top(self, on):
        flags = self.windowFlags()
        self.setWindowFlags(flags | Qt.WindowStaysOnTopHint if on else flags & ~Qt.WindowStaysOnTopHint)
        self.show()

    def save_profile(self):
        p, _ = QFileDialog.getSaveFileName(self, 'Save profile', str(Path.home() / 'manta-profile.json'), 'Profiles (*.json)')
        if p:
            self.collect_settings().save(p)

    def load_profile(self):
        p, _ = QFileDialog.getOpenFileName(self, 'Load profile', str(Path.home()), 'Profiles (*.json)')
        if p:
            self.settings = Settings.load(p)
            self.apply_settings_to_ui()

    def _side_panel_on(self):
        return bool(BOARDS.get(self.settings.board, {}).get('side_panel'))

    def toggle_fullscreen(self):
        """Full screen shows only the picture (Esc or F11 to leave in mouse mode; F11 always)."""
        full = not self.isFullScreen()
        self.go('tv') if full else None
        self.rail.setVisible(not full)
        self.remote_sheet.setVisible(not full and self.btn_remote_sheet.isChecked())
        self.side_panel.setVisible(not full and self._side_panel_on())
        for w in self._tv_chrome:
            w.setVisible(not full)
        self.tv_page_layout.setContentsMargins(*((0, 0, 0, 0) if full else (24, 12, 24, 16)))
        self.showFullScreen() if full else self.showNormal()

    def save_picture(self):
        if not self.display.image:
            return
        p, _ = QFileDialog.getSaveFileName(self, 'Save screenshot', 'manta-%s.png' % time.strftime('%Y%m%d-%H%M%S'), 'PNG (*.png)')
        if p:
            self.display.image.save(p)
            self.snackbar.show_message('Screenshot saved: %s' % Path(p).name)

    def copy_picture(self):
        if self.display.image:
            QGuiApplication.clipboard().setImage(self.display.image)
            self.snackbar.show_message('Screenshot copied to the clipboard', ms=2000)

    # ------------------------------------------------------------------ remote
    def set_remote_mode(self, mode):
        self.remote.set_mode(mode)
        self.btn_keys.setChecked(mode == 'keys')
        self.btn_mouse.setChecked(mode == 'mouse')
        self._update_remote_label()

    def _update_remote_label(self):
        if self.settings.board != 'manta':
            t = BOARDS[self.settings.board]['remote_hint']
        elif self.remote.mode == 'mouse':
            t = 'Mouse mode: click remote keys directly.'
        elif self.osk_flag:
            t = 'Text entry: type directly · Enter = OK · F10 = accept · Esc = cancel'
        else:
            t = 'Keyboard mode: yellow badges show key bindings · Esc = EXIT'
        self.lbl_remote.setText(t)

    def remote_key(self, fn):
        self.remote.flash(fn)
        self.session.send_key(fn)

    OSK_KEYS = {
        Qt.Key_Up: 'UP', Qt.Key_Down: 'DOWN', Qt.Key_Left: 'LEFT', Qt.Key_Right: 'RIGHT',
        Qt.Key_Return: 'OK', Qt.Key_Enter: 'OK', Qt.Key_Escape: 'EXIT', Qt.Key_Tab: 'MENU',
        Qt.Key_Backspace: 'OSK_BACKSPACE', Qt.Key_PageUp: 'PAGEUP', Qt.Key_PageDown: 'PAGEDOWN',
        Qt.Key_F10: 'OSK_ENTER',
    }

    def eventFilter(self, _obj, ev):
        if ev.type() != QEvent.KeyPress or ev.isAutoRepeat() or not self.isActiveWindow():
            return False
        fw = QApplication.focusWidget()
        if isinstance(fw, (QLineEdit, QPlainTextEdit, QAbstractSpinBox)) or (isinstance(fw, QComboBox) and fw.isEditable()):
            return False
        if ev.modifiers() & (Qt.ControlModifier | Qt.AltModifier):
            return False
        if self.remote.mode != 'keys':
            return False
        key = ev.key()
        if self.osk_flag:
            fn = self.OSK_KEYS.get(key)
            if fn is None and ev.text() and ev.text().isprintable():
                fn = 'OSK_CHAR:' + ev.text()
            if fn:
                self.session.send_key(fn)
                return True
            return False
        fn = BINDINGS.get(key) or {Qt.Key_Escape: 'EXIT', Qt.Key_K: 'OSK', Qt.Key_N: 'NET', Qt.Key_B: 'BROWSER'}.get(key)
        if fn:
            self.remote_key(fn)
            return True
        return False

    # ------------------------------------------------------------------ dialogs
    def show_bindings(self):
        rows = ['%-10s  %s' % (k.fn, ' / '.join(__import__('remote_widget').key_label(b) for b in k.bind)) for k in KEYS if k.bind]
        QMessageBox.information(self, 'Keyboard bindings', '\n'.join(rows) + '\n\nEsc  EXIT\nK / N / B  OSK, Network, Browser (native engine)')

    def about(self):
        self.go('about')

    def closeEvent(self, e):
        self.collect_settings().save(SETTINGS_FILE)
        if self.session.running():
            self.session.stop()
            t0 = time.time()
            while self.session.running() and time.time() - t0 < 3:
                QApplication.processEvents()
            self.session._kill_if_running()
        super().closeEvent(e)




def main():
    if hasattr(Qt, 'HighDpiScaleFactorRoundingPolicy'):
        QGuiApplication.setHighDpiScaleFactorRoundingPolicy(Qt.HighDpiScaleFactorRoundingPolicy.PassThrough)
    app = QApplication(sys.argv)
    app.setApplicationName('TV Firmware Emulator')
    app.setOrganizationName('MantaEmulator')
    theme = Settings.load(SETTINGS_FILE).theme
    m3.apply(app, theme)
    try:   # follow Windows' light/dark switch while the theme is "Follow Windows"
        app.styleHints().colorSchemeChanged.connect(lambda _s: m3.apply(app, w.settings.theme) if w.settings.theme == 'system' else None)
    except AttributeError:
        pass
    w = MainWindow()
    w.show()
    sys.exit(app.exec())


if __name__ == '__main__':
    main()
