#include "ir.h"
#include "bytecode.h"
#include "value.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Minimal IR layer over the bytecode chunk.
 *
 * The IR currently owns no separate instruction list: it is a handle over the
 * compiled Chunk, and optimization passes rewrite the chunk in place. Every
 * rewrite preserves instruction byte length (folded sequences are padded with
 * BC_OP_NOP), so jump offsets stay valid without relocating labels.
 */

struct IRModule { Chunk *chunk; };

IRModule *ir_from_bc(const void *chunk) {
    IRModule *m = (IRModule *)calloc(1, sizeof(IRModule));
    if (!m) return NULL;
    m->chunk = (Chunk *)chunk;
    return m;
}

/* Size in bytes of the instruction starting at `op`. */
static size_t inst_len(uint8_t op) {
    switch (op) {
        case BC_OP_CONST:
        case BC_OP_GET_GLOBAL:
        case BC_OP_SET_GLOBAL:
        case BC_OP_DEFINE_GLOBAL:
        case BC_OP_GET_LOCAL:
        case BC_OP_SET_LOCAL:
        case BC_OP_GET_GLOBAL_SLOT:
        case BC_OP_SET_GLOBAL_SLOT:
            return 2;
        case BC_OP_JUMP:
        case BC_OP_JUMP_IF_FALSE:
        case BC_OP_JUMP_IF_NIL:
        case BC_OP_LOOP:
        case BC_OP_NEW_ARRAY:
        case BC_OP_BUILTIN:
            return 3;
        case BC_OP_CALL:
            return 4;
        case BC_OP_PUSH_HANDLER:
            return 6;
        case BC_OP_POP_HANDLERS:
            return 2;
        default:
            return 1;
    }
}

static int read_u16(const uint8_t *code, size_t off) {
    return ((int)code[off] << 8) | (int)code[off + 1];
}

/* Mark instruction offsets that are jump targets so folding never rewrites
 * an instruction that can be entered from the middle of a sequence. */
static unsigned char *mark_targets(const Chunk *c) {
    unsigned char *targets = (unsigned char *)calloc(c->count ? c->count : 1, 1);
    if (!targets) return NULL;
    size_t off = 0;
    while (off < c->count) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        if (op == BC_OP_JUMP || op == BC_OP_JUMP_IF_FALSE || op == BC_OP_JUMP_IF_NIL) {
            int target = (int)off + 3 + read_u16(c->code, off + 1);
            if (target >= 0 && (size_t)target < c->count) targets[target] = 1;
        } else if (op == BC_OP_LOOP) {
            int target = (int)off + 3 - read_u16(c->code, off + 1);
            if (target >= 0 && (size_t)target < c->count) targets[target] = 1;
        } else if (op == BC_OP_CALL) {
            int target = read_u16(c->code, off + 1); /* absolute entry */
            if (target >= 0 && (size_t)target < c->count) targets[target] = 1;
        } else if (op == BC_OP_PUSH_HANDLER) {
            int t1 = read_u16(c->code, off + 1); /* absolute catch offset */
            if (t1 >= 0 && (size_t)t1 < c->count) targets[t1] = 1;
            int t2 = read_u16(c->code, off + 4); /* absolute finally offset */
            if (t2 != 0xFFFF && t2 >= 0 && (size_t)t2 < c->count) targets[t2] = 1;
        }
        off += len;
    }
    return targets;
}

static int numeric(const Value *v) { return v->kind == VAL_INT || v->kind == VAL_FLOAT; }
static double num(const Value *v) { return v->kind == VAL_INT ? (double)v->as.integer : v->as.number; }

/* Same truthiness the VM uses, for constant condition folding. */
static int truthy_const(const Value *v) {
    switch (v->kind) {
        case VAL_BOOL: return v->as.boolean;
        case VAL_NIL: return 0;
        case VAL_INT: return v->as.integer != 0;
        case VAL_FLOAT: return v->as.number != 0.0;
        case VAL_STRING: return v->as.string && v->as.string[0] != '\0';
        case VAL_ARRAY: return v->as.array && v->as.array->len != 0;
        default: return 1;
    }
}

