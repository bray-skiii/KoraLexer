#ifndef PARSER_H
#define PARSER_H

#include "lexer.h"
#include <stddef.h>

// Syntax & Structural Error Classification Codes
typedef enum {
    PARSE_ERROR_NONE = 0,
    PARSE_ERROR_MULTIPLE_STATEMENTS,        // SYN001: Only one statement allowed per line
    PARSE_ERROR_MISSING_RPAREN,             // SYN002: Missing or unmatched ')'
    PARSE_ERROR_MISSING_RBRACKET,           // SYN003: Missing or unmatched ']'
    PARSE_ERROR_MISSING_RBRACE,             // SYN004: Missing or unmatched '}'
    PARSE_ERROR_UNEXPECTED_TOKEN,           // SYN005: Unexpected token / extra token after expression
    PARSE_ERROR_EXPECTED_EXPRESSION,        // SYN006: Expected expression
    PARSE_ERROR_EXPECTED_IDENTIFIER,        // SYN007: Expected identifier
    PARSE_ERROR_INVALID_DECLARATION,        // SYN008: Invalid declaration
    PARSE_ERROR_INVALID_ASSIGNMENT_TARGET,  // SYN009: Invalid assignment target
    PARSE_ERROR_MALFORMED_FUNCTION,         // SYN010: Malformed function or lambda
    PARSE_ERROR_ELSE_WITHOUT_IF,            // SYN011: 'else' without 'if'
    PARSE_ERROR_MISSING_BLOCK_BRACES,       // SYN012: Missing block braces '{'
    PARSE_ERROR_MALFORMED_INTERPOLATION,    // SYN013: Malformed string interpolation
    PARSE_ERROR_UNEXPECTED_EOF_IN_BLOCK,    // SYN014: Unexpected EOF inside unclosed block
    PARSE_ERROR_WRONG_COMMENT_STYLE,        // SYN015: Wrong comment style (// or /* */)
    PARSE_ERROR_COMMENT_HIDES_VALUE,        // SYN016: Value or operand hidden by comment
    PARSE_ERROR_MISSING_OPERAND,            // SYN017: Missing right operand / value
    PARSE_ERROR_INVALID_UNIT,               // SYN018: Invalid/unknown/duplicate interval unit
    PARSE_ERROR_UNEXPECTED_SEMICOLON,       // SYN019: Semicolon outside 'for' header
    PARSE_ERROR_MALFORMED_FOR_HEADER,       // SYN020: Malformed 'for' loop header
    PARSE_ERROR_MISSING_COMMA,              // SYN021: Missing comma separator
    PARSE_ERROR_INVALID_TRY_CATCH,          // SYN022: Malformed try/catch
    PARSE_ERROR_INVALID_MUSIC_CONTEXT,      // SYN023: Invalid music block/setting usage
    PARSE_ERROR_LEXICAL,                    // LEX001: Lexical error forwarded to parser
    PARSE_ERROR_POSSIBLE_KEYWORD_TYPO       // SYN024: Possible misspelled declaration keyword
} SyntaxErrorCode;

// Pratt Precedence Levels (ordered lowest to highest)
typedef enum {
    PREC_NONE = 0,
    PREC_CONDITIONAL,    // if ... else
    PREC_ARROW,          // ->, =>
    PREC_PIPELINE,       // |>
    PREC_LOGICAL_OR,     // ||
    PREC_LOGICAL_AND,    // &&
    PREC_EQUALITY,       // ==, !=
    PREC_RELATIONAL,     // <, <=, >, >=
    PREC_ADDITIVE,       // +, -
    PREC_MULTIPLICATIVE, // *, /, %
    PREC_UNARY,          // unary +, -, !
    PREC_POWER,          // **
    PREC_POSTFIX,        // ., [], (), st, oct
    PREC_PRIMARY
} Precedence;

