#include "compiler_bc.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static void emit_byte(Chunk *c, uint8_t b, int line) { chunk_write(c, b, line); }
static void emit2(Chunk *c, uint8_t a, uint8_t b, int line) { emit_byte(c,a,line); emit_byte(c,b,line); }
static int emit_const(Chunk *c, Value v, int line) {
    int idx = chunk_add_const(c, v);
    if (idx > 255) return -1;
    emit2(c, BC_OP_CONST, (uint8_t)idx, line);
    return 0;
}
static int emit_jump(Chunk *c, uint8_t op, int line) { emit_byte(c, op, line); emit_byte(c, 0xff, line); emit_byte(c, 0xff, line); return (int)c->count - 2; }
static void patch_jump(Chunk *c, int off) {
    size_t jump = c->count - (size_t)off - 2;
    if (jump > 0xffff) jump = 0xffff;
    c->code[off] = (jump >> 8) & 0xff;
    c->code[off+1] = jump & 0xff;
}

typedef struct { int start; int continue_target; int break_jumps[256]; int break_count; int continue_jumps[256]; int continue_count; int continue_is_jump; int is_switch; int local_break_base; int local_continue_base; int entry_handler_depth; } Loop;
static Loop loops[64]; static int loop_sp = 0;
/* Compile-time count of try handlers opened in the current compilation unit.
 * break/continue emit POP_HANDLERS <delta> against the enclosing loop/switch
 * entry depth so stale handlers never survive a region exit. */
static int handler_depth = 0;
static void loop_push(int start, int continue_target, int continue_is_jump){ Loop*l=&loops[loop_sp++]; l->start=start; l->continue_target=continue_target; l->break_count=0; l->continue_count=0; l->continue_is_jump=continue_is_jump; l->is_switch=0; l->local_break_base=0; l->local_continue_base=0; l->entry_handler_depth=handler_depth; }
static void loop_patch_breaks(Chunk*c){ Loop*l=&loops[loop_sp-1]; for(int i=0;i<l->break_count;i++) patch_jump(c,l->break_jumps[i]); }
static void loop_patch_continues(Chunk*c){ Loop*l=&loops[loop_sp-1]; for(int i=0;i<l->continue_count;i++) patch_jump(c,l->continue_jumps[i]); }
static void loop_pop(void){ loop_sp--; }
static void emit_loop(Chunk *c, int loop_start, int line) {
    emit_byte(c, BC_OP_LOOP, line);
    size_t off = c->count - (size_t)loop_start + 2;
    if (off > 0xffff) off = 0xffff;
    emit_byte(c, (off >> 8) & 0xff, line);
    emit_byte(c, off & 0xff, line);
}

static Value str_const(const char *s) { Value v; v.kind = VAL_STRING; v.as.string = (char*)s; return v; }
static Value int_const(long long n) { Value v; v.kind = VAL_INT; v.as.integer = n; return v; }
static Value float_const(double d) { Value v; v.kind = VAL_FLOAT; v.as.number = d; return v; }

/* ---- locals (inside functions) ---- */
typedef struct { const char *name; int slot; } Local;
static Local locals[256];
static int local_count = 0;
static int in_function = 0;
/* Nesting depth of blocks at top level (outside functions). Declarations in
 * such blocks are frame locals of the script frame, not globals, so block
 * shadowing behaves like the interpreter's child environments. */
static int script_block_depth = 0;

/* ---- top-level function table ---- */
typedef struct { const char *name; const Stmt *stmt; int entry; int param_count; } BcFunc;
static BcFunc funcs[64];
static int func_count = 0;
static int call_patch_off[256];
static int call_patch_func[256];
static int call_patch_count = 0;

static int resolve_local(const char *name) {
    for (int i = local_count - 1; i >= 0; i--)
        if (locals[i].name && strcmp(locals[i].name, name) == 0) return locals[i].slot;
    return -1;
}
static int find_func(const char *name) {
    for (int i = 0; i < func_count; i++)
        if (strcmp(funcs[i].name, name) == 0) return i;
    return -1;
}

