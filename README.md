# Kora Lexical & Syntax Analyzer

A complete, hand-coded lexical and syntax analyzer for **Kora**, a custom domain-specific programming language designed for musicians and composers to create music through code.

The project features a high-performance C core engine (`koracore.dll`), an enhanced command-line interface (`kora.exe`), and a modern desktop application built with PySide6.

---

## Architecture Overview

- **Core Engine (C11, standard library only)**:
  - `lexer.h` / `lexer.c`: Hand-coded scanner producing token slices and reporting lexical diagnostics.
  - `parser.h` / `parser.c`: Hand-coded recursive-descent parser with Pratt precedence climbing for expressions and panic-mode error recovery.
  - `api.h` / `api.c`: Reentrant, non-global flat C API exposing `lex_source()`, `parse_source()`, `free_token_list()`, and `free_parse_result()`.
- **Desktop Application (PySide6 + ctypes)**:
  - `app.py`: Minimalist light-theme desktop UI with a Homepage, Lexical Analyzer screen (code editor + line numbers + token table), and Syntax Analyzer screen (code editor + line numbers + interactive diagnostics panel with jump-to-line and exact span highlighting).
- **CLI**:
  - `kora.exe`: Supports both lexical analysis (default) and syntax analysis (`--parse` / `-p`).

---

## Requirements

- **C Compiler**: GCC supporting C11 (e.g. MSYS2 UCRT64 / MinGW-w64)
- **Python**: Python 3.10+ with `PySide6` installed (`pip install PySide6`)

---

## Compilation

### 1. Build the Shared Library (`koracore.dll`)

```powershell
gcc -Wall -Wextra -std=c11 -shared -DKORA_BUILD_DLL lexer.c parser.c semantic.c api.c -o koracore.dll
```

### 2. Build the CLI Executable (`kora.exe`)

```powershell
gcc -Wall -Wextra -std=c11 main.c lexer.c parser.c semantic.c -o kora.exe
```

---

## Running the CLI (`kora.exe`)

### Lexical Analysis (Default)

```powershell
.\kora.exe examples\01_keywords_types.kora
```

Displays the token stream table with columns `LEXEME` and `TOKEN TYPE`, followed by the lexical analysis summary.

### Syntax Analysis (`--parse` or `-p`)

```powershell
.\kora.exe --parse examples\blueprint.kora
```

Parses the file, validates syntax, displays AST node counts, and reports detailed diagnostics with line number, column, span, description, and concrete suggestions:

```text
============================================================
                   KORA SYNTAX ANALYZER                     
============================================================
Processing File: examples/syntax_invalid_missing_semicolon.kora

Syntax analysis encountered 1 error(s):

  SYNTAX ERROR [SYN001]
  Description : Expected ';' after statement, found 'let'.
  Location    : Line 4, Column 15 (span 3)
  Expected    : ';'
  Found       : let
  Suggestion  : Add ';' at the end of line 4.

------------------------------------------------------------

SYNTAX ANALYSIS SUMMARY
Total AST nodes : 12
Total errors    : 1
Syntax analysis completed with errors.
============================================================
```

---

## Running the Desktop Application (PySide6)

Start the desktop UI:

```powershell
python app.py
```

### Features:
1. **Homepage**: Clean entry screen with large buttons for **Lexical Analyzer** and **Syntax Analyzer**.
2. **Lexical Screen**:
   - Code editor with line numbers.
   - Live token table with columns: `Line | Column | Lexeme | Token Type`.
   - Error rows highlighted in red.
   - Summary bar reporting total tokens and lexical errors.
   - Buttons: **Back**, **Open File (.kora)**, **Examples Dropdown**, **Analyze (F5)**, and **Clear**.
3. **Syntax Screen**:
   - Code editor with line numbers.
   - Status banner: Green (`No syntax errors found. Syntax OK.`) or Red (`N errors found`).
   - Results panel listing all diagnostics (`Line X, Col Y - [Code] message\n  Fix: suggestion`).
   - **Click-to-jump**: Clicking any error instantly jumps the editor cursor to that line and highlights the exact offending code span in soft red.
   - Buttons: **Back**, **Open File (.kora)**, **Examples Dropdown**, **Analyze (F5)**, and **Clear**.

---

## Automated Test Suites

### 1. Parser Automated Tests (`tests/parser_tests.c`)

Covers 15 valid example programs (including the full language blueprint), 14 invalid programs covering all error categories, Pratt precedence rules, multiple-error panic-mode recovery, and the flat C API:

```powershell
gcc -Wall -Wextra -std=c11 tests/parser_tests.c lexer.c parser.c semantic.c api.c -o tests/parser_tests.exe
.\tests\parser_tests.exe
```

Expected output:
```text
============================================================
TEST SUMMARY
Checks run    : 79
Checks passed : 79
Checks failed : 0
All parser tests completed successfully!
============================================================
```

### 2. Semantic Analyzer Tests (`tests/semantic_tests.c`)

```powershell
gcc -Wall -Wextra -std=c11 tests/semantic_tests.c semantic.c parser.c lexer.c -o tests/semantic_tests.exe
.\tests\semantic_tests.exe
```

### 3. Lexer Automated Tests (`tests/lexer_tests.c`)

Existing lexer regression suite containing 26 test groups and 584 checks:

```powershell
gcc -Wall -Wextra -std=c11 tests/lexer_tests.c lexer.c -o tests/lexer_tests.exe
.\tests\lexer_tests.exe
```

Expected output:
```text
========================================
TEST SUMMARY
Checks run: 584
Checks failed: 0
Checks passed: 584
========================================
```

---

## Documentation

- [docs/Kora-Syntax-Spec-v1.0.md](docs/Kora-Syntax-Spec-v1.0.md): Complete EBNF grammar, Pratt precedence table, string interpolation rules, 38 reserved words reference, and language assumptions.
- [docs/parser-design.md](docs/parser-design.md): Parser architecture, Pratt expression parsing engine, panic-mode recovery strategy, and flat C API reference.
- [docs/Kora-Lexical-Spec-v1.0.md](docs/Kora-Lexical-Spec-v1.0.md): Lexical specification.
- [docs/lexer-design.md](docs/lexer-design.md): Lexer architecture and design.
- [docs/Kora-Lexical-Audit.md](docs/Kora-Lexical-Audit.md): Lexer compliance audit.
