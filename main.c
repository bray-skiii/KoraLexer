#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "lexer.h"
#include "parser.h"
#include "semantic.h"

// Terminal colors (ANSI escape codes).
#define RESET   "\x1b[0m"
#define RED     "\x1b[31m"
#define GREEN   "\x1b[92m"
#define PURPLE  "\x1b[35m"
#define GRAY    "\x1b[90m"
#define WHITE   "\x1b[37m"

// Check whether the input file has a .kora extension.
int has_kora_extension(const char *filename) {
    const char *extension = strrchr(filename, '.');

    if (extension == NULL) {
        return 0;
    }

    return strcmp(extension, ".kora") == 0;
}

// Read the entire source file into memory.
char *read_source_file(const char *filename) {
    FILE *file = fopen(filename, "rb");

    if (file == NULL) {
        printf(RED "Error: Could not open file '%s'.\n" RESET, filename);
        return NULL;
    }

    fseek(file, 0, SEEK_END);
    long file_size = ftell(file);
    rewind(file);

    if (file_size < 0) {
        printf(RED "Error: Could not determine file size.\n" RESET);
        fclose(file);
        return NULL;
    }

    char *source = malloc((size_t)file_size + 1);

    if (source == NULL) {
        printf(RED "Error: Memory allocation failed.\n" RESET);
        fclose(file);
        return NULL;
    }

    size_t bytes_read = fread(source, 1, (size_t)file_size, file);

    if (bytes_read != (size_t)file_size) {
        printf(RED "Error: Could not completely read source file.\n" RESET);
        free(source);
        fclose(file);
        return NULL;
    }

    source[bytes_read] = '\0';

    fclose(file);

    return source;
}


// Print a lexeme while making special characters visible.
// Returns the number of characters displayed.
size_t print_escaped_lexeme(const char *lexeme, int length) {
    size_t output_length = 0;

    if (lexeme == NULL || length <= 0) {
        return 0;
    }

    for (int i = 0; i < length; i++) {
        switch (lexeme[i]) {
            case '\n':
                fputs("\\n", stdout);
                output_length += 2;
                break;

            case '\r':
                fputs("\\r", stdout);
                output_length += 2;
                break;

            case '\t':
                fputs("\\t", stdout);
                output_length += 2;
                break;

            case '\\':
                fputs("\\\\", stdout);
                output_length += 2;
                break;

            default:
                putchar((unsigned char)lexeme[i]);
                output_length++;
                break;
        }
    }

    return output_length;
}



// Print one token with lexeme first and token type second.
void print_token(Token token) {

    if (token.type == TOKEN_NEWLINE) {
        return;
    }
    if (token.type == TOKEN_ERROR) {
        printf(RED);
    } else {
        printf(WHITE);
    }

    size_t lexeme_width =
        print_escaped_lexeme(token.lexeme, token.length);

    // Preserve column width and separate long lexemes.
    size_t padding = (lexeme_width < 24)
        ? 24 - lexeme_width
        : 1;

    for (size_t i = 0; i < padding; i++) {
        putchar(' ');
    }

    printf("%-24s", token_type_name(token.type));

    printf(RESET "\n");
}



// Display additional information for lexical errors.
void print_error_details(Token token) {
    printf(RED "\n  LEXICAL ERROR\n" RESET);

    printf(WHITE "  Description : " RED "%s\n" RESET,
        lexical_error_message(token.error_code));

    printf(WHITE "  Lexeme      : " RED "'");
    print_escaped_lexeme(token.lexeme, token.length);
    printf("'\n" RESET);

    printf(WHITE "  Location    : Line %d, Column %d\n" RESET,
        token.line,
        token.column);

    printf(WHITE "  Suggestion  : %s\n\n" RESET,
        lexical_error_suggestion(token.error_code));
}