/* Map builtin calls supported by the VM subset to their opcode id. */
static int builtin_id(const char *name, size_t argc) {
    if (strcmp(name, "push") == 0 && argc >= 2) return BC_B_PUSH;
    if (strcmp(name, "pop") == 0 && argc == 1) return BC_B_POP;
    if (strcmp(name, "shift") == 0 && argc == 1) return BC_B_SHIFT;
    if (strcmp(name, "unshift") == 0 && argc >= 2) return BC_B_UNSHIFT;
    if (strcmp(name, "abs") == 0 && argc == 1) return BC_B_ABS;
    if (strcmp(name, "min") == 0 && argc >= 1) return BC_B_MIN;
    if (strcmp(name, "max") == 0 && argc >= 1) return BC_B_MAX;
    if (strcmp(name, "is_null") == 0 && argc == 1) return BC_B_IS_NULL;
    if (strcmp(name, "is_int") == 0 && argc == 1) return BC_B_IS_INT;
    if (strcmp(name, "is_float") == 0 && argc == 1) return BC_B_IS_FLOAT;
    if (strcmp(name, "is_number") == 0 && argc == 1) return BC_B_IS_NUMBER;
    if (strcmp(name, "is_bool") == 0 && argc == 1) return BC_B_IS_BOOL;
    if (strcmp(name, "is_string") == 0 && argc == 1) return BC_B_IS_STRING;
    if (strcmp(name, "is_array") == 0 && argc == 1) return BC_B_IS_ARRAY;
    if (strcmp(name, "sqrt") == 0 && argc == 1) return BC_B_SQRT;
    if (strcmp(name, "pow") == 0 && argc == 2) return BC_B_POW;
    if (strcmp(name, "floor") == 0 && argc == 1) return BC_B_FLOOR;
    if (strcmp(name, "ceil") == 0 && argc == 1) return BC_B_CEIL;
    if (strcmp(name, "trunc") == 0 && argc == 1) return BC_B_TRUNC;
    if (strcmp(name, "clamp") == 0 && argc == 3) return BC_B_CLAMP;
    if (strcmp(name, "lerp") == 0 && argc == 3) return BC_B_LERP;
    if (strcmp(name, "round") == 0 && (argc == 1 || argc == 2)) return BC_B_ROUND;
    if ((strcmp(name, "upper") == 0 || strcmp(name, "uppercase") == 0 || strcmp(name, "to_upper") == 0) && argc == 1) return BC_B_UPPER;
    if ((strcmp(name, "lower") == 0 || strcmp(name, "lowercase") == 0 || strcmp(name, "to_lower") == 0) && argc == 1) return BC_B_LOWER;
    if ((strcmp(name, "trim") == 0 || strcmp(name, "strip") == 0) && argc == 1) return BC_B_TRIM;
    if ((strcmp(name, "trim_left") == 0 || strcmp(name, "ltrim") == 0 || strcmp(name, "lstrip") == 0) && argc == 1) return BC_B_TRIM_LEFT;
    if ((strcmp(name, "trim_right") == 0 || strcmp(name, "rtrim") == 0 || strcmp(name, "rstrip") == 0) && argc == 1) return BC_B_TRIM_RIGHT;
    if ((strcmp(name, "contains") == 0 || strcmp(name, "has") == 0) && argc == 2) return BC_B_CONTAINS;
    if ((strcmp(name, "starts_with") == 0 || strcmp(name, "startswith") == 0) && argc == 2) return BC_B_STARTS_WITH;
    if ((strcmp(name, "ends_with") == 0 || strcmp(name, "endswith") == 0) && argc == 2) return BC_B_ENDS_WITH;
    if ((strcmp(name, "index_of") == 0 || strcmp(name, "index") == 0) && argc == 2) return BC_B_INDEX_OF;
    if (strcmp(name, "repeat") == 0 && argc == 2) return BC_B_REPEAT;
    if ((strcmp(name, "substring") == 0 || strcmp(name, "substr") == 0) && argc == 3) return BC_B_SUBSTRING;
    if (strcmp(name, "chars") == 0 && argc == 1) return BC_B_CHARS;
    if (strcmp(name, "sum") == 0 && argc == 1) return BC_B_SUM;
    if ((strcmp(name, "first") == 0 || strcmp(name, "head") == 0) && argc == 1) return BC_B_FIRST;
    if (strcmp(name, "last") == 0 && argc == 1) return BC_B_LAST;
    if (strcmp(name, "split") == 0 && argc == 2) return BC_B_SPLIT;
    if ((strcmp(name, "reverse") == 0 || strcmp(name, "reversed") == 0) && argc == 1) return BC_B_REVERSE;
    if ((strcmp(name, "unique") == 0 || strcmp(name, "uniq") == 0) && argc == 1) return BC_B_UNIQUE;
    if (strcmp(name, "slice") == 0 && argc == 3) return BC_B_SLICE;
    if (strcmp(name, "join") == 0 && argc == 2) return BC_B_JOIN;
    if (strcmp(name, "includes") == 0 && argc == 2) return BC_B_INCLUDES;
    if ((strcmp(name, "sort") == 0 || strcmp(name, "sorted") == 0) && argc == 1) return BC_B_SORT;
    if (strcmp(name, "range") == 0 && argc >= 1 && argc <= 3) return BC_B_RANGE;
    if (strcmp(name, "enumerate") == 0 && argc == 1) return BC_B_ENUMERATE;
    if (strcmp(name, "flatten") == 0 && argc == 1) return BC_B_FLATTEN;
    if (strcmp(name, "flatten_deep") == 0 && argc == 1) return BC_B_FLATTEN_DEEP;
    if (strcmp(name, "nth") == 0 && argc == 2) return BC_B_NTH;
    if (strcmp(name, "count") == 0 && argc == 2) return BC_B_COUNT;
    if (strcmp(name, "product") == 0 && argc == 1) return BC_B_PRODUCT;
    if ((strcmp(name, "average") == 0 || strcmp(name, "avg") == 0) && argc == 1) return BC_B_AVERAGE;
    if ((strcmp(name, "to_string") == 0 || strcmp(name, "str") == 0) && argc == 1) return BC_B_TO_STRING;
    if ((strcmp(name, "ord") == 0 || strcmp(name, "ascii") == 0) && argc == 1) return BC_B_ORD;
    if (strcmp(name, "chr") == 0 && argc == 1) return BC_B_CHR;
    if (strcmp(name, "is_even") == 0 && argc == 1) return BC_B_IS_EVEN;
    if (strcmp(name, "is_odd") == 0 && argc == 1) return BC_B_IS_ODD;
    if (strcmp(name, "is_positive") == 0 && argc == 1) return BC_B_IS_POSITIVE;
    if (strcmp(name, "is_negative") == 0 && argc == 1) return BC_B_IS_NEGATIVE;
    if (strcmp(name, "is_zero") == 0 && argc == 1) return BC_B_IS_ZERO;
    if (strcmp(name, "pad_left") == 0 && argc == 3) return BC_B_PAD_LEFT;
    if (strcmp(name, "pad_right") == 0 && argc == 3) return BC_B_PAD_RIGHT;
    if ((strcmp(name, "last_index_of") == 0 || strcmp(name, "rfind") == 0) && argc == 2) return BC_B_LAST_INDEX_OF;
    if (strcmp(name, "zip") == 0 && argc == 2) return BC_B_ZIP;
    if (strcmp(name, "take") == 0 && argc == 2) return BC_B_TAKE;
    if (strcmp(name, "drop") == 0 && argc == 2) return BC_B_DROP;
    if (strcmp(name, "chunk") == 0 && argc == 2) return BC_B_CHUNK;
    if (strcmp(name, "median") == 0 && argc == 1) return BC_B_MEDIAN;
    if (strcmp(name, "variance") == 0 && argc == 1) return BC_B_VARIANCE;
    if (strcmp(name, "stdev") == 0 && argc == 1) return BC_B_STDEV;
    if (strcmp(name, "mode") == 0 && argc == 1) return BC_B_MODE;
    if (strcmp(name, "insert") == 0 && argc == 3) return BC_B_INSERT;
    if ((strcmp(name, "remove") == 0 || strcmp(name, "remove_at") == 0) && argc == 2) return BC_B_REMOVE;
    if (strcmp(name, "swap") == 0 && argc == 3) return BC_B_SWAP;
    if (strcmp(name, "assert") == 0 && (argc == 1 || argc == 2)) return BC_B_ASSERT;
    if ((strcmp(name, "is_empty") == 0 || strcmp(name, "empty") == 0) && argc == 1) return BC_B_IS_EMPTY;
    if (strcmp(name, "coalesce") == 0 && argc >= 1) return BC_B_COALESCE;
    if (strcmp(name, "compact") == 0 && argc == 1) return BC_B_COMPACT;
    if (strcmp(name, "words") == 0 && argc == 1) return BC_B_WORDS;
    if (strcmp(name, "lines") == 0 && argc == 1) return BC_B_LINES;
    if (strcmp(name, "replace") == 0 && argc == 3) return BC_B_REPLACE;
    if (strcmp(name, "replace_once") == 0 && argc == 3) return BC_B_REPLACE_ONCE;
    if (strcmp(name, "split_once") == 0 && argc == 2) return BC_B_SPLIT_ONCE;
    if (strcmp(name, "sha3_256") == 0 && argc == 1) return BC_B_SHA3_256;
    if (strcmp(name, "sha3_512") == 0 && argc == 1) return BC_B_SHA3_512;
    if (strcmp(name, "shake256") == 0 && argc == 2) return BC_B_SHAKE256;
    if (strcmp(name, "tcp_connect") == 0 && argc == 2) return BC_B_TCP_CONNECT;
    if (strcmp(name, "tcp_listen") == 0 && argc == 2) return BC_B_TCP_LISTEN;
    if (strcmp(name, "tcp_accept") == 0 && argc == 1) return BC_B_TCP_ACCEPT;
    if (strcmp(name, "tcp_send") == 0 && argc == 2) return BC_B_TCP_SEND;
    if (strcmp(name, "tcp_recv") == 0 && argc == 2) return BC_B_TCP_RECV;
    if (strcmp(name, "tcp_close") == 0 && argc == 1) return BC_B_TCP_CLOSE;
    if (strcmp(name, "udp_socket") == 0 && argc == 0) return BC_B_UDP_SOCKET;
    if (strcmp(name, "udp_bind") == 0 && argc == 3) return BC_B_UDP_BIND;
    if (strcmp(name, "udp_sendto") == 0 && argc == 4) return BC_B_UDP_SENDTO;
    if (strcmp(name, "udp_recvfrom") == 0 && argc == 2) return BC_B_UDP_RECVFROM;
    if (strcmp(name, "dns_resolve") == 0 && argc == 1) return BC_B_DNS_RESOLVE;
    if (strcmp(name, "sleep_ms") == 0 && argc == 1) return BC_B_SLEEP_MS;
    if (strcmp(name, "clock_ms") == 0 && argc == 0) return BC_B_CLOCK_MS;
    if (strcmp(name, "c_open") == 0 && argc == 1) return BC_B_C_OPEN;
    if (strcmp(name, "c_close") == 0 && argc == 1) return BC_B_C_CLOSE;
    if (strcmp(name, "c_sym") == 0 && argc == 2) return BC_B_C_SYM;
    if (strcmp(name, "c_call_int") == 0 && argc >= 1) return BC_B_C_CALL_INT;
    if (strcmp(name, "c_call_double") == 0 && argc >= 1) return BC_B_C_CALL_DOUBLE;
    if (strcmp(name, "c_call_string") == 0 && argc == 2) return BC_B_C_CALL_STRING;
    if (strcmp(name, "c_dlerror") == 0 && argc == 0) return BC_B_C_DLERROR;
    if (strcmp(name, "env") == 0 && argc == 1) return BC_B_ENV;
    if (strcmp(name, "proc_run") == 0 && argc == 1) return BC_B_PROC_RUN;
    if (strcmp(name, "proc_spawn") == 0 && argc == 1) return BC_B_PROC_SPAWN;
    if (strcmp(name, "proc_wait") == 0 && argc == 1) return BC_B_PROC_WAIT;
    if (strcmp(name, "proc_poll") == 0 && argc == 1) return BC_B_PROC_POLL;
    if (strcmp(name, "c_call") == 0 && argc >= 2) return BC_B_C_CALL;
    return -1;
}