/* Fold `a op b` with the same semantics as the VM. Returns 0 on success. */
static int fold_values(uint8_t op, const Value *a, const Value *b, Value *out) {
    if (!numeric(a) || !numeric(b)) return -1;
    int ia = a->kind == VAL_INT, ib = b->kind == VAL_INT;
    double da = num(a), db = num(b);
    switch (op) {
        case BC_OP_ADD:
            if (ia && ib) { out->kind = VAL_INT; out->as.integer = a->as.integer + b->as.integer; }
            else { out->kind = VAL_FLOAT; out->as.number = da + db; }
            return 0;
        case BC_OP_SUB:
            if (ia && ib) { out->kind = VAL_INT; out->as.integer = a->as.integer - b->as.integer; }
            else { out->kind = VAL_FLOAT; out->as.number = da - db; }
            return 0;
        case BC_OP_MUL:
            if (ia && ib) { out->kind = VAL_INT; out->as.integer = a->as.integer * b->as.integer; }
            else { out->kind = VAL_FLOAT; out->as.number = da * db; }
            return 0;
        case BC_OP_DIV:
            if (ia && ib) {
                if (b->as.integer == 0) return -1;
                out->kind = VAL_INT; out->as.integer = a->as.integer / b->as.integer;
            } else {
                if (db == 0.0) return -1;
                out->kind = VAL_FLOAT; out->as.number = da / db;
            }
            return 0;
        case BC_OP_MOD:
            if (ia && ib) {
                if (b->as.integer == 0) return -1;
                out->kind = VAL_INT; out->as.integer = a->as.integer % b->as.integer;
            } else {
                if (db == 0.0) return -1;
                out->kind = VAL_FLOAT; out->as.number = fmod(da, db);
            }
            return 0;
        case BC_OP_LT: out->kind = VAL_BOOL; out->as.boolean = da < db; return 0;
        case BC_OP_LE: out->kind = VAL_BOOL; out->as.boolean = da <= db; return 0;
        case BC_OP_GT: out->kind = VAL_BOOL; out->as.boolean = da > db; return 0;
        case BC_OP_GE: out->kind = VAL_BOOL; out->as.boolean = da >= db; return 0;
        default: return -1;
    }
}

