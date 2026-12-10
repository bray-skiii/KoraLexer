#include "semantic.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Diagnostic Helpers
 * ========================================================================= */

static int append_diagnostic(
    SemanticResult *result,
    const char *code,
    const char *message,
    const char *suggestion,
    const ASTNode *node
) {
    if (result->diagnostic_count == result->diagnostic_capacity) {
        size_t new_capacity = result->diagnostic_capacity == 0
            ? 8
            : result->diagnostic_capacity * 2;
        if (new_capacity < result->diagnostic_capacity ||
            new_capacity > SIZE_MAX / sizeof(*result->diagnostics)) {
            return 0;
        }

        SemanticDiagnostic *new_diagnostics = (SemanticDiagnostic *)realloc(
            result->diagnostics,
            new_capacity * sizeof(*result->diagnostics)
        );
        if (!new_diagnostics) {
            return 0;
        }
        result->diagnostics = new_diagnostics;
        result->diagnostic_capacity = new_capacity;
    }

    SemanticDiagnostic *diagnostic =
        &result->diagnostics[result->diagnostic_count++];
    memset(diagnostic, 0, sizeof(*diagnostic));
    snprintf(diagnostic->code, sizeof(diagnostic->code), "%s", code);
    snprintf(diagnostic->message, sizeof(diagnostic->message), "%s", message);
    snprintf(diagnostic->suggestion, sizeof(diagnostic->suggestion), "%s", suggestion);
    diagnostic->line = node && node->line > 0 ? node->line : 1;
    diagnostic->column = node && node->column > 0 ? node->column : 1;
    diagnostic->length = node && node->length > 0 ? node->length : 1;
    return 1;
}

static void extract_node_name(const ASTNode *node, char *buf, size_t buf_size) {
    if (!buf || buf_size == 0) return;
    buf[0] = '\0';
    if (!node || !node->lexeme) return;

    int len = node->name_length > 0 ? node->name_length : node->length;
    if (len <= 0) return;
    if ((size_t)len >= buf_size) len = (int)buf_size - 1;
    memcpy(buf, node->lexeme, (size_t)len);
    buf[len] = '\0';
}

static int node_name_equals(const ASTNode *node, const char *str) {
    if (!node || !node->lexeme || !str) return 0;
    int len = node->name_length > 0 ? node->name_length : node->length;
    size_t slen = strlen(str);
    return len == (int)slen && memcmp(node->lexeme, str, slen) == 0;
}

static int is_main_class(const ASTNode *node) {
    static const char name[] = "Main";
    const size_t name_length = sizeof(name) - 1;

    if (!node || node->type != AST_CLASS_DECL || !node->lexeme) {
        return 0;
    }
    if (node->name_length > 0) {
        return node->name_length == (int)name_length &&
            memcmp(node->lexeme, name, name_length) == 0;
    }
    return strncmp(node->lexeme, name, name_length) == 0 &&
        !is_identifier_part(node->lexeme[name_length]);
}

/* =========================================================================
 * Type System
 * ========================================================================= */

typedef enum {
    TY_UNKNOWN = 0,
    TY_VOID,
    TY_INT,
    TY_FLOAT,
    TY_BOOLEAN,
    TY_STRING,
    TY_CHAR,
    TY_PITCH,
    TY_INTERVAL,
    TY_LIST,
    TY_STRUCT,
    TY_CLASS,
    TY_FUNCTION,
    TY_ERROR_OBJ,
    TY_MUSIC_ITEM,
    TY_NOTE_LENGTH,
    TY_TYPE_VALUE
} TypeKind;

typedef struct SemType SemType;

struct SemType {
    TypeKind kind;
    char name[64];         /* struct / class name */
    SemType *elem;         /* TY_LIST element type */
    SemType **params;      /* TY_FUNCTION param types */
    int param_count;
    SemType *ret;          /* TY_FUNCTION return type */
    int is_pure;
    SemType *next_alloc;   /* arena linked list */
};

typedef struct StructField {
    char name[64];
    SemType *type;
} StructField;

typedef enum {
    SYM_VAR,
    SYM_FUNC,
    SYM_STRUCT,
    SYM_VERSE,
    SYM_CLASS,
    SYM_LENGTH
} SymKind;

typedef struct Symbol {
    SymKind kind;
    char name[64];
    SemType *type;
    int is_const;
    int is_global;
    int is_param;
    int is_builtin;
    int is_pure;
    int being_checked;     /* recursion guard for structs/verses */
    StructField *fields;
    int field_count;
    char **param_names;
    SemType **param_types;
    int param_count;
    const ASTNode *decl;
    struct Symbol *next;
} Symbol;

typedef struct Scope {
    Symbol *symbols;
    struct Scope *parent;
} Scope;

typedef struct {
    SemanticResult *result;
    Scope *global_scope;
    Scope *current_scope;
    SemType *type_arena;
    Symbol *sym_arena;
    Scope *scope_arena;

    /* Current analysis context */
    int in_function;
    int in_pure_function;
    SemType *current_return_type;
    int loop_depth;
    int in_pipeline_stage;
    SemType *pipeline_input_type;
    int in_verse;
    int in_class;
    int in_class_body;
    int in_main_class;
    int in_track;
    const Symbol *current_verse;

    /* Per-class / per-track duplicate setting & track tracking */
    int seen_tempo;
    int seen_volume;
    int seen_beat;
    char track_names[64][64];
    int track_count;
    char synch_pairs[64][2][64];
    int synch_pair_count;
    int oom;
} SemCtx;

static SemType *alloc_type(SemCtx *ctx, TypeKind kind) {
    SemType *t = (SemType *)calloc(1, sizeof(SemType));
    if (!t) {
        ctx->oom = 1;
        return NULL;
    }
    t->kind = kind;
    t->next_alloc = ctx->type_arena;
    ctx->type_arena = t;
    return t;
}

static SemType *prim_type(SemCtx *ctx, TypeKind kind) {
    return alloc_type(ctx, kind);
}

static SemType *list_type(SemCtx *ctx, SemType *elem) {
    SemType *t = alloc_type(ctx, TY_LIST);
    if (t) t->elem = elem;
    return t;
}

static SemType *named_type(SemCtx *ctx, TypeKind kind, const char *name) {
    SemType *t = alloc_type(ctx, kind);
    if (t && name) {
        snprintf(t->name, sizeof(t->name), "%s", name);
    }
    return t;
}

static void format_type(const SemType *t, char *buf, size_t size) {
    if (!t || t->kind == TY_UNKNOWN) {
        snprintf(buf, size, "unknown");
        return;
    }
    switch (t->kind) {
        case TY_VOID: snprintf(buf, size, "void"); break;
        case TY_INT: snprintf(buf, size, "int"); break;
        case TY_FLOAT: snprintf(buf, size, "float"); break;
        case TY_BOOLEAN: snprintf(buf, size, "boolean"); break;
        case TY_STRING: snprintf(buf, size, "String"); break;
        case TY_CHAR: snprintf(buf, size, "char"); break;
        case TY_PITCH: snprintf(buf, size, "pitch"); break;
        case TY_INTERVAL: snprintf(buf, size, "interval"); break;
        case TY_ERROR_OBJ: snprintf(buf, size, "Error"); break;
        case TY_MUSIC_ITEM: snprintf(buf, size, "MusicItem"); break;
        case TY_NOTE_LENGTH: snprintf(buf, size, "length"); break;
        case TY_TYPE_VALUE: snprintf(buf, size, "type"); break;
        case TY_STRUCT:
        case TY_CLASS:
            snprintf(buf, size, "%s", t->name[0] ? t->name : "object");
            break;
        case TY_LIST: {
            char inner[64];
            format_type(t->elem, inner, sizeof(inner));
            snprintf(buf, size, "[%s]", inner);
            break;
        }
        case TY_FUNCTION: {
            char tmp[256];
            size_t pos = 0;
            pos += (size_t)snprintf(tmp + pos, sizeof(tmp) - pos, "function(");
            for (int i = 0; i < t->param_count && pos < sizeof(tmp) - 4; i++) {
                char pbuf[64];
                format_type(t->params[i], pbuf, sizeof(pbuf));
                if (i > 0) pos += (size_t)snprintf(tmp + pos, sizeof(tmp) - pos, ", ");
                pos += (size_t)snprintf(tmp + pos, sizeof(tmp) - pos, "%s", pbuf);
            }
            pos += (size_t)snprintf(tmp + pos, sizeof(tmp) - pos, ")");
            if (t->ret && t->ret->kind != TY_VOID) {
                char rbuf[64];
                format_type(t->ret, rbuf, sizeof(rbuf));
                snprintf(tmp + pos, sizeof(tmp) - pos, " -> %s", rbuf);
            }
            snprintf(buf, size, "%s", tmp);
            break;
        }
        default:
            snprintf(buf, size, "unknown");
            break;
    }
}

static int types_equal(const SemType *a, const SemType *b) {
    if (!a || !b) return 1;
    if (a->kind == TY_UNKNOWN || b->kind == TY_UNKNOWN) return 1;
    if (a->kind != b->kind) return 0;

    switch (a->kind) {
        case TY_LIST:
            if (!a->elem || !b->elem) return 1; /* empty [] matches any [T] */
            return types_equal(a->elem, b->elem);
        case TY_STRUCT:
        case TY_CLASS:
            return strcmp(a->name, b->name) == 0;
        case TY_FUNCTION: {
            if (a->param_count != b->param_count) return 0;
            for (int i = 0; i < a->param_count; i++) {
                if (!types_equal(a->params[i], b->params[i])) return 0;
            }
            const SemType *ra = a->ret;
            const SemType *rb = b->ret;
            TypeKind ka = ra ? ra->kind : TY_VOID;
            TypeKind kb = rb ? rb->kind : TY_VOID;
            if (ka == TY_UNKNOWN || kb == TY_UNKNOWN) return 1;
            if (ka != kb) return 0;
            if (ka == TY_VOID) return 1;
            return types_equal(ra, rb);
        }
        default:
            return 1;
    }
}

/* =========================================================================
 * Scope & Symbol Management
 * ========================================================================= */

static Scope *push_scope(SemCtx *ctx) {
    Scope *s = (Scope *)calloc(1, sizeof(Scope));
    if (!s) {
        ctx->oom = 1;
        return ctx->current_scope;
    }
    s->parent = ctx->current_scope;
    ctx->current_scope = s;
    return s;
}

static void pop_scope(SemCtx *ctx, Scope *saved) {
    if (ctx->current_scope && ctx->current_scope != saved) {
        Scope *top = ctx->current_scope;
        ctx->current_scope = top->parent;
        free(top);
    } else if (saved) {
        ctx->current_scope = saved;
    }
}

static Symbol *lookup_in_scope(Scope *s, const char *name) {
    for (Symbol *sym = s ? s->symbols : NULL; sym; sym = sym->next) {
        if (strcmp(sym->name, name) == 0) return sym;
    }
    return NULL;
}

static Symbol *lookup_symbol(Scope *s, const char *name) {
    for (Scope *cur = s; cur; cur = cur->parent) {
        Symbol *found = lookup_in_scope(cur, name);
        if (found) return found;
    }
    return NULL;
}

static Symbol *add_symbol(SemCtx *ctx, Scope *s, SymKind kind, const char *name, SemType *type) {
    Symbol *sym = (Symbol *)calloc(1, sizeof(Symbol));
    if (!sym) {
        ctx->oom = 1;
        return NULL;
    }
    sym->kind = kind;
    snprintf(sym->name, sizeof(sym->name), "%s", name);
    sym->type = type;
    sym->is_global = (s == ctx->global_scope);
    sym->next = s->symbols;
    s->symbols = sym;
    return sym;
}

static void free_all_symbols(Scope *s) {
    while (s) {
        Symbol *sym = s->symbols;
        while (sym) {
            Symbol *next_sym = sym->next;
            free(sym->fields);
            if (sym->param_names) {
                for (int i = 0; i < sym->param_count; i++) free(sym->param_names[i]);
                free(sym->param_names);
            }
            free(sym->param_types);
            free(sym);
            sym = next_sym;
        }
        Scope *parent = s->parent;
        free(s);
        s = parent;
    }
}

static void emit_sem(SemCtx *ctx, const char *code, const char *msg, const char *sugg, const ASTNode *node) {
    if (!append_diagnostic(ctx->result, code, msg, sugg, node)) {
        ctx->oom = 1;
    }
}

/* =========================================================================
 * Builtins & Type Resolution
 * ========================================================================= */

static void register_builtins(SemCtx *ctx) {
    static const char *lengths[] = {
        "whole", "half", "quarter", "eighth", "sixteenth", NULL
    };
    for (int i = 0; lengths[i]; i++) {
        Symbol *s = add_symbol(ctx, ctx->global_scope, SYM_LENGTH, lengths[i], prim_type(ctx, TY_NOTE_LENGTH));
        if (s) s->is_builtin = 1;
    }

    const char *fns[] = { "print", "convert", "note", "silence", "repeat", NULL };
    for (int i = 0; fns[i]; i++) {
        Symbol *s = add_symbol(ctx, ctx->global_scope, SYM_FUNC, fns[i], NULL);
        if (s) {
            s->is_builtin = 1;
            s->is_pure = (strcmp(fns[i], "convert") == 0);
        }
    }
}

