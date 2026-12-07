import sys
import os
import re
import ctypes
from dataclasses import dataclass
from html import escape
from pathlib import Path
from PySide6.QtCore import Qt, QRect, QSize, Signal
from PySide6.QtGui import (
    QColor, QFont, QPainter, QPalette, QTextFormat, QTextCharFormat,
    QTextCursor, QKeySequence, QShortcut, QSyntaxHighlighter
)
from PySide6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout,
    QLabel, QPushButton, QFileDialog, QComboBox, QTableWidget, QTableWidgetItem,
    QHeaderView, QSplitter, QStackedWidget, QPlainTextEdit,
    QListWidget, QListWidgetItem, QFrame, QTextEdit, QCheckBox
)

# ---------------------------------------------------------------------------
# CTYPES API BINDINGS (koracore.dll)
# ---------------------------------------------------------------------------

class ApiToken(ctypes.Structure):
    _fields_ = [
        ("type_name", ctypes.c_char * 32),
        ("lexeme", ctypes.c_char_p),
        ("line", ctypes.c_int),
        ("column", ctypes.c_int),
        ("length", ctypes.c_int),
        ("is_error", ctypes.c_int),
        ("error_code_str", ctypes.c_char * 32),
        ("error_message", ctypes.c_char * 128),
        ("error_suggestion", ctypes.c_char * 256)
    ]

class TokenList(ctypes.Structure):
    _fields_ = [
        ("tokens", ctypes.POINTER(ApiToken)),
        ("count", ctypes.c_int),
        ("capacity", ctypes.c_int),
        ("lexical_error_count", ctypes.c_int)
    ]

class SyntaxDiagnostic(ctypes.Structure):
    _fields_ = [
        ("code", ctypes.c_char * 32),
        ("message", ctypes.c_char * 256),
        ("suggestion", ctypes.c_char * 256),
        ("expected", ctypes.c_char * 64),
        ("found", ctypes.c_char * 64),
        ("line", ctypes.c_int),
        ("column", ctypes.c_int),
        ("length", ctypes.c_int),
        ("is_lexical", ctypes.c_int)
    ]

class ParseResult(ctypes.Structure):
    _fields_ = [
        ("is_valid", ctypes.c_int),
        ("diagnostics", ctypes.POINTER(SyntaxDiagnostic)),
        ("diagnostic_count", ctypes.c_int),
        ("capacity", ctypes.c_int),
        ("syntax_error_count", ctypes.c_int),
        ("lexical_error_count", ctypes.c_int),
        ("ast_node_count", ctypes.c_int)
    ]

def load_koracore_dll():
    candidates = [
        Path(__file__).parent / "koracore.dll",
        Path.cwd() / "koracore.dll",
        Path(__file__).parent.parent / "koracore.dll"
    ]
    for p in candidates:
        if p.exists():
            try:
                dll = ctypes.CDLL(str(p.resolve()))
                # Define signatures
                dll.lex_source.argtypes = [ctypes.c_char_p, ctypes.POINTER(TokenList)]
                dll.lex_source.restype = None

                dll.free_token_list.argtypes = [ctypes.POINTER(TokenList)]
                dll.free_token_list.restype = None

                dll.parse_source.argtypes = [ctypes.c_char_p, ctypes.POINTER(ParseResult)]
                dll.parse_source.restype = None

                dll.free_parse_result.argtypes = [ctypes.POINTER(ParseResult)]
                dll.free_parse_result.restype = None
                return dll
            except Exception as e:
                print(f"Failed to load {p}: {e}")
    raise FileNotFoundError("Could not locate koracore.dll. Please compile it first.")

try:
    KORA_CORE = load_koracore_dll()
    KORA_CORE_LOAD_ERROR = None
except FileNotFoundError as exc:
    KORA_CORE = None
    KORA_CORE_LOAD_ERROR = str(exc)

# ---------------------------------------------------------------------------
# DIAGNOSTIC MODEL (GUI side)
#
# The screens only ever work with Diagnostic objects. Where the data comes from
# is isolated in get_diagnostics(), so when the final C API structure is agreed
# only that function (and the ctypes structures above) need to change.
# ---------------------------------------------------------------------------

CATEGORY_LEXICAL = "Lexical"
CATEGORY_SYNTAX = "Syntax"
CATEGORY_SEMANTIC = "Semantic"
CATEGORIES = (CATEGORY_LEXICAL, CATEGORY_SYNTAX, CATEGORY_SEMANTIC)

# fg   = text / underline / gutter bar color
# bg   = badge and card tint
# mark = highlight of the exact error span and of the line-number gutter cell
# line = very light tint for the whole line of code that contains the error
CATEGORY_COLORS = {
    CATEGORY_LEXICAL:  {"fg": "#b45309", "bg": "#fef3c7", "mark": "#fde68a", "line": "#fffbeb"},
    CATEGORY_SYNTAX:   {"fg": "#b91c1c", "bg": "#fee2e2", "mark": "#fecaca", "line": "#fef2f2"},
    CATEGORY_SEMANTIC: {"fg": "#6d28d9", "bg": "#ede9fe", "mark": "#ddd6fe", "line": "#f5f3ff"},
}


@dataclass
class Diagnostic:
    """One compiler message, matching the proposed shared diagnostic contract."""
    category: str
    code: str
    message: str
    suggestion: str
    line: int
    column: int
    length: int
    expected: str = ""
    found: str = ""


def _decode(raw) -> str:
    return raw.decode("utf-8", errors="replace") if raw else ""


def get_diagnostics(source: bytes):
    """Run the C parser and return a list of Diagnostic objects, sorted by position.

    TEMPORARY: the current C API has no 'category' field, only 'is_lexical'.
    Until the backend provides the category itself, a code starting with 'SEM'
    is treated as Semantic here. Replace this block with the real category
    field once api.h is finalized.
    """
    if KORA_CORE is None:
        raise RuntimeError(KORA_CORE_LOAD_ERROR or "koracore.dll is unavailable.")

    result = ParseResult()
    KORA_CORE.parse_source(source, ctypes.byref(result))
    diagnostics = []
    try:
        for i in range(result.diagnostic_count):
            d = result.diagnostics[i]
            code = _decode(d.code)
            if d.is_lexical:
                category = CATEGORY_LEXICAL
            elif code.upper().startswith("SEM"):      # TEMPORARY, see docstring
                category = CATEGORY_SEMANTIC
            else:
                category = CATEGORY_SYNTAX
            diagnostics.append(Diagnostic(
                category=category,
                code=code,
                message=_decode(d.message),
                suggestion=_decode(d.suggestion),
                line=d.line,
                column=d.column,
                length=d.length,
                expected=_decode(d.expected),
                found=_decode(d.found),
            ))
    finally:
        KORA_CORE.free_parse_result(ctypes.byref(result))
    diagnostics.sort(key=lambda diag: (diag.line, diag.column))
    return diagnostics


def sample_semantic_diagnostics(line_count: int):
    """TEMPORARY demo data so the Semantic display can be tested before the
    semantic analyzer is integrated. Codes are 'SEM-SAMPLE' so they can never be
    mistaken for real error codes."""
    last = max(1, line_count)
    return [
        Diagnostic(CATEGORY_SEMANTIC, "SEM-SAMPLE",
                   "Sample: track declarations must be direct members of a class body.",
                   "Move the track declaration inside the class body.",
                   min(2, last), 1, 5,
                   expected="class member", found="track declaration"),
        Diagnostic(CATEGORY_SEMANTIC, "SEM-SAMPLE",
                   "Sample: synch statements must be direct members of a class body.",
                   "Move the synch statement directly into a class body.",
                   min(3, last), 1, 5,
                   expected="class member", found="synch statement"),
    ]


def count_by_category(diagnostics):
    counts = {name: 0 for name in CATEGORIES}
    for d in diagnostics:
        counts[d.category] = counts.get(d.category, 0) + 1
    return counts


def format_location(d: Diagnostic) -> str:
    return f"Line {d.line}, Col {d.column}"


