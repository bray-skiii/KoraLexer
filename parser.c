#include "parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Forward declarations
static ASTNode *parse_statement(Parser *parser, int allow_for_header);
static ASTNode *parse_expression(Parser *parser, Precedence precedence);
static ASTNode *parse_block(Parser *parser, const char *context_name, int is_track_body);
static ASTNode *parse_var_decl(Parser *parser, int in_for_header);
static void synchronize_line_or_block(Parser *parser);

// ---------------------------------------------------------------------------
// Central Diagnostic Code & Message Table
// ---------------------------------------------------------------------------

const char *syntax_error_code_string(SyntaxErrorCode code) {
    switch (code) {
        case PARSE_ERROR_NONE: return "NONE";
        case PARSE_ERROR_MULTIPLE_STATEMENTS: return "SYN001";
        case PARSE_ERROR_MISSING_RPAREN: return "SYN002";
        case PARSE_ERROR_MISSING_RBRACKET: return "SYN003";
        case PARSE_ERROR_MISSING_RBRACE: return "SYN004";
        case PARSE_ERROR_UNEXPECTED_TOKEN: return "SYN005";
        case PARSE_ERROR_EXPECTED_EXPRESSION: return "SYN006";
        case PARSE_ERROR_EXPECTED_IDENTIFIER: return "SYN007";
        case PARSE_ERROR_INVALID_DECLARATION: return "SYN008";
        case PARSE_ERROR_INVALID_ASSIGNMENT_TARGET: return "SYN009";
        case PARSE_ERROR_MALFORMED_FUNCTION: return "SYN010";
        case PARSE_ERROR_ELSE_WITHOUT_IF: return "SYN011";
        case PARSE_ERROR_MISSING_BLOCK_BRACES: return "SYN012";
        case PARSE_ERROR_MALFORMED_INTERPOLATION: return "SYN013";
        case PARSE_ERROR_UNEXPECTED_EOF_IN_BLOCK: return "SYN014";
        case PARSE_ERROR_WRONG_COMMENT_STYLE: return "SYN015";
        case PARSE_ERROR_COMMENT_HIDES_VALUE: return "SYN016";
        case PARSE_ERROR_MISSING_OPERAND: return "SYN017";
        case PARSE_ERROR_INVALID_UNIT: return "SYN018";
        case PARSE_ERROR_UNEXPECTED_SEMICOLON: return "SYN019";
        case PARSE_ERROR_MALFORMED_FOR_HEADER: return "SYN020";
        case PARSE_ERROR_MISSING_COMMA: return "SYN021";
        case PARSE_ERROR_INVALID_TRY_CATCH: return "SYN022";
        case PARSE_ERROR_INVALID_MUSIC_CONTEXT: return "SYN023";
        case PARSE_ERROR_LEXICAL: return "LEX001";
        case PARSE_ERROR_POSSIBLE_KEYWORD_TYPO: return "SYN024";
        default: return "SYN999";
    }
}

const char *syntax_error_message_template(SyntaxErrorCode code) {
    switch (code) {
        case PARSE_ERROR_MULTIPLE_STATEMENTS:
            return "Only one statement is allowed per line.";
        case PARSE_ERROR_MISSING_RPAREN:
            return "Expected ')' to close opening '(', found '%s'.";
        case PARSE_ERROR_MISSING_RBRACKET:
            return "Expected ']' to close opening '[', found '%s'.";
        case PARSE_ERROR_MISSING_RBRACE:
            return "Expected '}' to close block, found '%s'.";
        case PARSE_ERROR_UNEXPECTED_TOKEN:
            return "Unexpected '%s' after expression.";
        case PARSE_ERROR_EXPECTED_EXPRESSION:
            return "Expected expression, found '%s'.";
        case PARSE_ERROR_EXPECTED_IDENTIFIER:
            return "Expected identifier, found '%s'.";
        case PARSE_ERROR_INVALID_DECLARATION:
            return "Invalid variable or type declaration near '%s'.";
        case PARSE_ERROR_INVALID_ASSIGNMENT_TARGET:
            return "Invalid assignment target '%s'.";
        case PARSE_ERROR_MALFORMED_FUNCTION:
            return "Malformed function declaration or lambda near '%s'.";
        case PARSE_ERROR_ELSE_WITHOUT_IF:
            return "'else' without matching 'if' statement.";
        case PARSE_ERROR_MISSING_BLOCK_BRACES:
            return "Expected '{' to start block, found '%s'.";
        case PARSE_ERROR_MALFORMED_INTERPOLATION:
            return "Malformed string interpolation; expected '}', found '%s'.";
        case PARSE_ERROR_UNEXPECTED_EOF_IN_BLOCK:
            return "Unexpected end of file inside unclosed block.";
        case PARSE_ERROR_WRONG_COMMENT_STYLE:
            return "Wrong comment style '%s'.";
        case PARSE_ERROR_COMMENT_HIDES_VALUE:
            return "Missing value after '%s' (commented out).";
        case PARSE_ERROR_MISSING_OPERAND:
            return "Missing right operand after '%s'.";
        case PARSE_ERROR_INVALID_UNIT:
            return "Unknown or invalid interval unit '%s'.";
        case PARSE_ERROR_UNEXPECTED_SEMICOLON:
            return "Unexpected ';' — Kora statements are separated by newlines, not semicolons.";
        case PARSE_ERROR_MALFORMED_FOR_HEADER:
            return "Malformed 'for' loop header near '%s'.";
        case PARSE_ERROR_MISSING_COMMA:
            return "Expected ',' before '%s'.";
        case PARSE_ERROR_INVALID_TRY_CATCH:
            return "Malformed try/catch statement near '%s'.";
        case PARSE_ERROR_INVALID_MUSIC_CONTEXT:
            return "Invalid music construct near '%s'.";
        case PARSE_ERROR_LEXICAL:
            return "%s";
        case PARSE_ERROR_POSSIBLE_KEYWORD_TYPO:
            return "Possible misspelled variable-declaration keyword '%s'.";
        default:
            return "Syntax error near '%s'.";
    }
}

const char *syntax_error_default_suggestion(SyntaxErrorCode code) {
    switch (code) {
        case PARSE_ERROR_MULTIPLE_STATEMENTS:
            return "Put each statement on its own line.";
        case PARSE_ERROR_MISSING_RPAREN:
            return "Add ')' to match the opening parenthesis.";
        case PARSE_ERROR_MISSING_RBRACKET:
            return "Add ']' to match the opening bracket.";
        case PARSE_ERROR_MISSING_RBRACE:
            return "Add '}' to close the block.";
        case PARSE_ERROR_UNEXPECTED_TOKEN:
            return "Remove it, add a missing operator, or move it to a new line.";
        case PARSE_ERROR_EXPECTED_EXPRESSION:
            return "Provide a valid expression value or identifier.";
        case PARSE_ERROR_EXPECTED_IDENTIFIER:
            return "Provide a valid identifier name starting with a letter or underscore.";
        case PARSE_ERROR_INVALID_DECLARATION:
            return "Check declaration format (e.g. 'let name: Type = value' or 'const NAME = value').";
        case PARSE_ERROR_INVALID_ASSIGNMENT_TARGET:
            return "The left-hand side of assignment must be a variable, member, or array element.";
        case PARSE_ERROR_MALFORMED_FUNCTION:
            return "Ensure function signature has '(params)' followed by optional '-> Type' and block '{ ... }'.";
        case PARSE_ERROR_ELSE_WITHOUT_IF:
            return "Ensure 'else' immediately follows the closing brace '}' of an 'if' block.";
        case PARSE_ERROR_MISSING_BLOCK_BRACES:
            return "Enclose the body in curly braces '{ ... }'.";
        case PARSE_ERROR_MALFORMED_INTERPOLATION:
            return "Close the interpolation expression with '}'.";
        case PARSE_ERROR_UNEXPECTED_EOF_IN_BLOCK:
            return "Add '}' before end of file to close the open block.";
        case PARSE_ERROR_WRONG_COMMENT_STYLE:
            return "Use '~~' for line comments and '~* ... *~' for block comments.";
        case PARSE_ERROR_COMMENT_HIDES_VALUE:
            return "Provide a value before the comment or remove the comment.";
        case PARSE_ERROR_MISSING_OPERAND:
            return "Provide a right-hand operand expression.";
        case PARSE_ERROR_INVALID_UNIT:
            return "Use a valid Kora interval unit: 'st' (semitone) or 'oct' (octave).";
        case PARSE_ERROR_UNEXPECTED_SEMICOLON:
            return "Remove ';'.";
        case PARSE_ERROR_MALFORMED_FOR_HEADER:
            return "Use the form: for (let i = 0; i < n; i++) { ... }.";
        case PARSE_ERROR_MISSING_COMMA:
            return "Insert ',' to separate the items.";
        case PARSE_ERROR_INVALID_TRY_CATCH:
            return "Use the form: try { ... } catch (err) { ... }.";
        case PARSE_ERROR_INVALID_MUSIC_CONTEXT:
            return "Check the music directive placement and syntax.";
        case PARSE_ERROR_LEXICAL:
            return "Correct the lexical error as suggested.";
        case PARSE_ERROR_POSSIBLE_KEYWORD_TYPO:
            return "Check whether this should be 'let', 'const', or 'auto'.";
        default:
            return "Review the syntax around this location.";
    }
}

// ---------------------------------------------------------------------------
// AST Memory Allocation Helpers
// ---------------------------------------------------------------------------

static ASTNode *create_ast_node(Parser *parser, ASTNodeType type, int line, int col, int len, const char *lexeme) {
    ASTNode *node = (ASTNode *)calloc(1, sizeof(ASTNode));
    if (!node) return NULL;
    node->type = type;
    node->line = line;
    node->column = col;
    node->length = len;
    node->lexeme = lexeme;

    node->next = parser->ast_head;
    parser->ast_head = node;
    parser->ast_node_count++;
    return node;
}

static void ast_add_child(ASTNode *parent, ASTNode *child) {
    if (!parent || !child) return;
    if (parent->child_count >= parent->child_capacity) {
        int new_cap = (parent->child_capacity == 0) ? 4 : parent->child_capacity * 2;
        ASTNode **new_arr = (ASTNode **)realloc(parent->children, sizeof(ASTNode *) * new_cap);
        if (!new_arr) return;
        parent->children = new_arr;
        parent->child_capacity = new_cap;
    }
    parent->children[parent->child_count++] = child;
}

// ---------------------------------------------------------------------------
// Diagnostic Emission
// ---------------------------------------------------------------------------

static void emit_diagnostic(Parser *parser, SyntaxErrorCode code, int line, int col, int len,
                            const char *expected, const char *found,
                            const char *custom_msg, const char *custom_sugg, int is_lexical) {
    if (!is_lexical && parser->panic_mode && parser->last_error_token_index == parser->current_index) {
        return;
    }

    if (parser->diagnostic_count >= parser->diagnostic_capacity) {
        int new_cap = (parser->diagnostic_capacity == 0) ? 16 : parser->diagnostic_capacity * 2;
        ParserDiagnostic *new_arr = (ParserDiagnostic *)realloc(parser->diagnostics, sizeof(ParserDiagnostic) * new_cap);
        if (!new_arr) return;
        parser->diagnostics = new_arr;
        parser->diagnostic_capacity = new_cap;
    }

    ParserDiagnostic *diag = &parser->diagnostics[parser->diagnostic_count++];
    diag->error_code = code;
    diag->code_str = syntax_error_code_string(code);
    diag->line = (line > 0) ? line : 1;
    diag->column = (col > 0) ? col : 1;
    diag->length = (len > 0) ? len : 1;
    diag->is_lexical = is_lexical;

    if (expected) {
        snprintf(diag->expected, sizeof(diag->expected), "%s", expected);
    } else {
        diag->expected[0] = '\0';
    }

    if (found) {
        snprintf(diag->found, sizeof(diag->found), "%s", found);
    } else {
        diag->found[0] = '\0';
    }

    if (custom_msg) {
        snprintf(diag->message, sizeof(diag->message), "%s", custom_msg);
    } else {
        snprintf(diag->message, sizeof(diag->message), syntax_error_message_template(code), found ? found : "");
    }

    if (custom_sugg) {
        snprintf(diag->suggestion, sizeof(diag->suggestion), "%s", custom_sugg);
    } else {
        snprintf(diag->suggestion, sizeof(diag->suggestion), "%s", syntax_error_default_suggestion(code));
    }

    if (!is_lexical) {
        parser->panic_mode = 1;
        parser->last_error_token_index = parser->current_index;
    }
}

// ---------------------------------------------------------------------------
// Token Stream & Grouping-Aware Newline Helpers
// ---------------------------------------------------------------------------

static Token make_eof_token(Parser *parser) {
    Token eof_tok = {0};
    eof_tok.type = TOKEN_EOF;
    eof_tok.lexeme = "";
    eof_tok.length = 0;
    if (parser->token_count > 0) {
        Token last = parser->tokens[parser->token_count - 1];
        eof_tok.line = last.line;
        eof_tok.column = last.column + last.length;
    } else {
        eof_tok.line = 1;
        eof_tok.column = 1;
    }
    return eof_tok;
}

static int is_grouped(Parser *parser) {
    return (parser->paren_depth > 0 || parser->bracket_depth > 0);
}

static Token raw_peek_at(Parser *parser, int idx) {
    if (idx < 0 || idx >= parser->token_count) {
        return make_eof_token(parser);
    }
    return parser->tokens[idx];
}

static Token peek(Parser *parser) {
    int idx = parser->current_index;
    if (is_grouped(parser)) {
        while (idx < parser->token_count && parser->tokens[idx].type == TOKEN_NEWLINE) {
            idx++;
        }
    }
    return raw_peek_at(parser, idx);
}

static Token peek_at(Parser *parser, int offset) {
    int idx = parser->current_index;
    int grouped = is_grouped(parser);
    int count = 0;
    while (idx < parser->token_count) {
        if (grouped && parser->tokens[idx].type == TOKEN_NEWLINE) {
            idx++;
            continue;
        }
        if (count == offset) {
            return parser->tokens[idx];
        }
        count++;
        idx++;
    }
    return make_eof_token(parser);
}

static Token peek_non_newline(Parser *parser, int offset) {
    int idx = parser->current_index;
    int count = 0;
    while (idx < parser->token_count) {
        if (parser->tokens[idx].type == TOKEN_NEWLINE) {
            idx++;
            continue;
        }
        if (count == offset) {
            return parser->tokens[idx];
        }
        count++;
        idx++;
    }
    return make_eof_token(parser);
}

static Token previous(Parser *parser) {
    if (parser->current_index > 0) {
        return parser->tokens[parser->current_index - 1];
    }
    Token dummy = {0};
    dummy.type = TOKEN_EOF;
    dummy.lexeme = "";
    dummy.line = 1;
    dummy.column = 1;
    return dummy;
}

static int is_at_end(Parser *parser) {
    return peek(parser).type == TOKEN_EOF;
}

static Token advance(Parser *parser) {
    if (is_grouped(parser)) {
        while (parser->current_index < parser->token_count &&
               parser->tokens[parser->current_index].type == TOKEN_NEWLINE) {
            parser->current_index++;
        }
    }

    Token tok = raw_peek_at(parser, parser->current_index);
    if (tok.type != TOKEN_EOF && parser->current_index < parser->token_count) {
        parser->current_index++;
    }

    if (tok.line != parser->current_line_num) {
        parser->current_line_num = tok.line;
        parser->line_open_parens = 0;
        parser->line_open_brackets = 0;
    }

    if (tok.type == TOKEN_LEFT_PAREN) {
        parser->paren_depth++;
        parser->line_open_parens++;
    } else if (tok.type == TOKEN_RIGHT_PAREN) {
        if (parser->paren_depth > 0) parser->paren_depth--;
        if (parser->line_open_parens > 0) parser->line_open_parens--;
    } else if (tok.type == TOKEN_LEFT_BRACKET) {
        parser->bracket_depth++;
        parser->line_open_brackets++;
    } else if (tok.type == TOKEN_RIGHT_BRACKET) {
        if (parser->bracket_depth > 0) parser->bracket_depth--;
        if (parser->line_open_brackets > 0) parser->line_open_brackets--;
    } else if (tok.type == TOKEN_NEWLINE) {
        parser->line_open_parens = 0;
        parser->line_open_brackets = 0;
    }

    return tok;
}

static int check(Parser *parser, TokenType type) {
    if (is_at_end(parser)) return type == TOKEN_EOF;
    return peek(parser).type == type;
}

static int match(Parser *parser, TokenType type) {
    if (check(parser, type)) {
        advance(parser);
        return 1;
    }
    return 0;
}

static void skip_newlines(Parser *parser) {
    while (raw_peek_at(parser, parser->current_index).type == TOKEN_NEWLINE) {
        advance(parser);
    }
}

static void copy_lexeme_token(Token tok, char *buffer, size_t buf_size) {
    size_t len = (size_t)tok.length;
    if (len >= buf_size) len = buf_size - 1;
    if (tok.lexeme && len > 0) {
        memcpy(buffer, tok.lexeme, len);
    }
    buffer[len] = '\0';
}

static int token_lexeme_equals(Token tok, const char *str) {
    size_t len = strlen(str);
    return ((size_t)tok.length == len && memcmp(tok.lexeme, str, len) == 0);
}

static void format_token_display(Token tok, char *buf, size_t size) {
    if (tok.type == TOKEN_NEWLINE) {
        snprintf(buf, size, "end of line");
    } else if (tok.type == TOKEN_EOF) {
        snprintf(buf, size, "end of file");
    } else {
        copy_lexeme_token(tok, buf, size);
        if (buf[0] == '\0') {
            snprintf(buf, size, "%s", token_type_name(tok.type));
        }
    }
}

static void skip_to_next_line(Parser *parser) {
    Token first = raw_peek_at(parser, parser->current_index);
    int target_line = first.line;
    while (1) {
        Token t = raw_peek_at(parser, parser->current_index);
        if (t.type == TOKEN_EOF || t.type == TOKEN_RIGHT_BRACE) {
            break;
        }
        if (t.line > target_line) {
            break;
        }
        if (t.type == TOKEN_NEWLINE) {
            advance(parser);
            break;
        }
        advance(parser);
    }
}

