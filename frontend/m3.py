"""Material 3 look for the Qt control centre: colour schemes, one stylesheet built from them, vector icons and a few M3 widgets.

The colour schemes are the same as the Android app's fallback palette (android/.../ui/Theme.kt): the firmware's own menu blue with its lime highlight,
filled out to the full M3 token set. Everything here is presentation only; no emulator behaviour lives in this module.

Icons are Material Symbols paths (Apache License 2.0, Google) rendered with QtSvg, so nothing depends on an icon font being installed.
"""
import os
import tempfile

from PySide6.QtCore import (
    QByteArray, QEasingCurve, QPointF, QPropertyAnimation, QRectF, QSize, Qt, QTimer, Property, Signal,
)
from PySide6.QtGui import QColor, QFont, QFontMetrics, QIcon, QPainter, QPainterPath, QPalette, QPixmap
from PySide6.QtSvg import QSvgRenderer
from PySide6.QtWidgets import (
    QAbstractButton, QApplication, QCheckBox, QFrame, QGraphicsOpacityEffect, QHBoxLayout, QLabel, QPushButton,
    QSizePolicy, QVBoxLayout, QWidget,
)

# ---------------------------------------------------------------------------------------------------------------- colour schemes
DARK = dict(
    primary='#84CFFF', on_primary='#00344C', primary_container='#004C6C', on_primary_container='#C7E7FF',
    secondary='#B5CCB9', on_secondary='#213528', secondary_container='#374B3D', on_secondary_container='#D1E8D5',
    tertiary='#C3CE5F', on_tertiary='#2F3300', tertiary_container='#444B00', on_tertiary_container='#DFEA7A',
    error='#FFB4AB', on_error='#690005', error_container='#93000A', on_error_container='#FFDAD6',
    surface='#0F1417', on_surface='#DEE3E7', on_surface_variant='#C0C7CD',
    surface_dim='#0F1417', surface_bright='#353A3D',
    surface_container_lowest='#0A0F12', surface_container_low='#171C1F', surface_container='#1B2024',
    surface_container_high='#252B2E', surface_container_highest='#303539',
    outline='#8A9297', outline_variant='#40484D', inverse_surface='#DEE3E7', inverse_on_surface='#2C3134',
    inverse_primary='#00658E', scrim='#000000',
    success='#7DDC96', success_container='#0F5229', on_success_container='#99F8B0',
    warning='#F6BE5C', warning_container='#5C4100', on_warning_container='#FFDEA8',
)
LIGHT = dict(
    primary='#00658E', on_primary='#FFFFFF', primary_container='#C7E7FF', on_primary_container='#001E2E',
    secondary='#4F6354', on_secondary='#FFFFFF', secondary_container='#D1E8D5', on_secondary_container='#0C1F13',
    tertiary='#5B6300', on_tertiary='#FFFFFF', tertiary_container='#DFEA7A', on_tertiary_container='#1A1E00',
    error='#BA1A1A', on_error='#FFFFFF', error_container='#FFDAD6', on_error_container='#410002',
    surface='#F7F9FC', on_surface='#171C1F', on_surface_variant='#40484D',
    surface_dim='#D7DADD', surface_bright='#F7F9FC',
    surface_container_lowest='#FFFFFF', surface_container_low='#F1F4F7', surface_container='#EBEEF2',
    surface_container_high='#E5E8EC', surface_container_highest='#DFE3E6',
    outline='#70787D', outline_variant='#C0C7CD', inverse_surface='#2C3134', inverse_on_surface='#EEF1F4',
    inverse_primary='#84CFFF', scrim='#000000',
    success='#1B6D3A', success_container='#A4F4B6', on_success_container='#00210C',
    warning='#7C5800', warning_container='#FFDEA8', on_warning_container='#271900',
)

S = dict(DARK)          # the active scheme; widgets that paint themselves read it at paint time
_mode = 'dark'
_listeners = []


def is_dark():
    return _mode == 'dark'


def on_theme_changed(fn):
    """fn() is called after every theme switch (for widgets that cache colours or icons)."""
    _listeners.append(fn)


def mix(a, b, t):
    """Blend colour a towards b by t (0..1): the M3 state-layer rule (hover 8 %, pressed 12 %)."""
    ca, cb = QColor(a), QColor(b)
    return QColor(
        round(ca.red() + (cb.red() - ca.red()) * t),
        round(ca.green() + (cb.green() - ca.green()) * t),
        round(ca.blue() + (cb.blue() - ca.blue()) * t),
    ).name()


def alpha(c, a):
    q = QColor(c)
    return 'rgba(%d, %d, %d, %d)' % (q.red(), q.green(), q.blue(), round(a * 255))