// Display parser diagnostic details
void print_parser_diagnostic_details(ParserDiagnostic diag) {
    if (diag.is_lexical) {
        printf(RED "\n  LEXICAL ERROR [%s]\n" RESET,
               diag.code_str ? diag.code_str : "LEXICAL");
    } else {
        printf(RED "\n  SYNTAX ERROR [%s]\n" RESET, diag.code_str ? diag.code_str : "SYNTAX");
    }

    printf(WHITE "  Description : " RED "%s\n" RESET, diag.message);
    printf(WHITE "  Location    : Line %d, Column %d (span %d)\n" RESET, diag.line, diag.column, diag.length);
    if (diag.expected[0] != '\0') {
        printf(WHITE "  Expected    : %s\n" RESET, diag.expected);
    }
    if (diag.found[0] != '\0') {
        printf(WHITE "  Found       : %s\n" RESET, diag.found);
    }
    printf(WHITE "  Suggestion  : " GREEN "%s\n\n" RESET, diag.suggestion);
}

static void print_semantic_error_details(const SemanticDiagnostic *diag) {
    printf(RED "\n  SEMANTIC ERROR [%s]\n" RESET, diag->code);
    printf(WHITE "  Description : " RED "%s\n" RESET, diag->message);
    printf(WHITE "  Location    : Line %d, Column %d (span %d)\n" RESET,
           diag->line, diag->column, diag->length);
    printf(WHITE "  Suggestion  : " GREEN "%s\n\n" RESET, diag->suggestion);
}

// Execute syntax analysis on the source file
int run_syntax_analysis(const char *filename, const char *source) {
    printf(WHITE
        "============================================================\n"
        "                   KORA SYNTAX ANALYZER                     \n"
        "============================================================\n"
        RESET);

    printf(WHITE "Processing File: " RESET PURPLE "%s\n\n" RESET, filename);

    Parser parser;
    parser_init(&parser);

    if (!parser_feed_source(&parser, source)) {
        printf(RED "Error: Failed to process source tokens.\n" RESET);
        parser_free(&parser);
        return 1;
    }

    ASTNode *root = parser_parse_program(&parser);
    SemanticResult semantic_result = {0};
    int semantic_ok = semantic_analyze(root, &semantic_result);
    if (!semantic_ok) {
        printf(RED "Error: Semantic analysis failed.\n" RESET);
    }

    if (parser.diagnostic_count > 0) {
        printf(RED "Parser reported %d diagnostic(s):\n" RESET, parser.diagnostic_count);
        for (int i = 0; i < parser.diagnostic_count; i++) {
            print_parser_diagnostic_details(parser.diagnostics[i]);
        }
    }
    for (size_t i = 0; i < semantic_result.diagnostic_count; i++) {
        print_semantic_error_details(&semantic_result.diagnostics[i]);
    }

    // Display summary
    printf(GRAY
        "------------------------------------------------------------\n"
        RESET);
    printf(WHITE "\nSYNTAX ANALYSIS SUMMARY\n" RESET);
    printf(WHITE "Total AST nodes : " GREEN "%d\n" RESET, parser.ast_node_count);
    int parser_syntax_errors = 0;
    int parser_lexical_errors = 0;
    for (int i = 0; i < parser.diagnostic_count; i++) {
        if (parser.diagnostics[i].is_lexical) {
            parser_lexical_errors++;
        } else {
            parser_syntax_errors++;
        }
    }
    size_t total_errors = (size_t)parser.diagnostic_count +
        semantic_result.diagnostic_count;
    printf(WHITE "Syntax errors   : " RED "%d\n" RESET, parser_syntax_errors);
    printf(WHITE "Lexical errors  : " RED "%d\n" RESET, parser_lexical_errors);
    printf(WHITE "Semantic errors : " RED "%zu\n" RESET,
           semantic_result.diagnostic_count);
    printf(WHITE "Total errors    : " RED "%zu\n" RESET, total_errors);

    if (parser.diagnostic_count == 0 &&
        semantic_result.diagnostic_count == 0 &&
        semantic_ok) {
        printf(GREEN "Syntax analysis completed successfully: Syntax OK.\n" RESET);
    } else {
        printf(RED "Analysis completed with errors.\n" RESET);
    }

    printf(GRAY
        "============================================================\n"
        RESET);

    int has_errors = parser.diagnostic_count > 0 ||
        semantic_result.diagnostic_count > 0 ||
        !semantic_ok;
    semantic_result_free(&semantic_result);
    parser_free(&parser);
    return has_errors ? 1 : 0;
}


