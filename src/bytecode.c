#include "bytecode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void chunk_init(Chunk *c) {
    memset(c, 0, sizeof(*c));
}

void chunk_free(Chunk *c) {
    free(c->code);
    free(c->lines);
    free(c->consts);
    memset(c, 0, sizeof(*c));
}

void chunk_write(Chunk *c, uint8_t byte, int line) {
    if (c->count + 1 > c->cap) {
        size_t ncap = c->cap ? c->cap * 2 : 64;
        uint8_t *nc = (uint8_t *)realloc(c->code, ncap);
        int *nl = (int *)realloc(c->lines, ncap * sizeof(int));
        if (!nc || !nl) { fprintf(stderr, "alpha: out of memory\n"); exit(1); }
        c->code = nc;
        c->lines = nl;
        c->cap = ncap;
    }
    c->code[c->count] = byte;
    c->lines[c->count] = line;
    c->count++;
}

/* Constant identity: same kind and payload. Int 1 and float 1.0 stay distinct
 * (the VM distinguishes them in arithmetic). */
static int const_equal(Value a, Value b) {
    if (a.kind != b.kind) return 0;
    switch (a.kind) {
        case VAL_NIL: return 1;
        case VAL_BOOL: return a.as.boolean == b.as.boolean;
        case VAL_INT: return a.as.integer == b.as.integer;
        case VAL_FLOAT: return a.as.number == b.as.number;
        case VAL_STRING:
            if (a.as.string == b.as.string) return 1;
            if (!a.as.string || !b.as.string) return 0;
            return strcmp(a.as.string, b.as.string) == 0;
        default: return 0;
    }
}

int chunk_add_const(Chunk *c, Value v) {
    /* Deduplicate equal constants: keeps the pool small and the 255-index
     * operand limit far away. */
    for (size_t i = 0; i < c->const_count; i++)
        if (const_equal(c->consts[i], v)) return (int)i;
    if (c->const_count + 1 > c->const_cap) {
        size_t ncap = c->const_cap ? c->const_cap * 2 : 16;
        Value *nv = (Value *)realloc(c->consts, ncap * sizeof(Value));
        if (!nv) { fprintf(stderr, "alpha: out of memory\n"); exit(1); }
        c->consts = nv;
        c->const_cap = ncap;
    }
    c->consts[c->const_count] = v;
    return (int)c->const_count++;
}

static size_t simple_inst(const char *name, size_t off) {
    printf("%s\n", name);
    return off + 1;
}

static void print_const(Value v) {
    switch (v.kind) {
        case VAL_NIL: printf("nil"); break;
        case VAL_BOOL: printf(v.as.boolean ? "true" : "false"); break;
        case VAL_INT: printf("%lld", v.as.integer); break;
        case VAL_FLOAT: printf("%g", v.as.number); break;
        case VAL_STRING: printf("\"%s\"", v.as.string ? v.as.string : ""); break;
        default: printf("<const>"); break;
    }
}

static size_t const_inst(const char *name, const Chunk *c, size_t off) {
    uint8_t idx = c->code[off + 1];
    printf("%-16s %4u  ", name, idx);
    if (idx < c->const_count) print_const(c->consts[idx]);
    else printf("<bad-const>");
    printf("\n");
    return off + 2;
}

static size_t jump_inst(const char *name, int sign, const Chunk *c, size_t off) {
    uint16_t jump = (uint16_t)(c->code[off + 1] << 8) | c->code[off + 2];
    printf("%-16s %4zu -> %zu\n", name, off, (size_t)((int)off + 3 + sign * (int)jump));
    return off + 3;
}

static size_t call_inst(const Chunk *c, size_t off) {
    uint16_t entry = (uint16_t)(c->code[off + 1] << 8) | c->code[off + 2];
    uint8_t argc = c->code[off + 3];
    printf("%-16s %4u args=%u\n", "BC_OP_CALL", entry, argc);
    return off + 4;
}

static size_t slot_inst(const char *name, const Chunk *c, size_t off) {
    printf("%-16s %4u\n", name, c->code[off + 1]);
    return off + 2;
}

