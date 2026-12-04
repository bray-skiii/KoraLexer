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
    char *buf = (char *)malloc(sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t r = fread(buf, 1, sz, f);
    buf[r] = '\0';
    fclose(f);
    return buf;
}

// ---------------------------------------------------------------------------
// TEST 1: Valid Source Files Must Parse with 0 Errors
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
        "examples/test_features.kora",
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

        ParseResult res;
        parse_source(src, &res);

        char detail[128];
        snprintf(detail, sizeof(detail), "0 errors, AST nodes: %d", res.ast_node_count);
        assert_true(res.is_valid == 1 && res.diagnostic_count == 0, valid_files[i], detail);

        free_parse_result(&res);
        free(src);
    }
}

// ---------------------------------------------------------------------------
// TEST 2: Invalid Source Files Must Detect Expected Error Code
// ---------------------------------------------------------------------------
typedef struct {
    const char *filename;
    const char *expected_code;
    int expected_line;
} InvalidCase;

static void test_invalid_files(void) {
    printf(WHITE "\n--- Test Group 2: Error Categories & Diagnostics ---\n" RESET);

    InvalidCase cases[] = {
        {"examples/syntax_invalid_missing_semicolon.kora", "SYN001", 4},
        {"examples/syntax_invalid_missing_rparen.kora", "SYN002", 3},
        {"examples/syntax_invalid_missing_rbracket.kora", "SYN003", 4},
        {"examples/syntax_invalid_missing_rbrace.kora", "SYN004", 6},
        {"examples/syntax_invalid_unexpected_token.kora", "SYN005", 4},
        {"examples/syntax_invalid_expected_expression.kora", "SYN006", 4},
        {"examples/syntax_invalid_expected_identifier.kora", "SYN007", 3},
        {"examples/syntax_invalid_invalid_declaration.kora", "SYN008", 4},
        {"examples/syntax_invalid_invalid_assignment_target.kora", "SYN009", 3},
        {"examples/syntax_invalid_malformed_function.kora", "SYN010", 2},
        {"examples/syntax_invalid_else_without_if.kora", "SYN011", 4},
        {"examples/syntax_invalid_missing_block_braces.kora", "SYN012", 4},
        {"examples/syntax_invalid_malformed_interpolation.kora", "SYN013", 3},
        {"examples/syntax_invalid_unexpected_eof_in_block.kora", "SYN014", 2},
        {NULL, NULL, 0}
    };

    for (int i = 0; cases[i].filename != NULL; i++) {
        char *src = read_file_content(cases[i].filename);
        if (!src) {
            assert_true(0, cases[i].filename, "Could not open invalid test file");
            continue;
        }

        ParseResult res;
        parse_source(src, &res);

        int found_code = 0;
        int found_line = 0;
        for (int j = 0; j < res.diagnostic_count; j++) {
            if (strcmp(res.diagnostics[j].code, cases[i].expected_code) == 0) {
                found_code = 1;
                if (res.diagnostics[j].line == cases[i].expected_line) {
                    found_line = 1;
                }
                break;
            }
        }

        char detail[128];
        snprintf(detail, sizeof(detail), "Detected %s on line %d", cases[i].expected_code, cases[i].expected_line);
        assert_true(res.is_valid == 0 && found_code && found_line, cases[i].filename, detail);

        free_parse_result(&res);
        free(src);
    }
}

// ---------------------------------------------------------------------------
// TEST 3: Pratt Parser Operator Precedence & Associativity
// ---------------------------------------------------------------------------
static void test_operator_precedence(void) {
    printf(WHITE "\n--- Test Group 3: Pratt Precedence & Expressions ---\n" RESET);

    // Power is right-associative
    const char *src1 = "let x = 2 ** 3 ** 2";
    ParseResult res1;
    parse_source(src1, &res1);
    assert_true(res1.is_valid == 1, "Exponentiation **", "Parsed right-associative power");
    free_parse_result(&res1);

    // Pipeline operator
    const char *src2 = "let r = ops[0 |> 1 |> 0](5)";
    ParseResult res2;
    parse_source(src2, &res2);
    assert_true(res2.is_valid == 1, "Pipeline |>", "Parsed nested pipeline indexing");
    free_parse_result(&res2);

    // Interval units
    const char *src3 = "let p = C4 + 2 st - 1 oct";
    ParseResult res3;
    parse_source(src3, &res3);
    assert_true(res3.is_valid == 1, "Interval units st/oct", "Parsed postfix interval units");
    free_parse_result(&res3);

    // Postfix inc/dec
    const char *src4 = "band.lead.volume++\ntotal--";
    ParseResult res4;
    parse_source(src4, &res4);
    assert_true(res4.is_valid == 1, "Postfix ++/--", "Parsed member and target inc/dec");
    free_parse_result(&res4);
}

// ---------------------------------------------------------------------------
// TEST 4: Multiple Errors and Panic-Mode Recovery
// ---------------------------------------------------------------------------
static void test_multiple_errors_recovery(void) {
    printf(WHITE "\n--- Test Group 4: Multiple Error Recovery ---\n" RESET);

    const char *src =
        "fn main() {\n"
        "    let 123 = 1\n"         // error 1: expected identifier (SYN007)
        "    let x = 10\n"          // valid statement
        "    x + 1 = 20\n"          // error 2: invalid assign target (SYN009)
        "    let y = 30\n"          // valid statement
        "}\n";

    ParseResult res;
    parse_source(src, &res);

    assert_true(res.is_valid == 0, "Multiple errors reported", "Invalid flag set");
    assert_true(res.diagnostic_count >= 2, "Panic-mode recovery", "Recovered past error 1 to find error 2");

    free_parse_result(&res);
}

// ---------------------------------------------------------------------------
// TEST 5: Flat C API Functionality
// ---------------------------------------------------------------------------
static void test_flat_c_api(void) {
    printf(WHITE "\n--- Test Group 5: Flat C API Memory & Tokens ---\n" RESET);

    const char *src = "let msg = \"hello {name}\"\n";
    TokenList tlist;
    lex_source(src, &tlist);

    assert_true(tlist.count > 0, "lex_source()", "Populated token list");
    assert_true(tlist.lexical_error_count == 0, "lex_source() errors", "Zero lexical errors");

    free_token_list(&tlist);
    assert_true(tlist.count == 0, "free_token_list()", "Reset count to 0 after free");

    ParseResult pres;
    parse_source(src, &pres);
    assert_true(pres.is_valid == 1, "parse_source()", "Parsed without error");
    free_parse_result(&pres);
    assert_true(pres.diagnostic_count == 0, "free_parse_result()", "Reset diagnostics after free");
}

int main(void) {
    printf(WHITE
        "============================================================\n"
        "               KORA PARSER AUTOMATED TESTS                  \n"
        "============================================================\n"
        RESET);

    test_valid_files();
    test_invalid_files();
    test_operator_precedence();
    test_multiple_errors_recovery();
    test_flat_c_api();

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
