# Kora Parser Design & Architecture

## 1. Overview

The Kora Syntax Analyzer is a hand-coded recursive-descent parser with Pratt precedence climbing for expressions. It is written strictly in ISO C11 using only the C standard library (`stdio.h`, `stdlib.h`, `string.h`, `ctype.h`, `stddef.h`).

The parser translates Kora source tokens into an Abstract Syntax Tree (AST), performs multi-error syntax validation with panic-mode recovery, and produces diagnostic records with exact source locations (`line`, `column`, `length`), clear explanations, and concrete suggestions for fixing errors.

---

## 2. Architecture & Components

```
┌────────────────────────────────────────────────────────┐
│                   Kora Source Code                     │
└──────────────────────────┬─────────────────────────────┘
                           │
                           ▼
┌────────────────────────────────────────────────────────┐
│               Lexical Analyzer (lexer.c)               │
│   Converts characters to source-slice tokens          │
└──────────────────────────┬─────────────────────────────┘
                           │ Token Stream
                           │ (Skips TOKEN_NEWLINE, forwards TOKEN_ERROR)
                           ▼
┌────────────────────────────────────────────────────────┐
│               Syntax Analyzer (parser.c)               │
│   • Recursive-Descent Program & Statement Parser       │
│   • Pratt Precedence Climbing Expression Parser        │
│   • Panic-Mode Error Recovery Engine                   │
│   • AST Construction & Node Allocation Pool            │
└──────────────────────────┬─────────────────────────────┘
                           │
            ┌──────────────┴──────────────┐
            ▼                             ▼
┌───────────────────────┐   ┌────────────────────────────┐
│      koracore.dll     │   │          kora.exe          │
│   Flat C API (api.c)  │   │  CLI (Lexical & Syntax)    │
└───────────┬───────────┘   └────────────────────────────┘
            │ ctypes
            ▼
┌───────────────────────┐
│     PySide6 Desktop   │
│       Application     │
│        (app.py)       │
└───────────────────────┘
```

### 2.1 File Organization

| File | Role |
|---|---|
| `lexer.h` / `lexer.c` | Source-of-truth lexical analyzer emitting token slices and detecting lexical errors. |
| `parser.h` / `parser.c` | Hand-coded recursive-descent & Pratt parser, AST construction, and error diagnostics. |
| `api.h` / `api.c` | Flat C API exposing reentrant, non-global functions for tokenization and parsing. |
| `main.c` | Command-line interface (`kora.exe`) supporting both lexical and syntax analysis. |
| `app.py` | PySide6 desktop GUI with Homepage, Lexical Analyzer screen, and Syntax Analyzer screen. |
| `tests/parser_tests.c` | Automated regression test suite for parser validity, error detection, and Pratt precedence. |
| `docs/Kora-Syntax-Spec-v1.0.md` | Formal EBNF grammar, Pratt precedence table, and syntax specification. |

---

## 3. Pratt Precedence Climbing Parser

Expression parsing uses Pratt parsing (precedence climbing) to handle prefix, postfix, binary, and ternary constructs across 13 precedence levels without recursion overflow or grammar ambiguity:

1. **Null Denotation (`parse_prefix`)**:
   - Numeric, boolean, character, pitch, and string literals.
   - Identifier expressions and struct instantiation literals (`Struct { field: val }`).
   - Grouped expressions `( expr )`.
   - Prefix unary operators (`+`, `-`, `!`).
   - Keyword expressions (`current`).
   - Object creation (`new Class(args)`).
   - Lambdas and anonymous functions (`function(x) => x + 1` or `fn(x) { ... }`).
   - Array literals (`[ ... ]`).
   - Inline conditional expressions (`if (cond) expr else expr`).

2. **Left Denotation (`parse_infix`)**:
   - Postfix member access (`.`), indexing (`[...]`), function calls (`(...)`), increment/decrement (`++`, `--`), and interval unit suffixes (`st`, `oct`).
   - Right-associative exponentiation (`**`).
   - Multiplicative (`*`, `/`, `%`), additive (`+`, `-`), relational (`<`, `<=`, `>`, `>=`), and equality (`==`, `!=`).
   - Logical operators (`&&`, `||`).
   - Pipeline operator (`|>`).
   - Arrow operators (`->`, `=>`).
   - Assignment operators (`=`, `+=`, `-=`, `*=`, `/=`, `%=`).

