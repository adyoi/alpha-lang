#!/bin/sh
# Build Alpha with a C11 compiler (no CMake needed).
set -e
CC="${CC:-cc}"
"$CC" -std=c11 -O2 -Wall -Wextra -o alpha src/main.c src/lexer.c src/parser.c src/interp.c src/arena.c src/bytecode.c src/vm.c src/compiler_bc.c src/ir.c src/aot.c src/jit.c -lm
echo "Built ./alpha"