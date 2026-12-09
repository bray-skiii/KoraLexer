#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../api.h"
#include "../parser.h"

// Terminal Colors
#define RESET   "\x1b[0m"
#define RED     "\x1b[31m"
#define GREEN   "\x1b[92m"
#define PURPLE  "\x1b[35m"
#define GRAY    "\x1b[90m"
#define WHITE   "\x1b[37m"

static int checks_run = 0;
static int checks_passed = 0;
static int checks_failed = 0;

static void assert_true(int condition, const char *test_name, const char *detail) {
    checks_run++;
    if (condition) {
        checks_passed++;
        printf(GREEN "  [PASS] " WHITE "%s" GRAY " (%s)\n" RESET, test_name, detail);
    } else {
        checks_failed++;
        printf(RED "  [FAIL] %s (%s)\n" RESET, test_name, detail);
    }
}

static char *read_file_content(const char *filepath) {
    FILE *f = fopen(filepath, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t r = fread(buf, 1, (size_t)sz, f);
    buf[r] = '\0';
    fclose(f);
    return buf;
}

static void assert_single_error(const char *name, const char *src, const char *expected_code, int expected_line, int expected_col) {
    ParseResult res;
    parse_source(src, &res);

    int expected_category = DIAGNOSTIC_SYNTAX;
    if (strncmp(expected_code, "LEX", 3) == 0) {
        expected_category = DIAGNOSTIC_LEXICAL;
    } else if (strncmp(expected_code, "SEM", 3) == 0) {
        expected_category = DIAGNOSTIC_SEMANTIC;
    }

    int has_diagnostics = res.diagnostic_count == 0 || res.diagnostics != NULL;
    int ok = (has_diagnostics && res.is_valid == 0 &&
              res.diagnostic_count == 1 &&
              strcmp(res.diagnostics[0].code, expected_code) == 0 &&
              res.diagnostics[0].category == expected_category &&
              res.diagnostics[0].line == expected_line &&
              (expected_col <= 0 || res.diagnostics[0].column == expected_col));

    char detail[256];
    if (res.diagnostic_count > 0 && res.diagnostics) {
        snprintf(detail, sizeof(detail), "count=%d got L%d:C%d [%.31s] %.160s",
                 res.diagnostic_count, res.diagnostics[0].line, res.diagnostics[0].column,
                 res.diagnostics[0].code, res.diagnostics[0].message);
    } else if (res.diagnostic_count > 0) {
        snprintf(detail, sizeof(detail), "count=%d but diagnostics is NULL",
                 res.diagnostic_count);
    } else {
        snprintf(detail, sizeof(detail), "count=0 (expected %s at L%d:C%d)",
                 expected_code, expected_line, expected_col);
    }
    assert_true(ok, name, detail);
    free_parse_result(&res);
}

static void assert_valid_program(const char *name, const char *src) {
    ParseResult res;
    parse_source(src, &res);
    char detail[128];
    if (res.diagnostic_count == 0) {
        snprintf(detail, sizeof(detail), "0 errors, AST nodes: %d", res.ast_node_count);
    } else if (res.diagnostics) {
        snprintf(detail, sizeof(detail), "%d error(s): L%d:C%d [%.31s] %.48s",
                 res.diagnostic_count, res.diagnostics[0].line, res.diagnostics[0].column,
                 res.diagnostics[0].code, res.diagnostics[0].message);
    } else {
        snprintf(detail, sizeof(detail), "%d error(s), diagnostics is NULL",
                 res.diagnostic_count);
    }
    assert_true(res.is_valid == 1 && res.diagnostic_count == 0 &&
                (res.diagnostic_count == 0 || res.diagnostics != NULL), name, detail);
    free_parse_result(&res);
}

static void assert_keyword_typo_diagnostic(
    const char *name,
    const char *src,
    const char *misspelled,
    const char *suggested,
    int expected_line,
    int expected_column
) {
    ParseResult res;
    parse_source(src, &res);

    char expected_message[256];
    char expected_suggestion[256];
    snprintf(expected_message, sizeof(expected_message),
             "Possible misspelled keyword '%s'. Did you mean '%s'?",
             misspelled, suggested);
    snprintf(expected_suggestion, sizeof(expected_suggestion),
             "Replace '%s' with '%s'.", misspelled, suggested);

    int ok = res.diagnostic_count == 1 && res.diagnostics &&
        res.diagnostics[0].category == DIAGNOSTIC_SYNTAX &&
        strcmp(res.diagnostics[0].code, "SYN024") == 0 &&
        res.diagnostics[0].line == expected_line &&
        res.diagnostics[0].column == expected_column &&
        strcmp(res.diagnostics[0].message, expected_message) == 0 &&
        strcmp(res.diagnostics[0].suggestion, expected_suggestion) == 0;

    char detail[256];
    if (res.diagnostic_count > 0 && res.diagnostics) {
        snprintf(detail, sizeof(detail), "count=%d code=%.31s L%d:C%d",
                 res.diagnostic_count, res.diagnostics[0].code,
                 res.diagnostics[0].line, res.diagnostics[0].column);
    } else {
        snprintf(detail, sizeof(detail), "count=%d; expected one SYN024",
                 res.diagnostic_count);
    }
    assert_true(ok, name, detail);
    free_parse_result(&res);
}

static void test_variable_keyword_typos(void) {
    printf(WHITE "\n--- Variable Declaration Keyword Typo Tests ---\n" RESET);

    assert_keyword_typo_diagnostic(
        "typo lt suggests let",
        "class Main {\n    lt num = 5\n}\n",
        "lt", "let", 2, 5);
    assert_keyword_typo_diagnostic(
        "typo cont suggests const",
        "class Main {\n    cont MAX = 5\n}\n",
        "cont", "const", 2, 5);
    assert_keyword_typo_diagnostic(
        "typo aut suggests auto",
        "class Main {\n    aut song = value\n}\n",
        "aut", "auto", 2, 5);

    assert_valid_program(
        "declaration and assignment identifiers avoid typo warning",
        "class Main {\n"
        "    let lt = 5\n"
        "    lt = 5\n"
        "    let className = 1\n"
        "    let forEach = 2\n"
        "    let sync = 3\n"
        "    let synchronize = 4\n"
        "}\n");
}

// ---------------------------------------------------------------------------
// TEST 1: Valid Examples Verification
// ---------------------------------------------------------------------------
static void test_valid_files(void) {
    printf(WHITE "\n--- Test Group 1: Valid Examples Verification ---\n" RESET);

    const char *valid_files[] = {
        "examples/01_keywords_types.kora",
        "examples/02_literals.kora",
        "examples/03_operators.kora",
        "examples/04_delimiters.kora",
        "examples/05_comments.kora",
        "examples/06_strings.kora",
        "examples/07_interpolation.kora",
        "examples/08_combined_program.kora",
        "examples/10_newlines.kora",
        "examples/temp.kora",
        "examples/blueprint.kora",
        "examples/syntax_valid_music.kora",
        "examples/syntax_valid_functions.kora",
        "examples/syntax_valid_oop.kora",
        NULL
    };

    for (int i = 0; valid_files[i] != NULL; i++) {
        char *src = read_file_content(valid_files[i]);
        if (!src) {
            assert_true(0, valid_files[i], "Could not read file");
            continue;
        }
        assert_valid_program(valid_files[i], src);
        free(src);
    }
}

// ---------------------------------------------------------------------------
// TEST 2: Multi-Declaration, Newline Rules & Valid Versions of B Cases
// ---------------------------------------------------------------------------
static void test_valid_language_features(void) {
    printf(WHITE "\n--- Test Group 2: Multi-Decl, Newlines, & Valid Versions ---\n" RESET);

    assert_valid_program("let a, b = 10", "class Main {\n    let a, b = 10\n}\n");
    assert_valid_program("let a, b", "class Main {\n    let a, b\n}\n");
    assert_valid_program("let a = 10, b = 20", "class Main {\n    let a = 10, b = 20\n}\n");
    assert_valid_program("const A = 1, B = 2", "class Main {\n    const A = 1, B = 2\n}\n");
    assert_valid_program("multiline call", "class Main {\n    print(\n        1 +\n        2\n    )\n}\n");
    assert_valid_program("multiline list", "class Main {\n    let xs = [\n        1,\n        2\n    ]\n}\n");
    assert_valid_program("for int init", "class Main {\n    for (int i = 0; i < 3; i++) {\n        print(i)\n    }\n}\n");

    // Valid versions of every B.1 - B.8 case
    assert_valid_program("valid B1: let x = 5", "class Main {\n    let x = 5\n}\n");
    assert_valid_program("valid B2: let n: [int] = []", "class Main {\n    let n: [int] = []\n}\n");
    assert_valid_program("valid B3: struct P { name: String }", "struct P { name: String }\nclass Main {\n}\n");
    assert_valid_program("valid B4: ops[0 |> 1](5)", "class Main {\n    let r = ops[0 |> 1](5)\n}\n");
    assert_valid_program("valid B5: inline if-else", "class Main {\n    let r = ops[0 |> if (current > 50) 1 else 2](5)\n}\n");
    assert_valid_program("valid B6: convert(value=3.5, int)", "class Main {\n    let f = convert(value=3.5, int)\n}\n");
    assert_valid_program("valid B7: ~~ comment", "class Main {\n    ~~ valid comment\n}\n");
    assert_valid_program("valid B8.1-3: member/call", "class Main {\n    let s = new Anthem(C4).tempo(90)\n    song1.volume(300)\n}\n");
    assert_valid_program("valid B8.4-8: struct literal", "class Main {\n    let p = Player { name: \"x\", volume: 1 }\n}\n");
}

// ---------------------------------------------------------------------------
// TEST 3: Individual Regression Tests (Sections 2, 4, B, C)
// ---------------------------------------------------------------------------
static void test_individual_regressions(void) {
    printf(WHITE "\n--- Test Group 3: Individual Diagnostic Regression Tests ---\n" RESET);

    // Multi-declaration errors
    assert_single_error("let a,", "class Main {\nlet a,\n}\n", "SYN007", 2, 7);
    assert_single_error("let , b", "class Main {\nlet , b\n}\n", "SYN007", 2, 5);
    assert_single_error("let a b", "class Main {\nlet a b\n}\n", "SYN021", 2, 7);
    assert_single_error("let a = , b", "class Main {\nlet a = , b\n}\n", "SYN017", 2, 7);
    assert_single_error("const A, B = 2", "class Main {\nconst A, B = 2\n}\n", "SYN008", 2, 7);

    // Section 4 cases
    assert_single_error("4.1 extra token", "class Main {\nconst MAX = 127 ajdb\n}\n", "SYN005", 2, 17);
    assert_single_error("4.2 missing rhs /", "class Main {\nlet e1 = 7 + 3 * 2 ** 2 - 10 % 4 /\nlet e2 = e1 >= 3 && !(e1 < 5) || false\n}\n", "SYN017", 2, 34);
    assert_single_error("4.3 multi stmt line", "class Main {\ntotal += 2 total -= 1 total *= 3 total /= 1 total %= 7\n}\n", "SYN001", 2, 12);
    assert_single_error("4.4 invalid unit s", "class Main {\nlet sp = C4 + 12 s\n}\n", "SYN018", 2, 18);
    assert_single_error("4.6 unterminated str recovery",
        "class Main {\nprint(\"stat)\nlet song1 = new Anthem(C4)\nlet song2 = new Anthem(G3).tempo(90).volume(100)\nlet t = song1.tempo\ntry { song1.volume(300) } catch (err) { print(err.kind) }\ndemo(100)\n}\n",
        "LEX001", 2, 13);
    assert_single_error("4.7a // comment", "class Main {\n// slash comment\n}\n", "SYN015", 2, 1);
    assert_single_error("4.7b /* comment */", "class Main {\n/* block comment */\n}\n", "SYN015", 2, 1);
    assert_single_error("4.7c = ~~ 42", "class Main {\nlet a = ~~ 42\n}\n", "SYN016", 2, 7);
    assert_single_error("4.7d + ~* two *~", "class Main {\nlet a = 1 + ~* two *~\n}\n", "SYN016", 2, 11);

    // Section B cases
    assert_single_error("B1 let = 5", "class Main {\nlet = 5\n}\n", "SYN007", 2, 5);
    assert_single_error("B2 let n: [int =[]", "class Main {\nlet n: [int =[]\n}\n", "SYN003", 2, 13);
    assert_single_error("B3a struct missing }", "class Main {\n}\nstruct P { name: String", "SYN004", 3, 24);
    assert_single_error("B3b struct missing :", "class Main {\n}\nstruct P { name String }", "SYN005", 3, 17);
    assert_single_error("B4 missing left pipe", "class Main {\nlet r = ops[|> 1](5)\n}\n", "SYN006", 2, 13);
    assert_single_error("B5a inline if no else", "class Main {\nlet r = ops[0 |> if (current > 50) 1](5)\n}\n", "SYN005", 2, 37);
    assert_single_error("B5b inline if no ()", "class Main {\nlet r = ops[0 |> if current > 50 1 else 2](5)\n}\n", "SYN005", 2, 21);
    assert_single_error("B5c inline if no then", "class Main {\nlet r = ops[0 |> if (current > 50) else 2](5)\n}\n", "SYN006", 2, 36);
    assert_single_error("B6 missing comma args", "class Main {\nlet f = convert(value=3.5 int)\n}\n", "SYN021", 2, 27);
    assert_single_error("B7 lone tilde", "class Main {\n~\n}\n", "LEX001", 2, 1);
    assert_single_error("B8.1 double dot", "class Main {\nlet s = new Anthem(C4)..tempo(90)\n}\n", "SYN007", 2, 24);
    assert_single_error("B8.2 unclosed call", "class Main {\nlet s = new Anthem(C4).tempo(90\n}\n", "SYN002", 2, 32);
    assert_single_error("B8.3 song1.(300)", "class Main {\nsong1.(300)\n}\n", "SYN007", 2, 7);
    assert_single_error("B8.4 struct lit no :", "class Main {\nlet p = Player { name \"x\", volume: 1 }\n}\n", "SYN005", 2, 23);
    assert_single_error("B8.5 struct lit =", "class Main {\nlet p = Player { name = \"x\", volume: 1 }\n}\n", "SYN005", 2, 23);
    assert_single_error("B8.6 struct lit no ,", "class Main {\nlet p = Player { name: \"x\" volume: 1 }\n}\n", "SYN021", 2, 28);
    assert_single_error("B8.7 struct lit no val", "class Main {\nlet p = Player { name: \"x\", volume: }\n}\n", "SYN006", 2, 37);
    assert_single_error("B8.8 struct lit unclosed", "class Main {\nlet p = Player { name: \"x\"\n}\n", "SYN004", 2, 27);

    // Section C: Mandatory class Main
    assert_single_error("C1 missing Main", "let a = 12\n", "SEM001", 1, 1);
    assert_single_error("C2 duplicate Main", "class Main {\n}\nclass Main {\n}\n", "SEM002", 3, 1);
    assert_single_error("C3 Main with syntax err (no SEM001)", "class Main {\nlet a = \n}\n", "SYN017", 2, 7);

    // C4: Missing Main EVEN WHEN syntax errors are present
    {
        ParseResult res;
        parse_source("let = 5\n", &res);
        int has_syn007 = 0, has_sem001 = 0;
        for (int i = 0; res.diagnostics && i < res.diagnostic_count; i++) {
            if (strcmp(res.diagnostics[i].code, "SYN007") == 0) has_syn007 = 1;
            if (strcmp(res.diagnostics[i].code, "SEM001") == 0) has_sem001 = 1;
        }
        int categories_ok = 0;
        if (res.diagnostic_count == 2 && res.diagnostics) {
            for (int i = 0; i < res.diagnostic_count; i++) {
                if ((strcmp(res.diagnostics[i].code, "SYN007") == 0 &&
                     res.diagnostics[i].category == DIAGNOSTIC_SYNTAX) ||
                    (strcmp(res.diagnostics[i].code, "SEM001") == 0 &&
                     res.diagnostics[i].category == DIAGNOSTIC_SEMANTIC)) {
                    categories_ok++;
                }
            }
        }
        assert_true(res.diagnostic_count == 2 && has_syn007 && has_sem001 &&
                    categories_ok == 2,
                    "C4 missing Main + syntax error", "Reports both SYN007 and SEM001");
        free_parse_result(&res);
    }
}

// ---------------------------------------------------------------------------
// TEST 4: Combined File With All B1-B8 Cases Together
// ---------------------------------------------------------------------------
static void test_combined_all_cases(void) {
    printf(WHITE "\n--- Test Group 4: Combined Multi-Error File (B1-B8 Together) ---\n" RESET);

    const char *combined =
        "struct P { name: String }\n"
        "struct P2 { name String }\n"
        "class Main {\n"
        "    let = 5\n"
        "    let n: [int =[]\n"
        "    let r1 = ops[|> 1](5)\n"
        "    let r2 = ops[0 |> if (current > 50) 1](5)\n"
        "    let r3 = ops[0 |> if current > 50 1 else 2](5)\n"
        "    let r4 = ops[0 |> if (current > 50) else 2](5)\n"
        "    let f = convert(value=3.5 int)\n"
        "    ~\n"
        "    let s1 = new Anthem(C4)..tempo(90)\n"
        "    let s2 = new Anthem(C4).tempo(90\n"
        "    song1.(300)\n"
        "    let p1 = Player { name \"x\", volume: 1 }\n"
        "    let p2 = Player { name = \"x\", volume: 1 }\n"
        "    let p3 = Player { name: \"x\" volume: 1 }\n"
        "    let p4 = Player { name: \"x\", volume: }\n"
        "    let p5 = Player { name: \"x\"\n"
        "}\n";

    ParseResult res;
    parse_source(combined, &res);

    char detail[128];
    snprintf(detail, sizeof(detail), "Expected 17 distinct errors, got %d", res.diagnostic_count);
    assert_true(res.is_valid == 0 && res.diagnostic_count == 17, "Combined B1-B8 file", detail);
    free_parse_result(&res);
}

// ---------------------------------------------------------------------------
// TEST 5: Flat C API & No Semicolon Suggestions
// ---------------------------------------------------------------------------
static void test_api_and_no_semicolons(void) {
    printf(WHITE "\n--- Test Group 5: Flat C API & Semicolon Rules ---\n" RESET);

    const char *src = "class Main {\n    let a = 1;\n}\n";
    ParseResult res;
    parse_source(src, &res);

    int has_semi_err = 0;
    int suggests_semi = 0;
    for (int i = 0; res.diagnostics && i < res.diagnostic_count; i++) {
        if (strcmp(res.diagnostics[i].code, "SYN019") == 0) has_semi_err = 1;
        if (strstr(res.diagnostics[i].suggestion, "Add ';'") != NULL) suggests_semi = 1;
    }
    assert_true(has_semi_err && !suggests_semi, "Semicolon rejected & never suggested", "SYN019 reported");
    free_parse_result(&res);

    TokenList tlist;
    lex_source("let msg = \"hello {name}\"\n", &tlist);
    assert_true(tlist.count > 0 && tlist.lexical_error_count == 0, "lex_source()", "Populated token list");
    free_token_list(&tlist);
    assert_true(tlist.count == 0, "free_token_list()", "Reset count to 0 after free");
}

static const ApiDiagnostic *find_diagnostic(const ParseResult *result, const char *code) {
    if (!result || !result->diagnostics) return NULL;
    for (int i = 0; i < result->diagnostic_count; i++) {
        if (strcmp(result->diagnostics[i].code, code) == 0) {
            return &result->diagnostics[i];
        }
    }
    return NULL;
}

static void test_unified_diagnostic_api(void) {
    printf(WHITE "\n--- Test Group 6: Unified Diagnostic API ---\n" RESET);

    ParseResult res;
    parse_source("track outside {}\nsynch outside\n", &res);
    const ApiDiagnostic *sem001 = find_diagnostic(&res, "SEM001");
    const ApiDiagnostic *sem003 = find_diagnostic(&res, "SEM003");
    const ApiDiagnostic *sem004 = find_diagnostic(&res, "SEM004");
    assert_true(res.diagnostic_count == 3 && res.semantic_error_count == 3 &&
                res.syntax_error_count == 0 && res.lexical_error_count == 0 &&
                sem001 && sem001->category == DIAGNOSTIC_SEMANTIC &&
                sem003 && sem003->category == DIAGNOSTIC_SEMANTIC &&
                sem004 && sem004->category == DIAGNOSTIC_SEMANTIC,
                "SEM001/SEM003/SEM004 API categories",
                "All semantic diagnostics have semantic category/count");
    assert_true(sem001 && sem003 && sem004 &&
                sem001->expected[0] == '\0' && sem001->found[0] == '\0' &&
                sem003->expected[0] == '\0' && sem003->found[0] == '\0' &&
                sem004->expected[0] == '\0' && sem004->found[0] == '\0',
                "Semantic expected/found fields are empty",
                "Not applicable fields remain empty");
    free_parse_result(&res);
    assert_true(res.diagnostics == NULL && res.diagnostic_count == 0 &&
                res.capacity == 0 && res.is_valid == 0 &&
                res.syntax_error_count == 0 && res.lexical_error_count == 0 &&
                res.ast_node_count == 0 &&
                res.semantic_error_count == 0,
                "free_parse_result() releases unified diagnostics",
                "Pointer and category counts reset");
    free_parse_result(&res);

    parse_source("class Main {}\nclass Main {}\n", &res);
    assert_true(res.diagnostic_count == 1 && res.semantic_error_count == 1 &&
                res.syntax_error_count == 0 && res.lexical_error_count == 0 &&
                find_diagnostic(&res, "SEM002") &&
                find_diagnostic(&res, "SEM002")->category == DIAGNOSTIC_SEMANTIC,
                "SEM002 has one semantic diagnostic",
                "No legacy parser duplicate");
    free_parse_result(&res);

    parse_source("function f() {\nclass Main {}\n}\n", &res);
    assert_true(res.diagnostic_count == 1 && res.semantic_error_count == 1 &&
                find_diagnostic(&res, "SEM001") &&
                !find_diagnostic(&res, "SEM002"),
                "Nested Main does not count globally",
                "Reports SEM001 without SEM002");
    free_parse_result(&res);

    parse_source("class Main {}\nfunction f() {\nclass Main {}\n}\n", &res);
    assert_true(res.diagnostic_count == 0 && res.is_valid == 1,
                "Nested Main does not duplicate global Main",
                "No SEM002");
    free_parse_result(&res);

    parse_source("class Main {\ntrack outer {\ntrack inner {}\n}\n}\n", &res);
    assert_true(res.diagnostic_count == 1 && res.syntax_error_count == 1 &&
                res.semantic_error_count == 0 &&
                find_diagnostic(&res, "SYN023") &&
                find_diagnostic(&res, "SYN023")->category == DIAGNOSTIC_SYNTAX &&
                !find_diagnostic(&res, "SEM003"),
                "Nested track uses SYN023 only",
                "No duplicate SEM003");
    free_parse_result(&res);

    parse_source("class Main {\ntrack melody {\nsynch melody\n}\n}\n", &res);
    assert_true(res.diagnostic_count == 1 && res.syntax_error_count == 1 &&
                res.semantic_error_count == 0 &&
                find_diagnostic(&res, "SYN023") &&
                !find_diagnostic(&res, "SEM004"),
                "Synch in track uses SYN023 only",
                "No duplicate SEM004");
    free_parse_result(&res);

    parse_source("let = 5\n~\n", &res);
    int locations_sorted = 1;
    if (res.diagnostic_count > 0 && !res.diagnostics) {
        locations_sorted = 0;
    }
    for (int i = 1; res.diagnostics && i < res.diagnostic_count; i++) {
        ApiDiagnostic *previous = &res.diagnostics[i - 1];
        ApiDiagnostic *current = &res.diagnostics[i];
        if (previous->line > current->line ||
            (previous->line == current->line &&
             previous->column > current->column)) {
            locations_sorted = 0;
        }
    }
    assert_true(res.diagnostic_count == 3 &&
                res.lexical_error_count == 1 &&
                res.syntax_error_count == 1 &&
                res.semantic_error_count == 1 &&
                find_diagnostic(&res, "LEX001") &&
                find_diagnostic(&res, "LEX001")->category == DIAGNOSTIC_LEXICAL &&
                find_diagnostic(&res, "SYN007") &&
                find_diagnostic(&res, "SYN007")->category == DIAGNOSTIC_SYNTAX &&
                find_diagnostic(&res, "SEM001") &&
                find_diagnostic(&res, "SEM001")->category == DIAGNOSTIC_SEMANTIC &&
                locations_sorted,
                "Mixed categories are counted and location-sorted",
                "LEX001, SYN007, SEM001 survive in unified result");
    free_parse_result(&res);
}

int main(void) {
    printf(WHITE
        "============================================================\n"
        "               KORA PARSER AUTOMATED TESTS                  \n"
        "============================================================\n"
        RESET);

    test_valid_files();
    test_valid_language_features();
    test_individual_regressions();
    test_variable_keyword_typos();
    test_combined_all_cases();
    test_api_and_no_semicolons();
    test_unified_diagnostic_api();

    printf(GRAY
        "============================================================\n"
        RESET);
    printf(WHITE "TEST SUMMARY\n" RESET);
    printf(WHITE "Checks run    : %d\n" RESET, checks_run);
    printf(GREEN "Checks passed : %d\n" RESET, checks_passed);
    if (checks_failed > 0) {
        printf(RED "Checks failed : %d\n" RESET, checks_failed);
    } else {
        printf(WHITE "Checks failed : " GREEN "%d\n" RESET, checks_failed);
        printf(GREEN "All parser tests completed successfully!\n" RESET);
    }
    printf(GRAY
        "============================================================\n"
        RESET);

    return (checks_failed == 0) ? 0 : 1;
}
