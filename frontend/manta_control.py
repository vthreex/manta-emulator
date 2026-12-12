"""Manta LCD4214 Emulator 2.0 — Complete Desktop Control Centre (PySide6).

    python frontend/manta_control.py

Features:
- GPU-accelerated QOpenGLWidget TV viewport (zero-copy SHM reader)
- Live WebUI-parity Inputs panel: USB stick (FAT16/FAT32 builder + MERGE.BIN CRC32), HDMI, Antenna (ATV), DTV
- Interactive CLI Flags manager: search, toggle/REMOVE any flag, and add custom flags
- Auto-synced emulator binary selection & capability-safe flag filtering
"""
import os
import sys
import tempfile
import time
from pathlib import Path

from PySide6.QtCore import QEvent, QRectF, Qt, QTimer
from PySide6.QtGui import QAction, QColor, QFont, QGuiApplication, QImage, QPainter, QPalette, QPen
from PySide6.QtWidgets import (
    QAbstractSpinBox, QApplication, QCheckBox, QComboBox, QDockWidget, QDoubleSpinBox, QFileDialog,
    QFormLayout, QFrame, QGroupBox, QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem,
    QMainWindow, QMessageBox, QPlainTextEdit, QPushButton, QScrollArea, QSizePolicy, QSpinBox,
    QSplitter, QStatusBar, QTabWidget, QToolBar, QVBoxLayout, QWidget,
)

_DisplayBase = QWidget
_GPU_VIEWPORT = False

sys.path.insert(0, str(Path(__file__).resolve().parent))
from emulator_session import (  # noqa: E402
    BOARDS, PKG, REPO, Session, Settings, best_emulator, binary_capabilities, board_image, board_preset,
    build_command, code_matches_original, default_snapshot, emulator_candidates, flag_key,
    group_args, load_keymap_functions, original_sha, sha256_file, sunplus_extract_boot_logo,
)
from remote_widget import BINDINGS, KEYS, RemoteWidget  # noqa: E402
from usb_builder import build_fat32_image  # noqa: E402

VERSION = '2.0.0'
ACCENT = '#38bdf8'       # crisp sky-blue accent matching the WebUI
ACCENT_WARN = '#f59e0b'
SETTINGS_FILE = (
    Path(os.environ['MANTA_SETTINGS_FILE'])
    if os.environ.get('MANTA_SETTINGS_FILE')
    else Path.home() / 'AppData' / 'Roaming' / 'MantaEmulator' / 'settings.json'
)

