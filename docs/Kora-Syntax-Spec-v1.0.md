# Kora Syntax Specification v1.0

**Status:** Formal working specification for the Kora hand-coded syntax analyzer (parser).  
**Source Authority:** Derived directly from `docs/Kora-Lexical-Spec-v1.0.md`, `lexer.h`, `lexer.c`, the Kora Code Blueprint, and the `examples/*.kora` test suite.

---

## 1. Overview and Parser Architecture

The Kora syntax analyzer is a hand-coded recursive-descent parser (with Pratt precedence climbing for expressions) implemented strictly in ISO C11 without external libraries or parser generators.

The parser operates directly on the token stream emitted by `lexer.c`:
1. Tokens are consumed sequentially via `get_next_token()`.
2. `TOKEN_NEWLINE` tokens act as statement terminators outside unclosed `(` `)` and `[` `]` delimiters. Inside `{` `}` blocks, newlines still separate statements. A trailing binary operator does not continue onto the next line.
3. Semicolons (`;`) are NOT statement terminators in Kora; they are valid ONLY as the two clause separators inside `for (init; cond; update)` headers.
4. Any lexical `TOKEN_ERROR` encountered in the stream is converted into a diagnostic result tagged `"Lexical"`; the parser resets any `(` or `[` depth opened on that line, skips to the next line while preserving outer `{ }` block depth, and resumes parsing.
5. Panic-mode error recovery resynchronizes at the next `NEWLINE` or closing `}` (or statement-initiating keyword).

---

## 2. Full EBNF Grammar

### 2.1 Notation Conventions
- `[ ... ]` denotes an optional element (0 or 1).
- `{ ... }` denotes repetition (0 or more times).
- `( ... | ... )` denotes alternatives.
- `"..."` denotes terminal tokens matching exact lexemes or token types.
- Terminal tokens correspond to `TokenType` in `lexer.h`.

---

### 2.2 Program and Top-Level Structure

A Kora program consists of optional global declarations (constants, variables, structs, functions, verses, music classes) and **must declare exactly one `class Main`** entry point.

```ebnf
Program ::= { TopLevelItem } EOF ;
(* Semantic constraint: Program must contain exactly one ClassDecl with IDENTIFIER == "Main" *)

TopLevelItem ::= VarDecl
               | StructDecl
               | FunctionDecl
               | VerseDecl
               | ClassDecl ;
```

---

### 2.3 Declarations

```ebnf
(* Variable Declarations *)
VarDecl ::= [ "auto" ] "let" LetDeclarator { "," LetDeclarator }
          | "const" ConstDeclarator { "," ConstDeclarator }
          | Type TypeDeclarator { "," TypeDeclarator } ;

LetDeclarator ::= IDENTIFIER [ ":" Type ] [ "=" Expression ] ;

ConstDeclarator ::= IDENTIFIER [ ":" Type ] "=" Expression ;

TypeDeclarator ::= IDENTIFIER [ "=" Expression ] ;

(* Struct Declarations *)
StructDecl ::= "struct" IDENTIFIER "{" [ StructFieldList ] "}" ;

StructFieldList ::= StructField { "," StructField } [ "," ] ;

StructField ::= IDENTIFIER ":" Type ;

(* Function Declarations *)
FunctionDecl ::= [ "pure" ] ( "function" | "fn" ) IDENTIFIER "(" [ ParamList ] ")" [ "->" Type ] Block ;

ParamList ::= Param { "," Param } ;

Param ::= IDENTIFIER [ ":" Type ] ;

(* Music Phrase Declarations: verse *)
VerseDecl ::= "verse" IDENTIFIER "(" [ ParamList ] ")" "{" { VerseStatement } "}" ;

VerseStatement ::= MusicStatement
                 | Statement ;

(* Class Declarations *)
ClassDecl ::= "class" IDENTIFIER [ "(" [ ParamList ] ")" ] "{" { ClassMember } "}" ;

ClassMember ::= MusicSetting
              | TrackDecl
              | SynchStatement
              | FunctionDecl
              | VarDecl
              | Statement ;

(* Music Tracks inside Class *)
TrackDecl ::= "track" IDENTIFIER "{" { TrackStatement } "}" ;

TrackStatement ::= MusicSetting
                 | MusicStatement
                 | Statement ;
```

---

### 2.4 Statements

