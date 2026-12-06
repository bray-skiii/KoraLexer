#ifndef SEMANTIC_H
#define SEMANTIC_H

#include "parser.h"
#include <stddef.h>

typedef struct {
    char code[16];
    char message[256];
    char suggestion[256];
    int line;
    int column;
    int length;
} SemanticDiagnostic;

typedef struct {
    SemanticDiagnostic *diagnostics;
    size_t diagnostic_count;
    size_t diagnostic_capacity;
} SemanticResult;

/*
 * Analyze an AST_PROGRAM tree without taking ownership of it.
 * Returns nonzero on success. On failure, any partial result remains owned by
 * the caller and must still be released with semantic_result_free().
 * The result must be zero-initialized or previously released before use.
 */
int semantic_analyze(const ASTNode *root, SemanticResult *result);
void semantic_result_free(SemanticResult *result);

#endif