# ---------------------------------------------------------------------------------------------------------------- icons
ICONS = {
    'tv': 'M21 3H3c-1.1 0-2 .9-2 2v12c0 1.1.9 2 2 2h5v2h8v-2h5c1.1 0 1.99-.9 1.99-2L23 5c0-1.1-.9-2-2-2zm0 14H3V5h18v12z',
    'input': 'M21 3.01H3c-1.1 0-2 .9-2 2V9h2V4.99h18v14.03H3V15H1v4.01c0 1.1.9 1.98 2 1.98h18c1.1 0 2-.88 2-1.98v-14c0-1.11-.9-2-2-2zM11 16l4-4-4-4v3H1v2h10v3z',
    'tune': 'M3 17v2h6v-2H3zM3 5v2h10V5H3zm10 16v-2h8v-2h-8v-2h-2v6h2zM7 9v2H3v2h4v2h2V9H7zm14 4v-2H11v2h10zm-6-4h2V7h4V5h-4V3h-2v6z',
    'flag': 'M14.4 6L14 4H5v17h2v-7h5.6l.4 2h7V6z',
    'memory': 'M15 9H9v6h6V9zm-2 4h-2v-2h2v2zm8-2V9h-2V7c0-1.1-.9-2-2-2h-2V3h-2v2h-2V3H9v2H7c-1.1 0-2 .9-2 2v2H3v2h2v2H3v2h2v2c0 1.1.9 2 2 2h2v2h2v-2h2v2h2v-2h2c1.1 0 2-.9 2-2v-2h2v-2h-2v-2h2zm-4 6H7V7h10v10z',
    'article': 'M19 3H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2zm-5 14H7v-2h7v2zm3-4H7v-2h10v2zm0-4H7V7h10v2z',
    'info': 'M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm1 15h-2v-6h2v6zm0-8h-2V7h2v2z',
    'play': 'M8 5v14l11-7z',
    'stop': 'M6 6h12v12H6z',
    'pause': 'M6 19h4V5H6v14zm8-14v14h4V5h-4z',
    'restart': 'M17.65 6.35C16.2 4.9 14.21 4 12 4c-4.42 0-7.99 3.58-7.99 8s3.57 8 7.99 8c3.73 0 6.84-2.55 7.73-6h-2.08c-.82 2.33-3.04 4-5.65 4-3.31 0-6-2.69-6-6s2.69-6 6-6c1.66 0 3.14.69 4.22 1.78L13 11h7V4l-2.35 2.35z',
    'camera': 'M12 15.2A3.2 3.2 0 1 0 12 8.8a3.2 3.2 0 0 0 0 6.4zM9 2 7.17 4H4c-1.1 0-2 .9-2 2v12c0 1.1.9 2 2 2h16c1.1 0 2-.9 2-2V6c0-1.1-.9-2-2-2h-3.17L15 2H9zm3 15c-2.76 0-5-2.24-5-5s2.24-5 5-5 5 2.24 5 5-2.24 5-5 5z',
    'fullscreen': 'M7 14H5v5h5v-2H7v-3zm-2-4h2V7h3V5H5v5zm12 7h-3v2h5v-5h-2v3zM14 5v2h3v3h2V5h-5z',
    'remote': 'M15 9H9c-.55 0-1 .45-1 1v12c0 .55.45 1 1 1h6c.55 0 1-.45 1-1V10c0-.55-.45-1-1-1zm-3 6c-1.1 0-2-.9-2-2s.9-2 2-2 2 .9 2 2-.9 2-2 2zM7.05 6.05l1.41 1.41C9.37 6.56 10.62 6 12 6s2.63.56 3.54 1.46l1.41-1.41C15.68 4.78 13.93 4 12 4s-3.68.78-4.95 2.05zM12 0C8.96 0 6.21 1.23 4.22 3.22l1.41 1.41C7.26 3.01 9.51 2 12 2s4.74 1.01 6.36 2.64l1.41-1.41C17.79 1.23 15.04 0 12 0z',
    'more': 'M12 8c1.1 0 2-.9 2-2s-.9-2-2-2-2 .9-2 2 .9 2 2 2zm0 2c-1.1 0-2 .9-2 2s.9 2 2 2 2-.9 2-2-.9-2-2-2zm0 6c-1.1 0-2 .9-2 2s.9 2 2 2 2-.9 2-2-.9-2-2-2z',
    'dark': 'M12 3c-4.97 0-9 4.03-9 9s4.03 9 9 9 9-4.03 9-9c0-.46-.04-.92-.1-1.36-.98 1.37-2.58 2.26-4.4 2.26-2.98 0-5.4-2.42-5.4-5.4 0-1.81.89-3.42 2.26-4.4-.44-.06-.9-.1-1.36-.1z',
    'light': 'M12 7c-2.76 0-5 2.24-5 5s2.24 5 5 5 5-2.24 5-5-2.24-5-5-5zM2 13h2c.55 0 1-.45 1-1s-.45-1-1-1H2c-.55 0-1 .45-1 1s.45 1 1 1zm18 0h2c.55 0 1-.45 1-1s-.45-1-1-1h-2c-.55 0-1 .45-1 1s.45 1 1 1zM11 2v2c0 .55.45 1 1 1s1-.45 1-1V2c0-.55-.45-1-1-1s-1 .45-1 1zm0 18v2c0 .55.45 1 1 1s1-.45 1-1v-2c0-.55-.45-1-1-1s-1 .45-1 1zM5.99 4.58a.996.996 0 0 0-1.41 0 .996.996 0 0 0 0 1.41l1.06 1.06c.39.39 1.03.39 1.41 0s.39-1.03 0-1.41L5.99 4.58zm12.37 12.37a.996.996 0 0 0-1.41 0 .996.996 0 0 0 0 1.41l1.06 1.06c.39.39 1.03.39 1.41 0a.996.996 0 0 0 0-1.41l-1.06-1.06zm1.06-10.96a.996.996 0 0 0 0-1.41.996.996 0 0 0-1.41 0l-1.06 1.06c-.39.39-.39 1.03 0 1.41s1.03.39 1.41 0l1.06-1.06zM7.05 18.36a.996.996 0 0 0 0-1.41.996.996 0 0 0-1.41 0l-1.06 1.06c-.39.39-.39 1.03 0 1.41s1.03.39 1.41 0l1.06-1.06z',
    'keyboard': 'M20 5H4c-1.1 0-1.99.9-1.99 2L2 17c0 1.1.9 2 2 2h16c1.1 0 2-.9 2-2V7c0-1.1-.9-2-2-2zm-9 3h2v2h-2V8zm0 3h2v2h-2v-2zM8 8h2v2H8V8zm0 3h2v2H8v-2zm-1 2H5v-2h2v2zm0-3H5V8h2v2zm9 7H8v-2h8v2zm0-4h-2v-2h2v2zm0-3h-2V8h2v2zm3 3h-2v-2h2v2zm0-3h-2V8h2v2z',
    'mouse': 'M13 1.07V9h7c0-4.08-3.05-7.44-7-7.93zM4 15c0 4.42 3.58 8 8 8s8-3.58 8-8v-4H4v4zm7-13.93C7.05 1.56 4 4.92 4 9h7V1.07z',
    'folder': 'M10 4H4c-1.1 0-1.99.9-1.99 2L2 18c0 1.1.9 2 2 2h16c1.1 0 2-.9 2-2V8c0-1.1-.9-2-2-2h-8l-2-2z',
    'file': 'M6 2c-1.1 0-1.99.9-1.99 2L4 20c0 1.1.89 2 1.99 2H18c1.1 0 2-.9 2-2V8l-6-6H6zm7 7V3.5L18.5 9H13z',
    'add': 'M19 13h-6v6h-2v-6H5v-2h6V5h2v6h6v2z',
    'close': 'M19 6.41 17.59 5 12 10.59 6.41 5 5 6.41 10.59 12 5 17.59 6.41 19 12 13.41 17.59 19 19 17.59 13.41 12z',
    'delete': 'M6 19c0 1.1.9 2 2 2h8c1.1 0 2-.9 2-2V7H6v12zM19 4h-3.5l-1-1h-5l-1 1H5v2h14V4z',
    'check': 'M9 16.17 4.83 12l-1.42 1.41L9 19 21 7l-1.41-1.41z',
    'arrow_down': 'M7 10l5 5 5-5z',
    'arrow_up': 'M7 14l5-5 5 5z',
    'copy': 'M16 1H4c-1.1 0-2 .9-2 2v14h2V3h12V1zm3 4H8c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h11c1.1 0 2-.9 2-2V7c0-1.1-.9-2-2-2zm0 16H8V7h11v14z',
    'save': 'M17 3H5c-1.11 0-2 .9-2 2v14c0 1.1.89 2 2 2h14c1.1 0 2-.9 2-2V7l-4-4zm-5 16c-1.66 0-3-1.34-3-3s1.34-3 3-3 3 1.34 3 3-1.34 3-3 3zm3-10H5V5h10v4z',
    'update': 'M21 10.12h-6.78l2.74-2.82c-2.73-2.7-7.15-2.8-9.88-.1-2.73 2.71-2.73 7.08 0 9.79s7.15 2.71 9.88 0C18.32 15.65 19 14.08 19 12.1h2c0 1.98-.88 4.55-2.64 6.29-3.51 3.48-9.21 3.48-12.72 0-3.5-3.47-3.53-9.11-.02-12.58s9.14-3.47 12.65 0L21 3v7.12z',
    'usb': 'M15 7v4h1v2h-3V5h2l-3-4-3 4h2v8H8v-2.07c.7-.37 1.2-1.08 1.2-1.93 0-1.21-.99-2.2-2.2-2.2S4.8 7.79 4.8 9c0 .85.5 1.56 1.2 1.93V13c0 1.11.89 2 2 2h3v3.05c-.71.37-1.2 1.1-1.2 1.95a2.2 2.2 0 0 0 4.4 0c0-.85-.49-1.58-1.2-1.95V15h3c1.11 0 2-.89 2-2v-2h1V7h-4z',
    'hdmi': 'M18 7V4c0-1.1-.9-2-2-2H8c-1.1 0-2 .9-2 2v3H5v6l3 6v3h8v-3l3-6V7h-1zM8 4h8v3h-2V5h-1v2h-2V5h-1v2H8V4z',
    'antenna': 'M7.76 16.24C6.67 15.16 6 13.66 6 12s.67-3.16 1.76-4.24l1.42 1.42C8.45 9.9 8 10.9 8 12c0 1.1.45 2.1 1.17 2.83l-1.41 1.41zm8.48 0C17.33 15.16 18 13.66 18 12s-.67-3.16-1.76-4.24l-1.42 1.42C15.55 9.9 16 10.9 16 12c0 1.1-.45 2.1-1.17 2.83l1.41 1.41zM12 10c-1.1 0-2 .9-2 2s.9 2 2 2 2-.9 2-2-.9-2-2-2zm8 2c0 2.21-.9 4.21-2.35 5.65l1.42 1.42C20.88 17.26 22 14.76 22 12s-1.12-5.26-2.93-7.07l-1.42 1.42C19.1 7.79 20 9.79 20 12zM6.35 6.35 4.93 4.93C3.12 6.74 2 9.24 2 12s1.12 5.26 2.93 7.07l1.42-1.42C4.9 16.21 4 14.21 4 12s.9-4.21 2.35-5.65z',
    'dtv': 'M21 6h-7.59l3.29-3.29L16 2l-4 4-4-4-.71.71L10.59 6H3c-1.1 0-2 .89-2 2v12c0 1.1.9 2 2 2h18c1.1 0 2-.9 2-2V8c0-1.11-.9-2-2-2zm0 14H3V8h18v12zM9 10v8l7-4z',
    'image': 'M21 19V5c0-1.1-.9-2-2-2H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h14c1.1 0 2-.9 2-2zM8.5 13.5l2.5 3.01L14.5 12l4.5 6H5l3.5-4.5z',
    'search': 'M15.5 14h-.79l-.28-.27A6.47 6.47 0 0 0 16 9.5 6.5 6.5 0 1 0 9.5 16c1.61 0 3.09-.59 4.23-1.57l.27.28v.79l5 4.99L20.49 19l-4.99-5zm-6 0C7.01 14 5 11.99 5 9.5S7.01 5 9.5 5 14 7.01 14 9.5 11.99 14 9.5 14z',
    'volume': 'M3 9v6h4l5 5V4L7 9H3zm13.5 3A4.5 4.5 0 0 0 14 7.97v8.05c1.48-.73 2.5-2.25 2.5-4.02zM14 3.23v2.06c2.89.86 5 3.54 5 6.71s-2.11 5.85-5 6.71v2.06c4.01-.91 7-4.49 7-8.77s-2.99-7.86-7-8.77z',
    'power': 'M13 3h-2v10h2V3zm4.83 2.17-1.42 1.42C17.99 7.86 19 9.81 19 12c0 3.87-3.13 7-7 7s-7-3.13-7-7c0-2.19 1.01-4.14 2.58-5.42L6.17 5.17C4.23 6.82 3 9.26 3 12c0 4.97 4.03 9 9 9s9-4.03 9-9c0-2.74-1.23-5.18-3.17-6.83z',
}