def format_expected_found(d: Diagnostic) -> str:
    """'Expected: X  •  Found: Y' (empty string when the backend gave neither)."""
    parts = []
    if d.expected:
        parts.append(f"Expected: {d.expected}")
    if d.found:
        parts.append(f"Found: {d.found}")
    return "   •   ".join(parts)

# ---------------------------------------------------------------------------
# CODE EDITOR WITH LINE NUMBER AREA & SPAN HIGHLIGHTING
# ---------------------------------------------------------------------------

class KoraSyntaxHighlighter(QSyntaxHighlighter):
    """Lightweight syntax highlighting for the documented Kora source syntax.

    Kora comments use ~~ for a single line and ~* ... *~ for block comments.
    Strings are highlighted as a whole; interpolation expressions remain inside
    the string color because the current editor is a source viewer, not a parser.
    """

    KEYWORDS = {
        "int", "float", "boolean", "String", "pitch", "interval", "event",
        "pattern", "tempo", "volume", "beat", "add", "synch", "st", "oct",
        "class", "struct", "let", "const", "auto", "function", "pure",
        "return", "if", "else", "for", "while", "break", "try", "catch",
        "throw", "new", "true", "false"
    }

    def __init__(self, document):
        super().__init__(document)

        self.keyword_format = QTextCharFormat()
        self.keyword_format.setForeground(QColor("#7c3aed"))
        self.keyword_format.setFontWeight(QFont.DemiBold)

        self.number_format = QTextCharFormat()
        self.number_format.setForeground(QColor("#0f766e"))

        self.string_format = QTextCharFormat()
        self.string_format.setForeground(QColor("#047857"))

        self.comment_format = QTextCharFormat()
        self.comment_format.setForeground(QColor("#64748b"))
        self.comment_format.setFontItalic(True)

        keyword_pattern = "|".join(re.escape(word) for word in sorted(self.KEYWORDS, key=len, reverse=True))
        self._keyword_regex = re.compile(r"\b(?:" + keyword_pattern + r")\b")
        self._number_regex = re.compile(r"(?<![A-Za-z_])\d+(?:\.\d+)?(?![A-Za-z_])")

    @staticmethod
    def _overlaps(start, end, spans):
        return any(start < span_end and end > span_start for span_start, span_end in spans)

    @staticmethod
    def _find_string_end(text, start):
        index = start + 1
        while index < len(text):
            if text[index] == "\\":
                index += 2
                continue
            if text[index] == '"':
                return index + 1
            index += 1
        return len(text)

    def highlightBlock(self, text):
        protected_spans = []
        index = 0
        in_block_comment = self.previousBlockState() == 1

        if in_block_comment:
            end = text.find("*~")
            if end == -1:
                if text:
                    self.setFormat(0, len(text), self.comment_format)
                    protected_spans.append((0, len(text)))
                self.setCurrentBlockState(1)
                return
            comment_end = end + 2
            self.setFormat(0, comment_end, self.comment_format)
            protected_spans.append((0, comment_end))
            index = comment_end

        while index < len(text):
            if text.startswith("~~", index):
                self.setFormat(index, len(text) - index, self.comment_format)
                protected_spans.append((index, len(text)))
                break

            if text.startswith("~*", index):
                end = text.find("*~", index + 2)
                if end == -1:
                    self.setFormat(index, len(text) - index, self.comment_format)
                    protected_spans.append((index, len(text)))
                    self.setCurrentBlockState(1)
                    return
                comment_end = end + 2
                self.setFormat(index, comment_end - index, self.comment_format)
                protected_spans.append((index, comment_end))
                index = comment_end
                continue

            if text[index] == '"':
                string_end = self._find_string_end(text, index)
                self.setFormat(index, string_end - index, self.string_format)
                protected_spans.append((index, string_end))
                index = string_end
                continue

            index += 1

        self.setCurrentBlockState(0)

        for match in self._keyword_regex.finditer(text):
            if not self._overlaps(match.start(), match.end(), protected_spans):
                self.setFormat(match.start(), match.end() - match.start(), self.keyword_format)

        for match in self._number_regex.finditer(text):
            if not self._overlaps(match.start(), match.end(), protected_spans):
                self.setFormat(match.start(), match.end() - match.start(), self.number_format)


class LineNumberArea(QWidget):
    def __init__(self, editor):
        super().__init__(editor)
        self.code_editor = editor

    def sizeHint(self):
        return QSize(self.code_editor.line_number_area_width(), 0)

    def paintEvent(self, event):
        self.code_editor.line_number_area_paint_event(event)