static void handle_lexical_error_recovery(Parser *parser) {
    parser->paren_depth -= parser->line_open_parens;
    if (parser->paren_depth < 0) parser->paren_depth = 0;
    parser->bracket_depth -= parser->line_open_brackets;
    if (parser->bracket_depth < 0) parser->bracket_depth = 0;
    parser->line_open_parens = 0;
    parser->line_open_brackets = 0;

    skip_to_next_line(parser);
    parser->line_had_lex_error = 1;
    parser->panic_mode = 0;
}

// ---------------------------------------------------------------------------
// Comment & Wrong-Comment-Style Helpers
// ---------------------------------------------------------------------------

static int is_adjacent_tokens(Token a, Token b) {
    return (a.line == b.line && a.column + a.length == b.column);
}

static int is_wrong_line_comment(Parser *parser) {
    Token a = peek(parser);
    Token b = peek_at(parser, 1);
    return (a.type == TOKEN_DIVIDE && b.type == TOKEN_DIVIDE && is_adjacent_tokens(a, b));
}

static int is_wrong_block_comment(Parser *parser) {
    Token a = peek(parser);
    Token b = peek_at(parser, 1);
    return (a.type == TOKEN_DIVIDE && b.type == TOKEN_MULTIPLY && is_adjacent_tokens(a, b));
}

static void consume_wrong_comment_style(Parser *parser) {
    Token first = peek(parser);
    if (is_wrong_line_comment(parser)) {
        emit_diagnostic(parser, PARSE_ERROR_WRONG_COMMENT_STYLE, first.line, first.column, 2,
                        "'~~'", "//",
                        "Wrong comment style '//'; Kora uses '~~' for line comments.",
                        "Replace '//' with '~~'.", 0);
        skip_to_next_line(parser);
        parser->panic_mode = 0;
        return;
    }
    if (is_wrong_block_comment(parser)) {
        emit_diagnostic(parser, PARSE_ERROR_WRONG_COMMENT_STYLE, first.line, first.column, 2,
                        "'~* ... *~'", "/*",
                        "Wrong comment style '/* ... */'; Kora uses '~* ... *~' for block comments.",
                        "Replace '/* ... */' with '~* ... *~'.", 0);
        advance(parser); // '/'
        advance(parser); // '*'
        while (!is_at_end(parser)) {
            Token t1 = raw_peek_at(parser, parser->current_index);
            if (t1.type == TOKEN_EOF) break;
            if (t1.type == TOKEN_MULTIPLY) {
                Token t2 = raw_peek_at(parser, parser->current_index + 1);
                if (t2.type == TOKEN_DIVIDE && is_adjacent_tokens(t1, t2)) {
                    advance(parser); // '*'
                    advance(parser); // '/'
                    break;
                }
            }
            advance(parser);
        }
        parser->panic_mode = 0;
    }
}

// Check whether source between op end and next token/EOL contains a Kora comment
// Returns: 0 = none, 1 = line comment '~~', 2 = block comment '~*'
static int check_comment_between(const char *start_ptr, const char *end_ptr) {
    if (!start_ptr) return 0;
    const char *p = start_ptr;
    while (*p != '\0' && *p != '\n' && *p != '\r' && (!end_ptr || p < end_ptr)) {
        if (p[0] == '~' && p[1] == '~') return 1;
        if (p[0] == '~' && p[1] == '*') return 2;
        p++;
    }
    return 0;
}

static void emit_missing_operand_error(Parser *parser, Token op, const char *role_desc) {
    char op_buf[32];
    copy_lexeme_token(op, op_buf, sizeof(op_buf));

    Token next = peek(parser);
    const char *end_ptr = (next.lexeme && next.lexeme >= op.lexeme) ? next.lexeme : NULL;
    int comment_kind = check_comment_between(op.lexeme + op.length, end_ptr);

    char msg[256];
    char sugg[256];

    if (comment_kind == 1) {
        snprintf(msg, sizeof(msg), "Missing %s after '%s' (commented out by '~~').", role_desc, op_buf);
        snprintf(sugg, sizeof(sugg), "Provide a value before '~~' or remove the comment.");
        emit_diagnostic(parser, PARSE_ERROR_COMMENT_HIDES_VALUE, op.line, op.column, op.length,
                        role_desc, op_buf, msg, sugg, 0);
    } else if (comment_kind == 2) {
        snprintf(msg, sizeof(msg), "Missing %s after '%s' (hidden inside '~* ... *~' comment).", role_desc, op_buf);
        snprintf(sugg, sizeof(sugg), "Provide an expression after '%s' or move the comment.", op_buf);
        emit_diagnostic(parser, PARSE_ERROR_COMMENT_HIDES_VALUE, op.line, op.column, op.length,
                        role_desc, op_buf, msg, sugg, 0);
    } else {
        snprintf(msg, sizeof(msg), "Missing %s after '%s'.", role_desc, op_buf);
        snprintf(sugg, sizeof(sugg), "Provide an expression after '%s'.", op_buf);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_OPERAND, op.line, op.column, op.length,
                        role_desc, op_buf, msg, sugg, 0);
    }
}

// ---------------------------------------------------------------------------
// Statement Starters & Consume Helpers
// ---------------------------------------------------------------------------

static int is_statement_starter(Token tok) {
    if (tok.type == TOKEN_KEYWORD) {
        if (token_lexeme_equals(tok, "let") ||
            token_lexeme_equals(tok, "const") ||
            token_lexeme_equals(tok, "auto") ||
            token_lexeme_equals(tok, "class") ||
            token_lexeme_equals(tok, "struct") ||
            token_lexeme_equals(tok, "track") ||
            token_lexeme_equals(tok, "verse") ||
            token_lexeme_equals(tok, "function") ||
            token_lexeme_equals(tok, "fn") ||
            token_lexeme_equals(tok, "pure") ||
            token_lexeme_equals(tok, "return") ||
            token_lexeme_equals(tok, "tempo") ||
            token_lexeme_equals(tok, "volume") ||
            token_lexeme_equals(tok, "beat") ||
            token_lexeme_equals(tok, "add") ||
            token_lexeme_equals(tok, "synch") ||
            token_lexeme_equals(tok, "if") ||
            token_lexeme_equals(tok, "for") ||
            token_lexeme_equals(tok, "while") ||
            token_lexeme_equals(tok, "break") ||
            token_lexeme_equals(tok, "try") ||
            token_lexeme_equals(tok, "throw")) {
            return 1;
        }
    }
    if (tok.type == TOKEN_TYPE) {
        return 1;
    }
    return 0;
}

static Token consume(Parser *parser, TokenType type, SyntaxErrorCode error_code, const char *expected_desc) {
    if (check(parser, type)) {
        return advance(parser);
    }

    Token current = peek(parser);

    // If a lexical error already broke this line, don't pile on missing delimiter errors
    if (parser->line_had_lex_error &&
        (type == TOKEN_RIGHT_PAREN || type == TOKEN_RIGHT_BRACKET)) {
        if (type == TOKEN_RIGHT_PAREN && parser->paren_depth > 0) parser->paren_depth--;
        if (type == TOKEN_RIGHT_BRACKET && parser->bracket_depth > 0) parser->bracket_depth--;
        return current;
    }

    if (current.type == TOKEN_ERROR) {
        handle_lexical_error_recovery(parser);
        if (type == TOKEN_RIGHT_PAREN && parser->paren_depth > 0) parser->paren_depth--;
        if (type == TOKEN_RIGHT_BRACKET && parser->bracket_depth > 0) parser->bracket_depth--;
        return current;
    }

    char found_buf[64];
    format_token_display(current, found_buf, sizeof(found_buf));

    char msg[256];
    char sugg[256];
    int err_line = current.line;
    int err_col = current.column;
    int err_len = current.length;

    if (error_code == PARSE_ERROR_MISSING_RPAREN) {
        Token prev = previous(parser);
        if (current.type == TOKEN_RIGHT_BRACE || current.type == TOKEN_EOF || current.line > prev.line) {
            err_line = prev.line;
            err_col = prev.column + prev.length;
            err_len = 1;
        }
        snprintf(msg, sizeof(msg), "Expected ')' after %s, found '%s'.", expected_desc, found_buf);
        snprintf(sugg, sizeof(sugg), "Add ')' to close the opening '('.");
        if (parser->paren_depth > 0) parser->paren_depth--;
        if (parser->line_open_parens > 0) parser->line_open_parens--;
    } else if (error_code == PARSE_ERROR_MISSING_RBRACKET) {
        Token prev = previous(parser);
        if (current.type == TOKEN_RIGHT_BRACE || current.type == TOKEN_EOF || current.line > prev.line) {
            err_line = prev.line;
            err_col = prev.column + prev.length;
            err_len = 1;
        }
        snprintf(msg, sizeof(msg), "Expected ']' after %s, found '%s'.", expected_desc, found_buf);
        snprintf(sugg, sizeof(sugg), "Add ']' to close the opening '['.");
        if (parser->bracket_depth > 0) parser->bracket_depth--;
        if (parser->line_open_brackets > 0) parser->line_open_brackets--;
    } else if (error_code == PARSE_ERROR_MISSING_RBRACE) {
        snprintf(msg, sizeof(msg), "Expected '}' to close %s, found '%s'.", expected_desc, found_buf);
        snprintf(sugg, sizeof(sugg), "Add '}' to close the open block.");
    } else if (error_code == PARSE_ERROR_MISSING_BLOCK_BRACES) {
        snprintf(msg, sizeof(msg), "Expected '{' to start block for %s, found '%s'.", expected_desc, found_buf);
        snprintf(sugg, sizeof(sugg), "Enclose the body in curly braces '{ ... }'.");
    } else {
        snprintf(msg, sizeof(msg), "Expected %s, found '%s'.", expected_desc, found_buf);
        snprintf(sugg, sizeof(sugg), "%s", syntax_error_default_suggestion(error_code));
    }

    emit_diagnostic(parser, error_code, err_line, err_col, err_len,
                    expected_desc, found_buf, msg, sugg, 0);

    // Do not swallow '=', ',', '=>', braces, newlines, or statement starters when recovering
    if (!is_at_end(parser) &&
        current.type != TOKEN_ASSIGN &&
        current.type != TOKEN_COMMA &&
        current.type != TOKEN_LAMBDA_ARROW &&
        current.type != TOKEN_RIGHT_BRACE &&
        current.type != TOKEN_LEFT_BRACE &&
        current.type != TOKEN_NEWLINE &&
        !is_statement_starter(current)) {
        advance(parser);
    }
    return current;
}

static void synchronize_line_or_block(Parser *parser) {
    parser->panic_mode = 0;

    while (!is_at_end(parser)) {
        Token cur = raw_peek_at(parser, parser->current_index);
        if (cur.type == TOKEN_NEWLINE) {
            advance(parser);
            return;
        }
        if (cur.type == TOKEN_RIGHT_BRACE) {
            return;
        }
        if (cur.type == TOKEN_ERROR) {
            handle_lexical_error_recovery(parser);
            return;
        }
        advance(parser);
    }
}

// ---------------------------------------------------------------------------
// Interval Unit Close-Match Suggestion Helper (Bug 4.4)
// ---------------------------------------------------------------------------

static int str_eq_len(const char *a, int a_len, const char *b) {
    size_t b_len = strlen(b);
    return ((size_t)a_len == b_len && memcmp(a, b, b_len) == 0);
}

static int edit_distance_small(const char *a, int alen, const char *b, int blen) {
    int dp[16][16];
    if (alen > 15 || blen > 15) return 99;
    for (int i = 0; i <= alen; i++) dp[i][0] = i;
    for (int j = 0; j <= blen; j++) dp[0][j] = j;
    for (int i = 1; i <= alen; i++) {
        for (int j = 1; j <= blen; j++) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int del = dp[i - 1][j] + 1;
            int ins = dp[i][j - 1] + 1;
            int sub = dp[i - 1][j - 1] + cost;
            int m = (del < ins) ? del : ins;
            dp[i][j] = (sub < m) ? sub : m;
        }
    }
    return dp[alen][blen];
}

static int suggest_kora_unit(const char *lex, int len, const char **unit_out, const char **name_out) {
    if (!lex || len <= 0) return 0;

    // Close matches for 'st' (semitone)
    if (str_eq_len(lex, len, "s") || str_eq_len(lex, len, "ts") ||
        str_eq_len(lex, len, "semi") || str_eq_len(lex, len, "semitone") ||
        str_eq_len(lex, len, "semitones") || str_eq_len(lex, len, "sem") ||
        str_eq_len(lex, len, "semit")) {
        *unit_out = "st";
        *name_out = "semitone";
        return 1;
    }

    // Close matches for 'oct' (octave)
    if (str_eq_len(lex, len, "oc") || str_eq_len(lex, len, "ot") ||
        str_eq_len(lex, len, "ct") || str_eq_len(lex, len, "octa") ||
        str_eq_len(lex, len, "octav") || str_eq_len(lex, len, "octave") ||
        str_eq_len(lex, len, "octaves") || str_eq_len(lex, len, "o")) {
        *unit_out = "oct";
        *name_out = "octave";
        return 1;
    }

    // Edit distance 1 for short 2-3 char typos like 'sz', 'otc'
    if (len == 2 && edit_distance_small(lex, len, "st", 2) == 1) {
        *unit_out = "st";
        *name_out = "semitone";
        return 1;
    }
    if (len >= 2 && len <= 4 && edit_distance_small(lex, len, "oct", 3) == 1) {
        *unit_out = "oct";
        *name_out = "octave";
        return 1;
    }

    return 0;
}

static int detect_variable_keyword_typo(Parser *parser) {
    static const char *keywords[] = {"let", "const", "auto"};
    Token current = peek(parser);
    Token name = peek_at(parser, 1);
    Token separator = peek_at(parser, 2);

    if (current.type != TOKEN_IDENTIFIER ||
        name.type != TOKEN_IDENTIFIER ||
        (separator.type != TOKEN_ASSIGN && separator.type != TOKEN_COLON) ||
        current.line != name.line ||
        current.line != separator.line ||
        !current.lexeme ||
        current.length <= 0) {
        return 0;
    }

    const char *match = NULL;
    int match_count = 0;
    for (size_t i = 0; i < sizeof(keywords) / sizeof(keywords[0]); i++) {
        int distance = edit_distance_small(current.lexeme, current.length,
                                           keywords[i], (int)strlen(keywords[i]));
        if (distance == 1) {
            match = keywords[i];
            match_count++;
        }
    }
    if (match_count != 1) {
        return 0;
    }

    char misspelled[64];
    char message[256];
    char suggestion[256];
    copy_lexeme_token(current, misspelled, sizeof(misspelled));
    snprintf(message, sizeof(message),
             "Possible misspelled keyword '%s'. Did you mean '%s'?",
             misspelled, match);
    snprintf(suggestion, sizeof(suggestion),
             "Replace '%s' with '%s'.", misspelled, match);
    emit_diagnostic(parser, PARSE_ERROR_POSSIBLE_KEYWORD_TYPO,
                    current.line, current.column, current.length,
                    match, misspelled, message, suggestion, 0);
    skip_to_next_line(parser);
    return 1;
}

// ---------------------------------------------------------------------------
// Statement Line Termination & Trailing Token Check
// ---------------------------------------------------------------------------

static int looks_like_second_statement(Parser *parser) {
    Token cur = peek(parser);
    if (is_statement_starter(cur)) return 1;
    if (cur.type == TOKEN_KEYWORD && token_lexeme_equals(cur, "else")) return 1;
    if (cur.type == TOKEN_KEYWORD && token_lexeme_equals(cur, "catch")) return 1;
    if (cur.type == TOKEN_IDENTIFIER) {
        Token next = peek_at(parser, 1);
        if (next.type == TOKEN_ASSIGN || next.type == TOKEN_PLUS_ASSIGN ||
            next.type == TOKEN_MINUS_ASSIGN || next.type == TOKEN_MULTIPLY_ASSIGN ||
            next.type == TOKEN_DIVIDE_ASSIGN || next.type == TOKEN_MODULO_ASSIGN ||
            next.type == TOKEN_INCREMENT || next.type == TOKEN_DECREMENT ||
            next.type == TOKEN_LEFT_PAREN || next.type == TOKEN_DOT ||
            next.type == TOKEN_LEFT_BRACKET) {
            return 1;
        }
    }
    return 0;
}

static void finish_statement(Parser *parser, int allow_semicolon_stop) {
    if (parser->line_had_lex_error || parser->panic_mode) {
        if (!allow_semicolon_stop) {
            Token cur_raw = raw_peek_at(parser, parser->current_index);
            Token prev = previous(parser);
            if (cur_raw.line <= prev.line) {
                skip_to_next_line(parser);
            }
            parser->panic_mode = 0;
        }
        return;
    }

    Token next = peek(parser);

    if (next.type == TOKEN_NEWLINE) {
        advance(parser);
        return;
    }
    if (next.type == TOKEN_EOF || next.type == TOKEN_RIGHT_BRACE) {
        return;
    }
    if (allow_semicolon_stop && next.type == TOKEN_SEMICOLON) {
        return;
    }
    if (next.type == TOKEN_ERROR) {
        handle_lexical_error_recovery(parser);
        return;
    }
    if (is_wrong_line_comment(parser) || is_wrong_block_comment(parser)) {
        consume_wrong_comment_style(parser);
        return;
    }

    char found_buf[64];
    format_token_display(next, found_buf, sizeof(found_buf));

    if (next.type == TOKEN_SEMICOLON) {
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_SEMICOLON, next.line, next.column, next.length,
                        "end of line", ";",
                        "Unexpected ';' — Kora statements are separated by newlines, not semicolons.",
                        "Remove ';'.", 0);
        advance(parser);
        // If another statement follows on the same line after ';', report or skip cleanly
        Token after = peek(parser);
        if (after.type == TOKEN_NEWLINE) {
            advance(parser);
        } else if (after.type != TOKEN_EOF && after.type != TOKEN_RIGHT_BRACE) {
            skip_to_next_line(parser);
        }
        return;
    }

    if (next.type == TOKEN_RIGHT_PAREN) {
        emit_diagnostic(parser, PARSE_ERROR_MISSING_RPAREN, next.line, next.column, next.length,
                        "end of line", ")",
                        "Unmatched ')' — no matching opening '('.",
                        "Remove the extra ')' or add a matching '('.", 0);
        skip_to_next_line(parser);
        return;
    }

    if (next.type == TOKEN_RIGHT_BRACKET) {
        emit_diagnostic(parser, PARSE_ERROR_MISSING_RBRACKET, next.line, next.column, next.length,
                        "end of line", "]",
                        "Unmatched ']' — no matching opening '['.",
                        "Remove the extra ']' or add a matching '['.", 0);
        skip_to_next_line(parser);
        return;
    }

    if (next.type == TOKEN_KEYWORD && token_lexeme_equals(next, "else")) {
        emit_diagnostic(parser, PARSE_ERROR_ELSE_WITHOUT_IF, next.line, next.column, next.length,
                        NULL, "else", NULL, NULL, 0);
        skip_to_next_line(parser);
        return;
    }

    if (next.type == TOKEN_INCREMENT || next.type == TOKEN_DECREMENT) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Unexpected '%s' after statement.", found_buf);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, next.line, next.column, next.length,
                        "end of line", found_buf, msg,
                        "Remove the extra increment/decrement operator.", 0);
        skip_to_next_line(parser);
        return;
    }

    if (looks_like_second_statement(parser)) {
        emit_diagnostic(parser, PARSE_ERROR_MULTIPLE_STATEMENTS, next.line, next.column, next.length,
                        "new line", found_buf,
                        "Only one statement is allowed per line.",
                        "Put each statement on its own line.", 0);
        skip_to_next_line(parser);
        return;
    }

    // Extra trailing token after a complete expression/statement (e.g., const MAX = 127 ajdb)
    {
        char msg[256];
        snprintf(msg, sizeof(msg), "Unexpected '%s' after expression.", found_buf);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, next.line, next.column, next.length,
                        "end of line", found_buf, msg,
                        "Remove it, add a missing operator, or move it to a new line.", 0);
        skip_to_next_line(parser);
    }
}