static SemType *resolve_type_node(SemCtx *ctx, const ASTNode *node) {
    if (!node) return prim_type(ctx, TY_UNKNOWN);

    if (node->type == AST_ARRAY_EXPR) {
        if (node->child_count < 1 || !node->children[0]) {
            return list_type(ctx, prim_type(ctx, TY_UNKNOWN));
        }
        SemType *elem = resolve_type_node(ctx, node->children[0]);
        return list_type(ctx, elem);
    }

    if (node->type == AST_FUNCTION_DECL) {
        SemType *ft = alloc_type(ctx, TY_FUNCTION);
        if (!ft) return NULL;
        int has_ret = 0;
        int pcount = node->child_count;
        if (pcount > 0 && node->children[pcount - 1] &&
            (node->children[pcount - 1]->flags & AST_FLAG_RET_TYPE)) {
            has_ret = 1;
            pcount--;
        }
        ft->param_count = pcount;
        if (pcount > 0) {
            ft->params = (SemType **)calloc((size_t)pcount, sizeof(SemType *));
            if (!ft->params) {
                ctx->oom = 1;
                return ft;
            }
            for (int i = 0; i < pcount; i++) {
                ft->params[i] = resolve_type_node(ctx, node->children[i]);
            }
        }
        if (has_ret) {
            ft->ret = resolve_type_node(ctx, node->children[pcount]);
        } else {
            ft->ret = prim_type(ctx, TY_VOID);
        }
        return ft;
    }

    char name[64];
    extract_node_name(node, name, sizeof(name));
    if (strcmp(name, "int") == 0) return prim_type(ctx, TY_INT);
    if (strcmp(name, "float") == 0) return prim_type(ctx, TY_FLOAT);
    if (strcmp(name, "boolean") == 0) return prim_type(ctx, TY_BOOLEAN);
    if (strcmp(name, "String") == 0) return prim_type(ctx, TY_STRING);
    if (strcmp(name, "char") == 0) return prim_type(ctx, TY_CHAR);
    if (strcmp(name, "pitch") == 0) return prim_type(ctx, TY_PITCH);
    if (strcmp(name, "interval") == 0) return prim_type(ctx, TY_INTERVAL);

    Symbol *sym = lookup_symbol(ctx->global_scope, name);
    if (sym && sym->kind == SYM_STRUCT) {
        return named_type(ctx, TY_STRUCT, name);
    }
    if (sym && sym->kind == SYM_CLASS) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Class '%s' cannot be used as a type annotation.", name);
        emit_sem(ctx, "SEM005", msg, "Use a built-in type, a struct name, or omit the type annotation.", node);
        return prim_type(ctx, TY_UNKNOWN);
    }

    char msg[256];
    snprintf(msg, sizeof(msg), "Unknown type '%s'.", name);
    emit_sem(ctx, "SEM005", msg, "Use a valid built-in type (int, float, boolean, String, pitch, interval) or a declared struct.", node);
    return prim_type(ctx, TY_UNKNOWN);
}

/* =========================================================================
 * Forward Declarations
 * ========================================================================= */

static SemType *analyze_expr(SemCtx *ctx, const ASTNode *node, const SemType *expected);
static int analyze_stmt(SemCtx *ctx, const ASTNode *node, int *guaranteed_return);
static int analyze_block(SemCtx *ctx, const ASTNode *block, int new_scope, int *guaranteed_return);

/* =========================================================================
 * Constant Integer Evaluation (for tempo/volume/beat/repeat bounds)
 * ========================================================================= */

static int eval_const_int(const ASTNode *node, long long *out) {
    if (!node) return 0;
    if (node->type == AST_LITERAL_EXPR && node->token_type == TOKEN_INTEGER) {
        char buf[64];
        extract_node_name(node, buf, sizeof(buf));
        char *end = NULL;
        long long v = strtoll(buf, &end, 10);
        if (end && *end == '\0') {
            *out = v;
            return 1;
        }
    }
    if (node->type == AST_UNARY_EXPR && node->child_count == 1) {
        long long v = 0;
        if (eval_const_int(node->children[0], &v)) {
            if (node_name_equals(node, "-")) { *out = -v; return 1; }
            if (node_name_equals(node, "+")) { *out = v; return 1; }
        }
    }
    return 0;
}

static void check_setting_range(SemCtx *ctx, const char *setting, const ASTNode *val_node, SemType *val_type, int allow_high_volume) {
    if (!val_type || val_type->kind == TY_UNKNOWN) return;
    if (val_type->kind != TY_INT) {
        char got[64], msg[256];
        format_type(val_type, got, sizeof(got));
        snprintf(msg, sizeof(msg), "'%s' expects an 'int' value, got '%s'.", setting, got);
        emit_sem(ctx, "SEM012", msg, "Provide an integer value.", val_node);
        return;
    }
    long long v = 0;
    if (!eval_const_int(val_node, &v)) return;
    if (strcmp(setting, "tempo") == 0) {
        if (v < 1 || v > 250) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Tempo value %lld is out of range (expected 1 to 250).", v);
            emit_sem(ctx, "SEM016", msg, "Use a tempo between 1 and 250 BPM.", val_node);
        }
    } else if (strcmp(setting, "volume") == 0) {
        if (!allow_high_volume && (v < 0 || v > 100)) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Volume value %lld is out of range (expected 0 to 100).", v);
            emit_sem(ctx, "SEM016", msg, "Use a volume between 0 and 100.", val_node);
        } else if (allow_high_volume && v < 0) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Volume value %lld cannot be negative.", v);
            emit_sem(ctx, "SEM016", msg, "Use a non-negative volume.", val_node);
        }
    } else if (strcmp(setting, "beat") == 0) {
        if (v < 1 || v > 32) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Beat value %lld is out of range (expected 1 to 32).", v);
            emit_sem(ctx, "SEM016", msg, "Use a positive beat value between 1 and 32.", val_node);
        }
    }
}

/* =========================================================================
 * Builtin Call Validation (print, convert, note, silence, repeat)
 * ========================================================================= */

static SemType *check_builtin_call(SemCtx *ctx, const char *name, const ASTNode *call_node) {
    int argc = call_node->child_count - 1;

    if (strcmp(name, "print") == 0) {
        if (ctx->in_pure_function) {
            emit_sem(ctx, "SEM014", "Cannot call 'print' inside a 'pure' function.", "Remove 'print' or remove the 'pure' modifier.", call_node);
        }
        if (argc != 1) {
            char msg[256];
            snprintf(msg, sizeof(msg), "'print' expects 1 argument, got %d.", argc);
            emit_sem(ctx, "SEM013", msg, "Pass a single expression to 'print(...)'.", call_node);
        }
        for (int i = 1; i < call_node->child_count; i++) {
            const ASTNode *arg = call_node->children[i];
            if (arg && (arg->flags & AST_FLAG_NAMED_ARG)) {
                emit_sem(ctx, "SEM013", "'print' does not accept named arguments.", "Pass a positional argument to 'print(...)'.", arg);
                if (arg->child_count > 0) analyze_expr(ctx, arg->children[0], NULL);
            } else {
                SemType *at = analyze_expr(ctx, arg, NULL);
                if (at && at->kind == TY_VOID) {
                    emit_sem(ctx, "SEM012", "Cannot pass a 'void' expression to 'print'.", "Pass a value-producing expression.", arg);
                }
            }
        }
        return prim_type(ctx, TY_VOID);
    }

    if (strcmp(name, "convert") == 0) {
        if (argc != 2) {
            char msg[256];
            snprintf(msg, sizeof(msg), "'convert' expects 2 arguments (value and target type), got %d.", argc);
            emit_sem(ctx, "SEM013", msg, "Write 'convert(value=..., <type>)'.", call_node);
            for (int i = 1; i < call_node->child_count; i++) {
                const ASTNode *arg = call_node->children[i];
                if (arg && !(arg->flags & AST_FLAG_TYPE_NODE)) {
                    if (arg->flags & AST_FLAG_NAMED_ARG && arg->child_count > 0) {
                        analyze_expr(ctx, arg->children[0], NULL);
                    } else {
                        analyze_expr(ctx, arg, NULL);
                    }
                }
            }
            return prim_type(ctx, TY_UNKNOWN);
        }
        int seen_value = 0;
        SemType *target_type = prim_type(ctx, TY_UNKNOWN);
        for (int i = 1; i < call_node->child_count; i++) {
            const ASTNode *arg = call_node->children[i];
            if (arg && (arg->flags & AST_FLAG_NAMED_ARG)) {
                char aname[64];
                extract_node_name(arg, aname, sizeof(aname));
                if (strcmp(aname, "value") != 0) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Unknown named argument '%s' in 'convert'.", aname);
                    emit_sem(ctx, "SEM013", msg, "Use 'value=...' for the value argument.", arg);
                } else if (seen_value) {
                    emit_sem(ctx, "SEM013", "Duplicate named argument 'value' in 'convert'.", "Pass 'value=...' only once.", arg);
                }
                seen_value = 1;
                if (arg->child_count > 0) analyze_expr(ctx, arg->children[0], NULL);
            } else if (i == 1) {
                seen_value = 1;
                analyze_expr(ctx, arg, NULL);
            } else if (arg && (arg->flags & AST_FLAG_TYPE_NODE)) {
                target_type = resolve_type_node(ctx, arg);
            } else if (arg && arg->type == AST_IDENTIFIER_EXPR) {
                /* e.g. convert(value=3.5, Strin) or convert(value=3.5, ghost) */
                target_type = resolve_type_node(ctx, arg);
            } else {
                emit_sem(ctx, "SEM013", "Second argument to 'convert' must be a type.", "Pass a valid type as the second argument, e.g. 'int'.", arg);
                analyze_expr(ctx, arg, NULL);
            }
        }
        return target_type;
    }

    if (strcmp(name, "note") == 0) {
        if (argc != 2) {
            char msg[256];
            snprintf(msg, sizeof(msg), "'note' expects 2 arguments (pitch, length), got %d.", argc);
            emit_sem(ctx, "SEM013", msg, "Write 'note(pitch, length)'.", call_node);
        }
        int seen_pitch = 0, seen_len = 0;
        for (int i = 1; i < call_node->child_count; i++) {
            const ASTNode *arg = call_node->children[i];
            if (arg && (arg->flags & AST_FLAG_NAMED_ARG)) {
                char aname[64];
                extract_node_name(arg, aname, sizeof(aname));
                const ASTNode *val = arg->child_count > 0 ? arg->children[0] : NULL;
                SemType *vt = analyze_expr(ctx, val, NULL);
                if (strcmp(aname, "pitch") == 0) {
                    if (seen_pitch) emit_sem(ctx, "SEM013", "Duplicate named argument 'pitch' in 'note'.", "Provide 'pitch' only once.", arg);
                    seen_pitch = 1;
                    if (vt && vt->kind != TY_UNKNOWN && vt->kind != TY_PITCH) {
                        char got[64], msg[256];
                        format_type(vt, got, sizeof(got));
                        snprintf(msg, sizeof(msg), "'note' argument 'pitch' expects 'pitch', got '%s'.", got);
                        emit_sem(ctx, "SEM012", msg, "Pass a pitch value (e.g. C4 or root).", val);
                    }
                } else if (strcmp(aname, "length") == 0) {
                    if (seen_len) emit_sem(ctx, "SEM013", "Duplicate named argument 'length' in 'note'.", "Provide 'length' only once.", arg);
                    seen_len = 1;
                    if (vt && vt->kind != TY_UNKNOWN && vt->kind != TY_NOTE_LENGTH) {
                        char got[64], msg[256];
                        format_type(vt, got, sizeof(got));
                        snprintf(msg, sizeof(msg), "'note' argument 'length' expects a note length, got '%s'.", got);
                        emit_sem(ctx, "SEM012", msg, "Pass a note length (whole, half, quarter, eighth, sixteenth).", val);
                    }
                } else {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Unknown named argument '%s' in 'note'.", aname);
                    emit_sem(ctx, "SEM013", msg, "Valid named arguments for 'note' are 'pitch' and 'length'.", arg);
                }
            } else {
                SemType *vt = analyze_expr(ctx, arg, NULL);
                if (i == 1 && !seen_pitch) {
                    seen_pitch = 1;
                    if (vt && vt->kind != TY_UNKNOWN && vt->kind != TY_PITCH) {
                        char got[64], msg[256];
                        format_type(vt, got, sizeof(got));
                        snprintf(msg, sizeof(msg), "'note' first argument expects 'pitch', got '%s'.", got);
                        emit_sem(ctx, "SEM012", msg, "Pass a pitch value as the first argument.", arg);
                    }
                } else if ((i == 2 || seen_pitch) && !seen_len) {
                    seen_len = 1;
                    if (vt && vt->kind != TY_UNKNOWN && vt->kind != TY_NOTE_LENGTH) {
                        char got[64], msg[256];
                        format_type(vt, got, sizeof(got));
                        snprintf(msg, sizeof(msg), "'note' length argument expects a note length, got '%s'.", got);
                        emit_sem(ctx, "SEM012", msg, "Pass a note length (whole, half, quarter, eighth, sixteenth).", arg);
                    }
                }
            }
        }
        return prim_type(ctx, TY_MUSIC_ITEM);
    }

    if (strcmp(name, "silence") == 0) {
        if (argc != 1) {
            char msg[256];
            snprintf(msg, sizeof(msg), "'silence' expects 1 argument (length), got %d.", argc);
            emit_sem(ctx, "SEM013", msg, "Write 'silence(quarter)'.", call_node);
        }
        for (int i = 1; i < call_node->child_count; i++) {
            const ASTNode *arg = call_node->children[i];
            const ASTNode *val = arg;
            if (arg && (arg->flags & AST_FLAG_NAMED_ARG)) {
                char aname[64];
                extract_node_name(arg, aname, sizeof(aname));
                if (strcmp(aname, "length") != 0) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Unknown named argument '%s' in 'silence'.", aname);
                    emit_sem(ctx, "SEM013", msg, "Use 'length=...' or a positional length.", arg);
                }
                val = arg->child_count > 0 ? arg->children[0] : NULL;
            }
            SemType *vt = analyze_expr(ctx, val, NULL);
            if (i == 1 && vt && vt->kind != TY_UNKNOWN && vt->kind != TY_NOTE_LENGTH) {
                char got[64], msg[256];
                format_type(vt, got, sizeof(got));
                snprintf(msg, sizeof(msg), "'silence' expects a note length, got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Pass a note length (whole, half, quarter, eighth, sixteenth).", val);
            }
        }
        return prim_type(ctx, TY_MUSIC_ITEM);
    }

    if (strcmp(name, "repeat") == 0) {
        if (argc != 2) {
            char msg[256];
            snprintf(msg, sizeof(msg), "'repeat' expects 2 arguments (verse call, count), got %d.", argc);
            emit_sem(ctx, "SEM013", msg, "Write 'repeat(VerseName(...), count)'.", call_node);
        }
        if (argc >= 1) {
            const ASTNode *arg1 = call_node->children[1];
            SemType *t1 = analyze_expr(ctx, arg1, NULL);
            if (t1 && t1->kind != TY_UNKNOWN && t1->kind != TY_MUSIC_ITEM) {
                emit_sem(ctx, "SEM012", "First argument of 'repeat' must be a verse call.", "Pass a verse call like 'Riff(key)'.", arg1);
            }
        }
        if (argc >= 2) {
            const ASTNode *arg2 = call_node->children[2];
            SemType *t2 = analyze_expr(ctx, arg2, NULL);
            if (t2 && t2->kind != TY_UNKNOWN && t2->kind != TY_INT) {
                char got[64], msg[256];
                format_type(t2, got, sizeof(got));
                snprintf(msg, sizeof(msg), "Repeat count must be 'int', got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Pass a positive integer repeat count.", arg2);
            } else {
                long long cnt = 0;
                if (eval_const_int(arg2, &cnt) && cnt <= 0) {
                    emit_sem(ctx, "SEM016", "Repeat count must be a positive integer (> 0).", "Use a count of 1 or more.", arg2);
                }
            }
        }
        for (int i = 3; i < call_node->child_count; i++) {
            analyze_expr(ctx, call_node->children[i], NULL);
        }
        return prim_type(ctx, TY_MUSIC_ITEM);
    }

    return prim_type(ctx, TY_UNKNOWN);
}