class KoraCodeEditor(QPlainTextEdit):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.line_number_area = LineNumberArea(self)
        self.syntax_highlighter = KoraSyntaxHighlighter(self.document())

        font = QFont("Consolas", 11)
        font.setStyleHint(QFont.Monospace)
        self.setFont(font)
        self.setTabStopDistance(self.fontMetrics().horizontalAdvance(' ') * 4)

        self.blockCountChanged.connect(self.update_line_number_area_width)
        self.updateRequest.connect(self.update_line_number_area)
        self.cursorPositionChanged.connect(self.highlight_current_line)

        self.update_line_number_area_width(0)
        self.highlight_current_line()

        # Visual styling
        self.setStyleSheet("""
            QPlainTextEdit {
                background-color: #ffffff;
                color: #0f172a;
                selection-background-color: #bfdbfe;
                selection-color: #0f172a;
                border: 1px solid #cbd5e1;
                border-radius: 6px;
                padding: 4px;
            }
            QPlainTextEdit:focus {
                border: 1px solid #2563eb;
            }
            QPlainTextEdit:disabled {
                background-color: #f1f5f9;
                color: #94a3b8;
            }
        """)

    def line_number_area_width(self):
        digits = 1
        max_num = max(1, self.blockCount())
        while max_num >= 10:
            max_num //= 10
            digits += 1
        space = 14 + self.fontMetrics().horizontalAdvance('9') * digits
        return space

    def update_line_number_area_width(self, _):
        self.setViewportMargins(self.line_number_area_width(), 0, 0, 0)

    def update_line_number_area(self, rect, dy):
        if dy:
            self.line_number_area.scroll(0, dy)
        else:
            self.line_number_area.update(0, rect.y(), self.line_number_area.width(), rect.height())
        if rect.contains(self.viewport().rect()):
            self.update_line_number_area_width(0)

    def resizeEvent(self, event):
        super().resizeEvent(event)
        cr = self.contentsRect()
        self.line_number_area.setGeometry(
            QRect(cr.left(), cr.top(), self.line_number_area_width(), cr.height())
        )

    def line_number_area_paint_event(self, event):
        painter = QPainter(self.line_number_area)
        painter.fillRect(event.rect(), QColor("#f1f5f9"))

        block = self.firstVisibleBlock()
        block_number = block.blockNumber()
        top = int(self.blockBoundingGeometry(block).translated(self.contentOffset()).top())
        bottom = top + int(self.blockBoundingRect(block).height())

        font = self.font()
        font.setPointSize(10)
        bold_font = QFont(font)
        bold_font.setBold(True)
        line_marks = getattr(self, "_line_marks", {})

        while block.isValid() and top <= event.rect().bottom():
            if block.isVisible() and bottom >= event.rect().top():
                number = str(block_number + 1)
                category = line_marks.get(block_number + 1)
                if category:
                    # Lines with an error: colored gutter cell + bar, like other IDEs
                    colors = CATEGORY_COLORS.get(category, CATEGORY_COLORS[CATEGORY_SYNTAX])
                    painter.fillRect(0, top, self.line_number_area.width(), bottom - top,
                                     QColor(colors["mark"]))
                    painter.fillRect(0, top, 3, bottom - top, QColor(colors["fg"]))
                    painter.setPen(QColor(colors["fg"]))
                    painter.setFont(bold_font)
                else:
                    painter.setPen(QColor("#64748b"))
                    painter.setFont(font)
                painter.drawText(
                    0, top, self.line_number_area.width() - 8,
                    self.fontMetrics().height(),
                    Qt.AlignRight, number
                )

            block = block.next()
            top = bottom
            bottom = top + int(self.blockBoundingRect(block).height())
            block_number += 1

    def highlight_current_line(self):
        if not hasattr(self, "_error_selections"):
            self._error_selections = []
        if not hasattr(self, "_mark_selections"):
            self._mark_selections = []
        if not hasattr(self, "_line_selections"):
            self._line_selections = []

        # Order matters: later selections paint on top of earlier ones, so the
        # current-line tint goes first and the error highlights stay visible.
        selections = []
        if not self.isReadOnly():
            line_format = QTextCharFormat()
            line_format.setBackground(QColor("#f8fafc"))
            line_format.setProperty(QTextFormat.FullWidthSelection, True)

            selection = QTextEdit.ExtraSelection()
            selection.format = line_format
            selection.cursor = self.textCursor()
            selection.cursor.clearSelection()
            selections.append(selection)

        selections.extend(self._line_selections)
        selections.extend(self._mark_selections)
        selections.extend(self._error_selections)
        self.setExtraSelections(selections)

    def _span_cursor(self, line: int, column: int, length: int):
        """Cursor covering the span (1-based line/column), kept inside its line.

        An error reported at or after the end of a line (e.g. a missing ';')
        covers the last character of that line instead of spilling onto the
        next one. Returns None if the line does not exist.
        """
        doc = self.document()
        block = doc.findBlockByLineNumber(line - 1)
        if not block.isValid():
            return None

        line_start = block.position()
        line_end = line_start + max(0, block.length() - 1)  # excludes the newline

        start = line_start + max(0, column - 1)
        end = start + max(1, length)
        if start >= line_end:
            start = max(line_start, line_end - 1)
            end = line_end
        else:
            end = min(end, line_end)

        cursor = QTextCursor(doc)
        cursor.setPosition(start)
        if end > start:
            cursor.setPosition(end, QTextCursor.KeepAnchor)
        return cursor

    def set_diagnostic_marks(self, diagnostics):
        """Mark every diagnostic in the editor, colored by its category:
        the whole line is tinted, its line number is highlighted in the gutter,
        and the exact span is underlined."""
        self._error_selections = []
        self._mark_selections = []
        self._line_selections = []
        self._line_marks = {}
        for d in diagnostics:
            # The first diagnostic on a line decides that line's color
            self._line_marks.setdefault(d.line, d.category)
            cursor = self._span_cursor(d.line, d.column, d.length)
            if cursor is None or not cursor.hasSelection():
                continue
            colors = CATEGORY_COLORS.get(d.category, CATEGORY_COLORS[CATEGORY_SYNTAX])
            mark_format = QTextCharFormat()
            mark_format.setUnderlineStyle(QTextCharFormat.WaveUnderline)
            mark_format.setUnderlineColor(QColor(colors["fg"]))
            tooltip = f"{d.code}: {d.message}"
            if d.suggestion:
                tooltip += f"\nSuggestion: {d.suggestion}"
            mark_format.setToolTip(tooltip)
            selection = QTextEdit.ExtraSelection()
            selection.format = mark_format
            selection.cursor = cursor
            self._mark_selections.append(selection)

        doc = self.document()
        for line, category in self._line_marks.items():
            block = doc.findBlockByLineNumber(line - 1)
            if not block.isValid():
                continue
            colors = CATEGORY_COLORS.get(category, CATEGORY_COLORS[CATEGORY_SYNTAX])
            line_format = QTextCharFormat()
            line_format.setBackground(QColor(colors["line"]))
            line_format.setProperty(QTextFormat.FullWidthSelection, True)
            selection = QTextEdit.ExtraSelection()
            selection.format = line_format
            selection.cursor = QTextCursor(block)
            selection.cursor.clearSelection()
            self._line_selections.append(selection)

        self.highlight_current_line()
        self.line_number_area.update()

    def clear_diagnostic_marks(self):
        self._error_selections = []
        self._mark_selections = []
        self._line_selections = []
        self._line_marks = {}
        self.highlight_current_line()
        self.line_number_area.update()

    def clear_span_highlight(self):
        """Clear only the currently selected error span, preserving diagnostic underlines."""
        self._error_selections = []
        self.highlight_current_line()

    def highlight_span(self, line: int, column: int, length: int, category: str = CATEGORY_SYNTAX):
        """Highlight the exact offending span, colored by category, and scroll to it."""
        self._error_selections = []

        cursor = self._span_cursor(line, column, length)
        if cursor is None:
            return

        colors = CATEGORY_COLORS.get(category, CATEGORY_COLORS[CATEGORY_SYNTAX])
        error_format = QTextCharFormat()
        error_format.setBackground(QColor(colors["mark"]))
        error_format.setForeground(QColor(colors["fg"]))
        error_format.setUnderlineStyle(QTextCharFormat.WaveUnderline)
        error_format.setUnderlineColor(QColor(colors["fg"]))

        selection = QTextEdit.ExtraSelection()
        selection.format = error_format
        selection.cursor = QTextCursor(cursor)
        self._error_selections.append(selection)

        # Move the caret to the start of the error, scroll to it, keep focus
        caret = QTextCursor(cursor)
        caret.setPosition(cursor.selectionStart())
        self.setTextCursor(caret)
        self.centerCursor()
        self.setFocus()
        self.highlight_current_line()

# ---------------------------------------------------------------------------
# SHARED TOOLBAR HELPER
# ---------------------------------------------------------------------------

def create_toolbar(back_callback, open_callback, examples_callback, analyze_callback, clear_callback):
    bar = QFrame()
    bar.setStyleSheet("""
        QFrame {
            background-color: #ffffff;
            border-bottom: 1px solid #e2e8f0;
            padding: 4px;
        }
    """)
    layout = QHBoxLayout(bar)
    layout.setContentsMargins(12, 8, 12, 8)
    layout.setSpacing(10)

    btn_back = QPushButton("← Back")
    btn_back.setStyleSheet("""
        QPushButton {
            background-color: #f1f5f9;
            color: #0f172a;
            font-weight: 600;
            padding: 6px 14px;
            border: 1px solid #cbd5e1;
            border-radius: 6px;
        }
        QPushButton:hover { background-color: #e2e8f0; color: #0f172a; }
        QPushButton:pressed { background-color: #cbd5e1; }
        QPushButton:focus { border: 1px solid #2563eb; }
        QPushButton:disabled { background-color: #f8fafc; color: #94a3b8; }
    """)
    btn_back.clicked.connect(back_callback)
    layout.addWidget(btn_back)

    btn_open = QPushButton("Open File (.kora)")
    btn_open.setStyleSheet("""
        QPushButton {
            background-color: #f8fafc;
            color: #0f172a;
            padding: 6px 14px;
            border: 1px solid #cbd5e1;
            border-radius: 6px;
        }
        QPushButton:hover { background-color: #e2e8f0; color: #0f172a; }
        QPushButton:pressed { background-color: #cbd5e1; }
        QPushButton:focus { border: 1px solid #2563eb; }
        QPushButton:disabled { background-color: #f8fafc; color: #94a3b8; }
    """)
    btn_open.clicked.connect(open_callback)
    layout.addWidget(btn_open)

    combo_examples = QComboBox()
    combo_examples.addItem("Load Example...")
    combo_examples.setStyleSheet("""
        QComboBox {
            background-color: #ffffff;
            color: #0f172a;
            border: 1px solid #cbd5e1;
            border-radius: 6px;
            padding: 5px 12px;
            min-width: 180px;
        }
        QComboBox:hover {
            border-color: #94a3b8;
        }
        QComboBox:focus {
            border-color: #2563eb;
        }
        QComboBox:disabled {
            background-color: #f1f5f9;
            color: #94a3b8;
        }
        QComboBox QAbstractItemView {
            background-color: #ffffff;
            color: #0f172a;
            selection-background-color: #dbeafe;
            selection-color: #1e3a8a;
            border: 1px solid #cbd5e1;
            outline: 0px;
        }
        QComboBox QAbstractItemView::item {
            color: #0f172a;
            background-color: #ffffff;
            padding: 6px 10px;
            min-height: 22px;
        }
        QComboBox QAbstractItemView::item:hover {
            background-color: #eff6ff;
            color: #0f172a;
        }
        QComboBox QAbstractItemView::item:selected {
            background-color: #dbeafe;
            color: #1e3a8a;
        }
    """)
    # Populate examples
    ex_dir = Path("examples")
    if ex_dir.exists():
        for f in sorted(ex_dir.glob("*.kora")):
            combo_examples.addItem(f.name, str(f))
    combo_examples.currentIndexChanged.connect(lambda idx: examples_callback(combo_examples, idx))
    layout.addWidget(combo_examples)

    layout.addStretch()

    btn_clear = QPushButton("Clear")
    btn_clear.setStyleSheet("""
        QPushButton {
            background-color: #f8fafc;
            color: #64748b;
            padding: 6px 14px;
            border: 1px solid #cbd5e1;
            border-radius: 6px;
        }
        QPushButton:hover { background-color: #f1f5f9; color: #0f172a; }
    """)
    btn_clear.clicked.connect(clear_callback)
    layout.addWidget(btn_clear)

    btn_analyze = QPushButton("Analyze (F5)")
    btn_analyze.setStyleSheet("""
        QPushButton {
            background-color: #2563eb;
            color: #ffffff;
            font-weight: 600;
            padding: 6px 18px;
            border: none;
            border-radius: 6px;
        }
        QPushButton:hover { background-color: #1d4ed8; }
    """)
    btn_analyze.clicked.connect(analyze_callback)
    layout.addWidget(btn_analyze)

    return bar, combo_examples