int main(int argc, char *argv[]) {
    printf("\n");

    // Require a source file argument.
    if (argc < 2) {
        printf(RED "Usage: kora.exe [--parse] <source_file.kora>\n" RESET);
        printf(GRAY "Example: kora.exe examples/test_features.kora\n" RESET);
        printf(GRAY "         kora.exe --parse examples/01_keywords_types.kora\n" RESET);
        return 1;
    }

    const char *filename = NULL;
    int syntax_mode = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--parse") == 0 || strcmp(argv[i], "-p") == 0) {
            syntax_mode = 1;
        } else if (filename == NULL) {
            filename = argv[i];
        } else {
            printf(RED "Error: Please provide only one source file.\n" RESET);
            return 1;
        }
    }

    if (filename == NULL) {
        printf(RED "Error: Missing source file argument.\n" RESET);
        return 1;
    }

    // Validate file extension.
    if (!has_kora_extension(filename)) {
        printf(RED "Error: Invalid file extension.\n" RESET);
        printf(WHITE "Please provide a .kora source file.\n" RESET);
        return 1;
    }

    // Read source file.
    char *source = read_source_file(filename);

    if (source == NULL) {
        return 1;
    }

    if (syntax_mode) {
        int result = run_syntax_analysis(filename, source);
        free(source);
        return result;
    }

    printf(WHITE
        "============================================================\n"
        "                  KORA LEXICAL ANALYZER                     \n"
        "============================================================\n"
        RESET);

    // Display the file being processed.
    printf(WHITE "Processing File: " RESET PURPLE "%s\n\n" RESET, filename);

    // Display token table header.
    printf(GRAY
        "------------------------------------------------------------\n"
        RESET);

    printf(WHITE "%-24s %-24s\n" RESET,
        "LEXEME",
        "TOKEN TYPE");

    printf(GRAY
        "------------------------------------------------------------\n"
        RESET);

    // Initialize lexer.
    Lexer lexer = {
        .source = source,
        .position = 0,
        .line = 1,
        .column = 1,
        .inside_block_comment = 0,
        .block_comment_start_line = 0,
        .block_comment_start_column = 0,
        .block_comment_start_position = 0,
        .context_depth = 0
    };

    // Retrieve and display tokens.
    Token token;
    int error_count = 0;
    int token_count = 0;

    do {
        token = get_next_token(&lexer);

        if (token.type != TOKEN_EOF && token.type != TOKEN_NEWLINE) {
            print_token(token);
            token_count++;

            if (token.type == TOKEN_ERROR) {
                error_count++;
                print_error_details(token);
            }
        }

    } while (token.type != TOKEN_EOF);

    // Display token table footer.
    printf(GRAY
        "------------------------------------------------------------\n"
        RESET);

    // Display lexical analysis summary.
    printf(WHITE "\nLEXICAL ANALYSIS SUMMARY\n" RESET);

    printf(WHITE "Total tokens: " GREEN "%d\n" RESET, token_count);

    if (error_count > 0) {
        printf(WHITE "Lexical errors: " RED "%d\n" RESET, error_count);
        printf(RED "Lexical analysis completed with errors.\n" RESET);
    } else {
        printf(WHITE "Lexical errors: " GREEN "%d\n" RESET, error_count);
        printf(GREEN "Lexical analysis completed successfully.\n" RESET);
    }

    printf(GRAY
        "============================================================\n"
        RESET);

    // Release allocated memory.
    free(source);

    return 0;
}