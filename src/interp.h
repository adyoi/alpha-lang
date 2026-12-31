/* interp.h - tree-walking interpreter. */
#ifndef ALPHA_INTERP_H
#define ALPHA_INTERP_H

#include "arena.h"
#include "ast.h"

/* Run a parsed program. Returns process exit code.
   `argc`/`argv` are user arguments (excluding interpreter + filename),
   exposed to Alpha code via the `args()` builtin. `source_file` is the
   main file path (used for import resolution); may be NULL. */
int interp_run(Program *prog, int argc, char **argv, Arena *arena, const char *source_file);

/* Interactive read-eval-print loop on stdin/stdout. Returns process exit code. */
int interp_repl(Arena *arena);

#endif /* ALPHA_INTERP_H */
