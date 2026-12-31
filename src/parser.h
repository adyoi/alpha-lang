/* parser.h - recursive-descent parser producing an AST. */
#ifndef ALPHA_PARSER_H
#define ALPHA_PARSER_H

#include <stddef.h>

#include "arena.h"
#include "ast.h"
#include "lexer.h"

/* Parse a full source string into a Program allocated in `arena`.
   Returns 1 on success, 0 on error (err buffer filled, err_line/err_col set). */
int parse_program(const char *src,
                  const char *filename,
                  Arena *arena,
                  Program *out,
                  char *err, size_t err_len,
                  int *err_line, int *err_col);

#endif /* ALPHA_PARSER_H */