void ir_opt_const_fold(IRModule *m) {
    if (!m || !m->chunk) return;
    Chunk *c = m->chunk;
    unsigned char *targets = mark_targets(c);
    if (!targets) return;
    /* Run to a fixpoint (bounded) so nested constant expressions fold too. */
    for (int pass = 0; pass < 16; pass++) {
        int changed = 0;
        size_t off = 0;
        while (off < c->count) {
            uint8_t op = c->code[off];
            size_t len = inst_len(op);
            if (off + len > c->count) break;
            /* Pattern: CONST a, CONST b, [NOP...], <arith>, all instruction-aligned
             * and not entered from the middle. */
            if (op == BC_OP_CONST && off + 5 <= c->count && c->code[off + 2] == BC_OP_CONST) {
                size_t k = off + 4;
                while (k < c->count && c->code[k] == BC_OP_NOP && k < off + 32) k++;
                int clean = k < c->count;
                for (size_t p = off + 1; clean && p <= k; p++) if (targets[p]) clean = 0;
                if (clean) {
                    uint8_t ia = c->code[off + 1], ib = c->code[off + 3];
                    uint8_t bop = c->code[k];
                    if ((size_t)ia < c->const_count && (size_t)ib < c->const_count) {
                        Value res;
                        if (fold_values(bop, &c->consts[ia], &c->consts[ib], &res) == 0) {
                            int ri = chunk_add_const(c, res);
                            if (ri >= 0 && ri <= 255) {
                                c->code[off] = BC_OP_CONST;
                                c->code[off + 1] = (uint8_t)ri;
                                c->code[off + 2] = BC_OP_NOP;
                                c->code[off + 3] = BC_OP_NOP;
                                c->code[k] = BC_OP_NOP;
                                changed = 1;
                            }
                        }
                    }
                }
            }
            /* Pattern: CONST a, [NOP...], <unary NEG/NOT>. */
            else if (op == BC_OP_CONST) {
                size_t k = off + 2;
                while (k < c->count && c->code[k] == BC_OP_NOP && k < off + 16) k++;
                int clean = k < c->count;
                for (size_t p = off + 1; clean && p <= k; p++) if (targets[p]) clean = 0;
                if (clean && (c->code[k] == BC_OP_NEG || c->code[k] == BC_OP_NOT)) {
                    uint8_t ia = c->code[off + 1];
                    if ((size_t)ia < c->const_count) {
                        Value v = c->consts[ia], res;
                        int ok = 0;
                        if (c->code[k] == BC_OP_NEG) {
                            if (v.kind == VAL_INT) { res.kind = VAL_INT; res.as.integer = -v.as.integer; ok = 1; }
                            else if (v.kind == VAL_FLOAT) { res.kind = VAL_FLOAT; res.as.number = -v.as.number; ok = 1; }
                        } else {
                            res.kind = VAL_BOOL; res.as.boolean = !truthy_const(&v); ok = 1;
                        }
                        if (ok) {
                            int ri = chunk_add_const(c, res);
                            if (ri >= 0 && ri <= 255) {
                                c->code[off] = BC_OP_CONST;
                                c->code[off + 1] = (uint8_t)ri;
                                c->code[k] = BC_OP_NOP;
                                changed = 1;
                            }
                        }
                    }
                }
            }
            /* Pattern: TRUE/FALSE/NIL, [NOP...], NOT. */
            else if (op == BC_OP_TRUE || op == BC_OP_FALSE || op == BC_OP_NIL) {
                size_t k = off + 1;
                while (k < c->count && c->code[k] == BC_OP_NOP && k < off + 16) k++;
                int clean = k < c->count;
                for (size_t p = off + 1; clean && p <= k; p++) if (targets[p]) clean = 0;
                if (clean && c->code[k] == BC_OP_NOT) {
                    c->code[off] = (op == BC_OP_TRUE) ? BC_OP_FALSE : BC_OP_TRUE;
                    c->code[k] = BC_OP_NOP;
                    changed = 1;
                }
            }
            off += inst_len(c->code[off]);
        }
        if (!changed) break;
    }
    free(targets);
}

void ir_opt_dead_code(IRModule *m) {
    if (!m || !m->chunk) return;
    Chunk *c = m->chunk;
    if (c->count == 0) return;

    unsigned char *reach = (unsigned char *)calloc(c->count, 1);
    size_t *work = (size_t *)malloc(c->count * sizeof(size_t));
    if (!reach || !work) { free(reach); free(work); return; }

    size_t wcount = 0;
    reach[0] = 1;
    work[wcount++] = 0;
    while (wcount > 0) {
        size_t off = work[--wcount];
        if (off >= c->count) continue;
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) continue;
        size_t succ[3];
        int nsucc = 0;
        if (op == BC_OP_JUMP) {
            int t = (int)off + 3 + read_u16(c->code, off + 1);
            if (t >= 0 && (size_t)t < c->count) succ[nsucc++] = (size_t)t;
        } else if (op == BC_OP_JUMP_IF_FALSE || op == BC_OP_JUMP_IF_NIL) {
            int t = (int)off + 3 + read_u16(c->code, off + 1);
            if (t >= 0 && (size_t)t < c->count) succ[nsucc++] = (size_t)t;
            succ[nsucc++] = off + len;
        } else if (op == BC_OP_LOOP) {
            int t = (int)off + 3 - read_u16(c->code, off + 1);
            if (t >= 0 && (size_t)t < c->count) succ[nsucc++] = (size_t)t;
        } else if (op == BC_OP_CALL) {
            int entry = read_u16(c->code, off + 1); /* absolute entry */
            if (entry >= 0 && (size_t)entry < c->count) succ[nsucc++] = (size_t)entry;
            succ[nsucc++] = off + len;
        } else if (op == BC_OP_PUSH_HANDLER) {
            int ct = read_u16(c->code, off + 1); /* absolute catch offset */
            if (ct >= 0 && (size_t)ct < c->count) succ[nsucc++] = (size_t)ct;
            int ft = read_u16(c->code, off + 4); /* absolute finally offset */
            if (ft != 0xFFFF && ft >= 0 && (size_t)ft < c->count) succ[nsucc++] = (size_t)ft;
            succ[nsucc++] = off + len;
        } else if (op == BC_OP_HALT) {
            /* no successors */
        } else {
            succ[nsucc++] = off + len;
        }
        for (int i = 0; i < nsucc; i++) {
            if (succ[i] < c->count && !reach[succ[i]]) {
                reach[succ[i]] = 1;
                work[wcount++] = succ[i];
            }
        }
    }

    /* Replace unreachable instructions with NOPs (length preserving). */
    size_t off = 0;
    while (off < c->count) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        int any = 0;
        for (size_t i = 0; i < len; i++) if (reach[off + i]) any = 1;
        if (!any) for (size_t i = 0; i < len; i++) c->code[off + i] = BC_OP_NOP;
        off += len;
    }
    free(reach);
    free(work);
}