HDMI_MODES = [
    ('Off (unplugged)', 'off'),
    ('1920x1080 @ 60 Hz', '1920x1080@60'),
    ('1920x1080 @ 50 Hz', '1920x1080@50'),
    ('1920x1080 @ 30 Hz', '1920x1080@30'),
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

STYLE = f"""
QMainWindow, QWidget {{
    background: #0d1017;
    color: #e6edf3;
    font-family: 'Segoe UI', sans-serif;
    font-size: 13px;
}}
QMenuBar {{
    background: #121722;
    color: #c9d1d9;
    border-bottom: 1px solid #212836;
    padding: 2px 6px;
}}
QMenuBar::item {{ padding: 5px 10px; border-radius: 5px; }}
QMenuBar::item:selected {{ background: #212836; color: #ffffff; }}
QMenu {{
    background: #161b26;
    border: 1px solid #2b3446;
    padding: 4px;
    border-radius: 6px;
}}
QMenu::item {{ padding: 6px 24px 6px 14px; border-radius: 4px; }}
QMenu::item:selected {{ background: {ACCENT}; color: #091017; }}

QToolBar {{
    background: #121722;
    border-bottom: 1px solid #212836;
    spacing: 8px;
    padding: 8px 12px;
}}
QToolBar::separator {{ background: #283142; width: 1px; margin: 4px; }}

QDockWidget {{ background: #111620; }}
QDockWidget::title {{
    background: #171d2a;
    color: #b8c2d1;
    padding: 7px 12px;
    font-weight: 600;
    font-size: 12px;
    border-bottom: 1px solid #222a3a;
}}

QTabWidget::pane {{
    border: 1px solid #212836;
    border-radius: 8px;
    background: #121722;
    top: -1px;
}}
QTabBar::tab {{
    background: transparent;
    color: #8b949e;
    padding: 8px 16px;
    border: none;
    border-bottom: 2px solid transparent;
    font-weight: 600;
}}
QTabBar::tab:hover {{ color: #e6edf3; }}
QTabBar::tab:selected {{
    color: #ffffff;
    border-bottom: 2px solid {ACCENT};
}}

QGroupBox {{
    background: #161b26;
    border: 1px solid #232c3d;
    border-radius: 8px;
    margin-top: 15px;
    padding: 12px 10px 10px 10px;
}}
QGroupBox::title {{
    subcontrol-origin: margin;
    left: 12px;
    padding: 0 6px;
    color: {ACCENT};
    font-weight: 600;
    font-size: 12px;
}}

QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QPlainTextEdit, QListWidget {{
    background: #0b0e14;
    border: 1px solid #283142;
    border-radius: 6px;
    padding: 5px 8px;
    color: #e6edf3;
    selection-background-color: {ACCENT};
    selection-color: #091017;
}}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus {{
    border-color: {ACCENT};
}}
QComboBox::drop-down {{ border: none; width: 22px; }}
QComboBox QAbstractItemView {{
    background: #121722;
    border: 1px solid #2d374b;
    selection-background-color: {ACCENT};
    selection-color: #091017;
    outline: none;
}}
QListWidget::item {{ padding: 4px 6px; border-radius: 4px; }}
QListWidget::item:selected {{ background: #1e2d42; color: #ffffff; }}

QPushButton {{
    background: #1d2433;
    border: 1px solid #2e384d;
    border-radius: 6px;
    padding: 6px 13px;
    color: #e6edf3;
    font-weight: 500;
}}
QPushButton:hover {{ background: #273145; border-color: #3f4d69; }}
QPushButton:pressed {{ background: #151a24; }}
QPushButton:disabled {{ color: #535c6e; background: #141923; border-color: #1f2633; }}

QPushButton#primary {{
    background: {ACCENT};
    border: 1px solid #7dd3fc;
    color: #091017;
    font-weight: 700;
    padding: 6px 15px;
}}
QPushButton#primary:hover {{ background: #7dd3fc; }}

QPushButton#go {{
    background: #16a34a;
    border: 1px solid #22c55e;
    color: #ffffff;
    font-weight: 700;
    padding: 6px 16px;
}}
QPushButton#go:hover {{ background: #15803d; }}
QPushButton#go:disabled {{ background: #162b1f; border-color: #1f3d2b; color: #4e6e5c; }}

QPushButton#stop {{
    background: #dc2626;
    border: 1px solid #ef4444;
    color: #ffffff;
    font-weight: 700;
    padding: 6px 14px;
}}
QPushButton#stop:hover {{ background: #b91c1c; }}
QPushButton#stop:disabled {{ background: #2b181b; border-color: #3b2226; color: #734c52; }}

QPushButton#mode {{ padding: 5px 12px; }}
QPushButton#mode:checked {{
    background: {ACCENT_WARN};
    color: #0d1017;
    border-color: {ACCENT_WARN};
    font-weight: 700;
}}

QPushButton#subtle {{
    background: #171d2a;
    border: 1px solid #283142;
    padding: 5px 10px;
    font-size: 12px;
}}
QPushButton#subtle:hover {{ background: #232c3e; }}
QPushButton#subtle:checked {{ background: #1e2d42; border-color: {ACCENT}; color: #ffffff; }}

QCheckBox {{ spacing: 7px; color: #d5dce6; }}
QCheckBox::indicator {{
    width: 16px; height: 16px;
    border-radius: 4px;
    border: 1px solid #3a465e;
    background: #0b0e14;
}}
QCheckBox::indicator:checked {{
    background: {ACCENT};
    border-color: {ACCENT};
}}

QStatusBar {{
    background: #121722;
    color: #8b949e;
    border-top: 1px solid #212836;
    padding: 3px 10px;
}}
QLabel#badge_good {{
    background: #102a1d; color: #4ade80; border: 1px solid #1d4d35;
    border-radius: 5px; padding: 4px 8px; font-size: 12px;
}}
QLabel#badge_warn {{
    background: #2b200e; color: #fbbf24; border: 1px solid #573e16;
    border-radius: 5px; padding: 4px 8px; font-size: 12px;
}}
QLabel#badge_bad {{
    background: #2e1418; color: #f87171; border: 1px solid #59242b;
    border-radius: 5px; padding: 4px 8px; font-size: 12px;
}}
QLabel#pill_exp {{
    background: #2b200e; color: #fbbf24; border: 1px solid #573e16;
    border-radius: 10px; padding: 2px 8px; font-size: 11px; font-weight: 600;
}}
QLabel#dim {{ color: #8b949e; font-size: 12px; }}

QScrollBar:vertical {{ background: #111620; width: 8px; margin: 0; }}
QScrollBar::handle:vertical {{ background: #2c3547; border-radius: 4px; min-height: 28px; }}
QScrollBar::handle:vertical:hover {{ background: #3f4b63; }}
QScrollBar::add-line, QScrollBar::sub-line {{ height: 0; }}
"""


class Display(_DisplayBase):
    """GPU-accelerated TV viewport (QOpenGLWidget when available, QWidget fallback)."""

    def __init__(self):
        super().__init__()
        self.image = None
        self.smooth = True
        self.scale_mode = 'fit'
        self.message = 'Press Start (F5) to boot Manta LCD4214'
        self.submessage = 'GPU viewport active' if _GPU_VIEWPORT else 'Software viewport'
        self.setMinimumSize(480, 270)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Expanding)
        self.setFocusPolicy(Qt.StrongFocus)
        self.setAttribute(Qt.WA_OpaquePaintEvent, True)

    def set_image(self, img):
        self.image = img
        self.update()

    def set_message(self, text, sub=''):
        self.message = text
        self.submessage = sub
        self.update()

    def paintEvent(self, _e):
        p = QPainter(self)
        p.fillRect(self.rect(), QColor('#07090d'))
        if self.image is None or self.image.isNull():
            box = self.rect().adjusted(40, 40, -40, -40)
            p.setPen(QColor('#d0d7e2'))
            p.setFont(QFont('Segoe UI', 14, QFont.DemiBold))
            p.drawText(box.adjusted(0, -14, 0, -14), Qt.AlignCenter, self.message)
            if self.submessage:
                p.setPen(QColor('#6e7b8f'))
                p.setFont(QFont('Segoe UI', 10))
                p.drawText(box.adjusted(0, 18, 0, 18), Qt.AlignCenter, self.submessage)
            p.end()
            return
        iw, ih = self.image.width(), self.image.height()
        pad = 10
        avail_w = max(1, self.width() - pad * 2)
        avail_h = max(1, self.height() - pad * 2)
        s = min(avail_w / iw, avail_h / ih)
        if self.scale_mode == 'integer' and s >= 1:
            s = float(int(s))
        w, h = (float(avail_w), float(avail_h)) if self.scale_mode == 'stretch' else (iw * s, ih * s)
        target = QRectF((self.width() - w) / 2, (self.height() - h) / 2, w, h)
        p.setRenderHint(QPainter.SmoothPixmapTransform, self.smooth)
        p.fillRect(target, QColor('#000000'))
        p.drawImage(target, self.image)
        p.setPen(QPen(QColor('#263042'), 1.5))
        p.drawRect(target.adjusted(-1, -1, 1, 1))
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

    def __init__(self):
        super().__init__()
        self.setWindowTitle('Manta LCD4214 Emulator %s' % VERSION)
        self.resize(1560, 920)
        self.settings = Settings.load(SETTINGS_FILE)
        self.session = Session()
        self.run_cpi = self.settings.cpi
        self.keymap_fns = load_keymap_functions(self.settings.board)
        self.last_fps_t = time.time()
        self.last_fps_frames = 0
        self.fps = 0.0
        self.osk_flag = False
        self.usb_files = []
        self._flag_refreshing = False

        # Center area: TV display on top, sleek WebUI-style Live Inputs panel below
        center_split = QSplitter(Qt.Vertical)
        self.display = Display()
        center_split.addWidget(self.display)
        self.inputs_panel = self._build_inputs_panel()
        center_split.addWidget(self.inputs_panel)
        center_split.setStretchFactor(0, 4)
        center_split.setStretchFactor(1, 1)
        center_split.setSizes([620, 210])
        self.setCentralWidget(center_split)

        self._build_toolbar()
        self._build_machine_dock()
        self._build_remote_dock()
        self._build_log_dock()
        self._build_menu()

        self.status = QStatusBar()
        self.setStatusBar(self.status)
        self.state_label = QLabel('● Idle')
        self.frame_label = QLabel('')
        self.fps_label = QLabel('')
        self.speed_label = QLabel('')
        self.status.addWidget(self.state_label)
        self.status.addWidget(self.frame_label, 1)
        self.status.addPermanentWidget(self.fps_label)
        self.status.addPermanentWidget(self.speed_label)

        self.session.speed.connect(
            lambda v: self.speed_label.setText('  %.1f M instr/s (~%.0f MHz)' % (v, v * self.run_cpi))
        )
        self.session.log.connect(self.log_line)
        self.session.state.connect(self.on_state)
        self.session.frame.connect(self.on_frame)
        self.session.info.connect(self.on_info)

        self.fps_timer = QTimer(self)
        self.fps_timer.timeout.connect(self._fps)
        self.fps_timer.start(1000)

        QApplication.instance().installEventFilter(self)
        self.apply_settings_to_ui()
        self.on_state('idle')

    # ------------------------------------------------------------------ Live Inputs Panel (WebUI parity)
    def _build_inputs_panel(self):
        tabs = QTabWidget()
        tabs.setMinimumHeight(210)
        tabs.setMaximumHeight(290)

        # 1. USB stick
        usb_w = QWidget()
        ul = QVBoxLayout(usb_w)
        ul.setContentsMargins(14, 10, 14, 10)
        ul.setSpacing(8)
        hdr = QHBoxLayout()
        info = QLabel('Virtual USB stick: pick files or a folder, then click Plug in (SOURCE → USB or Software Update).')
        info.setObjectName('dim')
        pill = QLabel('● exploratory')
        pill.setObjectName('pill_exp')
        hdr.addWidget(info)
        hdr.addWidget(pill)
        hdr.addStretch(1)
        ul.addLayout(hdr)

        btns = QHBoxLayout()
        b_files = QPushButton('Choose files…')
        b_files.clicked.connect(self._usb_choose_files)
        b_dir = QPushButton('Choose folder…')
        b_dir.clicked.connect(self._usb_choose_folder)
        b_clear = QPushButton('Clear')
        b_clear.setObjectName('subtle')
        b_clear.clicked.connect(self._usb_clear)
        self.btn_usb_plug = QPushButton('Plug in')
        self.btn_usb_plug.setObjectName('primary')
        self.btn_usb_plug.clicked.connect(self._usb_plug_in)
        for b in (b_files, b_dir, b_clear, self.btn_usb_plug):
            btns.addWidget(b)
        btns.addStretch(1)
        ul.addLayout(btns)

        self.chk_usb_merge = QCheckBox(
            'Software update: if a file is called MERGE.BIN and is a plain 8 MB dump, cut to 0x7E0000 and append BDMA CRC32'
        )
        self.chk_usb_merge.setChecked(True)
        ul.addWidget(self.chk_usb_merge)

        self.lbl_usb_status = QLabel('No files selected yet.')
        self.lbl_usb_status.setObjectName('dim')
        ul.addWidget(self.lbl_usb_status)
        ul.addStretch(1)
        tabs.addTab(usb_w, 'USB stick')

        # 2. HDMI
        hdmi_w = QWidget()
        hl = QVBoxLayout(hdmi_w)
        hl.setContentsMargins(14, 10, 14, 10)
        hl.setSpacing(8)
        h_info = QLabel('Virtual HDMI/DVI input signal: switch resolution or picture live (switch TV to SOURCE → HDMI1).')
        h_info.setObjectName('dim')
        hl.addWidget(h_info)
        hf = QHBoxLayout()
        self.cb_hdmi_mode = QComboBox()
        for label, code in HDMI_MODES:
            self.cb_hdmi_mode.addItem(label, code)
        self.cb_hdmi_mode.setCurrentIndex(1)  # 1920x1080@60
        self.ed_hdmi_pic = QLineEdit()
        self.ed_hdmi_pic.setPlaceholderText('optional picture (.bmp / .png / .jpg — blank = built-in test image)')
        b_hpic = QPushButton('Picture…')
        b_hpic.setObjectName('subtle')
        b_hpic.clicked.connect(self._hdmi_browse_pic)
        b_happly = QPushButton('Apply HDMI')
        b_happly.setObjectName('primary')
        b_happly.clicked.connect(self._hdmi_apply)
        hf.addWidget(QLabel('Mode:'))
        hf.addWidget(self.cb_hdmi_mode)
        hf.addWidget(self.ed_hdmi_pic, 1)
        hf.addWidget(b_hpic)
        hf.addWidget(b_happly)
        hl.addLayout(hf)
        self.lbl_hdmi_status = QLabel('Start the emulator, then click Apply HDMI to hot-plug the signal.')
        self.lbl_hdmi_status.setObjectName('dim')
        hl.addWidget(self.lbl_hdmi_status)
        hl.addStretch(1)
        tabs.addTab(hdmi_w, 'HDMI')

        # 3. Antenna (ATV)
        atv_w = QWidget()
        al = QVBoxLayout(atv_w)
        al.setContentsMargins(14, 8, 14, 8)
        al.setSpacing(6)
        self.atv_stations = []   # list of {'mhz': float, 'level': int, 'pic': str}

        arow1 = QHBoxLayout()
        arow1.setSpacing(6)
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
        self.sp_atv_lvl.setSuffix('%')
        arow1.addWidget(QLabel('Channel:'))
        arow1.addWidget(self.cb_atv_ch)
        arow1.addWidget(QLabel('Freq:'))
        arow1.addWidget(self.sp_atv_mhz)
        arow1.addWidget(QLabel('Signal:'))
        arow1.addWidget(self.sp_atv_lvl)
        arow1.addStretch(1)
        al.addLayout(arow1)

        arow2 = QHBoxLayout()
        arow2.setSpacing(6)
        self.ed_atv_pic = QLineEdit()
        self.ed_atv_pic.setPlaceholderText('Picture: built-in test pattern (optional .bmp / .png / .jpg)')
        b_atv_pic = QPushButton('Browse image…')
        b_atv_pic.setObjectName('subtle')
        b_atv_pic.clicked.connect(self._atv_browse_pic)
        b_atv_pic_clr = QPushButton('×')
        b_atv_pic_clr.setObjectName('subtle')
        b_atv_pic_clr.setFixedWidth(28)
        b_atv_pic_clr.setToolTip('Use built-in test pattern')
        b_atv_pic_clr.clicked.connect(lambda: self.ed_atv_pic.clear())
        b_atv_add = QPushButton('+ Add / Update')
        b_atv_add.setObjectName('subtle')
        b_atv_add.clicked.connect(self._atv_add_station)
        b_atv_rem = QPushButton('Remove')
        b_atv_rem.setObjectName('subtle')
        b_atv_rem.clicked.connect(self._atv_remove_station)
        b_atv_unplug = QPushButton('Unplug')
        b_atv_unplug.setObjectName('subtle')
        b_atv_unplug.clicked.connect(self._atv_unplug)
        b_atv_apply = QPushButton('Apply ATV')
        b_atv_apply.setObjectName('primary')
        b_atv_apply.clicked.connect(lambda: self._atv_apply(True))
        arow2.addWidget(QLabel('Picture:'))
        arow2.addWidget(self.ed_atv_pic, 1)
        arow2.addWidget(b_atv_pic)
        arow2.addWidget(b_atv_pic_clr)
        arow2.addWidget(b_atv_add)
        arow2.addWidget(b_atv_rem)
        arow2.addWidget(b_atv_unplug)
        arow2.addWidget(b_atv_apply)
        al.addLayout(arow2)

        self.list_atv = QListWidget()
        self.list_atv.setMinimumHeight(54)
        self.list_atv.setMaximumHeight(84)
        self.list_atv.currentRowChanged.connect(self._atv_select_row)
        al.addWidget(self.list_atv)

        self.lbl_atv_status = QLabel('Tip: add one or more channels and click Apply ATV, then auto-tune in TV Menu → Channel.')
        self.lbl_atv_status.setObjectName('dim')
        al.addWidget(self.lbl_atv_status)
        tabs.addTab(atv_w, 'Antenna (ATV)')

        # 4. DTV (DVB-T)
        dtv_w = QWidget()
        dl = QVBoxLayout(dtv_w)
        dl.setContentsMargins(14, 8, 14, 8)
        dl.setSpacing(6)

        drow1 = QHBoxLayout()
        drow1.setSpacing(6)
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
        self.ed_dtv_name = QLineEdit('Manta HD')
        self.ed_dtv_name.setPlaceholderText('Channel name (e.g. TVP 1)')
        self.ed_dtv_prog = QLineEdit('Live Broadcast')
        self.ed_dtv_prog.setPlaceholderText('EPG programme title')
        drow1.addWidget(QLabel('Ch:'))
        drow1.addWidget(self.cb_dtv_ch)
        drow1.addWidget(self.sp_dtv_mhz)
        drow1.addWidget(QLabel('Name:'))
        drow1.addWidget(self.ed_dtv_name, 1)
        drow1.addWidget(QLabel('EPG:'))
        drow1.addWidget(self.ed_dtv_prog, 1)
        dl.addLayout(drow1)

        drow2 = QHBoxLayout()
        drow2.setSpacing(6)
        self.ed_dtv_pic = QLineEdit()
        self.ed_dtv_pic.setPlaceholderText('Picture: decoded .ts video (or pick .bmp/.png/.jpg)')
        b_dtv_pic = QPushButton('Browse image…')
        b_dtv_pic.setObjectName('subtle')
        b_dtv_pic.clicked.connect(self._dtv_browse_pic)
        b_dtv_pic_clr = QPushButton('×')
        b_dtv_pic_clr.setObjectName('subtle')
        b_dtv_pic_clr.setFixedWidth(28)
        b_dtv_pic_clr.setToolTip('Clear picture (decode MPEG-2 from .ts)')
        b_dtv_pic_clr.clicked.connect(lambda: self.ed_dtv_pic.clear())
        self.ed_dtv_ts = QLineEdit()
        self.ed_dtv_ts.setPlaceholderText('Custom .ts (leave blank to auto-generate with Name/EPG)')
        b_dtv_ts = QPushButton('Browse .ts…')
        b_dtv_ts.setObjectName('subtle')
        b_dtv_ts.clicked.connect(self._dtv_browse_ts)
        b_dtv_ts_clr = QPushButton('×')
        b_dtv_ts_clr.setObjectName('subtle')
        b_dtv_ts_clr.setFixedWidth(28)
        b_dtv_ts_clr.setToolTip('Auto-generate .ts from Name & EPG')
        b_dtv_ts_clr.clicked.connect(lambda: self.ed_dtv_ts.clear())
        b_dtv_apply = QPushButton('Apply DTV')
        b_dtv_apply.setObjectName('primary')
        b_dtv_apply.clicked.connect(self._dtv_apply)
        drow2.addWidget(QLabel('Pic:'))
        drow2.addWidget(self.ed_dtv_pic, 1)
        drow2.addWidget(b_dtv_pic)
        drow2.addWidget(b_dtv_pic_clr)
        drow2.addWidget(QLabel('.ts:'))
        drow2.addWidget(self.ed_dtv_ts, 1)
        drow2.addWidget(b_dtv_ts)
        drow2.addWidget(b_dtv_ts_clr)
        drow2.addWidget(b_dtv_apply)
        dl.addLayout(drow2)

        self.lbl_dtv_status = QLabel('Edit Channel Name, EPG title & Picture, click Apply DTV, then re-tune in Menu → Channel.')
        self.lbl_dtv_status.setObjectName('dim')
        dl.addWidget(self.lbl_dtv_status)
        dl.addStretch(1)
        tabs.addTab(dtv_w, 'DTV')

        return tabs

    # ------------------------------------------------------------------ Live Inputs handlers
    def _usb_choose_files(self):
        files, _ = QFileDialog.getOpenFileNames(self, 'Choose files for virtual USB stick', str(REPO))
        if files:
            self.usb_files = list(files)
            self._usb_refresh_label()

    def _usb_choose_folder(self):
        folder = QFileDialog.getExistingDirectory(self, 'Choose folder for virtual USB stick', str(REPO))
        if folder:
            self.usb_files = [str(p) for p in sorted(Path(folder).iterdir()) if p.is_file()]
            self._usb_refresh_label()

    def _usb_clear(self):
        self.usb_files = []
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

    # ------------------------------------------------------------------ Toolbar
    def _build_toolbar(self):
        tb = QToolBar('Run')
        tb.setMovable(False)
        self.addToolBar(tb)

        self.btn_start = QPushButton('▶  Start')
        self.btn_start.setObjectName('go')
        self.btn_start.clicked.connect(self.start)

        self.btn_stop = QPushButton('■  Stop')
        self.btn_stop.setObjectName('stop')
        self.btn_stop.clicked.connect(self.session.stop)

        self.btn_pause = QPushButton('❚❚  Pause')
        self.btn_pause.setCheckable(True)
        self.btn_pause.toggled.connect(self.toggle_pause)

        self.btn_restart = QPushButton('↻  Restart')
        self.btn_restart.clicked.connect(self.restart)

        for b in (self.btn_start, self.btn_stop, self.btn_pause, self.btn_restart):
            tb.addWidget(b)

        tb.addSeparator()

        self.cb_scale = QComboBox()
        for label, v in (('Fit', 'fit'), ('Integer', 'integer'), ('Stretch', 'stretch')):
            self.cb_scale.addItem(label, v)
        self.cb_scale.currentIndexChanged.connect(self._scale)
        tb.addWidget(self.cb_scale)

        self.chk_smooth = QCheckBox('Smooth')
        self.chk_smooth.setChecked(True)
        self.chk_smooth.toggled.connect(self._smooth)
        tb.addWidget(self.chk_smooth)

        btn_shot = QPushButton('Screenshot')
        btn_shot.setObjectName('subtle')
        btn_shot.clicked.connect(self.save_picture)
        tb.addWidget(btn_shot)

        self.btn_inputs = QPushButton('Inputs')
        self.btn_inputs.setObjectName('subtle')
        self.btn_inputs.setCheckable(True)
        self.btn_inputs.setChecked(True)
        self.btn_inputs.toggled.connect(lambda on: self.inputs_panel.setVisible(on))
        tb.addWidget(self.btn_inputs)

        self.btn_log = QPushButton('Log')
        self.btn_log.setObjectName('subtle')
        self.btn_log.setCheckable(True)
        self.btn_log.toggled.connect(lambda on: self.dock_log.setVisible(on))
        tb.addWidget(self.btn_log)

        spacer = QWidget()
        spacer.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Preferred)
        tb.addWidget(spacer)

        lab = QLabel('Input:')
        lab.setObjectName('dim')
        tb.addWidget(lab)
        self.btn_keys = QPushButton('Keyboard')
        self.btn_keys.setObjectName('mode')
        self.btn_keys.setCheckable(True)
        self.btn_mouse = QPushButton('Mouse')
        self.btn_mouse.setObjectName('mode')
        self.btn_mouse.setCheckable(True)
        self.btn_keys.clicked.connect(lambda: self.set_remote_mode('keys'))
        self.btn_mouse.clicked.connect(lambda: self.set_remote_mode('mouse'))
        tb.addWidget(self.btn_keys)
        tb.addWidget(self.btn_mouse)

    # ------------------------------------------------------------------ Left Dock (TV / Flags / Hardware)
    def _build_machine_dock(self):
        dock = QDockWidget('Control')
        dock.setFeatures(QDockWidget.DockWidgetMovable | QDockWidget.DockWidgetFloatable)

        self.left_tabs = QTabWidget()

        # ---------------- TAB 1: TV ----------------
        tv_host = QWidget()
        tv_lay = QVBoxLayout(tv_host)
        tv_lay.setContentsMargins(10, 6, 10, 10)
        tv_lay.setSpacing(6)

        g = QGroupBox('Board & Firmware')
        f = QFormLayout(g)
        f.setVerticalSpacing(8)
        self.cb_board = QComboBox()
        for key, b in BOARDS.items():
            self.cb_board.addItem(b['label'], key)
        self.cb_board.currentIndexChanged.connect(self.board_changed)
        f.addRow('Board', self.cb_board)

        row = QHBoxLayout()
        row.setSpacing(6)
        self.ed_fw = QLineEdit()
        self.ed_fw.setPlaceholderText('work/firmware-original.bin (default)')
        self.ed_fw.editingFinished.connect(self.firmware_changed)
        b_fw = QPushButton('Browse…')
        b_fw.setObjectName('subtle')
        b_fw.clicked.connect(self.browse_firmware)
        row.addWidget(self.ed_fw, 1)
        row.addWidget(b_fw)
        f.addRow('Firmware', row)

        self.lbl_fw = QLabel('')
        self.lbl_fw.setWordWrap(True)
        f.addRow(self.lbl_fw)
        tv_lay.addWidget(g)

        self.grp_mstar_boot = QGroupBox('Boot & Speed')
        g = self.grp_mstar_boot
        f = QFormLayout(g)
        f.setVerticalSpacing(8)
        self.cb_mode = QComboBox()
        self.cb_mode.addItem('Instant snapshot', 'snapshot')
        self.cb_mode.addItem('Cold boot (from reset)', 'cold')
        self.cb_mode.currentIndexChanged.connect(self.refresh_enabled)
        f.addRow('Start', self.cb_mode)

        self.cb_snap = QComboBox()
        self.cb_snap.setEditable(True)
        for s in sorted((REPO / 'work' / 'checkpoints').glob('*.snap')):
            self.cb_snap.addItem(s.name, str(s))
        bs = QPushButton('…')
        bs.setObjectName('subtle')
        bs.setFixedWidth(32)
        bs.clicked.connect(self.browse_snapshot)
        rr = QHBoxLayout()
        rr.setSpacing(6)
        rr.addWidget(self.cb_snap, 1)
        rr.addWidget(bs)
        f.addRow('Snapshot', rr)

        self.cb_engine = QComboBox()
        self.cb_engine.addItem('Native (recompiled, fastest)', 'native')
        self.cb_engine.addItem('Interpreter (any firmware)', 'interpreter')
        self.cb_engine.currentIndexChanged.connect(self.refresh_enabled)
        f.addRow('Engine', self.cb_engine)

        self.cb_cpi = QComboBox()
        for n, speed in (
            (16, 'fastest TV clock · ~4x real-time'),
            (8, 'fast TV clock · ~2x real-time'),
            (4, '1x real-time'),
            (2, 'slow TV clock'),
            (1, 'very slow (16x slower TV clock)'),
        ):
            self.cb_cpi.addItem('%d cpi (%s)' % (n, speed), n)
        f.addRow('Clock', self.cb_cpi)

        self.sp_budget = QComboBox()
        for gig in (1, 2, 4, 8, 16, 32, 64, 128):
            self.sp_budget.addItem('%d G instr' % gig, float(gig))
        self.sp_budget.addItem('Unlimited', 0.0)
        f.addRow('Run limit', self.sp_budget)

        self.chk_boot_logo = QCheckBox('Native JPD boot logo (hardware JPEG decoder)')
        self.chk_boot_logo.setChecked(True)
        f.addRow(self.chk_boot_logo)
        tv_lay.addWidget(g)

        self.grp_mstar_disp = QGroupBox('Display')
        g = self.grp_mstar_disp
        f = QFormLayout(g)
        f.setVerticalSpacing(8)
        self.cb_signal = QComboBox()
        self.cb_signal.addItem('No signal (stock TV)', 'none')
        self.cb_signal.addItem('PAL colour-bar test signal', 'pal-test')
        self.cb_signal.currentIndexChanged.connect(self._signal_changed)
        f.addRow('Boot ATV', self.cb_signal)

        self.cb_plane = QComboBox()
        for label, v in (
            ('Follow TV Blue-Screen', 'setting'),
            ('Black', 'black'),
            ('Blue', 'blue'),
            ('Checker (OSD only)', 'none'),
        ):
            self.cb_plane.addItem(label, v)
        f.addRow('Video plane', self.cb_plane)

        self.cb_key = QComboBox()
        for label, v in (('Edge only', 'edge'), ('Off (opaque)', 'none'), ('All black', 'full')):
            self.cb_key.addItem(label, v)
        f.addRow('Colour key', self.cb_key)

        self.cb_rate = QComboBox()
        for label, v in (('60 fps', 'smooth'), ('30 fps', 'normal'), ('15 fps', 'economy'), ('5 fps (fastest CPU)', 'minimal')):
            self.cb_rate.addItem(label, v)
        f.addRow('Frame cap', self.cb_rate)

        self.chk_menu = QCheckBox('Keep OSD menu open (disable auto-exit)')
        f.addRow(self.chk_menu)
        tv_lay.addWidget(g)

        self.grp_sunplus = QGroupBox('Sunplus SPHE8600 Options')
        sf = QFormLayout(self.grp_sunplus)
        sf.setVerticalSpacing(8)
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
        sf.addRow('OSD Language', self.cb_sp_lang)
        self.chk_sp_logo = QCheckBox('Show flash JPEG boot logo during boot')
        self.chk_sp_logo.setChecked(True)
        sf.addRow(self.chk_sp_logo)
        sp_tip = QLabel('Tip: press EXIT to close the initial menu, then SOURCE for Input Select (DTV/ATV/HDMI/Media). Live UART streams in Log.')
        sp_tip.setObjectName('dim')
        sp_tip.setWordWrap(True)
        sf.addRow(sp_tip)
        tv_lay.addWidget(self.grp_sunplus)

        self.lbl_stock = QLabel('')
        self.lbl_stock.setWordWrap(True)
        self.lbl_stock.hide()
        tv_lay.addWidget(self.lbl_stock)
        tv_lay.addStretch(1)

        tv_scroll = QScrollArea()
        tv_scroll.setWidgetResizable(True)
        tv_scroll.setFrameShape(QFrame.NoFrame)
        tv_scroll.setWidget(tv_host)
        self.left_tabs.addTab(tv_scroll, 'TV')

        # ---------------- TAB 2: Flags (ADD & REMOVE any CLI option!) ----------------
        fl_w = QWidget()
        fl = QVBoxLayout(fl_w)
        fl.setContentsMargins(10, 8, 10, 10)
        fl.setSpacing(8)

        fl_top = QHBoxLayout()
        self.ed_flag_filter = QLineEdit()
        self.ed_flag_filter.setPlaceholderText('Search / filter flags (e.g. dtv, miu, avd)…')
        self.ed_flag_filter.textChanged.connect(self._filter_flags_list)
        b_fl_refresh = QPushButton('Refresh')
        b_fl_refresh.setObjectName('subtle')
        b_fl_refresh.clicked.connect(self.refresh_flags_ui)
        fl_top.addWidget(self.ed_flag_filter, 1)
        fl_top.addWidget(b_fl_refresh)
        fl.addLayout(fl_top)

        self.lbl_flag_summary = QLabel('')
        self.lbl_flag_summary.setObjectName('dim')
        fl.addWidget(self.lbl_flag_summary)

        self.list_flags = QListWidget()
        self.list_flags.itemChanged.connect(self._on_flag_toggled)
        fl.addWidget(self.list_flags, 1)

        add_row = QHBoxLayout()
        self.ed_flag_add = QLineEdit()
        self.ed_flag_add.setPlaceholderText('Add custom flag (e.g. --my-flag value)')
        self.ed_flag_add.returnPressed.connect(self._add_custom_flag)
        b_add = QPushButton('+ Add')
        b_add.setObjectName('primary')
        b_add.clicked.connect(self._add_custom_flag)
        add_row.addWidget(self.ed_flag_add, 1)
        add_row.addWidget(b_add)
        fl.addLayout(add_row)

        fl_bot = QHBoxLayout()
        b_rm = QPushButton('Remove selected custom')
        b_rm.setObjectName('subtle')
        b_rm.clicked.connect(self._remove_selected_custom_flag)
        b_rst = QPushButton('Reset overrides')
        b_rst.setObjectName('subtle')
        b_rst.clicked.connect(self._reset_flag_overrides)
        fl_bot.addWidget(b_rm)
        fl_bot.addWidget(b_rst)
        fl.addLayout(fl_bot)

        self.left_tabs.addTab(fl_w, 'Flags')

        # ---------------- TAB 3: Hardware ----------------
        adv_host = QWidget()
        adv_lay = QVBoxLayout(adv_host)
        adv_lay.setContentsMargins(10, 6, 10, 10)
        adv_lay.setSpacing(6)

        g = QGroupBox('Emulator Binary')
        f = QFormLayout(g)
        f.setVerticalSpacing(8)
        emu_row = QHBoxLayout()
        emu_row.setSpacing(6)
        self.cb_emu = QComboBox()
        self.cb_emu.setEditable(True)
        for c in emulator_candidates():
            self.cb_emu.addItem(c)
        self.cb_emu.currentTextChanged.connect(self.update_binary_badge)
        b_auto = QPushButton('Auto')
        b_auto.setObjectName('subtle')
        b_auto.clicked.connect(self._auto_pick_emulator)
        emu_row.addWidget(self.cb_emu, 1)
        emu_row.addWidget(b_auto)
        f.addRow(emu_row)

        self.lbl_emu = QLabel('')
        self.lbl_emu.setWordWrap(True)
        f.addRow(self.lbl_emu)
        adv_lay.addWidget(g)

        g = QGroupBox('Memory & Clocks')
        f = QFormLayout(g)
        f.setVerticalSpacing(8)
        self.cb_ram = QComboBox()
        for mb in (0, 64, 128, 192, 256, 352):
            self.cb_ram.addItem('%d MB%s' % (128 + mb, ' (stock)' if mb == 128 else ''), mb)
        self.cb_ram.currentIndexChanged.connect(self.refresh_enabled)
        f.addRow('Total RAM', self.cb_ram)

        self.cb_ram0 = QComboBox()
        for mb in (2, 4, 8, 16, 32, 48, 64, 96, 128):
            self.cb_ram0.addItem('%d MB%s' % (mb, ' (stock)' if mb == 128 else ''), mb)
        self.cb_ram0.currentIndexChanged.connect(self.refresh_enabled)
        f.addRow('MIU0 bank', self.cb_ram0)

        self.sp_pm = QSpinBox()
        self.sp_pm.setRange(1, 4096)
        self.sp_pm.valueChanged.connect(self.refresh_enabled)
        f.addRow('PM51 divider', self.sp_pm)

        self.sp_or = QSpinBox()
        self.sp_or.setRange(1, 4096)
        self.sp_or.valueChanged.connect(self.refresh_enabled)
        f.addRow('OR1K divider', self.sp_or)
        adv_lay.addWidget(g)

        g = QGroupBox('Performance & Board Flags')
        f = QFormLayout(g)
        f.setVerticalSpacing(8)
        self.chk_fastjit = QCheckBox('Fast JIT (3-5x faster interpreter on custom firmware)')
        f.addRow(self.chk_fastjit)
        self.cb_bringup = QComboBox()
        self.cb_bringup.addItem('Manta (clean, no Blaupunkt flags)', 'manta')
        self.cb_bringup.addItem('Blaupunkt / OKbin (exploratory BP flags)', 'blaupunkt')
        self.cb_bringup.addItem('None (raw profile only)', 'none')
        f.addRow('Bring-up flags', self.cb_bringup)
        self.ed_nv = QLineEdit()
        self.ed_nv.setPlaceholderText('optional NVRAM file')
        f.addRow('NVRAM', self.ed_nv)
        adv_lay.addWidget(g)
        adv_lay.addStretch(1)

        adv_scroll = QScrollArea()
        adv_scroll.setWidgetResizable(True)
        adv_scroll.setFrameShape(QFrame.NoFrame)
        adv_scroll.setWidget(adv_host)
        self.left_tabs.addTab(adv_scroll, 'Hardware')

        self.left_tabs.currentChanged.connect(lambda idx: self.refresh_flags_ui() if idx == 1 else None)

        dock.setWidget(self.left_tabs)
        dock.setMinimumWidth(340)
        dock.setMaximumWidth(440)
        self.addDockWidget(Qt.LeftDockWidgetArea, dock)
        self.dock_machine = dock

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
                item.setForeground(QColor('#6e7681'))
            self.list_flags.addItem(item)

        for entry in customs:
            item = QListWidgetItem('[custom] ' + entry)
            item.setFlags(item.flags() | Qt.ItemIsUserCheckable)
            item.setCheckState(Qt.Checked)
            item.setForeground(QColor(ACCENT))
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
                item.setForeground(QColor('#e6edf3'))
            else:
                dis.add(key)
                item.setForeground(QColor('#6e7681'))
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

    # ------------------------------------------------------------------ Right Dock & Log Dock
    def _build_remote_dock(self):
        dock = QDockWidget('Remote')
        dock.setFeatures(QDockWidget.DockWidgetMovable | QDockWidget.DockWidgetFloatable)
        host = QWidget()
        lay = QVBoxLayout(host)
        lay.setContentsMargins(10, 10, 10, 10)
        lay.setSpacing(8)
        self.remote = RemoteWidget(self.keymap_fns)
        self.remote.keyPressed.connect(self.remote_key)
        lay.addWidget(self.remote, 1)

        self.lbl_remote = QLabel('')
        self.lbl_remote.setObjectName('dim')
        self.lbl_remote.setWordWrap(True)
        lay.addWidget(self.lbl_remote)

        self.mstar_pages_widget = QWidget()
        row = QHBoxLayout(self.mstar_pages_widget)
        row.setContentsMargins(0, 0, 0, 0)
        row.setSpacing(6)
        for text, fn in (('OSK (K)', 'OSK'), ('Net (N)', 'NET'), ('Web (B)', 'BROWSER')):
            b = QPushButton(text)
            b.setObjectName('subtle')
            b.clicked.connect(lambda _=False, f=fn: self.remote_key(f))
            row.addWidget(b)
        lay.addWidget(self.mstar_pages_widget)

        dock.setWidget(host)
        dock.setMinimumWidth(260)
        dock.setMaximumWidth(320)
        self.addDockWidget(Qt.RightDockWidgetArea, dock)
        self.dock_remote = dock

    def _build_log_dock(self):
        dock = QDockWidget('Log')
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(2000)
        self.log.setFont(QFont('Consolas', 9))
        dock.setWidget(self.log)
        self.addDockWidget(Qt.BottomDockWidgetArea, dock)
        dock.visibilityChanged.connect(lambda vis: self.btn_log.setChecked(vis))
        dock.hide()
        self.dock_log = dock

    def _build_menu(self):
        mb = self.menuBar()
        fm = mb.addMenu('&File')
        for text, fn, sc in (
            ('Open firmware image…', self.browse_firmware, 'Ctrl+O'),
            ('Save screenshot…', self.save_picture, 'Ctrl+S'),
            ('Copy screenshot', self.copy_picture, 'Ctrl+C'),
        ):
            a = QAction(text, self)
            a.setShortcut(sc)
            a.triggered.connect(fn)
            fm.addAction(a)
        fm.addSeparator()
        for text, fn in (('Save profile…', self.save_profile), ('Load profile…', self.load_profile)):
            a = QAction(text, self)
            a.triggered.connect(fn)
            fm.addAction(a)
        fm.addSeparator()
        a = QAction('Quit', self)
        a.setShortcut('Ctrl+Q')
        a.triggered.connect(self.close)
        fm.addAction(a)

        mm = mb.addMenu('&Machine')
        for text, fn, sc in (
            ('Start', self.start, 'F5'),
            ('Stop', self.session.stop, 'Shift+F5'),
            ('Restart', self.restart, 'Ctrl+F5'),
            ('Pause / Resume', lambda: self.btn_pause.toggle(), 'Ctrl+P'),
        ):
            a = QAction(text, self)
            a.setShortcut(sc)
            a.triggered.connect(fn)
            mm.addAction(a)

        vm = mb.addMenu('&View')
        a = QAction('Always on top', self)
        a.setCheckable(True)
        a.toggled.connect(self.toggle_on_top)
        vm.addAction(a)
        a = QAction('Full screen', self)
        a.setShortcut('F11')
        a.triggered.connect(self.toggle_fullscreen)
        vm.addAction(a)
        vm.addSeparator()
        for dock in (self.dock_machine, self.dock_remote, self.dock_log):
            vm.addAction(dock.toggleViewAction())

        hm = mb.addMenu('&Help')
        a = QAction('Keyboard bindings', self)
        a.triggered.connect(self.show_bindings)
        hm.addAction(a)
        a = QAction('About', self)
        a.triggered.connect(self.about)
        hm.addAction(a)
        import updater   # Help > Check for updates; quiet start-up check in the installed build
        updater.install(self, hm)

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
        self.setWindowTitle('TV Firmware Emulator %s — %s' % (VERSION, BOARDS[new]['label']))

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
        return s

    def is_original(self):
        fw = self.ed_fw.text().strip() or str(REPO / 'work' / 'firmware-original.bin')
        try:
            return original_sha() != '' and sha256_file(fw) == original_sha()
        except OSError:
            return False

    def has_stock_code(self):
        fw = self.ed_fw.text().strip() or str(REPO / 'work' / 'firmware-original.bin')
        return code_matches_original(fw)

    def firmware_changed(self):
        fw = self.ed_fw.text().strip() or str(REPO / 'work' / 'firmware-original.bin')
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
        if hasattr(self, 'inputs_panel'):
            self.inputs_panel.setVisible((not is_sunplus) and self.btn_inputs.isChecked())
        if hasattr(self, 'btn_inputs'):
            self.btn_inputs.setVisible(not is_sunplus)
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

    def on_state(self, state):
        styles = {
            'idle': ('● Idle', '#8b949e'),
            'starting': ('● Starting…', '#fbbf24'),
            'running': ('● Running', '#4ade80'),
            'stopped': ('● Stopped', '#f87171'),
        }
        txt, col = styles.get(state, (state, '#8b949e'))
        self.state_label.setText(txt)
        self.state_label.setStyleSheet('color: %s; font-weight: 600;' % col)
        running = state in ('starting', 'running')
        self.btn_start.setEnabled(not running)
        self.btn_stop.setEnabled(running)
        self.btn_pause.setEnabled(running)
        if not running and self.btn_pause.isChecked():
            self.btn_pause.setChecked(False)
        self.btn_restart.setEnabled(True)
        if state == 'stopped' and self.display.image is None:
            self.display.set_message('Emulator stopped before showing a picture', 'See the Log panel below for details')
            self.dock_log.show()

    def on_frame(self, img):
        self.display.smooth = self.chk_smooth.isChecked()
        self.display.set_image(img)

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
        self.btn_pause.setText('▶  Resume' if on else '❚❚  Pause')
        if on:
            self.speed_label.setText('  paused')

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

    def toggle_fullscreen(self):
        self.showNormal() if self.isFullScreen() else self.showFullScreen()

    def save_picture(self):
        if not self.display.image:
            return
        p, _ = QFileDialog.getSaveFileName(self, 'Save screenshot', 'manta-%s.png' % time.strftime('%Y%m%d-%H%M%S'), 'PNG (*.png)')
        if p:
            self.display.image.save(p)

    def copy_picture(self):
        if self.display.image:
            QGuiApplication.clipboard().setImage(self.display.image)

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
        QMessageBox.about(
            self, 'About',
            '<b>Manta LCD4214 Emulator %s</b><br>'
            'MStar MSD309 / Titania4 original-firmware emulator & live control centre.<br>'
            'Viewport: %s' % (VERSION, 'GPU (QOpenGLWidget)' if _GPU_VIEWPORT else 'Software'),
        )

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
    app = QApplication(sys.argv)
    app.setStyle('Fusion')
    pal = QPalette()
    pal.setColor(QPalette.Window, QColor('#0d1017'))
    pal.setColor(QPalette.WindowText, QColor('#e6edf3'))
    pal.setColor(QPalette.Base, QColor('#0b0e14'))
    pal.setColor(QPalette.Text, QColor('#e6edf3'))
    pal.setColor(QPalette.Button, QColor('#1d2433'))
    pal.setColor(QPalette.ButtonText, QColor('#e6edf3'))
    pal.setColor(QPalette.Highlight, QColor(ACCENT))
    pal.setColor(QPalette.HighlightedText, QColor('#091017'))
    app.setPalette(pal)
    app.setStyleSheet(STYLE)
    w = MainWindow()
    w.show()
    sys.exit(app.exec())


if __name__ == '__main__':
    main()
