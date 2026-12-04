import sys
import os
import ctypes
from pathlib import Path
from PySide6.QtCore import Qt, QRect, QSize
from PySide6.QtGui import (
    QColor, QFont, QPainter, QPalette, QTextFormat, QTextCharFormat, QTextCursor, QKeySequence, QShortcut
)
from PySide6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout,
    QLabel, QPushButton, QFileDialog, QComboBox, QTableWidget, QTableWidgetItem,
    QHeaderView, QSplitter, QStackedWidget, QPlainTextEdit,
    QListWidget, QListWidgetItem, QFrame, QTextEdit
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

KORA_CORE = load_koracore_dll()

# ---------------------------------------------------------------------------
# CODE EDITOR WITH LINE NUMBER AREA & SPAN HIGHLIGHTING
# ---------------------------------------------------------------------------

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

        painter.setPen(QColor("#64748b"))
        font = self.font()
        font.setPointSize(10)
        painter.setFont(font)

        while block.isValid() and top <= event.rect().bottom():
            if block.isVisible() and bottom >= event.rect().top():
                number = str(block_number + 1)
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

        selections = list(self._error_selections)
        if not self.isReadOnly():
            line_format = QTextCharFormat()
            line_format.setBackground(QColor("#f8fafc"))
            line_format.setProperty(QTextFormat.FullWidthSelection, True)

            selection = QTextEdit.ExtraSelection()
            selection.format = line_format
            selection.cursor = self.textCursor()
            selection.cursor.clearSelection()
            selections.append(selection)

        self.setExtraSelections(selections)
        
    def highlight_span(self, line: int, column: int, length: int):
        """Highlight exact offending span and scroll into view."""
        self._error_selections = []

        # Find position
        doc = self.document()
        block = doc.findBlockByLineNumber(line - 1)
        if not block.isValid():
            return

        block_pos = block.position()
        target_pos = block_pos + (column - 1)
        doc_len = doc.characterCount()
        if target_pos >= doc_len:
            target_pos = max(0, doc_len - 1)

        cursor = QTextCursor(doc)
        cursor.setPosition(target_pos)

        sel_len = max(1, length)
        end_pos = min(target_pos + sel_len, doc_len - 1)
        cursor.setPosition(end_pos, QTextCursor.KeepAnchor)

        # Highlight span in red
        error_format = QTextCharFormat()
        error_format.setBackground(QColor("#fecaca"))
        error_format.setForeground(QColor("#991b1b"))

        selection = QTextEdit.ExtraSelection()
        selection.format = error_format
        selection.cursor = cursor
        self._error_selections.append(selection)
        # Center on target
        self.setTextCursor(cursor)
        self.ensureCursorVisible()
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

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        # Toolbar
        toolbar, self.combo_examples = create_toolbar(
            self.switch_home, self.open_file, self.load_example,
            self.run_analysis, self.clear_all
        )
        layout.addWidget(toolbar)

        # Splitter: Editor on left, Table on right
        splitter = QSplitter(Qt.Horizontal)
        splitter.setStyleSheet("QSplitter::handle { background-color: #e2e8f0; width: 3px; }")

        # Left Container (Editor)
        left_widget = QWidget()
        left_layout = QVBoxLayout(left_widget)
        left_layout.setContentsMargins(12, 12, 6, 12)
        lbl_code = QLabel("Source Code (.kora):")
        lbl_code.setStyleSheet("font-weight: 600; color: #334155; margin-bottom: 4px;")
        left_layout.addWidget(lbl_code)

        self.editor = KoraCodeEditor()
        left_layout.addWidget(self.editor)
        splitter.addWidget(left_widget)

        # Right Container (Token Table)
        right_widget = QWidget()
        right_layout = QVBoxLayout(right_widget)
        right_layout.setContentsMargins(6, 12, 12, 12)
        lbl_table = QLabel("Token Table:")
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
            QTableWidget::item {
                color: #0f172a;
                padding: 4px 8px;
            }
            QTableWidget::item:hover {
                background-color: #eff6ff;
                color: #0f172a;
            }
            QTableWidget::item:selected {
                background-color: #dbeafe;
                color: #0f172a;
            }
            QTableWidget::item:disabled {
                color: #94a3b8;
            }
            QTableWidget:focus {
                border: 1px solid #2563eb;
            }
            QHeaderView::section {
                background-color: #f1f5f9;
                color: #0f172a;
                font-weight: 600;
                padding: 6px;
                border: none;
                border-bottom: 1px solid #cbd5e1;
            }
        """)
        right_layout.addWidget(self.table)
        splitter.addWidget(right_widget)

        splitter.setSizes([500, 500])
        layout.addWidget(splitter, 1)

        # Summary Bar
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
        s_layout.addWidget(self.lbl_summary)
        layout.addWidget(self.summary_bar)

        # Shortcut for analyze
        shortcut = QShortcut(QKeySequence("F5"), self)
        shortcut.activated.connect(self.run_analysis)
        shortcut_ret = QShortcut(QKeySequence("Ctrl+Return"), self)
        shortcut_ret.activated.connect(self.run_analysis)

    def open_file(self):
        filename, _ = QFileDialog.getOpenFileName(self, "Open Kora File", "examples", "Kora Files (*.kora)")
        if filename:
            try:
                with open(filename, "r", encoding="utf-8") as f:
                    self.editor.setPlainText(f.read())
                self.run_analysis()
            except Exception as e:
                self.lbl_summary.setText(f"Error opening file: {e}")

    def load_example(self, combo, idx):
        if idx > 0:
            path = combo.itemData(idx)
            if path and Path(path).exists():
                with open(path, "r", encoding="utf-8") as f:
                    self.editor.setPlainText(f.read())
                self.run_analysis()

    def clear_all(self):
        self.editor.clear()
        self.table.setRowCount(0)
        self.lbl_summary.setText("Ready. Total tokens: 0 | Lexical errors: 0")

    def run_analysis(self):
        source = self.editor.toPlainText().encode("utf-8")
        token_list = TokenList()
        KORA_CORE.lex_source(source, ctypes.byref(token_list))

        self.table.setRowCount(token_list.count)
        error_count = token_list.lexical_error_count

        for i in range(token_list.count):
            t = token_list.tokens[i]
            type_name = t.type_name.decode("utf-8", errors="replace")
            lexeme = t.lexeme.decode("utf-8", errors="replace") if t.lexeme else ""

            item_line = QTableWidgetItem(str(t.line))
            item_col = QTableWidgetItem(str(t.column))
            item_lex = QTableWidgetItem(lexeme)
            item_type = QTableWidgetItem(type_name)

            item_line.setTextAlignment(Qt.AlignCenter)
            item_col.setTextAlignment(Qt.AlignCenter)

            if t.is_error:
                red_bg = QColor("#fee2e2")
                red_fg = QColor("#991b1b")
                for it in (item_line, item_col, item_lex, item_type):
                    it.setBackground(red_bg)
                    it.setForeground(red_fg)
            else:
                normal_fg = QColor("#0f172a")
                for it in (item_line, item_col, item_lex, item_type):
                    it.setForeground(normal_fg)

            self.table.setItem(i, 0, item_line)
            self.table.setItem(i, 1, item_col)
            self.table.setItem(i, 2, item_lex)
            self.table.setItem(i, 3, item_type)

        KORA_CORE.free_token_list(ctypes.byref(token_list))

        if error_count > 0:
            self.lbl_summary.setText(f"Total tokens: {self.table.rowCount()} | Lexical errors: {error_count} (Highlighted in red)")
            self.lbl_summary.setStyleSheet("font-weight: 600; color: #dc2626;")
        else:
            self.lbl_summary.setText(f"Total tokens: {self.table.rowCount()} | Lexical errors: 0 (Lexical analysis successful)")
            self.lbl_summary.setStyleSheet("font-weight: 600; color: #16a34a;")


# ---------------------------------------------------------------------------
# SYNTAX ANALYZER SCREEN
# ---------------------------------------------------------------------------

class SyntaxScreen(QWidget):
    def __init__(self, switch_home_callback):
        super().__init__()
        self.switch_home = switch_home_callback

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        # Toolbar
        toolbar, self.combo_examples = create_toolbar(
            self.switch_home, self.open_file, self.load_example,
            self.run_analysis, self.clear_all
        )
        layout.addWidget(toolbar)

        # Status Banner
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

        # Splitter: Editor on left, Diagnostics on right
        splitter = QSplitter(Qt.Horizontal)
        splitter.setStyleSheet("QSplitter::handle { background-color: #e2e8f0; width: 3px; }")

        # Left Container (Editor)
        left_widget = QWidget()
        left_layout = QVBoxLayout(left_widget)
        left_layout.setContentsMargins(12, 12, 6, 12)
        lbl_code = QLabel("Source Code (.kora):")
        lbl_code.setStyleSheet("font-weight: 600; color: #334155; margin-bottom: 4px;")
        left_layout.addWidget(lbl_code)

        self.editor = KoraCodeEditor()
        left_layout.addWidget(self.editor)
        splitter.addWidget(left_widget)

        # Right Container (Diagnostic List)
        right_widget = QWidget()
        right_layout = QVBoxLayout(right_widget)
        right_layout.setContentsMargins(6, 12, 12, 12)
        lbl_diag = QLabel("Syntax & Lexical Diagnostics (Click to Jump):")
        lbl_diag.setStyleSheet("font-weight: 600; color: #334155; margin-bottom: 4px;")
        right_layout.addWidget(lbl_diag)

        self.diag_list = QListWidget()
        self.diag_list.setWordWrap(True)
        self.diag_list.setStyleSheet("""
            QListWidget {
                background-color: #ffffff;
                color: #0f172a;
                border: 1px solid #cbd5e1;
                border-radius: 6px;
                padding: 4px;
                outline: 0px;
            }
            QListWidget:focus {
                border: 1px solid #2563eb;
            }
            QListWidget::item {
                color: #0f172a;
                background-color: #ffffff;
                border-bottom: 1px solid #f1f5f9;
                padding: 8px;
                border-radius: 4px;
            }
            QListWidget::item:hover {
                background-color: #f1f5f9;
                color: #0f172a;
            }
            QListWidget::item:selected {
                background-color: #fee2e2;
                color: #991b1b;
            }
            QListWidget::item:disabled {
                color: #94a3b8;
            }
        """)
        self.diag_list.itemClicked.connect(self.on_diag_clicked)
        right_layout.addWidget(self.diag_list)
        splitter.addWidget(right_widget)

        splitter.setSizes([550, 450])
        layout.addWidget(splitter, 1)

        # Shortcuts
        shortcut = QShortcut(QKeySequence("F5"), self)
        shortcut.activated.connect(self.run_analysis)
        shortcut_ret = QShortcut(QKeySequence("Ctrl+Return"), self)
        shortcut_ret.activated.connect(self.run_analysis)

    def open_file(self):
        filename, _ = QFileDialog.getOpenFileName(self, "Open Kora File", "examples", "Kora Files (*.kora)")
        if filename:
            try:
                with open(filename, "r", encoding="utf-8") as f:
                    self.editor.setPlainText(f.read())
                self.run_analysis()
            except Exception as e:
                self.status_banner.setText(f"Error opening file: {e}")

    def load_example(self, combo, idx):
        if idx > 0:
            path = combo.itemData(idx)
            if path and Path(path).exists():
                with open(path, "r", encoding="utf-8") as f:
                    self.editor.setPlainText(f.read())
                self.run_analysis()

    def clear_all(self):
        self.editor.clear()
        self.diag_list.clear()
        self.status_banner.setText("Ready to analyze.")
        self.status_banner.setStyleSheet("background-color: #f1f5f9; color: #334155; padding: 10px; font-weight: 600;")

    def run_analysis(self):
        source = self.editor.toPlainText().encode("utf-8")
        result = ParseResult()
        KORA_CORE.parse_source(source, ctypes.byref(result))

        self.diag_list.clear()

        if result.diagnostic_count == 0:
            self.status_banner.setText("✓ No syntax errors found. Syntax OK.")
            self.status_banner.setStyleSheet("""
                background-color: #dcfce7;
                color: #15803d;
                font-size: 13px;
                font-weight: 600;
                padding: 10px;
                border-bottom: 1px solid #86efac;
            """)
            item = QListWidgetItem("✓ All syntax structures and tokens are valid. AST generated successfully.")
            item.setForeground(QColor("#15803d"))
            self.diag_list.addItem(item)
        else:
            total_errs = result.diagnostic_count
            self.status_banner.setText(f"⚠ {total_errs} error(s) found ({result.syntax_error_count} syntax, {result.lexical_error_count} lexical).")
            self.status_banner.setStyleSheet("""
                background-color: #fee2e2;
                color: #b91c1c;
                font-size: 13px;
                font-weight: 600;
                padding: 10px;
                border-bottom: 1px solid #fca5a5;
            """)

            for i in range(result.diagnostic_count):
                d = result.diagnostics[i]
                code = d.code.decode("utf-8", errors="replace")
                msg = d.message.decode("utf-8", errors="replace")
                sugg = d.suggestion.decode("utf-8", errors="replace")
                tag = "[Lexical]" if d.is_lexical else f"[{code}]"

                item_text = f"Line {d.line}, Col {d.column} - {tag} {msg}\n  Fix: {sugg}"
                item = QListWidgetItem(item_text)
                item.setForeground(QColor("#991b1b" if not d.is_lexical else "#b45309"))
                # Store location data in item
                item.setData(Qt.UserRole, (d.line, d.column, d.length))
                self.diag_list.addItem(item)

        KORA_CORE.free_parse_result(ctypes.byref(result))

    def on_diag_clicked(self, item):
        data = item.data(Qt.UserRole)
        if data:
            line, column, length = data
            self.editor.highlight_span(line, column, length)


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
        lbl_info = QLabel("Hand-crafted compiler engine in C11 (koracore.dll) • PySide6 Desktop UI")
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
