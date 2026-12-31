#include "jit.h"
int jit_available(void) { return 0; }
int jit_run(const Chunk *chunk) { (void)chunk; return -1; /* fallback to VM/interpreter */ }