/* =========================================================================
 * Expression Analysis
 * ========================================================================= */

static int is_valid_lvalue_for_pure(SemCtx *ctx, const ASTNode *node) {
    if (!node) return 0;
    if (node->type == AST_IDENTIFIER_EXPR) {
        char name[64];
        extract_node_name(node, name, sizeof(name));
        Symbol *s = lookup_symbol(ctx->current_scope, name);
        if (s && (s->is_global || s->is_param)) return 0;
        return 1;
    }
    if (node->type == AST_MEMBER_EXPR && node->child_count > 0) {
        return is_valid_lvalue_for_pure(ctx, node->children[0]);
    }
    if (node->type == AST_INDEX_EXPR && node->child_count > 0) {
        return is_valid_lvalue_for_pure(ctx, node->children[0]);
    }
    return 1;
}

static SemType *analyze_expr(SemCtx *ctx, const ASTNode *node, const SemType *expected) {
    if (!node || ctx->oom) return prim_type(ctx, TY_UNKNOWN);

    switch (node->type) {
        case AST_LITERAL_EXPR: {
            if (node->flags & AST_FLAG_TYPE_NODE) {
                return prim_type(ctx, TY_TYPE_VALUE);
            }
            if (node->token_type == TOKEN_INTEGER) return prim_type(ctx, TY_INT);
            if (node->token_type == TOKEN_FLOAT) return prim_type(ctx, TY_FLOAT);
            if (node->token_type == TOKEN_BOOLEAN) return prim_type(ctx, TY_BOOLEAN);
            if (node->token_type == TOKEN_CHAR) return prim_type(ctx, TY_CHAR);
            if (node->token_type == TOKEN_PITCH) return prim_type(ctx, TY_PITCH);
            if (node->token_type == TOKEN_INTERVAL_UNIT) {
                if (node->child_count > 0) analyze_expr(ctx, node->children[0], NULL);
                return prim_type(ctx, TY_INTERVAL);
            }
            if (node->lexeme && strcmp(node->lexeme, "string") == 0) {
                for (int i = 0; i < node->child_count; i++) {
                    const ASTNode *part = node->children[i];
                    /* Interpolated expressions are non-literal or non-STRING_TEXT */
                    if (part && !(part->type == AST_LITERAL_EXPR && part->token_type == TOKEN_STRING_TEXT)) {
                        analyze_expr(ctx, part, NULL);
                    }
                }
                return prim_type(ctx, TY_STRING);
            }
            return prim_type(ctx, TY_STRING);
        }

        case AST_IDENTIFIER_EXPR: {
            char name[64];
            extract_node_name(node, name, sizeof(name));
            if (strcmp(name, "current") == 0) {
                if (ctx->in_pipeline_stage <= 0) {
                    emit_sem(ctx, "SEM006", "'current' can only be used inside a pipeline stage ('|>').", "Move 'current' inside a '|>' pipeline expression.", node);
                    return prim_type(ctx, TY_UNKNOWN);
                }
                return ctx->pipeline_input_type ? ctx->pipeline_input_type : prim_type(ctx, TY_UNKNOWN);
            }
            Symbol *sym = lookup_symbol(ctx->current_scope, name);
            if (!sym) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Undeclared identifier '%s'.", name);
                emit_sem(ctx, "SEM006", msg, "Declare this identifier before using it, or check its spelling.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }
            if (sym->kind == SYM_STRUCT || sym->kind == SYM_CLASS) {
                char msg[256];
                snprintf(msg, sizeof(msg), "'%s' is a %s name and cannot be used as a value.", name, sym->kind == SYM_STRUCT ? "struct" : "class");
                emit_sem(ctx, "SEM006", msg, "Instantiate it or use a variable instead.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }
            return sym->type ? sym->type : prim_type(ctx, TY_UNKNOWN);
        }

        case AST_ARRAY_EXPR: {
            if (node->child_count == 0) {
                if (expected && expected->kind == TY_LIST) {
                    return list_type(ctx, expected->elem);
                }
                return list_type(ctx, NULL);
            }
            const SemType *exp_elem = (expected && expected->kind == TY_LIST) ? expected->elem : NULL;
            SemType *first_t = analyze_expr(ctx, node->children[0], exp_elem);
            for (int i = 1; i < node->child_count; i++) {
                SemType *et = analyze_expr(ctx, node->children[i], exp_elem ? exp_elem : first_t);
                if (first_t && first_t->kind != TY_UNKNOWN && et && et->kind != TY_UNKNOWN && !types_equal(first_t, et)) {
                    char t1[64], t2[64], msg[256];
                    format_type(first_t, t1, sizeof(t1));
                    format_type(et, t2, sizeof(t2));
                    snprintf(msg, sizeof(msg), "Mixed element types in list literal: '%s' and '%s'.", t1, t2);
                    emit_sem(ctx, "SEM012", msg, "All elements of a list literal must have the same type.", node->children[i]);
                }
            }
            return list_type(ctx, first_t);
        }

        case AST_STRUCT_EXPR: {
            char sname[64];
            extract_node_name(node, sname, sizeof(sname));
            Symbol *ssym = lookup_symbol(ctx->global_scope, sname);
            if (!ssym || ssym->kind != SYM_STRUCT) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Undeclared struct '%s'.", sname);
                emit_sem(ctx, "SEM006", msg, "Declare the struct before constructing it.", node);
                for (int i = 0; i < node->child_count; i++) {
                    const ASTNode *f = node->children[i];
                    if (f && f->child_count > 0) analyze_expr(ctx, f->children[0], NULL);
                }
                return prim_type(ctx, TY_UNKNOWN);
            }

            int seen[64] = {0};
            for (int i = 0; i < node->child_count; i++) {
                const ASTNode *f = node->children[i];
                if (!f) continue;
                char fname[64];
                extract_node_name(f, fname, sizeof(fname));
                int found_idx = -1;
                for (int j = 0; j < ssym->field_count; j++) {
                    if (strcmp(ssym->fields[j].name, fname) == 0) {
                        found_idx = j;
                        break;
                    }
                }
                const ASTNode *val_node = f->child_count > 0 ? f->children[0] : NULL;
                if (found_idx < 0) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Unknown field '%s' in struct '%s'.", fname, sname);
                    emit_sem(ctx, "SEM015", msg, "Check the struct definition for valid field names.", f);
                    analyze_expr(ctx, val_node, NULL);
                } else {
                    if (found_idx < 64) {
                        if (seen[found_idx]) {
                            char msg[256];
                            snprintf(msg, sizeof(msg), "Duplicate field '%s' in struct '%s' literal.", fname, sname);
                            emit_sem(ctx, "SEM015", msg, "Provide each struct field only once.", f);
                        }
                        seen[found_idx] = 1;
                    }
                    SemType *ft = ssym->fields[found_idx].type;
                    SemType *vt = analyze_expr(ctx, val_node, ft);
                    if (ft && vt && !types_equal(ft, vt)) {
                        char t1[64], t2[64], msg[256];
                        format_type(ft, t1, sizeof(t1));
                        format_type(vt, t2, sizeof(t2));
                        snprintf(msg, sizeof(msg), "Field '%.32s' of struct '%.32s' expects '%.48s', got '%.48s'.", fname, sname, t1, t2);
                        emit_sem(ctx, "SEM012", msg, "Provide a value of the declared field type.", val_node);
                    }
                }
            }
            for (int j = 0; j < ssym->field_count && j < 64; j++) {
                if (!seen[j]) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Missing required field '%s' in struct '%s' literal.", ssym->fields[j].name, sname);
                    emit_sem(ctx, "SEM015", msg, "Initialize every field of the struct.", node);
                }
            }
            return named_type(ctx, TY_STRUCT, sname);
        }

        case AST_OBJECT_EXPR: {
            char cname[64];
            extract_node_name(node, cname, sizeof(cname));
            Symbol *csym = lookup_symbol(ctx->global_scope, cname);
            if (!csym || csym->kind != SYM_CLASS) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Undeclared class '%s'.", cname);
                emit_sem(ctx, "SEM006", msg, "Use 'new <ClassName>(...)' with a declared class.", node);
                for (int i = 0; i < node->child_count; i++) {
                    const ASTNode *arg = node->children[i];
                    if (arg && (arg->flags & AST_FLAG_NAMED_ARG) && arg->child_count > 0) analyze_expr(ctx, arg->children[0], NULL);
                    else analyze_expr(ctx, arg, NULL);
                }
                return prim_type(ctx, TY_UNKNOWN);
            }
            if (strcmp(cname, "Main") == 0) {
                emit_sem(ctx, "SEM016", "Entry class 'Main' cannot be instantiated with 'new'.", "Instantiate a music class instead.", node);
            }
            if (node->child_count != csym->param_count) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Class '%s' constructor expects %d argument(s), got %d.", cname, csym->param_count, node->child_count);
                emit_sem(ctx, "SEM013", msg, "Match the class parameter list.", node);
            }
            for (int i = 0; i < node->child_count; i++) {
                const ASTNode *arg = node->children[i];
                if (arg && (arg->flags & AST_FLAG_NAMED_ARG)) {
                    emit_sem(ctx, "SEM013", "Class constructors do not accept named arguments.", "Pass constructor arguments positionally.", arg);
                    if (arg->child_count > 0) analyze_expr(ctx, arg->children[0], NULL);
                } else {
                    SemType *exp_p = (i < csym->param_count) ? csym->param_types[i] : NULL;
                    SemType *at = analyze_expr(ctx, arg, exp_p);
                    if (exp_p && at && !types_equal(exp_p, at)) {
                        char t1[64], t2[64], msg[256];
                        format_type(exp_p, t1, sizeof(t1));
                        format_type(at, t2, sizeof(t2));
                        snprintf(msg, sizeof(msg), "Constructor argument %d of '%s' expects '%s', got '%s'.", i + 1, cname, t1, t2);
                        emit_sem(ctx, "SEM012", msg, "Pass an argument of the expected type.", arg);
                    }
                }
            }
            return named_type(ctx, TY_CLASS, cname);
        }

        case AST_UNARY_EXPR: {
            SemType *rt = (node->child_count > 0) ? analyze_expr(ctx, node->children[0], NULL) : prim_type(ctx, TY_UNKNOWN);
            if (!rt || rt->kind == TY_UNKNOWN) return prim_type(ctx, TY_UNKNOWN);
            if (node_name_equals(node, "!")) {
                if (rt->kind != TY_BOOLEAN) {
                    char got[64], msg[256];
                    format_type(rt, got, sizeof(got));
                    snprintf(msg, sizeof(msg), "Operator '!' requires 'boolean', got '%s'.", got);
                    emit_sem(ctx, "SEM012", msg, "Use '!' only on boolean expressions.", node);
                    return prim_type(ctx, TY_UNKNOWN);
                }
                return prim_type(ctx, TY_BOOLEAN);
            }
            /* unary + / - */
            if (rt->kind != TY_INT && rt->kind != TY_FLOAT && rt->kind != TY_INTERVAL) {
                char got[64], msg[256];
                format_type(rt, got, sizeof(got));
                snprintf(msg, sizeof(msg), "Unary operator requires a numeric or interval operand, got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Apply unary '+'/'-' only to int, float, or interval.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }
            return rt;
        }

        case AST_BINARY_EXPR: {
            SemType *lt = (node->child_count > 0) ? analyze_expr(ctx, node->children[0], NULL) : prim_type(ctx, TY_UNKNOWN);
            SemType *rt = (node->child_count > 1) ? analyze_expr(ctx, node->children[1], NULL) : prim_type(ctx, TY_UNKNOWN);
            if (!lt || !rt || lt->kind == TY_UNKNOWN || rt->kind == TY_UNKNOWN) {
                return prim_type(ctx, TY_UNKNOWN);
            }
            char op[16];
            extract_node_name(node, op, sizeof(op));

            if (strcmp(op, "&&") == 0 || strcmp(op, "||") == 0) {
                if (lt->kind != TY_BOOLEAN || rt->kind != TY_BOOLEAN) {
                    char t1[64], t2[64], msg[256];
                    format_type(lt, t1, sizeof(t1));
                    format_type(rt, t2, sizeof(t2));
                    snprintf(msg, sizeof(msg), "Logical operator '%s' requires 'boolean' operands, got '%s' and '%s'.", op, t1, t2);
                    emit_sem(ctx, "SEM012", msg, "Use boolean conditions on both sides.", node);
                    return prim_type(ctx, TY_UNKNOWN);
                }
                return prim_type(ctx, TY_BOOLEAN);
            }

            if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0) {
                if (!types_equal(lt, rt)) {
                    char t1[64], t2[64], msg[256];
                    format_type(lt, t1, sizeof(t1));
                    format_type(rt, t2, sizeof(t2));
                    snprintf(msg, sizeof(msg), "Cannot compare '%s' and '%s' with '%s'.", t1, t2, op);
                    emit_sem(ctx, "SEM012", msg, "Compare values of the same type.", node);
                    return prim_type(ctx, TY_UNKNOWN);
                }
                return prim_type(ctx, TY_BOOLEAN);
            }

            if (strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 || strcmp(op, ">") == 0 || strcmp(op, ">=") == 0) {
                int ok = types_equal(lt, rt) && (lt->kind == TY_INT || lt->kind == TY_FLOAT || lt->kind == TY_PITCH || lt->kind == TY_INTERVAL);
                if (!ok) {
                    char t1[64], t2[64], msg[256];
                    format_type(lt, t1, sizeof(t1));
                    format_type(rt, t2, sizeof(t2));
                    snprintf(msg, sizeof(msg), "Operator '%s' cannot be applied to '%s' and '%s'.", op, t1, t2);
                    emit_sem(ctx, "SEM012", msg, "Compare matching numeric, pitch, or interval values.", node);
                    return prim_type(ctx, TY_UNKNOWN);
                }
                return prim_type(ctx, TY_BOOLEAN);
            }

            /* Arithmetic: +, -, *, /, %, ** */
            if (strcmp(op, "+") == 0) {
                if (lt->kind == TY_STRING && rt->kind == TY_STRING) return prim_type(ctx, TY_STRING);
                if (lt->kind == TY_PITCH && rt->kind == TY_INTERVAL) return prim_type(ctx, TY_PITCH);
                if (lt->kind == TY_INTERVAL && rt->kind == TY_PITCH) return prim_type(ctx, TY_PITCH);
                if (lt->kind == TY_INTERVAL && rt->kind == TY_INTERVAL) return prim_type(ctx, TY_INTERVAL);
                if ((lt->kind == TY_INT && rt->kind == TY_INT) || (lt->kind == TY_FLOAT && rt->kind == TY_FLOAT)) return lt;
            } else if (strcmp(op, "-") == 0) {
                if (lt->kind == TY_PITCH && rt->kind == TY_INTERVAL) return prim_type(ctx, TY_PITCH);
                if (lt->kind == TY_PITCH && rt->kind == TY_PITCH) return prim_type(ctx, TY_INTERVAL);
                if (lt->kind == TY_INTERVAL && rt->kind == TY_INTERVAL) return prim_type(ctx, TY_INTERVAL);
                if ((lt->kind == TY_INT && rt->kind == TY_INT) || (lt->kind == TY_FLOAT && rt->kind == TY_FLOAT)) return lt;
            } else if (strcmp(op, "*") == 0) {
                if (lt->kind == TY_INTERVAL && (rt->kind == TY_INT || rt->kind == TY_FLOAT)) return prim_type(ctx, TY_INTERVAL);
                if ((lt->kind == TY_INT || lt->kind == TY_FLOAT) && rt->kind == TY_INTERVAL) return prim_type(ctx, TY_INTERVAL);
                if ((lt->kind == TY_INT && rt->kind == TY_INT) || (lt->kind == TY_FLOAT && rt->kind == TY_FLOAT)) return lt;
            } else if (strcmp(op, "/") == 0) {
                if (lt->kind == TY_INTERVAL && (rt->kind == TY_INT || rt->kind == TY_FLOAT)) return prim_type(ctx, TY_INTERVAL);
                if ((lt->kind == TY_INT && rt->kind == TY_INT) || (lt->kind == TY_FLOAT && rt->kind == TY_FLOAT)) return lt;
            } else if (strcmp(op, "%") == 0 || strcmp(op, "**") == 0) {
                if ((lt->kind == TY_INT && rt->kind == TY_INT) || (lt->kind == TY_FLOAT && rt->kind == TY_FLOAT)) return lt;
            }

            {
                char t1[64], t2[64], msg[256];
                format_type(lt, t1, sizeof(t1));
                format_type(rt, t2, sizeof(t2));
                snprintf(msg, sizeof(msg), "Operator '%s' is invalid for types '%s' and '%s'.", op, t1, t2);
                emit_sem(ctx, "SEM012", msg, "Check the operand types for this operator.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }
        }

        case AST_PIPELINE_EXPR: {
            SemType *lt = (node->child_count > 0) ? analyze_expr(ctx, node->children[0], NULL) : prim_type(ctx, TY_UNKNOWN);
            SemType *prev_in = ctx->pipeline_input_type;
            ctx->pipeline_input_type = lt;
            ctx->in_pipeline_stage++;
            SemType *rt = (node->child_count > 1) ? analyze_expr(ctx, node->children[1], NULL) : prim_type(ctx, TY_UNKNOWN);
            ctx->in_pipeline_stage--;
            ctx->pipeline_input_type = prev_in;
            if (lt && rt && lt->kind != TY_UNKNOWN && rt->kind != TY_UNKNOWN && !types_equal(lt, rt)) {
                char t1[64], t2[64], msg[256];
                format_type(lt, t1, sizeof(t1));
                format_type(rt, t2, sizeof(t2));
                snprintf(msg, sizeof(msg), "Pipeline stage type mismatch: input is '%s' but stage produces '%s'.", t1, t2);
                emit_sem(ctx, "SEM012", msg, "Keep pipeline stage types consistent.", node);
            }
            return rt;
        }

        case AST_IF_EXPR: {
            SemType *ct = (node->child_count > 0) ? analyze_expr(ctx, node->children[0], NULL) : prim_type(ctx, TY_UNKNOWN);
            if (ct && ct->kind != TY_UNKNOWN && ct->kind != TY_BOOLEAN) {
                char got[64], msg[256];
                format_type(ct, got, sizeof(got));
                snprintf(msg, sizeof(msg), "Inline 'if' condition must be 'boolean', got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Provide a boolean condition expression.", node->children[0]);
            }
            SemType *tt = (node->child_count > 1) ? analyze_expr(ctx, node->children[1], expected) : prim_type(ctx, TY_UNKNOWN);
            SemType *et = (node->child_count > 2) ? analyze_expr(ctx, node->children[2], expected) : prim_type(ctx, TY_UNKNOWN);
            if (tt && et && tt->kind != TY_UNKNOWN && et->kind != TY_UNKNOWN && !types_equal(tt, et)) {
                char t1[64], t2[64], msg[256];
                format_type(tt, t1, sizeof(t1));
                format_type(et, t2, sizeof(t2));
                snprintf(msg, sizeof(msg), "Inline 'if' branches have incompatible types '%s' and '%s'.", t1, t2);
                emit_sem(ctx, "SEM012", msg, "Ensure both 'if' and 'else' branches return the same type.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }
            return tt;
        }

        case AST_INDEX_EXPR: {
            SemType *bt = (node->child_count > 0) ? analyze_expr(ctx, node->children[0], NULL) : prim_type(ctx, TY_UNKNOWN);
            SemType *it = (node->child_count > 1) ? analyze_expr(ctx, node->children[1], NULL) : prim_type(ctx, TY_UNKNOWN);
            if (it && it->kind != TY_UNKNOWN && it->kind != TY_INT) {
                char got[64], msg[256];
                format_type(it, got, sizeof(got));
                snprintf(msg, sizeof(msg), "List index must be 'int', got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Use an integer index expression.", node->children[1]);
            }
            if (!bt || bt->kind == TY_UNKNOWN) return prim_type(ctx, TY_UNKNOWN);
            if (bt->kind != TY_LIST) {
                char got[64], msg[256];
                format_type(bt, got, sizeof(got));
                snprintf(msg, sizeof(msg), "Cannot index non-list type '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Only list values '[T]' support '[]' indexing.", node->children[0]);
                return prim_type(ctx, TY_UNKNOWN);
            }
            return bt->elem ? bt->elem : prim_type(ctx, TY_UNKNOWN);
        }

        case AST_MEMBER_EXPR: {
            SemType *bt = (node->child_count > 0) ? analyze_expr(ctx, node->children[0], NULL) : prim_type(ctx, TY_UNKNOWN);
            if (!bt || bt->kind == TY_UNKNOWN) return prim_type(ctx, TY_UNKNOWN);
            char mname[64];
            extract_node_name(node, mname, sizeof(mname));

            if (bt->kind == TY_ERROR_OBJ) {
                if (strcmp(mname, "kind") == 0) return prim_type(ctx, TY_STRING);
                char msg[256];
                snprintf(msg, sizeof(msg), "Unknown field '%s' on error object.", mname);
                emit_sem(ctx, "SEM015", msg, "Use '.kind' on the catch error variable.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }

            if (bt->kind == TY_STRUCT) {
                Symbol *ssym = lookup_symbol(ctx->global_scope, bt->name);
                if (ssym && ssym->kind == SYM_STRUCT) {
                    for (int i = 0; i < ssym->field_count; i++) {
                        if (strcmp(ssym->fields[i].name, mname) == 0) {
                            return ssym->fields[i].type;
                        }
                    }
                }
                char msg[256];
                snprintf(msg, sizeof(msg), "Struct '%s' has no field named '%s'.", bt->name, mname);
                emit_sem(ctx, "SEM015", msg, "Check the struct definition for valid field names.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }

            if (bt->kind == TY_CLASS) {
                if (strcmp(mname, "tempo") == 0 || strcmp(mname, "volume") == 0 || strcmp(mname, "beat") == 0) {
                    return prim_type(ctx, TY_INT);
                }
                char msg[256];
                snprintf(msg, sizeof(msg), "Class '%s' has no setting or member named '%s'.", bt->name, mname);
                emit_sem(ctx, "SEM015", msg, "Valid music class settings are 'tempo', 'volume', and 'beat'.", node);
                return prim_type(ctx, TY_UNKNOWN);
            }

            char got[64], msg[256];
            format_type(bt, got, sizeof(got));
            snprintf(msg, sizeof(msg), "Cannot access member '%s' on non-struct type '%s'.", mname, got);
            emit_sem(ctx, "SEM012", msg, "Member access '.' is only valid on structs, classes, and catch error objects.", node);
            return prim_type(ctx, TY_UNKNOWN);
        }

        case AST_CALL_EXPR: {
            const ASTNode *callee = node->child_count > 0 ? node->children[0] : NULL;
            if (!callee) return prim_type(ctx, TY_UNKNOWN);

            /* Method / setting chain call: obj.tempo(90) */
            if (callee->type == AST_MEMBER_EXPR && callee->child_count > 0) {
                const ASTNode *recv = callee->children[0];
                char mname[64];
                extract_node_name(callee, mname, sizeof(mname));
                SemType *rt = analyze_expr(ctx, recv, NULL);
                if (rt && rt->kind == TY_CLASS) {
                    if (strcmp(mname, "tempo") != 0 && strcmp(mname, "volume") != 0 && strcmp(mname, "beat") != 0) {
                        char msg[256];
                        snprintf(msg, sizeof(msg), "Unknown setting '%s' on class '%s'.", mname, rt->name);
                        emit_sem(ctx, "SEM015", msg, "Valid settings are 'tempo', 'volume', and 'beat'.", callee);
                    }
                    /* Check duplicate setting in chain: e.g. new Anthem(C4).tempo(90).tempo(100) */
                    if (recv->type == AST_CALL_EXPR && recv->child_count > 0 && recv->children[0]->type == AST_MEMBER_EXPR) {
                        const ASTNode *cur_call = recv;
                        while (cur_call && cur_call->type == AST_CALL_EXPR && cur_call->child_count > 0 &&
                               cur_call->children[0]->type == AST_MEMBER_EXPR) {
                            char prev_m[64];
                            extract_node_name(cur_call->children[0], prev_m, sizeof(prev_m));
                            if (strcmp(prev_m, mname) == 0) {
                                char msg[256];
                                snprintf(msg, sizeof(msg), "Duplicate '%s' setting in constructor chain.", mname);
                                emit_sem(ctx, "SEM016", msg, "Specify each setting only once in a chain.", callee);
                                break;
                            }
                            cur_call = cur_call->children[0]->child_count > 0 ? cur_call->children[0]->children[0] : NULL;
                        }
                    }
                    int argc = node->child_count - 1;
                    if (argc != 1) {
                        char msg[256];
                        snprintf(msg, sizeof(msg), "Setting '%s(...)' expects 1 argument, got %d.", mname, argc);
                        emit_sem(ctx, "SEM013", msg, "Pass a single integer value.", node);
                    }
                    for (int i = 1; i < node->child_count; i++) {
                        SemType *vt = analyze_expr(ctx, node->children[i], NULL);
                        if (i == 1) check_setting_range(ctx, mname, node->children[i], vt, 1);
                    }
                    return rt;
                }
                if (rt && rt->kind != TY_UNKNOWN) {
                    char got[64], msg[256];
                    format_type(rt, got, sizeof(got));
                    snprintf(msg, sizeof(msg), "Cannot call method '%s' on type '%s'.", mname, got);
                    emit_sem(ctx, "SEM012", msg, "Only music class instances support chained setting calls.", callee);
                }
                for (int i = 1; i < node->child_count; i++) analyze_expr(ctx, node->children[i], NULL);
                return prim_type(ctx, TY_UNKNOWN);
            }

            if (callee->type == AST_IDENTIFIER_EXPR) {
                char fname[64];
                extract_node_name(callee, fname, sizeof(fname));
                Symbol *sym = lookup_symbol(ctx->current_scope, fname);
                if (!sym) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Undeclared function or verse '%s'.", fname);
                    emit_sem(ctx, "SEM006", msg, "Declare the function/verse before calling it, or check its spelling.", callee);
                    for (int i = 1; i < node->child_count; i++) {
                        const ASTNode *arg = node->children[i];
                        if (arg && (arg->flags & AST_FLAG_NAMED_ARG) && arg->child_count > 0) analyze_expr(ctx, arg->children[0], NULL);
                        else if (arg && !(arg->flags & AST_FLAG_TYPE_NODE)) analyze_expr(ctx, arg, NULL);
                    }
                    return prim_type(ctx, TY_UNKNOWN);
                }

                if (sym->kind == SYM_FUNC && sym->is_builtin) {
                    return check_builtin_call(ctx, fname, node);
                }

                if (sym->kind == SYM_VERSE) {
                    if (sym->being_checked) {
                        char msg[256];
                        snprintf(msg, sizeof(msg), "Recursive verse call to '%s' is not allowed.", fname);
                        emit_sem(ctx, "SEM016", msg, "Verses cannot call themselves directly or mutually.", callee);
                    }
                    int argc = node->child_count - 1;
                    if (argc != sym->param_count) {
                        char msg[256];
                        snprintf(msg, sizeof(msg), "Verse '%s' expects %d argument(s), got %d.", fname, sym->param_count, argc);
                        emit_sem(ctx, "SEM013", msg, "Match the verse parameter count.", node);
                    }
                    for (int i = 1; i < node->child_count; i++) {
                        SemType *exp_p = (i - 1 < sym->param_count) ? sym->param_types[i - 1] : NULL;
                        SemType *at = analyze_expr(ctx, node->children[i], exp_p);
                        if (exp_p && at && !types_equal(exp_p, at)) {
                            char t1[64], t2[64], msg[256];
                            format_type(exp_p, t1, sizeof(t1));
                            format_type(at, t2, sizeof(t2));
                            snprintf(msg, sizeof(msg), "Argument %d of verse '%s' expects '%s', got '%s'.", i, fname, t1, t2);
                            emit_sem(ctx, "SEM012", msg, "Pass an argument of the expected type.", node->children[i]);
                        }
                    }
                    return prim_type(ctx, TY_MUSIC_ITEM);
                }
            }

            /* General callable expression (function or function-typed variable/index) */
            SemType *ct = analyze_expr(ctx, callee, NULL);
            if (!ct || ct->kind == TY_UNKNOWN) {
                for (int i = 1; i < node->child_count; i++) analyze_expr(ctx, node->children[i], NULL);
                return prim_type(ctx, TY_UNKNOWN);
            }
            if (ct->kind != TY_FUNCTION) {
                char got[64], msg[256];
                format_type(ct, got, sizeof(got));
                snprintf(msg, sizeof(msg), "Cannot call value of non-function type '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Only functions, lambdas, and verses can be called.", callee);
                for (int i = 1; i < node->child_count; i++) analyze_expr(ctx, node->children[i], NULL);
                return prim_type(ctx, TY_UNKNOWN);
            }
            if (ctx->in_pure_function && !ct->is_pure) {
                emit_sem(ctx, "SEM014", "Cannot call a non-pure function from inside a 'pure' function.", "Mark the called function 'pure' or remove 'pure' from the caller.", callee);
            }
            int argc = node->child_count - 1;
            if (argc != ct->param_count) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Expected %d argument(s), got %d.", ct->param_count, argc);
                emit_sem(ctx, "SEM013", msg, "Pass the exact number of arguments required.", node);
            }
            for (int i = 1; i < node->child_count; i++) {
                SemType *exp_p = (i - 1 < ct->param_count) ? ct->params[i - 1] : NULL;
                SemType *at = analyze_expr(ctx, node->children[i], exp_p);
                if (exp_p && at && !types_equal(exp_p, at)) {
                    char t1[64], t2[64], msg[256];
                    format_type(exp_p, t1, sizeof(t1));
                    format_type(at, t2, sizeof(t2));
                    snprintf(msg, sizeof(msg), "Argument %d expects '%s', got '%s'.", i, t1, t2);
                    emit_sem(ctx, "SEM012", msg, "Pass an argument matching the parameter type.", node->children[i]);
                }
            }
            return ct->ret ? ct->ret : prim_type(ctx, TY_VOID);
        }

        case AST_LAMBDA_EXPR: {
            /* Children: [param0..paramK-1], [optional ret_type with AST_FLAG_RET_TYPE], body */
            int has_body = (node->child_count > 0);
            const ASTNode *body = has_body ? node->children[node->child_count - 1] : NULL;
            int idx_end = has_body ? node->child_count - 1 : node->child_count;
            const ASTNode *ret_node = NULL;
            if (idx_end > 0 && node->children[idx_end - 1] && (node->children[idx_end - 1]->flags & AST_FLAG_RET_TYPE)) {
                ret_node = node->children[idx_end - 1];
                idx_end--;
            }

            SemType *ft = alloc_type(ctx, TY_FUNCTION);
            if (!ft) return NULL;
            ft->param_count = idx_end;
            if (idx_end > 0) {
                ft->params = (SemType **)calloc((size_t)idx_end, sizeof(SemType *));
                if (!ft->params) { ctx->oom = 1; return ft; }
            }

            Scope *saved_scope = ctx->current_scope;
            push_scope(ctx);

            for (int i = 0; i < idx_end; i++) {
                const ASTNode *p = node->children[i];
                char pname[64];
                extract_node_name(p, pname, sizeof(pname));
                SemType *pt = NULL;
                if (p && p->child_count > 0) {
                    pt = resolve_type_node(ctx, p->children[0]);
                } else if (expected && expected->kind == TY_FUNCTION && i < expected->param_count) {
                    pt = expected->params[i];
                } else {
                    pt = prim_type(ctx, TY_INT); /* default inferred lambda param if unannotated */
                }
                ft->params[i] = pt;
                if (lookup_in_scope(ctx->current_scope, pname)) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Duplicate parameter '%s' in lambda.", pname);
                    emit_sem(ctx, "SEM007", msg, "Use distinct parameter names.", p);
                } else {
                    Symbol *ps = add_symbol(ctx, ctx->current_scope, SYM_VAR, pname, pt);
                    if (ps) ps->is_param = 1;
                }
            }

            SemType *declared_ret = ret_node ? resolve_type_node(ctx, ret_node) :
                ((expected && expected->kind == TY_FUNCTION) ? expected->ret : NULL);

            int saved_in_fn = ctx->in_function;
            int saved_pure = ctx->in_pure_function;
            int saved_loop = ctx->loop_depth;
            SemType *saved_ret = ctx->current_return_type;
            ctx->in_function = 1;
            ctx->loop_depth = 0;
            ctx->current_return_type = declared_ret ? declared_ret : prim_type(ctx, TY_VOID);

            if (body) {
                if (body->type == AST_BLOCK) {
                    int gret = 0;
                    analyze_block(ctx, body, 0, &gret);
                    ft->ret = declared_ret ? declared_ret : prim_type(ctx, TY_VOID);
                    if (declared_ret && declared_ret->kind != TY_VOID && declared_ret->kind != TY_UNKNOWN && !gret) {
                        emit_sem(ctx, "SEM011", "Not all paths in lambda return a value.", "Ensure every execution path returns a value.", body);
                    }
                } else {
                    SemType *bt = analyze_expr(ctx, body, declared_ret);
                    ft->ret = ret_node ? declared_ret : bt;
                    if (declared_ret && bt && !types_equal(declared_ret, bt)) {
                        char t1[64], t2[64], msg[256];
                        format_type(declared_ret, t1, sizeof(t1));
                        format_type(bt, t2, sizeof(t2));
                        snprintf(msg, sizeof(msg), "Lambda body returns '%s', expected '%s'.", t2, t1);
                        emit_sem(ctx, "SEM012", msg, "Return a value matching the declared return type.", body);
                    }
                }
            }

            ctx->in_function = saved_in_fn;
            ctx->in_pure_function = saved_pure;
            ctx->loop_depth = saved_loop;
            ctx->current_return_type = saved_ret;
            pop_scope(ctx, saved_scope);
            return ft;
        }

        default:
            return prim_type(ctx, TY_UNKNOWN);
    }
}

/* =========================================================================
 * Statement & Declaration Analysis
 * ========================================================================= */

static int check_assignment_target(SemCtx *ctx, const ASTNode *lhs, const ASTNode *stmt_node, SemType **out_type) {
    if (!lhs) return 0;
    if (lhs->type == AST_IDENTIFIER_EXPR) {
        char name[64];
        extract_node_name(lhs, name, sizeof(name));
        Symbol *sym = lookup_symbol(ctx->current_scope, name);
        if (!sym) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Undeclared variable '%s'.", name);
            emit_sem(ctx, "SEM006", msg, "Declare the variable with 'let' before assigning to it.", lhs);
            *out_type = prim_type(ctx, TY_UNKNOWN);
            return 0;
        }
        if (sym->is_const) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Cannot reassign constant '%s'.", name);
            emit_sem(ctx, "SEM008", msg, "Constants declared with 'const' are immutable.", lhs);
        }
        if (ctx->in_pure_function && (sym->is_global || sym->is_param)) {
            emit_sem(ctx, "SEM014", "Cannot modify a global variable or parameter inside a 'pure' function.", "Use a local variable or remove 'pure'.", stmt_node);
        }
        *out_type = sym->type ? sym->type : prim_type(ctx, TY_UNKNOWN);
        return 1;
    }

    if (lhs->type == AST_MEMBER_EXPR && lhs->child_count > 0) {
        SemType *base_t = analyze_expr(ctx, lhs->children[0], NULL);
        if (base_t && base_t->kind == TY_CLASS) {
            char mname[64], msg[256];
            extract_node_name(lhs, mname, sizeof(mname));
            snprintf(msg, sizeof(msg), "Cannot assign to class setting '%s' as a field.", mname);
            emit_sem(ctx, "SEM016", msg, "Use the setting method, e.g. '.tempo(100)'.", lhs);
            *out_type = prim_type(ctx, TY_UNKNOWN);
            return 0;
        }
    }

    if (ctx->in_pure_function && !is_valid_lvalue_for_pure(ctx, lhs)) {
        emit_sem(ctx, "SEM014", "Cannot mutate external state inside a 'pure' function.", "Remove the mutation or remove 'pure'.", stmt_node);
    }

    *out_type = analyze_expr(ctx, lhs, NULL);
    return 1;
}

static int analyze_var_decl(SemCtx *ctx, const ASTNode *node) {
    int is_const = (node->flags & AST_FLAG_CONST) != 0;
    int start_idx = 0;
    SemType *c_style_type = NULL;

    /* C-style type-first declaration has AST_LITERAL_EXPR type as child 0 */
    if (node->child_count > 0 && node->children[0] && node->children[0]->type == AST_LITERAL_EXPR) {
        c_style_type = resolve_type_node(ctx, node->children[0]);
        start_idx = 1;
    }

    for (int i = start_idx; i < node->child_count; i++) {
        const ASTNode *id_node = node->children[i];
        if (!id_node || id_node->type != AST_IDENTIFIER_EXPR) continue;

        char vname[64];
        extract_node_name(id_node, vname, sizeof(vname));

        const ASTNode *type_node = NULL;
        const ASTNode *init_node = NULL;
        int cidx = 0;
        if (id_node->flags & AST_FLAG_HAS_TYPE) {
            if (cidx < id_node->child_count) type_node = id_node->children[cidx++];
        } else if (id_node->child_count == 2) {
            type_node = id_node->children[0];
            init_node = id_node->children[1];
            cidx = 2;
        }
        if (!init_node && cidx < id_node->child_count) {
            init_node = id_node->children[cidx];
        }

        SemType *ann_type = c_style_type ? c_style_type : (type_node ? resolve_type_node(ctx, type_node) : NULL);
        SemType *init_type = init_node ? analyze_expr(ctx, init_node, ann_type) : NULL;

        if (!ann_type && !init_node) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Variable '%s' requires either a type annotation or an initializer.", vname);
            emit_sem(ctx, "SEM009", msg, "Add '= <value>' or ': <type>'.", id_node);
            ann_type = prim_type(ctx, TY_UNKNOWN);
        } else if (ann_type && init_type && !types_equal(ann_type, init_type)) {
            char t1[64], t2[64], msg[256];
            format_type(ann_type, t1, sizeof(t1));
            format_type(init_type, t2, sizeof(t2));
            snprintf(msg, sizeof(msg), "Cannot initialize '%s' of type '%s' with value of type '%s'.", vname, t1, t2);
            emit_sem(ctx, "SEM012", msg, "Provide an initializer matching the declared type.", init_node);
        }

        SemType *final_type = ann_type ? ann_type : (init_type ? init_type : prim_type(ctx, TY_UNKNOWN));
        if (final_type->kind == TY_VOID) {
            emit_sem(ctx, "SEM012", "Cannot declare a variable with 'void' type.", "Use an expression that produces a value.", id_node);
            final_type = prim_type(ctx, TY_UNKNOWN);
        }

        Symbol *existing = lookup_in_scope(ctx->current_scope, vname);
        if (existing) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Redeclaration of '%s' in the same scope.", vname);
            emit_sem(ctx, "SEM007", msg, "Use a different name or reassign the existing variable without 'let'.", id_node);
        } else {
            Symbol *sym = add_symbol(ctx, ctx->current_scope, SYM_VAR, vname, final_type);
            if (sym) {
                sym->is_const = is_const;
                sym->decl = id_node;
            }
        }
    }
    return 1;
}