static int compile_expr(Chunk *c, const Expr *e);
static int compile_stmt(Chunk *c, const Stmt *s);

/* Compile a nested statement and pop any locals it left in scope. */
static int compile_scoped(Chunk *c, const Stmt *s) {
    if (!s) return 0;
    int saved = local_count;
    if (compile_stmt(c, s) != 0) return -1;
    for (int i = saved; i < local_count; i++) emit_byte(c, BC_OP_POP, s->line);
    local_count = saved;
    return 0;
}

static int compile_expr(Chunk *c, const Expr *e) {
    if (!e) { emit_byte(c, BC_OP_NIL, 0); return 0; }
    switch (e->kind) {
        case EXPR_INT: return emit_const(c, int_const(e->as.int_value), e->line);
        case EXPR_FLOAT: return emit_const(c, float_const(e->as.float_value), e->line);
        case EXPR_BOOL: emit_byte(c, e->as.bool_value ? BC_OP_TRUE : BC_OP_FALSE, e->line); return 0;
        case EXPR_NIL: emit_byte(c, BC_OP_NIL, e->line); return 0;
        case EXPR_STRING: return emit_const(c, str_const(e->as.string_value), e->line);
        case EXPR_ARRAY: {
            if (e->as.array.count > 0xffff) return -1;
            for (size_t i = 0; i < e->as.array.count; i++)
                if (compile_expr(c, e->as.array.items[i]) != 0) return -1;
            emit_byte(c, BC_OP_NEW_ARRAY, e->line);
            emit_byte(c, (uint8_t)((e->as.array.count >> 8) & 0xff), e->line);
            emit_byte(c, (uint8_t)(e->as.array.count & 0xff), e->line);
            return 0;
        }
        case EXPR_INDEX: {
            if (compile_expr(c, e->as.index.object) != 0) return -1;
            if (compile_expr(c, e->as.index.index) != 0) return -1;
            emit_byte(c, BC_OP_GET_INDEX, e->line);
            return 0;
        }
        case EXPR_FIELD: {
            /* enum-style "Name.MEMBER" on a global variable compiles to
             * GET_GLOBAL of the joined name; anything else (struct fields
             * on locals, method calls) falls back to the interpreter. */
            if (e->as.field.object->kind != EXPR_VAR) return -1;
            const char *base = e->as.field.object->as.var_name;
            if (resolve_local(base) >= 0 || find_func(base) >= 0) return -1;
            size_t a = strlen(base), b = strlen(e->as.field.name);
            char *combo = (char *)malloc(a + 1 + b + 1);
            if (!combo) return -1;
            memcpy(combo, base, a);
            combo[a] = '.';
            memcpy(combo + a + 1, e->as.field.name, b);
            combo[a + b + 1] = '\0';
            int idx = chunk_add_const(c, str_const(combo));
            free(combo);
            if (idx > 255) return -1;
            emit2(c, BC_OP_GET_GLOBAL, (uint8_t)idx, e->line);
            return 0;
        }
        case EXPR_STRUCT:
            return -1; /* struct literals: interpreter only (v0.1.248) */
        case EXPR_VAR: {
            int slot = resolve_local(e->as.var_name);
            if (slot >= 0) { emit2(c, BC_OP_GET_LOCAL, (uint8_t)slot, e->line); return 0; }
            if (find_func(e->as.var_name) >= 0) return -1; /* function values unsupported in VM subset */
            int idx = chunk_add_const(c, str_const(e->as.var_name));
            if (idx > 255) return -1;
            emit2(c, BC_OP_GET_GLOBAL, (uint8_t)idx, e->line);
            return 0;
        }
        case EXPR_UNARY:
            if (compile_expr(c, e->as.unary.operand) != 0) return -1;
            if (e->as.unary.op == OP_NEG) emit_byte(c, BC_OP_NEG, e->line);
            else if (e->as.unary.op == OP_NOT) emit_byte(c, BC_OP_NOT, e->line);
            else if (e->as.unary.op == OP_BITNOT) emit_byte(c, BC_OP_BIT_NOT, e->line);
            else return -1;
            return 0;
        case EXPR_BINARY:
            if (e->as.binary.op == OP_AND) {
                if (compile_expr(c, e->as.binary.left) != 0) return -1;
                int end = emit_jump(c, BC_OP_JUMP_IF_FALSE, e->line);
                emit_byte(c, BC_OP_POP, e->line);
                if (compile_expr(c, e->as.binary.right) != 0) return -1;
                patch_jump(c, end);
                /* Logical ops yield bool (match the interpreter), while the
                 * short-circuit sequence above leaves the raw operand. */
                emit_byte(c, BC_OP_NOT, e->line);
                emit_byte(c, BC_OP_NOT, e->line);
                return 0;
            }
            if (e->as.binary.op == OP_OR) {
                if (compile_expr(c, e->as.binary.left) != 0) return -1;
                int elseJ = emit_jump(c, BC_OP_JUMP_IF_FALSE, e->line);
                int end = emit_jump(c, BC_OP_JUMP, e->line);
                patch_jump(c, elseJ);
                emit_byte(c, BC_OP_POP, e->line);
                if (compile_expr(c, e->as.binary.right) != 0) return -1;
                patch_jump(c, end);
                emit_byte(c, BC_OP_NOT, e->line);
                emit_byte(c, BC_OP_NOT, e->line);
                return 0;
            }
            if (e->as.binary.op == OP_NULL_COALESCE) {
                if (compile_expr(c, e->as.binary.left) != 0) return -1;
                /* JUMP_IF_NIL peeks, so no DUP is needed; both paths must
                 * leave exactly one value on the stack. */
                int rightJump = emit_jump(c, BC_OP_JUMP_IF_NIL, e->line);
                int end = emit_jump(c, BC_OP_JUMP, e->line);
                patch_jump(c, rightJump);
                emit_byte(c, BC_OP_POP, e->line);
                if (compile_expr(c, e->as.binary.right) != 0) return -1;
                patch_jump(c, end);
                return 0;
            }
            if (compile_expr(c, e->as.binary.left) != 0) return -1;
            if (compile_expr(c, e->as.binary.right) != 0) return -1;
            switch (e->as.binary.op) {
                case OP_ADD: emit_byte(c, BC_OP_ADD, e->line); break;
                case OP_SUB: emit_byte(c, BC_OP_SUB, e->line); break;
                case OP_MUL: emit_byte(c, BC_OP_MUL, e->line); break;
                case OP_DIV: emit_byte(c, BC_OP_DIV, e->line); break;
                case OP_MOD: emit_byte(c, BC_OP_MOD, e->line); break;
                case OP_EQ:  emit_byte(c, BC_OP_EQ, e->line); break;
                case OP_NEQ:  emit_byte(c, BC_OP_NE, e->line); break;
                case OP_LT:  emit_byte(c, BC_OP_LT, e->line); break;
                case OP_LE:  emit_byte(c, BC_OP_LE, e->line); break;
                case OP_GT:  emit_byte(c, BC_OP_GT, e->line); break;
                case OP_GE:  emit_byte(c, BC_OP_GE, e->line); break;
                case OP_BITAND: emit_byte(c, BC_OP_BIT_AND, e->line); break;
                case OP_BITOR: emit_byte(c, BC_OP_BIT_OR, e->line); break;
                case OP_BITXOR: emit_byte(c, BC_OP_BIT_XOR, e->line); break;
                case OP_LSHIFT: emit_byte(c, BC_OP_SHL, e->line); break;
                case OP_RSHIFT: emit_byte(c, BC_OP_SHR, e->line); break;
                default: return -1;
            }
            return 0;
        case EXPR_TERNARY: {
            if (compile_expr(c, e->as.ternary.cond) != 0) return -1;
            int jf = emit_jump(c, BC_OP_JUMP_IF_FALSE, e->line);
            emit_byte(c, BC_OP_POP, e->line);
            if (compile_expr(c, e->as.ternary.then_expr) != 0) return -1;
            int je = emit_jump(c, BC_OP_JUMP, e->line);
            patch_jump(c, jf);
            emit_byte(c, BC_OP_POP, e->line);
            if (compile_expr(c, e->as.ternary.else_expr) != 0) return -1;
            patch_jump(c, je);
            return 0;
        }
        case EXPR_ASSIGN: {
            if (e->as.assign.target->kind == EXPR_INDEX) {
                if (e->as.assign.op != ASSIGN_SET) return -1; /* compound index assign: interpreter only */
                if (compile_expr(c, e->as.assign.target->as.index.object) != 0) return -1;
                if (compile_expr(c, e->as.assign.target->as.index.index) != 0) return -1;
                if (compile_expr(c, e->as.assign.value) != 0) return -1;
                emit_byte(c, BC_OP_SET_INDEX, e->line);
                return 0;
            }
            if (e->as.assign.target->kind != EXPR_VAR) return -1;
            const char *name = e->as.assign.target->as.var_name;
            int slot = resolve_local(name);
            if (slot >= 0) {
                if (e->as.assign.op == ASSIGN_SET) {
                    if (compile_expr(c, e->as.assign.value) != 0) return -1;
                } else {
                    emit2(c, BC_OP_GET_LOCAL, (uint8_t)slot, e->line);
                    if (compile_expr(c, e->as.assign.value) != 0) return -1;
                    switch (e->as.assign.op) {
                        case ASSIGN_ADD: emit_byte(c, BC_OP_ADD, e->line); break;
                        case ASSIGN_SUB: emit_byte(c, BC_OP_SUB, e->line); break;
                        case ASSIGN_MUL: emit_byte(c, BC_OP_MUL, e->line); break;
                        case ASSIGN_DIV: emit_byte(c, BC_OP_DIV, e->line); break;
                        case ASSIGN_MOD: emit_byte(c, BC_OP_MOD, e->line); break;
                        default: return -1;
                    }
                }
                emit2(c, BC_OP_SET_LOCAL, (uint8_t)slot, e->line);
                return 0;
            }
            if (find_func(name) >= 0) return -1;
            int idx = chunk_add_const(c, str_const(name));
            if (idx > 255) return -1;
            if (e->as.assign.op == ASSIGN_SET) {
                if (compile_expr(c, e->as.assign.value) != 0) return -1;
            } else {
                /* compound: load current, compute, then set */
                emit2(c, BC_OP_GET_GLOBAL, (uint8_t)idx, e->line);
                if (compile_expr(c, e->as.assign.value) != 0) return -1;
                switch (e->as.assign.op) {
                    case ASSIGN_ADD: emit_byte(c, BC_OP_ADD, e->line); break;
                    case ASSIGN_SUB: emit_byte(c, BC_OP_SUB, e->line); break;
                    case ASSIGN_MUL: emit_byte(c, BC_OP_MUL, e->line); break;
                    case ASSIGN_DIV: emit_byte(c, BC_OP_DIV, e->line); break;
                    case ASSIGN_MOD: emit_byte(c, BC_OP_MOD, e->line); break;
                    default: return -1;
                }
            }
            emit2(c, BC_OP_SET_GLOBAL, (uint8_t)idx, e->line);
            return 0;
        }
        case EXPR_INCDEC: {
            if (e->as.incdec.target->kind != EXPR_VAR) return -1;
            const char *name = e->as.incdec.target->as.var_name;
            int slot = resolve_local(name);
            if (slot >= 0) {
                if (e->as.incdec.is_prefix) {
                    emit2(c, BC_OP_GET_LOCAL, (uint8_t)slot, e->line);
                    emit_const(c, int_const(1), e->line);
                    emit_byte(c, e->as.incdec.is_inc ? BC_OP_ADD : BC_OP_SUB, e->line);
                    emit2(c, BC_OP_SET_LOCAL, (uint8_t)slot, e->line);
                } else {
                    emit2(c, BC_OP_GET_LOCAL, (uint8_t)slot, e->line); /* old (result) */
                    emit2(c, BC_OP_GET_LOCAL, (uint8_t)slot, e->line); /* old for calc */
                    emit_const(c, int_const(1), e->line);
                    emit_byte(c, e->as.incdec.is_inc ? BC_OP_ADD : BC_OP_SUB, e->line);
                    emit2(c, BC_OP_SET_LOCAL, (uint8_t)slot, e->line);
                    emit_byte(c, BC_OP_POP, e->line);
                }
                return 0;
            }
            if (find_func(name) >= 0) return -1;
            int idx = chunk_add_const(c, str_const(name));
            if (idx > 255) return -1;
            if (e->as.incdec.is_prefix) {
                /* ++i / --i : compute new, set, leave new */
                emit2(c, BC_OP_GET_GLOBAL, (uint8_t)idx, e->line);
                emit_const(c, int_const(1), e->line);
                emit_byte(c, e->as.incdec.is_inc ? BC_OP_ADD : BC_OP_SUB, e->line);
                emit2(c, BC_OP_SET_GLOBAL, (uint8_t)idx, e->line);
            } else {
                /* i++ / i-- : leave old as result, set new */
                emit2(c, BC_OP_GET_GLOBAL, (uint8_t)idx, e->line); /* old (result) */
                emit2(c, BC_OP_GET_GLOBAL, (uint8_t)idx, e->line); /* old for calc */
                emit_const(c, int_const(1), e->line);
                emit_byte(c, e->as.incdec.is_inc ? BC_OP_ADD : BC_OP_SUB, e->line);
                emit2(c, BC_OP_SET_GLOBAL, (uint8_t)idx, e->line); /* sets new, leaves new */
                emit_byte(c, BC_OP_POP, e->line); /* pop new, keep old */
            }
            return 0;
        }
        case EXPR_CALL: {
            if (e->as.call.callee->kind == EXPR_VAR) {
                const char *name = e->as.call.callee->as.var_name;
                int is_print = strcmp(name, "print") == 0;
                int is_println = strcmp(name, "println") == 0;
                if ((is_print || is_println) && resolve_local(name) < 0 && find_func(name) < 0) {
                    if (e->as.call.arg_count == 0) {
                        if (is_println) { int idx = chunk_add_const(c, str_const("")); if (idx>255) return -1; emit2(c, BC_OP_CONST, (uint8_t)idx, e->line); emit_byte(c, BC_OP_PRINTLN, e->line); }
                        emit_byte(c, BC_OP_NIL, e->line);
                        return 0;
                    }
                    for (size_t i = 0; i < e->as.call.arg_count; i++) {
                        if (compile_expr(c, e->as.call.args[i]) != 0) return -1;
                        int last = (i + 1 == e->as.call.arg_count);
                        if (is_println && last) emit_byte(c, BC_OP_PRINTLN, e->line);
                        else {
                            emit_byte(c, BC_OP_PRINT, e->line);
                            if (!last) { int sp = chunk_add_const(c, str_const(" ")); if (sp>255) return -1; emit2(c, BC_OP_CONST, (uint8_t)sp, e->line); emit_byte(c, BC_OP_PRINT, e->line); }
                        }
                    }
                    emit_byte(c, BC_OP_NIL, e->line);
                    return 0;
                }
                if (strcmp(name, "len") == 0 && e->as.call.arg_count == 1 && resolve_local(name) < 0 && find_func(name) < 0) {
                    if (compile_expr(c, e->as.call.args[0]) != 0) return -1;
                    emit_byte(c, BC_OP_LEN, e->line);
                    return 0;
                }
                int bid = builtin_id(name, e->as.call.arg_count);
                if (bid >= 0 && e->as.call.arg_count <= 255 && resolve_local(name) < 0 && find_func(name) < 0) {
                    for (size_t i = 0; i < e->as.call.arg_count; i++)
                        if (compile_expr(c, e->as.call.args[i]) != 0) return -1;
                    emit_byte(c, BC_OP_BUILTIN, e->line);
                    emit_byte(c, (uint8_t)bid, e->line);
                    emit_byte(c, (uint8_t)e->as.call.arg_count, e->line);
                    return 0;
                }
                int fi = find_func(name);
                if (fi >= 0 && resolve_local(name) < 0) {
                    if (e->as.call.arg_count != (size_t)funcs[fi].param_count) return -1;
                    if (e->as.call.arg_count > 255) return -1;
                    for (size_t i = 0; i < e->as.call.arg_count; i++)
                        if (compile_expr(c, e->as.call.args[i]) != 0) return -1;
                    emit_byte(c, BC_OP_CALL, e->line);
                    int off = (int)c->count;
                    emit_byte(c, 0, e->line);
                    emit_byte(c, 0, e->line); /* entry patched after all functions compile */
                    emit_byte(c, (uint8_t)e->as.call.arg_count, e->line);
                    if (call_patch_count >= 256) return -1;
                    call_patch_off[call_patch_count] = off;
                    call_patch_func[call_patch_count] = fi;
                    call_patch_count++;
                    return 0;
                }
            }
            return -1;
        }
        default:
            return -1;
    }
}