// ---------------------------------------------------------------------------
// Pratt Precedence Lookup (Expressions ONLY - assignments & ++/-- are statements)
// ---------------------------------------------------------------------------

static Precedence get_infix_precedence(TokenType type) {
    switch (type) {
        case TOKEN_RETURN_ARROW:
        case TOKEN_LAMBDA_ARROW:
            return PREC_ARROW;

        case TOKEN_PIPELINE:
            return PREC_PIPELINE;

        case TOKEN_OR:
            return PREC_LOGICAL_OR;

        case TOKEN_AND:
            return PREC_LOGICAL_AND;

        case TOKEN_EQUAL:
        case TOKEN_NOT_EQUAL:
            return PREC_EQUALITY;

        case TOKEN_LESS_THAN:
        case TOKEN_LESS_EQUAL:
        case TOKEN_GREATER_THAN:
        case TOKEN_GREATER_EQUAL:
            return PREC_RELATIONAL;

        case TOKEN_PLUS:
        case TOKEN_MINUS:
            return PREC_ADDITIVE;

        case TOKEN_MULTIPLY:
        case TOKEN_DIVIDE:
        case TOKEN_MODULO:
            return PREC_MULTIPLICATIVE;

        case TOKEN_POWER:
            return PREC_POWER;

        case TOKEN_DOT:
        case TOKEN_LEFT_BRACKET:
        case TOKEN_LEFT_PAREN:
        case TOKEN_INTERVAL_UNIT:
            return PREC_POSTFIX;

        default:
            return PREC_NONE;
    }
}

static int is_binary_operator_token(TokenType t) {
    switch (t) {
        case TOKEN_PLUS:
        case TOKEN_MINUS:
        case TOKEN_MULTIPLY:
        case TOKEN_DIVIDE:
        case TOKEN_MODULO:
        case TOKEN_POWER:
        case TOKEN_EQUAL:
        case TOKEN_NOT_EQUAL:
        case TOKEN_LESS_THAN:
        case TOKEN_LESS_EQUAL:
        case TOKEN_GREATER_THAN:
        case TOKEN_GREATER_EQUAL:
        case TOKEN_AND:
        case TOKEN_OR:
        case TOKEN_PIPELINE:
            return 1;
        default:
            return 0;
    }
}

static int is_assign_op_token(TokenType t) {
    return (t == TOKEN_ASSIGN || t == TOKEN_PLUS_ASSIGN ||
            t == TOKEN_MINUS_ASSIGN || t == TOKEN_MULTIPLY_ASSIGN ||
            t == TOKEN_DIVIDE_ASSIGN || t == TOKEN_MODULO_ASSIGN);
}

static int is_missing_operand_boundary(Token tok) {
    return (tok.type == TOKEN_NEWLINE || tok.type == TOKEN_EOF ||
            tok.type == TOKEN_RIGHT_BRACE || tok.type == TOKEN_RIGHT_PAREN ||
            tok.type == TOKEN_RIGHT_BRACKET || tok.type == TOKEN_COMMA ||
            tok.type == TOKEN_SEMICOLON);
}

// ---------------------------------------------------------------------------
// Type Parsing
// ---------------------------------------------------------------------------

static int starts_type(Parser *parser) {
    Token cur = peek(parser);
    if (cur.type == TOKEN_TYPE || cur.type == TOKEN_LEFT_BRACKET) return 1;
    if (cur.type == TOKEN_KEYWORD &&
        (token_lexeme_equals(cur, "function") || token_lexeme_equals(cur, "fn"))) {
        return 1;
    }
    return 0;
}

static ASTNode *parse_type(Parser *parser) {
    Token current = peek(parser);

    if (current.type == TOKEN_TYPE || current.type == TOKEN_IDENTIFIER) {
        advance(parser);
        ASTNode *t = create_ast_node(parser, AST_LITERAL_EXPR, current.line, current.column, current.length, current.lexeme);
        t->flags |= AST_FLAG_TYPE_NODE;
        t->token_type = current.type;
        t->name_length = current.length;
        return t;
    }

    // Array type: [Type]
    if (match(parser, TOKEN_LEFT_BRACKET)) {
        Token lbr = previous(parser);
        if (check(parser, TOKEN_RIGHT_BRACKET)) {
            Token rbr = advance(parser);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, lbr.line, lbr.column, 2,
                            "element type", "[]",
                            "Empty array type '[]' is invalid; an element type is required.",
                            "Specify an element type inside brackets, e.g. '[int]'.", 0);
            (void)rbr;
            return create_ast_node(parser, AST_ARRAY_EXPR, lbr.line, lbr.column, 2, "[]");
        }
        ASTNode *inner = parse_type(parser);
        consume(parser, TOKEN_RIGHT_BRACKET, PARSE_ERROR_MISSING_RBRACKET, "list type");
        ASTNode *arr_type = create_ast_node(parser, AST_ARRAY_EXPR, current.line, current.column, 2, "[]");
        arr_type->flags |= AST_FLAG_TYPE_NODE;
        ast_add_child(arr_type, inner);
        return arr_type;
    }

    // Function type: function(Type, ...) -> ReturnType
    if (current.type == TOKEN_KEYWORD && (token_lexeme_equals(current, "function") || token_lexeme_equals(current, "fn"))) {
        advance(parser);
        consume(parser, TOKEN_LEFT_PAREN, PARSE_ERROR_MALFORMED_FUNCTION, "'(' in function type");
        ASTNode *fn_type = create_ast_node(parser, AST_FUNCTION_DECL, current.line, current.column, current.length, "function_type");
        fn_type->flags |= AST_FLAG_TYPE_NODE;
        while (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser) && !check(parser, TOKEN_NEWLINE)) {
            // Check for named parameter inside function type: function(x: int) -> int
            if (check(parser, TOKEN_IDENTIFIER) && peek_at(parser, 1).type == TOKEN_COLON) {
                Token pname = advance(parser);
                advance(parser); // ':'
                char pbuf[64];
                copy_lexeme_token(pname, pbuf, sizeof(pbuf));
                char msg[256];
                char sugg[256];
                snprintf(msg, sizeof(msg), "Function type annotations take parameter types only, not parameter names like '%s:'.", pbuf);
                snprintf(sugg, sizeof(sugg), "Remove '%s:' and list only the parameter type.", pbuf);
                emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, pname.line, pname.column, pname.length + 1,
                                "type only", pbuf, msg, sugg, 0);
                ast_add_child(fn_type, parse_type(parser));
            } else {
                ast_add_child(fn_type, parse_type(parser));
            }
            if (!match(parser, TOKEN_COMMA)) break;
        }
        consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "function type parameter list");
        if (match(parser, TOKEN_RETURN_ARROW)) {
            ASTNode *rt = parse_type(parser);
            if (rt) rt->flags |= AST_FLAG_RET_TYPE;
            ast_add_child(fn_type, rt);
        }
        return fn_type;
    }

    char found_buf[64];
    format_token_display(current, found_buf, sizeof(found_buf));
    char msg[256];
    snprintf(msg, sizeof(msg), "Expected type name, found '%s'.", found_buf);
    emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, current.line, current.column, current.length,
                    "type", found_buf, msg,
                    "Provide a valid type (e.g. int, float, boolean, String, pitch, interval, [Type]).", 0);
    return NULL;
}

// ---------------------------------------------------------------------------
// String & Interpolation Parsing
// ---------------------------------------------------------------------------

static ASTNode *parse_string_literal(Parser *parser) {
    Token start_tok = advance(parser); // TOKEN_STRING_START
    ASTNode *str_node = create_ast_node(parser, AST_LITERAL_EXPR, start_tok.line, start_tok.column, start_tok.length, "string");

    while (!check(parser, TOKEN_STRING_END) && !is_at_end(parser)) {
        Token cur = peek(parser);
        if (cur.type == TOKEN_NEWLINE) {
            // Physical newline ends an unterminated string (lexical error was already recorded)
            break;
        }
        if (cur.type == TOKEN_ERROR) {
            // Lexical error inside string (unterminated string, invalid escape, etc.)
            handle_lexical_error_recovery(parser);
            return str_node;
        }
        if (match(parser, TOKEN_STRING_TEXT)) {
            Token text_tok = previous(parser);
            ASTNode *part = create_ast_node(parser, AST_LITERAL_EXPR, text_tok.line, text_tok.column, text_tok.length, text_tok.lexeme);
            part->token_type = TOKEN_STRING_TEXT;
            ast_add_child(str_node, part);
        } else if (match(parser, TOKEN_INTERPOLATION_START)) {
            Token interp_start = previous(parser);
            ASTNode *expr = parse_expression(parser, PREC_NONE);
            if (parser->line_had_lex_error) {
                return str_node;
            }
            if (!match(parser, TOKEN_INTERPOLATION_END)) {
                Token after = peek(parser);
                if (after.type == TOKEN_ERROR) {
                    handle_lexical_error_recovery(parser);
                    return str_node;
                }
                char found_buf[64];
                format_token_display(after, found_buf, sizeof(found_buf));
                char msg[256];
                char sugg[256];
                snprintf(msg, sizeof(msg), "Malformed string interpolation; expected '}', found '%s'.", found_buf);
                snprintf(sugg, sizeof(sugg), "Add '}' on line %d to close the interpolation.", interp_start.line);
                emit_diagnostic(parser, PARSE_ERROR_MALFORMED_INTERPOLATION, after.line, after.column, after.length,
                                "'}'", found_buf, msg, sugg, 0);
                if (after.type != TOKEN_STRING_END && after.type != TOKEN_NEWLINE && after.type != TOKEN_EOF) {
                    advance(parser);
                }
            }
            ast_add_child(str_node, expr);
        } else {
            Token unexpected = advance(parser);
            char found_buf[64];
            format_token_display(unexpected, found_buf, sizeof(found_buf));
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, unexpected.line, unexpected.column, unexpected.length,
                            "string content", found_buf, NULL, NULL, 0);
        }
    }

    if (check(parser, TOKEN_STRING_END)) {
        advance(parser);
    } else if (!parser->line_had_lex_error && is_at_end(parser)) {
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_INTERPOLATION, start_tok.line, start_tok.column, 1,
                        "'\"'", "EOF", "Unterminated string literal.", "Add '\"' to close the string.", 0);
    }

    return str_node;
}

// ---------------------------------------------------------------------------
// Call Arguments, Struct Literals, Lambdas
// ---------------------------------------------------------------------------

static void parse_argument_list(Parser *parser, ASTNode *call_node) {
    if (check(parser, TOKEN_RIGHT_PAREN)) return;

    while (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser)) {
        Token cur = peek(parser);
        if (cur.type == TOKEN_ERROR) {
            handle_lexical_error_recovery(parser);
            return;
        }
        if (cur.type == TOKEN_COMMA) {
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, cur.line, cur.column, cur.length,
                            "argument", ",", "Unexpected ',' (missing argument).",
                            "Remove the extra ',' or provide an argument before it.", 0);
            advance(parser);
            continue;
        }
        if (cur.type == TOKEN_ASSIGN) {
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, cur.line, cur.column, cur.length,
                            "argument name", "=", "Missing parameter name before '=' in named argument.",
                            "Provide a parameter name before '=' or remove '='.", 0);
            advance(parser);
            parse_expression(parser, PREC_NONE);
        } else if ((cur.type == TOKEN_IDENTIFIER || cur.type == TOKEN_KEYWORD || cur.type == TOKEN_TYPE) &&
                   peek_at(parser, 1).type == TOKEN_ASSIGN) {
            Token name_tok = advance(parser);
            Token eq_tok = advance(parser); // '='
            Token val_tok = peek(parser);
            if (is_missing_operand_boundary(val_tok)) {
                emit_missing_operand_error(parser, eq_tok, "argument value");
            } else {
                ASTNode *val = NULL;
                if (starts_type(parser)) {
                    val = parse_type(parser);
                } else {
                    val = parse_expression(parser, PREC_NONE);
                }
                ASTNode *named_arg = create_ast_node(parser, AST_EXPR_STMT, name_tok.line, name_tok.column, name_tok.length, name_tok.lexeme);
                named_arg->flags |= AST_FLAG_NAMED_ARG;
                named_arg->name_length = name_tok.length;
                ast_add_child(named_arg, val);
                ast_add_child(call_node, named_arg);
            }
        } else if (starts_type(parser) &&
                   !(cur.type == TOKEN_KEYWORD && (token_lexeme_equals(cur, "function") || token_lexeme_equals(cur, "fn")) &&
                     peek_at(parser, 1).type == TOKEN_LEFT_PAREN && peek_at(parser, 2).type == TOKEN_IDENTIFIER)) {
            // Bare type argument like convert(value=3.5, int) or convert([int])
            // Note: lambda arguments like fn(x) => x + 1 have identifier param, handled below
            if (cur.type == TOKEN_TYPE) {
                ASTNode *t_node = parse_type(parser);
                ast_add_child(call_node, t_node);
            } else {
                ASTNode *expr = parse_expression(parser, PREC_NONE);
                ast_add_child(call_node, expr);
            }
        } else {
            ASTNode *expr = parse_expression(parser, PREC_NONE);
            ast_add_child(call_node, expr);
        }

        if (parser->line_had_lex_error) return;

        if (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser)) {
            Token raw_nxt = raw_peek_at(parser, parser->current_index);
            if (raw_nxt.type == TOKEN_NEWLINE) {
                Token after_nl = peek(parser);
                if (after_nl.type != TOKEN_RIGHT_PAREN && after_nl.type != TOKEN_COMMA) {
                    // Unclosed '(' at end of line; do not swallow next line's statement
                    break;
                }
            }
        }

        if (match(parser, TOKEN_COMMA)) {
            if (check(parser, TOKEN_RIGHT_PAREN)) {
                continue;
            }
        } else if (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser)) {
            Token nxt = peek(parser);
            if (nxt.type == TOKEN_RIGHT_BRACE ||
                (nxt.type == TOKEN_KEYWORD && !token_lexeme_equals(nxt, "function") && !token_lexeme_equals(nxt, "fn"))) {
                break; // Missing ')' will be reported by caller
            }
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected ',' or ')' between arguments, found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MISSING_COMMA, nxt.line, nxt.column, nxt.length,
                            "','", fbuf, msg, "Add ',' between arguments.", 0);
            while (!check(parser, TOKEN_COMMA) && !check(parser, TOKEN_RIGHT_PAREN) &&
                   !is_at_end(parser) && !check(parser, TOKEN_RIGHT_BRACE)) {
                advance(parser);
            }
            match(parser, TOKEN_COMMA);
        } else {
            break;
        }
    }
}