def _svg(name, color):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path fill="%s" d="%s"/></svg>' % (QColor(color).name(), ICONS[name])).encode()


def pixmap(name, color, size=24, dpr=2.0):
    px = QPixmap(int(size * dpr), int(size * dpr))
    px.fill(Qt.transparent)
    p = QPainter(px)
    QSvgRenderer(QByteArray(_svg(name, color))).render(p, QRectF(0, 0, size * dpr, size * dpr))
    p.end()
    px.setDevicePixelRatio(dpr)
    return px


def icon(name, color=None, size=24, disabled_color=None):
    ic = QIcon()
    ic.addPixmap(pixmap(name, color or S['on_surface_variant'], size), QIcon.Normal)
    ic.addPixmap(pixmap(name, disabled_color or alpha_hex(S['on_surface'], 0.38), size), QIcon.Disabled)
    return ic


def alpha_hex(c, a):
    q = QColor(c)
    q.setAlphaF(a)
    return q


_ICON_DIR = os.path.join(tempfile.gettempdir(), 'manta-m3-icons')


def _icon_file(name, color):
    """Stylesheets can only load images from files: write small SVGs once per colour."""
    os.makedirs(_ICON_DIR, exist_ok=True)
    path = os.path.join(_ICON_DIR, '%s-%s.svg' % (name, QColor(color).name()[1:]))
    if not os.path.exists(path):
        with open(path, 'wb') as f:
            f.write(_svg(name, color))
    return path.replace('\\', '/')