void chunk_disasm(const Chunk *c, const char *name) {
    printf("== %s ==\n", name);
    for (size_t off = 0; off < c->count;) {
        printf("%04zu ", off);
        if (off > 0 && c->lines[off] == c->lines[off - 1]) printf("   | "); else printf("%4d ", c->lines[off]);
        uint8_t op = c->code[off];
        switch (op) {
            case BC_OP_CONST: off = const_inst("BC_OP_CONST", c, off); break;
            case BC_OP_NIL: off = simple_inst("BC_OP_NIL", off); break;
            case BC_OP_TRUE: off = simple_inst("BC_OP_TRUE", off); break;
            case BC_OP_FALSE: off = simple_inst("BC_OP_FALSE", off); break;
            case BC_OP_POP: off = simple_inst("BC_OP_POP", off); break;
            case BC_OP_GET_GLOBAL: off = const_inst("BC_OP_GET_GLOBAL", c, off); break;
            case BC_OP_SET_GLOBAL: off = const_inst("BC_OP_SET_GLOBAL", c, off); break;
            case BC_OP_DEFINE_GLOBAL: off = const_inst("BC_OP_DEFINE_GLOBAL", c, off); break;
            case BC_OP_ADD: off = simple_inst("BC_OP_ADD", off); break;
            case BC_OP_SUB: off = simple_inst("BC_OP_SUB", off); break;
            case BC_OP_MUL: off = simple_inst("BC_OP_MUL", off); break;
            case BC_OP_DIV: off = simple_inst("BC_OP_DIV", off); break;
            case BC_OP_MOD: off = simple_inst("BC_OP_MOD", off); break;
            case BC_OP_NEG: off = simple_inst("BC_OP_NEG", off); break;
            case BC_OP_NOT: off = simple_inst("BC_OP_NOT", off); break;
            case BC_OP_EQ: off = simple_inst("BC_OP_EQ", off); break;
            case BC_OP_NE: off = simple_inst("BC_OP_NE", off); break;
            case BC_OP_LT: off = simple_inst("BC_OP_LT", off); break;
            case BC_OP_LE: off = simple_inst("BC_OP_LE", off); break;
            case BC_OP_GT: off = simple_inst("BC_OP_GT", off); break;
            case BC_OP_GE: off = simple_inst("BC_OP_GE", off); break;
            case BC_OP_JUMP: off = jump_inst("BC_OP_JUMP", 1, c, off); break;
            case BC_OP_JUMP_IF_FALSE: off = jump_inst("BC_OP_JUMP_IF_FALSE", 1, c, off); break;
            case BC_OP_LOOP: off = jump_inst("BC_OP_LOOP", -1, c, off); break;
            case BC_OP_PRINT: off = simple_inst("BC_OP_PRINT", off); break;
            case BC_OP_PRINTLN: off = simple_inst("BC_OP_PRINTLN", off); break;
            case BC_OP_DUP: off = simple_inst("BC_OP_DUP", off); break;
            case BC_OP_JUMP_IF_NIL: off = jump_inst("BC_OP_JUMP_IF_NIL", 1, c, off); break;
            case BC_OP_BIT_AND: off = simple_inst("BC_OP_BIT_AND", off); break;
            case BC_OP_BIT_OR: off = simple_inst("BC_OP_BIT_OR", off); break;
            case BC_OP_BIT_XOR: off = simple_inst("BC_OP_BIT_XOR", off); break;
            case BC_OP_BIT_NOT: off = simple_inst("BC_OP_BIT_NOT", off); break;
            case BC_OP_SHL: off = simple_inst("BC_OP_SHL", off); break;
            case BC_OP_SHR: off = simple_inst("BC_OP_SHR", off); break;
            case BC_OP_HALT: off = simple_inst("BC_OP_HALT", off); break;
            case BC_OP_NOP: off = simple_inst("BC_OP_NOP", off); break;
            case BC_OP_CALL: off = call_inst(c, off); break;
            case BC_OP_RETURN: off = simple_inst("BC_OP_RETURN", off); break;
            case BC_OP_GET_LOCAL: off = slot_inst("BC_OP_GET_LOCAL", c, off); break;
            case BC_OP_SET_LOCAL: off = slot_inst("BC_OP_SET_LOCAL", c, off); break;
            case BC_OP_GET_GLOBAL_SLOT: off = slot_inst("BC_OP_GET_GLOBAL_SLOT", c, off); break;
            case BC_OP_SET_GLOBAL_SLOT: off = slot_inst("BC_OP_SET_GLOBAL_SLOT", c, off); break;
            case BC_OP_NEW_ARRAY: {
                uint16_t n = (uint16_t)(c->code[off + 1] << 8) | c->code[off + 2];
                printf("%-16s %4u\n", "BC_OP_NEW_ARRAY", n);
                off += 3;
                break;
            }
            case BC_OP_GET_INDEX: off = simple_inst("BC_OP_GET_INDEX", off); break;
            case BC_OP_SET_INDEX: off = simple_inst("BC_OP_SET_INDEX", off); break;
            case BC_OP_LEN: off = simple_inst("BC_OP_LEN", off); break;
            case BC_OP_PUSH_HANDLER: {
                uint16_t ca = (uint16_t)((c->code[off + 1] << 8) | c->code[off + 2]);
                uint16_t fi = (uint16_t)((c->code[off + 4] << 8) | c->code[off + 5]);
                printf("%-16s catch=%u e_slot=%u fin=%u\n", "BC_OP_PUSH_HANDLER", ca, c->code[off + 3], fi);
                off += 6;
                break;
            }
            case BC_OP_THROW: off = simple_inst("BC_OP_THROW", off); break;
            case BC_OP_POP_HANDLER: off = simple_inst("BC_OP_POP_HANDLER", off); break;
            case BC_OP_POP_HANDLERS: {
                printf("%-16s %u\n", "BC_OP_POP_HANDLERS", c->code[off + 1]);
                off += 2;
                break;
            }
            case BC_OP_FIN_DONE: off = simple_inst("BC_OP_FIN_DONE", off); break;
            case BC_OP_EXIT_MAIN: off = simple_inst("BC_OP_EXIT_MAIN", off); break;
            case BC_OP_BUILTIN: {
                static const char *bnames[] = {"push", "pop", "shift", "unshift", "abs", "min", "max",
                    "is_null", "is_int", "is_float", "is_number", "is_bool", "is_string", "is_array",
                    "sqrt", "pow", "floor", "ceil", "trunc", "clamp", "lerp", "round",
                    "upper", "lower", "trim", "trim_left", "trim_right", "contains",
                    "starts_with", "ends_with", "index_of", "repeat",
                    "substring", "chars", "sum", "first", "last",
                    "split", "reverse", "unique", "slice", "join", "includes", "sort", "range",
                    "enumerate", "flatten", "flatten_deep", "nth", "count", "product", "average",
                    "to_string", "ord", "chr", "is_even", "is_odd", "is_positive", "is_negative", "is_zero",
                    "pad_left", "pad_right", "last_index_of",
                    "zip", "take", "drop", "chunk",
                    "median", "variance", "stdev", "mode",
                    "insert", "remove", "swap", "assert", "is_empty", "coalesce", "compact",
                    "words", "lines", "replace", "replace_once", "split_once",
                    "sha3_256", "sha3_512", "shake256",
                    "tcp_connect", "tcp_listen", "tcp_accept", "tcp_send", "tcp_recv", "tcp_close",
                    "udp_socket", "udp_bind", "udp_sendto", "udp_recvfrom", "dns_resolve",
                    "sleep_ms", "clock_ms",
                    "c_open", "c_close", "c_sym", "c_call_int", "c_call_double", "c_call_string", "c_dlerror",
                    "env", "proc_run", "proc_spawn", "proc_wait", "proc_poll", "c_call"};
                uint8_t id = c->code[off + 1];
                uint8_t argc = c->code[off + 2];
                printf("%-16s %4u %s argc=%u\n", "BC_OP_BUILTIN", id,
                       id < sizeof(bnames) / sizeof(bnames[0]) ? bnames[id] : "?", argc);
                off += 3;
                break;
            }
            default: printf("Unknown opcode %d\n", op); off++; break;
        }
    }
}