void ir_opt_jump_thread(IRModule *m) {
    if (!m || !m->chunk) return;
    Chunk *c = m->chunk;
    size_t off = 0;
    while (off < c->count) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        if (op == BC_OP_JUMP || op == BC_OP_JUMP_IF_FALSE || op == BC_OP_JUMP_IF_NIL) {
            int target = (int)off + 3 + read_u16(c->code, off + 1);
            int final = target, steps = 0;
            /* Follow chains of unconditional jumps (bounded to avoid cycles). */
            while (final >= 0 && (size_t)final < c->count && c->code[final] == BC_OP_JUMP && steps < 64) {
                int next = final + 3 + read_u16(c->code, final + 1);
                if (next == final) break;
                final = next;
                steps++;
            }
            if (final == (int)(off + 3)) {
                /* Jump to the immediately following instruction: drop it. */
                c->code[off] = BC_OP_NOP;
                c->code[off + 1] = BC_OP_NOP;
                c->code[off + 2] = BC_OP_NOP;
            } else if (final != target) {
                int rel = final - (int)(off + 3);
                if (rel >= 0 && rel <= 0xffff) {
                    c->code[off + 1] = (uint8_t)((rel >> 8) & 0xff);
                    c->code[off + 2] = (uint8_t)(rel & 0xff);
                }
            }
        }
        off += len;
    }
}

/* Map each constant-pool index to the first index holding an equal string, so
 * global-name operands can be compared even though the compiler does not
 * deduplicate identifier constants. Non-string constants map to themselves. */
static void build_global_ids(const Chunk *c, int *canon) {
    for (int i = 0; i < 256; i++) canon[i] = i;
    int n = (int)(c->const_count < 256 ? c->const_count : 256);
    for (int i = 0; i < n; i++) {
        if (c->consts[i].kind != VAL_STRING || !c->consts[i].as.string) continue;
        for (int j = 0; j < i; j++) {
            if (c->consts[j].kind == VAL_STRING && c->consts[j].as.string &&
                strcmp(c->consts[i].as.string, c->consts[j].as.string) == 0) {
                canon[i] = canon[j];
                break;
            }
        }
    }
}

