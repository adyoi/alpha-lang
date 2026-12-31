#ifndef ALPHA_COMPILER_BC_H
#define ALPHA_COMPILER_BC_H

#include "ast.h"
#include "bytecode.h"

int bc_compile_program(const Program *prog, Chunk *out);

#endif
