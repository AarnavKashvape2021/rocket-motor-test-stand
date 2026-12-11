# Dark theme for the redesigned app (spec section 13): palette, fonts and the one QSS sheet.
from __future__ import annotations

from pathlib import Path

from PyQt6.QtGui import QFont, QFontDatabase

INK = "#ECEFF3"
MUTED = "#A3AEBB"
SOFT = "#C3CBD4"
GROUND = "#1E2227"
SIDEBAR = "#15181C"
CARD = "#353B45"
CARD_BORDER = "#454D58"
INSET = "#3E454F"
DIVIDER = "#434A55"
FIELD = "#2A2F36"
BLUE = "#1F5FD1"
BLUE_LINE = "#5B9BFF"
RED = "#C8282F"

FONT_DIR = Path(__file__).resolve().parent.parent / "assets" / "fonts"
SANS = "Segoe UI"
MONO = "Consolas"


def load_fonts() -> None:
    # IBM Plex Sans/Mono when bundled in desktop_app/assets/fonts (OFL), else system fonts.
    global SANS, MONO
    families = []
    if FONT_DIR.is_dir():
        for path in sorted(FONT_DIR.glob("*.ttf")):
            fid = QFontDatabase.addApplicationFont(str(path))
            families += QFontDatabase.applicationFontFamilies(fid) if fid >= 0 else []
    if "IBM Plex Sans" in families:
        SANS = "IBM Plex Sans"
    if "IBM Plex Mono" in families:
        MONO = "IBM Plex Mono"
    elif "Cascadia Mono" in QFontDatabase.families():
        MONO = "Cascadia Mono"


def mono(size: int, weight: QFont.Weight = QFont.Weight.DemiBold) -> QFont:
    f = QFont(MONO, size)
    f.setWeight(weight)
    f.setStyleHint(QFont.StyleHint.Monospace)
    return f


def mono_css(size: int, weight: int = 600) -> str:
    # Per-widget CSS for numbers. setFont() alone loses to the app-wide QSS font rules.
    return f"font-family: '{MONO}'; font-size: {size}pt; font-weight: {weight};"


def stylesheet() -> str:
    return f"""
QWidget {{ color: {INK}; font-family: "{SANS}"; font-size: 10pt; }}
QMainWindow {{ background: {GROUND}; }}
QScrollArea, QScrollArea > QWidget > QWidget {{ background: transparent; border: none; }}
#sidebar {{ background: {SIDEBAR}; }}
#brand {{ font-size: 14pt; font-weight: 700; letter-spacing: 2px; }}
#brandSub, #muted {{ color: {MUTED}; }}
#soft {{ color: {SOFT}; }}
#h1 {{ font-size: 20pt; font-weight: 700; }}
#h2 {{ font-size: 12pt; font-weight: 600; }}
#cardTitle {{ font-size: 11pt; font-weight: 600; }}
#caption {{ color: {MUTED}; font-size: 9pt; }}
#card {{ background: {CARD}; border: 1px solid {CARD_BORDER}; border-radius: 16px; }}
#inset {{ background: {INSET}; border-radius: 10px; }}
#standBox {{ background: #1F242A; border-radius: 12px; }}
#quietPanel {{ background: {SIDEBAR}; border-radius: 14px; }}
#divider {{ background: {DIVIDER}; max-height: 1px; min-height: 1px; }}
QPushButton {{ min-height: 40px; padding: 0 16px; border-radius: 10px; border: 1px solid #56606C;
              background: {CARD}; color: {INK}; font-weight: 600; }}
QPushButton:hover {{ border-color: #7A8592; }}
QPushButton:disabled {{ color: #7C8794; border-color: #454D58; }}
QPushButton#primary {{ background: {BLUE}; border: none; color: white; }}
QPushButton#primary:disabled {{ background: #2C3A52; color: #8A97A8; }}
QPushButton#danger {{ background: {RED}; border: none; color: white; font-size: 20pt;
                     font-weight: 700; letter-spacing: 4px; border-radius: 16px; }}
QPushButton#dangerOutline {{ background: transparent; border: 2px solid #FF6B70; color: #FFB3B6; }}
QPushButton#nav {{ text-align: left; padding-left: 14px; border: none; background: transparent;
                  color: #C9D3DE; font-weight: 500; min-height: 44px; font-size: 11pt; }}
QPushButton#nav:checked {{ background: #2C3139; color: white; font-weight: 600; }}
QPushButton#nav:hover:!checked {{ background: #1F242A; }}
QPushButton#filter {{ min-height: 32px; border-radius: 16px; padding: 0 14px; }}
QPushButton#filter:checked {{ background: {INK}; color: {SIDEBAR}; border-color: {INK}; }}
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox {{ min-height: 40px; padding: 0 10px; border-radius: 10px;
              border: 1px solid #56606C; background: {FIELD}; color: {INK}; }}
QLineEdit:focus, QComboBox:focus {{ border-color: {BLUE_LINE}; }}
QProgressBar {{ background: {DIVIDER}; border: none; border-radius: 5px; max-height: 10px; min-height: 10px; }}
QProgressBar::chunk {{ background: {BLUE}; border-radius: 5px; }}
QTextBrowser, QTableWidget {{ background: transparent; border: none; }}
QHeaderView::section {{ background: #3B424C; color: {MUTED}; border: none; padding: 8px;
                        font-weight: 600; }}
QTableWidget {{ gridline-color: {DIVIDER}; }}
QToolTip {{ background: {SIDEBAR}; color: {INK}; border: 1px solid {CARD_BORDER}; }}
QScrollBar:vertical {{ background: transparent; width: 10px; margin: 0; }}
QScrollBar::handle:vertical {{ background: #4A525D; border-radius: 5px; min-height: 40px; }}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {{ height: 0; }}
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {{ background: transparent; }}
QScrollBar:horizontal {{ background: transparent; height: 10px; }}
QScrollBar::handle:horizontal {{ background: #4A525D; border-radius: 5px; min-width: 40px; }}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {{ width: 0; }}
"""