void ir_opt_peephole(IRModule *m) {
    if (!m || !m->chunk) return;
    Chunk *c = m->chunk;
    unsigned char *targets = mark_targets(c);
    if (!targets) return;
    int canon[256];
    build_global_ids(c, canon);
    size_t off = 0;
    while (off < c->count) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        /* CONST/TRUE/FALSE/NIL followed by POP: value is discarded. */
        int is_push_const = (op == BC_OP_CONST || op == BC_OP_TRUE || op == BC_OP_FALSE || op == BC_OP_NIL);
        if (is_push_const && off + len < c->count && c->code[off + len] == BC_OP_POP) {
            int clean = !targets[off + len];
            for (size_t p = off; clean && p < off + len; p++) if (targets[p]) clean = 0;
            if (clean) {
                for (size_t p = 0; p < len; p++) c->code[off + p] = BC_OP_NOP;
                c->code[off + len] = BC_OP_NOP;
            }
        }
        /* DUP; POP: no net stack effect. */
        else if (op == BC_OP_DUP && off + 2 <= c->count && c->code[off + 1] == BC_OP_POP && !targets[off + 1]) {
            c->code[off] = BC_OP_NOP;
            c->code[off + 1] = BC_OP_NOP;
        }
        /* GET_GLOBAL x; SET_GLOBAL x: assignment of a variable to itself. */
        else if (op == BC_OP_GET_GLOBAL && off + 4 <= c->count && c->code[off + 2] == BC_OP_SET_GLOBAL &&
                 canon[c->code[off + 1]] == canon[c->code[off + 3]] && !targets[off + 2] && !targets[off + 3]) {
            c->code[off + 2] = BC_OP_NOP;
            c->code[off + 3] = BC_OP_NOP;
        }
        /* EQ; NOT -> NE and NE; NOT -> EQ (exact negation of equality). */
        else if ((op == BC_OP_EQ || op == BC_OP_NE) && off + 2 <= c->count &&
                 c->code[off + 1] == BC_OP_NOT && !targets[off + 1]) {
            c->code[off] = op == BC_OP_EQ ? BC_OP_NE : BC_OP_EQ;
            c->code[off + 1] = BC_OP_NOP;
        }
        /* GET_LOCAL s; SET_LOCAL s: self-store. */
        else if (op == BC_OP_GET_LOCAL && off + 4 <= c->count && c->code[off + 2] == BC_OP_SET_LOCAL &&
                 c->code[off + 1] == c->code[off + 3] && !targets[off + 2] && !targets[off + 3]) {
            c->code[off + 2] = BC_OP_NOP;
            c->code[off + 3] = BC_OP_NOP;
        }
        off += inst_len(c->code[off]);
    }
    free(targets);
}

/* Fold a constant condition feeding a conditional jump. The jump opcodes
 * peek at the top of the stack (they do not pop), so the pushed constant is
 * left in place and only the jump itself is rewritten. */
void ir_opt_const_branch(IRModule *m) {
    if (!m || !m->chunk) return;
    Chunk *c = m->chunk;
    unsigned char *targets = mark_targets(c);
    if (!targets) return;
    size_t off = 0;
    while (off < c->count) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        int push_len = 0, known = 0, truth = 0, isnil = 0;
        if (op == BC_OP_TRUE) { push_len = 1; known = 1; truth = 1; }
        else if (op == BC_OP_FALSE) { push_len = 1; known = 1; }
        else if (op == BC_OP_NIL) { push_len = 1; known = 1; isnil = 1; }
        else if (op == BC_OP_CONST && (size_t)c->code[off + 1] < c->const_count) {
            push_len = 2; known = 1;
            truth = truthy_const(&c->consts[c->code[off + 1]]);
            isnil = c->consts[c->code[off + 1]].kind == VAL_NIL;
        }
        size_t joff = off + (size_t)push_len;
        if (known && push_len && joff + 3 <= c->count && !targets[joff] &&
            (c->code[joff] == BC_OP_JUMP_IF_FALSE || c->code[joff] == BC_OP_JUMP_IF_NIL)) {
            int always = (c->code[joff] == BC_OP_JUMP_IF_FALSE) ? !truth : isnil;
            if (always) {
                c->code[joff] = BC_OP_JUMP; /* same 3-byte encoding */
            } else {
                c->code[joff] = BC_OP_NOP;
                c->code[joff + 1] = BC_OP_NOP;
                c->code[joff + 2] = BC_OP_NOP;
            }
        }
        off += len;
    }
    free(targets);
}

/* Basic-block-local global copy propagation. `GET_GLOBAL s; SET_GLOBAL g`
 * makes g an alias of s (SET peeks, leaving the value on the stack), so a
 * later `GET_GLOBAL g` can read s instead. Aliases are dropped when either
 * name is written, when a call may mutate globals, and at block boundaries. */