# ---------------------------------------------------------------------------------------------------------------- stylesheet
def stylesheet(s=None):
    s = s or S
    hover = lambda base, layer: mix(base, layer, 0.08)      # noqa: E731
    press = lambda base, layer: mix(base, layer, 0.12)      # noqa: E731
    arrow = _icon_file('arrow_down', s['on_surface_variant'])
    arrow_up = _icon_file('arrow_up', s['on_surface_variant'])
    check = _icon_file('check', s['on_primary'])
    return f"""
* {{ font-family: 'Segoe UI Variable Text', 'Segoe UI', 'Roboto', sans-serif; font-size: 13px; }}
QMainWindow, QWidget#root, QStackedWidget, QScrollArea, QScrollArea > QWidget > QWidget#page {{ background: {s['surface']}; color: {s['on_surface']}; }}
QWidget {{ color: {s['on_surface']}; }}
QToolTip {{ background: {s['inverse_surface']}; color: {s['inverse_on_surface']}; border: none; border-radius: 4px; padding: 4px 8px; }}

QLabel {{ background: transparent; }}
QLabel#display {{ font-size: 28px; font-weight: 400; color: {s['on_surface']}; }}
QLabel#headline {{ font-size: 22px; font-weight: 400; color: {s['on_surface']}; }}
QLabel#title {{ font-size: 16px; font-weight: 600; color: {s['on_surface']}; }}
QLabel#titleSmall {{ font-size: 14px; font-weight: 600; color: {s['on_surface']}; }}
QLabel#label {{ font-size: 12px; font-weight: 600; color: {s['on_surface_variant']}; letter-spacing: 0.5px; }}
QLabel#dim, QLabel#supporting {{ color: {s['on_surface_variant']}; font-size: 12px; }}
QLabel#overline {{ color: {s['primary']}; font-size: 12px; font-weight: 600; letter-spacing: 0.5px; }}

QFrame#card {{ background: {s['surface_container_low']}; border: none; border-radius: 12px; }}
QFrame#cardOutlined {{ background: {s['surface']}; border: 1px solid {s['outline_variant']}; border-radius: 12px; }}
QFrame#cardFilled {{ background: {s['surface_container_highest']}; border: none; border-radius: 12px; }}
QFrame#hero {{ background: {s['primary_container']}; border: none; border-radius: 28px; }}
QFrame#hero QLabel {{ color: {s['on_primary_container']}; }}
QFrame#sheet {{ background: {s['surface_container_low']}; border: none; border-radius: 16px; }}
QFrame#tvFrame {{ background: #000000; border: none; border-radius: 16px; }}
QFrame#divider {{ background: {s['outline_variant']}; border: none; max-height: 1px; min-height: 1px; }}
QFrame#appbar {{ background: {s['surface']}; border: none; }}

/* ---- buttons: default = filled tonal ---- */
QPushButton {{
    background: {s['secondary_container']}; color: {s['on_secondary_container']};
    border: none; border-radius: 20px; padding: 0 20px; min-height: 40px; font-weight: 600;
}}
QPushButton:hover {{ background: {hover(s['secondary_container'], s['on_secondary_container'])}; }}
QPushButton:pressed {{ background: {press(s['secondary_container'], s['on_secondary_container'])}; }}
QPushButton:checked {{ background: {s['primary']}; color: {s['on_primary']}; }}
QPushButton:disabled {{ background: {alpha(s['on_surface'], 0.12)}; color: {alpha(s['on_surface'], 0.38)}; }}

QPushButton#filled {{ background: {s['primary']}; color: {s['on_primary']}; }}
QPushButton#filled:hover {{ background: {hover(s['primary'], s['on_primary'])}; }}
QPushButton#filled:pressed {{ background: {press(s['primary'], s['on_primary'])}; }}
QPushButton#filled:disabled {{ background: {alpha(s['on_surface'], 0.12)}; color: {alpha(s['on_surface'], 0.38)}; }}

QPushButton#outlined, QPushButton#danger {{ background: transparent; color: {s['primary']}; border: 1px solid {s['outline']}; }}
QPushButton#outlined:hover {{ background: {alpha(s['primary'], 0.08)}; }}
QPushButton#outlined:pressed {{ background: {alpha(s['primary'], 0.12)}; }}
QPushButton#outlined:disabled, QPushButton#danger:disabled {{ background: transparent; color: {alpha(s['on_surface'], 0.38)}; border-color: {alpha(s['on_surface'], 0.12)}; }}
QPushButton#danger {{ color: {s['error']}; }}
QPushButton#danger:hover {{ background: {alpha(s['error'], 0.08)}; }}

QPushButton#text {{ background: transparent; color: {s['primary']}; padding: 0 12px; }}
QPushButton#text:hover {{ background: {alpha(s['primary'], 0.08)}; }}
QPushButton#text:pressed {{ background: {alpha(s['primary'], 0.12)}; }}
QPushButton#text:disabled {{ color: {alpha(s['on_surface'], 0.38)}; }}

QPushButton#icon {{ background: transparent; border-radius: 20px; padding: 0; min-width: 40px; max-width: 40px; min-height: 40px; max-height: 40px; }}
QPushButton#icon:hover {{ background: {alpha(s['on_surface_variant'], 0.08)}; }}
QPushButton#icon:pressed {{ background: {alpha(s['on_surface_variant'], 0.12)}; }}
QPushButton#icon:checked {{ background: {s['secondary_container']}; }}
QPushButton#icon::menu-indicator {{ image: none; width: 0; }}
QPushButton#iconTonal {{ border-radius: 20px; padding: 0; min-width: 40px; max-width: 40px; min-height: 40px; max-height: 40px; }}

QPushButton#chip {{
    background: transparent; color: {s['on_surface_variant']}; border: 1px solid {s['outline']};
    border-radius: 8px; padding: 0 12px; min-height: 32px; max-height: 32px; font-weight: 600;
}}
QPushButton#chip:hover {{ background: {alpha(s['on_surface_variant'], 0.08)}; }}
QPushButton#chip:checked {{ background: {s['secondary_container']}; color: {s['on_secondary_container']}; border-color: {s['secondary_container']}; }}

QPushButton#segment, QPushButton#segmentLeft, QPushButton#segmentRight {{
    background: transparent; color: {s['on_surface']}; border: 1px solid {s['outline']}; border-radius: 0;
    min-height: 38px; max-height: 38px; padding: 0 14px;
}}
QPushButton#segmentLeft {{ border-top-left-radius: 20px; border-bottom-left-radius: 20px; }}
QPushButton#segmentRight {{ border-top-right-radius: 20px; border-bottom-right-radius: 20px; border-left: none; }}
QPushButton#segment {{ border-left: none; }}
QPushButton#segment:hover, QPushButton#segmentLeft:hover, QPushButton#segmentRight:hover {{ background: {alpha(s['on_surface'], 0.08)}; }}
QPushButton#segment:checked, QPushButton#segmentLeft:checked, QPushButton#segmentRight:checked {{
    background: {s['secondary_container']}; color: {s['on_secondary_container']};
}}

QPushButton#fab {{
    background: {s['primary_container']}; color: {s['on_primary_container']}; border-radius: 16px;
    min-height: 56px; padding: 0 20px; font-size: 14px;
}}
QPushButton#fab:hover {{ background: {hover(s['primary_container'], s['on_primary_container'])}; }}

/* ---- text fields (outlined) ---- */
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox {{
    background: transparent; color: {s['on_surface']};
    border: 1px solid {s['outline']}; border-radius: 6px; padding: 0 10px; min-height: 36px;
    selection-background-color: {s['primary']}; selection-color: {s['on_primary']};
}}
QLineEdit:hover, QComboBox:hover, QSpinBox:hover, QDoubleSpinBox:hover {{ border-color: {s['on_surface']}; }}
QLineEdit:focus, QComboBox:focus, QComboBox:on, QSpinBox:focus, QDoubleSpinBox:focus {{ border: 2px solid {s['primary']}; padding: 0 9px; }}
QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled {{
    color: {alpha(s['on_surface'], 0.38)}; border-color: {alpha(s['on_surface'], 0.12)};
}}
QLineEdit#search {{ background: {s['surface_container_high']}; border: none; border-radius: 20px; padding: 0 18px; min-height: 40px; }}
QLineEdit#search:focus {{ border: none; padding: 0 18px; }}
QComboBox {{ padding-right: 30px; }}
QComboBox::drop-down {{ subcontrol-origin: padding; subcontrol-position: center right; width: 28px; border: none; }}
QComboBox::down-arrow {{ image: url({arrow}); width: 20px; height: 20px; }}
QComboBox QAbstractItemView {{
    background: {s['surface_container']}; color: {s['on_surface']}; border: none; border-radius: 4px; padding: 6px 0; outline: none;
    selection-background-color: {alpha(s['on_surface'], 0.10)}; selection-color: {s['on_surface']};
}}
QComboBox QAbstractItemView::item {{ min-height: 36px; padding: 0 12px; }}
QSpinBox, QDoubleSpinBox {{ padding-right: 24px; }}
QSpinBox::up-button, QDoubleSpinBox::up-button {{ subcontrol-position: top right; width: 22px; border: none; background: transparent; }}
QSpinBox::down-button, QDoubleSpinBox::down-button {{ subcontrol-position: bottom right; width: 22px; border: none; background: transparent; }}
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {{ image: url({arrow_up}); width: 16px; height: 16px; }}
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {{ image: url({arrow}); width: 16px; height: 16px; }}

QPlainTextEdit, QListWidget {{
    background: {s['surface_container_lowest']}; color: {s['on_surface']}; border: 1px solid {s['outline_variant']}; border-radius: 12px; padding: 6px;
    selection-background-color: {s['primary']}; selection-color: {s['on_primary']};
}}
QListWidget {{ outline: none; }}
QListWidget::item {{ min-height: 32px; padding: 0 8px; border-radius: 8px; }}
QListWidget::item:hover {{ background: {alpha(s['on_surface'], 0.06)}; }}
QListWidget::item:selected {{ background: {s['secondary_container']}; color: {s['on_secondary_container']}; }}
QListWidget::indicator {{ width: 18px; height: 18px; border: 2px solid {s['on_surface_variant']}; border-radius: 3px; background: transparent; }}
QListWidget::indicator:checked {{ background: {s['primary']}; border-color: {s['primary']}; image: url({check}); }}

QCheckBox {{ spacing: 12px; color: {s['on_surface']}; background: transparent; min-height: 32px; }}
QCheckBox::indicator {{ width: 18px; height: 18px; border: 2px solid {s['on_surface_variant']}; border-radius: 3px; background: transparent; }}
QCheckBox::indicator:hover {{ border-color: {s['on_surface']}; }}
QCheckBox::indicator:checked {{ background: {s['primary']}; border-color: {s['primary']}; image: url({check}); }}

/* ---- tabs (M3 primary tabs) ---- */
QTabWidget::pane {{ border: none; background: transparent; top: 0; }}
QTabWidget::tab-bar {{ alignment: left; }}
QTabBar {{ background: transparent; qproperty-drawBase: 0; }}
QTabBar::tab {{
    background: transparent; color: {s['on_surface_variant']}; padding: 0 20px; min-height: 48px; min-width: 90px;
    border: none; border-bottom: 1px solid {s['outline_variant']}; font-weight: 600;
}}
QTabBar::tab:hover {{ background: {alpha(s['on_surface'], 0.08)}; color: {s['on_surface']}; }}
QTabBar::tab:selected {{ color: {s['primary']}; border-bottom: 3px solid {s['primary']}; }}

QMenu {{ background: {s['surface_container']}; color: {s['on_surface']}; border: none; border-radius: 4px; padding: 8px 0; }}
QMenu::item {{ padding: 9px 28px 9px 16px; background: transparent; }}
QMenu::item:selected {{ background: {alpha(s['on_surface'], 0.08)}; }}
QMenu::item:disabled {{ color: {alpha(s['on_surface'], 0.38)}; }}
QMenu::separator {{ height: 1px; background: {s['outline_variant']}; margin: 8px 0; }}
QMenu::indicator {{ width: 18px; height: 18px; left: 6px; }}
QMenu::indicator:checked {{ image: url({_icon_file('check', s['on_surface'])}); }}

QScrollArea {{ border: none; background: transparent; }}
QScrollBar:vertical {{ background: transparent; width: 10px; margin: 2px; }}
QScrollBar::handle:vertical {{ background: {alpha(s['on_surface_variant'], 0.35)}; border-radius: 3px; min-height: 32px; margin: 0 2px; }}
QScrollBar::handle:vertical:hover {{ background: {alpha(s['on_surface_variant'], 0.6)}; }}
QScrollBar:horizontal {{ background: transparent; height: 10px; margin: 2px; }}
QScrollBar::handle:horizontal {{ background: {alpha(s['on_surface_variant'], 0.35)}; border-radius: 3px; min-width: 32px; margin: 2px 0; }}
QScrollBar::add-line, QScrollBar::sub-line {{ width: 0; height: 0; }}
QScrollBar::add-page, QScrollBar::sub-page {{ background: transparent; }}
QSplitter::handle {{ background: transparent; }}

/* ---- status chips / badges ---- */
QLabel#badge_good, QLabel#badge_warn, QLabel#badge_bad, QLabel#badge_info {{ border-radius: 8px; padding: 6px 10px; font-size: 12px; font-weight: 600; }}
QLabel#badge_good {{ background: {s['success_container']}; color: {s['on_success_container']}; }}
QLabel#badge_warn {{ background: {s['warning_container']}; color: {s['on_warning_container']}; }}
QLabel#badge_bad {{ background: {s['error_container']}; color: {s['on_error_container']}; }}
QLabel#badge_info {{ background: {s['secondary_container']}; color: {s['on_secondary_container']}; }}
QLabel#pill_exp {{ background: {s['tertiary_container']}; color: {s['on_tertiary_container']}; border-radius: 8px; padding: 4px 10px; font-size: 11px; font-weight: 700; }}
QLabel#statusChip {{ background: {s['surface_container_high']}; color: {s['on_surface_variant']}; border-radius: 8px; padding: 6px 12px; font-size: 12px; font-weight: 600; }}
QLabel#snackbar {{ background: {s['inverse_surface']}; color: {s['inverse_on_surface']}; border-radius: 4px; padding: 14px 16px; font-size: 13px; }}
QFrame#snackbarFrame {{ background: {s['inverse_surface']}; border-radius: 4px; }}
QFrame#snackbarFrame QLabel {{ color: {s['inverse_on_surface']}; }}
QFrame#snackbarFrame QPushButton {{ background: transparent; color: {s['inverse_primary']}; min-height: 36px; padding: 0 10px; }}
"""