```ebnf
Statement ::= VarDeclStatement
            | AssignmentStatement
            | IncDecStatement
            | MusicSetting
            | MusicStatement
            | SynchStatement
            | IfStatement
            | ForStatement
            | WhileStatement
            | BreakStatement
            | ReturnStatement
            | TryCatchStatement
            | ThrowStatement
            | Block
            | ExpressionStatement ;

VarDeclStatement ::= VarDecl ;

AssignmentStatement ::= Target AssignOp Expression ;

AssignOp ::= "=" | "+=" | "-=" | "*=" | "/=" | "%=" ;

IncDecStatement ::= Target ( "++" | "--" ) ;

Target ::= IDENTIFIER { TargetSuffix } ;

TargetSuffix ::= "." IDENTIFIER
               | "[" Expression "]" ;

(* Music Setting Statements *)
MusicSetting ::= ( "tempo" | "volume" | "beat" ) Expression ;

(* Music Action Statements *)
MusicStatement ::= "add" Expression ;

SynchStatement ::= "synch" IDENTIFIER { "," IDENTIFIER } ;

(* Control Flow Statements *)
IfStatement ::= "if" "(" Expression ")" Block { "else" "if" "(" Expression ")" Block } [ "else" Block ] ;

ForStatement ::= "for" "(" [ ForInit ] ";" [ Expression ] ";" [ ForUpdate ] ")" Block ;

ForInit ::= VarDecl
          | Target AssignOp Expression
          | Expression ;

ForUpdate ::= Target ( "++" | "--" )
            | Target AssignOp Expression
            | Expression ;

WhileStatement ::= "while" "(" Expression ")" Block ;

BreakStatement ::= "break" ;

ReturnStatement ::= "return" [ Expression ] ;

TryCatchStatement ::= "try" Block "catch" "(" IDENTIFIER ")" Block ;

ThrowStatement ::= "throw" Expression ;

Block ::= "{" { Statement } "}" ;

ExpressionStatement ::= Expression ;
```

---

### 2.5 Types

```ebnf
Type ::= BasicType
       | ArrayType
       | FunctionType
       | CustomType ;

BasicType ::= "int"
            | "float"
            | "boolean"
            | "String"
            | "pitch"
            | "interval"
            | "char"
            | "event"
            | "pattern" ;

ArrayType ::= "[" Type "]" ;

FunctionType ::= ( "function" | "fn" ) "(" [ TypeList ] ")" [ "->" Type ] ;

TypeList ::= Type { "," Type } ;

CustomType ::= IDENTIFIER ;
```

---

### 2.6 Expressions

Expressions are parsed with precedence climbing / Pratt parsing according to the operator precedence table (Section 4).

```ebnf
Expression ::= PipelineExpr ;

PipelineExpr ::= LogicalOrExpr { "|>" ( LogicalOrExpr | IfExpr ) } ;

IfExpr ::= "if" "(" Expression ")" Expression "else" Expression ;

LogicalOrExpr ::= LogicalAndExpr { "||" LogicalAndExpr } ;

LogicalAndExpr ::= EqualityExpr { "&&" EqualityExpr } ;

EqualityExpr ::= RelationalExpr { ( "==" | "!=" ) RelationalExpr } ;

RelationalExpr ::= AdditiveExpr { ( "<" | "<=" | ">" | ">=" ) AdditiveExpr } ;

AdditiveExpr ::= MultiplicativeExpr { ( "+" | "-" ) MultiplicativeExpr } ;

MultiplicativeExpr ::= PowerExpr { ( "*" | "/" | "%" ) PowerExpr } ;

PowerExpr ::= UnaryExpr [ "**" PowerExpr ] ;  (* Right-associative *)

UnaryExpr ::= ( "+" | "-" | "!" ) UnaryExpr
            | PostfixExpr ;

PostfixExpr ::= PrimaryExpr { PostfixOp } ;

PostfixOp ::= "[" Expression "]"                        (* Indexing *)
            | "." IDENTIFIER                            (* Member Access *)
            | "(" [ ArgumentList ] ")"                  (* Function/Method Call *)
            | IntervalUnit ;                            (* Interval Suffix, e.g. 2 st, 1.5 oct *)

IntervalUnit ::= "st" | "oct" ;

PrimaryExpr ::= INT_LIT
              | FLOAT_LIT
              | BOOL_LIT
              | CHAR_LIT
              | PITCH_RW
              | StringLiteral
              | ArrayLiteral
              | StructLiteral
              | ObjectCreation
              | LambdaExpr
              | "current"
              | IDENTIFIER
              | "(" Expression ")" ;

(* String & Interpolation *)
StringLiteral ::= STRING_START { STRING_TEXT | Interpolation } STRING_END ;

Interpolation ::= INTERPOLATION_START Expression INTERPOLATION_END ;

(* Array Literal *)
ArrayLiteral ::= "[" [ ExpressionList ] "]" ;

ExpressionList ::= Expression { "," Expression } [ "," ] ;

(* Struct Instantiation Literal *)
StructLiteral ::= IDENTIFIER "{" [ FieldInitList ] "}" ;

FieldInitList ::= FieldInit { "," FieldInit } [ "," ] ;

FieldInit ::= IDENTIFIER ":" Expression ;

(* Object Construction *)
ObjectCreation ::= "new" IDENTIFIER "(" [ ArgumentList ] ")" ;

(* Lambda / Anonymous Function *)
LambdaExpr ::= ( "function" | "fn" ) "(" [ ParamList ] ")" [ "->" Type ] ( "=>" Expression | Block ) ;

(* Function Call Arguments *)
ArgumentList ::= Argument { "," Argument } [ "," ] ;

Argument ::= [ IDENTIFIER "=" ] ( Expression | Type ) ;
```

