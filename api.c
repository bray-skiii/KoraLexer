#ifndef KORA_BUILD_DLL
#define KORA_BUILD_DLL
#endif
#include "api.h"
#include "lexer.h"
#include "parser.h"
#include "semantic.h"
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void sort_diagnostics_by_location(ApiDiagnostic *diagnostics, int count) {
    for (int i = 1; i < count; i++) {
        ApiDiagnostic item = diagnostics[i];
        int j = i;
        while (j > 0 &&
               (diagnostics[j - 1].line > item.line ||
                (diagnostics[j - 1].line == item.line &&
                 diagnostics[j - 1].column > item.column))) {
            diagnostics[j] = diagnostics[j - 1];
            j--;
        }
        diagnostics[j] = item;
    }
}

// Convert LexicalErrorCode to a string representation
static const char *lexical_error_code_string(LexicalErrorCode code) {
    switch (code) {
        case LEX_ERROR_NONE: return "NONE";
        case LEX_ERROR_UNEXPECTED_CHARACTER: return "LEX_UNEXPECTED_CHAR";
        case LEX_ERROR_INVALID_NUMBER: return "LEX_INVALID_NUMBER";
        case LEX_ERROR_INVALID_PITCH: return "LEX_INVALID_PITCH";
        case LEX_ERROR_INVALID_ESCAPE: return "LEX_INVALID_ESCAPE";
        case LEX_ERROR_UNTERMINATED_STRING: return "LEX_UNTERMINATED_STRING";
        case LEX_ERROR_UNTERMINATED_BLOCK_COMMENT: return "LEX_UNTERMINATED_COMMENT";
        case LEX_ERROR_INVALID_NEWLINE: return "LEX_INVALID_NEWLINE";
        case LEX_ERROR_UNTERMINATED_INTERPOLATION: return "LEX_UNTERMINATED_INTERPOLATION";
        case LEX_ERROR_CONTEXT_LIMIT: return "LEX_CONTEXT_LIMIT";
        case LEX_ERROR_INVALID_CHAR: return "LEX_INVALID_CHAR";
        default: return "LEX_UNKNOWN";
    }
}

// Flat API: Lex source text into token list
void lex_source(const char *source, TokenList *out) {
    if (!out) return;
    memset(out, 0, sizeof(TokenList));
    if (!source) return;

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

    Token tok;
    do {
        tok = get_next_token(&lexer);

        // Omit newlines and EOF from the public token list
        if (tok.type == TOKEN_NEWLINE || tok.type == TOKEN_EOF) {
            continue;
        }

        if (out->count >= out->capacity) {
            int new_cap = (out->capacity == 0) ? 64 : out->capacity * 2;
            ApiToken *new_arr = (ApiToken *)realloc(out->tokens, sizeof(ApiToken) * new_cap);
            if (!new_arr) return;
            out->tokens = new_arr;
            out->capacity = new_cap;
        }

        ApiToken *t = &out->tokens[out->count++];
        memset(t, 0, sizeof(ApiToken));

        snprintf(t->type_name, sizeof(t->type_name), "%s", token_type_name(tok.type));
        t->line = tok.line;
        t->column = tok.column;
        t->length = tok.length;

        // Allocate null-terminated lexeme string
        if (tok.length > 0 && tok.lexeme) {
            t->lexeme = (char *)malloc(tok.length + 1);
            if (t->lexeme) {
                memcpy(t->lexeme, tok.lexeme, tok.length);
                t->lexeme[tok.length] = '\0';
            }
        } else {
            t->lexeme = (char *)malloc(1);
            if (t->lexeme) t->lexeme[0] = '\0';
        }

        if (tok.type == TOKEN_ERROR) {
            t->is_error = 1;
            out->lexical_error_count++;
            snprintf(t->error_code_str, sizeof(t->error_code_str), "%s", lexical_error_code_string(tok.error_code));
            snprintf(t->error_message, sizeof(t->error_message), "%s", lexical_error_message(tok.error_code));
            snprintf(t->error_suggestion, sizeof(t->error_suggestion), "%s", lexical_error_suggestion(tok.error_code));
        } else {
            t->is_error = 0;
        }

    } while (tok.type != TOKEN_EOF);
}

// Flat API: Free token list memory
void free_token_list(TokenList *out) {
    if (!out) return;
    if (out->tokens) {
        for (int i = 0; i < out->count; i++) {
            if (out->tokens[i].lexeme) {
                free(out->tokens[i].lexeme);
                out->tokens[i].lexeme = NULL;
            }
        }
        free(out->tokens);
        out->tokens = NULL;
    }
    out->count = 0;
    out->capacity = 0;
    out->lexical_error_count = 0;
}