def palette(s=None):
    s = s or S
    pal = QPalette()
    for role, key in (
        (QPalette.Window, 'surface'), (QPalette.WindowText, 'on_surface'), (QPalette.Base, 'surface_container_lowest'),
        (QPalette.AlternateBase, 'surface_container'), (QPalette.Text, 'on_surface'), (QPalette.Button, 'surface_container_high'),
        (QPalette.ButtonText, 'on_surface'), (QPalette.Highlight, 'primary'), (QPalette.HighlightedText, 'on_primary'),
        (QPalette.ToolTipBase, 'inverse_surface'), (QPalette.ToolTipText, 'inverse_on_surface'), (QPalette.PlaceholderText, 'on_surface_variant'),
        (QPalette.Link, 'primary'),
    ):
        pal.setColor(role, QColor(s[key]))
    pal.setColor(QPalette.Disabled, QPalette.Text, alpha_hex(s['on_surface'], 0.38))
    pal.setColor(QPalette.Disabled, QPalette.WindowText, alpha_hex(s['on_surface'], 0.38))
    pal.setColor(QPalette.Disabled, QPalette.ButtonText, alpha_hex(s['on_surface'], 0.38))
    return pal


def system_is_dark():
    try:
        return QApplication.styleHints().colorScheme() == Qt.ColorScheme.Dark
    except AttributeError:      # Qt < 6.5
        return QApplication.palette().color(QPalette.Window).lightness() < 128