static int compile_stmt(Chunk *c, const Stmt *s) {
    if (!s) return 0;
    switch (s->kind) {
        case STMT_EXPR:
            if (compile_expr(c, s->as.expr) != 0) return -1;
            emit_byte(c, BC_OP_POP, s->line);
            return 0;
        case STMT_VAR_DECL: {
            if (s->as.var_decl.init) {
                if (compile_expr(c, s->as.var_decl.init) != 0) return -1;
            } else {
                /* Type default, matching the interpreter (and LANGUAGE.md). */
                switch (s->as.var_decl.type) {
                    case TYPE_INT:    if (emit_const(c, int_const(0), s->line) != 0) return -1; break;
                    case TYPE_FLOAT:  if (emit_const(c, float_const(0.0), s->line) != 0) return -1; break;
                    case TYPE_BOOL:   emit_byte(c, BC_OP_FALSE, s->line); break;
                    case TYPE_STRING: if (emit_const(c, str_const(""), s->line) != 0) return -1; break;
                    case TYPE_ARRAY:
                        emit_byte(c, BC_OP_NEW_ARRAY, s->line);
                        emit_byte(c, 0, s->line);
                        emit_byte(c, 0, s->line);
                        break;
                    default: emit_byte(c, BC_OP_NIL, s->line); break;
                }
            }
            if (in_function || script_block_depth > 0) {
                if (local_count >= 256) return -1;
                locals[local_count].name = s->as.var_decl.name;
                locals[local_count].slot = local_count;
                local_count++;
                return 0;
            }
            int idx = chunk_add_const(c, str_const(s->as.var_decl.name));
            if (idx > 255) return -1;
            emit2(c, BC_OP_DEFINE_GLOBAL, (uint8_t)idx, s->line);
            return 0;
        }
        case STMT_VAR_DECLS:
            for (size_t i = 0; i < s->as.block.count; i++) if (compile_stmt(c, s->as.block.stmts[i]) != 0) return -1;
            return 0;
        case STMT_BLOCK: {
            int saved = local_count;
            if (!in_function) script_block_depth++;
            for (size_t i = 0; i < s->as.block.count; i++) if (compile_stmt(c, s->as.block.stmts[i]) != 0) return -1;
            if (!in_function) script_block_depth--;
            for (int i = saved; i < local_count; i++) emit_byte(c, BC_OP_POP, s->line);
            local_count = saved;
            return 0;
        }
        case STMT_EMPTY:
        case STMT_TYPEDEF:
        case STMT_IMPORT:
        case STMT_STRUCT:
            return 0;
        case STMT_ENUM: {
            /* Mirror the interpreter: each member is a const global, plus a
             * namespaced Enum.Member global. */
            for (size_t i = 0; i < s->as.enum_decl.count; i++) {
                EnumMember *m = &s->as.enum_decl.members[i];
                if (emit_const(c, int_const(m->value), s->line) != 0) return -1;
                int idx = chunk_add_const(c, str_const(m->name));
                if (idx > 255) return -1;
                emit2(c, BC_OP_DEFINE_GLOBAL, (uint8_t)idx, s->line);
                size_t nl = strlen(s->as.enum_decl.name), ml = strlen(m->name);
                char *combo = (char *)malloc(nl + 1 + ml + 1);
                if (!combo) return -1;
                memcpy(combo, s->as.enum_decl.name, nl);
                combo[nl] = '.';
                memcpy(combo + nl + 1, m->name, ml);
                combo[nl + 1 + ml] = '\0';
                int cidx = chunk_add_const(c, str_const(combo));
                if (cidx > 255) return -1;
                if (emit_const(c, int_const(m->value), s->line) != 0) return -1;
                emit2(c, BC_OP_DEFINE_GLOBAL, (uint8_t)cidx, s->line);
            }
            return 0;
        }
        case STMT_IF: {
            if (compile_expr(c, s->as.if_stmt.cond) != 0) return -1;
            int jf = emit_jump(c, BC_OP_JUMP_IF_FALSE, s->line);
            emit_byte(c, BC_OP_POP, s->line);
            if (compile_scoped(c, s->as.if_stmt.then_branch) != 0) return -1;
            int je = emit_jump(c, BC_OP_JUMP, s->line);
            patch_jump(c, jf);
            emit_byte(c, BC_OP_POP, s->line);
            if (s->as.if_stmt.else_branch) { if (compile_scoped(c, s->as.if_stmt.else_branch) != 0) return -1; }
            patch_jump(c, je);
            return 0;
        }
        case STMT_WHILE: {
            int loop_start = (int)c->count;
            loop_push(loop_start, loop_start, 0);
            loops[loop_sp - 1].local_break_base = local_count;
            loops[loop_sp - 1].local_continue_base = local_count;
            if (compile_expr(c, s->as.while_stmt.cond) != 0) return -1;
            int exit = emit_jump(c, BC_OP_JUMP_IF_FALSE, s->line);
            emit_byte(c, BC_OP_POP, s->line);
            if (compile_scoped(c, s->as.while_stmt.body) != 0) return -1;
            emit_loop(c, loop_start, s->line);
            patch_jump(c, exit);
            emit_byte(c, BC_OP_POP, s->line);
            loop_patch_breaks(c);
            loop_pop();
            return 0;
        }
        case STMT_DO_WHILE: {
            int loop_start = (int)c->count;
            loop_push(loop_start, loop_start, 1); /* continue jumps forward to cond */
            loops[loop_sp - 1].local_break_base = local_count;
            loops[loop_sp - 1].local_continue_base = local_count;
            if (compile_scoped(c, s->as.while_stmt.body) != 0) return -1;
            /* continue lands at condition check */
            loop_patch_continues(c);
            if (compile_expr(c, s->as.while_stmt.cond) != 0) return -1;
            int exit = emit_jump(c, BC_OP_JUMP_IF_FALSE, s->line);
            emit_byte(c, BC_OP_POP, s->line);
            emit_loop(c, loop_start, s->line);
            patch_jump(c, exit);
            emit_byte(c, BC_OP_POP, s->line);
            loop_patch_breaks(c);
            loop_pop();
            return 0;
        }
        case STMT_FOR: {
            int saved_local = local_count;
            if (s->as.for_stmt.init) { if (compile_stmt(c, s->as.for_stmt.init) != 0) return -1; }
            int loop_start = (int)c->count;
            /* continue_target will be fixed to post start; use placeholder -1 then set */
            loop_push(loop_start, loop_start, 1); /* continue jumps to post */
            loops[loop_sp - 1].local_break_base = saved_local;   /* break also pops init locals */
            loops[loop_sp - 1].local_continue_base = local_count; /* continue keeps init locals */
            int exit = -1;
            if (s->as.for_stmt.cond) {
                if (compile_expr(c, s->as.for_stmt.cond) != 0) return -1;
                exit = emit_jump(c, BC_OP_JUMP_IF_FALSE, s->line);
                emit_byte(c, BC_OP_POP, s->line);
            }
            if (compile_scoped(c, s->as.for_stmt.body) != 0) return -1;
            /* continue jumps land here (post start) */
            loop_patch_continues(c);
            if (s->as.for_stmt.post) {
                if (compile_expr(c, s->as.for_stmt.post) != 0) return -1;
                emit_byte(c, BC_OP_POP, s->line);
            }
            emit_loop(c, loop_start, s->line);
            if (exit != -1) { patch_jump(c, exit); emit_byte(c, BC_OP_POP, s->line); }
            for (int i = saved_local; i < local_count; i++) emit_byte(c, BC_OP_POP, s->line);
            local_count = saved_local;
            loop_patch_breaks(c);
            loop_pop();
            return 0;
        }
        case STMT_SWITCH: {
            /* Dispatch compares the condition once (kept on the stack), then
             * jumps to the matching case body. Bodies are emitted in source
             * order for C-style fallthrough; `break` exits via the switch
             * context. */
            if (s->as.switch_stmt.case_count > 64) return -1;
            int jumps[64][16];
            int jcount[64] = {0};
            int default_idx = -1;
            if (compile_expr(c, s->as.switch_stmt.cond) != 0) return -1;
            for (size_t i = 0; i < s->as.switch_stmt.case_count; i++) {
                SwitchCase *sc = &s->as.switch_stmt.cases[i];
                if (sc->match_count == 0 || !sc->matches) { default_idx = (int)i; continue; }
                for (size_t k = 0; k < sc->match_count; k++) {
                    if (jcount[i] >= 16) return -1;
                    emit_byte(c, BC_OP_DUP, s->line);
                    if (compile_expr(c, sc->matches[k]) != 0) return -1;
                    emit_byte(c, BC_OP_EQ, s->line);
                    int skip = emit_jump(c, BC_OP_JUMP_IF_FALSE, s->line);
                    emit_byte(c, BC_OP_POP, s->line); /* bool */
                    emit_byte(c, BC_OP_POP, s->line); /* cond */
                    jumps[i][jcount[i]++] = emit_jump(c, BC_OP_JUMP, s->line);
                    patch_jump(c, skip);
                    emit_byte(c, BC_OP_POP, s->line); /* bool */
                }
            }
            /* no match: drop cond, go to default body or end */
            emit_byte(c, BC_OP_POP, s->line);
            int no_match = emit_jump(c, BC_OP_JUMP, s->line);
            int end_jump = -1;
            if (default_idx >= 0) {
                if (jcount[default_idx] >= 16) return -1;
                jumps[default_idx][jcount[default_idx]++] = no_match;
            } else {
                end_jump = no_match;
            }
            loop_push(0, 0, 0);
            loops[loop_sp - 1].is_switch = 1;
            loops[loop_sp - 1].local_break_base = local_count;
            int sw_saved = local_count;
            for (size_t i = 0; i < s->as.switch_stmt.case_count; i++) {
                for (int j = 0; j < jcount[i]; j++) patch_jump(c, jumps[i][j]);
                SwitchCase *sc = &s->as.switch_stmt.cases[i];
                for (size_t k = 0; k < sc->count; k++) {
                    if (compile_stmt(c, sc->stmts[k]) != 0) return -1;
                }
            }
            for (int i = sw_saved; i < local_count; i++) emit_byte(c, BC_OP_POP, s->line);
            local_count = sw_saved;
            if (end_jump >= 0) patch_jump(c, end_jump);
            loop_patch_breaks(c);
            loop_pop();
            return 0;
        }
        case STMT_FOR_IN: {
            /* Uses stack slots: inside functions or in the script frame. */
            if (local_count + 4 > 256) return -1;
            if (compile_expr(c, s->as.for_in.iterable) != 0) return -1;
            int arr_slot = local_count;
            locals[local_count].name = "<forin-arr>"; locals[local_count].slot = local_count; local_count++;
            if (emit_const(c, int_const(0), s->line) != 0) return -1;
            int idx_slot = local_count;
            locals[local_count].name = "<forin-idx>"; locals[local_count].slot = local_count; local_count++;
            int loop_start = (int)c->count;
            loop_push(loop_start, loop_start, 1); /* continue jumps to the increment */
            loops[loop_sp - 1].local_break_base = arr_slot;
            loops[loop_sp - 1].local_continue_base = local_count;
            /* idx < len(arr) */
            emit2(c, BC_OP_GET_LOCAL, (uint8_t)idx_slot, s->line);
            emit2(c, BC_OP_GET_LOCAL, (uint8_t)arr_slot, s->line);
            emit_byte(c, BC_OP_LEN, s->line);
            emit_byte(c, BC_OP_LT, s->line);
            int exit = emit_jump(c, BC_OP_JUMP_IF_FALSE, s->line);
            emit_byte(c, BC_OP_POP, s->line);
            /* bind value (and optional index) as loop locals */
            emit2(c, BC_OP_GET_LOCAL, (uint8_t)arr_slot, s->line);
            emit2(c, BC_OP_GET_LOCAL, (uint8_t)idx_slot, s->line);
            emit_byte(c, BC_OP_GET_INDEX, s->line);
            locals[local_count].name = s->as.for_in.name; locals[local_count].slot = local_count; local_count++;
            int var2 = -1;
            if (s->as.for_in.index_name) {
                emit2(c, BC_OP_GET_LOCAL, (uint8_t)idx_slot, s->line);
                locals[local_count].name = s->as.for_in.index_name; locals[local_count].slot = local_count; local_count++;
                var2 = local_count - 1;
            }
            if (compile_scoped(c, s->as.for_in.body) != 0) return -1;
            /* pop loop variables */
            if (var2 >= 0) emit_byte(c, BC_OP_POP, s->line);
            emit_byte(c, BC_OP_POP, s->line);
            local_count -= (var2 >= 0 ? 2 : 1);
            /* continue target: idx = idx + 1 */
            loop_patch_continues(c);
            emit2(c, BC_OP_GET_LOCAL, (uint8_t)idx_slot, s->line);
            emit_const(c, int_const(1), s->line);
            emit_byte(c, BC_OP_ADD, s->line);
            emit2(c, BC_OP_SET_LOCAL, (uint8_t)idx_slot, s->line);
            emit_byte(c, BC_OP_POP, s->line);
            emit_loop(c, loop_start, s->line);
            patch_jump(c, exit);
            emit_byte(c, BC_OP_POP, s->line);
            /* normal exit pops hidden slots; break already popped them */
            emit_byte(c, BC_OP_POP, s->line);
            emit_byte(c, BC_OP_POP, s->line);
            local_count = arr_slot;
            loop_patch_breaks(c);
            loop_pop();
            return 0;
        }
        case STMT_TRY: {
            /* try {} catch (e) {} [finally {}]
             *
             * Layout:  [NIL placeholder for e]  PUSH_HANDLER(catch, e_slot, fin)
             *          <try body>  JUMP fin_region
             *    catch:               (dispatcher wrote e into the slot)
             *          <catch body>
             *    fin_region:  <finally body>  FIN_DONE
             *          POP (placeholder)  POP_HANDLER
             *
             * Runtime errors and `throw` dispatch to the innermost unfired
             * handler. RETURN inside a try-with-finally is captured as a
             * pending return; FIN_DONE completes it after the finally body.
             * break/continue emit POP_HANDLERS <delta> for handlers opened
             * since the enclosing loop/switch began. */
            int e_slot = -1;
            if (s->as.try_stmt.catch_name) {
                if (local_count >= 256) return -1;
                e_slot = local_count;
                locals[local_count].name = s->as.try_stmt.catch_name;
                locals[local_count].slot = e_slot;
                local_count++;
            }
            if (handler_depth >= 64) return -1;
            if (e_slot >= 0) emit_byte(c, BC_OP_NIL, s->line); /* placeholder slot for e */
            int ph = (int)c->count;
            emit_byte(c, BC_OP_PUSH_HANDLER, s->line);
            emit_byte(c, 0, s->line);
            emit_byte(c, 0, s->line);
            emit_byte(c, (uint8_t)(e_slot >= 0 ? e_slot : 255), s->line);
            emit_byte(c, 0xff, s->line);
            emit_byte(c, 0xff, s->line);
            handler_depth++;
            if (compile_scoped(c, s->as.try_stmt.try_block) != 0) return -1;
            int jend = emit_jump(c, BC_OP_JUMP, s->line);
            int catch_off = (int)c->count;
            if (catch_off > 0xffff) return -1;
            c->code[ph + 1] = (uint8_t)((catch_off >> 8) & 0xff);
            c->code[ph + 2] = (uint8_t)(catch_off & 0xff);
            if (compile_scoped(c, s->as.try_stmt.catch_block) != 0) return -1;
            if (e_slot >= 0) { locals[e_slot].name = NULL; local_count = e_slot; }
            patch_jump(c, jend); /* normal path lands at the finally region */
            if (s->as.try_stmt.finally_block) {
                int fin_off = (int)c->count;
                if (fin_off > 0xffff) return -1;
                c->code[ph + 4] = (uint8_t)((fin_off >> 8) & 0xff);
                c->code[ph + 5] = (uint8_t)(fin_off & 0xff);
                if (compile_scoped(c, s->as.try_stmt.finally_block) != 0) return -1;
                emit_byte(c, BC_OP_FIN_DONE, s->line);
            }
            if (e_slot >= 0) emit_byte(c, BC_OP_POP, s->line);
            emit_byte(c, BC_OP_POP_HANDLER, s->line);
            handler_depth--;
            return 0;
        }
        case STMT_BREAK: {
            if (loop_sp <= 0) return -1;
            Loop *l = &loops[loop_sp-1];
            for (int i = l->local_break_base; i < local_count; i++) emit_byte(c, BC_OP_POP, s->line);
            int hdelta = handler_depth - l->entry_handler_depth;
            if (hdelta > 0) { emit_byte(c, BC_OP_POP_HANDLERS, s->line); emit_byte(c, (uint8_t)hdelta, s->line); }
            if (l->break_count >= 256) return -1;
            l->break_jumps[l->break_count++] = emit_jump(c, BC_OP_JUMP, s->line);
            return 0;
        }
        case STMT_CONTINUE: {
            /* continue targets the innermost real loop, skipping switch contexts */
            int ci = loop_sp - 1;
            while (ci >= 0 && loops[ci].is_switch) ci--;
            if (ci < 0) return -1;
            Loop *l = &loops[ci];
            for (int i = l->local_continue_base; i < local_count; i++) emit_byte(c, BC_OP_POP, s->line);
            int hdelta = handler_depth - l->entry_handler_depth;
            if (hdelta > 0) { emit_byte(c, BC_OP_POP_HANDLERS, s->line); emit_byte(c, (uint8_t)hdelta, s->line); }
            if (l->continue_is_jump) {
                if (l->continue_count >= 256) return -1;
                l->continue_jumps[l->continue_count++] = emit_jump(c, BC_OP_JUMP, s->line);
            } else {
                emit_loop(c, l->continue_target, s->line);
            }
            return 0;
        }
        case STMT_RETURN: {
            if (!in_function) return -1;
            if (s->as.return_stmt.has_value) {
                if (compile_expr(c, s->as.return_stmt.value) != 0) return -1;
            } else {
                emit_byte(c, BC_OP_NIL, s->line);
            }
            emit_byte(c, BC_OP_RETURN, s->line);
            return 0;
        }
        case STMT_THROW: {
            if (compile_expr(c, s->as.throw_stmt.value) != 0) return -1;
            emit_byte(c, BC_OP_THROW, s->line);
            return 0;
        }
        case STMT_FUNC:
            /* top-level functions are registered and compiled separately */
            return in_function ? -1 : 0;
        default:
            return -1;
    }
}

