#include "../parser.h"
#include "../semantic.h"

#include <stdio.h>
#include <string.h>

static int semantic_checks_run = 0;
static int semantic_checks_passed = 0;
static int semantic_checks_failed = 0;
static int parser_checks_run = 0;
static int parser_checks_passed = 0;
static int parser_checks_failed = 0;
static int syn023_checks_run = 0;
static int syn023_checks_passed = 0;
static int syn023_checks_failed = 0;

static void record_check(
    const char *category,
    const char *name,
    int passed,
    int *checks_run,
    int *checks_passed,
    int *checks_failed
) {
    (*checks_run)++;
    if (passed) {
        (*checks_passed)++;
        printf("[PASS %s] %s\n", category, name);
    } else {
        (*checks_failed)++;
    }
}

static int is_legacy_semantic_diagnostic(const ParserDiagnostic *diagnostic) {
    return diagnostic->code_str &&
        (strcmp(diagnostic->code_str, "SEM001") == 0 ||
         strcmp(diagnostic->code_str, "SEM002") == 0);
}

static int is_syn023_diagnostic(const ParserDiagnostic *diagnostic) {
    return diagnostic->error_code == PARSE_ERROR_INVALID_MUSIC_CONTEXT &&
        diagnostic->code_str &&
        strcmp(diagnostic->code_str, "SYN023") == 0;
}

static int run_case(
    const char *name,
    const char *source,
    const char *const *expected_codes,
    size_t expected_count,
    int expected_syn023_count
) {
    Parser parser;
    SemanticResult result = {0};
    int parser_ready = 0;
    int analysis_succeeded = 0;
    int semantic_ok = 0;
    int parser_diagnostics_ok = 1;
    ASTNode *root = NULL;
    int expected_syn023_seen = 0;

    parser_init(&parser);
    parser_ready = parser_feed_source(&parser, source);
    if (parser_ready) {
        root = parser_parse_program(&parser);
        analysis_succeeded = semantic_analyze(root, &result);
        if (analysis_succeeded && result.diagnostic_count == expected_count) {
            semantic_ok = 1;
            for (size_t i = 0; i < expected_count; i++) {
                if (strcmp(result.diagnostics[i].code, expected_codes[i]) != 0) {
                    semantic_ok = 0;
                    break;
                }
            }
        }
    }

    if (!semantic_ok) {
        fprintf(stderr,
                "[SEMANTIC TEST FAILURE] %s: expected %zu diagnostic(s), got %zu%s\n",
                name,
                expected_count,
                result.diagnostic_count,
                analysis_succeeded ? "" : " (analysis failed)");
        for (size_t i = 0; i < result.diagnostic_count; i++) {
            fprintf(stderr, "  got %s: %s\n",
                    result.diagnostics[i].code,
                    result.diagnostics[i].message);
        }
    }
    record_check("semantic", name, semantic_ok,
                 &semantic_checks_run,
                 &semantic_checks_passed,
                 &semantic_checks_failed);

    int syn023_count = 0;
    if (parser_ready) {
        for (int i = 0; i < parser.diagnostic_count; i++) {
            const ParserDiagnostic *diagnostic = &parser.diagnostics[i];
            if (is_legacy_semantic_diagnostic(diagnostic)) {
                continue;
            }
            if (diagnostic->is_lexical) {
                parser_diagnostics_ok = 0;
                fprintf(stderr,
                        "[UNEXPECTED PARSER LEXICAL DIAGNOSTIC] %s: %s at %d:%d\n",
                        name,
                        diagnostic->code_str ? diagnostic->code_str : "LEX",
                        diagnostic->line,
                        diagnostic->column);
                continue;
            }
            if (is_syn023_diagnostic(diagnostic)) {
                syn023_count++;
                if (expected_syn023_seen < expected_syn023_count) {
                    expected_syn023_seen++;
                    continue;
                }
            }

            parser_diagnostics_ok = 0;
            fprintf(stderr,
                    "[UNEXPECTED PARSER SYNTAX DIAGNOSTIC] %s: %s at %d:%d: %s\n",
                    name,
                    diagnostic->code_str ? diagnostic->code_str : "SYN",
                    diagnostic->line,
                    diagnostic->column,
                    diagnostic->message);
        }
    } else {
        parser_diagnostics_ok = 0;
        fprintf(stderr,
                "[UNEXPECTED PARSER SYNTAX DIAGNOSTIC] %s: parser_feed_source() failed\n",
                name);
    }
    record_check("parser diagnostics", name, parser_diagnostics_ok,
                 &parser_checks_run,
                 &parser_checks_passed,
                 &parser_checks_failed);

    if (expected_syn023_count > 0) {
        int syn023_present = expected_syn023_seen == expected_syn023_count;
        if (!syn023_present) {
            fprintf(stderr,
                    "[MISSING EXPECTED SYN023] %s: expected %d, found %d\n",
                    name,
                    expected_syn023_count,
                    syn023_count);
        }
        record_check("expected SYN023", name, syn023_present,
                     &syn023_checks_run,
                     &syn023_checks_passed,
                     &syn023_checks_failed);
    }

    semantic_result_free(&result);
    parser_free(&parser);
    return semantic_ok && parser_diagnostics_ok &&
        expected_syn023_seen == expected_syn023_count;
}