static ASTNode *parse_struct_literal(Parser *parser, Token id_tok) {
    Token lbrace = consume(parser, TOKEN_LEFT_BRACE, PARSE_ERROR_MISSING_BLOCK_BRACES, "'{'");
    ASTNode *struct_node = create_ast_node(parser, AST_STRUCT_EXPR, id_tok.line, id_tok.column, id_tok.length, id_tok.lexeme);

    skip_newlines(parser);
    while (!check(parser, TOKEN_RIGHT_BRACE) && !is_at_end(parser)) {
        Token field_name = peek(parser);
        if (field_name.type == TOKEN_IDENTIFIER || field_name.type == TOKEN_KEYWORD || field_name.type == TOKEN_TYPE) {
            advance(parser);
        } else {
            field_name = consume(parser, TOKEN_IDENTIFIER, PARSE_ERROR_EXPECTED_IDENTIFIER, "field name");
            break;
        }

        char fname_buf[64];
        copy_lexeme_token(field_name, fname_buf, sizeof(fname_buf));

        if (match(parser, TOKEN_ASSIGN)) {
            Token eq_tok = previous(parser);
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, eq_tok.line, eq_tok.column, eq_tok.length,
                            "':'", "=", "Use ':' instead of '=' in struct literal.",
                            "Replace '=' with ':' (e.g. name: value).", 0);
        } else if (!match(parser, TOKEN_COLON)) {
            Token nxt = peek(parser);
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected ':' after field name '%s', found '%s'.", fname_buf, fbuf);
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, nxt.line, nxt.column, nxt.length,
                            "':'", fbuf, msg, "Insert ':' between field name and value.", 0);
            if (nxt.type == TOKEN_RIGHT_BRACE) break;
        }

        skip_newlines(parser);
        Token val_tok = peek(parser);
        if (val_tok.type == TOKEN_RIGHT_BRACE || val_tok.type == TOKEN_COMMA || val_tok.type == TOKEN_EOF) {
            char fbuf[64];
            format_token_display(val_tok, fbuf, sizeof(fbuf));
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, val_tok.line, val_tok.column, val_tok.length,
                            "field value", fbuf, "Missing field value after ':'.",
                            "Provide a value expression for this field.", 0);
        } else {
            ASTNode *field_val = parse_expression(parser, PREC_NONE);
            ASTNode *field_node = create_ast_node(parser, AST_EXPR_STMT, field_name.line, field_name.column, field_name.length, field_name.lexeme);
            ast_add_child(field_node, field_val);
            ast_add_child(struct_node, field_node);
        }

        Token after_val = peek(parser);
        if (after_val.type == TOKEN_NEWLINE && lbrace.line == field_name.line &&
            parser->block_depth > 0 && peek_non_newline(parser, 0).type == TOKEN_RIGHT_BRACE &&
            peek_non_newline(parser, 1).type == TOKEN_EOF) {
            // '}' on next line closes the enclosing block, so this struct literal is unclosed
            Token prev = previous(parser);
            emit_diagnostic(parser, PARSE_ERROR_MISSING_RBRACE, prev.line, prev.column + prev.length, 1,
                            "'}'", "end of line", "Unclosed struct literal, expected '}'.",
                            "Add '}' to close the struct literal.", 0);
            skip_newlines(parser);
            return struct_node;
        }

        skip_newlines(parser);
        if (match(parser, TOKEN_COMMA)) {
            skip_newlines(parser);
            continue;
        }
        if (check(parser, TOKEN_RIGHT_BRACE)) {
            break;
        }
        Token nxt = peek(parser);
        if (nxt.type == TOKEN_EOF) break;
        if ((nxt.type == TOKEN_IDENTIFIER || nxt.type == TOKEN_KEYWORD || nxt.type == TOKEN_TYPE) &&
            (peek_at(parser, 1).type == TOKEN_COLON || peek_at(parser, 1).type == TOKEN_ASSIGN)) {
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected ',' between fields before '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MISSING_COMMA, nxt.line, nxt.column, nxt.length,
                            "','", fbuf, msg, "Add ',' to separate struct fields.", 0);
            continue;
        }
        break;
    }

    skip_newlines(parser);
    if (is_at_end(parser)) {
        Token last = previous(parser);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_RBRACE, last.line, last.column + last.length, 1,
                        "'}'", "EOF", "Unclosed struct literal, expected '}'.",
                        "Add '}' to close the struct literal.", 0);
    } else {
        consume(parser, TOKEN_RIGHT_BRACE, PARSE_ERROR_MISSING_RBRACE, "struct literal");
    }
    return struct_node;
}

static ASTNode *parse_lambda(Parser *parser, Token fn_tok) {
    consume(parser, TOKEN_LEFT_PAREN, PARSE_ERROR_MALFORMED_FUNCTION, "'(' for lambda parameter list");
    ASTNode *lambda = create_ast_node(parser, AST_LAMBDA_EXPR, fn_tok.line, fn_tok.column, fn_tok.length, "lambda");

    while (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser)) {
        if (!check(parser, TOKEN_IDENTIFIER)) {
            Token cur = peek(parser);
            char found_buf[64];
            format_token_display(cur, found_buf, sizeof(found_buf));
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, cur.line, cur.column, cur.length,
                            "parameter name", found_buf, NULL, NULL, 0);
            break;
        }
        Token param_name = advance(parser);
        ASTNode *param = create_ast_node(parser, AST_IDENTIFIER_EXPR, param_name.line, param_name.column, param_name.length, param_name.lexeme);
        if (match(parser, TOKEN_COLON)) {
            ast_add_child(param, parse_type(parser));
        }
        ast_add_child(lambda, param);
        if (!match(parser, TOKEN_COMMA)) break;
    }
    consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "lambda parameter list");

    if (match(parser, TOKEN_RETURN_ARROW)) {
        Token after_arrow = peek(parser);
        if (after_arrow.type == TOKEN_NEWLINE || after_arrow.type == TOKEN_EOF || after_arrow.type == TOKEN_LEFT_BRACE) {
            char fbuf[64];
            format_token_display(after_arrow, fbuf, sizeof(fbuf));
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, after_arrow.line, after_arrow.column, after_arrow.length,
                            "return type", fbuf, "Missing return type after '->'.",
                            "Provide a return type after '->' or remove '->'.", 0);
        } else {
            ASTNode *ret_t = parse_type(parser);
            if (ret_t) ret_t->flags |= AST_FLAG_RET_TYPE;
            ast_add_child(lambda, ret_t);
            // If user wrote `function(x) -> x` (used -> instead of => for lambda body)
            if (!check(parser, TOKEN_LAMBDA_ARROW) && !check(parser, TOKEN_LEFT_BRACE)) {
                Token arrow_err = peek(parser);
                char fbuf[64];
                format_token_display(arrow_err, fbuf, sizeof(fbuf));
                emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, after_arrow.line, after_arrow.column, after_arrow.length,
                                "'=>' or '{'", fbuf,
                                "Lambda expression body must use '=>' (or '{ ... }'), not '->'.",
                                "Replace '->' with '=>' for a single-expression lambda, or add '{ ... }'.", 0);
                return lambda;
            }
        }
    }

    if (match(parser, TOKEN_LAMBDA_ARROW)) {
        Token arrow_tok = previous(parser);
        if (is_missing_operand_boundary(peek(parser))) {
            emit_missing_operand_error(parser, arrow_tok, "lambda body expression");
            return lambda;
        }
        ASTNode *body = parse_expression(parser, PREC_NONE);
        ast_add_child(lambda, body);
    } else if (check(parser, TOKEN_LEFT_BRACE)) {
        ASTNode *body = parse_block(parser, "lambda body", 0);
        ast_add_child(lambda, body);
    } else {
        Token cur = peek(parser);
        char found_buf[64];
        format_token_display(cur, found_buf, sizeof(found_buf));
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, cur.line, cur.column, cur.length,
                        "'=>' or '{'", found_buf, "Expected '=>' or '{' for lambda body.",
                        "Provide '=> expr' or '{ statements }' for the lambda body.", 0);
    }

    return lambda;
}

// ---------------------------------------------------------------------------
// Pratt Expression Parser: Prefix (NUD) & Infix (LED)
// ---------------------------------------------------------------------------

static ASTNode *parse_prefix(Parser *parser) {
    Token current = peek(parser);

    // Handle lexical error in expression position
    if (current.type == TOKEN_ERROR) {
        handle_lexical_error_recovery(parser);
        return NULL;
    }

    // Wrong comment style inside expression
    if (is_wrong_line_comment(parser) || is_wrong_block_comment(parser)) {
        consume_wrong_comment_style(parser);
        return NULL;
    }

    // Literals
    if (match(parser, TOKEN_INTEGER) || match(parser, TOKEN_FLOAT)) {
        Token tok = previous(parser);
        ASTNode *lit = create_ast_node(parser, AST_LITERAL_EXPR, tok.line, tok.column, tok.length, tok.lexeme);
        lit->is_numeric = 1;
        lit->token_type = tok.type;
        return lit;
    }

    if (match(parser, TOKEN_BOOLEAN) || match(parser, TOKEN_CHAR) || match(parser, TOKEN_PITCH)) {
        Token tok = previous(parser);
        ASTNode *lit = create_ast_node(parser, AST_LITERAL_EXPR, tok.line, tok.column, tok.length, tok.lexeme);
        lit->token_type = tok.type;
        return lit;
    }

    // Unit without a number (e.g., let s = st)
    if (current.type == TOKEN_INTERVAL_UNIT) {
        advance(parser);
        char ubuf[32];
        copy_lexeme_token(current, ubuf, sizeof(ubuf));
        char msg[256];
        char sugg[256];
        snprintf(msg, sizeof(msg), "Interval unit '%s' requires a preceding number.", ubuf);
        snprintf(sugg, sizeof(sugg), "Provide a number before '%s', e.g. '1 %s'.", ubuf, ubuf);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_UNIT, current.line, current.column, current.length,
                        "number", ubuf, msg, sugg, 0);
        return NULL;
    }

    // Keyword "current"
    if (current.type == TOKEN_KEYWORD && token_lexeme_equals(current, "current")) {
        advance(parser);
        return create_ast_node(parser, AST_IDENTIFIER_EXPR, current.line, current.column, current.length, current.lexeme);
    }

    // String Literal & Interpolation
    if (check(parser, TOKEN_STRING_START)) {
        return parse_string_literal(parser);
    }

    // Array Literal: [ expr, ... ]
    if (match(parser, TOKEN_LEFT_BRACKET)) {
        Token lbracket = previous(parser);
        ASTNode *arr = create_ast_node(parser, AST_ARRAY_EXPR, lbracket.line, lbracket.column, lbracket.length, "[]");
        while (!check(parser, TOKEN_RIGHT_BRACKET) && !is_at_end(parser)) {
            Token elem_cur = peek(parser);
            if (elem_cur.type == TOKEN_ERROR) {
                handle_lexical_error_recovery(parser);
                return arr;
            }
            if (elem_cur.type == TOKEN_COMMA) {
                emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, elem_cur.line, elem_cur.column, elem_cur.length,
                                "array element", ",", "Unexpected ',' in array literal.",
                                "Remove the extra ',' or provide an element before it.", 0);
                advance(parser);
                continue;
            }
            ASTNode *elem = parse_expression(parser, PREC_NONE);
            if (elem) ast_add_child(arr, elem);
            if (parser->line_had_lex_error) return arr;

            if (match(parser, TOKEN_COMMA)) {
                continue;
            }
            if (check(parser, TOKEN_RIGHT_BRACKET)) {
                break;
            }
            Token nxt = peek(parser);
            if (nxt.type == TOKEN_RIGHT_BRACE || is_statement_starter(nxt)) {
                break; // Unclosed '[' will be reported below
            }
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected ',' or ']' in array literal, found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MISSING_COMMA, nxt.line, nxt.column, nxt.length,
                            "','", fbuf, msg, "Add ',' between array elements.", 0);
            while (!check(parser, TOKEN_COMMA) && !check(parser, TOKEN_RIGHT_BRACKET) &&
                   !is_at_end(parser) && !check(parser, TOKEN_RIGHT_BRACE)) {
                advance(parser);
            }
            match(parser, TOKEN_COMMA);
        }
        consume(parser, TOKEN_RIGHT_BRACKET, PARSE_ERROR_MISSING_RBRACKET, "array literal");
        return arr;
    }

    // Grouping: ( expr )
    if (match(parser, TOKEN_LEFT_PAREN)) {
        ASTNode *expr = parse_expression(parser, PREC_NONE);
        if (!parser->line_had_lex_error) {
            consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "expression grouping");
        } else if (parser->paren_depth > 0) {
            parser->paren_depth--;
        }
        return expr;
    }

    // Prefix Unary Operators: +, -, !
    if (match(parser, TOKEN_PLUS) || match(parser, TOKEN_MINUS) || match(parser, TOKEN_NOT)) {
        Token op = previous(parser);
        if (is_missing_operand_boundary(peek(parser))) {
            emit_missing_operand_error(parser, op, "operand");
            return NULL;
        }
        ASTNode *operand = parse_expression(parser, PREC_UNARY);
        ASTNode *unary = create_ast_node(parser, AST_UNARY_EXPR, op.line, op.column, op.length, op.lexeme);
        ast_add_child(unary, operand);
        return unary;
    }

    // Keyword "new": Object instantiation: new ClassName(args)
    if (current.type == TOKEN_KEYWORD && token_lexeme_equals(current, "new")) {
        Token new_tok = advance(parser);
        Token cls_tok = peek(parser);
        if (cls_tok.type != TOKEN_IDENTIFIER) {
            char fbuf[64];
            format_token_display(cls_tok, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected class name after 'new', found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, cls_tok.line, cls_tok.column, cls_tok.length,
                            "class name", fbuf, msg, "Write 'new ClassName(...)'.", 0);
            return NULL;
        }
        advance(parser); // class name

        if (!match(parser, TOKEN_LEFT_PAREN)) {
            Token nxt = peek(parser);
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            char cname[64];
            copy_lexeme_token(cls_tok, cname, sizeof(cname));
            char msg[256];
            char sugg[256];
            snprintf(msg, sizeof(msg), "Expected '(' after class name '%s' in 'new' expression, found '%s'.", cname, fbuf);
            snprintf(sugg, sizeof(sugg), "Add '()' after '%s', e.g. 'new %s()'.", cname, cname);
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, nxt.line, nxt.column, nxt.length,
                            "'('", fbuf, msg, sugg, 0);
            return create_ast_node(parser, AST_OBJECT_EXPR, new_tok.line, new_tok.column, new_tok.length, cls_tok.lexeme);
        }

        ASTNode *obj_node = create_ast_node(parser, AST_OBJECT_EXPR, new_tok.line, new_tok.column, new_tok.length, cls_tok.lexeme);
        obj_node->name_length = cls_tok.length;
        parse_argument_list(parser, obj_node);
        if (!parser->line_had_lex_error) {
            consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "constructor argument list");
        } else if (parser->paren_depth > 0) {
            parser->paren_depth--;
        }
        return obj_node;
    }

    // Lambda expressions starting with function / fn
    if (current.type == TOKEN_KEYWORD && (token_lexeme_equals(current, "function") || token_lexeme_equals(current, "fn"))) {
        Token fn_tok = advance(parser);
        return parse_lambda(parser, fn_tok);
    }

    // Inline if-expression: if (cond) expr else expr
    if (current.type == TOKEN_KEYWORD && token_lexeme_equals(current, "if")) {
        Token if_tok = advance(parser);
        if (!match(parser, TOKEN_LEFT_PAREN)) {
            Token nxt = peek(parser);
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, nxt.line, nxt.column, nxt.length,
                            "'('", fbuf, "Expected '(' after 'if'.",
                            "Wrap the condition in parentheses: if (condition) expr else expr.", 0);
            return NULL;
        }
        ASTNode *cond = parse_expression(parser, PREC_NONE);
        if (!cond) return NULL;
        consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "condition expression");

        Token then_tok = peek(parser);
        if (then_tok.type == TOKEN_KEYWORD && token_lexeme_equals(then_tok, "else")) {
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, then_tok.line, then_tok.column, then_tok.length,
                            "then-expression", "else",
                            "Missing value before 'else'.",
                            "Provide an expression between ')' and 'else'.", 0);
            return NULL;
        }
        ASTNode *then_branch = parse_expression(parser, PREC_NONE);
        if (!then_branch) return NULL;

        Token else_tok = peek(parser);
        if (!(else_tok.type == TOKEN_KEYWORD && token_lexeme_equals(else_tok, "else"))) {
            char fbuf[64];
            format_token_display(else_tok, fbuf, sizeof(fbuf));
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, else_tok.line, else_tok.column, else_tok.length,
                            "'else'", fbuf, "Inline 'if' requires an 'else' branch.",
                            "Add 'else <value>' after the then-expression.", 0);
            return NULL;
        }
        advance(parser); // consume 'else'

        ASTNode *else_branch = parse_expression(parser, PREC_NONE);
        if (!else_branch) return NULL;

        ASTNode *if_node = create_ast_node(parser, AST_IF_EXPR, if_tok.line, if_tok.column, if_tok.length, "if_expr");
        ast_add_child(if_node, cond);
        ast_add_child(if_node, then_branch);
        ast_add_child(if_node, else_branch);
        return if_node;
    }

    // Missing left stage before '|>'
    if (current.type == TOKEN_PIPELINE) {
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, current.line, current.column, current.length,
                        "left stage", "|>", "Missing left stage before '|>'.",
                        "Provide an expression before '|>'.", 0);
        return NULL;
    }

    // Identifier or Struct Literal
    if (match(parser, TOKEN_IDENTIFIER)) {
        Token id_tok = previous(parser);
        if (check(parser, TOKEN_LEFT_BRACE)) {
            Token next1 = peek_non_newline(parser, 1);
            Token next2 = peek_non_newline(parser, 2);
            int is_field = (next1.type == TOKEN_IDENTIFIER || next1.type == TOKEN_KEYWORD || next1.type == TOKEN_TYPE);
            if ((is_field && (next2.type == TOKEN_COLON || next2.type == TOKEN_ASSIGN)) ||
                next1.type == TOKEN_RIGHT_BRACE ||
                (next1.type == TOKEN_IDENTIFIER && next2.type != TOKEN_ASSIGN && next2.type != TOKEN_LEFT_PAREN)) {
                return parse_struct_literal(parser, id_tok);
            }
        }
        return create_ast_node(parser, AST_IDENTIFIER_EXPR, id_tok.line, id_tok.column, id_tok.length, id_tok.lexeme);
    }

    // Unexpected Token / Missing Expression
    char found_buf[64];
    format_token_display(current, found_buf, sizeof(found_buf));
    emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, current.line, current.column, current.length,
                    "expression", found_buf, NULL, NULL, 0);
    return NULL;
}