// AST Node Categories
typedef enum {
    AST_PROGRAM,
    AST_VAR_DECL,
    AST_STRUCT_DECL,
    AST_FUNCTION_DECL,
    AST_VERSE_DECL,
    AST_CLASS_DECL,
    AST_TRACK_DECL,
    AST_BLOCK,
    AST_IF_STMT,
    AST_FOR_STMT,
    AST_WHILE_STMT,
    AST_BREAK_STMT,
    AST_RETURN_STMT,
    AST_TRY_CATCH_STMT,
    AST_THROW_STMT,
    AST_ASSIGN_STMT,
    AST_INCDEC_STMT,
    AST_MUSIC_SETTING,
    AST_MUSIC_ADD,
    AST_SYNCH_STMT,
    AST_EXPR_STMT,
    AST_EMPTY_STMT,
    AST_LITERAL_EXPR,
    AST_IDENTIFIER_EXPR,
    AST_BINARY_EXPR,
    AST_UNARY_EXPR,
    AST_CALL_EXPR,
    AST_INDEX_EXPR,
    AST_MEMBER_EXPR,
    AST_ARRAY_EXPR,
    AST_STRUCT_EXPR,
    AST_OBJECT_EXPR,
    AST_LAMBDA_EXPR,
    AST_PIPELINE_EXPR,
    AST_IF_EXPR
} ASTNodeType;

typedef struct ASTNode ASTNode;

// AST Node Flags
#define AST_FLAG_PURE       (1 << 0)
#define AST_FLAG_CONST      (1 << 1)
#define AST_FLAG_AUTO       (1 << 2)
#define AST_FLAG_TYPE_NODE  (1 << 3)
#define AST_FLAG_NAMED_ARG  (1 << 4)
#define AST_FLAG_RET_TYPE   (1 << 5)
#define AST_FLAG_HAS_TYPE   (1 << 6)
#define AST_FLAG_HAS_INIT   (1 << 7)

struct ASTNode {
    ASTNodeType type;
    int line;
    int column;
    int length;
    int name_length;      // exact identifier length when length holds keyword/op span
    int flags;            // AST_FLAG_* bitmask
    TokenType token_type; // underlying TokenType for literals / operators / types
    int is_numeric;       // 1 if INT_LIT or FLOAT_LIT (for interval unit checking)
    const char *lexeme;
    ASTNode **children;
    int child_count;
    int child_capacity;
    ASTNode *next; // for memory tracking
};

// Parser Diagnostic Record
typedef struct {
    SyntaxErrorCode error_code;
    const char *code_str;      // e.g. "SYN001", "SEM001"
    char message[256];
    char suggestion[256];
    char expected[64];
    char found[64];
    int line;
    int column;
    int length;
    int is_lexical;
} ParserDiagnostic;

// Parser State
typedef struct {
    const char *source;
    Token *tokens;
    int token_count;
    int token_capacity;
    int current_index;

    ParserDiagnostic *diagnostics;
    int diagnostic_count;
    int diagnostic_capacity;

    int panic_mode;
    int last_error_token_index;

    // Delimiter & line-recovery tracking
    int paren_depth;
    int bracket_depth;
    int line_open_parens;
    int line_open_brackets;
    int current_line_num;
    int line_had_lex_error;

    // Context tracking
    int block_depth;
    int in_track;

    ASTNode *ast_head; // Linked list of all allocated AST nodes for easy free
    int ast_node_count;
} Parser;

// Public Parser Functions
void parser_init(Parser *parser);
void parser_free(Parser *parser);

int parser_feed_source(Parser *parser, const char *source);
ASTNode *parser_parse_program(Parser *parser);

// Central Diagnostic Table Lookup
const char *syntax_error_code_string(SyntaxErrorCode code);
const char *syntax_error_message_template(SyntaxErrorCode code);
const char *syntax_error_default_suggestion(SyntaxErrorCode code);

#endif // PARSER_H