# ---------------------------------------------------------------------------
# LEXICAL ANALYZER SCREEN
# ---------------------------------------------------------------------------

class LexicalScreen(QWidget):
    def __init__(self, switch_home_callback):
        super().__init__()
        self.switch_home = switch_home_callback
        self._token_errors = {}
        self._lexical_diagnostics = []

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        toolbar, self.combo_examples = create_toolbar(
            self.switch_home, self.open_file, self.load_example,
            self.run_analysis, self.clear_all
        )
        layout.addWidget(toolbar)

        splitter = QSplitter(Qt.Horizontal)
        splitter.setStyleSheet("QSplitter::handle { background-color: #e2e8f0; width: 3px; }")

        left_widget = QWidget()
        left_layout = QVBoxLayout(left_widget)
        left_layout.setContentsMargins(12, 12, 6, 12)
        lbl_code = QLabel("Source Code (.kora):")
        lbl_code.setStyleSheet("font-weight: 600; color: #334155; margin-bottom: 4px;")
        left_layout.addWidget(lbl_code)

        self.editor = KoraCodeEditor()
        left_layout.addWidget(self.editor)
        splitter.addWidget(left_widget)

        right_widget = QWidget()
        right_layout = QVBoxLayout(right_widget)
        right_layout.setContentsMargins(6, 12, 12, 12)
        lbl_table = QLabel("Token Table (select an error row for details):")
        lbl_table.setStyleSheet("font-weight: 600; color: #334155; margin-bottom: 4px;")
        right_layout.addWidget(lbl_table)

        self.table = QTableWidget()
        self.table.setColumnCount(4)
        self.table.setHorizontalHeaderLabels(["Line", "Column", "Lexeme", "Token Type"])
        self.table.horizontalHeader().setSectionResizeMode(0, QHeaderView.ResizeToContents)
        self.table.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeToContents)
        self.table.horizontalHeader().setSectionResizeMode(2, QHeaderView.Stretch)
        self.table.horizontalHeader().setSectionResizeMode(3, QHeaderView.ResizeToContents)
        self.table.setAlternatingRowColors(True)
        self.table.setEditTriggers(QTableWidget.NoEditTriggers)
        self.table.setSelectionBehavior(QTableWidget.SelectRows)
        self.table.verticalHeader().setVisible(False)
        self.table.setStyleSheet("""
            QTableWidget {
                background-color: #ffffff;
                alternate-background-color: #f8fafc;
                color: #0f172a;
                border: 1px solid #cbd5e1;
                border-radius: 6px;
                gridline-color: #e2e8f0;
                selection-background-color: #dbeafe;
                selection-color: #0f172a;
            }
            QTableWidget::item { color: #0f172a; padding: 4px 8px; }
            QTableWidget::item:hover { background-color: #eff6ff; color: #0f172a; }
            QTableWidget::item:selected { background-color: #dbeafe; color: #0f172a; }
            QTableWidget:focus { border: 1px solid #2563eb; }
            QHeaderView::section {
                background-color: #f1f5f9;
                color: #0f172a;
                font-weight: 600;
                padding: 6px;
                border: none;
                border-bottom: 1px solid #cbd5e1;
            }
        """)
        self.table.cellClicked.connect(self.on_token_clicked)
        right_layout.addWidget(self.table, 1)

        self.error_details = QFrame()
        self.error_details.setStyleSheet(
            "QFrame { background-color: #f8fafc; border: 1px solid #e2e8f0; border-radius: 6px; }"
        )
        details_layout = QVBoxLayout(self.error_details)
        details_layout.setContentsMargins(10, 8, 10, 8)
        details_layout.setSpacing(4)
        self.lbl_error_title = QLabel("Lexical error details")
        self.lbl_error_title.setStyleSheet("font-weight: 700; color: #334155;")
        self.lbl_error_message = QLabel("Select a red token row to view the lexer message.")
        self.lbl_error_message.setWordWrap(True)
        self.lbl_error_message.setTextInteractionFlags(Qt.TextSelectableByMouse)
        self.lbl_error_message.setStyleSheet("color: #475569;")
        self.lbl_error_suggestion = QLabel("")
        self.lbl_error_suggestion.setWordWrap(True)
        self.lbl_error_suggestion.setTextInteractionFlags(Qt.TextSelectableByMouse)
        self.lbl_error_suggestion.setStyleSheet("color: #0f766e;")
        details_layout.addWidget(self.lbl_error_title)
        details_layout.addWidget(self.lbl_error_message)
        details_layout.addWidget(self.lbl_error_suggestion)
        right_layout.addWidget(self.error_details)

        splitter.addWidget(right_widget)
        splitter.setSizes([500, 500])
        layout.addWidget(splitter, 1)

        self.summary_bar = QFrame()
        self.summary_bar.setStyleSheet("""
            QFrame {
                background-color: #f8fafc;
                border-top: 1px solid #e2e8f0;
                padding: 6px 12px;
            }
        """)
        s_layout = QHBoxLayout(self.summary_bar)
        s_layout.setContentsMargins(12, 6, 12, 6)
        self.lbl_summary = QLabel("Ready. Total tokens: 0 | Lexical errors: 0")
        self.lbl_summary.setStyleSheet("font-weight: 500; color: #475569;")
        self.lbl_cursor_status = QLabel("Ln 1, Col 1")
        self.lbl_cursor_status.setStyleSheet("color: #64748b; font-family: Consolas, monospace;")
        s_layout.addWidget(self.lbl_summary)
        s_layout.addStretch()
        s_layout.addWidget(self.lbl_cursor_status)
        layout.addWidget(self.summary_bar)

        self.editor.cursorPositionChanged.connect(self.update_cursor_status)
        self.update_cursor_status()

        shortcut = QShortcut(QKeySequence("F5"), self)
        shortcut.activated.connect(self.run_analysis)
        shortcut_ret = QShortcut(QKeySequence("Ctrl+Return"), self)
        shortcut_ret.activated.connect(self.run_analysis)

    def update_cursor_status(self):
        cursor = self.editor.textCursor()
        self.lbl_cursor_status.setText(
            f"Ln {cursor.blockNumber() + 1}, Col {cursor.positionInBlock() + 1}"
        )

    def open_file(self):
        filename, _ = QFileDialog.getOpenFileName(
            self, "Open Kora File", "examples", "Kora Files (*.kora)"
        )
        if filename:
            try:
                with open(filename, "r", encoding="utf-8") as file:
                    self.editor.setPlainText(file.read())
                self.run_analysis()
            except Exception as exc:
                self.lbl_summary.setText(f"Error opening file: {exc}")

    def load_example(self, combo, idx):
        if idx > 0:
            path = combo.itemData(idx)
            if path and Path(path).exists():
                try:
                    with open(path, "r", encoding="utf-8") as file:
                        self.editor.setPlainText(file.read())
                    self.run_analysis()
                except Exception as exc:
                    self.lbl_summary.setText(f"Error loading example: {exc}")

    def clear_all(self):
        self.editor.clear()
        self.editor.clear_diagnostic_marks()
        self.table.setRowCount(0)
        self._token_errors.clear()
        self._lexical_diagnostics = []
        self.lbl_error_title.setText("Lexical error details")
        self.lbl_error_message.setText("Select a red token row to view the lexer message.")
        self.lbl_error_suggestion.clear()
        self.lbl_summary.setText("Ready. Total tokens: 0 | Lexical errors: 0")
        self.lbl_summary.setStyleSheet("font-weight: 500; color: #475569;")

    def on_token_clicked(self, row, _column):
        diagnostic = self._token_errors.get(row)
        if diagnostic is None:
            self.lbl_error_title.setText("No lexical error on this token")
            self.lbl_error_message.setText("This token was accepted by the lexer.")
            self.lbl_error_suggestion.clear()
            self.editor.clear_span_highlight()
            return

        self.lbl_error_title.setText(
            f"{diagnostic.code}  •  Line {diagnostic.line}, Column {diagnostic.column}"
        )
        self.lbl_error_message.setText(diagnostic.message)
        self.lbl_error_suggestion.setText(
            f"Suggestion: {diagnostic.suggestion}" if diagnostic.suggestion else ""
        )
        self.editor.highlight_span(
            diagnostic.line, diagnostic.column, diagnostic.length, CATEGORY_LEXICAL
        )

    def run_analysis(self):
        if KORA_CORE is None:
            self.lbl_summary.setText(
                f"Compiler backend unavailable: {KORA_CORE_LOAD_ERROR or 'koracore.dll was not loaded.'}"
            )
            self.lbl_summary.setStyleSheet("font-weight: 600; color: #b91c1c;")
            return

        source = self.editor.toPlainText().encode("utf-8")
        token_list = TokenList()
        self._token_errors = {}
        self._lexical_diagnostics = []
        total_tokens = 0
        error_count = 0

        try:
            KORA_CORE.lex_source(source, ctypes.byref(token_list))
            total_tokens = max(0, int(token_list.count))
            error_count = max(0, int(token_list.lexical_error_count))
            self.table.setRowCount(total_tokens)

            for index in range(total_tokens):
                token = token_list.tokens[index]
                type_name = _decode(token.type_name)
                lexeme = _decode(token.lexeme)
                line = int(token.line)
                column = int(token.column)
                length = max(1, int(token.length))

                cells = [
                    QTableWidgetItem(str(line)),
                    QTableWidgetItem(str(column)),
                    QTableWidgetItem(lexeme),
                    QTableWidgetItem(type_name),
                ]
                cells[0].setTextAlignment(Qt.AlignCenter)
                cells[1].setTextAlignment(Qt.AlignCenter)

                if token.is_error:
                    for item in cells:
                        item.setBackground(QColor("#fee2e2"))
                        item.setForeground(QColor("#991b1b"))

                    code = _decode(token.error_code_str).strip() or "LEXICAL ERROR"
                    message = _decode(token.error_message).strip()
                    suggestion = _decode(token.error_suggestion).strip()
                    if not message:
                        message = "The lexer marked this token as invalid, but did not provide an error message."

                    diagnostic = Diagnostic(
                        category=CATEGORY_LEXICAL,
                        code=code,
                        message=message,
                        suggestion=suggestion,
                        line=line,
                        column=column,
                        length=length,
                    )
                    self._token_errors[index] = diagnostic
                    self._lexical_diagnostics.append(diagnostic)
                    row_tooltip = f"{code}: {message}"
                    if suggestion:
                        row_tooltip += f"\nSuggestion: {suggestion}"
                    for item in cells:
                        item.setToolTip(row_tooltip)
                else:
                    for item in cells:
                        item.setForeground(QColor("#0f172a"))

                for column_index, item in enumerate(cells):
                    self.table.setItem(index, column_index, item)
        except Exception as exc:
            self.lbl_summary.setText(f"Lexical analysis failed: {exc}")
            self.lbl_summary.setStyleSheet("font-weight: 600; color: #b91c1c;")
            return
        finally:
            if token_list.tokens:
                KORA_CORE.free_token_list(ctypes.byref(token_list))

        self.editor.set_diagnostic_marks(self._lexical_diagnostics)
        self.lbl_error_title.setText("Lexical error details")
        self.lbl_error_message.setText("Select a red token row to view the lexer message.")
        self.lbl_error_suggestion.clear()

        if error_count:
            self.lbl_summary.setText(
                f"Total tokens: {total_tokens} | Lexical errors: {error_count} (select a red row for details)"
            )
            self.lbl_summary.setStyleSheet("font-weight: 600; color: #dc2626;")
        else:
            self.lbl_summary.setText(
                f"Total tokens: {total_tokens} | Lexical errors: 0 (Lexical analysis successful)"
            )
            self.lbl_summary.setStyleSheet("font-weight: 600; color: #16a34a;")