static ASTNode *parse_infix(Parser *parser, ASTNode *left, Precedence prec) {
    (void)prec;
    Token op = advance(parser);

    // Postfix Member Access: left . field
    if (op.type == TOKEN_DOT) {
        Token field = peek(parser);
        if (field.type == TOKEN_IDENTIFIER || field.type == TOKEN_KEYWORD || field.type == TOKEN_TYPE) {
            advance(parser);
        } else if (field.type == TOKEN_DOT) {
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, field.line, field.column, field.length,
                            "member name", "..", "Extra '.' (double dot).",
                            "Remove the extra '.' and keep a single '.'.", 0);
            advance(parser); // consume extra '.'
            Token after_dot = peek(parser);
            if (after_dot.type == TOKEN_IDENTIFIER || after_dot.type == TOKEN_KEYWORD || after_dot.type == TOKEN_TYPE) {
                field = advance(parser);
                ASTNode *member = create_ast_node(parser, AST_MEMBER_EXPR, op.line, op.column, op.length, field.lexeme);
                member->name_length = field.length;
                ast_add_child(member, left);
                return member;
            }
            return left;
        } else {
            char fbuf[64];
            format_token_display(field, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected member name after '.', found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, field.line, field.column, field.length,
                            "member name", fbuf, msg,
                            "Provide a valid field or method name after '.'.", 0);
            skip_to_next_line(parser);
            return left;
        }
        ASTNode *member = create_ast_node(parser, AST_MEMBER_EXPR, op.line, op.column, op.length, field.lexeme);
        member->name_length = field.length;
        ast_add_child(member, left);
        return member;
    }

    // Postfix Indexing: left [ index ]
    if (op.type == TOKEN_LEFT_BRACKET) {
        if (check(parser, TOKEN_RIGHT_BRACKET)) {
            Token rbr = advance(parser);
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, rbr.line, rbr.column, rbr.length,
                            "index expression", "]", "Empty index '[]' requires an index expression.",
                            "Provide an index expression inside '[ ... ]'.", 0);
            return create_ast_node(parser, AST_INDEX_EXPR, op.line, op.column, op.length, "[]");
        }
        ASTNode *index = parse_expression(parser, PREC_NONE);
        if (!index || parser->panic_mode) {
            if (parser->bracket_depth > 0) parser->bracket_depth--;
            if (parser->line_open_brackets > 0) parser->line_open_brackets--;
            return left;
        }
        if (!parser->line_had_lex_error) {
            consume(parser, TOKEN_RIGHT_BRACKET, PARSE_ERROR_MISSING_RBRACKET, "array index");
        } else if (parser->bracket_depth > 0) {
            parser->bracket_depth--;
        }
        ASTNode *idx_node = create_ast_node(parser, AST_INDEX_EXPR, op.line, op.column, op.length, "[]");
        ast_add_child(idx_node, left);
        ast_add_child(idx_node, index);
        return idx_node;
    }

    // Postfix Function / Method Call: left ( args )
    if (op.type == TOKEN_LEFT_PAREN) {
        ASTNode *call = create_ast_node(parser, AST_CALL_EXPR, op.line, op.column, op.length, "call");
        ast_add_child(call, left);
        parse_argument_list(parser, call);
        if (!parser->line_had_lex_error) {
            consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "call argument list");
        } else if (parser->paren_depth > 0) {
            parser->paren_depth--;
        }
        return call;
    }

    // Postfix Interval Unit: left st, left oct
    if (op.type == TOKEN_INTERVAL_UNIT) {
        // Check for duplicate interval unit like `2 st oct`
        if (peek(parser).type == TOKEN_INTERVAL_UNIT) {
            Token dup = advance(parser);
            char u1[32], u2[32], msg[256], sugg[256];
            copy_lexeme_token(op, u1, sizeof(u1));
            copy_lexeme_token(dup, u2, sizeof(u2));
            snprintf(msg, sizeof(msg), "Duplicate interval unit '%s' after '%s'.", u2, u1);
            snprintf(sugg, sizeof(sugg), "Remove the extra interval unit '%s'.", u2);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_UNIT, dup.line, dup.column, dup.length,
                            "end of interval", u2, msg, sugg, 0);
        }
        ASTNode *unit_node = create_ast_node(parser, AST_LITERAL_EXPR, op.line, op.column, op.length, op.lexeme);
        unit_node->token_type = op.type;
        ast_add_child(unit_node, left);
        return unit_node;
    }

    // Binary / Power / Pipeline Operators
    Token next_tok = peek(parser);

    // Check wrong comment style right after binary operator (e.g. 1 + // x)
    if (is_wrong_line_comment(parser) || is_wrong_block_comment(parser)) {
        consume_wrong_comment_style(parser);
        return left;
    }

    // Check missing right operand (EOL, EOF, }, ), ], ,, ;)
    if (is_missing_operand_boundary(next_tok)) {
        emit_missing_operand_error(parser, op, "right operand");
        return left;
    }

    // Check lexical error as right operand
    if (next_tok.type == TOKEN_ERROR) {
        handle_lexical_error_recovery(parser);
        return left;
    }

    // Check adjacent binary operators (e.g. `2 * * 3`, `a && || b`, `a < = b`, `0 |> |> 1`)
    if (is_binary_operator_token(next_tok.type) &&
        next_tok.type != TOKEN_PLUS && next_tok.type != TOKEN_MINUS) {
        char op_buf[32], nxt_buf[32], msg[256], sugg[256];
        copy_lexeme_token(op, op_buf, sizeof(op_buf));
        copy_lexeme_token(next_tok, nxt_buf, sizeof(nxt_buf));
        if (op.type == TOKEN_MULTIPLY && next_tok.type == TOKEN_MULTIPLY) {
            snprintf(msg, sizeof(msg), "Unexpected '*' after '*' (spaced exponentiation).");
            snprintf(sugg, sizeof(sugg), "Write '**' without a space for exponentiation, or provide an operand.");
        } else {
            snprintf(msg, sizeof(msg), "Unexpected binary operator '%s' after '%s'.", nxt_buf, op_buf);
            snprintf(sugg, sizeof(sugg), "Remove the extra operator or provide an operand between '%s' and '%s'.", op_buf, nxt_buf);
        }
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, next_tok.line, next_tok.column, next_tok.length,
                        "operand", nxt_buf, msg, sugg, 0);
        advance(parser); // consume the stray operator to recover cleanly
        if (!is_missing_operand_boundary(peek(parser))) {
            parse_expression(parser, (Precedence)(get_infix_precedence(op.type) + 1));
        }
        return left;
    }
    if (is_assign_op_token(next_tok.type)) {
        char op_buf[32], nxt_buf[32], msg[256], sugg[256];
        copy_lexeme_token(op, op_buf, sizeof(op_buf));
        copy_lexeme_token(next_tok, nxt_buf, sizeof(nxt_buf));
        snprintf(msg, sizeof(msg), "Unexpected '%s' after '%s'.", nxt_buf, op_buf);
        snprintf(sugg, sizeof(sugg), "Write '%s%s' without a space if you meant a compound operator.", op_buf, nxt_buf);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, next_tok.line, next_tok.column, next_tok.length,
                        "operand", nxt_buf, msg, sugg, 0);
        advance(parser);
        if (!is_missing_operand_boundary(peek(parser))) {
            parse_expression(parser, (Precedence)(get_infix_precedence(op.type) + 1));
        }
        return left;
    }

    // Exponentiation ** (right-associative)
    if (op.type == TOKEN_POWER) {
        ASTNode *right = parse_expression(parser, (Precedence)(PREC_POWER - 1));
        ASTNode *bin = create_ast_node(parser, AST_BINARY_EXPR, op.line, op.column, op.length, op.lexeme);
        ast_add_child(bin, left);
        ast_add_child(bin, right);
        return bin;
    }

    // Pipeline operator |>
    if (op.type == TOKEN_PIPELINE) {
        ASTNode *right = parse_expression(parser, PREC_PIPELINE);
        ASTNode *pipe = create_ast_node(parser, AST_PIPELINE_EXPR, op.line, op.column, op.length, op.lexeme);
        ast_add_child(pipe, left);
        ast_add_child(pipe, right);
        return pipe;
    }

    // Standard left-associative binary operator
    Precedence op_prec = get_infix_precedence(op.type);
    ASTNode *right = parse_expression(parser, op_prec);
    ASTNode *bin = create_ast_node(parser, AST_BINARY_EXPR, op.line, op.column, op.length, op.lexeme);
    ast_add_child(bin, left);
    ast_add_child(bin, right);
    return bin;
}

static ASTNode *parse_expression(Parser *parser, Precedence precedence) {
    ASTNode *left = parse_prefix(parser);
    if (!left) return NULL;

    while (1) {
        Token cur = peek(parser);
        if (parser->line_had_lex_error) break;

        // Check for close-match invalid interval unit right after a numeric literal (e.g., 12 s)
        if (left->is_numeric && cur.type == TOKEN_IDENTIFIER && cur.line == left->line) {
            char ubuf[64];
            copy_lexeme_token(cur, ubuf, sizeof(ubuf));
            const char *sug_unit = NULL;
            const char *sug_name = NULL;
            if (suggest_kora_unit(ubuf, cur.length, &sug_unit, &sug_name)) {
                char num_buf[64];
                if (left->lexeme && left->length > 0 && left->length < 63) {
                    memcpy(num_buf, left->lexeme, (size_t)left->length);
                    num_buf[left->length] = '\0';
                } else {
                    snprintf(num_buf, sizeof(num_buf), "1");
                }
                char msg[256];
                char sugg[256];
                snprintf(msg, sizeof(msg), "Unknown unit '%s'. Did you mean '%s' (%s)?", ubuf, sug_unit, sug_name);
                snprintf(sugg, sizeof(sugg), "Write %s %s.", num_buf, sug_unit);
                emit_diagnostic(parser, PARSE_ERROR_INVALID_UNIT, cur.line, cur.column, cur.length,
                                sug_unit, ubuf, msg, sugg, 0);
                advance(parser); // consume the invalid unit token
                break;
            }
        }

        Precedence cur_prec = get_infix_precedence(cur.type);
        if (precedence >= cur_prec) {
            break;
        }
        left = parse_infix(parser, left, cur_prec);
        if (!left) break;
    }

    return left;
}

// ---------------------------------------------------------------------------
// Variable Declarations (with let / const multi-declaration support)
// ---------------------------------------------------------------------------

static int parse_single_declarator(Parser *parser, ASTNode *var_decl, int is_const) {
    Token name = peek(parser);
    if (name.type != TOKEN_IDENTIFIER) {
        char fbuf[64];
        format_token_display(name, fbuf, sizeof(fbuf));
        char msg[256];
        char sugg[256];
        if (name.type == TOKEN_KEYWORD && token_lexeme_equals(name, "auto")) {
            snprintf(msg, sizeof(msg), "'auto' must appear before 'let', not after.");
            snprintf(sugg, sizeof(sugg), "Write 'auto let <name>'.");
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, name.line, name.column, name.length,
                            "variable name", "auto", msg, sugg, 0);
            advance(parser);
            if (check(parser, TOKEN_IDENTIFIER)) {
                name = advance(parser);
            } else {
                skip_to_next_line(parser);
                return -1;
            }
        } else if (name.type == TOKEN_KEYWORD && token_lexeme_equals(name, "let")) {
            snprintf(msg, sizeof(msg), "Cannot combine 'const' and 'let'.");
            snprintf(sugg, sizeof(sugg), "Use either 'const' or 'let'.");
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, name.line, name.column, name.length,
                            "variable name", "let", msg, sugg, 0);
            advance(parser);
            if (check(parser, TOKEN_IDENTIFIER)) {
                name = advance(parser);
            } else {
                skip_to_next_line(parser);
                return -1;
            }
        } else if (name.type == TOKEN_KEYWORD || name.type == TOKEN_TYPE) {
            snprintf(msg, sizeof(msg), "Cannot use reserved word '%s' as a variable name.", fbuf);
            snprintf(sugg, sizeof(sugg), "Choose a different identifier name.");
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, name.line, name.column, name.length,
                            "identifier", fbuf, msg, sugg, 0);
            skip_to_next_line(parser);
            return -1;
        } else {
            snprintf(msg, sizeof(msg), "Expected variable name after '%s', found '%s'.", is_const ? "const" : "let", fbuf);
            snprintf(sugg, sizeof(sugg), "Provide a valid identifier name.");
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, name.line, name.column, name.length,
                            "variable name", fbuf, msg, sugg, 0);
            skip_to_next_line(parser);
            return -1;
        }
    } else {
        advance(parser);
    }

    ASTNode *id_node = create_ast_node(parser, AST_IDENTIFIER_EXPR, name.line, name.column, name.length, name.lexeme);
    ast_add_child(var_decl, id_node);

    // Optional : Type
    if (match(parser, TOKEN_COLON)) {
        Token after_colon = peek(parser);
        if (after_colon.type == TOKEN_ASSIGN || after_colon.type == TOKEN_NEWLINE ||
            after_colon.type == TOKEN_EOF || after_colon.type == TOKEN_COMMA) {
            char fbuf[64];
            format_token_display(after_colon, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Missing type after ':', found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, after_colon.line, after_colon.column, after_colon.length,
                            "type", fbuf, msg, "Provide a valid type name after ':'.", 0);
        } else {
            ASTNode *t_node = parse_type(parser);
            id_node->flags |= AST_FLAG_HAS_TYPE;
            ast_add_child(id_node, t_node);
        }
    } else if (peek(parser).type == TOKEN_TYPE) {
        // e.g. let a int = 5 (missing ':')
        Token t_tok = advance(parser);
        char tbuf[64];
        copy_lexeme_token(t_tok, tbuf, sizeof(tbuf));
        char msg[256];
        char sugg[256];
        snprintf(msg, sizeof(msg), "Expected ':' before type '%s'.", tbuf);
        snprintf(sugg, sizeof(sugg), "Add ':' before '%s', e.g. ': %s'.", tbuf, tbuf);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, t_tok.line, t_tok.column, t_tok.length,
                        "':'", tbuf, msg, sugg, 0);
    }

    // Check for '==' instead of '=' (e.g. let a == 3)
    if (check(parser, TOKEN_EQUAL)) {
        Token eqeq = advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, eqeq.line, eqeq.column, eqeq.length,
                        "'='", "==", "Expected '=' for variable initialization, found '=='.",
                        "Replace '==' with '='.", 0);
        if (!is_missing_operand_boundary(peek(parser))) {
            ASTNode *init_val = parse_expression(parser, PREC_NONE);
            ast_add_child(id_node, init_val);
            id_node->flags |= AST_FLAG_HAS_INIT;
        }
        return 1;
    }

    // Optional (or mandatory for const) '= Expression'
    if (match(parser, TOKEN_ASSIGN)) {
        Token eq_tok = previous(parser);
        Token val_tok = peek(parser);
        if (is_missing_operand_boundary(val_tok)) {
            emit_missing_operand_error(parser, eq_tok, "value");
        } else if (val_tok.type == TOKEN_ERROR) {
            handle_lexical_error_recovery(parser);
        } else if (is_wrong_line_comment(parser) || is_wrong_block_comment(parser)) {
            consume_wrong_comment_style(parser);
        } else {
            ASTNode *init_val = parse_expression(parser, PREC_NONE);
            if (!init_val) {
                skip_to_next_line(parser);
                return -1;
            }
            ast_add_child(id_node, init_val);
            id_node->flags |= AST_FLAG_HAS_INIT;
        }
        return 1;
    } else if (is_const) {
        char nbuf[64], msg[256];
        copy_lexeme_token(name, nbuf, sizeof(nbuf));
        snprintf(msg, sizeof(msg), "'const' declaration '%s' requires an explicit '=' initializer.", nbuf);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, name.line, name.column, name.length,
                        "'=' initializer", nbuf, msg,
                        "Add '= <value>' to initialize each constant.", 0);
    }
    return 0;
}

static ASTNode *parse_var_decl(Parser *parser, int in_for_header) {
    Token first = advance(parser);
    int is_auto = 0;
    int is_const = 0;
    int is_let = 0;

    if (first.type == TOKEN_KEYWORD && token_lexeme_equals(first, "auto")) {
        is_auto = 1;
        Token next_tok = peek(parser);
        if (next_tok.type == TOKEN_KEYWORD && token_lexeme_equals(next_tok, "let")) {
            advance(parser);
            is_let = 1;
        } else if (next_tok.type == TOKEN_KEYWORD && token_lexeme_equals(next_tok, "const")) {
            advance(parser);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, first.line, first.column, first.length,
                            "'let'", "const", "'auto' can only be used with 'let', not 'const'.",
                            "Remove 'auto' and write 'const ...'.", 0);
            is_const = 1;
        } else {
            char fbuf[64];
            format_token_display(next_tok, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected 'let' after 'auto', found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, next_tok.line, next_tok.column, next_tok.length,
                            "'let'", fbuf, msg, "Write 'auto let <name> = <value>'.", 0);
            is_let = 1;
        }
    } else if (first.type == TOKEN_KEYWORD && token_lexeme_equals(first, "const")) {
        is_const = 1;
    } else if (first.type == TOKEN_KEYWORD && token_lexeme_equals(first, "let")) {
        is_let = 1;
    }

    ASTNode *var_decl = create_ast_node(parser, AST_VAR_DECL, first.line, first.column, first.length, first.lexeme);
    if (is_const) var_decl->flags |= AST_FLAG_CONST;
    if (is_auto) var_decl->flags |= AST_FLAG_AUTO;

    if (is_let || is_const || is_auto) {
        int had_init = parse_single_declarator(parser, var_decl, is_const);
        if (had_init < 0) {
            return var_decl;
        }

        if (is_auto && !parser->line_had_lex_error && check(parser, TOKEN_COMMA)) {
            Token comma_tok = peek(parser);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, comma_tok.line, comma_tok.column, comma_tok.length,
                            "end of statement", ",",
                            "'auto' cannot be used with a comma-separated list of declarations.",
                            "Declare each 'auto let' variable on its own line.", 0);
            skip_to_next_line(parser);
            return var_decl;
        }

        while (!parser->line_had_lex_error && match(parser, TOKEN_COMMA)) {
            Token after_comma = peek(parser);
            if (after_comma.type == TOKEN_NEWLINE || after_comma.type == TOKEN_EOF ||
                after_comma.type == TOKEN_RIGHT_BRACE || after_comma.type == TOKEN_SEMICOLON) {
                emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, after_comma.line, after_comma.column, after_comma.length,
                                "variable name", "end of line",
                                "Expected variable name after ','.",
                                "Add another variable name after ',' or remove the trailing ','.", 0);
                break;
            }
            had_init = parse_single_declarator(parser, var_decl, is_const);
            if (had_init < 0) {
                return var_decl;
            }
        }

        // Check for missing comma or missing '=' when no initializer was given
        if (!parser->line_had_lex_error && !in_for_header && !had_init) {
            Token nxt = peek(parser);
            if (nxt.type == TOKEN_IDENTIFIER) {
                char nbuf[64], msg[256];
                copy_lexeme_token(nxt, nbuf, sizeof(nbuf));
                snprintf(msg, sizeof(msg), "Expected ',' or '=' before '%s'.", nbuf);
                emit_diagnostic(parser, PARSE_ERROR_MISSING_COMMA, nxt.line, nxt.column, nxt.length,
                                "',' or '='", nbuf, msg,
                                "Use ',' to declare multiple variables (e.g. 'let a, b') or put the next statement on a new line.", 0);
                skip_to_next_line(parser);
                return var_decl;
            }
            if (nxt.type == TOKEN_INTEGER || nxt.type == TOKEN_FLOAT || nxt.type == TOKEN_STRING_START ||
                nxt.type == TOKEN_BOOLEAN || nxt.type == TOKEN_CHAR || nxt.type == TOKEN_PITCH) {
                char vbuf[64], msg[256];
                format_token_display(nxt, vbuf, sizeof(vbuf));
                snprintf(msg, sizeof(msg), "Expected '=' before value '%s'.", vbuf);
                emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, nxt.line, nxt.column, nxt.length,
                                "'='", vbuf, msg, "Add '=' before the initializer value.", 0);
                skip_to_next_line(parser);
                return var_decl;
            }
        }
    } else {
        // C-style type-first variable declaration: Type name [= expr] [, name [= expr]]*
        ASTNode *t_node = create_ast_node(parser, AST_LITERAL_EXPR, first.line, first.column, first.length, first.lexeme);
        ast_add_child(var_decl, t_node);

        do {
            Token name = consume(parser, TOKEN_IDENTIFIER, PARSE_ERROR_EXPECTED_IDENTIFIER, "variable name after type");
            ASTNode *id_node = create_ast_node(parser, AST_IDENTIFIER_EXPR, name.line, name.column, name.length, name.lexeme);
            ast_add_child(var_decl, id_node);

            if (match(parser, TOKEN_ASSIGN)) {
                Token eq_tok = previous(parser);
                if (is_missing_operand_boundary(peek(parser))) {
                    emit_missing_operand_error(parser, eq_tok, "value");
                } else {
                    ASTNode *init_val = parse_expression(parser, PREC_NONE);
                    ast_add_child(id_node, init_val);
                }
            }
        } while (!parser->line_had_lex_error && match(parser, TOKEN_COMMA));
    }

    if (!in_for_header) {
        finish_statement(parser, 0);
    }
    return var_decl;
}