static int analyze_block(SemCtx *ctx, const ASTNode *block, int new_scope, int *guaranteed_return) {
    if (!block) return 1;
    Scope *saved = ctx->current_scope;
    if (new_scope) push_scope(ctx);

    int gret = 0;
    for (int i = 0; i < block->child_count; i++) {
        int stmt_ret = 0;
        if (!analyze_stmt(ctx, block->children[i], &stmt_ret)) {
            if (new_scope) pop_scope(ctx, saved);
            return 0;
        }
        if (stmt_ret) gret = 1;
    }

    if (guaranteed_return) *guaranteed_return = gret;
    if (new_scope) pop_scope(ctx, saved);
    return 1;
}

static int analyze_stmt(SemCtx *ctx, const ASTNode *node, int *guaranteed_return) {
    if (!node || ctx->oom) return 1;
    if (guaranteed_return) *guaranteed_return = 0;

    /* Music context restrictions */
    if (ctx->in_class && !ctx->in_main_class && !ctx->in_track) {
        if (node->type != AST_MUSIC_SETTING && node->type != AST_TRACK_DECL && node->type != AST_SYNCH_STMT) {
            emit_sem(ctx, "SEM016", "Only 'tempo', 'volume', 'beat', 'track', and 'synch' are allowed directly inside a music class.", "Move statements inside a 'track' or 'class Main'.", node);
        }
    } else if (ctx->in_verse) {
        if (node->type != AST_MUSIC_ADD) {
            emit_sem(ctx, "SEM016", "Only 'add' statements are allowed inside a 'verse'.", "Use 'add note(...)' or 'add silence(...)'.", node);
        }
    } else if (ctx->in_track) {
        /* Nested track/synch inside track is already reported by parser as SYN023 */
        if (node->type == AST_TRACK_DECL || node->type == AST_SYNCH_STMT) {
            return 1;
        }
        if (node->type != AST_MUSIC_ADD &&
            !(node->type == AST_MUSIC_SETTING && node_name_equals(node, "volume"))) {
            emit_sem(ctx, "SEM016", "Only 'add' and 'volume' are allowed inside a 'track'.", "Move other settings to the enclosing class body.", node);
        }
    }

    switch (node->type) {
        case AST_EMPTY_STMT:
            return 1;

        case AST_BLOCK: {
            int saved_cb = ctx->in_class_body;
            ctx->in_class_body = 0;
            int ok = analyze_block(ctx, node, 1, guaranteed_return);
            ctx->in_class_body = saved_cb;
            return ok;
        }

        case AST_VAR_DECL:
            return analyze_var_decl(ctx, node);

        case AST_ASSIGN_STMT: {
            const ASTNode *lhs = node->child_count > 0 ? node->children[0] : NULL;
            const ASTNode *rhs = node->child_count > 1 ? node->children[1] : NULL;
            SemType *lt = NULL;
            check_assignment_target(ctx, lhs, node, &lt);
            SemType *rt = analyze_expr(ctx, rhs, lt);
            if (lt && rt && lt->kind != TY_UNKNOWN && rt->kind != TY_UNKNOWN) {
                char op[16];
                extract_node_name(node, op, sizeof(op));
                if (strcmp(op, "=") == 0) {
                    if (!types_equal(lt, rt)) {
                        char t1[64], t2[64], msg[256];
                        format_type(lt, t1, sizeof(t1));
                        format_type(rt, t2, sizeof(t2));
                        snprintf(msg, sizeof(msg), "Cannot assign '%s' to target of type '%s'.", t2, t1);
                        emit_sem(ctx, "SEM012", msg, "Assign a value matching the target's type.", rhs);
                    }
                } else {
                    int ok = (lt->kind == TY_INT && rt->kind == TY_INT) ||
                             (lt->kind == TY_FLOAT && rt->kind == TY_FLOAT) ||
                             (strcmp(op, "+=") == 0 && lt->kind == TY_STRING && rt->kind == TY_STRING);
                    if (!ok) {
                        char t1[64], t2[64], msg[256];
                        format_type(lt, t1, sizeof(t1));
                        format_type(rt, t2, sizeof(t2));
                        snprintf(msg, sizeof(msg), "Operator '%s' is invalid for types '%s' and '%s'.", op, t1, t2);
                        emit_sem(ctx, "SEM012", msg, "Use compatible types for compound assignment.", node);
                    }
                }
            }
            return 1;
        }

        case AST_INCDEC_STMT: {
            const ASTNode *lhs = node->child_count > 0 ? node->children[0] : NULL;
            SemType *lt = NULL;
            check_assignment_target(ctx, lhs, node, &lt);
            if (lt && lt->kind != TY_UNKNOWN && lt->kind != TY_INT && lt->kind != TY_FLOAT) {
                char got[64], msg[256];
                format_type(lt, got, sizeof(got));
                snprintf(msg, sizeof(msg), "Increment/decrement requires numeric type, got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Use '++'/'--' only on 'int' or 'float' variables.", lhs);
            }
            return 1;
        }

        case AST_IF_STMT: {
            const ASTNode *cond = node->child_count > 0 ? node->children[0] : NULL;
            const ASTNode *then_blk = node->child_count > 1 ? node->children[1] : NULL;
            SemType *ct = analyze_expr(ctx, cond, NULL);
            if (ct && ct->kind != TY_UNKNOWN && ct->kind != TY_BOOLEAN) {
                char got[64], msg[256];
                format_type(ct, got, sizeof(got));
                snprintf(msg, sizeof(msg), "'if' condition must be 'boolean', got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Use a boolean expression in 'if (...)'.", cond);
            }
            int then_ret = 0;
            analyze_block(ctx, then_blk, 1, &then_ret);

            int else_ret = 0;
            if (node->child_count > 2 && node->children[2]) {
                const ASTNode *alt = node->children[2];
                if (alt->type == AST_IF_STMT) {
                    analyze_stmt(ctx, alt, &else_ret);
                } else {
                    analyze_block(ctx, alt, 1, &else_ret);
                }
            }
            if (guaranteed_return && node->child_count > 2 && then_ret && else_ret) {
                *guaranteed_return = 1;
            }
            return 1;
        }

        case AST_WHILE_STMT: {
            const ASTNode *cond = node->child_count > 0 ? node->children[0] : NULL;
            const ASTNode *body = node->child_count > 1 ? node->children[1] : NULL;
            SemType *ct = analyze_expr(ctx, cond, NULL);
            if (ct && ct->kind != TY_UNKNOWN && ct->kind != TY_BOOLEAN) {
                char got[64], msg[256];
                format_type(ct, got, sizeof(got));
                snprintf(msg, sizeof(msg), "'while' condition must be 'boolean', got '%s'.", got);
                emit_sem(ctx, "SEM012", msg, "Use a boolean expression in 'while (...)'.", cond);
            }
            ctx->loop_depth++;
            analyze_block(ctx, body, 1, NULL);
            ctx->loop_depth--;
            return 1;
        }

        case AST_FOR_STMT: {
            const ASTNode *init = node->child_count > 0 ? node->children[0] : NULL;
            const ASTNode *cond = node->child_count > 1 ? node->children[1] : NULL;
            const ASTNode *upd = node->child_count > 2 ? node->children[2] : NULL;
            const ASTNode *body = node->child_count > 3 ? node->children[3] : NULL;

            Scope *saved = ctx->current_scope;
            push_scope(ctx);

            if (init && init->type != AST_EMPTY_STMT) {
                if (init->type == AST_VAR_DECL || init->type == AST_ASSIGN_STMT || init->type == AST_INCDEC_STMT) {
                    analyze_stmt(ctx, init, NULL);
                } else {
                    analyze_expr(ctx, init, NULL);
                }
            }
            if (cond && cond->type != AST_EMPTY_STMT) {
                SemType *ct = analyze_expr(ctx, cond, NULL);
                if (ct && ct->kind != TY_UNKNOWN && ct->kind != TY_BOOLEAN) {
                    char got[64], msg[256];
                    format_type(ct, got, sizeof(got));
                    snprintf(msg, sizeof(msg), "'for' condition must be 'boolean', got '%s'.", got);
                    emit_sem(ctx, "SEM012", msg, "Use a boolean condition in the 'for' header.", cond);
                }
            }
            if (upd && upd->type != AST_EMPTY_STMT) {
                if (upd->type == AST_ASSIGN_STMT || upd->type == AST_INCDEC_STMT) {
                    analyze_stmt(ctx, upd, NULL);
                } else {
                    analyze_expr(ctx, upd, NULL);
                }
            }

            ctx->loop_depth++;
            analyze_block(ctx, body, 0, NULL);
            ctx->loop_depth--;

            pop_scope(ctx, saved);
            return 1;
        }

        case AST_BREAK_STMT:
            if (ctx->loop_depth <= 0) {
                emit_sem(ctx, "SEM010", "'break' can only be used inside a 'for' or 'while' loop.", "Remove 'break' or place it inside a loop.", node);
            }
            return 1;

        case AST_RETURN_STMT: {
            if (!ctx->in_function) {
                emit_sem(ctx, "SEM011", "'return' can only be used inside a function.", "Remove 'return' or move it inside a function.", node);
                if (node->child_count > 0) analyze_expr(ctx, node->children[0], NULL);
                return 1;
            }
            SemType *exp_ret = ctx->current_return_type;
            if (node->child_count == 0) {
                if (exp_ret && exp_ret->kind != TY_VOID && exp_ret->kind != TY_UNKNOWN) {
                    char rbuf[64], msg[256];
                    format_type(exp_ret, rbuf, sizeof(rbuf));
                    snprintf(msg, sizeof(msg), "Non-void function must return a value of type '%s'.", rbuf);
                    emit_sem(ctx, "SEM011", msg, "Provide a return expression after 'return'.", node);
                }
            } else {
                SemType *vt = analyze_expr(ctx, node->children[0], exp_ret);
                if (exp_ret && exp_ret->kind == TY_VOID) {
                    emit_sem(ctx, "SEM011", "Void function cannot return a value.", "Remove the return expression or add a '-> Type' return type.", node);
                } else if (exp_ret && vt && !types_equal(exp_ret, vt)) {
                    char t1[64], t2[64], msg[256];
                    format_type(exp_ret, t1, sizeof(t1));
                    format_type(vt, t2, sizeof(t2));
                    snprintf(msg, sizeof(msg), "Return type mismatch: expected '%s', got '%s'.", t1, t2);
                    emit_sem(ctx, "SEM012", msg, "Return a value matching the function's return type.", node->children[0]);
                }
            }
            if (guaranteed_return) *guaranteed_return = 1;
            return 1;
        }

        case AST_TRY_CATCH_STMT: {
            const ASTNode *try_blk = node->child_count > 0 ? node->children[0] : NULL;
            const ASTNode *err_id = node->child_count > 1 ? node->children[1] : NULL;
            const ASTNode *catch_blk = node->child_count > 2 ? node->children[2] : NULL;
            analyze_block(ctx, try_blk, 1, NULL);

            Scope *saved = ctx->current_scope;
            push_scope(ctx);
            if (err_id && err_id->type == AST_IDENTIFIER_EXPR) {
                char ename[64];
                extract_node_name(err_id, ename, sizeof(ename));
                Symbol *esym = add_symbol(ctx, ctx->current_scope, SYM_VAR, ename, prim_type(ctx, TY_ERROR_OBJ));
                if (esym) esym->decl = err_id;
            }
            analyze_block(ctx, catch_blk, 0, NULL);
            pop_scope(ctx, saved);
            return 1;
        }

        case AST_THROW_STMT: {
            if (ctx->in_pure_function) {
                emit_sem(ctx, "SEM014", "Cannot 'throw' inside a 'pure' function.", "Remove 'throw' or remove the 'pure' modifier.", node);
            }
            if (node->child_count > 0) {
                SemType *et = analyze_expr(ctx, node->children[0], NULL);
                if (et && et->kind != TY_UNKNOWN && et->kind != TY_STRING) {
                    char got[64], msg[256];
                    format_type(et, got, sizeof(got));
                    snprintf(msg, sizeof(msg), "'throw' requires a 'String' message, got '%s'.", got);
                    emit_sem(ctx, "SEM012", msg, "Throw a string message, e.g. 'throw \"error\"'.", node->children[0]);
                }
            }
            return 1;
        }

        case AST_MUSIC_SETTING: {
            if (!ctx->in_class || ctx->in_main_class) {
                emit_sem(ctx, "SEM016", "Music settings ('tempo', 'volume', 'beat') can only be used inside a music class.", "Move this setting inside a non-Main class.", node);
            }
            char sname[64];
            extract_node_name(node, sname, sizeof(sname));
            if (strcmp(sname, "tempo") == 0) {
                if (ctx->seen_tempo) emit_sem(ctx, "SEM016", "Duplicate 'tempo' setting in the same scope.", "Keep only one 'tempo' setting.", node);
                ctx->seen_tempo = 1;
            } else if (strcmp(sname, "volume") == 0) {
                if (ctx->seen_volume) emit_sem(ctx, "SEM016", "Duplicate 'volume' setting in the same scope.", "Keep only one 'volume' setting.", node);
                ctx->seen_volume = 1;
            } else if (strcmp(sname, "beat") == 0) {
                if (ctx->seen_beat) emit_sem(ctx, "SEM016", "Duplicate 'beat' setting in the same scope.", "Keep only one 'beat' setting.", node);
                ctx->seen_beat = 1;
            }
            if (node->child_count > 0) {
                SemType *vt = analyze_expr(ctx, node->children[0], NULL);
                check_setting_range(ctx, sname, node->children[0], vt, 0);
            }
            return 1;
        }

        case AST_MUSIC_ADD: {
            if (!ctx->in_verse && !ctx->in_track) {
                emit_sem(ctx, "SEM016", "'add' can only be used inside a 'verse' or 'track' block.", "Move 'add' inside a verse or track.", node);
            }
            if (node->child_count > 0) {
                const ASTNode *item = node->children[0];
                SemType *it = analyze_expr(ctx, item, NULL);
                if (it && it->kind != TY_UNKNOWN && it->kind != TY_MUSIC_ITEM) {
                    emit_sem(ctx, "SEM012", "'add' requires a musical item ('note', 'silence', or 'repeat').", "Use 'add note(...)', 'add silence(...)', or 'add repeat(...)'.", item);
                } else if (item && item->type == AST_CALL_EXPR && item->child_count > 0 && item->children[0]->type == AST_IDENTIFIER_EXPR) {
                    char cname[64];
                    extract_node_name(item->children[0], cname, sizeof(cname));
                    Symbol *csym = lookup_symbol(ctx->global_scope, cname);
                    if (csym && csym->kind == SYM_VERSE) {
                        emit_sem(ctx, "SEM016", "Verses must be added using 'repeat(Verse(...), count)', not directly under 'add'.", "Wrap the verse call in 'repeat(..., 1)'.", item);
                    }
                }
            }
            return 1;
        }

        case AST_TRACK_DECL: {
            if (!ctx->in_class_body) {
                emit_sem(ctx, "SEM003", "Track declaration must be a direct member of a class body.", "Move the track declaration directly into a class body.", node);
            }
            char tname[64];
            extract_node_name(node, tname, sizeof(tname));
            for (int i = 0; i < ctx->track_count; i++) {
                if (strcmp(ctx->track_names[i], tname) == 0) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Duplicate track '%s' in class.", tname);
                    emit_sem(ctx, "SEM007", msg, "Give each track a unique name.", node);
                    break;
                }
            }
            if (ctx->track_count < 64) {
                snprintf(ctx->track_names[ctx->track_count++], 64, "%s", tname);
            }
            int saved_track = ctx->in_track;
            int saved_vol = ctx->seen_volume;
            int saved_tempo = ctx->seen_tempo;
            int saved_beat = ctx->seen_beat;
            ctx->in_track = 1;
            ctx->seen_volume = 0;
            ctx->seen_tempo = 0;
            ctx->seen_beat = 0;
            if (node->child_count > 0) analyze_block(ctx, node->children[0], 1, NULL);
            ctx->in_track = saved_track;
            ctx->seen_volume = saved_vol;
            ctx->seen_tempo = saved_tempo;
            ctx->seen_beat = saved_beat;
            return 1;
        }

        case AST_SYNCH_STMT: {
            if (!ctx->in_class_body) {
                emit_sem(ctx, "SEM004", "Synch statement must be a direct member of a class body.", "Move the synch statement directly into a class body.", node);
                return 1;
            }
            if (node->child_count < 2) {
                emit_sem(ctx, "SEM016", "'synch' requires at least two distinct track names.", "Write 'synch track1, track2'.", node);
            }
            for (int i = 0; i < node->child_count; i++) {
                const ASTNode *tr = node->children[i];
                char tr_name[64];
                extract_node_name(tr, tr_name, sizeof(tr_name));
                int found = 0;
                for (int j = 0; j < ctx->track_count; j++) {
                    if (strcmp(ctx->track_names[j], tr_name) == 0) { found = 1; break; }
                }
                if (!found) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Unknown track '%s' in 'synch'.", tr_name);
                    emit_sem(ctx, "SEM006", msg, "Declare the track before referencing it in 'synch'.", tr);
                }
                for (int k = 0; k < i; k++) {
                    char prev_name[64];
                    extract_node_name(node->children[k], prev_name, sizeof(prev_name));
                    if (strcmp(prev_name, tr_name) == 0) {
                        char msg[256];
                        snprintf(msg, sizeof(msg), "Duplicate track '%s' in 'synch' statement.", tr_name);
                        emit_sem(ctx, "SEM016", msg, "List each track only once in 'synch'.", tr);
                        break;
                    }
                }
            }
            if (node->child_count == 2) {
                char a[64], b[64];
                extract_node_name(node->children[0], a, sizeof(a));
                extract_node_name(node->children[1], b, sizeof(b));
                for (int p = 0; p < ctx->synch_pair_count; p++) {
                    if ((strcmp(ctx->synch_pairs[p][0], a) == 0 && strcmp(ctx->synch_pairs[p][1], b) == 0) ||
                        (strcmp(ctx->synch_pairs[p][0], b) == 0 && strcmp(ctx->synch_pairs[p][1], a) == 0)) {
                        emit_sem(ctx, "SEM016", "Duplicate 'synch' statement for the same tracks.", "Remove the duplicate 'synch'.", node);
                        break;
                    }
                }
                if (ctx->synch_pair_count < 64) {
                    snprintf(ctx->synch_pairs[ctx->synch_pair_count][0], 64, "%s", a);
                    snprintf(ctx->synch_pairs[ctx->synch_pair_count][1], 64, "%s", b);
                    ctx->synch_pair_count++;
                }
            }
            return 1;
        }

        case AST_CALL_EXPR:
            analyze_expr(ctx, node, NULL);
            return 1;

        case AST_STRUCT_DECL:
        case AST_FUNCTION_DECL:
        case AST_VERSE_DECL:
        case AST_CLASS_DECL:
            if (ctx->in_class) {
                emit_sem(ctx, "SEM016", "Declarations of structs, functions, verses, and classes are not allowed inside a class.", "Move this declaration to the top level of the file.", node);
            }
            return 1;

        default:
            /* Bare non-call expression as a statement (e.g. 's.tempo', 'brek') */
            analyze_expr(ctx, node, NULL);
            emit_sem(ctx, "SEM016", "Expression statement has no effect.", "Assign it to a variable, call it, or remove it.", node);
            return 1;
    }
}