// Flat API: Parse source text into syntax diagnostic result
void parse_source(const char *source, ParseResult *out) {
    if (!out) return;
    memset(out, 0, sizeof(ParseResult));
    if (!source) return;

    Parser parser;
    SemanticResult semantic_result = {0};
    parser_init(&parser);

    if (!parser_feed_source(&parser, source)) {
        goto cleanup;
    }

    ASTNode *root = parser_parse_program(&parser);
    out->ast_node_count = parser.ast_node_count;

    if (!semantic_analyze(root, &semantic_result) ||
        parser.diagnostic_count < 0 ||
        (parser.diagnostic_count > 0 && !parser.diagnostics) ||
        (semantic_result.diagnostic_count > 0 && !semantic_result.diagnostics) ||
        semantic_result.diagnostic_count >
            (size_t)(INT_MAX - parser.diagnostic_count)) {
        goto cleanup;
    }

    int total_count = parser.diagnostic_count +
        (int)semantic_result.diagnostic_count;
    if ((size_t)total_count > SIZE_MAX / sizeof(ApiDiagnostic)) {
        goto cleanup;
    }

    ApiDiagnostic *diagnostics = NULL;
    if (total_count > 0) {
        diagnostics = (ApiDiagnostic *)malloc(
            sizeof(ApiDiagnostic) * (size_t)total_count
        );
        if (!diagnostics) {
            goto cleanup;
        }
    }

    int output_index = 0;
    for (int i = 0; i < parser.diagnostic_count; i++) {
        const ParserDiagnostic *src = &parser.diagnostics[i];
        ApiDiagnostic *dst = &diagnostics[output_index++];
        memset(dst, 0, sizeof(*dst));

        snprintf(dst->code, sizeof(dst->code), "%s",
                 src->code_str ? src->code_str : "SYN000");
        snprintf(dst->message, sizeof(dst->message), "%s", src->message);
        snprintf(dst->suggestion, sizeof(dst->suggestion), "%s", src->suggestion);
        snprintf(dst->expected, sizeof(dst->expected), "%s", src->expected);
        snprintf(dst->found, sizeof(dst->found), "%s", src->found);
        dst->line = src->line;
        dst->column = src->column;
        dst->length = src->length;
        dst->category = src->is_lexical
            ? DIAGNOSTIC_LEXICAL
            : DIAGNOSTIC_SYNTAX;
    }

    for (size_t i = 0; i < semantic_result.diagnostic_count; i++) {
        const SemanticDiagnostic *src = &semantic_result.diagnostics[i];
        ApiDiagnostic *dst = &diagnostics[output_index++];
        memset(dst, 0, sizeof(*dst));

        snprintf(dst->code, sizeof(dst->code), "%s", src->code);
        snprintf(dst->message, sizeof(dst->message), "%s", src->message);
        snprintf(dst->suggestion, sizeof(dst->suggestion), "%s", src->suggestion);
        dst->line = src->line;
        dst->column = src->column;
        dst->length = src->length;
        dst->category = DIAGNOSTIC_SEMANTIC;
    }

    sort_diagnostics_by_location(diagnostics, total_count);
    out->diagnostics = diagnostics;
    out->diagnostic_count = total_count;
    out->capacity = total_count;

    for (int i = 0; i < total_count; i++) {
        switch (diagnostics[i].category) {
            case DIAGNOSTIC_LEXICAL:
                out->lexical_error_count++;
                break;
            case DIAGNOSTIC_SYNTAX:
                out->syntax_error_count++;
                break;
            case DIAGNOSTIC_SEMANTIC:
                out->semantic_error_count++;
                break;
        }
    }

    out->is_valid = total_count == 0 ? 1 : 0;

cleanup:
    semantic_result_free(&semantic_result);
    parser_free(&parser);
}

// Flat API: Free parse result memory
void free_parse_result(ParseResult *out) {
    if (!out) return;
    if (out->diagnostics) {
        free(out->diagnostics);
        out->diagnostics = NULL;
    }
    out->is_valid = 0;
    out->diagnostic_count = 0;
    out->capacity = 0;
    out->syntax_error_count = 0;
    out->lexical_error_count = 0;
    out->ast_node_count = 0;
    out->semantic_error_count = 0;
}