// ---------------------------------------------------------------------------
// Struct, Function, Verse, Class, Track Declarations
// ---------------------------------------------------------------------------

static ASTNode *parse_struct_decl(Parser *parser) {
    Token struct_tok = advance(parser);
    Token name = peek(parser);
    if (name.type != TOKEN_IDENTIFIER) {
        char fbuf[64];
        format_token_display(name, fbuf, sizeof(fbuf));
        char msg[256];
        snprintf(msg, sizeof(msg), "Expected struct name after 'struct', found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, name.line, name.column, name.length,
                        "struct name", fbuf, msg, "Provide a name for the struct, e.g. 'struct Player { ... }'.", 0);
        if (name.type != TOKEN_LEFT_BRACE && name.type != TOKEN_NEWLINE && name.type != TOKEN_EOF) {
            advance(parser);
        }
    } else {
        advance(parser);
    }

    if (!check(parser, TOKEN_LEFT_BRACE)) {
        Token cur = peek(parser);
        char fbuf[64];
        format_token_display(cur, fbuf, sizeof(fbuf));
        char msg[256];
        snprintf(msg, sizeof(msg), "Expected '{' to start struct body, found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_BLOCK_BRACES, cur.line, cur.column, cur.length,
                        "'{'", fbuf, msg, "Add '{' before the struct fields.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    advance(parser); // '{'
    ASTNode *struct_node = create_ast_node(parser, AST_STRUCT_DECL, struct_tok.line, struct_tok.column, struct_tok.length, name.lexeme);
    struct_node->name_length = name.length;

    skip_newlines(parser);
    while (!check(parser, TOKEN_RIGHT_BRACE) && !is_at_end(parser)) {
        Token field_name = peek(parser);
        if (field_name.type == TOKEN_COMMA) {
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, field_name.line, field_name.column, field_name.length,
                            "field name", ",", "Unexpected ',' (duplicate comma) in struct declaration.",
                            "Remove the extra ','.", 0);
            advance(parser);
            skip_newlines(parser);
            continue;
        }
        if (field_name.type == TOKEN_SEMICOLON) {
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_SEMICOLON, field_name.line, field_name.column, field_name.length,
                            "','", ";", "Struct fields are separated by ',', not ';'.",
                            "Replace ';' with ','.", 0);
            advance(parser);
            skip_newlines(parser);
            continue;
        }
        if (field_name.type == TOKEN_KEYWORD && token_lexeme_equals(field_name, "let")) {
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, field_name.line, field_name.column, field_name.length,
                            "field name", "let", "Do not use 'let' inside struct field declarations.",
                            "Write 'fieldName: Type' without 'let'.", 0);
            advance(parser);
            field_name = peek(parser);
        }

        if (field_name.type == TOKEN_IDENTIFIER || field_name.type == TOKEN_KEYWORD || field_name.type == TOKEN_TYPE) {
            advance(parser);
        } else {
            field_name = consume(parser, TOKEN_IDENTIFIER, PARSE_ERROR_EXPECTED_IDENTIFIER, "field name");
            break;
        }

        char fbuf_name[64];
        copy_lexeme_token(field_name, fbuf_name, sizeof(fbuf_name));

        if (!match(parser, TOKEN_COLON)) {
            Token nxt = peek(parser);
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected ':' after field name '%s', found '%s'.", fbuf_name, fbuf);
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, nxt.line, nxt.column, nxt.length,
                            "':'", fbuf, msg, "Add ':' between field name and type.", 0);
        }

        Token type_tok = peek(parser);
        ASTNode *field_type = NULL;
        if (type_tok.type == TOKEN_RIGHT_BRACE || type_tok.type == TOKEN_COMMA || type_tok.type == TOKEN_NEWLINE) {
            char fbuf[64];
            format_token_display(type_tok, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Missing type for struct field, found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, type_tok.line, type_tok.column, type_tok.length,
                            "field type", fbuf, msg, "Provide a type after ':', e.g. 'name: String'.", 0);
        } else {
            field_type = parse_type(parser);
        }

        if (match(parser, TOKEN_ASSIGN)) {
            Token eq_tok = previous(parser);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, eq_tok.line, eq_tok.column, eq_tok.length,
                            "',' or '}'", "=", "Struct fields cannot have default values.",
                            "Remove '= ...' from the struct field declaration.", 0);
            if (!check(parser, TOKEN_COMMA) && !check(parser, TOKEN_RIGHT_BRACE) && !check(parser, TOKEN_NEWLINE)) {
                parse_expression(parser, PREC_NONE);
            }
        }

        ASTNode *field = create_ast_node(parser, AST_VAR_DECL, field_name.line, field_name.column, field_name.length, field_name.lexeme);
        ast_add_child(field, field_type);
        ast_add_child(struct_node, field);

        skip_newlines(parser);
        if (match(parser, TOKEN_COMMA)) {
            skip_newlines(parser);
            continue;
        }
        if (check(parser, TOKEN_SEMICOLON)) {
            Token semi = advance(parser);
            emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_SEMICOLON, semi.line, semi.column, semi.length,
                            "','", ";", "Struct fields are separated by ',', not ';'.",
                            "Replace ';' with ','.", 0);
            skip_newlines(parser);
            continue;
        }
        if (check(parser, TOKEN_RIGHT_BRACE)) {
            break;
        }
        Token nxt = peek(parser);
        if (nxt.type == TOKEN_EOF) break;
        if (nxt.type == TOKEN_IDENTIFIER || nxt.type == TOKEN_KEYWORD || nxt.type == TOKEN_TYPE) {
            char fbuf[64];
            format_token_display(nxt, fbuf, sizeof(fbuf));
            char msg[256];
            snprintf(msg, sizeof(msg), "Expected ',' between struct fields before '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MISSING_COMMA, nxt.line, nxt.column, nxt.length,
                            "','", fbuf, msg, "Add ',' between struct fields.", 0);
            continue;
        }
        break;
    }

    skip_newlines(parser);
    if (is_at_end(parser)) {
        Token last = previous(parser);
        char sname[64], msg[256];
        copy_lexeme_token(name, sname, sizeof(sname));
        snprintf(msg, sizeof(msg), "Expected '}' to close struct '%s'.", sname);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_RBRACE, last.line, last.column + last.length, 1,
                        "'}'", "EOF", msg, "Add '}' to close the struct declaration.", 0);
    } else {
        consume(parser, TOKEN_RIGHT_BRACE, PARSE_ERROR_MISSING_RBRACE, "struct declaration body");
    }
    return struct_node;
}

static void parse_param_list(Parser *parser, ASTNode *owner_node, const char *ctx_name) {
    while (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser)) {
        Token param_name = peek(parser);
        if (param_name.type != TOKEN_IDENTIFIER) {
            char fbuf[64];
            format_token_display(param_name, fbuf, sizeof(fbuf));
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, param_name.line, param_name.column, param_name.length,
                            "parameter name", fbuf, NULL, NULL, 0);
            break;
        }
        advance(parser);

        ASTNode *param = create_ast_node(parser, AST_IDENTIFIER_EXPR, param_name.line, param_name.column, param_name.length, param_name.lexeme);
        if (match(parser, TOKEN_COLON)) {
            Token t_tok = peek(parser);
            if (t_tok.type == TOKEN_RIGHT_PAREN || t_tok.type == TOKEN_COMMA) {
                char fbuf[64];
                format_token_display(t_tok, fbuf, sizeof(fbuf));
                char msg[256];
                snprintf(msg, sizeof(msg), "Missing parameter type after ':', found '%s'.", fbuf);
                emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, t_tok.line, t_tok.column, t_tok.length,
                                "parameter type", fbuf, msg, "Provide a type after ':'.", 0);
            } else {
                ast_add_child(param, parse_type(parser));
            }
        } else if (peek(parser).type == TOKEN_TYPE) {
            // e.g. function f(x int)
            Token t_tok = advance(parser);
            char tbuf[64], msg[256], sugg[256];
            copy_lexeme_token(t_tok, tbuf, sizeof(tbuf));
            snprintf(msg, sizeof(msg), "Expected ':' before parameter type '%s'.", tbuf);
            snprintf(sugg, sizeof(sugg), "Write ':%s' after the parameter name.", tbuf);
            emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, t_tok.line, t_tok.column, t_tok.length,
                            "':'", tbuf, msg, sugg, 0);
        }
        ast_add_child(owner_node, param);

        if (match(parser, TOKEN_COMMA)) {
            continue;
        }
        if (check(parser, TOKEN_RIGHT_PAREN)) {
            break;
        }
        Token nxt = peek(parser);
        if (nxt.type == TOKEN_IDENTIFIER) {
            char fbuf[64], msg[256];
            copy_lexeme_token(nxt, fbuf, sizeof(fbuf));
            snprintf(msg, sizeof(msg), "Expected ',' between parameters in %s before '%s'.", ctx_name, fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MISSING_COMMA, nxt.line, nxt.column, nxt.length,
                            "','", fbuf, msg, "Add ',' between parameters.", 0);
            continue;
        }
        break;
    }
}

static ASTNode *parse_function_decl(Parser *parser) {
    Token first = advance(parser);
    int is_pure = 0;
    if (first.type == TOKEN_KEYWORD && token_lexeme_equals(first, "pure")) {
        is_pure = 1;
        Token fn_kw = peek(parser);
        if (!(fn_kw.type == TOKEN_KEYWORD &&
              (token_lexeme_equals(fn_kw, "function") || token_lexeme_equals(fn_kw, "fn")))) {
            char fbuf[64], msg[256];
            format_token_display(fn_kw, fbuf, sizeof(fbuf));
            snprintf(msg, sizeof(msg), "'pure' can only be used before 'function' or 'fn', not '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, first.line, first.column, first.length,
                            "'function' or 'fn'", fbuf, msg, "Remove 'pure' or place it before 'function'.", 0);
            if (is_statement_starter(fn_kw)) {
                return NULL;
            }
        } else {
            first = advance(parser);
        }
    }

    // Check `function pure f()` wrong order
    if (check(parser, TOKEN_KEYWORD) && token_lexeme_equals(peek(parser), "pure")) {
        Token p_tok = advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, p_tok.line, p_tok.column, p_tok.length,
                        "function name", "pure", "'pure' must come before 'function', not after.",
                        "Write 'pure function <name>(...) { ... }'.", 0);
    }

    Token name = peek(parser);
    if (name.type != TOKEN_IDENTIFIER) {
        char fbuf[64], msg[256];
        format_token_display(name, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected function name, found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, name.line, name.column, name.length,
                        "function name", fbuf, msg, "Provide an identifier name for the function.", 0);
        if (name.type != TOKEN_LEFT_PAREN && name.type != TOKEN_LEFT_BRACE && name.type != TOKEN_NEWLINE && name.type != TOKEN_EOF) {
            advance(parser);
        }
    } else {
        advance(parser);
    }

    if (!match(parser, TOKEN_LEFT_PAREN)) {
        Token cur = peek(parser);
        char fbuf[64], msg[256];
        format_token_display(cur, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected '(' for function parameter list, found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, cur.line, cur.column, cur.length,
                        "'('", fbuf, msg, "Enclose function parameters in parentheses '( ... )'.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    ASTNode *fn_node = create_ast_node(parser, AST_FUNCTION_DECL, first.line, first.column, first.length, name.lexeme);
    fn_node->name_length = name.length;
    if (is_pure) fn_node->flags |= AST_FLAG_PURE;
    parse_param_list(parser, fn_node, "function");
    consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "function parameter list");

    if (match(parser, TOKEN_RETURN_ARROW)) {
        Token rt_tok = peek(parser);
        if (rt_tok.type == TOKEN_LEFT_BRACE || rt_tok.type == TOKEN_NEWLINE || rt_tok.type == TOKEN_EOF) {
            char fbuf[64], msg[256];
            format_token_display(rt_tok, fbuf, sizeof(fbuf));
            snprintf(msg, sizeof(msg), "Missing return type after '->', found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_INVALID_DECLARATION, rt_tok.line, rt_tok.column, rt_tok.length,
                            "return type", fbuf, msg, "Specify a return type after '->' or remove '->'.", 0);
        } else {
            ASTNode *rt = parse_type(parser);
            if (rt) rt->flags |= AST_FLAG_RET_TYPE;
            ast_add_child(fn_node, rt);
        }
    } else if (peek(parser).type == TOKEN_TYPE || peek(parser).type == TOKEN_IDENTIFIER) {
        // e.g. function f(x: int) int { return x }
        Token rt_tok = advance(parser);
        char rbuf[64], msg[256], sugg[256];
        copy_lexeme_token(rt_tok, rbuf, sizeof(rbuf));
        snprintf(msg, sizeof(msg), "Expected '->' before return type '%s'.", rbuf);
        snprintf(sugg, sizeof(sugg), "Add '->' before '%s', e.g. '-> %s'.", rbuf, rbuf);
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, rt_tok.line, rt_tok.column, rt_tok.length,
                        "'->'", rbuf, msg, sugg, 0);
    } else if (match(parser, TOKEN_LAMBDA_ARROW)) {
        // e.g. function f(x: int) => x
        Token arr_tok = previous(parser);
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, arr_tok.line, arr_tok.column, arr_tok.length,
                        "'{'", "=>",
                        "Named functions require a '{ ... }' block body, not '=>'.",
                        "Replace '=> expr' with '{ return expr }', or assign an anonymous lambda to a variable.", 0);
        if (!is_missing_operand_boundary(peek(parser))) {
            parse_expression(parser, PREC_NONE);
        }
        finish_statement(parser, 0);
        return fn_node;
    }

    ASTNode *body = parse_block(parser, "function body", 0);
    ast_add_child(fn_node, body);
    return fn_node;
}

static ASTNode *parse_verse_decl(Parser *parser) {
    Token verse_tok = advance(parser);
    Token name = peek(parser);
    if (name.type != TOKEN_IDENTIFIER) {
        char fbuf[64], msg[256];
        format_token_display(name, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected verse name, found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, name.line, name.column, name.length,
                        "verse name", fbuf, msg, "Write 'verse Name(params) { ... }'.", 0);
        if (name.type != TOKEN_LEFT_PAREN && name.type != TOKEN_NEWLINE && name.type != TOKEN_EOF) {
            advance(parser);
        }
    } else {
        advance(parser);
    }

    if (!match(parser, TOKEN_LEFT_PAREN)) {
        Token cur = peek(parser);
        char fbuf[64], msg[256];
        format_token_display(cur, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected '(' for verse parameters, found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FUNCTION, cur.line, cur.column, cur.length,
                        "'('", fbuf, msg, "Enclose verse parameters in '( ... )'.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    ASTNode *verse_node = create_ast_node(parser, AST_VERSE_DECL, verse_tok.line, verse_tok.column, verse_tok.length, name.lexeme);
    verse_node->name_length = name.length;
    parse_param_list(parser, verse_node, "verse");
    consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "verse parameter list");

    if (match(parser, TOKEN_RETURN_ARROW)) {
        Token arr = previous(parser);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_MUSIC_CONTEXT, arr.line, arr.column, arr.length,
                        "'{'", "->", "'verse' declarations cannot have a '->' return type.",
                        "Remove '-> Type' from the verse header.", 0);
        if (!check(parser, TOKEN_LEFT_BRACE) && !check(parser, TOKEN_NEWLINE) && !is_at_end(parser)) {
            parse_type(parser);
        }
    }

    ASTNode *body = parse_block(parser, "verse body", 0);
    ast_add_child(verse_node, body);
    return verse_node;
}

static ASTNode *parse_class_decl(Parser *parser) {
    Token class_tok = advance(parser);
    Token name = peek(parser);
    if (name.type != TOKEN_IDENTIFIER) {
        char fbuf[64], msg[256];
        format_token_display(name, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected class name, found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, name.line, name.column, name.length,
                        "class name", fbuf, msg, "Provide an identifier name after 'class'.", 0);
        if (name.type != TOKEN_LEFT_PAREN && name.type != TOKEN_LEFT_BRACE && name.type != TOKEN_NEWLINE && name.type != TOKEN_EOF) {
            advance(parser);
        }
    } else {
        advance(parser);
    }

    ASTNode *class_node = create_ast_node(parser, AST_CLASS_DECL, class_tok.line, class_tok.column, class_tok.length, name.lexeme);
    class_node->name_length = name.length;

    if (match(parser, TOKEN_LEFT_PAREN)) {
        parse_param_list(parser, class_node, "class");
        consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "constructor parameters");
    }

    ASTNode *body = parse_block(parser, "class body", 0);
    ast_add_child(class_node, body);
    return class_node;
}