# ---------------------------------------------------------------------------
# DIAGNOSTIC DISPLAY WIDGETS
# ---------------------------------------------------------------------------

class CountBadge(QFrame):
    """Clickable count badge used to filter diagnostics by category."""

    clicked = Signal(str)

    def __init__(self, category):
        super().__init__()
        self.category = category
        self._active = False
        self.setObjectName("countBadge")
        self.setCursor(Qt.PointingHandCursor)
        self.setToolTip(f"Click to show only {category.lower()} diagnostics. Click again to show all.")

        layout = QHBoxLayout(self)
        layout.setContentsMargins(12, 6, 12, 6)
        layout.setSpacing(8)

        self.lbl_title = QLabel(f"{category} Errors")
        self.lbl_count = QLabel("0")
        self.lbl_title.setAttribute(Qt.WA_TransparentForMouseEvents, True)
        self.lbl_count.setAttribute(Qt.WA_TransparentForMouseEvents, True)
        layout.addWidget(self.lbl_title)
        layout.addWidget(self.lbl_count)
        self.set_count(0)

    def mousePressEvent(self, event):
        if event.button() == Qt.LeftButton:
            self.clicked.emit(self.category)
        super().mousePressEvent(event)

    def set_active(self, active: bool):
        self._active = bool(active)
        self._apply_style()

    def set_count(self, count: int):
        self._count = max(0, int(count))
        self.lbl_count.setText(str(self._count))
        self._apply_style()

    def _apply_style(self):
        colors = CATEGORY_COLORS[self.category]
        if self._count > 0:
            border_width = 2 if self._active else 1
            self.setStyleSheet(
                f"#countBadge {{ background-color: {colors['bg']}; "
                f"border: {border_width}px solid {colors['fg']}; border-radius: 6px; }}"
            )
            self.lbl_title.setStyleSheet(f"color: {colors['fg']}; font-weight: 600;")
            self.lbl_count.setStyleSheet(
                f"color: {colors['fg']}; font-size: 16px; font-weight: 800;"
            )
        else:
            border_color = colors["fg"] if self._active else "#e2e8f0"
            border_width = 2 if self._active else 1
            self.setStyleSheet(
                f"#countBadge {{ background-color: #f8fafc; "
                f"border: {border_width}px solid {border_color}; border-radius: 6px; }}"
            )
            self.lbl_title.setStyleSheet("color: #64748b; font-weight: 500;")
            self.lbl_count.setStyleSheet("color: #64748b; font-size: 16px; font-weight: 700;")