def apply(app, mode='system'):
    """Switch the whole app to 'dark', 'light' or 'system'. Returns the resolved mode."""
    global _mode
    resolved = mode if mode in ('dark', 'light') else ('dark' if system_is_dark() else 'light')
    _mode = resolved
    S.clear()
    S.update(DARK if resolved == 'dark' else LIGHT)
    app.setStyle('Fusion')
    app.setPalette(palette())
    app.setStyleSheet(stylesheet())
    for fn in list(_listeners):
        fn()
    return resolved


# ---------------------------------------------------------------------------------------------------------------- widgets
def label(text, kind='', wrap=False):
    lb = QLabel(text)
    if kind:
        lb.setObjectName(kind)
    lb.setWordWrap(wrap)
    return lb


def button(text, kind='', icon_name=None, tip=''):
    """kind: '' (filled tonal), filled, outlined, text, danger, chip, icon, iconTonal, fab, segment*."""
    b = QPushButton(text)
    if kind:
        b.setObjectName(kind)
    if tip:
        b.setToolTip(tip)
    b.setCursor(Qt.PointingHandCursor)
    if icon_name:
        _bind_icon(b, icon_name, kind)
    return b


_ICON_ROLE = {
    'filled': 'on_primary', 'outlined': 'primary', 'text': 'primary', 'danger': 'error', '': 'on_secondary_container',
    'iconTonal': 'on_secondary_container', 'fab': 'on_primary_container', 'chip': 'on_surface_variant', 'icon': 'on_surface_variant',
}


def _bind_icon(b, name, kind):
    role = _ICON_ROLE.get(kind, 'on_surface_variant')

    def refresh():
        ic = icon(name, S[role], 18 if kind not in ('icon', 'iconTonal', 'fab') else 24)
        if b.isCheckable() and kind in ('icon', 'chip', 'segment', 'segmentLeft', 'segmentRight', ''):
            ic.addPixmap(pixmap(name, S['on_secondary_container' if kind != '' else 'on_primary'], 18 if kind not in ('icon',) else 24),
                         QIcon.Normal, QIcon.On)
        b.setIcon(ic)
        b.setIconSize(QSize(18, 18) if kind not in ('icon', 'iconTonal', 'fab') else QSize(24, 24))

    b._m3_icon = name
    b._m3_refresh = refresh
    refresh()
    on_theme_changed(refresh)


def set_button_icon(b, name):
    """Change the icon of a button made with button(..., icon_name=...)."""
    if getattr(b, '_m3_icon', None) == name:
        return
    kind = b.objectName()
    b._m3_icon = name
    role = _ICON_ROLE.get(kind, 'on_surface_variant')

    def refresh():
        size = 18 if kind not in ('icon', 'iconTonal', 'fab') else 24
        b.setIcon(icon(b._m3_icon, S[role], size))
        b.setIconSize(QSize(size, size))

    b._m3_refresh = refresh
    refresh()
    on_theme_changed(lambda: b._m3_refresh())