/* =========================================================================
 * Global Pass 1 (Signatures) & Pass 2 (Bodies & Global Statements)
 * ========================================================================= */

static void check_duplicate_name_global(SemCtx *ctx, const char *name, const ASTNode *node) {
    Symbol *existing = lookup_in_scope(ctx->global_scope, name);
    if (existing) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Redeclaration of '%s' at global scope.", name);
        emit_sem(ctx, "SEM007", msg, "Use a unique name for each global declaration.", node);
    }
}

static void register_struct_decl(SemCtx *ctx, const ASTNode *node) {
    char sname[64];
    extract_node_name(node, sname, sizeof(sname));
    if (lookup_in_scope(ctx->global_scope, sname)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Duplicate struct '%s'.", sname);
        emit_sem(ctx, "SEM007", msg, "Rename or remove the duplicate struct declaration.", node);
        return;
    }

    Symbol *ssym = add_symbol(ctx, ctx->global_scope, SYM_STRUCT, sname, named_type(ctx, TY_STRUCT, sname));
    if (!ssym) return;
    ssym->decl = node;
    ssym->being_checked = 1;

    if (node->child_count > 0) {
        ssym->fields = (StructField *)calloc((size_t)node->child_count, sizeof(StructField));
        if (!ssym->fields) { ctx->oom = 1; return; }
    }

    for (int i = 0; i < node->child_count; i++) {
        const ASTNode *f = node->children[i];
        if (!f) continue;
        char fname[64];
        extract_node_name(f, fname, sizeof(fname));
        for (int j = 0; j < ssym->field_count; j++) {
            if (strcmp(ssym->fields[j].name, fname) == 0) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Duplicate field '%s' in struct '%s'.", fname, sname);
                emit_sem(ctx, "SEM007", msg, "Use unique field names in a struct.", f);
                break;
            }
        }
        SemType *ft = (f->child_count > 0) ? resolve_type_node(ctx, f->children[0]) : prim_type(ctx, TY_UNKNOWN);
        if (ft && ft->kind == TY_STRUCT && strcmp(ft->name, sname) == 0) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Recursive struct '%s' cannot contain itself directly.", sname);
            emit_sem(ctx, "SEM015", msg, "Avoid direct self-referential struct fields.", f);
        }
        StructField *sf = &ssym->fields[ssym->field_count++];
        snprintf(sf->name, sizeof(sf->name), "%s", fname);
        sf->type = ft;
    }
    ssym->being_checked = 0;
}