class DiagnosticCard(QFrame):
    """One diagnostic: code badge, category, location, message, expected/found, fix."""

    def __init__(self, d: Diagnostic):
        super().__init__()
        # Let mouse clicks reach the list item underneath (click-to-jump, selection)
        self.setAttribute(Qt.WA_TransparentForMouseEvents, True)
        colors = CATEGORY_COLORS.get(d.category, CATEGORY_COLORS[CATEGORY_SYNTAX])

        layout = QVBoxLayout(self)
        layout.setContentsMargins(10, 8, 10, 8)
        layout.setSpacing(3)

        header = QLabel(
            f'<span style="background-color:{colors["bg"]}; color:{colors["fg"]}; font-weight:700;">'
            f'&nbsp;{escape(d.code)}&nbsp;</span>&nbsp;&nbsp;'
            f'<b style="color:{colors["fg"]};">{escape(d.category)}</b>'
            f'<span style="color:#64748b;">&nbsp;&nbsp;•&nbsp;&nbsp;{escape(format_location(d))}</span>'
        )
        header.setTextFormat(Qt.RichText)
        layout.addWidget(header)

        message = QLabel(d.message)
        message.setTextFormat(Qt.PlainText)
        message.setWordWrap(True)
        message.setStyleSheet("color: #0f172a; font-size: 13px;")
        layout.addWidget(message)

        expected_found = format_expected_found(d)
        if expected_found:
            ef_label = QLabel(expected_found)
            ef_label.setTextFormat(Qt.PlainText)
            ef_label.setWordWrap(True)
            ef_label.setStyleSheet("color: #475569; font-size: 12px;")
            layout.addWidget(ef_label)

        if d.suggestion:
            fix_label = QLabel(f"<b>Fix:</b> {escape(d.suggestion)}")
            fix_label.setTextFormat(Qt.RichText)
            fix_label.setWordWrap(True)
            fix_label.setStyleSheet("color: #0f766e; font-size: 12px;")
            layout.addWidget(fix_label)


class DiagnosticListWidget(QListWidget):
    """QListWidget that announces when it is resized, so wrapped cards can be re-fitted."""
    resized = Signal()

    def resizeEvent(self, event):
        super().resizeEvent(event)
        self.resized.emit()


# ---------------------------------------------------------------------------
# SYNTAX ANALYZER SCREEN
# ---------------------------------------------------------------------------