void ir_opt_copy_prop(IRModule *m) {
    if (!m || !m->chunk) return;
    Chunk *c = m->chunk;
    unsigned char *targets = mark_targets(c);
    if (!targets) return;
    int canon[256];
    build_global_ids(c, canon);
    int copy_root[256];
    for (int i = 0; i < 256; i++) copy_root[i] = -1;
    int prev_get = -1;
    int boundary = 1;
    size_t off = 0;
    while (off < c->count) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        if (boundary || targets[off]) {
            for (int i = 0; i < 256; i++) copy_root[i] = -1;
            prev_get = -1;
        }
        int cur_get = -1;
        if (op == BC_OP_GET_GLOBAL) {
            int g = canon[c->code[off + 1]];
            int r = copy_root[g];
            if (r >= 0 && r != g) { c->code[off + 1] = (uint8_t)r; g = r; }
            cur_get = g;
        } else if (op == BC_OP_SET_GLOBAL) {
            int g = canon[c->code[off + 1]];
            for (int i = 0; i < 256; i++) if (i == g || copy_root[i] == g) copy_root[i] = -1;
            if (prev_get >= 0 && prev_get != g) copy_root[g] = prev_get;
        } else if (op == BC_OP_DEFINE_GLOBAL) {
            int g = canon[c->code[off + 1]];
            for (int i = 0; i < 256; i++) if (i == g || copy_root[i] == g) copy_root[i] = -1;
        } else if (op == BC_OP_CALL) {
            for (int i = 0; i < 256; i++) copy_root[i] = -1;
        }
        prev_get = cur_get;
        boundary = (op == BC_OP_JUMP || op == BC_OP_JUMP_IF_FALSE || op == BC_OP_JUMP_IF_NIL ||
                    op == BC_OP_LOOP || op == BC_OP_CALL || op == BC_OP_RETURN || op == BC_OP_HALT ||
                    op == BC_OP_THROW || op == BC_OP_PUSH_HANDLER || op == BC_OP_FIN_DONE);
        off += len;
    }
    free(targets);
}

void ir_compact(IRModule *m) {
    if (!m || !m->chunk) return;
    Chunk *c = m->chunk;
    if (c->count == 0) return;

    /* Map old instruction-start offsets -> new offsets (NOP instructions are
     * dropped). SIZE_MAX means "no such instruction". */
    size_t *map = (size_t *)malloc((c->count + 1) * sizeof(size_t));
    if (!map) return;
    for (size_t i = 0; i <= c->count; i++) map[i] = (size_t)-1;

    size_t new_count = 0;
    for (size_t off = 0; off < c->count;) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        if (op != BC_OP_NOP) { map[off] = new_count; new_count += len; }
        off += len;
    }

    uint8_t *new_code = (uint8_t *)malloc(new_count ? new_count : 1);
    int *new_lines = (int *)malloc((new_count ? new_count : 1) * sizeof(int));
    if (!new_code || !new_lines) { free(new_code); free(new_lines); free(map); return; }

    int ok = 1;
    for (size_t off = 0; off < c->count;) {
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) break;
        if (op != BC_OP_NOP) {
            size_t noff = map[off];
            for (size_t i = 0; i < len; i++) { new_code[noff + i] = c->code[off + i]; new_lines[noff + i] = c->lines[off + i]; }
            if (op == BC_OP_JUMP || op == BC_OP_JUMP_IF_FALSE || op == BC_OP_JUMP_IF_NIL) {
                int target = (int)off + 3 + read_u16(c->code, off + 1);
                if (target < 0 || (size_t)target >= c->count || map[target] == (size_t)-1) { ok = 0; break; }
                int rel = (int)map[target] - (int)(noff + 3);
                if (rel < 0 || rel > 0xffff) { ok = 0; break; }
                new_code[noff + 1] = (uint8_t)((rel >> 8) & 0xff);
                new_code[noff + 2] = (uint8_t)(rel & 0xff);
            } else if (op == BC_OP_LOOP) {
                int target = (int)off + 3 - read_u16(c->code, off + 1);
                if (target < 0 || (size_t)target >= c->count || map[target] == (size_t)-1) { ok = 0; break; }
                int rel = (int)(noff + 3) - (int)map[target];
                if (rel < 0 || rel > 0xffff) { ok = 0; break; }
                new_code[noff + 1] = (uint8_t)((rel >> 8) & 0xff);
                new_code[noff + 2] = (uint8_t)(rel & 0xff);
            } else if (op == BC_OP_CALL) {
                int entry = read_u16(c->code, off + 1);
                if (entry < 0 || (size_t)entry >= c->count || map[entry] == (size_t)-1 || map[entry] > 0xffff) { ok = 0; break; }
                new_code[noff + 1] = (uint8_t)((map[entry] >> 8) & 0xff);
                new_code[noff + 2] = (uint8_t)(map[entry] & 0xff);
            } else if (op == BC_OP_PUSH_HANDLER) {
                int entry = read_u16(c->code, off + 1); /* absolute catch offset */
                if (entry < 0 || (size_t)entry >= c->count || map[entry] == (size_t)-1 || map[entry] > 0xffff) { ok = 0; break; }
                new_code[noff + 1] = (uint8_t)((map[entry] >> 8) & 0xff);
                new_code[noff + 2] = (uint8_t)(map[entry] & 0xff);
                int fin = read_u16(c->code, off + 4); /* absolute finally offset */
                if (fin != 0xFFFF) {
                    if (fin < 0 || (size_t)fin >= c->count || map[fin] == (size_t)-1 || map[fin] > 0xffff) { ok = 0; break; }
                    new_code[noff + 4] = (uint8_t)((map[fin] >> 8) & 0xff);
                    new_code[noff + 5] = (uint8_t)(map[fin] & 0xff);
                }
            }
        }
        off += len;
    }

    if (ok) {
        free(c->code);
        free(c->lines);
        c->code = new_code;
        c->lines = new_lines;
        c->count = new_count;
        c->cap = new_count;
    } else {
        free(new_code);
        free(new_lines);
    }
    free(map);
}

