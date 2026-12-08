"""Headless GUI tests for Kora Language Studio diagnostics.

Run from the project root with:
    python -m unittest discover -s tests -v

PySide6 is required. The native koracore.dll is not required for these tests
because they exercise the GUI using Diagnostic objects directly.
"""

import os
import unittest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtGui import QTextCursor
from PySide6.QtWidgets import QApplication, QLabel

import app as gui


class DiagnosticGuiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.qt_app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.screen = gui.SyntaxScreen(lambda: None)
        self.screen.editor.setPlainText("class Main {\n    let bpm = 120\n}\n")

    def tearDown(self):
        self.screen.close()
        self.screen.deleteLater()
        self.qt_app.processEvents()

    @staticmethod
    def diagnostic(category, line, column=5):
        return gui.Diagnostic(
            category=category,
            code=f"{category[:3].upper()}001",
            message=f"Test {category.lower()} diagnostic on line {line}.",
            suggestion="Check this source location.",
            line=line,
            column=column,
            length=1,
        )

    def test_diagnostic_list_is_capped_at_200_plus_summary_item(self):
        diagnostics = [
            self.diagnostic(gui.CATEGORY_SYNTAX, (index % 3) + 1)
            for index in range(205)
        ]
        self.screen.show_diagnostics(diagnostics)

        self.assertEqual(self.screen.diag_list.count(), 201)
        self.assertEqual(len(self.screen._visible_diagnostic_indices), 205)
        summary = self.screen.diag_list.itemWidget(self.screen.diag_list.item(200))
        self.assertIsInstance(summary, QLabel)
        self.assertIn("5 more", summary.text())
        self.assertEqual(self.screen.count_badges[gui.CATEGORY_SYNTAX]._count, 205)

    def test_category_badge_filter_can_be_toggled_off(self):
        diagnostics = [
            self.diagnostic(gui.CATEGORY_LEXICAL, 1),
            self.diagnostic(gui.CATEGORY_SYNTAX, 2),
            self.diagnostic(gui.CATEGORY_LEXICAL, 3),
            self.diagnostic(gui.CATEGORY_SEMANTIC, 4),
        ]
        self.screen.show_diagnostics(diagnostics)

        self.screen.toggle_category_filter(gui.CATEGORY_LEXICAL)
        self.assertEqual(self.screen._active_filter, gui.CATEGORY_LEXICAL)
        self.assertEqual(len(self.screen._visible_diagnostic_indices), 2)
        self.assertEqual(self.screen.diag_list.count(), 2)

        self.screen.toggle_category_filter(gui.CATEGORY_LEXICAL)
        self.assertIsNone(self.screen._active_filter)
        self.assertEqual(len(self.screen._visible_diagnostic_indices), 4)

    def test_f8_moves_forward_and_wraps(self):
        self.screen.show_diagnostics([
            self.diagnostic(gui.CATEGORY_SYNTAX, 1),
            self.diagnostic(gui.CATEGORY_SYNTAX, 2),
        ])

        self.screen.navigate_diagnostic(1)
        self.assertEqual(self.screen._current_diagnostic_index, 0)
        self.assertEqual(self.screen.editor.textCursor().blockNumber() + 1, 1)

        self.screen.navigate_diagnostic(1)
        self.assertEqual(self.screen._current_diagnostic_index, 1)
        self.assertEqual(self.screen.editor.textCursor().blockNumber() + 1, 2)

        self.screen.navigate_diagnostic(1)
        self.assertEqual(self.screen._current_diagnostic_index, 0)

    def test_shift_f8_starts_at_last_error_and_moves_back(self):
        self.screen.show_diagnostics([
            self.diagnostic(gui.CATEGORY_SYNTAX, 1),
            self.diagnostic(gui.CATEGORY_SYNTAX, 2),
        ])

        self.screen.navigate_diagnostic(-1)
        self.assertEqual(self.screen._current_diagnostic_index, 1)
        self.assertEqual(self.screen.editor.textCursor().blockNumber() + 1, 2)

        self.screen.navigate_diagnostic(-1)
        self.assertEqual(self.screen._current_diagnostic_index, 0)

    def test_clicking_diagnostic_moves_editor_to_its_source_span(self):
        self.screen.show_diagnostics([
            self.diagnostic(gui.CATEGORY_SYNTAX, 2, column=9),
        ])
        item = self.screen.diag_list.item(0)
        self.screen.on_diag_clicked(item)

        cursor = self.screen.editor.textCursor()
        self.assertEqual(cursor.blockNumber() + 1, 2)
        self.assertEqual(cursor.positionInBlock() + 1, 9)
        self.assertEqual(len(self.screen.editor._error_selections), 1)

    def test_status_bar_tracks_cursor_line_and_column(self):
        cursor = self.screen.editor.textCursor()
        # "class Main {\n" is 13 characters; position 16 is line 2, column 4.
        cursor.setPosition(16)
        self.screen.editor.setTextCursor(cursor)
        self.screen.update_editor_status()

        self.assertEqual(self.screen.lbl_cursor_status.text(), "Ln 2, Col 4")

    def test_status_bar_shows_total_error_count(self):
        self.screen.show_diagnostics([
            self.diagnostic(gui.CATEGORY_SYNTAX, 1),
            self.diagnostic(gui.CATEGORY_LEXICAL, 2),
            self.diagnostic(gui.CATEGORY_SEMANTIC, 3),
        ])
        self.assertIn("Errors: 3", self.screen.lbl_error_status.text())

    def test_lexical_error_row_shows_details_and_jumps_to_span(self):
        lexical_screen = gui.LexicalScreen(lambda: None)
        try:
            lexical_screen.editor.setPlainText("class Main {\n    @\n}\n")
            lexical_screen._token_errors[0] = gui.Diagnostic(
                category=gui.CATEGORY_LEXICAL,
                code="LEX-TEST",
                message="Invalid character.",
                suggestion="Remove the unsupported character.",
                line=2,
                column=5,
                length=1,
            )
            lexical_screen.on_token_clicked(0, 0)

            self.assertIn("LEX-TEST", lexical_screen.lbl_error_title.text())
            self.assertEqual(lexical_screen.lbl_error_message.text(), "Invalid character.")
            self.assertIn("Remove the unsupported character", lexical_screen.lbl_error_suggestion.text())
            self.assertEqual(lexical_screen.editor.textCursor().blockNumber() + 1, 2)
            self.assertEqual(lexical_screen.editor.textCursor().positionInBlock() + 1, 5)
        finally:
            lexical_screen.close()
            lexical_screen.deleteLater()
            self.qt_app.processEvents()


if __name__ == "__main__":
    unittest.main()