---

## 3. Operator Precedence and Associativity Table

The table below lists all operators in Kora, ordered from highest precedence (binds tightest, top) to lowest precedence (binds loosest, bottom).

| Level | Operator(s) | Description | Associativity | Grammar / Usage Context |
|:---:|:---:|:---|:---:|:---|
| **1 (Highest)** | `.` | Member access | Left-to-right | `band.lead.volume` |
| | `[ ... ]` | Array indexing / slice | Left-to-right | `nums[1]`, `ops[0]` |
| | `( ... )` | Function / method call | Left-to-right | `demo(100)`, `print("hi")` |
| | `++`, `--` | Postfix increment / decrement | Left-to-right | `total++`, `total--` |
| | `st`, `oct` | Interval unit suffix | Left-to-right | `2 st`, `1.5 oct` |
| **2** | `**` | Exponentiation (power) | **Right-to-left** | `2 ** 3 ** 2` = $2^{(3^2)}$ |
| **3** | `+`, `-` | Unary plus, negation | Right-to-left | `-e1`, `+5` |
| | `!` | Logical NOT | Right-to-left | `!(e1 < 5)` |
| **4** | `*`, `/`, `%` | Multiplication, division, modulo | Left-to-right | `10 % 4 / 2` |
| **5** | `+`, `-` | Addition, subtraction | Left-to-right | `C4 + 2 st`, `G4 - C4` |
| **6** | `<`, `<=`, `>`, `>=` | Relational comparisons | Left-to-right | `e1 >= 3`, `e1 < 5` |
| **7** | `==`, `!=` | Equality and inequality | Left-to-right | `e1 == e1`, `-e1 != 0` |
| **8** | `&&` | Logical AND | Left-to-right | `a && b && c` |
| **9** | `\|\|` | Logical OR | Left-to-right | `a \|\| b \|\| false` |
| **10** | `\|>` | Pipeline operator | Left-to-right | `0 \|> 1 \|> 0` |
| **11** | `->` | Function return type arrow | Right-to-left | `function(int) -> int` |
| | `=>` | Lambda expression arrow | Right-to-left | `function(x) => x + 1` |
| **12** | `if ... else` | Inline conditional expression | Right-to-left | `if (current > 50) 1 else 2` |
| **13 (Lowest)** | `=`, `+=`, `-=`, `*=`, `/=`, `%=` | Assignment & compound assignments | **Right-to-left** | `total += 2` |

---

## 4. String Interpolation Parsing Mechanism

Kora supports interpolated string literals with nested expressions and arbitrary nesting depth. The lexer produces five distinct token types to delimit strings and interpolations:

1. `TOKEN_STRING_START`: The opening `"` character.
2. `TOKEN_STRING_TEXT`: Literal characters between quotes and/or interpolation boundaries.
3. `TOKEN_INTERPOLATION_START`: The `{` boundary inside an active string.
4. `TOKEN_INTERPOLATION_END`: The `}` boundary terminating an interpolation expression.
5. `TOKEN_STRING_END`: The closing `"` character.

### 4.1 Parser Invariant and Algorithm

When the parser encounters `TOKEN_STRING_START`:
1. **Consume `TOKEN_STRING_START`**.
2. Initialize an AST string literal node or interpolation aggregate node.
3. **Loop until `TOKEN_STRING_END` or `TOKEN_EOF`**:
   - If current token is `TOKEN_STRING_TEXT`:
     - Record text segment; consume token.
   - Else if current token is `TOKEN_INTERPOLATION_START`:
     - Consume `TOKEN_INTERPOLATION_START`.
     - Parse an embedded `Expression` (invoking the standard expression parser).
     - Expect `TOKEN_INTERPOLATION_END`. If present, consume it; if missing, emit `ERR_UNTERMINATED_INTERPOLATION` with suggestion `"Add '}' to close the string interpolation"`.
   - Else if current token is `TOKEN_ERROR`:
     - Record the lexical error diagnostic; consume token and attempt to synchronize to `TOKEN_STRING_END`.
   - Else:
     - Unexpected token inside string construct. Report syntax error and synchronize to `TOKEN_STRING_END`.
