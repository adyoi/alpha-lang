#ifndef ALPHA_VM_H
#define ALPHA_VM_H

#include "bytecode.h"

typedef enum { VM_OK, VM_COMPILE_ERROR, VM_RUNTIME_ERROR } VMResult;

VMResult vm_run_chunk(Chunk *chunk);

/* Exit code produced by the auto-called main() in the last vm_run_chunk. */
int vm_exit_code(void);

#endif