class SyntaxScreen(QWidget):
    MAX_VISIBLE_DIAGNOSTICS = 200

    def __init__(self, switch_home_callback):
        super().__init__()
        self.switch_home = switch_home_callback
        self._diagnostics = []
        self._active_filter = None
        self._visible_diagnostic_indices = []
        self._list_items_by_diagnostic = {}
        self._current_diagnostic_index = None

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        toolbar, self.combo_examples = create_toolbar(
            self.switch_home, self.open_file, self.load_example,
            self.run_analysis, self.clear_all
        )
        layout.addWidget(toolbar)

        self.status_banner = QLabel("Ready to analyze.")
        self.status_banner.setAlignment(Qt.AlignCenter)
        self.status_banner.setStyleSheet("""
            QLabel {
                background-color: #f1f5f9;
                color: #334155;
                font-size: 13px;
                font-weight: 600;
                padding: 10px;
                border-bottom: 1px solid #cbd5e1;
            }
        """)
        layout.addWidget(self.status_banner)

        counts_bar = QFrame()
        counts_bar.setObjectName("countsBar")
        counts_bar.setStyleSheet(
            "#countsBar { background-color: #ffffff; border-bottom: 1px solid #e2e8f0; }"
        )
        counts_layout = QHBoxLayout(counts_bar)
        counts_layout.setContentsMargins(12, 8, 12, 8)
        counts_layout.setSpacing(10)

        self.count_badges = {}
        for category in CATEGORIES:
            badge = CountBadge(category)
            badge.clicked.connect(self.toggle_category_filter)
            self.count_badges[category] = badge
            counts_layout.addWidget(badge)
        counts_layout.addStretch()

        # Temporary semantic preview remains until the backend API is finalized.
        self.chk_demo = QCheckBox("Include sample semantic errors (demo only)")
        self.chk_demo.setStyleSheet("color: #64748b;")
        self.chk_demo.setToolTip(
            "Adds sample semantic diagnostics so the Semantic count and colors can be previewed."
        )
        self.chk_demo.toggled.connect(self.on_demo_toggled)
        counts_layout.addWidget(self.chk_demo)
        layout.addWidget(counts_bar)

        splitter = QSplitter(Qt.Horizontal)
        splitter.setStyleSheet("QSplitter::handle { background-color: #e2e8f0; width: 3px; }")

        left_widget = QWidget()
        left_layout = QVBoxLayout(left_widget)
        left_layout.setContentsMargins(12, 12, 6, 12)
        lbl_code = QLabel("Source Code (.kora):")
        lbl_code.setStyleSheet("font-weight: 600; color: #334155; margin-bottom: 4px;")
        left_layout.addWidget(lbl_code)

        self.editor = KoraCodeEditor()
        self.editor.textChanged.connect(self.editor.clear_diagnostic_marks)
        self.editor.cursorPositionChanged.connect(self.update_editor_status)
        left_layout.addWidget(self.editor)
        splitter.addWidget(left_widget)

        right_widget = QWidget()
        right_layout = QVBoxLayout(right_widget)
        right_layout.setContentsMargins(6, 12, 12, 12)
        lbl_diag = QLabel("Diagnostics (click to jump; F8 / Shift+F8 to navigate):")
        lbl_diag.setStyleSheet("font-weight: 600; color: #334155; margin-bottom: 4px;")
        right_layout.addWidget(lbl_diag)

        self.diag_list = DiagnosticListWidget()
        self.diag_list.setStyleSheet("""
            QListWidget {
                background-color: #ffffff;
                color: #0f172a;
                border: 1px solid #cbd5e1;
                border-radius: 6px;
                padding: 4px;
                outline: 0px;
            }
            QListWidget:focus { border: 1px solid #2563eb; }
            QListWidget::item {
                color: #0f172a;
                background-color: #ffffff;
                border-bottom: 1px solid #f1f5f9;
                padding: 0px;
                border-radius: 4px;
            }
            QListWidget::item:hover { background-color: #f1f5f9; color: #0f172a; }
            QListWidget::item:selected { background-color: #eff6ff; color: #0f172a; }
            QListWidget::item:disabled { color: #94a3b8; }
        """)
        self.diag_list.setVerticalScrollMode(QListWidget.ScrollPerPixel)
        self.diag_list.itemClicked.connect(self.on_diag_clicked)
        self.diag_list.itemActivated.connect(self.on_diag_clicked)
        self.diag_list.resized.connect(self.fit_diagnostic_items)
        right_layout.addWidget(self.diag_list)
        splitter.addWidget(right_widget)

        splitter.setSizes([550, 450])
        layout.addWidget(splitter, 1)

        self.editor_status_bar = QFrame()
        self.editor_status_bar.setStyleSheet(
            "QFrame { background-color: #f8fafc; border-top: 1px solid #e2e8f0; }"
        )
        status_layout = QHBoxLayout(self.editor_status_bar)
        status_layout.setContentsMargins(12, 5, 12, 5)
        self.lbl_cursor_status = QLabel("Ln 1, Col 1")
        self.lbl_cursor_status.setStyleSheet("color: #64748b; font-family: Consolas, monospace;")
        self.lbl_error_status = QLabel("Errors: 0")
        self.lbl_error_status.setStyleSheet("color: #475569; font-weight: 600;")
        status_layout.addWidget(self.lbl_cursor_status)
        status_layout.addStretch()
        status_layout.addWidget(self.lbl_error_status)
        layout.addWidget(self.editor_status_bar)

        shortcut = QShortcut(QKeySequence("F5"), self)
        shortcut.activated.connect(self.run_analysis)
        shortcut_ret = QShortcut(QKeySequence("Ctrl+Return"), self)
        shortcut_ret.activated.connect(self.run_analysis)
        shortcut_next = QShortcut(QKeySequence("F8"), self)
        shortcut_next.activated.connect(lambda: self.navigate_diagnostic(1))
        shortcut_previous = QShortcut(QKeySequence("Shift+F8"), self)
        shortcut_previous.activated.connect(lambda: self.navigate_diagnostic(-1))

        self.update_editor_status()

    def update_editor_status(self):
        cursor = self.editor.textCursor()
        self.lbl_cursor_status.setText(
            f"Ln {cursor.blockNumber() + 1}, Col {cursor.positionInBlock() + 1}"
        )

    def update_error_status(self):
        total = len(self._diagnostics)
        if self._current_diagnostic_index is None or not self._visible_diagnostic_indices:
            self.lbl_error_status.setText(f"Errors: {total}")
            return
        try:
            selected_position = self._visible_diagnostic_indices.index(
                self._current_diagnostic_index
            ) + 1
            visible_total = len(self._visible_diagnostic_indices)
            self.lbl_error_status.setText(
                f"Errors: {total}  •  Selected: {selected_position}/{visible_total}"
            )
        except ValueError:
            self.lbl_error_status.setText(f"Errors: {total}")

    def open_file(self):
        filename, _ = QFileDialog.getOpenFileName(
            self, "Open Kora File", "examples", "Kora Files (*.kora)"
        )
        if filename:
            try:
                with open(filename, "r", encoding="utf-8") as file:
                    self.editor.setPlainText(file.read())
                self.run_analysis()
            except Exception as exc:
                self.status_banner.setText(f"Error opening file: {exc}")

    def load_example(self, combo, idx):
        if idx > 0:
            path = combo.itemData(idx)
            if path and Path(path).exists():
                try:
                    with open(path, "r", encoding="utf-8") as file:
                        self.editor.setPlainText(file.read())
                    self.run_analysis()
                except Exception as exc:
                    self.status_banner.setText(f"Error loading example: {exc}")

    def clear_all(self):
        self.editor.clear()
        self.editor.clear_diagnostic_marks()
        self.diag_list.clear()
        self._diagnostics = []
        self._visible_diagnostic_indices = []
        self._list_items_by_diagnostic = {}
        self._current_diagnostic_index = None
        self._active_filter = None
        for category, badge in self.count_badges.items():
            badge.set_count(0)
            badge.set_active(False)
        self.status_banner.setText("Ready to analyze.")
        self.status_banner.setStyleSheet(
            "background-color: #f1f5f9; color: #334155; padding: 10px; font-weight: 600;"
        )
        self.update_error_status()

    def on_demo_toggled(self, _checked):
        if self.editor.toPlainText().strip():
            self.run_analysis()

    def run_analysis(self):
        if KORA_CORE is None:
            self.status_banner.setText(
                f"Compiler backend unavailable: {KORA_CORE_LOAD_ERROR or 'koracore.dll was not loaded.'}"
            )
            self.status_banner.setStyleSheet(
                "background-color: #fee2e2; color: #b91c1c; padding: 10px; font-weight: 600;"
            )
            return

        source = self.editor.toPlainText().encode("utf-8")
        try:
            diagnostics = get_diagnostics(source)
        except Exception as exc:
            self.status_banner.setText(f"Analysis failed: {exc}")
            self.status_banner.setStyleSheet(
                "background-color: #fee2e2; color: #b91c1c; padding: 10px; font-weight: 600;"
            )
            return

        if self.chk_demo.isChecked():
            diagnostics += sample_semantic_diagnostics(self.editor.blockCount())
            diagnostics.sort(key=lambda diagnostic: (diagnostic.line, diagnostic.column))

        self.show_diagnostics(diagnostics)

    def show_diagnostics(self, diagnostics):
        """Update counts, status, editor marks, and the capped diagnostic list."""
        self._diagnostics = sorted(
            list(diagnostics), key=lambda diagnostic: (diagnostic.line, diagnostic.column)
        )
        self._current_diagnostic_index = None
        counts = count_by_category(self._diagnostics)
        for category, badge in self.count_badges.items():
            badge.set_count(counts.get(category, 0))
            badge.set_active(self._active_filter == category)

        self.editor.set_diagnostic_marks(self._diagnostics)
        total = len(self._diagnostics)

        if total == 0:
            self.status_banner.setText("✓ No errors found.")
            self.status_banner.setStyleSheet("""
                background-color: #dcfce7;
                color: #15803d;
                font-size: 13px;
                font-weight: 600;
                padding: 10px;
                border-bottom: 1px solid #86efac;
            """)
        else:
            self.status_banner.setText(
                f"⚠ {total} error(s) found: {counts.get(CATEGORY_LEXICAL, 0)} lexical, "
                f"{counts.get(CATEGORY_SYNTAX, 0)} syntax, "
                f"{counts.get(CATEGORY_SEMANTIC, 0)} semantic."
            )
            self.status_banner.setStyleSheet("""
                background-color: #fee2e2;
                color: #b91c1c;
                font-size: 13px;
                font-weight: 600;
                padding: 10px;
                border-bottom: 1px solid #fca5a5;
            """)

        self.render_diagnostic_list()
        self.update_error_status()

    def toggle_category_filter(self, category):
        self._active_filter = None if self._active_filter == category else category
        for name, badge in self.count_badges.items():
            badge.set_active(name == self._active_filter)
        self._current_diagnostic_index = None
        self.render_diagnostic_list()
        self.update_error_status()

    def render_diagnostic_list(self):
        self.diag_list.clear()
        self._list_items_by_diagnostic = {}

        if self._active_filter is None:
            visible_indices = list(range(len(self._diagnostics)))
        else:
            visible_indices = [
                index for index, diagnostic in enumerate(self._diagnostics)
                if diagnostic.category == self._active_filter
            ]
        self._visible_diagnostic_indices = visible_indices

        if not visible_indices:
            item = QListWidgetItem()
            item.setFlags(item.flags() & ~Qt.ItemIsSelectable)
            if not self._diagnostics:
                message = "✓ No errors found. The source passed the available analysis checks."
                color = "#15803d"
            else:
                message = f"No {self._active_filter.lower()} errors found."
                color = "#64748b"
            label = QLabel(message)
            label.setWordWrap(True)
            label.setAttribute(Qt.WA_TransparentForMouseEvents, True)
            label.setStyleSheet(f"color: {color}; padding: 10px;")
            self.diag_list.addItem(item)
            self.diag_list.setItemWidget(item, label)
            self.fit_diagnostic_items()
            return

        displayed_indices = visible_indices[:self.MAX_VISIBLE_DIAGNOSTICS]
        for diagnostic_index in displayed_indices:
            diagnostic = self._diagnostics[diagnostic_index]
            item = QListWidgetItem()
            item.setData(Qt.UserRole, diagnostic_index)
            self.diag_list.addItem(item)
            self.diag_list.setItemWidget(item, DiagnosticCard(diagnostic))
            self._list_items_by_diagnostic[diagnostic_index] = item

        hidden_count = len(visible_indices) - len(displayed_indices)
        if hidden_count > 0:
            item = QListWidgetItem()
            item.setFlags(item.flags() & ~Qt.ItemIsSelectable)
            label = QLabel(
                f"…and {hidden_count} more. Use F8 / Shift+F8 to navigate all matching diagnostics."
            )
            label.setWordWrap(True)
            label.setAttribute(Qt.WA_TransparentForMouseEvents, True)
            label.setStyleSheet(
                "color: #64748b; font-style: italic; padding: 10px; background-color: #f8fafc;"
            )
            self.diag_list.addItem(item)
            self.diag_list.setItemWidget(item, label)

        self.fit_diagnostic_items()

    def fit_diagnostic_items(self):
        """Fit wrapped diagnostic cards to the list's current width."""
        width = self.diag_list.viewport().width()
        if width <= 0:
            return
        for index in range(self.diag_list.count()):
            item = self.diag_list.item(index)
            widget = self.diag_list.itemWidget(item)
            if widget is None:
                continue
            height = widget.heightForWidth(width) if widget.hasHeightForWidth() else -1
            if height < 0:
                height = widget.sizeHint().height()
            item.setSizeHint(QSize(width, max(height, widget.minimumSizeHint().height())))

    def _select_diagnostic(self, diagnostic_index):
        if not 0 <= diagnostic_index < len(self._diagnostics):
            return
        self._current_diagnostic_index = diagnostic_index
        diagnostic = self._diagnostics[diagnostic_index]
        self.editor.highlight_span(
            diagnostic.line, diagnostic.column, diagnostic.length, diagnostic.category
        )

        item = self._list_items_by_diagnostic.get(diagnostic_index)
        if item is not None:
            self.diag_list.setCurrentItem(item)
            self.diag_list.scrollToItem(item)
        else:
            # The diagnostic may be beyond the 200-card display cap. It is still
            # reachable with F8/Shift+F8 and its source span is highlighted.
            self.diag_list.clearSelection()

        self.update_error_status()

    def on_diag_clicked(self, item):
        diagnostic_index = item.data(Qt.UserRole)
        if isinstance(diagnostic_index, int):
            self._select_diagnostic(diagnostic_index)

    def navigate_diagnostic(self, direction):
        """Move to the next/previous diagnostic in the active category filter."""
        if not self._visible_diagnostic_indices:
            self.lbl_error_status.setText("Errors: 0 in current filter")
            return

        indices = self._visible_diagnostic_indices
        if self._current_diagnostic_index not in indices:
            next_index = indices[0] if direction >= 0 else indices[-1]
        else:
            current_position = indices.index(self._current_diagnostic_index)
            next_position = (current_position + direction) % len(indices)
            next_index = indices[next_position]

        self._select_diagnostic(next_index)