4. **Consume `TOKEN_STRING_END`**. If EOF is reached before `TOKEN_STRING_END`, report `ERR_UNTERMINATED_STRING` with suggestion `"Add '\"' to close the string literal"`.

Because the lexer maintains a context stack (`context_stack`), expressions inside `{ ... }` may themselves contain nested string literals (e.g. `"Outer: {\"Inner: {name}\"}"`). The parser's recursive descent mirrors this naturally without special cases.

---

## 5. Reserved Words and Keywords Reference

Kora defines 38 reserved words/keywords categorized below:

### 5.1 Program Structure & Object Model
- **`class`**: Defines an object or musical arrangement class. Can accept constructor parameters (e.g., `class Anthem(key: pitch)`). The body contains settings, tracks, functions, and statements. `class Main` serves as the executable entry point.
- **`struct`**: Declares a composite data type with named, typed fields: `struct Player { name: String, volume: int }`.
- **`track`**: Defines a concurrent musical voice within a class: `track melody { add repeat(Riff(key), 2) }`.
- **`verse`**: Defines a reusable parametric musical sequence: `verse Riff(root: pitch) { ... }`.
- **`new`**: Instantiates a class instance: `let song1 = new Anthem(C4)`.

### 5.2 Declarations & Functions
- **`const`**: Declares an immutable constant. Requires an explicit initializer: `const MAX = 127`, `const LIMIT: int = 10`.
- **`let`**: Declares a mutable variable: `let a = 42`, `let ratio: float = 0.75`.
- **`auto`**: Modifier prefixed to `let` indicating compiler-inferred automatic storage / typing: `auto let tag = "auto"`, `auto let lead: pitch = Bb-1`.
- **`function`**: Declares a named function or anonymous function: `function addTen(x: int) -> int { return x + 10 }`.
- **`fn`**: Exact synonym for `function`: `fn main() { ... }`.
- **`pure`**: Modifier for side-effect-free functions: `pure function twice(x: int) -> int { return x * 2 }`.
- **`return`**: Exits a function, optionally yielding a return value: `return`, `return total + r1 + r2`.

### 5.3 Musical Composition & Real-Time Directives
- **`tempo`**: Sets or modifies playback tempo in beats per minute: `tempo 100` (statement) or `song.tempo(90)` (method).
- **`volume`**: Sets or modifies playback volume level (0–127): `volume 80` (statement) or `song.volume(100)` (method).
- **`beat`**: Sets time-signature measure/beat subdivision: `beat 4`.
- **`add`**: Musical sequence append statement: `add note(root, quarter)`, `add silence(quarter)`.
- **`synch`**: Barrier synchronization directive aligning tracks for concurrent playback: `synch melody, bass`.

### 5.4 Control Flow & Exception Handling
- **`if`**: Conditional statement (`if (n < 60) { ... }`) and inline ternary expression (`if (current > 50) 1 else 2`).
- **`else`**: Alternative branch for `if` statement or inline `if` expression.
- **`for`**: Three-clause iteration loop: `for (let i = 0; i < 3; i++) { ... }`.
- **`while`**: Condition-controlled loop: `while (true) { ... }`.
- **`break`**: Exits the innermost `for` or `while` loop.
- **`try`**: Begins an exception-handling block: `try { ... } catch (err) { ... }`.
- **`catch`**: Catches errors thrown by `try`, binding the error identifier: `catch (err) { print(err.kind) }`.
- **`throw`**: Signals an error with an expression payload: `throw "negative"`.

### 5.5 Pipeline Special Context
- **`current`**: Contextual expression identifier representing the inbound pipe value in a pipeline step: `ops[0 |> if (current > 50) 1 else 2 |> 0](5)`.

### 5.6 Literal Keywords
- **`true`**, **`false`**: Boolean literals (classified under `TOKEN_BOOLEAN`).

### 5.7 Built-in Types
- **`int`**: Signed integer numeric type.
- **`float`**: Floating-point numeric type.
- **`boolean`**: Boolean truth value type (`true` or `false`).
- **`String`**: Text string type.
- **`pitch`**: Musical pitch literal type (note, accidental, octave, e.g. `C4`, `F#3`).
- **`interval`**: Musical interval distance type with unit suffix (`st`, `oct`).
- **`char`**: Single character type (`'a'`).
- **`event`**: Music event trigger / cue type.
- **`pattern`**: Rhythm / phrase sequence pattern type.