int main(void) {
    static const char *const no_codes[] = {NULL};
    static const char *const sem001[] = {"SEM001"};
    static const char *const sem002[] = {"SEM002"};
    static const char *const sem003[] = {"SEM003"};
    static const char *const sem004[] = {"SEM004"};
    static const char *const sem001_003_004[] = {"SEM001", "SEM003", "SEM004"};

    run_case("one global Main accepted",
             "class Main {}\n",
             no_codes,
             0,
             0);
    run_case("missing global Main reports SEM001",
             "let value = 1\n",
             sem001,
             1,
             0);
    run_case("two global Main declarations report SEM002",
             "class Main {}\nclass Main {}\n",
             sem002,
             1,
             0);
    run_case("nested Main does not count as global",
             "function f() {\nclass Main {}\n}\n",
             sem001,
             1,
             0);
    run_case("nested Main does not duplicate global Main",
             "class Main {}\nfunction f() {\nclass Main {}\n}\n",
             no_codes,
             0,
             0);
    run_case("Main suffix is not the exact identifier Main",
             "class MainExtra {}\n",
             sem001,
             1,
             0);

    run_case("track directly in class body accepted",
             "class Main {\ntrack melody {}\n}\n",
             no_codes,
             0,
             0);
    run_case("global track reports SEM003",
             "track melody {}\nclass Main {}\n",
             sem003,
             1,
             0);
    run_case("track in function reports SEM003",
             "class Main {}\nfunction f() {\ntrack melody {}\n}\n",
             sem003,
             1,
             0);
    run_case("track in nested block reports SEM003",
             "class Main {\n{\ntrack melody {}\n}\n}\n",
             sem003,
             1,
             0);

    run_case("synch directly in class body accepted",
             "class Main {\nsynch melody\n}\n",
             no_codes,
             0,
             0);
    run_case("global synch reports SEM004",
             "synch melody\nclass Main {}\n",
             sem004,
             1,
             0);
    run_case("synch in function reports SEM004",
             "class Main {}\nfunction f() {\nsynch melody\n}\n",
             sem004,
             1,
             0);
    run_case("synch in nested block reports SEM004",
             "class Main {\n{\nsynch melody\n}\n}\n",
             sem004,
             1,
             0);

    run_case("nested track is left to parser SYN023",
             "class Main {\ntrack outer {\ntrack inner {}\n}\n}\n",
             no_codes,
             0,
             1);
    run_case("synch in track is left to parser SYN023",
             "class Main {\ntrack melody {\nsynch melody\n}\n}\n",
             no_codes,
             0,
             1);
    run_case("independent violations accumulate",
             "track melody {}\nsynch melody\n",
             sem001_003_004,
             3,
             0);

    int total_run = semantic_checks_run + parser_checks_run + syn023_checks_run;
    int total_passed =
        semantic_checks_passed + parser_checks_passed + syn023_checks_passed;
    int total_failed =
        semantic_checks_failed + parser_checks_failed + syn023_checks_failed;
    printf("Semantic checks: %d passed, %d failed\n",
           semantic_checks_passed, semantic_checks_failed);
    printf("Parser diagnostic checks: %d passed, %d failed\n",
           parser_checks_passed, parser_checks_failed);
    printf("Expected SYN023 checks: %d passed, %d failed\n",
           syn023_checks_passed, syn023_checks_failed);
    printf("Total checks: %d run, %d passed, %d failed\n",
           total_run, total_passed, total_failed);
    return total_failed == 0 ? 0 : 1;
}