# ---------------------------------------------------------------------------
# HOMEPAGE SCREEN
# ---------------------------------------------------------------------------

class HomeScreen(QWidget):
    def __init__(self, switch_lexical_callback, switch_syntax_callback):
        super().__init__()

        layout = QVBoxLayout(self)
        layout.setAlignment(Qt.AlignCenter)
        layout.setSpacing(28)

        # Title & Tagline Container
        header_container = QWidget()
        h_layout = QVBoxLayout(header_container)
        h_layout.setAlignment(Qt.AlignCenter)
        h_layout.setSpacing(8)

        title = QLabel("Kora Language Studio")
        title.setAlignment(Qt.AlignCenter)
        title.setStyleSheet("""
            QLabel {
                font-size: 32px;
                font-weight: 800;
                color: #0f172a;
                letter-spacing: -0.5px;
            }
        """)
        h_layout.addWidget(title)

        tagline = QLabel("Lexical & Syntax Analyzer for the Kora Music-Oriented Programming Language")
        tagline.setAlignment(Qt.AlignCenter)
        tagline.setStyleSheet("""
            QLabel {
                font-size: 15px;
                color: #64748b;
                font-weight: 400;
            }
        """)
        h_layout.addWidget(tagline)
        layout.addWidget(header_container)

        # Buttons Container
        btn_container = QWidget()
        b_layout = QHBoxLayout(btn_container)
        b_layout.setSpacing(24)

        btn_lex = QPushButton("Lexical Analyzer\n\nTokenize code, inspect tokens,\nand detect lexical errors")
        btn_lex.setFixedSize(260, 140)
        btn_lex.setCursor(Qt.PointingHandCursor)
        btn_lex.setStyleSheet("""
            QPushButton {
                background-color: #ffffff;
                color: #1e293b;
                font-size: 14px;
                font-weight: 600;
                border: 2px solid #e2e8f0;
                border-radius: 12px;
                padding: 16px;
                text-align: center;
            }
            QPushButton:hover {
                border-color: #2563eb;
                background-color: #eff6ff;
                color: #1d4ed8;
            }
        """)
        btn_lex.clicked.connect(switch_lexical_callback)
        b_layout.addWidget(btn_lex)

        btn_syn = QPushButton("Syntax Analyzer\n\nParse grammar, inspect AST,\nand highlight syntax diagnostics")
        btn_syn.setFixedSize(260, 140)
        btn_syn.setCursor(Qt.PointingHandCursor)
        btn_syn.setStyleSheet("""
            QPushButton {
                background-color: #ffffff;
                color: #1e293b;
                font-size: 14px;
                font-weight: 600;
                border: 2px solid #e2e8f0;
                border-radius: 12px;
                padding: 16px;
                text-align: center;
            }
            QPushButton:hover {
                border-color: #2563eb;
                background-color: #eff6ff;
                color: #1d4ed8;
            }
        """)
        btn_syn.clicked.connect(switch_syntax_callback)
        b_layout.addWidget(btn_syn)

        layout.addWidget(btn_container)

        # Footer info
        backend_label = (
            "Hand-crafted compiler engine in C11 (koracore.dll) • PySide6 Desktop UI"
            if KORA_CORE is not None
            else "Backend DLL not found • Build koracore.dll to enable analysis"
        )
        lbl_info = QLabel(backend_label)
        lbl_info.setStyleSheet("color: #94a3b8; font-size: 12px;")
        lbl_info.setAlignment(Qt.AlignCenter)
        layout.addWidget(lbl_info)


# ---------------------------------------------------------------------------
# MAIN APPLICATION WINDOW
# ---------------------------------------------------------------------------

class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("Kora Language Studio")
        self.resize(1100, 720)

        # Stacked Screens
        self.stack = QStackedWidget()

        self.home_screen = HomeScreen(
            switch_lexical_callback=lambda: self.stack.setCurrentIndex(1),
            switch_syntax_callback=lambda: self.stack.setCurrentIndex(2)
        )
        self.lexical_screen = LexicalScreen(
            switch_home_callback=lambda: self.stack.setCurrentIndex(0)
        )
        self.syntax_screen = SyntaxScreen(
            switch_home_callback=lambda: self.stack.setCurrentIndex(0)
        )

        self.stack.addWidget(self.home_screen)     # Index 0
        self.stack.addWidget(self.lexical_screen)  # Index 1
        self.stack.addWidget(self.syntax_screen)   # Index 2

        self.setCentralWidget(self.stack)

        # App-wide light theme styling
        self.setStyleSheet("""
            QMainWindow {
                background-color: #f8fafc;
            }
            QWidget {
                font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, "Helvetica Neue", Arial, sans-serif;
            }
        """)


def apply_light_palette(app):
    app.setStyle("Fusion")
    palette = QPalette()
    palette.setColor(QPalette.Window, QColor("#f8fafc"))
    palette.setColor(QPalette.WindowText, QColor("#0f172a"))
    palette.setColor(QPalette.Base, QColor("#ffffff"))
    palette.setColor(QPalette.AlternateBase, QColor("#f8fafc"))
    palette.setColor(QPalette.ToolTipBase, QColor("#ffffff"))
    palette.setColor(QPalette.ToolTipText, QColor("#0f172a"))
    palette.setColor(QPalette.Text, QColor("#0f172a"))
    palette.setColor(QPalette.Button, QColor("#f1f5f9"))
    palette.setColor(QPalette.ButtonText, QColor("#0f172a"))
    palette.setColor(QPalette.BrightText, QColor("#ffffff"))
    palette.setColor(QPalette.Highlight, QColor("#dbeafe"))
    palette.setColor(QPalette.HighlightedText, QColor("#1e3a8a"))
    palette.setColor(QPalette.PlaceholderText, QColor("#94a3b8"))
    palette.setColor(QPalette.Disabled, QPalette.Text, QColor("#94a3b8"))
    palette.setColor(QPalette.Disabled, QPalette.ButtonText, QColor("#94a3b8"))
    palette.setColor(QPalette.Disabled, QPalette.WindowText, QColor("#94a3b8"))
    app.setPalette(palette)


def main():
    app = QApplication(sys.argv)
    app.setApplicationName("Kora Language Studio")
    apply_light_palette(app)
    window = MainWindow()
    window.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()