static void register_function_decl(SemCtx *ctx, const ASTNode *node) {
    char fname[64];
    extract_node_name(node, fname, sizeof(fname));
    check_duplicate_name_global(ctx, fname, node);

    int has_body = (node->child_count > 0 && node->children[node->child_count - 1] &&
                    node->children[node->child_count - 1]->type == AST_BLOCK);
    int idx_end = has_body ? node->child_count - 1 : node->child_count;
    const ASTNode *ret_node = NULL;
    if (idx_end > 0 && node->children[idx_end - 1] && (node->children[idx_end - 1]->flags & AST_FLAG_RET_TYPE)) {
        ret_node = node->children[idx_end - 1];
        idx_end--;
    }

    SemType *ft = alloc_type(ctx, TY_FUNCTION);
    if (!ft) return;
    ft->is_pure = (node->flags & AST_FLAG_PURE) != 0;
    ft->param_count = idx_end;
    if (idx_end > 0) {
        ft->params = (SemType **)calloc((size_t)idx_end, sizeof(SemType *));
        if (!ft->params) { ctx->oom = 1; return; }
    }
    for (int i = 0; i < idx_end; i++) {
        const ASTNode *p = node->children[i];
        ft->params[i] = (p && p->child_count > 0) ? resolve_type_node(ctx, p->children[0]) : prim_type(ctx, TY_UNKNOWN);
    }
    ft->ret = ret_node ? resolve_type_node(ctx, ret_node) : prim_type(ctx, TY_VOID);

    if (!lookup_in_scope(ctx->global_scope, fname)) {
        Symbol *fsym = add_symbol(ctx, ctx->global_scope, SYM_FUNC, fname, ft);
        if (fsym) {
            fsym->is_pure = ft->is_pure;
            fsym->decl = node;
        }
    }
}