static ASTNode *parse_track_decl(Parser *parser) {
    Token track_tok = advance(parser);
    if (parser->in_track) {
        emit_diagnostic(parser, PARSE_ERROR_INVALID_MUSIC_CONTEXT, track_tok.line, track_tok.column, track_tok.length,
                        "statement", "track", "Tracks cannot be nested inside another track.",
                        "Declare this track directly inside the enclosing class.", 0);
    }

    Token name = peek(parser);
    if (name.type != TOKEN_IDENTIFIER) {
        char fbuf[64], msg[256];
        format_token_display(name, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected track name, found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, name.line, name.column, name.length,
                        "track name", fbuf, msg, "Write 'track <name> { ... }'.", 0);
    } else {
        advance(parser);
    }

    ASTNode *track_node = create_ast_node(parser, AST_TRACK_DECL, track_tok.line, track_tok.column, track_tok.length, name.lexeme);
    track_node->name_length = name.length;
    ASTNode *body = parse_block(parser, "track body", 1);
    ast_add_child(track_node, body);
    return track_node;
}

// ---------------------------------------------------------------------------
// Music & Control-Flow Statements
// ---------------------------------------------------------------------------

static ASTNode *parse_music_setting(Parser *parser) {
    Token setting_tok = advance(parser);
    char sbuf[32];
    copy_lexeme_token(setting_tok, sbuf, sizeof(sbuf));

    ASTNode *setting_node = create_ast_node(parser, AST_MUSIC_SETTING, setting_tok.line, setting_tok.column, setting_tok.length, setting_tok.lexeme);

    Token nxt = peek(parser);
    if (nxt.type == TOKEN_ASSIGN || nxt.type == TOKEN_COLON) {
        char opbuf[8];
        copy_lexeme_token(nxt, opbuf, sizeof(opbuf));
        char msg[256], sugg[256];
        snprintf(msg, sizeof(msg), "Music setting '%s' does not use '%s'.", sbuf, opbuf);
        snprintf(sugg, sizeof(sugg), "Write '%s <value>' without '%s'.", sbuf, opbuf);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_MUSIC_CONTEXT, nxt.line, nxt.column, nxt.length,
                        "value expression", opbuf, msg, sugg, 0);
        advance(parser);
    }

    if (is_missing_operand_boundary(peek(parser))) {
        char msg[256], sugg[256];
        snprintf(msg, sizeof(msg), "Missing value after '%s'.", sbuf);
        snprintf(sugg, sizeof(sugg), "Provide a numeric value after '%s', e.g. '%s 100'.", sbuf, sbuf);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_OPERAND, setting_tok.line, setting_tok.column, setting_tok.length,
                        "value", sbuf, msg, sugg, 0);
    } else {
        ASTNode *val = parse_expression(parser, PREC_NONE);
        ast_add_child(setting_node, val);
    }

    finish_statement(parser, 0);
    return setting_node;
}

static ASTNode *parse_music_add(Parser *parser) {
    Token add_tok = advance(parser);
    ASTNode *add_node = create_ast_node(parser, AST_MUSIC_ADD, add_tok.line, add_tok.column, add_tok.length, "add");

    Token nxt = peek(parser);
    if (is_missing_operand_boundary(nxt)) {
        emit_diagnostic(parser, PARSE_ERROR_MISSING_OPERAND, add_tok.line, add_tok.column, add_tok.length,
                        "musical item", "add", "Missing musical item after 'add'.",
                        "Write 'add note(...)' or 'add silence(...)'.", 0);
    } else if (nxt.type == TOKEN_KEYWORD && token_lexeme_equals(nxt, "add")) {
        emit_diagnostic(parser, PARSE_ERROR_INVALID_MUSIC_CONTEXT, nxt.line, nxt.column, nxt.length,
                        "musical item", "add", "Unexpected duplicate 'add' keyword.",
                        "Remove the extra 'add'.", 0);
        advance(parser);
        if (!is_missing_operand_boundary(peek(parser))) {
            ast_add_child(add_node, parse_expression(parser, PREC_NONE));
        }
    } else {
        ASTNode *item = parse_expression(parser, PREC_NONE);
        ast_add_child(add_node, item);
    }

    finish_statement(parser, 0);
    return add_node;
}

static ASTNode *parse_synch(Parser *parser) {
    Token synch_tok = advance(parser);
    if (parser->in_track) {
        emit_diagnostic(parser, PARSE_ERROR_INVALID_MUSIC_CONTEXT, synch_tok.line, synch_tok.column, synch_tok.length,
                        "class body", "synch", "'synch' is not allowed inside a 'track' block.",
                        "Move 'synch' to the enclosing class body.", 0);
    }

    ASTNode *synch_node = create_ast_node(parser, AST_SYNCH_STMT, synch_tok.line, synch_tok.column, synch_tok.length, "synch");

    if (is_missing_operand_boundary(peek(parser))) {
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, synch_tok.line, synch_tok.column, synch_tok.length,
                        "track name", "synch", "'synch' requires at least one track name.",
                        "Write 'synch track1, track2'.", 0);
        finish_statement(parser, 0);
        return synch_node;
    }

    while (!is_at_end(parser)) {
        Token track_name = peek(parser);
        if (track_name.type != TOKEN_IDENTIFIER) {
            char fbuf[64], msg[256];
            format_token_display(track_name, fbuf, sizeof(fbuf));
            snprintf(msg, sizeof(msg), "Expected track name in 'synch', found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, track_name.line, track_name.column, track_name.length,
                            "track name", fbuf, msg, "Provide valid track names separated by ','.", 0);
            break;
        }
        advance(parser);
        ASTNode *tr = create_ast_node(parser, AST_IDENTIFIER_EXPR, track_name.line, track_name.column, track_name.length, track_name.lexeme);
        ast_add_child(synch_node, tr);

        if (match(parser, TOKEN_COMMA)) {
            if (is_missing_operand_boundary(peek(parser))) {
                Token cur = peek(parser);
                emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, cur.line, cur.column, cur.length,
                                "track name", "end of line", "Expected track name after ',' in 'synch'.",
                                "Add a track name after ',' or remove the trailing ','.", 0);
                break;
            }
            continue;
        }
        if (peek(parser).type == TOKEN_IDENTIFIER) {
            Token nxt = peek(parser);
            char fbuf[64], msg[256];
            copy_lexeme_token(nxt, fbuf, sizeof(fbuf));
            snprintf(msg, sizeof(msg), "Expected ',' between track names before '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MISSING_COMMA, nxt.line, nxt.column, nxt.length,
                            "','", fbuf, msg, "Separate track names with ','.", 0);
            continue;
        }
        break;
    }

    finish_statement(parser, 0);
    return synch_node;
}

static ASTNode *parse_if_stmt(Parser *parser) {
    Token if_tok = advance(parser);
    if (!match(parser, TOKEN_LEFT_PAREN)) {
        Token nxt = peek(parser);
        char fbuf[64], msg[256];
        format_token_display(nxt, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected '(' after 'if', found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, nxt.line, nxt.column, nxt.length,
                        "'('", fbuf, msg, "Enclose the condition in parentheses: if (condition) { ... }.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    ASTNode *cond = NULL;
    if (check(parser, TOKEN_RIGHT_PAREN)) {
        Token rp = advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, rp.line, rp.column, rp.length,
                        "condition", ")", "Empty condition in 'if' statement.",
                        "Provide a boolean condition expression inside 'if (...)'.", 0);
    } else {
        cond = parse_expression(parser, PREC_NONE);
        consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "condition expression");
    }

    ASTNode *then_block = parse_block(parser, "if block", 0);
    ASTNode *if_node = create_ast_node(parser, AST_IF_STMT, if_tok.line, if_tok.column, if_tok.length, "if");
    ast_add_child(if_node, cond);
    ast_add_child(if_node, then_block);

    while (1) {
        Token nxt_non_nl = peek_non_newline(parser, 0);
        if (!(nxt_non_nl.type == TOKEN_KEYWORD && token_lexeme_equals(nxt_non_nl, "else"))) {
            break;
        }
        skip_newlines(parser);
        advance(parser); // 'else'

        if (check(parser, TOKEN_KEYWORD) && token_lexeme_equals(peek(parser), "if")) {
            advance(parser); // 'if'
            if (!match(parser, TOKEN_LEFT_PAREN)) {
                Token nxt = peek(parser);
                char fbuf[64], msg[256];
                format_token_display(nxt, fbuf, sizeof(fbuf));
                snprintf(msg, sizeof(msg), "Expected '(' after 'else if', found '%s'.", fbuf);
                emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, nxt.line, nxt.column, nxt.length,
                                "'('", fbuf, msg, "Write 'else if (condition) { ... }'.", 0);
                skip_to_next_line(parser);
                break;
            }
            ASTNode *elif_cond = NULL;
            if (check(parser, TOKEN_RIGHT_PAREN)) {
                Token rp = advance(parser);
                emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, rp.line, rp.column, rp.length,
                                "condition", ")", "Empty condition in 'else if' statement.",
                                "Provide a boolean condition expression inside 'else if (...)'.", 0);
            } else {
                elif_cond = parse_expression(parser, PREC_NONE);
                consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "'else if' condition");
            }
            ASTNode *elif_body = parse_block(parser, "else if block", 0);

            ASTNode *elif_node = create_ast_node(parser, AST_IF_STMT, if_tok.line, if_tok.column, if_tok.length, "else_if");
            ast_add_child(elif_node, elif_cond);
            ast_add_child(elif_node, elif_body);
            ast_add_child(if_node, elif_node);
        } else {
            if (check(parser, TOKEN_LEFT_PAREN)) {
                Token lp = peek(parser);
                emit_diagnostic(parser, PARSE_ERROR_MISSING_BLOCK_BRACES, lp.line, lp.column, lp.length,
                                "'{'", "(", "'else' cannot take a condition; use 'else if (...)' instead.",
                                "Use 'else if (...) { ... }' or 'else { ... }'.", 0);
                skip_to_next_line(parser);
                break;
            }
            ASTNode *else_body = parse_block(parser, "else block", 0);
            ast_add_child(if_node, else_body);
            break;
        }
    }

    return if_node;
}

static ASTNode *parse_for_clause_expr_or_stmt(Parser *parser, int is_init) {
    Token cur = peek(parser);
    if (is_init) {
        if (cur.type == TOKEN_KEYWORD &&
            (token_lexeme_equals(cur, "let") || token_lexeme_equals(cur, "auto"))) {
            return parse_var_decl(parser, 1);
        }
        if (cur.type == TOKEN_TYPE && peek_at(parser, 1).type == TOKEN_IDENTIFIER) {
            return parse_var_decl(parser, 1);
        }
    }

    ASTNode *lhs = parse_expression(parser, PREC_NONE);
    if (!lhs) return NULL;

    Token next = peek(parser);
    if (is_assign_op_token(next.type)) {
        Token op = advance(parser);
        if (lhs->type != AST_IDENTIFIER_EXPR && lhs->type != AST_MEMBER_EXPR && lhs->type != AST_INDEX_EXPR) {
            char fbuf[64];
            copy_lexeme_token(op, fbuf, sizeof(fbuf));
            emit_diagnostic(parser, PARSE_ERROR_INVALID_ASSIGNMENT_TARGET, lhs->line, lhs->column, lhs->length,
                            "variable target", fbuf, NULL, NULL, 0);
        }
        ASTNode *rhs = parse_expression(parser, PREC_NONE);
        ASTNode *assign = create_ast_node(parser, AST_ASSIGN_STMT, op.line, op.column, op.length, op.lexeme);
        ast_add_child(assign, lhs);
        ast_add_child(assign, rhs);
        return assign;
    }
    if (next.type == TOKEN_INCREMENT || next.type == TOKEN_DECREMENT) {
        Token op = advance(parser);
        if (lhs->type != AST_IDENTIFIER_EXPR && lhs->type != AST_MEMBER_EXPR && lhs->type != AST_INDEX_EXPR) {
            char fbuf[64];
            copy_lexeme_token(op, fbuf, sizeof(fbuf));
            emit_diagnostic(parser, PARSE_ERROR_INVALID_ASSIGNMENT_TARGET, lhs->line, lhs->column, lhs->length,
                            "variable target", fbuf, NULL, NULL, 0);
        }
        ASTNode *inc = create_ast_node(parser, AST_INCDEC_STMT, op.line, op.column, op.length, op.lexeme);
        ast_add_child(inc, lhs);
        return inc;
    }
    return lhs;
}

static ASTNode *parse_for_stmt(Parser *parser) {
    Token for_tok = advance(parser);
    if (!match(parser, TOKEN_LEFT_PAREN)) {
        Token nxt = peek(parser);
        char fbuf[64], msg[256];
        format_token_display(nxt, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected '(' after 'for', found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FOR_HEADER, nxt.line, nxt.column, nxt.length,
                        "'('", fbuf, msg, "Enclose the 'for' clauses in parentheses: for (init; cond; update) { ... }.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    ASTNode *for_node = create_ast_node(parser, AST_FOR_STMT, for_tok.line, for_tok.column, for_tok.length, "for");

    // 1. Init clause
    if (match(parser, TOKEN_SEMICOLON)) {
        ast_add_child(for_node, create_ast_node(parser, AST_EMPTY_STMT, for_tok.line, for_tok.column, 0, ";"));
    } else {
        ASTNode *init = parse_for_clause_expr_or_stmt(parser, 1);
        ast_add_child(for_node, init);
        if (!match(parser, TOKEN_SEMICOLON)) {
            Token cur = peek(parser);
            char fbuf[64], msg[256];
            format_token_display(cur, fbuf, sizeof(fbuf));
            snprintf(msg, sizeof(msg), "Expected ';' after 'for' initialization clause, found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FOR_HEADER, cur.line, cur.column, cur.length,
                            "';'", fbuf, msg, "Use ';' between 'for' header clauses: for (init; cond; update).", 0);
            while (!check(parser, TOKEN_RIGHT_PAREN) && !check(parser, TOKEN_LEFT_BRACE) && !is_at_end(parser)) {
                advance(parser);
            }
            if (match(parser, TOKEN_RIGHT_PAREN)) {
                ast_add_child(for_node, parse_block(parser, "for body", 0));
                return for_node;
            }
        }
    }

    // 2. Condition clause
    if (match(parser, TOKEN_SEMICOLON)) {
        ast_add_child(for_node, create_ast_node(parser, AST_EMPTY_STMT, for_tok.line, for_tok.column, 0, ";"));
    } else {
        ASTNode *cond = parse_expression(parser, PREC_NONE);
        ast_add_child(for_node, cond);
        if (!match(parser, TOKEN_SEMICOLON)) {
            Token cur = peek(parser);
            char fbuf[64], msg[256];
            format_token_display(cur, fbuf, sizeof(fbuf));
            snprintf(msg, sizeof(msg), "Expected ';' after 'for' condition clause, found '%s'.", fbuf);
            emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FOR_HEADER, cur.line, cur.column, cur.length,
                            "';'", fbuf, msg, "Provide all three clauses in 'for (init; cond; update)'.", 0);
            while (!check(parser, TOKEN_RIGHT_PAREN) && !check(parser, TOKEN_LEFT_BRACE) && !is_at_end(parser)) {
                advance(parser);
            }
            if (match(parser, TOKEN_RIGHT_PAREN)) {
                ast_add_child(for_node, parse_block(parser, "for body", 0));
                return for_node;
            }
        }
    }

    // 3. Update clause
    if (check(parser, TOKEN_RIGHT_PAREN)) {
        ast_add_child(for_node, create_ast_node(parser, AST_EMPTY_STMT, for_tok.line, for_tok.column, 0, ""));
    } else {
        ASTNode *update = parse_for_clause_expr_or_stmt(parser, 0);
        ast_add_child(for_node, update);
        if (check(parser, TOKEN_SEMICOLON)) {
            Token extra = advance(parser);
            emit_diagnostic(parser, PARSE_ERROR_MALFORMED_FOR_HEADER, extra.line, extra.column, extra.length,
                            "')'", ";", "Unexpected extra ';' in 'for' loop header.",
                            "Remove the third ';' before ')'.", 0);
        }
    }

    consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "'for' header");

    ASTNode *body = parse_block(parser, "for body", 0);
    ast_add_child(for_node, body);
    return for_node;
}

static ASTNode *parse_while_stmt(Parser *parser) {
    Token while_tok = advance(parser);
    if (!match(parser, TOKEN_LEFT_PAREN)) {
        Token nxt = peek(parser);
        char fbuf[64], msg[256];
        format_token_display(nxt, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected '(' after 'while', found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, nxt.line, nxt.column, nxt.length,
                        "'('", fbuf, msg, "Enclose the condition in parentheses: while (condition) { ... }.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    ASTNode *cond = NULL;
    if (check(parser, TOKEN_RIGHT_PAREN)) {
        Token rp = advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_EXPRESSION, rp.line, rp.column, rp.length,
                        "condition", ")", "Empty condition in 'while' loop.",
                        "Provide a boolean condition inside 'while (...)'.", 0);
    } else {
        cond = parse_expression(parser, PREC_NONE);
        consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "while condition");
    }

    ASTNode *while_node = create_ast_node(parser, AST_WHILE_STMT, while_tok.line, while_tok.column, while_tok.length, "while");
    ast_add_child(while_node, cond);

    ASTNode *body = parse_block(parser, "while body", 0);
    ast_add_child(while_node, body);
    return while_node;
}

static ASTNode *parse_break_stmt(Parser *parser) {
    Token break_tok = advance(parser);
    ASTNode *node = create_ast_node(parser, AST_BREAK_STMT, break_tok.line, break_tok.column, break_tok.length, "break");
    finish_statement(parser, 0);
    return node;
}