---

## 4. Panic-Mode Error Recovery Strategy

To identify multiple syntax errors in a single compilation run without infinite loops or duplicate cascading errors:

1. **Synchronization Points**:
   When an error occurs, the parser enters panic mode and invokes `synchronize(parser)`. It skips tokens until it encounters:
   - A statement terminator semicolon (`;`).
   - A block terminator brace (`}`).
   - A statement-initiating keyword (`let`, `const`, `auto`, `class`, `struct`, `track`, `verse`, `function`, `fn`, `pure`, `return`, `tempo`, `volume`, `beat`, `add`, `synch`, `if`, `for`, `while`, `break`, `try`, `throw`) or type name (`int`, `float`, etc.).

2. **Loop Progress Invariant**:
   All loops in `parse_block()` and `parser_parse_program()` track the token index before parsing each item. If an error or empty production prevents index advancement, the parser forces a token advance to mathematically preclude infinite loops.

3. **Error De-duplication**:
   If an error is triggered at the exact token position as the immediately preceding error, duplicate reporting is suppressed.

---

## 5. Diagnostic Reporting and Central Table

Diagnostics are recorded with structured information:
- `error_code`: Short code identifier (`SYN001` through `SYN014`, or `LEX001`).
- `line` & `column`: 1-based exact location.
- `length`: Offending token span length.
- `message`: Explanatory description.
- `suggestion`: Concrete suggested fix.
- `expected`: What token or construct was expected.
- `found`: What was actually encountered.
- `is_lexical`: Flag indicating whether the error was forwarded from the lexical stage.

### Error Code Inventory

| Code | Category | Message Template | Suggested Fix |
|:---:|:---|:---|:---|
| `SYN001` | Missing Semicolon | `Expected ';' after statement, found '%s'.` | `Add ';' at the end of line %d.` |
| `SYN002` | Missing `)` | `Expected ')' after %s, found '%s'.` | `Add ')' to close the opening '(' on line %d.` |
| `SYN003` | Missing `]` | `Expected ']' after %s, found '%s'.` | `Add ']' to close the opening '[' on line %d.` |
| `SYN004` | Missing `}` | `Expected '}' to close %s, found '%s'.` | `Add '}' at line %d to close the open block.` |
| `SYN005` | Unexpected Token | `Unexpected token '%s'.` | `Remove this token or replace it with a valid token.` |
| `SYN006` | Expected Expression | `Expected expression, found '%s'.` | `Provide a valid expression value or identifier.` |
| `SYN007` | Expected Identifier | `Expected identifier after '%s', found '%s'.` | `Provide a valid identifier name.` |
| `SYN008` | Invalid Declaration | `Invalid variable or type declaration near '%s'.` | `Check declaration format (e.g. 'let name: Type = val').` |
| `SYN009` | Invalid Assignment Target | `Invalid assignment target '%s'.` | `Target must be a variable, field access, or indexed element.` |
| `SYN010` | Malformed Function | `Malformed function declaration or lambda near '%s'.` | `Ensure signature has '(params)' followed by block or '=>'.` |
| `SYN011` | Else Without If | `'else' without matching 'if' statement.` | `Ensure 'else' immediately follows an 'if' block closing brace.` |
| `SYN012` | Missing Block Braces | `Expected '{' to start block, found '%s'.` | `Enclose the body in curly braces '{ ... }'.` |
| `SYN013` | Malformed Interpolation | `Malformed string interpolation; expected '}', found '%s'.` | `Close the interpolation expression with '}'.` |
| `SYN014` | Unexpected EOF in Block | `Unexpected end of file inside unclosed block opened on line %d.` | `Add '}' before end of file to close the open block.` |
| `LEX001` | Lexical Error | `%s` (from lexer) | `%s` (from lexer) |

---

## 6. Flat C API Specification

The core engine exports a reentrant, non-global flat C API in `api.h` and compiles to `koracore.dll`:

```c
// Tokenize source into an allocated token array
void lex_source(const char *source, TokenList *out);
void free_token_list(TokenList *out);

// Parse source into syntax diagnostics and AST node summary
void parse_source(const char *source, ParseResult *out);
void free_parse_result(ParseResult *out);
```

Both functions allocate heap memory for strings and dynamic arrays, which are completely cleaned up when `free_token_list()` and `free_parse_result()` are invoked.
