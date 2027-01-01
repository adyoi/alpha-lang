#ifndef ALPHA_WASM_H
#define ALPHA_WASM_H

#include "bytecode.h"

/* Emit a self-contained WAT module (bytecode-embedded VM subset, AOT-style).
 * The module embeds the program bytecode in linear memory and implements the
 * VM in WebAssembly text format: value stack, handlers, every opcode and
 * builtin as a WAT func. tests/wasm/run.js assembles + runs it on Node;
 * wasmtime / any WAT assembler works too.
 * Returns 0 on success, -1 on I/O or pool overflow. */
int wasm_emit_wat(const Chunk *chunk, const char *out_path);

#endif