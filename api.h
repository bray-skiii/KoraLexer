#ifndef KORA_API_H
#define KORA_API_H

#ifdef _WIN32
  #ifdef KORA_BUILD_DLL
    #define KORA_API __declspec(dllexport)
  #else
    #define KORA_API
  #endif
#else
  #define KORA_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Token record returned to caller / UI
typedef struct {
    char type_name[32];         // Token display name e.g. "KEYWORD", "INT_LIT"
    char *lexeme;               // Heap-allocated null-terminated copy of lexeme
    int line;                   // 1-based line
    int column;                 // 1-based column
    int length;                 // Token character count
    int is_error;               // 1 if lexical error token, 0 otherwise
    char error_code_str[32];    // e.g. "LEX_ERROR_INVALID_NUMBER"
    char error_message[128];    // Lexical error description
    char error_suggestion[256]; // Lexical correction suggestion
} ApiToken;

typedef struct {
    ApiToken *tokens;
    int count;
    int capacity;
    int lexical_error_count;
} TokenList;

typedef enum {
    DIAGNOSTIC_LEXICAL = 1,
    DIAGNOSTIC_SYNTAX = 2,
    DIAGNOSTIC_SEMANTIC = 3
} DiagnosticCategory;

// Unified lexical, syntax, and semantic diagnostic record.
typedef struct {
    char code[32];
    char message[256];
    char suggestion[256];
    char expected[64];
    char found[64];
    int line;
    int column;
    int length;
    int category;
} ApiDiagnostic;

typedef struct {
    int is_valid;               // 1 if zero errors (both lexical & syntax), 0 otherwise
    ApiDiagnostic *diagnostics;
    int diagnostic_count;
    int capacity;
    int syntax_error_count;
    int lexical_error_count;
    int ast_node_count;
    int semantic_error_count;
} ParseResult;

// Public Flat C API
KORA_API void lex_source(const char *source, TokenList *out);
KORA_API void free_token_list(TokenList *out);

KORA_API void parse_source(const char *source, ParseResult *out);
KORA_API void free_parse_result(ParseResult *out);

#ifdef __cplusplus
}
#endif

#endif // KORA_API_H