static ASTNode *parse_return_stmt(Parser *parser) {
    Token ret_tok = advance(parser);
    ASTNode *ret_node = create_ast_node(parser, AST_RETURN_STMT, ret_tok.line, ret_tok.column, ret_tok.length, "return");

    Token next = peek(parser);
    if (next.type != TOKEN_NEWLINE && next.type != TOKEN_RIGHT_BRACE &&
        next.type != TOKEN_SEMICOLON && !is_at_end(parser)) {
        if (next.type == TOKEN_ERROR) {
            handle_lexical_error_recovery(parser);
            return ret_node;
        }
        if (is_wrong_line_comment(parser) || is_wrong_block_comment(parser)) {
            consume_wrong_comment_style(parser);
            return ret_node;
        }
        ASTNode *val = parse_expression(parser, PREC_NONE);
        ast_add_child(ret_node, val);
    }

    finish_statement(parser, 0);
    return ret_node;
}

static ASTNode *parse_try_catch(Parser *parser) {
    Token try_tok = advance(parser);
    ASTNode *try_block = parse_block(parser, "try block", 0);

    Token nxt_non_nl = peek_non_newline(parser, 0);
    if (!(nxt_non_nl.type == TOKEN_KEYWORD && token_lexeme_equals(nxt_non_nl, "catch"))) {
        emit_diagnostic(parser, PARSE_ERROR_INVALID_TRY_CATCH, try_tok.line, try_tok.column, try_tok.length,
                        "'catch'", "try", "'try' block must be followed by a 'catch' block.",
                        "Add 'catch (err) { ... }' after the 'try' block.", 0);
        return try_block;
    }
    skip_newlines(parser);
    advance(parser); // 'catch'

    if (!match(parser, TOKEN_LEFT_PAREN)) {
        Token cur = peek(parser);
        char fbuf[64], msg[256];
        format_token_display(cur, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Expected '(' after 'catch', found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_TRY_CATCH, cur.line, cur.column, cur.length,
                        "'('", fbuf, msg, "Write 'catch (err) { ... }'.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    Token err_name = peek(parser);
    if (err_name.type != TOKEN_IDENTIFIER) {
        char fbuf[64], msg[256];
        format_token_display(err_name, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Missing error variable name in 'catch (...)', found '%s'.", fbuf);
        emit_diagnostic(parser, PARSE_ERROR_EXPECTED_IDENTIFIER, err_name.line, err_name.column, err_name.length,
                        "error variable", fbuf, msg, "Provide an error identifier, e.g. 'catch (err)'.", 0);
    } else {
        advance(parser);
    }

    if (match(parser, TOKEN_COLON)) {
        Token col_tok = previous(parser);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_TRY_CATCH, col_tok.line, col_tok.column, col_tok.length,
                        "')'", ":", "'catch' parameter cannot have a type annotation.",
                        "Write 'catch (err)' without ': Type'.", 0);
        if (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser)) {
            parse_type(parser);
        }
    }

    consume(parser, TOKEN_RIGHT_PAREN, PARSE_ERROR_MISSING_RPAREN, "catch error parameter");

    ASTNode *catch_block = parse_block(parser, "catch block", 0);

    ASTNode *tc_node = create_ast_node(parser, AST_TRY_CATCH_STMT, try_tok.line, try_tok.column, try_tok.length, "try_catch");
    ast_add_child(tc_node, try_block);
    ASTNode *catch_node = create_ast_node(parser, AST_IDENTIFIER_EXPR, err_name.line, err_name.column, err_name.length, err_name.lexeme);
    ast_add_child(tc_node, catch_node);
    ast_add_child(tc_node, catch_block);
    return tc_node;
}

static ASTNode *parse_throw_stmt(Parser *parser) {
    Token throw_tok = advance(parser);
    if (is_missing_operand_boundary(peek(parser))) {
        emit_diagnostic(parser, PARSE_ERROR_MISSING_OPERAND, throw_tok.line, throw_tok.column, throw_tok.length,
                        "error expression", "throw", "'throw' requires a value expression.",
                        "Provide an error value after 'throw', e.g. 'throw \"error\"'.", 0);
        finish_statement(parser, 0);
        return NULL;
    }
    ASTNode *expr = parse_expression(parser, PREC_NONE);
    ASTNode *throw_node = create_ast_node(parser, AST_THROW_STMT, throw_tok.line, throw_tok.column, throw_tok.length, "throw");
    ast_add_child(throw_node, expr);
    finish_statement(parser, 0);
    return throw_node;
}

static ASTNode *parse_block(Parser *parser, const char *context_name, int is_track_body) {
    if (!check(parser, TOKEN_LEFT_BRACE)) {
        Token cur = peek(parser);
        char found_buf[64];
        format_token_display(cur, found_buf, sizeof(found_buf));
        char msg[256];
        char sugg[256];
        snprintf(msg, sizeof(msg), "Expected '{' to start %s, found '%s'.", context_name, found_buf);
        snprintf(sugg, sizeof(sugg), "Enclose the %s in curly braces '{ ... }'.", context_name);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_BLOCK_BRACES, cur.line, cur.column, cur.length,
                        "'{'", found_buf, msg, sugg, 0);
        return NULL;
    }

    Token lbrace = advance(parser);
    ASTNode *block = create_ast_node(parser, AST_BLOCK, lbrace.line, lbrace.column, lbrace.length, "block");

    int prev_track = parser->in_track;
    if (is_track_body) parser->in_track = 1;
    parser->block_depth++;

    while (!check(parser, TOKEN_RIGHT_BRACE) && !is_at_end(parser)) {
        skip_newlines(parser);
        if (check(parser, TOKEN_RIGHT_BRACE) || is_at_end(parser)) break;

        int before_index = parser->current_index;
        ASTNode *stmt = parse_statement(parser, 0);
        if (stmt) {
            ast_add_child(block, stmt);
        } else if (parser->panic_mode) {
            synchronize_line_or_block(parser);
        }
        if (parser->current_index == before_index && !is_at_end(parser)) {
            advance(parser);
        }
    }

    parser->block_depth--;
    parser->in_track = prev_track;

    if (is_at_end(parser)) {
        char msg[256];
        char sugg[256];
        snprintf(msg, sizeof(msg), "Unexpected end of file inside unclosed block opened on line %d.", lbrace.line);
        snprintf(sugg, sizeof(sugg), "Add '}' to close the unclosed block opened on line %d.", lbrace.line);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_EOF_IN_BLOCK, lbrace.line, lbrace.column, 1,
                        "'}'", "EOF", msg, sugg, 0);
    } else {
        consume(parser, TOKEN_RIGHT_BRACE, PARSE_ERROR_MISSING_RBRACE, context_name);
    }

    return block;
}

// ---------------------------------------------------------------------------
// General Statement Dispatcher
// ---------------------------------------------------------------------------

static ASTNode *parse_statement(Parser *parser, int allow_for_header) {
    (void)allow_for_header;
    parser->line_had_lex_error = 0;
    parser->panic_mode = 0;
    skip_newlines(parser);
    Token current = peek(parser);

    if (current.type == TOKEN_EOF || current.type == TOKEN_RIGHT_BRACE) {
        return NULL;
    }

    if (current.type == TOKEN_ERROR) {
        handle_lexical_error_recovery(parser);
        return NULL;
    }

    // Wrong comment style at statement start (// or /*)
    if (is_wrong_line_comment(parser) || is_wrong_block_comment(parser)) {
        consume_wrong_comment_style(parser);
        return NULL;
    }

    // Semicolon outside 'for' header is an error
    if (current.type == TOKEN_SEMICOLON) {
        advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_SEMICOLON, current.line, current.column, current.length,
                        "newline", ";",
                        "Unexpected ';' — Kora statements are separated by newlines, not semicolons.",
                        "Remove ';'.", 0);
        return NULL;
    }

    // Stray closing delimiters or punctuation at statement start
    if (current.type == TOKEN_RIGHT_PAREN) {
        advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_RPAREN, current.line, current.column, current.length,
                        "statement", ")", "Unmatched ')' — no matching opening '('.",
                        "Remove the extra ')'.", 0);
        skip_to_next_line(parser);
        return NULL;
    }
    if (current.type == TOKEN_RIGHT_BRACKET) {
        advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_MISSING_RBRACKET, current.line, current.column, current.length,
                        "statement", "]", "Unmatched ']' — no matching opening '['.",
                        "Remove the extra ']'.", 0);
        skip_to_next_line(parser);
        return NULL;
    }
    if (current.type == TOKEN_COLON || current.type == TOKEN_COMMA) {
        advance(parser);
        char found_buf[64];
        copy_lexeme_token(current, found_buf, sizeof(found_buf));
        char msg[256];
        snprintf(msg, sizeof(msg), "Unexpected token '%s' at start of statement.", found_buf);
        emit_diagnostic(parser, PARSE_ERROR_UNEXPECTED_TOKEN, current.line, current.column, current.length,
                        "statement", found_buf, msg, "Remove this unexpected token.", 0);
        skip_to_next_line(parser);
        return NULL;
    }

    // Nested Block: '{' ... '}'
    if (check(parser, TOKEN_LEFT_BRACE)) {
        return parse_block(parser, "nested block", 0);
    }

    // Stray 'else' without 'if'
    if (current.type == TOKEN_KEYWORD && token_lexeme_equals(current, "else")) {
        Token else_tok = advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_ELSE_WITHOUT_IF, else_tok.line, else_tok.column, else_tok.length,
                        NULL, "else", NULL, NULL, 0);
        if (check(parser, TOKEN_LEFT_BRACE)) {
            parse_block(parser, "else block", 0);
        } else {
            skip_to_next_line(parser);
        }
        return NULL;
    }

    // Stray 'catch' without 'try'
    if (current.type == TOKEN_KEYWORD && token_lexeme_equals(current, "catch")) {
        Token catch_tok = advance(parser);
        emit_diagnostic(parser, PARSE_ERROR_INVALID_TRY_CATCH, catch_tok.line, catch_tok.column, catch_tok.length,
                        "'try'", "catch", "'catch' without matching 'try' block.",
                        "Add a 'try { ... }' block before 'catch'.", 0);
        if (match(parser, TOKEN_LEFT_PAREN)) {
            while (!check(parser, TOKEN_RIGHT_PAREN) && !is_at_end(parser)) advance(parser);
            match(parser, TOKEN_RIGHT_PAREN);
        }
        if (check(parser, TOKEN_LEFT_BRACE)) {
            parse_block(parser, "catch block", 0);
        }
        return NULL;
    }

    // Declarations & Keywords
    if (current.type == TOKEN_KEYWORD) {
        if (token_lexeme_equals(current, "let") || token_lexeme_equals(current, "const") || token_lexeme_equals(current, "auto")) {
            return parse_var_decl(parser, 0);
        }
        if (token_lexeme_equals(current, "struct")) {
            return parse_struct_decl(parser);
        }
        if (token_lexeme_equals(current, "function") || token_lexeme_equals(current, "fn") || token_lexeme_equals(current, "pure")) {
            return parse_function_decl(parser);
        }
        if (token_lexeme_equals(current, "verse")) {
            return parse_verse_decl(parser);
        }
        if (token_lexeme_equals(current, "class")) {
            return parse_class_decl(parser);
        }
        if (token_lexeme_equals(current, "track")) {
            return parse_track_decl(parser);
        }
        if (token_lexeme_equals(current, "tempo") || token_lexeme_equals(current, "volume") || token_lexeme_equals(current, "beat")) {
            return parse_music_setting(parser);
        }
        if (token_lexeme_equals(current, "add")) {
            return parse_music_add(parser);
        }
        if (token_lexeme_equals(current, "synch")) {
            return parse_synch(parser);
        }
        if (token_lexeme_equals(current, "if")) {
            return parse_if_stmt(parser);
        }
        if (token_lexeme_equals(current, "for")) {
            return parse_for_stmt(parser);
        }
        if (token_lexeme_equals(current, "while")) {
            return parse_while_stmt(parser);
        }
        if (token_lexeme_equals(current, "break")) {
            return parse_break_stmt(parser);
        }
        if (token_lexeme_equals(current, "return")) {
            return parse_return_stmt(parser);
        }
        if (token_lexeme_equals(current, "try")) {
            return parse_try_catch(parser);
        }
        if (token_lexeme_equals(current, "throw")) {
            return parse_throw_stmt(parser);
        }
    }

    // C-style type-first variable declaration: int x = 10
    if (current.type == TOKEN_TYPE && peek_at(parser, 1).type == TOKEN_IDENTIFIER) {
        return parse_var_decl(parser, 0);
    }

    if (detect_variable_keyword_typo(parser)) {
        return NULL;
    }

    // Expression / Assignment Statement / IncDec Statement
    ASTNode *lhs = parse_expression(parser, PREC_NONE);
    if (!lhs) {
        return NULL;
    }

    if (parser->line_had_lex_error) {
        skip_to_next_line(parser);
        return lhs;
    }

    Token next = peek(parser);

    // Statement-level Assignment: Target AssignOp Expr
    if (is_assign_op_token(next.type)) {
        Token op = advance(parser);
        if (lhs->type != AST_IDENTIFIER_EXPR && lhs->type != AST_MEMBER_EXPR && lhs->type != AST_INDEX_EXPR) {
            char op_buf[32];
            copy_lexeme_token(op, op_buf, sizeof(op_buf));
            emit_diagnostic(parser, PARSE_ERROR_INVALID_ASSIGNMENT_TARGET, lhs->line, lhs->column, lhs->length,
                            "valid target", op_buf, "Invalid assignment target.",
                            "The left-hand side of assignment must be a variable, field access, or indexed element.", 0);
        }

        if (is_missing_operand_boundary(peek(parser))) {
            emit_missing_operand_error(parser, op, "right operand");
            finish_statement(parser, 0);
            return lhs;
        }
        if (peek(parser).type == TOKEN_ERROR) {
            handle_lexical_error_recovery(parser);
            return lhs;
        }
        if (is_wrong_line_comment(parser) || is_wrong_block_comment(parser)) {
            consume_wrong_comment_style(parser);
            return lhs;
        }

        ASTNode *rhs = parse_expression(parser, PREC_NONE);
        ASTNode *assign = create_ast_node(parser, AST_ASSIGN_STMT, op.line, op.column, op.length, op.lexeme);
        ast_add_child(assign, lhs);
        ast_add_child(assign, rhs);
        finish_statement(parser, 0);
        return assign;
    }

    // Statement-level Postfix ++ / --
    if (next.type == TOKEN_INCREMENT || next.type == TOKEN_DECREMENT) {
        Token op = advance(parser);
        if (lhs->type != AST_IDENTIFIER_EXPR && lhs->type != AST_MEMBER_EXPR && lhs->type != AST_INDEX_EXPR) {
            char op_buf[32];
            copy_lexeme_token(op, op_buf, sizeof(op_buf));
            emit_diagnostic(parser, PARSE_ERROR_INVALID_ASSIGNMENT_TARGET, lhs->line, lhs->column, lhs->length,
                            "variable target", op_buf, "Invalid operand for increment/decrement operator.",
                            "Target must be a variable, member access, or indexed element.", 0);
        }
        ASTNode *inc = create_ast_node(parser, AST_INCDEC_STMT, op.line, op.column, op.length, op.lexeme);
        ast_add_child(inc, lhs);
        finish_statement(parser, 0);
        return inc;
    }

    finish_statement(parser, 0);
    return lhs;
}

// ---------------------------------------------------------------------------
// Public Parser API
// ---------------------------------------------------------------------------

void parser_init(Parser *parser) {
    memset(parser, 0, sizeof(Parser));
    parser->current_line_num = 1;
}

void parser_free(Parser *parser) {
    if (parser->tokens) {
        free(parser->tokens);
        parser->tokens = NULL;
    }
    if (parser->diagnostics) {
        free(parser->diagnostics);
        parser->diagnostics = NULL;
    }
    ASTNode *node = parser->ast_head;
    while (node) {
        ASTNode *next = node->next;
        if (node->children) {
            free(node->children);
        }
        free(node);
        node = next;
    }
    parser->ast_head = NULL;
    parser->ast_node_count = 0;
    parser->token_count = 0;
    parser->token_capacity = 0;
    parser->diagnostic_count = 0;
    parser->diagnostic_capacity = 0;
}

int parser_feed_source(Parser *parser, const char *source) {
    parser->source = source;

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

        // Emit lexical error diagnostics, and KEEP TOKEN_ERROR in the stream for line recovery
        if (tok.type == TOKEN_ERROR) {
            char lexeme_buf[64];
            copy_lexeme_token(tok, lexeme_buf, sizeof(lexeme_buf));
            if (tok.error_code == LEX_ERROR_UNEXPECTED_CHARACTER && tok.length == 1 && tok.lexeme && tok.lexeme[0] == '~') {
                emit_diagnostic(parser, PARSE_ERROR_LEXICAL, tok.line, tok.column, tok.length,
                                "valid token", "~",
                                "Invalid '~'.",
                                "Use '~~' for a line comment or '~* ... *~' for a block comment.", 1);
            } else {
                emit_diagnostic(parser, PARSE_ERROR_LEXICAL, tok.line, tok.column, tok.length,
                                "valid token", lexeme_buf,
                                lexical_error_message(tok.error_code),
                                lexical_error_suggestion(tok.error_code), 1);
            }
        }

        if (parser->token_count >= parser->token_capacity) {
            int new_cap = (parser->token_capacity == 0) ? 64 : parser->token_capacity * 2;
            Token *new_arr = (Token *)realloc(parser->tokens, sizeof(Token) * new_cap);
            if (!new_arr) return 0;
            parser->tokens = new_arr;
            parser->token_capacity = new_cap;
        }
        parser->tokens[parser->token_count++] = tok;

    } while (tok.type != TOKEN_EOF);

    return 1;
}

ASTNode *parser_parse_program(Parser *parser) {
    ASTNode *program = create_ast_node(parser, AST_PROGRAM, 1, 1, 0, "program");

    while (!is_at_end(parser)) {
        skip_newlines(parser);
        if (is_at_end(parser)) break;

        int before_index = parser->current_index;
        ASTNode *item = parse_statement(parser, 0);
        if (item) {
            ast_add_child(program, item);
        } else if (parser->panic_mode) {
            synchronize_line_or_block(parser);
        }
        if (parser->current_index == before_index && !is_at_end(parser)) {
            advance(parser);
        }
    }

    return program;
}
