#ifndef ALPHA_JIT_H
#define ALPHA_JIT_H
#include "bytecode.h"
int jit_available(void);
int jit_run(const Chunk *chunk); /* returns -1 if unavailable */
#endif