class Card(QFrame):
    """An M3 card with an optional icon + title + supporting text header; add content to .body (a QVBoxLayout)."""

    def __init__(self, title='', supporting='', kind='card', icon_name=None, trailing=None):
        super().__init__()
        self.setObjectName(kind)
        self.setSizePolicy(QSizePolicy.Preferred, QSizePolicy.Maximum)
        lay = QVBoxLayout(self)
        lay.setContentsMargins(20, 16, 20, 18)
        lay.setSpacing(12)
        if title:
            head = QHBoxLayout()
            head.setSpacing(12)
            if icon_name:
                self._icon = QLabel()
                self._icon.setFixedSize(24, 24)
                self._icon_name = icon_name
                self._refresh_icon()
                on_theme_changed(self._refresh_icon)
                head.addWidget(self._icon, 0, Qt.AlignTop)
            col = QVBoxLayout()
            col.setSpacing(2)
            self.title_label = label(title, 'title')
            col.addWidget(self.title_label)
            if supporting:
                self.supporting_label = label(supporting, 'supporting', wrap=True)
                col.addWidget(self.supporting_label)
            head.addLayout(col, 1)
            if trailing is not None:
                head.addWidget(trailing, 0, Qt.AlignTop)
            lay.addLayout(head)
        self.body = QVBoxLayout()
        self.body.setSpacing(10)
        lay.addLayout(self.body)

    def _refresh_icon(self):
        self._icon.setPixmap(pixmap(self._icon_name, S['primary'], 24))


class FormRow(QWidget):
    """A label column + field, like an M3 list item with a trailing control. Keeps forms aligned without QFormLayout's tiny labels."""

    def __init__(self, text, field, supporting='', label_width=150):
        super().__init__()
        lay = QHBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(16)
        col = QVBoxLayout()
        col.setSpacing(0)
        lb = label(text, 'titleSmall')
        col.addWidget(lb)
        if supporting:
            col.addWidget(label(supporting, 'supporting', wrap=True))
        holder = QWidget()
        holder.setLayout(col)
        holder.setFixedWidth(label_width)
        lay.addWidget(holder, 0, Qt.AlignVCenter)
        if isinstance(field, QWidget):
            lay.addWidget(field, 1)
        else:
            lay.addLayout(field, 1)


class Switch(QCheckBox):
    """M3 switch: a QCheckBox (same signals and isChecked/setChecked) drawn as text + track + thumb, as an M3 list item."""

    def __init__(self, text='', supporting=''):
        super().__init__(text)
        self.supporting = supporting
        self._pos = 0.0
        self._anim = QPropertyAnimation(self, b'thumbPos', self)
        self._anim.setDuration(140)
        self._anim.setEasingCurve(QEasingCurve.OutCubic)
        self.toggled.connect(self._animate)
        self.setCursor(Qt.PointingHandCursor)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)

    def _animate(self, on):
        self._anim.stop()
        self._anim.setEndValue(1.0 if on else 0.0)
        self._anim.start()

    def getPos(self):
        return self._pos

    def setPos(self, v):
        self._pos = v
        self.update()

    thumbPos = Property(float, getPos, setPos)

    def setChecked(self, on):
        super().setChecked(on)
        self._anim.stop()
        self._pos = 1.0 if on else 0.0
        self.update()

    def sizeHint(self):
        fm = self.fontMetrics()
        h = 40 if not self.supporting else 56
        return QSize(fm.horizontalAdvance(self.text()) + 80, h)

    def minimumSizeHint(self):
        return QSize(120, self.sizeHint().height())

    def hitButton(self, pos):
        return self.rect().contains(pos)

    def heightForWidth(self, w):
        return self.sizeHint().height()

    def paintEvent(self, _e):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        on = self.isChecked()
        en = self.isEnabled()
        tw, th = 52, 32
        x0 = self.width() - tw - 2
        y0 = (self.height() - th) / 2
        track = QRectF(x0, y0, tw, th)
        t = self._pos
        if not en:
            track_c = alpha_hex(S['on_surface'], 0.12) if on else alpha_hex(S['surface_container_highest'], 0.12)
        else:
            track_c = QColor(mix(S['surface_container_highest'], S['primary'], t))
        p.setPen(Qt.NoPen if t > 0.5 else QColor(S['outline'] if en else alpha_hex(S['on_surface'], 0.12)))
        p.setBrush(track_c)
        p.drawRoundedRect(track.adjusted(1, 1, -1, -1), th / 2 - 1, th / 2 - 1)
        r = 8 + 4 * t
        if self.underMouse() and en:
            r += 1
        cx = x0 + 16 + (tw - 32) * t
        cy = y0 + th / 2
        if not en:
            thumb_c = alpha_hex(S['surface'], 1.0) if on else alpha_hex(S['on_surface'], 0.38)
        else:
            thumb_c = QColor(mix(S['outline'], S['on_primary'], t))
        p.setPen(Qt.NoPen)
        p.setBrush(thumb_c)
        p.drawEllipse(QPointF(cx, cy), r, r)
        if t > 0.6:
            pm = pixmap('check', S['on_primary_container'] if en else alpha_hex(S['on_surface'], 0.38), 16)
            p.drawPixmap(int(cx - 8), int(cy - 8), pm)
        # text: 14 px label, 12 px supporting line under it (pixel sizes: the stylesheet sets fonts in px, so point sizes read -1)
        text_rect = QRectF(0, 0, x0 - 16, self.height())
        f = QFont(self.font())
        f.setPixelSize(14)
        p.setPen(QColor(S['on_surface']) if en else alpha_hex(S['on_surface'], 0.38))
        p.setFont(f)
        if self.supporting:
            f2 = QFont(self.font())
            f2.setPixelSize(12)
            fm1, fm2 = QFontMetrics(f), QFontMetrics(f2)
            total = fm1.height() + 2 + fm2.height()
            y = (self.height() - total) / 2
            p.drawText(QRectF(0, y, text_rect.width(), fm1.height()), Qt.AlignLeft | Qt.AlignVCenter | Qt.TextSingleLine,
                       fm1.elidedText(self.text(), Qt.ElideRight, int(text_rect.width())))
            p.setFont(f2)
            p.setPen(QColor(S['on_surface_variant']) if en else alpha_hex(S['on_surface'], 0.38))
            p.drawText(QRectF(0, y + fm1.height() + 2, text_rect.width(), fm2.height()), Qt.AlignLeft | Qt.AlignVCenter | Qt.TextSingleLine,
                       fm2.elidedText(self.supporting, Qt.ElideRight, int(text_rect.width())))
            self.setToolTip(self.supporting if fm2.horizontalAdvance(self.supporting) > text_rect.width() else '')
        else:
            p.drawText(text_rect, Qt.AlignLeft | Qt.AlignVCenter | Qt.TextWordWrap, self.text())
        if self.hasFocus():
            p.setPen(QColor(S['secondary']))
            p.setBrush(Qt.NoBrush)
            p.drawRoundedRect(track.adjusted(-3, -3, 3, 3), th / 2 + 3, th / 2 + 3)
        p.end()