static void register_verse_decl(SemCtx *ctx, const ASTNode *node) {
    char vname[64];
    extract_node_name(node, vname, sizeof(vname));
    check_duplicate_name_global(ctx, vname, node);

    int has_body = (node->child_count > 0 && node->children[node->child_count - 1] &&
                    node->children[node->child_count - 1]->type == AST_BLOCK);
    int pcount = has_body ? node->child_count - 1 : node->child_count;

    Symbol *vsym = lookup_in_scope(ctx->global_scope, vname) ? NULL :
        add_symbol(ctx, ctx->global_scope, SYM_VERSE, vname, prim_type(ctx, TY_MUSIC_ITEM));
    if (!vsym) return;
    vsym->decl = node;
    vsym->param_count = pcount;
    if (pcount > 0) {
        vsym->param_names = (char **)calloc((size_t)pcount, sizeof(char *));
        vsym->param_types = (SemType **)calloc((size_t)pcount, sizeof(SemType *));
        if (!vsym->param_names || !vsym->param_types) { ctx->oom = 1; return; }
    }
    for (int i = 0; i < pcount; i++) {
        const ASTNode *p = node->children[i];
        char pname[64];
        extract_node_name(p, pname, sizeof(pname));
        vsym->param_names[i] = (char *)calloc(64, 1);
        if (vsym->param_names[i]) snprintf(vsym->param_names[i], 64, "%s", pname);
        if (!p || p->child_count == 0) {
            emit_sem(ctx, "SEM009", "Verse parameter requires a type annotation.", "Add ': pitch' to the verse parameter.", p);
            vsym->param_types[i] = prim_type(ctx, TY_UNKNOWN);
        } else {
            SemType *pt = resolve_type_node(ctx, p->children[0]);
            if (pt && pt->kind != TY_UNKNOWN && pt->kind != TY_PITCH) {
                char got[64], msg[256];
                format_type(pt, got, sizeof(got));
                snprintf(msg, sizeof(msg), "Verse parameter '%s' expects 'pitch' type, got '%s'.", pname, got);
                emit_sem(ctx, "SEM012", msg, "Use 'pitch' as the verse parameter type.", p->children[0]);
            }
            vsym->param_types[i] = pt;
        }
    }
}