static int compile_function(Chunk *c, BcFunc *fn) {
    const Stmt *s = fn->stmt;
    if (s->as.func.param_count > 255) return -1;
    int saved_loop_sp = loop_sp;
    int saved_in_function = in_function;
    int saved_local = local_count;
    int saved_hd = handler_depth;
    in_function = 1;
    local_count = 0;
    loop_sp = 0;
    handler_depth = 0;
    for (size_t i = 0; i < s->as.func.param_count; i++) {
        if (s->as.func.params[i].default_value) return -1; /* defaults unsupported in VM subset */
        locals[local_count].name = s->as.func.params[i].name;
        locals[local_count].slot = (int)i;
        local_count++;
    }
    if (compile_stmt(c, s->as.func.body) != 0) return -1;
    emit_byte(c, BC_OP_NIL, s->line);
    emit_byte(c, BC_OP_RETURN, s->line);
    local_count = saved_local;
    in_function = saved_in_function;
    loop_sp = saved_loop_sp;
    handler_depth = saved_hd;
    return 0;
}

int bc_compile_program(const Program *prog, Chunk *out) {
    loop_sp = 0; local_count = 0; in_function = 0; script_block_depth = 0; func_count = 0; call_patch_count = 0; handler_depth = 0;
    chunk_init(out);
    /* pass 1: collect top-level functions (compiled after the main body) */
    for (size_t i = 0; i < prog->count; i++) {
        const Stmt *s = prog->stmts[i];
        if (s->kind != STMT_FUNC) continue;
        if (func_count >= 64 || find_func(s->as.func.name) >= 0) { chunk_free(out); chunk_init(out); return -1; }
        funcs[func_count].name = s->as.func.name;
        funcs[func_count].stmt = s;
        funcs[func_count].entry = -1;
        funcs[func_count].param_count = (int)s->as.func.param_count;
        func_count++;
    }
    /* main body */
    for (size_t i = 0; i < prog->count; i++) {
        if (prog->stmts[i]->kind == STMT_FUNC) continue;
        if (compile_stmt(out, prog->stmts[i]) != 0) { chunk_free(out); chunk_init(out); return -1; }
    }
    /* auto-call main() like the interpreter; the VM discards its result
     * (the interpreter uses an int return as the process exit code) */
    int main_fi = find_func("main");
    if (main_fi >= 0) {
        if (funcs[main_fi].param_count != 0) { chunk_free(out); chunk_init(out); return -1; }
        emit_byte(out, BC_OP_CALL, 0);
        int off = (int)out->count;
        emit_byte(out, 0, 0);
        emit_byte(out, 0, 0); /* entry patched after all functions compile */
        emit_byte(out, 0, 0); /* argc */
        if (call_patch_count >= 256) { chunk_free(out); chunk_init(out); return -1; }
        call_patch_off[call_patch_count] = off;
        call_patch_func[call_patch_count] = main_fi;
        call_patch_count++;
        emit_byte(out, BC_OP_EXIT_MAIN, 0);
    }
    emit_byte(out, BC_OP_HALT, 0);
    /* function bodies appended after HALT; calls jump into them and return */
    for (int i = 0; i < func_count; i++) {
        funcs[i].entry = (int)out->count;
        if (compile_function(out, &funcs[i]) != 0) { chunk_free(out); chunk_init(out); return -1; }
    }
    /* patch call sites now that every entry point is known */
    for (int i = 0; i < call_patch_count; i++) {
        int entry = funcs[call_patch_func[i]].entry;
        if (entry < 0 || entry > 0xffff) { chunk_free(out); chunk_init(out); return -1; }
        out->code[call_patch_off[i]] = (uint8_t)((entry >> 8) & 0xff);
        out->code[call_patch_off[i] + 1] = (uint8_t)(entry & 0xff);
    }
    return 0;
}