void ir_optimize(IRModule *m) {
    ir_opt_const_fold(m);
    ir_opt_const_branch(m);
    ir_opt_dead_code(m);
    ir_opt_jump_thread(m);
    ir_opt_peephole(m);
    ir_opt_copy_prop(m);
    /* second round: earlier passes can expose new patterns */
    ir_opt_const_branch(m);
    ir_opt_jump_thread(m);
    ir_opt_const_fold(m);
    /* drop the NOP padding created by the passes and relocate jumps */
    ir_compact(m);
}

void ir_free(IRModule *m) { free(m); }

/* ---- stack-depth verification ---- */

static int op_stack_effect(uint8_t op, const Chunk *c, size_t off) {
    switch (op) {
        case BC_OP_CONST: case BC_OP_TRUE: case BC_OP_FALSE: case BC_OP_NIL:
        case BC_OP_GET_GLOBAL: case BC_OP_GET_LOCAL: case BC_OP_GET_GLOBAL_SLOT:
            return 1;
        case BC_OP_DEFINE_GLOBAL: return -1;
        case BC_OP_POP: case BC_OP_ADD: case BC_OP_SUB: case BC_OP_MUL: case BC_OP_DIV:
        case BC_OP_MOD: case BC_OP_EQ: case BC_OP_NE: case BC_OP_LT: case BC_OP_LE:
        case BC_OP_GT: case BC_OP_GE: case BC_OP_BIT_AND: case BC_OP_BIT_OR:
        case BC_OP_BIT_XOR: case BC_OP_SHL: case BC_OP_SHR: case BC_OP_PRINT:
        case BC_OP_PRINTLN: case BC_OP_GET_INDEX:
            return -1;
        case BC_OP_SET_INDEX: return -2;
        case BC_OP_THROW: return -1;
        case BC_OP_EXIT_MAIN: return -1;
        case BC_OP_DUP: return 1;
        case BC_OP_NEW_ARRAY: return 1 - (int)(((unsigned)c->code[off + 1] << 8) | c->code[off + 2]);
        case BC_OP_CALL: return 1 - (int)c->code[off + 3];
        case BC_OP_BUILTIN: return 1 - (int)c->code[off + 2];
        default: return 0;
    }
}

