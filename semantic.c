#include "semantic.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int append_diagnostic(
    SemanticResult *result,
    const char *code,
    const char *message,
    const char *suggestion,
    const ASTNode *node
) {
    if (result->diagnostic_count == result->diagnostic_capacity) {
        size_t new_capacity = result->diagnostic_capacity == 0
            ? 4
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

static int is_main_class(const ASTNode *node) {
    static const char name[] = "Main";
    const size_t name_length = sizeof(name) - 1;

    if (!node || node->type != AST_CLASS_DECL || !node->lexeme) {
        return 0;
    }

    /*
     * The current parser stores the "class" keyword length in ASTNode.length
     * while lexeme points at the class identifier. Compare the known name
     * length, then use the lexer identifier rule to verify its boundary.
     */
    return strncmp(node->lexeme, name, name_length) == 0 &&
        !is_identifier_part(node->lexeme[name_length]);
}

static int visit_node(
    const ASTNode *node,
    int inside_track,
    int direct_class_member,
    int class_body_block,
    SemanticResult *result
) {
    if (!node) {
        return 1;
    }
    if (node->child_count < 0 ||
        (node->child_count > 0 && !node->children)) {
        return 0;
    }

    if (node->type == AST_TRACK_DECL && !inside_track && !direct_class_member) {
        if (!append_diagnostic(
                result,
                "SEM003",
                "Track declaration must be a direct member of a class body.",
                "Move the track declaration directly into a class body.",
                node)) {
            return 0;
        }
    } else if (node->type == AST_SYNCH_STMT &&
               !inside_track &&
               !direct_class_member) {
        if (!append_diagnostic(
                result,
                "SEM004",
                "Synch statement must be a direct member of a class body.",
                "Move the synch statement directly into a class body.",
                node)) {
            return 0;
        }
    }

    int child_inside_track = inside_track || node->type == AST_TRACK_DECL;
    for (int i = 0; i < node->child_count; i++) {
        const ASTNode *child = node->children[i];
        int child_is_class_body =
            node->type == AST_CLASS_DECL &&
            child &&
            child->type == AST_BLOCK;
        int child_is_direct_class_member =
            node->type == AST_BLOCK && class_body_block;

        if (!visit_node(
                child,
                child_inside_track,
                child_is_direct_class_member,
                child_is_class_body,
                result)) {
            return 0;
        }
    }
    return 1;
}

int semantic_analyze(const ASTNode *root, SemanticResult *result) {
    if (!result) {
        return 0;
    }
    memset(result, 0, sizeof(*result));
    if (!root || root->type != AST_PROGRAM ||
        root->child_count < 0 ||
        (root->child_count > 0 && !root->children)) {
        return 0;
    }

    size_t global_main_count = 0;
    for (int i = 0; i < root->child_count; i++) {
        const ASTNode *child = root->children[i];
        if (!is_main_class(child)) {
            continue;
        }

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

    for (int i = 0; i < root->child_count; i++) {
        if (!visit_node(root->children[i], 0, 0, 0, result)) {
            return 0;
        }
    }
    return 1;
}

void semantic_result_free(SemanticResult *result) {
    if (!result) {
        return;
    }
    free(result->diagnostics);
    memset(result, 0, sizeof(*result));
}
