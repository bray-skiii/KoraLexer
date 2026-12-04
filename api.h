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

// Syntax diagnostic record returned to caller / UI
typedef struct {
    char code[32];              // e.g. "SYN001", "LEX001"
    char message[256];          // e.g. "Expected ';' after statement, found 'let'."
    char suggestion[256];       // e.g. "Add ';' at the end of line 4."
    char expected[64];          // e.g. "';'"
    char found[64];             // e.g. "'let'"
    int line;                   // 1-based line number
    int column;                 // 1-based column number
    int length;                 // Span length
    int is_lexical;             // 1 if lexical error forwarded, 0 if syntax error
} SyntaxDiagnostic;

typedef struct {
    int is_valid;               // 1 if zero errors (both lexical & syntax), 0 otherwise
    SyntaxDiagnostic *diagnostics;
    int diagnostic_count;
    int capacity;
    int syntax_error_count;
    int lexical_error_count;
    int ast_node_count;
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