int ir_verify(IRModule *m) {
    if (!m || !m->chunk) return -1;
    Chunk *c = m->chunk;
    if (c->count == 0) return 0;
    int *depth = (int *)malloc(c->count * sizeof(int));
    size_t *work = (size_t *)malloc(c->count * sizeof(size_t));
    if (!depth || !work) { free(depth); free(work); return -1; }
    for (size_t i = 0; i < c->count; i++) depth[i] = -1;
    size_t head = 0, tail = 0;
    depth[0] = 0; work[tail++] = 0;
    int ok = 1;
    while (head < tail && ok) {
        size_t off = work[head++];
        uint8_t op = c->code[off];
        size_t len = inst_len(op);
        if (off + len > c->count) { ok = 0; break; }
        int d = depth[off];
        if (op == BC_OP_HALT) {
            if (d != 0) { fprintf(stderr, "ir_verify: stack not empty at HALT (offset %zu, depth %d)\n", off, d); ok = 0; }
            continue;
        }
        if (op == BC_OP_RETURN) {
            if (d < 1) { fprintf(stderr, "ir_verify: RETURN with empty stack (offset %zu)\n", off); ok = 0; }
            continue;
        }
        int nd = d + op_stack_effect(op, c, off);
        if (nd < 0) { fprintf(stderr, "ir_verify: stack underflow at offset %zu (depth %d)\n", off, d); ok = 0; break; }
        size_t succ[3]; int nsucc = 0;
        if (op == BC_OP_JUMP) {
            int t = (int)off + 3 + read_u16(c->code, off + 1);
            if (t < 0 || (size_t)t >= c->count) { ok = 0; break; }
            succ[nsucc++] = (size_t)t;
        } else if (op == BC_OP_JUMP_IF_FALSE || op == BC_OP_JUMP_IF_NIL) {
            int t = (int)off + 3 + read_u16(c->code, off + 1);
            if (t < 0 || (size_t)t >= c->count) { ok = 0; break; }
            succ[nsucc++] = (size_t)t;
            succ[nsucc++] = off + len;
        } else if (op == BC_OP_LOOP) {
            int t = (int)off + 3 - read_u16(c->code, off + 1);
            if (t < 0 || (size_t)t >= c->count) { ok = 0; break; }
            succ[nsucc++] = (size_t)t;
        } else if (op == BC_OP_CALL) {
            int entry = read_u16(c->code, off + 1);
            if (entry < 0 || (size_t)entry >= c->count) { ok = 0; break; }
            if (depth[entry] == -1) { depth[entry] = 0; work[tail++] = (size_t)entry; }
            else if (depth[entry] != 0) { fprintf(stderr, "ir_verify: call entry depth mismatch at %d\n", entry); ok = 0; break; }
            succ[nsucc++] = off + len;
        } else if (op == BC_OP_PUSH_HANDLER) {
            int ct = read_u16(c->code, off + 1); /* absolute catch offset */
            if (ct < 0 || (size_t)ct >= c->count) { ok = 0; break; }
            succ[nsucc++] = (size_t)ct;
            int ft = read_u16(c->code, off + 4); /* absolute finally offset */
            if (ft != 0xFFFF) {
                if (ft < 0 || (size_t)ft >= c->count) { ok = 0; break; }
                succ[nsucc++] = (size_t)ft;
            }
            succ[nsucc++] = off + len;
        } else {
            succ[nsucc++] = off + len;
        }
        for (int i = 0; i < nsucc && ok; i++) {
            size_t s = succ[i];
            if (s >= c->count) { ok = 0; break; }
            if (depth[s] == -1) { depth[s] = nd; work[tail++] = s; }
            else if (depth[s] != nd) { fprintf(stderr, "ir_verify: stack depth mismatch at offset %zu (have %d, expect %d)\n", s, depth[s], nd); ok = 0; }
        }
    }
    free(depth); free(work);
    return ok ? 0 : -1;
}