static void register_class_decl(SemCtx *ctx, const ASTNode *node) {
    char cname[64];
    extract_node_name(node, cname, sizeof(cname));
    int is_main = is_main_class(node);
    if (!is_main) {
        check_duplicate_name_global(ctx, cname, node);
    }

    int has_body = (node->child_count > 0 && node->children[node->child_count - 1] &&
                    node->children[node->child_count - 1]->type == AST_BLOCK);
    int pcount = has_body ? node->child_count - 1 : node->child_count;

    if (is_main && pcount > 0) {
        emit_sem(ctx, "SEM016", "'class Main' cannot take constructor parameters.", "Remove the parameters from 'class Main'.", node);
    }

    Symbol *csym = lookup_in_scope(ctx->global_scope, cname) ? NULL :
        add_symbol(ctx, ctx->global_scope, SYM_CLASS, cname, named_type(ctx, TY_CLASS, cname));
    if (!csym) return;
    csym->decl = node;
    csym->param_count = pcount;
    if (pcount > 0) {
        csym->param_names = (char **)calloc((size_t)pcount, sizeof(char *));
        csym->param_types = (SemType **)calloc((size_t)pcount, sizeof(SemType *));
        if (!csym->param_names || !csym->param_types) { ctx->oom = 1; return; }
    }
    for (int i = 0; i < pcount; i++) {
        const ASTNode *p = node->children[i];
        char pname[64];
        extract_node_name(p, pname, sizeof(pname));
        csym->param_names[i] = (char *)calloc(64, 1);
        if (csym->param_names[i]) snprintf(csym->param_names[i], 64, "%s", pname);
        if (!p || p->child_count == 0) {
            emit_sem(ctx, "SEM009", "Class parameter requires a type annotation.", "Add ': <type>' to the class parameter.", p);
            csym->param_types[i] = prim_type(ctx, TY_UNKNOWN);
        } else {
            csym->param_types[i] = resolve_type_node(ctx, p->children[0]);
        }
    }
}

static void analyze_function_body(SemCtx *ctx, const ASTNode *node) {
    char fname[64];
    extract_node_name(node, fname, sizeof(fname));
    Symbol *fsym = lookup_in_scope(ctx->global_scope, fname);
    SemType *ft = (fsym && fsym->type && fsym->type->kind == TY_FUNCTION) ? fsym->type : NULL;

    int has_body = (node->child_count > 0 && node->children[node->child_count - 1] &&
                    node->children[node->child_count - 1]->type == AST_BLOCK);
    const ASTNode *body = has_body ? node->children[node->child_count - 1] : NULL;
    int pcount = has_body ? node->child_count - 1 : node->child_count;
    if (pcount > 0 && node->children[pcount - 1] && (node->children[pcount - 1]->flags & AST_FLAG_RET_TYPE)) {
        pcount--;
    }

    Scope *saved_scope = ctx->current_scope;
    push_scope(ctx);

    for (int i = 0; i < pcount; i++) {
        const ASTNode *p = node->children[i];
        char pname[64];
        extract_node_name(p, pname, sizeof(pname));
        SemType *pt = (ft && i < ft->param_count) ? ft->params[i] : prim_type(ctx, TY_UNKNOWN);
        if (lookup_in_scope(ctx->current_scope, pname)) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Duplicate parameter '%s' in function '%s'.", pname, fname);
            emit_sem(ctx, "SEM007", msg, "Use distinct parameter names.", p);
        } else {
            Symbol *ps = add_symbol(ctx, ctx->current_scope, SYM_VAR, pname, pt);
            if (ps) ps->is_param = 1;
        }
    }

    int saved_fn = ctx->in_function;
    int saved_pure = ctx->in_pure_function;
    int saved_loop = ctx->loop_depth;
    SemType *saved_ret = ctx->current_return_type;
    ctx->in_function = 1;
    ctx->in_pure_function = (node->flags & AST_FLAG_PURE) != 0;
    ctx->loop_depth = 0;
    ctx->current_return_type = ft ? ft->ret : prim_type(ctx, TY_VOID);

    int gret = 0;
    if (body) analyze_block(ctx, body, 0, &gret);

    if (ctx->current_return_type && ctx->current_return_type->kind != TY_VOID &&
        ctx->current_return_type->kind != TY_UNKNOWN && !gret) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Function '%s' does not return a value on all control-flow paths.", fname);
        emit_sem(ctx, "SEM011", msg, "Ensure every execution path ends with a 'return <value>' statement.", node);
    }

    ctx->in_function = saved_fn;
    ctx->in_pure_function = saved_pure;
    ctx->loop_depth = saved_loop;
    ctx->current_return_type = saved_ret;
    pop_scope(ctx, saved_scope);
}

static void analyze_verse_body(SemCtx *ctx, const ASTNode *node) {
    char vname[64];
    extract_node_name(node, vname, sizeof(vname));
    Symbol *vsym = lookup_in_scope(ctx->global_scope, vname);

    int has_body = (node->child_count > 0 && node->children[node->child_count - 1] &&
                    node->children[node->child_count - 1]->type == AST_BLOCK);
    const ASTNode *body = has_body ? node->children[node->child_count - 1] : NULL;
    int pcount = has_body ? node->child_count - 1 : node->child_count;

    Scope *saved_scope = ctx->current_scope;
    push_scope(ctx);

    for (int i = 0; i < pcount; i++) {
        const ASTNode *p = node->children[i];
        char pname[64];
        extract_node_name(p, pname, sizeof(pname));
        SemType *pt = (vsym && i < vsym->param_count) ? vsym->param_types[i] : prim_type(ctx, TY_UNKNOWN);
        if (lookup_in_scope(ctx->current_scope, pname)) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Duplicate parameter '%s' in verse '%s'.", pname, vname);
            emit_sem(ctx, "SEM007", msg, "Use distinct parameter names.", p);
        } else {
            Symbol *ps = add_symbol(ctx, ctx->current_scope, SYM_VAR, pname, pt);
            if (ps) ps->is_param = 1;
        }
    }

    if (vsym) vsym->being_checked = 1;
    int saved_verse = ctx->in_verse;
    ctx->in_verse = 1;
    if (body) analyze_block(ctx, body, 0, NULL);
    ctx->in_verse = saved_verse;
    if (vsym) vsym->being_checked = 0;

    pop_scope(ctx, saved_scope);
}

static void analyze_class_body(SemCtx *ctx, const ASTNode *node) {
    char cname[64];
    extract_node_name(node, cname, sizeof(cname));
    Symbol *csym = lookup_in_scope(ctx->global_scope, cname);
    int is_main = is_main_class(node);

    int has_body = (node->child_count > 0 && node->children[node->child_count - 1] &&
                    node->children[node->child_count - 1]->type == AST_BLOCK);
    const ASTNode *body = has_body ? node->children[node->child_count - 1] : NULL;
    int pcount = has_body ? node->child_count - 1 : node->child_count;

    Scope *saved_scope = ctx->current_scope;
    push_scope(ctx);

    for (int i = 0; i < pcount; i++) {
        const ASTNode *p = node->children[i];
        char pname[64];
        extract_node_name(p, pname, sizeof(pname));
        SemType *pt = (csym && i < csym->param_count) ? csym->param_types[i] : prim_type(ctx, TY_UNKNOWN);
        if (lookup_in_scope(ctx->current_scope, pname)) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Duplicate parameter '%s' in class '%s'.", pname, cname);
            emit_sem(ctx, "SEM007", msg, "Use distinct parameter names.", p);
        } else {
            Symbol *ps = add_symbol(ctx, ctx->current_scope, SYM_VAR, pname, pt);
            if (ps) ps->is_param = 1;
        }
    }

    int saved_class = ctx->in_class;
    int saved_cb = ctx->in_class_body;
    int saved_main = ctx->in_main_class;
    int saved_tempo = ctx->seen_tempo;
    int saved_vol = ctx->seen_volume;
    int saved_beat = ctx->seen_beat;
    int saved_tc = ctx->track_count;
    int saved_sc = ctx->synch_pair_count;

    ctx->in_class = 1;
    ctx->in_class_body = 1;
    ctx->in_main_class = is_main;
    ctx->seen_tempo = 0;
    ctx->seen_volume = 0;
    ctx->seen_beat = 0;
    ctx->track_count = 0;
    ctx->synch_pair_count = 0;

    if (body) analyze_block(ctx, body, 0, NULL);

    ctx->in_class = saved_class;
    ctx->in_class_body = saved_cb;
    ctx->in_main_class = saved_main;
    ctx->seen_tempo = saved_tempo;
    ctx->seen_volume = saved_vol;
    ctx->seen_beat = saved_beat;
    ctx->track_count = saved_tc;
    ctx->synch_pair_count = saved_sc;
    pop_scope(ctx, saved_scope);
}

/* =========================================================================
 * Entry Point & Cleanup
 * ========================================================================= */

int semantic_analyze(const ASTNode *root, SemanticResult *result) {
    if (!result) return 0;
    memset(result, 0, sizeof(*result));
    if (!root || root->type != AST_PROGRAM ||
        root->child_count < 0 ||
        (root->child_count > 0 && !root->children)) {
        return 0;
    }

    /* Check SEM001 / SEM002 for global class Main */
    size_t global_main_count = 0;
    for (int i = 0; i < root->child_count; i++) {
        const ASTNode *child = root->children[i];
        if (!is_main_class(child)) continue;
        global_main_count++;
        if (global_main_count > 1 &&
            !append_diagnostic(
                result,
                "SEM002",
                "More than one global class named Main exists.",
                "Keep exactly one global class named Main.",
                child)) {
            return 0;
        }
    }
    if (global_main_count == 0 &&
        !append_diagnostic(
            result,
            "SEM001",
            "No global class named Main exists.",
            "Declare a class named Main at global scope.",
            root)) {
        return 0;
    }

    SemCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.result = result;
    ctx.global_scope = (Scope *)calloc(1, sizeof(Scope));
    if (!ctx.global_scope) return 0;
    ctx.current_scope = ctx.global_scope;

    register_builtins(&ctx);

    /* Pass 1: register structs (in order) and function/verse/class signatures */
    for (int i = 0; i < root->child_count && !ctx.oom; i++) {
        const ASTNode *child = root->children[i];
        if (!child) continue;
        switch (child->type) {
            case AST_STRUCT_DECL: register_struct_decl(&ctx, child); break;
            case AST_FUNCTION_DECL: register_function_decl(&ctx, child); break;
            case AST_VERSE_DECL: register_verse_decl(&ctx, child); break;
            case AST_CLASS_DECL: register_class_decl(&ctx, child); break;
            default: break;
        }
    }

    /* Pass 2: analyze global var decls, bodies, and reject non-decl global statements */
    for (int i = 0; i < root->child_count && !ctx.oom; i++) {
        const ASTNode *child = root->children[i];
        if (!child) continue;
        switch (child->type) {
            case AST_VAR_DECL:
                analyze_var_decl(&ctx, child);
                break;
            case AST_STRUCT_DECL:
                break;
            case AST_FUNCTION_DECL:
                analyze_function_body(&ctx, child);
                break;
            case AST_VERSE_DECL:
                analyze_verse_body(&ctx, child);
                break;
            case AST_CLASS_DECL:
                analyze_class_body(&ctx, child);
                break;
            case AST_TRACK_DECL:
                emit_sem(&ctx, "SEM003", "Track declaration must be a direct member of a class body.", "Move the track declaration directly into a class body.", child);
                break;
            case AST_SYNCH_STMT:
                emit_sem(&ctx, "SEM004", "Synch statement must be a direct member of a class body.", "Move the synch statement directly into a class body.", child);
                break;
            case AST_RETURN_STMT:
                emit_sem(&ctx, "SEM011", "'return' can only be used inside a function.", "Remove 'return' from global scope.", child);
                break;
            default:
                emit_sem(&ctx, "SEM016", "Statements are not allowed at global scope; place executable code inside 'class Main' or a function.", "Move this statement inside 'class Main { ... }'.", child);
                break;
        }
    }

    /* Cleanup arenas */
    free_all_symbols(ctx.current_scope);
    SemType *t = ctx.type_arena;
    while (t) {
        SemType *next = t->next_alloc;
        free(t->params);
        free(t);
        t = next;
    }

    return ctx.oom ? 0 : 1;
}

void semantic_result_free(SemanticResult *result) {
    if (!result) return;
    free(result->diagnostics);
    memset(result, 0, sizeof(*result));
}
