Kora Language Studio - Frontend Integration Update

Overview
This update integrates the frontend application with the unified C compiler
diagnostic API. The GUI now displays actual lexical, syntax, and semantic
diagnostics returned by koracore.dll.

Frontend Features
- Diagnostic navigation using F8 and Shift+F8
- Status bar showing cursor position and diagnostic count
- Diagnostic category filtering and count badges
- Click-to-jump diagnostic navigation
- Diagnostic detail display and editor highlighting
- Diagnostic display cap of 200 entries with overflow summary
- Hover tooltips for editor diagnostics
- Syntax highlighting for Kora keywords, strings, and comments

C API Integration
The Python ctypes structures are synchronized with api.h.

- ApiDiagnostic replaces the previous SyntaxDiagnostic structure.
- Diagnostic categories:
    1 = DIAGNOSTIC_LEXICAL
    2 = DIAGNOSTIC_SYNTAX
    3 = DIAGNOSTIC_SEMANTIC
- ParseResult includes semantic_error_count.
- get_diagnostics() reads actual diagnostic categories and messages
  returned by the C API.
- free_parse_result() is called after retrieving the diagnostics.
- Temporary SEM-SAMPLE diagnostics and the semantic demo checkbox
  have been removed.

Requirements
- Python 3.10+
- PySide6
- GCC supporting C11 (MSYS2 UCRT64 / MinGW-w64 recommended)

Build the Shared Library
Run from the project root:

    gcc -Wall -Wextra -std=c11 -shared -DKORA_BUILD_DLL lexer.c parser.c semantic.c api.c -o koracore.dll

Run the Application

    python app.py

Run Python GUI Tests

    python -m unittest discover -s tests -v

Run C Semantic Tests

    gcc -Wall -Wextra -std=c11 tests/semantic_tests.c semantic.c parser.c lexer.c -o tests/semantic_tests.exe

    .\tests\semantic_tests.exe

Integration Verification
The frontend integration should be checked using these cases:

- Unexpected character: lexical diagnostic
- Missing expression: syntax diagnostic
- Missing global Main: SEM001
- Duplicate global Main: SEM002
- track outside class: SEM003
- synch outside class: SEM004
- Mixed syntax and semantic errors: both categories displayed

Notes
- The Python GUI tests verify frontend diagnostic behavior and do not
  independently verify the native C API.
- The C semantic tests verify backend semantic and parser behavior.
- Manual application testing verifies that the GUI receives and displays
  diagnostics from the compiled native library.
- Keep api.h and the ctypes structures in app.py synchronized when the
  C API changes.