class NavItem(QAbstractButton):
    """One navigation-rail destination: a 56x32 pill indicator behind the icon and a label underneath."""

    def __init__(self, icon_name, text):
        super().__init__()
        self.icon_name = icon_name
        self.setText(text)
        self.setCheckable(True)
        self.setAutoExclusive(True)
        self.setCursor(Qt.PointingHandCursor)
        self.setFixedSize(80, 64)
        self.setFocusPolicy(Qt.TabFocus)
        self.setToolTip(text)

    def enterEvent(self, e):
        self.update()
        super().enterEvent(e)

    def leaveEvent(self, e):
        self.update()
        super().leaveEvent(e)

    def paintEvent(self, _e):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        pill = QRectF((self.width() - 56) / 2, 6, 56, 32)
        on = self.isChecked()
        if on:
            p.setPen(Qt.NoPen)
            p.setBrush(QColor(S['secondary_container']))
            p.drawRoundedRect(pill, 16, 16)
        if self.underMouse():
            p.setPen(Qt.NoPen)
            p.setBrush(alpha_hex(S['on_surface'], 0.08))
            p.drawRoundedRect(pill, 16, 16)
        col = S['on_secondary_container'] if on else S['on_surface_variant']
        p.drawPixmap(int(pill.center().x() - 12), int(pill.center().y() - 12), pixmap(self.icon_name, col, 24))
        f = QFont(self.font())
        f.setPixelSize(12)
        f.setWeight(QFont.Bold if on else QFont.DemiBold)
        p.setFont(f)
        p.setPen(QColor(S['on_surface'] if on else S['on_surface_variant']))
        p.drawText(QRectF(0, 40, self.width(), 20), Qt.AlignHCenter | Qt.AlignTop, self.text())
        p.end()


class NavRail(QFrame):
    currentChanged = Signal(int)

    def __init__(self):
        super().__init__()
        self.setFixedWidth(88)
        self.setObjectName('rail')
        self.lay = QVBoxLayout(self)
        self.lay.setContentsMargins(4, 12, 4, 16)
        self.lay.setSpacing(4)
        self.top = QVBoxLayout()
        self.top.setSpacing(4)
        self.top.setContentsMargins(0, 0, 0, 12)
        self.lay.addLayout(self.top)
        self.items_lay = QVBoxLayout()
        self.items_lay.setSpacing(4)
        self.lay.addLayout(self.items_lay)
        self.lay.addStretch(1)
        self.bottom = QVBoxLayout()
        self.bottom.setSpacing(4)
        self.lay.addLayout(self.bottom)
        self.items = []
        on_theme_changed(self._restyle)
        self._restyle()

    def _restyle(self):
        self.setStyleSheet('QFrame#rail { background: %s; border: none; }' % S['surface_container'])
        for it in self.items:
            it.update()

    def add(self, icon_name, text, bottom=False):
        it = NavItem(icon_name, text)
        idx = len(self.items)
        it.clicked.connect(lambda _=False, i=idx: self.set_current(i))
        (self.bottom if bottom else self.items_lay).addWidget(it, 0, Qt.AlignHCenter)
        self.items.append(it)
        if idx == 0:
            it.setChecked(True)
        return it

    def set_current(self, i):
        if 0 <= i < len(self.items):
            self.items[i].setChecked(True)
            self.currentChanged.emit(i)

    def current(self):
        for i, it in enumerate(self.items):
            if it.isChecked():
                return i
        return 0


class Snackbar(QFrame):
    """Bottom-centre M3 snackbar with an optional action; hides itself after a few seconds."""

    def __init__(self, parent):
        super().__init__(parent)
        self.setObjectName('snackbarFrame')
        lay = QHBoxLayout(self)
        lay.setContentsMargins(16, 6, 8, 6)
        lay.setSpacing(8)
        self.text = QLabel()
        self.text.setWordWrap(True)
        self.action = QPushButton()
        self.action.setCursor(Qt.PointingHandCursor)
        self.action.clicked.connect(self._act)
        lay.addWidget(self.text, 1)
        lay.addWidget(self.action)
        self._cb = None
        self._timer = QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.timeout.connect(self.hide)
        self.eff = QGraphicsOpacityEffect(self)
        self.setGraphicsEffect(self.eff)
        self._fade = QPropertyAnimation(self.eff, b'opacity', self)
        self._fade.setDuration(160)
        self.hide()

    def _act(self):
        cb, self._cb = self._cb, None
        self.hide()
        if cb:
            cb()

    def show_message(self, text, action_text='', callback=None, ms=4000):
        self.text.setText(text)
        self.action.setText(action_text)
        self.action.setVisible(bool(action_text))
        self._cb = callback
        par = self.parentWidget()
        w = min(560, max(320, par.width() - 120))
        self.setFixedWidth(w)
        self.adjustSize()
        self.move((par.width() - w) // 2, par.height() - self.height() - 24)
        self.raise_()
        self.show()
        self._fade.stop()
        self._fade.setStartValue(0.0)
        self._fade.setEndValue(1.0)
        self._fade.start()
        self._timer.start(ms)


def scroll_page(widget):
    """Wrap a page in a frameless scroll area with the page's own background."""
    from PySide6.QtWidgets import QScrollArea
    sa = QScrollArea()
    sa.setWidgetResizable(True)
    sa.setFrameShape(QFrame.NoFrame)
    widget.setObjectName('page')
    sa.setWidget(widget)
    return sa


def divider():
    d = QFrame()
    d.setObjectName('divider')
    return d


def rounded_path(rect, r):
    p = QPainterPath()
    p.addRoundedRect(QRectF(rect), r, r)
    return p
