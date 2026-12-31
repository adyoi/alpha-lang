#ifndef ALPHA_IR_H
#define ALPHA_IR_H
/* Minimal IR scaffold (Phase 3). */
typedef struct IRModule IRModule;
IRModule *ir_from_bc(const void *chunk);
void ir_opt_const_fold(IRModule *m);
void ir_opt_const_branch(IRModule *m);
void ir_opt_dead_code(IRModule *m);
void ir_opt_jump_thread(IRModule *m);
void ir_opt_peephole(IRModule *m);
void ir_opt_copy_prop(IRModule *m);
void ir_compact(IRModule *m);
void ir_optimize(IRModule *m);
/* Verify stack balance over the chunk CFG (worklist abstract interpretation).
 * Returns 0 when the bytecode verifies, -1 otherwise. */
int ir_verify(IRModule *m);
void ir_free(IRModule *m);
#endif