---

## 6. Semicolons and Newline Significance

1. **Newlines (`TOKEN_NEWLINE`)**:
   - **Statements are terminated by NEWLINE.** Only one statement is permitted per line.
   - Newlines are ignored **only** inside unclosed `(` `)` or `[` `]` pairs (allowing multi-line calls, conditions, and arrays), inside multi-line struct instantiation literals `Struct { ... }`, and inside multi-line block comments `~* ... *~`.
   - Braces `{ }` contain statement blocks; therefore, newlines inside `{ }` still separate statements.
   - A trailing binary, logical, comparison, or assignment operator does **not** continue a statement onto the next line.
2. **Semicolons (`;`)**:
   - **There are NO statement-terminating semicolons in Kora.**
   - Semicolons are **only** permitted as the two mandatory separators inside `for (init; cond; update)` headers. Using `;` anywhere else is a syntax error.

---

## 7. Assumptions and Design Decisions List

Every syntax ambiguity resolved in this specification is recorded below:

1. **[ASSUMPTION 1: C-Style Typed Variable Declarations]**  
   The examples in `01_keywords_types.kora` and `temp.kora` contain declarations like `int whole = 10`, `pitch note = C4`, `char c = 'a'`, whereas the blueprint uses `let a = 42`, `const MAX = 127`, `auto let tag = "auto"`.  
   *Specification decision:* The grammar supports **both** forms: `let`/`const`/`auto let` (with multi-declaration support), AND C-style `Type varname [= expr]`.

2. **[ASSUMPTION 2: Multi-Declaration Rules]**  
   `let` (and `auto let`) supports comma-separated declarators where each name may optionally specify `: Type` and `= Expression` (e.g., `let a, b = 10`, `let a, b`, `let a = 10, b = 20`). `const` supports comma-separated declarators, and every declarator in a `const` list requires its own `= Expression`.

3. **[ASSUMPTION 3: Anonymous Lambda vs Named Function Syntax]**  
   In the blueprint: `let inc = function(x) => x + 1` and `let sq = function(x: int) -> int { return x * x }`.  
   *Specification decision:* `function` and `fn` can introduce either:
   - A named function declaration at statement/member level: `function name(params) [-> type] block`
   - An anonymous function / lambda in expression position: `function(params) [-> type] ( => expr | block )`.

4. **[ASSUMPTION 4: Inline If-Else Expression]**  
   In the blueprint: `ops[0 |> if (current > 50) 1 else 2 |> 0](5)`.  
   *Specification decision:* `if (cond) expr else expr` is valid as a first-class expression when both branches are present (`else` is mandatory).

5. **[ASSUMPTION 5: Function Call Arguments: Named and Type Arguments]**  
   In the blueprint: `let f = convert(value=3.5, int)`.  
   *Specification decision:* Function arguments may be standard expressions, named arguments (`name = expr`), bare types (`int`, `[int]`, `function(...) -> int`), or named types (`name = int`).

6. **[ASSUMPTION 6: Class Constructor and Mandatory `class Main`]**  
   A Kora program must declare **exactly one `class Main`** at global scope (`SEM001` if missing, `SEM002` if duplicated). Other global declarations (`const`, `let`, `struct`, `function`, `verse`, `class`) are allowed before or after `class Main`. A class may declare optional constructor parameters `class Name(params)` and contain statements, music settings (`tempo`, `volume`, `beat`), tracks (`track`), `synch` statements, and functions. Tracks cannot be nested, and `synch` is only valid in class bodies (not inside a `track`).

7. **[ASSUMPTION 7: Music Directives in Verses and Tracks]**  
   `tempo`, `volume`, `beat` are statements taking an expression (`<directive> <expr>`, without `=` or `:`). `add` is a statement taking an expression (`add <expr>`). `synch` takes a comma-separated list of track identifiers (`synch id1, id2`).

8. **[ASSUMPTION 8: Interval Expressions with Unit Suffixes]**  
   `st` and `oct` are interval units acting as postfix operators on numeric expressions (`2 st`, `1.5 oct`). Duplicate units (`2 st oct`) or standalone units (`st`) are errors.

9. **[ASSUMPTION 9: Statement-Only Assignment and Increment/Decrement]**  
   Assignment (`=`, `+=`, `-=`, `*=`, `/=`, `%=`) and `++`/`--` are statements (and `for` init/update clauses), not general expressions. Target LHS is restricted to identifiers, member chains (`a.b.c`), and indexed elements (`a[i]`).
