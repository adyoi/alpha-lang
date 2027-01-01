#include "vm.h"
#include "pqc.h"
#include "net.h"
#include "ffi.h"
#include "proc.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define STACK_MAX 4096
#define FRAME_MAX 512

static int g_vm_line = 0;
static int g_vm_exit = 0;

/* Message buffer for vm_builtin failures: the BC_OP_BUILTIN caller
 * dispatches it to the innermost try/catch handler (parity with the
 * loop-level VM_FAIL errors) or reports it and fails over.
 * NOTE: the trailing ';' lives inside the macro so bare call sites
 * (regex-converted from fprintf/return pairs) stay valid statements. */
static char g_builtin_err[256];
#define VM_BUILTIN_FAIL(...) do { snprintf(g_builtin_err, sizeof g_builtin_err, __VA_ARGS__); return -1; } while (0);

/* try/catch/finally state: handler stack + a pending RETURN that FIN_DONE
 * resumes after a finally body has run. */
typedef struct {
    uint16_t catch_ip;   /* absolute offset of the catch body */
    uint8_t e_slot;      /* frame-relative slot binding `e` (255 = unnamed) */
    size_t sp_base;      /* stack depth at PUSH_HANDLER (placeholder included) */
    int frames;          /* frame_count at PUSH_HANDLER */
    uint16_t fin_ip;     /* absolute offset of the finally body (0xFFFF = none) */
    int fired;           /* already dispatched to its catch */
} Handler;

typedef struct {
    size_t return_ip;
    size_t base;
    int hbase;           /* handler count at frame entry */
} Frame;

typedef struct {
    Chunk *chunk;
    uint8_t *ip;
    Value stack[STACK_MAX];
    Value *sp;
    Frame frames[FRAME_MAX];
    int frame_count;
    Handler handlers[64];
    int hcount;
    int pending;         /* pending RETURN awaiting FIN_DONE */
    Value pending_val;
    uint16_t pending_fin;
} VM;

static VM *g_vm_cur = NULL;

/* Dispatch an error/throw message to the innermost unfired handler.
 * Returns 1 when dispatched (the caller continues the eval loop). */
static int vm_dispatch_msg(VM *vm, const char *msg) {
    for (int i = vm->hcount - 1; i >= 0; i--) {
        Handler *h = &vm->handlers[i];
        if (h->fired) continue;
        h->fired = 1;
        vm->hcount = i + 1; /* drop stale handlers above the capturing one */
        vm->frame_count = h->frames;
        vm->sp = vm->stack + h->sp_base;
        if (h->e_slot != 255) {
            char *m = (char *)malloc(strlen(msg) + 1);
            if (m) { strcpy(m, msg); vm->stack[h->sp_base - 1] = (Value){.kind = VAL_STRING, .as.string = m}; }
        }
        vm->ip = vm->chunk->code + h->catch_ip;
        return 1;
    }
    return 0;
}

/* Runtime error: format, dispatch to a handler when possible, else report
 * and fail (main.c falls back to the interpreter, which re-runs the whole
 * program). The goto targets the label at the bottom of the eval loop
 * (a plain `continue` would bind to this do-while instead). */
#define VM_FAIL(...) do { \
    char vmbuf[256]; \
    snprintf(vmbuf, sizeof vmbuf, __VA_ARGS__); \
    if (g_vm_cur && vm_dispatch_msg(g_vm_cur, vmbuf)) goto vm_dispatched; \
    if (g_vm_line > 0) fprintf(stderr, "VM error at line %d: %s\n", g_vm_line, vmbuf); \
    else fprintf(stderr, "VM error: %s\n", vmbuf); \
    return VM_RUNTIME_ERROR; \
} while (0)

static void reset_stack(VM *vm) { vm->sp = vm->stack; }
static void push(VM *vm, Value v) {
    if (vm->sp - vm->stack >= STACK_MAX) { fprintf(stderr, "VM: stack overflow\n"); exit(1); }
    *vm->sp++ = v;
}
static Value popv(VM *vm) {
    if (vm->sp <= vm->stack) { fprintf(stderr, "VM: stack underflow\n"); exit(1); }
    return *--vm->sp;
}
static Value peek(VM *vm, int dist) { return vm->sp[-1 - dist]; }

static int truthy(Value v) {
    switch (v.kind) {
        case VAL_BOOL: return v.as.boolean;
        case VAL_NIL: return 0;
        case VAL_INT: return v.as.integer != 0;
        case VAL_FLOAT: return v.as.number != 0.0;
        case VAL_STRING: return v.as.string && v.as.string[0] != '\0';
        case VAL_ARRAY: return v.as.array && v.as.array->len != 0;
        default: return 1;
    }
}

static const char *vkind(Value v) {
    switch (v.kind) {
        case VAL_NIL: return "nil";
        case VAL_BOOL: return "bool";
        case VAL_INT: return "int";
        case VAL_FLOAT: return "float";
        case VAL_STRING: return "string";
        case VAL_ARRAY: return "array";
        default: return "func";
    }
}

static void print_val_q(Value v, int quote) {
    switch (v.kind) {
        case VAL_NIL: printf("nil"); break;
        case VAL_BOOL: printf(v.as.boolean ? "true" : "false"); break;
        case VAL_INT: printf("%lld", v.as.integer); break;
        case VAL_FLOAT: printf("%g", v.as.number); break;
        case VAL_STRING:
            if (quote) printf("\"%s\"", v.as.string ? v.as.string : "");
            else printf("%s", v.as.string ? v.as.string : "");
            break;
        case VAL_ARRAY:
            printf("[");
            for (size_t i = 0; i < v.as.array->len; i++) {
                if (i) printf(", ");
                print_val_q(v.as.array->items[i], 1);
            }
            printf("]");
            break;
        default: printf("<value>"); break;
    }
}

static void print_val(Value v) { print_val_q(v, 0); }

static Value make_int_v(long long n) { Value v; v.kind = VAL_INT; v.as.integer = n; return v; }
static Value make_float_v(double d) { Value v; v.kind = VAL_FLOAT; v.as.number = d; return v; }
static Value make_bool_v(int b) { Value v; v.kind = VAL_BOOL; v.as.boolean = b ? 1 : 0; return v; }
static Value make_nil_v(void) { Value v; v.kind = VAL_NIL; v.as.integer = 0; return v; }
static Value int_val(long long n) { return make_int_v(n); }
static Value float_val(double d) { return make_float_v(d); }
static Value str_val(const char *s) { Value v; v.kind = VAL_STRING; if(!s) s=""; size_t n=strlen(s); char *c=(char*)malloc(n+1); if(c){ memcpy(c,s,n+1); } v.as.string=c?c:""; return v; }

static int as_num(Value v, double *out, int *is_int) {
    if (v.kind == VAL_INT) { *out = (double)v.as.integer; *is_int = 1; return 1; }
    if (v.kind == VAL_FLOAT) { *out = v.as.number; *is_int = 0; return 1; }
    return 0;
}

static int values_equal(Value a, Value b) {
    int an = (a.kind == VAL_INT || a.kind == VAL_FLOAT);
    int bn = (b.kind == VAL_INT || b.kind == VAL_FLOAT);
    if (an && bn) {
        double da = a.kind == VAL_INT ? (double)a.as.integer : a.as.number;
        double db = b.kind == VAL_INT ? (double)b.as.integer : b.as.number;
        return da == db;
    }
    if (a.kind != b.kind) return 0;
    switch (a.kind) {
        case VAL_NIL: return 1;
        case VAL_BOOL: return a.as.boolean == b.as.boolean;
        case VAL_INT: return a.as.integer == b.as.integer;
        case VAL_FLOAT: return a.as.number == b.as.number;
        case VAL_STRING: return strcmp(a.as.string ? a.as.string : "", b.as.string ? b.as.string : "") == 0;
        case VAL_ARRAY: {
            if (a.as.array == b.as.array) return 1;
            if (!a.as.array || !b.as.array || a.as.array->len != b.as.array->len) return 0;
            for (size_t i = 0; i < a.as.array->len; i++)
                if (!values_equal(a.as.array->items[i], b.as.array->items[i])) return 0;
            return 1;
        }
        default: return 0;
    }
}

typedef struct { char *buf; size_t len, cap; } Vsb;
static int vsb_reserve(Vsb *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 0;
    size_t nc = b->cap ? b->cap : 32;
    while (nc < b->len + extra + 1) nc *= 2;
    char *nb = (char *)realloc(b->buf, nc);
    if (!nb) return -1;
    b->buf = nb; b->cap = nc;
    return 0;
}
static int vsb_addn(Vsb *b, const char *s, size_t n) {
    if (vsb_reserve(b, n) != 0) return -1;
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = 0;
    return 0;
}
static int vsb_add(Vsb *b, const char *s) { return vsb_addn(b, s, strlen(s)); }
static int vsb_add_value(Vsb *b, Value v, int quote) {
    char tmp[64];
    switch (v.kind) {
        case VAL_NIL: return vsb_add(b, "nil");
        case VAL_BOOL: return vsb_add(b, v.as.boolean ? "true" : "false");
        case VAL_INT: snprintf(tmp, sizeof(tmp), "%lld", v.as.integer); return vsb_add(b, tmp);
        case VAL_FLOAT: snprintf(tmp, sizeof(tmp), "%g", v.as.number); return vsb_add(b, tmp);
        case VAL_STRING:
            if (quote && vsb_add(b, "\"") != 0) return -1;
            if (vsb_add(b, v.as.string ? v.as.string : "") != 0) return -1;
            return quote ? vsb_add(b, "\"") : 0;
        case VAL_ARRAY: {
            if (vsb_add(b, "[") != 0) return -1;
            for (size_t i = 0; i < v.as.array->len; i++) {
                if (i && vsb_add(b, ", ") != 0) return -1;
                if (vsb_add_value(b, v.as.array->items[i], 1) != 0) return -1;
            }
            return vsb_add(b, "]");
        }
        default: return vsb_add(b, "<value>");
    }
}

static int vm_flatten_deep_into(Array *out, Value v) {
    if (v.kind == VAL_ARRAY) {
        for (size_t i = 0; i < v.as.array->len; i++)
            if (vm_flatten_deep_into(out, v.as.array->items[i]) != 0) return -1;
        return 0;
    }
    if (out->len >= out->cap) {
        size_t nc = out->cap ? out->cap * 2 : 8;
        Value *ni = (Value *)realloc(out->items, nc * sizeof(Value));
        if (!ni) return -1;
        out->items = ni; out->cap = nc;
    }
    out->items[out->len++] = v;
    return 0;
}

static int vm_builtin(VM *vm, uint8_t id, uint8_t argc) {
    Value *args = vm->sp - argc;
    switch (id) {
        case BC_B_PUSH: {
            if (argc < 2 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("push expects array and values") }
            Array *a = args[0].as.array;
            for (int i = 1; i < argc; i++) {
                if (a->len >= a->cap) {
                    size_t nc = a->cap ? a->cap * 2 : 4;
                    Value *ni = (Value *)realloc(a->items, nc * sizeof(Value));
                    if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                    a->items = ni; a->cap = nc;
                }
                a->items[a->len++] = args[i];
            }
            vm->sp -= argc; push(vm, make_nil_v());
            return 0;
        }
        case BC_B_POP: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("pop expects an array") }
            Array *a = args[0].as.array;
            if (a->len == 0) { VM_BUILTIN_FAIL("pop from empty array") }
            Value r = a->items[--a->len];
            vm->sp -= argc; push(vm, r);
            return 0;
        }
        case BC_B_SHIFT: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("shift expects an array") }
            Array *a = args[0].as.array;
            if (a->len == 0) { VM_BUILTIN_FAIL("shift from empty array") }
            Value r = a->items[0];
            for (size_t i = 1; i < a->len; i++) a->items[i - 1] = a->items[i];
            a->len--;
            vm->sp -= argc; push(vm, r);
            return 0;
        }
        case BC_B_UNSHIFT: {
            if (argc < 2 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("unshift expects array and values") }
            Array *a = args[0].as.array;
            size_t add = argc - 1;
            size_t nl = a->len + add;
            if (nl > a->cap) {
                size_t nc = a->cap ? a->cap * 2 : 4;
                if (nc < nl) nc = nl;
                Value *ni = (Value *)realloc(a->items, nc * sizeof(Value));
                if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                a->items = ni; a->cap = nc;
            }
            for (size_t i = a->len; i > 0; i--) a->items[i + add - 1] = a->items[i - 1];
            for (size_t i = 0; i < add; i++) a->items[i] = args[i + 1];
            a->len = nl;
            vm->sp -= argc; push(vm, make_nil_v());
            return 0;
        }
        case BC_B_ABS: {
            Value x = args[0], r;
            if (argc != 1 || (x.kind != VAL_INT && x.kind != VAL_FLOAT)) { VM_BUILTIN_FAIL("abs expects a number") }
            if (x.kind == VAL_INT) r = make_int_v(x.as.integer < 0 ? -x.as.integer : x.as.integer);
            else r = make_float_v(fabs(x.as.number));
            vm->sp -= argc; push(vm, r);
            return 0;
        }
        case BC_B_MIN:
        case BC_B_MAX: {
            if (argc < 1) { VM_BUILTIN_FAIL("min/max expects an argument") }
            int want_min = (id == BC_B_MIN);
            Value *vals = args;
            size_t count = argc;
            if (argc == 1 && args[0].kind == VAL_ARRAY) {
                vals = args[0].as.array->items;
                count = args[0].as.array->len;
                if (count < 1) { VM_BUILTIN_FAIL("min/max: empty array") }
            }
            int all_int = 1;
            for (size_t i = 0; i < count; i++) {
                if (vals[i].kind != VAL_INT && vals[i].kind != VAL_FLOAT) { VM_BUILTIN_FAIL("min/max expects numbers") }
                if (vals[i].kind != VAL_INT) all_int = 0;
            }
            Value r;
            if (all_int) {
                long long best = vals[0].as.integer;
                for (size_t i = 1; i < count; i++) {
                    long long v = vals[i].as.integer;
                    if (want_min ? v < best : v > best) best = v;
                }
                r = make_int_v(best);
            } else {
                double best = vals[0].kind == VAL_INT ? (double)vals[0].as.integer : vals[0].as.number;
                for (size_t i = 1; i < count; i++) {
                    double v = vals[i].kind == VAL_INT ? (double)vals[i].as.integer : vals[i].as.number;
                    if (want_min ? v < best : v > best) best = v;
                }
                r = make_float_v(best);
            }
            vm->sp -= argc; push(vm, r);
            return 0;
        }
        case BC_B_IS_NULL: { Value x = args[0]; vm->sp -= argc; push(vm, make_bool_v(x.kind == VAL_NIL)); return 0; }
        case BC_B_IS_INT: { Value x = args[0]; vm->sp -= argc; push(vm, make_bool_v(x.kind == VAL_INT)); return 0; }
        case BC_B_IS_FLOAT: { Value x = args[0]; vm->sp -= argc; push(vm, make_bool_v(x.kind == VAL_FLOAT)); return 0; }
        case BC_B_IS_NUMBER: { Value x = args[0]; vm->sp -= argc; push(vm, make_bool_v(x.kind == VAL_INT || x.kind == VAL_FLOAT)); return 0; }
        case BC_B_IS_BOOL: { Value x = args[0]; vm->sp -= argc; push(vm, make_bool_v(x.kind == VAL_BOOL)); return 0; }
        case BC_B_IS_STRING: { Value x = args[0]; vm->sp -= argc; push(vm, make_bool_v(x.kind == VAL_STRING)); return 0; }
        case BC_B_IS_ARRAY: { Value x = args[0]; vm->sp -= argc; push(vm, make_bool_v(x.kind == VAL_ARRAY)); return 0; }
        case BC_B_SQRT: {
            double d; int di;
            if (argc != 1 || !as_num(args[0], &d, &di)) { VM_BUILTIN_FAIL("sqrt expects a number") }
            if (d < 0) { VM_BUILTIN_FAIL("sqrt of negative number") }
            vm->sp -= argc; push(vm, make_float_v(sqrt(d)));
            return 0;
        }
        case BC_B_POW: {
            double da, db; int ia, ib;
            if (argc != 2 || !as_num(args[0], &da, &ia) || !as_num(args[1], &db, &ib)) { VM_BUILTIN_FAIL("pow expects numbers") }
            vm->sp -= argc; push(vm, make_float_v(pow(da, db)));
            return 0;
        }
        case BC_B_FLOOR: case BC_B_CEIL: case BC_B_TRUNC: {
            double d; int di;
            if (argc != 1 || !as_num(args[0], &d, &di)) { VM_BUILTIN_FAIL("math builtin expects a number") }
            double r = id == BC_B_FLOOR ? floor(d) : (id == BC_B_CEIL ? ceil(d) : trunc(d));
            vm->sp -= argc; push(vm, make_float_v(r));
            return 0;
        }
        case BC_B_CLAMP: {
            double x, lo, hi; int ix, ilo, ihi;
            if (argc != 3 || !as_num(args[0], &x, &ix) || !as_num(args[1], &lo, &ilo) || !as_num(args[2], &hi, &ihi)) { VM_BUILTIN_FAIL("clamp expects numbers") }
            double r = x < lo ? lo : (x > hi ? hi : x);
            Value out = (args[0].kind == VAL_INT && args[1].kind == VAL_INT && args[2].kind == VAL_INT) ? make_int_v((long long)r) : make_float_v(r);
            vm->sp -= argc; push(vm, out);
            return 0;
        }
        case BC_B_LERP: {
            double a, b, t; int ia, ib, it;
            if (argc != 3 || !as_num(args[0], &a, &ia) || !as_num(args[1], &b, &ib) || !as_num(args[2], &t, &it)) { VM_BUILTIN_FAIL("lerp expects numbers") }
            vm->sp -= argc; push(vm, make_float_v(a + (b - a) * t));
            return 0;
        }
        case BC_B_ROUND: {
            double x; int ix;
            if (argc < 1 || argc > 2 || !as_num(args[0], &x, &ix)) { VM_BUILTIN_FAIL("round expects a number") }
            double r;
            if (argc == 1) r = round(x);
            else {
                if (args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("round: digits must be int") }
                double mult = pow(10.0, (double)args[1].as.integer);
                r = round(x * mult) / mult;
            }
            vm->sp -= argc; push(vm, make_float_v(r));
            return 0;
        }
        case BC_B_UPPER: case BC_B_LOWER: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("upper/lower expects a string") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            size_t n = strlen(s);
            char *o = (char *)malloc(n + 1);
            if (!o) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < n; i++) o[i] = id == BC_B_UPPER ? (char)toupper((unsigned char)s[i]) : (char)tolower((unsigned char)s[i]);
            o[n] = 0;
            Value v; v.kind = VAL_STRING; v.as.string = o;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_TRIM: case BC_B_TRIM_LEFT: case BC_B_TRIM_RIGHT: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("trim expects a string") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            const char *b = s;
            if (id != BC_B_TRIM_RIGHT) while (*b && isspace((unsigned char)*b)) b++;
            const char *e = b + strlen(b);
            if (id != BC_B_TRIM_LEFT) while (e > b && isspace((unsigned char)e[-1])) e--;
            size_t n = (size_t)(e - b);
            char *o = (char *)malloc(n + 1);
            if (!o) { VM_BUILTIN_FAIL("out of memory") }
            memcpy(o, b, n); o[n] = 0;
            Value v; v.kind = VAL_STRING; v.as.string = o;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_CONTAINS: {
            if (argc != 2) { VM_BUILTIN_FAIL("contains expects 2 arguments") }
            int found = 0;
            if (args[0].kind == VAL_ARRAY) {
                for (size_t i = 0; i < args[0].as.array->len; i++)
                    if (values_equal(args[0].as.array->items[i], args[1])) { found = 1; break; }
            } else if (args[0].kind == VAL_STRING && args[1].kind == VAL_STRING) {
                found = strstr(args[0].as.string ? args[0].as.string : "", args[1].as.string ? args[1].as.string : "") != NULL;
            } else { VM_BUILTIN_FAIL("contains expects array or string") }
            vm->sp -= argc; push(vm, make_bool_v(found));
            return 0;
        }
        case BC_B_STARTS_WITH: {
            if (argc != 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("starts_with expects strings") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            const char *p = args[1].as.string ? args[1].as.string : "";
            vm->sp -= argc; push(vm, make_bool_v(strncmp(s, p, strlen(p)) == 0));
            return 0;
        }
        case BC_B_ENDS_WITH: {
            if (argc != 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("ends_with expects strings") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            const char *p = args[1].as.string ? args[1].as.string : "";
            size_t sl = strlen(s), pl = strlen(p);
            vm->sp -= argc; push(vm, make_bool_v(pl <= sl && strcmp(s + sl - pl, p) == 0));
            return 0;
        }
        case BC_B_INDEX_OF: {
            if (argc != 2) { VM_BUILTIN_FAIL("index_of expects 2 arguments") }
            long long found = -1;
            if (args[0].kind == VAL_ARRAY) {
                for (size_t i = 0; i < args[0].as.array->len; i++)
                    if (values_equal(args[0].as.array->items[i], args[1])) { found = (long long)i; break; }
            } else if (args[0].kind == VAL_STRING && args[1].kind == VAL_STRING) {
                const char *h = args[0].as.string ? args[0].as.string : "";
                const char *hit = strstr(h, args[1].as.string ? args[1].as.string : "");
                found = hit ? (long long)(hit - h) : -1;
            } else { VM_BUILTIN_FAIL("index_of expects array or string") }
            vm->sp -= argc; push(vm, make_int_v(found));
            return 0;
        }
        case BC_B_REPEAT: {
            if (argc != 2 || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("repeat: count must be int") }
            long long n = args[1].as.integer;
            if (n < 0) { VM_BUILTIN_FAIL("repeat: count must be >= 0") }
            Value out;
            if (args[0].kind == VAL_STRING) {
                const char *s = args[0].as.string ? args[0].as.string : "";
                size_t sl = strlen(s);
                char *o = (char *)malloc(sl * (size_t)n + 1);
                if (!o) { VM_BUILTIN_FAIL("out of memory") }
                for (long long i = 0; i < n; i++) memcpy(o + (size_t)i * sl, s, sl);
                o[sl * (size_t)n] = 0;
                out.kind = VAL_STRING; out.as.string = o;
            } else if (args[0].kind == VAL_ARRAY) {
                Array *src = args[0].as.array;
                size_t total = src->len * (size_t)n;
                Array *a = (Array *)malloc(sizeof(Array));
                if (!a) { VM_BUILTIN_FAIL("out of memory") }
                a->len = total; a->cap = total ? total : 1;
                a->items = (Value *)malloc(a->cap * sizeof(Value));
                if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
                for (long long i = 0; i < n; i++)
                    for (size_t j = 0; j < src->len; j++) a->items[(size_t)i * src->len + j] = src->items[j];
                out.kind = VAL_ARRAY; out.as.array = a;
            } else { VM_BUILTIN_FAIL("repeat expects string or array") }
            vm->sp -= argc; push(vm, out);
            return 0;
        }
        case BC_B_SUBSTRING: {
            if (argc != 3 || args[0].kind != VAL_STRING || args[1].kind != VAL_INT || args[2].kind != VAL_INT) { VM_BUILTIN_FAIL("substring expects string, int, int") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            long long len = (long long)strlen(s);
            long long start = args[1].as.integer, length = args[2].as.integer;
            if (start < 0 || length < 0) { VM_BUILTIN_FAIL("substring: negative start/length") }
            if (start > len) start = len;
            if (start + length > len) length = len - start;
            char *o = (char *)malloc((size_t)length + 1);
            if (!o) { VM_BUILTIN_FAIL("out of memory") }
            memcpy(o, s + start, (size_t)length); o[length] = 0;
            Value v; v.kind = VAL_STRING; v.as.string = o;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_CHARS: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("chars expects a string") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            size_t n = strlen(s);
            Array *a = (Array *)malloc(sizeof(Array));
            if (!a) { VM_BUILTIN_FAIL("out of memory") }
            a->len = n; a->cap = n ? n : 1;
            a->items = (Value *)malloc(a->cap * sizeof(Value));
            if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < n; i++) {
                char *b = (char *)malloc(2);
                if (!b) { VM_BUILTIN_FAIL("out of memory") }
                b[0] = s[i]; b[1] = 0;
                a->items[i].kind = VAL_STRING; a->items[i].as.string = b;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = a;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_SUM: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("sum expects an array") }
            Array *a = args[0].as.array;
            int all_int = 1; long long isum = 0; double fsum = 0.0;
            for (size_t i = 0; i < a->len; i++) {
                Value it = a->items[i];
                if (it.kind != VAL_INT && it.kind != VAL_FLOAT) { VM_BUILTIN_FAIL("sum: array contains non-number") }
                if (it.kind != VAL_INT) all_int = 0;
                isum += (it.kind == VAL_INT) ? it.as.integer : (long long)it.as.number;
                fsum += (it.kind == VAL_INT) ? (double)it.as.integer : it.as.number;
            }
            vm->sp -= argc;
            push(vm, all_int ? make_int_v(isum) : make_float_v(fsum));
            return 0;
        }
        case BC_B_FIRST: case BC_B_LAST: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("first/last expects an array") }
            Array *a = args[0].as.array;
            if (a->len == 0) { VM_BUILTIN_FAIL(id == BC_B_FIRST ? "first: empty array" : "last: empty array") }
            Value r = id == BC_B_FIRST ? a->items[0] : a->items[a->len - 1];
            vm->sp -= argc; push(vm, r);
            return 0;
        }
        case BC_B_SPLIT: {
            if (argc != 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("split expects two strings") }
            const char *text = args[0].as.string ? args[0].as.string : "";
            const char *sep = args[1].as.string ? args[1].as.string : "";
            size_t seplen = strlen(sep);
            if (seplen == 0) { VM_BUILTIN_FAIL("split: separator must not be empty") }
            Array *a = (Array *)malloc(sizeof(Array));
            if (!a) { VM_BUILTIN_FAIL("out of memory") }
            a->len = 0; a->cap = 8;
            a->items = (Value *)malloc(a->cap * sizeof(Value));
            if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
            const char *p = text, *hit;
            while ((hit = strstr(p, sep)) != NULL) {
                if (a->len >= a->cap) {
                    a->cap *= 2;
                    Value *ni = (Value *)realloc(a->items, a->cap * sizeof(Value));
                    if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                    a->items = ni;
                }
                size_t n = (size_t)(hit - p);
                char *piece = (char *)malloc(n + 1);
                if (!piece) { VM_BUILTIN_FAIL("out of memory") }
                memcpy(piece, p, n); piece[n] = 0;
                a->items[a->len].kind = VAL_STRING; a->items[a->len].as.string = piece; a->len++;
                p = hit + seplen;
            }
            if (a->len >= a->cap) {
                a->cap *= 2;
                Value *ni = (Value *)realloc(a->items, a->cap * sizeof(Value));
                if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                a->items = ni;
            }
            {
                size_t n = strlen(p);
                char *piece = (char *)malloc(n + 1);
                if (!piece) { VM_BUILTIN_FAIL("out of memory") }
                memcpy(piece, p, n + 1);
                a->items[a->len].kind = VAL_STRING; a->items[a->len].as.string = piece; a->len++;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = a;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_REVERSE: {
            if (argc != 1) { VM_BUILTIN_FAIL("reverse expects 1 argument") }
            Value v;
            if (args[0].kind == VAL_STRING) {
                const char *s = args[0].as.string ? args[0].as.string : "";
                size_t n = strlen(s);
                char *o = (char *)malloc(n + 1);
                if (!o) { VM_BUILTIN_FAIL("out of memory") }
                for (size_t i = 0; i < n; i++) o[i] = s[n - 1 - i];
                o[n] = 0;
                v.kind = VAL_STRING; v.as.string = o;
            } else if (args[0].kind == VAL_ARRAY) {
                Array *src = args[0].as.array;
                Array *a = (Array *)malloc(sizeof(Array));
                if (!a) { VM_BUILTIN_FAIL("out of memory") }
                a->len = src->len; a->cap = src->len ? src->len : 1;
                a->items = (Value *)malloc(a->cap * sizeof(Value));
                if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
                for (size_t i = 0; i < src->len; i++) a->items[i] = src->items[src->len - 1 - i];
                v.kind = VAL_ARRAY; v.as.array = a;
            } else { VM_BUILTIN_FAIL("reverse expects string or array") }
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_UNIQUE: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("unique expects an array") }
            Array *src = args[0].as.array;
            Array *a = (Array *)malloc(sizeof(Array));
            if (!a) { VM_BUILTIN_FAIL("out of memory") }
            a->len = 0; a->cap = 8;
            a->items = (Value *)malloc(a->cap * sizeof(Value));
            if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < src->len; i++) {
                int seen = 0;
                for (size_t j = 0; j < a->len; j++) if (values_equal(a->items[j], src->items[i])) { seen = 1; break; }
                if (!seen) {
                    if (a->len >= a->cap) {
                        a->cap *= 2;
                        Value *ni = (Value *)realloc(a->items, a->cap * sizeof(Value));
                        if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                        a->items = ni;
                    }
                    a->items[a->len++] = src->items[i];
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = a;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_SLICE: {
            if (argc != 3 || args[1].kind != VAL_INT || args[2].kind != VAL_INT) { VM_BUILTIN_FAIL("slice: start and end must be int") }
            long long start = args[1].as.integer, end = args[2].as.integer;
            Value out;
            if (args[0].kind == VAL_STRING) {
                const char *s = args[0].as.string ? args[0].as.string : "";
                long long len = (long long)strlen(s);
                if (start < 0) start = len + start;
                if (end < 0) end = len + end;
                if (start < 0) start = 0;
                if (end < 0) end = 0;
                if (end > len) end = len;
                if (start > len) start = len;
                if (end < start) end = start;
                size_t n = (size_t)(end - start);
                char *o = (char *)malloc(n + 1);
                if (!o) { VM_BUILTIN_FAIL("out of memory") }
                memcpy(o, s + start, n); o[n] = 0;
                out.kind = VAL_STRING; out.as.string = o;
            } else if (args[0].kind == VAL_ARRAY) {
                Array *src = args[0].as.array;
                long long len = (long long)src->len;
                if (start < 0) start = len + start;
                if (end < 0) end = len + end;
                if (start < 0) start = 0;
                if (end < 0) end = 0;
                if (end > len) end = len;
                if (start > len) start = len;
                if (end < start) end = start;
                size_t count = (size_t)(end - start);
                Array *a = (Array *)malloc(sizeof(Array));
                if (!a) { VM_BUILTIN_FAIL("out of memory") }
                a->len = count; a->cap = count ? count : 1;
                a->items = (Value *)malloc(a->cap * sizeof(Value));
                if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
                for (size_t i = 0; i < count; i++) a->items[i] = src->items[(size_t)start + i];
                out.kind = VAL_ARRAY; out.as.array = a;
            } else { VM_BUILTIN_FAIL("slice expects string or array") }
            vm->sp -= argc; push(vm, out);
            return 0;
        }
        case BC_B_JOIN: {
            if (argc != 2 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("join expects array and string") }
            Vsb b = {0};
            const char *sep = args[1].as.string ? args[1].as.string : "";
            if (vsb_add(&b, "") != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < args[0].as.array->len; i++) {
                if (i && vsb_add(&b, sep) != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
                if (vsb_add_value(&b, args[0].as.array->items[i], 0) != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
            }
            Value v; v.kind = VAL_STRING; v.as.string = b.buf;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_INCLUDES: {
            if (argc != 2 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("includes expects an array") }
            int found = 0;
            for (size_t i = 0; i < args[0].as.array->len; i++)
                if (values_equal(args[0].as.array->items[i], args[1])) { found = 1; break; }
            vm->sp -= argc; push(vm, make_bool_v(found));
            return 0;
        }
        case BC_B_SORT: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("sort expects an array") }
            Array *src = args[0].as.array;
            size_t len = src->len;
            Array *a = (Array *)malloc(sizeof(Array));
            if (!a) { VM_BUILTIN_FAIL("out of memory") }
            a->len = len; a->cap = len ? len : 1;
            a->items = (Value *)malloc(a->cap * sizeof(Value));
            if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < len; i++) a->items[i] = src->items[i];
            int numeric = len > 0, stringy = len > 0;
            for (size_t i = 0; i < len; i++) {
                if (a->items[i].kind != VAL_INT && a->items[i].kind != VAL_FLOAT) numeric = 0;
                if (a->items[i].kind != VAL_STRING) stringy = 0;
            }
            if (len > 0 && !numeric && !stringy) { VM_BUILTIN_FAIL("sort: array must contain only numbers or only strings") }
            for (size_t i = 1; i < len; i++) {
                Value key = a->items[i];
                size_t j = i;
                while (j > 0) {
                    Value prev = a->items[j - 1];
                    int swap;
                    if (numeric) {
                        double dp = prev.kind == VAL_INT ? (double)prev.as.integer : prev.as.number;
                        double dk = key.kind == VAL_INT ? (double)key.as.integer : key.as.number;
                        swap = dp > dk;
                    } else {
                        swap = strcmp(prev.as.string ? prev.as.string : "", key.as.string ? key.as.string : "") > 0;
                    }
                    if (!swap) break;
                    a->items[j] = prev; j--;
                }
                a->items[j] = key;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = a;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_RANGE: {
            if (argc < 1 || argc > 3) { VM_BUILTIN_FAIL("range expects 1 to 3 arguments") }
            long long start, end, step;
            if (argc == 1) {
                if (args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("range expects int") }
                start = 0; end = args[0].as.integer; step = 1;
                if (end < 0) { VM_BUILTIN_FAIL("range count must be >= 0") }
            } else {
                if (args[0].kind != VAL_INT || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("range expects int args") }
                start = args[0].as.integer; end = args[1].as.integer;
                if (argc == 3) {
                    if (args[2].kind != VAL_INT) { VM_BUILTIN_FAIL("range step must be int") }
                    step = args[2].as.integer;
                } else step = 1;
                if (step == 0) { VM_BUILTIN_FAIL("range step must not be 0") }
            }
            long long count = 0;
            if (step > 0) { if (end > start) count = (end - start + step - 1) / step; }
            else { if (end < start) count = (start - end + (-step) - 1) / (-step); }
            Array *a = (Array *)malloc(sizeof(Array));
            if (!a) { VM_BUILTIN_FAIL("out of memory") }
            a->len = (size_t)count; a->cap = count ? (size_t)count : 1;
            a->items = (Value *)malloc(a->cap * sizeof(Value));
            if (!a->items) { VM_BUILTIN_FAIL("out of memory") }
            long long v = start;
            for (long long i = 0; i < count; i++) { a->items[i] = make_int_v(v); v += step; }
            Value out; out.kind = VAL_ARRAY; out.as.array = a;
            vm->sp -= argc; push(vm, out);
            return 0;
        }
        case BC_B_ENUMERATE: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("enumerate expects an array") }
            Array *src = args[0].as.array;
            size_t len = src->len;
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = len; out->cap = len ? len : 1;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < len; i++) {
                Array *pair = (Array *)malloc(sizeof(Array));
                if (!pair) { VM_BUILTIN_FAIL("out of memory") }
                pair->cap = 2; pair->len = 2;
                pair->items = (Value *)malloc(2 * sizeof(Value));
                if (!pair->items) { VM_BUILTIN_FAIL("out of memory") }
                pair->items[0] = make_int_v((long long)i);
                pair->items[1] = src->items[i];
                out->items[i].kind = VAL_ARRAY; out->items[i].as.array = pair;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_FLATTEN: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("flatten expects an array") }
            Array *src = args[0].as.array;
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = 0; out->cap = 8;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < src->len; i++) {
                Value it = src->items[i];
                if (it.kind == VAL_ARRAY) {
                    for (size_t j = 0; j < it.as.array->len; j++) {
                        if (out->len >= out->cap) {
                            out->cap *= 2;
                            Value *ni = (Value *)realloc(out->items, out->cap * sizeof(Value));
                            if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                            out->items = ni;
                        }
                        out->items[out->len++] = it.as.array->items[j];
                    }
                } else {
                    if (out->len >= out->cap) {
                        out->cap *= 2;
                        Value *ni = (Value *)realloc(out->items, out->cap * sizeof(Value));
                        if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                        out->items = ni;
                    }
                    out->items[out->len++] = it;
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_FLATTEN_DEEP: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("flatten_deep expects an array") }
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = 0; out->cap = 8;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            if (vm_flatten_deep_into(out, args[0]) != 0) { VM_BUILTIN_FAIL("out of memory") }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_NTH: {
            if (argc != 2 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("nth expects array and int") }
            long long i = args[1].as.integer;
            long long len = (long long)args[0].as.array->len;
            if (i < 0) i = len + i;
            Value r = (i < 0 || i >= len) ? make_nil_v() : args[0].as.array->items[i];
            vm->sp -= argc; push(vm, r);
            return 0;
        }
        case BC_B_COUNT: {
            if (argc != 2) { VM_BUILTIN_FAIL("count expects 2 arguments") }
            long long cnt = 0;
            if (args[0].kind == VAL_STRING && args[1].kind == VAL_STRING) {
                const char *hay = args[0].as.string ? args[0].as.string : "";
                const char *nd = args[1].as.string ? args[1].as.string : "";
                size_t nl = strlen(nd);
                if (nl == 0) cnt = (long long)strlen(hay) + 1;
                else {
                    const char *p = hay, *hit;
                    while ((hit = strstr(p, nd)) != NULL) { cnt++; p = hit + nl; }
                }
            } else if (args[0].kind == VAL_ARRAY) {
                for (size_t i = 0; i < args[0].as.array->len; i++)
                    if (values_equal(args[0].as.array->items[i], args[1])) cnt++;
            } else { VM_BUILTIN_FAIL("count expects string or array") }
            vm->sp -= argc; push(vm, make_int_v(cnt));
            return 0;
        }
        case BC_B_PRODUCT: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("product expects an array") }
            int all_int = 1; long long iprod = 1; double fprod = 1.0;
            for (size_t i = 0; i < args[0].as.array->len; i++) {
                Value it = args[0].as.array->items[i];
                if (it.kind != VAL_INT && it.kind != VAL_FLOAT) { VM_BUILTIN_FAIL("product: array contains non-number") }
                if (it.kind != VAL_INT) all_int = 0;
                iprod *= (it.kind == VAL_INT) ? it.as.integer : (long long)it.as.number;
                fprod *= (it.kind == VAL_INT) ? (double)it.as.integer : it.as.number;
            }
            vm->sp -= argc;
            push(vm, all_int ? make_int_v(iprod) : make_float_v(fprod));
            return 0;
        }
        case BC_B_AVERAGE: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("average expects an array") }
            Array *a = args[0].as.array;
            if (a->len == 0) { VM_BUILTIN_FAIL("average: empty array") }
            double sum = 0.0;
            for (size_t i = 0; i < a->len; i++) {
                Value it = a->items[i];
                if (it.kind != VAL_INT && it.kind != VAL_FLOAT) { VM_BUILTIN_FAIL("average: array contains non-number") }
                sum += (it.kind == VAL_INT) ? (double)it.as.integer : it.as.number;
            }
            vm->sp -= argc; push(vm, make_float_v(sum / (double)a->len));
            return 0;
        }
        case BC_B_TO_STRING: {
            if (argc != 1) { VM_BUILTIN_FAIL("to_string expects 1 argument") }
            Vsb b = {0};
            if (vsb_add(&b, "") != 0 || vsb_add_value(&b, args[0], 0) != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
            Value v; v.kind = VAL_STRING; v.as.string = b.buf;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_ORD: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("ord expects a string") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            if (s[0] == '\0') { VM_BUILTIN_FAIL("ord: empty string") }
            vm->sp -= argc; push(vm, make_int_v((long long)(unsigned char)s[0]));
            return 0;
        }
        case BC_B_CHR: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("chr expects int") }
            long long code = args[0].as.integer;
            if (code < 1 || code > 255) { VM_BUILTIN_FAIL("chr: byte value must be in 1..255") }
            char *out = (char *)malloc(2);
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out[0] = (char)(unsigned char)code; out[1] = '\0';
            Value v; v.kind = VAL_STRING; v.as.string = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_IS_EVEN: case BC_B_IS_ODD: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("is_even/is_odd expects int") }
            int even = args[0].as.integer % 2 == 0;
            vm->sp -= argc; push(vm, make_bool_v(id == BC_B_IS_EVEN ? even : !even));
            return 0;
        }
        case BC_B_IS_POSITIVE: case BC_B_IS_NEGATIVE: case BC_B_IS_ZERO: {
            double d; int di;
            if (argc != 1 || !as_num(args[0], &d, &di)) { VM_BUILTIN_FAIL("is_positive/is_negative/is_zero expects number") }
            int res = id == BC_B_IS_POSITIVE ? (d > 0) : (id == BC_B_IS_NEGATIVE ? (d < 0) : (d == 0));
            vm->sp -= argc; push(vm, make_bool_v(res));
            return 0;
        }
        case BC_B_PAD_LEFT: case BC_B_PAD_RIGHT: {
            if (argc != 3 || args[0].kind != VAL_STRING || args[1].kind != VAL_INT || args[2].kind != VAL_STRING) { VM_BUILTIN_FAIL("pad expects string, int, string") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            long long width = args[1].as.integer;
            const char *pad = args[2].as.string ? args[2].as.string : "";
            size_t sl = strlen(s);
            if (width < 0 || (size_t)width <= sl) {
                Value orig = args[0];
                vm->sp -= argc; push(vm, orig);
                return 0;
            }
            size_t need = (size_t)width - sl;
            size_t pl = strlen(pad);
            if (pl == 0) { VM_BUILTIN_FAIL("pad string must not be empty") }
            char *out = (char *)malloc(sl + need + 1);
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            char *padbuf = (char *)malloc(need + 1);
            if (!padbuf) { free(out); VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < need; i++) padbuf[i] = pad[i % pl];
            padbuf[need] = 0;
            if (id == BC_B_PAD_LEFT) { memcpy(out, padbuf, need); memcpy(out + need, s, sl); }
            else { memcpy(out, s, sl); memcpy(out + sl, padbuf, need); }
            out[sl + need] = 0;
            free(padbuf);
            Value v; v.kind = VAL_STRING; v.as.string = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_LAST_INDEX_OF: {
            if (argc != 2) { VM_BUILTIN_FAIL("last_index_of expects 2 arguments") }
            long long found = -1;
            if (args[0].kind == VAL_ARRAY) {
                for (size_t i = args[0].as.array->len; i > 0; i--)
                    if (values_equal(args[0].as.array->items[i - 1], args[1])) { found = (long long)(i - 1); break; }
            } else if (args[0].kind == VAL_STRING && args[1].kind == VAL_STRING) {
                const char *hay = args[0].as.string ? args[0].as.string : "";
                const char *nd = args[1].as.string ? args[1].as.string : "";
                size_t hlen = strlen(hay), nlen = strlen(nd);
                if (nlen == 0) found = (long long)hlen;
                else for (size_t i = 0; i + nlen <= hlen; i++) if (memcmp(hay + i, nd, nlen) == 0) found = (long long)i;
            } else { VM_BUILTIN_FAIL("last_index_of expects array or string") }
            vm->sp -= argc; push(vm, make_int_v(found));
            return 0;
        }
        case BC_B_ZIP: {
            if (argc != 2 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("zip expects two arrays") }
            Array *a = args[0].as.array, *bb = args[1].as.array;
            size_t count = a->len < bb->len ? a->len : bb->len;
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = count; out->cap = count ? count : 1;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < count; i++) {
                Array *pair = (Array *)malloc(sizeof(Array));
                if (!pair) { VM_BUILTIN_FAIL("out of memory") }
                pair->cap = 2; pair->len = 2;
                pair->items = (Value *)malloc(2 * sizeof(Value));
                if (!pair->items) { VM_BUILTIN_FAIL("out of memory") }
                pair->items[0] = a->items[i]; pair->items[1] = bb->items[i];
                out->items[i].kind = VAL_ARRAY; out->items[i].as.array = pair;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_TAKE: case BC_B_DROP: {
            if (argc != 2 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("take/drop expects array and int") }
            long long len = (long long)args[0].as.array->len;
            long long k = args[1].as.integer; if (k < 0) k = 0;
            size_t start, count;
            if (id == BC_B_TAKE) { start = 0; count = (size_t)(k > len ? len : k); }
            else { long long st = k > len ? len : k; start = (size_t)st; count = (size_t)(len - st); }
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = count; out->cap = count ? count : 1;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < count; i++) out->items[i] = args[0].as.array->items[start + i];
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_CHUNK: {
            if (argc != 2 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("chunk expects array and int") }
            long long size = args[1].as.integer;
            if (size <= 0) { VM_BUILTIN_FAIL("chunk: size must be > 0") }
            size_t len = args[0].as.array->len;
            size_t nchunks = (len + (size_t)size - 1) / (size_t)size;
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = nchunks; out->cap = nchunks ? nchunks : 1;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t ci = 0; ci < nchunks; ci++) {
                size_t start = ci * (size_t)size;
                size_t cnt = len - start; if (cnt > (size_t)size) cnt = (size_t)size;
                Array *sub = (Array *)malloc(sizeof(Array));
                if (!sub) { VM_BUILTIN_FAIL("out of memory") }
                sub->len = cnt; sub->cap = cnt ? cnt : 1;
                sub->items = (Value *)malloc(sub->cap * sizeof(Value));
                if (!sub->items) { VM_BUILTIN_FAIL("out of memory") }
                for (size_t i = 0; i < cnt; i++) sub->items[i] = args[0].as.array->items[start + i];
                out->items[ci].kind = VAL_ARRAY; out->items[ci].as.array = sub;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_MEDIAN: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("median expects an array") }
            Array *src = args[0].as.array;
            size_t len = src->len;
            if (len == 0) { VM_BUILTIN_FAIL("median: empty array") }
            Value *tmp = (Value *)malloc(len * sizeof(Value));
            if (!tmp) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < len; i++) {
                Value it = src->items[i];
                if (it.kind != VAL_INT && it.kind != VAL_FLOAT) { free(tmp); VM_BUILTIN_FAIL("median: array contains non-number") }
                tmp[i] = it;
            }
            for (size_t i = 1; i < len; i++) {
                Value k = tmp[i]; size_t j = i;
                double dk = k.kind == VAL_INT ? (double)k.as.integer : k.as.number;
                while (j > 0) {
                    Value p = tmp[j - 1];
                    double dp = p.kind == VAL_INT ? (double)p.as.integer : p.as.number;
                    if (!(dp > dk)) break;
                    tmp[j] = p; j--;
                }
                tmp[j] = k;
            }
            double med;
            if (len % 2 == 1) med = tmp[len / 2].kind == VAL_INT ? (double)tmp[len / 2].as.integer : tmp[len / 2].as.number;
            else {
                Value a1 = tmp[len / 2 - 1], a2 = tmp[len / 2];
                double d1 = a1.kind == VAL_INT ? (double)a1.as.integer : a1.as.number;
                double d2 = a2.kind == VAL_INT ? (double)a2.as.integer : a2.as.number;
                med = (d1 + d2) / 2.0;
            }
            free(tmp);
            vm->sp -= argc; push(vm, make_float_v(med));
            return 0;
        }
        case BC_B_VARIANCE: case BC_B_STDEV: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("variance/stdev expects an array") }
            Array *a = args[0].as.array;
            if (a->len == 0) { VM_BUILTIN_FAIL("variance: empty array") }
            double sum = 0.0;
            for (size_t i = 0; i < a->len; i++) {
                Value it = a->items[i];
                if (it.kind != VAL_INT && it.kind != VAL_FLOAT) { VM_BUILTIN_FAIL("variance: array contains non-number") }
                sum += it.kind == VAL_INT ? (double)it.as.integer : it.as.number;
            }
            double mean = sum / (double)a->len, sq = 0.0;
            for (size_t i = 0; i < a->len; i++) {
                double d = (a->items[i].kind == VAL_INT ? (double)a->items[i].as.integer : a->items[i].as.number) - mean;
                sq += d * d;
            }
            double var = sq / (double)a->len;
            vm->sp -= argc; push(vm, make_float_v(id == BC_B_STDEV ? sqrt(var) : var));
            return 0;
        }
        case BC_B_MODE: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("mode expects an array") }
            Array *a = args[0].as.array;
            if (a->len == 0) { VM_BUILTIN_FAIL("mode: empty array") }
            size_t best_count = 0; Value best = make_nil_v();
            for (size_t i = 0; i < a->len; i++) {
                size_t cnt = 0;
                for (size_t k = 0; k < a->len; k++) if (values_equal(a->items[k], a->items[i])) cnt++;
                if (cnt > best_count) { best_count = cnt; best = a->items[i]; }
            }
            vm->sp -= argc; push(vm, best);
            return 0;
        }
        case BC_B_INSERT: {
            if (argc != 3 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("insert expects array, int, value") }
            Array *a = args[0].as.array;
            long long idx = args[1].as.integer, len = (long long)a->len;
            if (idx < 0) idx = len + idx;
            if (idx < 0) idx = 0;
            if (idx > len) idx = len;
            if (a->len >= a->cap) {
                size_t nc = a->cap ? a->cap * 2 : 4;
                Value *ni = (Value *)realloc(a->items, nc * sizeof(Value));
                if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                a->items = ni; a->cap = nc;
            }
            for (long long i = len; i > idx; i--) a->items[i] = a->items[i - 1];
            a->items[idx] = args[2];
            a->len++;
            vm->sp -= argc; push(vm, make_nil_v());
            return 0;
        }
        case BC_B_REMOVE: {
            if (argc != 2 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("remove expects array and int") }
            Array *a = args[0].as.array;
            long long idx = args[1].as.integer, len = (long long)a->len;
            if (idx < 0) idx = len + idx;
            if (idx < 0 || idx >= len) { VM_BUILTIN_FAIL("remove: index %lld out of bounds (length %lld)", args[1].as.integer, len) }
            Value removed = a->items[idx];
            for (long long i = idx; i < len - 1; i++) a->items[i] = a->items[i + 1];
            a->len--;
            vm->sp -= argc; push(vm, removed);
            return 0;
        }
        case BC_B_SWAP: {
            if (argc != 3 || args[0].kind != VAL_ARRAY || args[1].kind != VAL_INT || args[2].kind != VAL_INT) { VM_BUILTIN_FAIL("swap expects array, int, int") }
            Array *a = args[0].as.array;
            long long len = (long long)a->len;
            long long i = args[1].as.integer, j = args[2].as.integer;
            if (i < 0) i = len + i;
            if (j < 0) j = len + j;
            if (i < 0 || i >= len || j < 0 || j >= len) { VM_BUILTIN_FAIL("swap: index out of bounds (length %lld)", len) }
            Value tmp = a->items[i]; a->items[i] = a->items[j]; a->items[j] = tmp;
            vm->sp -= argc; push(vm, make_nil_v());
            return 0;
        }
        case BC_B_ASSERT: {
            if (argc < 1) { VM_BUILTIN_FAIL("assert expects at least 1 argument") }
            if (!truthy(args[0])) {
                const char *msg = "assertion failed";
                if (argc >= 2 && args[1].kind == VAL_STRING && args[1].as.string) msg = args[1].as.string;
                VM_BUILTIN_FAIL("%s", msg);
            }
            vm->sp -= argc; push(vm, make_nil_v());
            return 0;
        }
        case BC_B_IS_EMPTY: {
            Value v = args[0];
            int empty = 0;
            if (v.kind == VAL_NIL) empty = 1;
            else if (v.kind == VAL_STRING) empty = (!v.as.string || v.as.string[0] == '\0');
            else if (v.kind == VAL_ARRAY) empty = v.as.array->len == 0;
            vm->sp -= argc; push(vm, make_bool_v(empty));
            return 0;
        }
        case BC_B_COALESCE: {
            Value out = make_nil_v();
            for (int i = 0; i < argc; i++) if (args[i].kind != VAL_NIL) { out = args[i]; break; }
            vm->sp -= argc; push(vm, out);
            return 0;
        }
        case BC_B_COMPACT: {
            if (argc != 1 || args[0].kind != VAL_ARRAY) { VM_BUILTIN_FAIL("compact expects an array") }
            Array *src = args[0].as.array;
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = 0; out->cap = 8;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            for (size_t i = 0; i < src->len; i++) {
                if (src->items[i].kind == VAL_NIL) continue;
                if (out->len >= out->cap) {
                    out->cap *= 2;
                    Value *ni = (Value *)realloc(out->items, out->cap * sizeof(Value));
                    if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                    out->items = ni;
                }
                out->items[out->len++] = src->items[i];
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_WORDS: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("words expects a string") }
            const char *p = args[0].as.string ? args[0].as.string : "";
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = 0; out->cap = 8;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            while (*p) {
                while (*p && isspace((unsigned char)*p)) p++;
                if (!*p) break;
                const char *start = p;
                while (*p && !isspace((unsigned char)*p)) p++;
                size_t n = (size_t)(p - start);
                if (out->len >= out->cap) {
                    out->cap *= 2;
                    Value *ni = (Value *)realloc(out->items, out->cap * sizeof(Value));
                    if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                    out->items = ni;
                }
                char *w = (char *)malloc(n + 1);
                if (!w) { VM_BUILTIN_FAIL("out of memory") }
                memcpy(w, start, n); w[n] = 0;
                out->items[out->len].kind = VAL_STRING; out->items[out->len].as.string = w; out->len++;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_LINES: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("lines expects a string") }
            const char *base = args[0].as.string ? args[0].as.string : "";
            Array *out = (Array *)malloc(sizeof(Array));
            if (!out) { VM_BUILTIN_FAIL("out of memory") }
            out->len = 0; out->cap = 8;
            out->items = (Value *)malloc(out->cap * sizeof(Value));
            if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
            const char *p = base;
            for (;;) {
                const char *nl = strchr(p, '\n');
                if (nl) {
                    size_t len = (size_t)(nl - p);
                    size_t eff = len; if (eff > 0 && p[eff - 1] == '\r') eff--;
                    if (out->len >= out->cap) {
                        out->cap *= 2;
                        Value *ni = (Value *)realloc(out->items, out->cap * sizeof(Value));
                        if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                        out->items = ni;
                    }
                    char *ln = (char *)malloc(eff + 1);
                    if (!ln) { VM_BUILTIN_FAIL("out of memory") }
                    memcpy(ln, p, eff); ln[eff] = 0;
                    out->items[out->len].kind = VAL_STRING; out->items[out->len].as.string = ln; out->len++;
                    p = nl + 1;
                } else {
                    size_t len = strlen(p);
                    size_t eff = len; if (eff > 0 && p[eff - 1] == '\r') eff--;
                    int skip_empty = (len == 0) && (p == base || p[-1] == '\n');
                    if (!skip_empty) {
                        if (out->len >= out->cap) {
                            out->cap *= 2;
                            Value *ni = (Value *)realloc(out->items, out->cap * sizeof(Value));
                            if (!ni) { VM_BUILTIN_FAIL("out of memory") }
                            out->items = ni;
                        }
                        char *ln = (char *)malloc(eff + 1);
                        if (!ln) { VM_BUILTIN_FAIL("out of memory") }
                        memcpy(ln, p, eff); ln[eff] = 0;
                        out->items[out->len].kind = VAL_STRING; out->items[out->len].as.string = ln; out->len++;
                    }
                    break;
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_REPLACE: {
            if (argc != 3) { VM_BUILTIN_FAIL("replace expects 3 arguments") }
            if (args[0].kind == VAL_ARRAY) {
                Array *src = args[0].as.array;
                Array *out = (Array *)malloc(sizeof(Array));
                if (!out) { VM_BUILTIN_FAIL("out of memory") }
                out->len = src->len; out->cap = src->len ? src->len : 1;
                out->items = (Value *)malloc(out->cap * sizeof(Value));
                if (!out->items) { VM_BUILTIN_FAIL("out of memory") }
                for (size_t i = 0; i < src->len; i++)
                    out->items[i] = values_equal(src->items[i], args[1]) ? args[2] : src->items[i];
                Value v; v.kind = VAL_ARRAY; v.as.array = out;
                vm->sp -= argc; push(vm, v);
                return 0;
            }
            if (args[0].kind != VAL_STRING || args[1].kind != VAL_STRING || args[2].kind != VAL_STRING) { VM_BUILTIN_FAIL("replace expects strings or array") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            const char *from = args[1].as.string ? args[1].as.string : "";
            const char *to = args[2].as.string ? args[2].as.string : "";
            size_t fromlen = strlen(from);
            if (fromlen == 0) { VM_BUILTIN_FAIL("replace: 'from' must not be empty") }
            Vsb b = {0};
            if (vsb_add(&b, "") != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
            const char *p = s, *hit;
            while ((hit = strstr(p, from)) != NULL) {
                if (vsb_addn(&b, p, (size_t)(hit - p)) != 0 || vsb_add(&b, to) != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
                p = hit + fromlen;
            }
            if (vsb_add(&b, p) != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
            Value v; v.kind = VAL_STRING; v.as.string = b.buf;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_REPLACE_ONCE: {
            if (argc != 3 || args[0].kind != VAL_STRING || args[1].kind != VAL_STRING || args[2].kind != VAL_STRING) { VM_BUILTIN_FAIL("replace_once expects strings") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            const char *from = args[1].as.string ? args[1].as.string : "";
            const char *to = args[2].as.string ? args[2].as.string : "";
            size_t fromlen = strlen(from);
            if (fromlen == 0) { VM_BUILTIN_FAIL("replace_once: 'from' must not be empty") }
            const char *hit = strstr(s, from);
            Value v;
            if (!hit) v = args[0];
            else {
                Vsb b = {0};
                if (vsb_add(&b, "") != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
                if (vsb_addn(&b, s, (size_t)(hit - s)) != 0 || vsb_add(&b, to) != 0 || vsb_add(&b, hit + fromlen) != 0) { free(b.buf); VM_BUILTIN_FAIL("out of memory") }
                v.kind = VAL_STRING; v.as.string = b.buf;
            }
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        case BC_B_SPLIT_ONCE: {
            if (argc != 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("split_once expects strings") }
            const char *s = args[0].as.string ? args[0].as.string : "";
            const char *sep = args[1].as.string ? args[1].as.string : "";
            size_t seplen = strlen(sep);
            if (seplen == 0) { VM_BUILTIN_FAIL("split_once: separator must not be empty") }
            const char *hit = strstr(s, sep);
            Array *pair = (Array *)malloc(sizeof(Array));
            if (!pair) { VM_BUILTIN_FAIL("out of memory") }
            if (!hit) {
                pair->cap = 1; pair->len = 1;
                pair->items = (Value *)malloc(sizeof(Value));
                if (!pair->items) { VM_BUILTIN_FAIL("out of memory") }
                pair->items[0] = args[0];
            } else {
                pair->cap = 2; pair->len = 2;
                pair->items = (Value *)malloc(2 * sizeof(Value));
                if (!pair->items) { VM_BUILTIN_FAIL("out of memory") }
                size_t n = (size_t)(hit - s);
                char *pre = (char *)malloc(n + 1);
                if (!pre) { VM_BUILTIN_FAIL("out of memory") }
                memcpy(pre, s, n); pre[n] = 0;
                const char *rest = hit + seplen;
                char *post = (char *)malloc(strlen(rest) + 1);
                if (!post) { VM_BUILTIN_FAIL("out of memory") }
                strcpy(post, rest);
                pair->items[0].kind = VAL_STRING; pair->items[0].as.string = pre;
                pair->items[1].kind = VAL_STRING; pair->items[1].as.string = post;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = pair;
            vm->sp -= argc; push(vm, v);
            return 0;
        }
        default:
            VM_BUILTIN_FAIL("unknown builtin %u", id);
        case BC_B_SHA3_256: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("sha3_256 expects string") }
            const char *in = args[0].as.string ? args[0].as.string : "";
            uint8_t out[32]; char hex[65]; alpha_sha3_256((const uint8_t*)in, strlen(in), out); alpha_bytes_to_hex(out, 32, hex);
            vm->sp -= argc; push(vm, str_val(hex)); return 0;
        }
        case BC_B_SHA3_512: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("sha3_512 expects string") }
            const char *in = args[0].as.string ? args[0].as.string : "";
            uint8_t out[64]; char hex[129]; alpha_sha3_512((const uint8_t*)in, strlen(in), out); alpha_bytes_to_hex(out, 64, hex);
            vm->sp -= argc; push(vm, str_val(hex)); return 0;
        }
        case BC_B_SHAKE256: {
            if (argc != 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("shake256 expects (string, int)") }
            const char *in = args[0].as.string ? args[0].as.string : "";
            int outlen = (int)args[1].as.integer; if (outlen < 0) outlen = 0;
            uint8_t *outb = (uint8_t*)malloc((size_t)outlen); char *hex=(char*)malloc((size_t)outlen*2+1);
            if(!outb || !hex){ free(outb); free(hex); VM_BUILTIN_FAIL("out of memory") }
            alpha_shake256((const uint8_t*)in, strlen(in), outb, (size_t)outlen); alpha_bytes_to_hex(outb, (size_t)outlen, hex); free(outb);
            Value v; v.kind=VAL_STRING; v.as.string=hex; vm->sp -= argc; push(vm, v); return 0;
        }
        case BC_B_TCP_CONNECT: {
            if (argc != 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("tcp_connect expects (string,int)") }
            char portbuf[32]; snprintf(portbuf, sizeof(portbuf), "%d", (int)args[1].as.integer);
            long long fd = alpha_tcp_connect(args[0].as.string, portbuf, 5000); vm->sp-=argc; push(vm,int_val(fd)); return 0;
        }
        case BC_B_TCP_LISTEN: {
            if (argc != 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("tcp_listen expects (string,int)") }
            char portbuf[32]; snprintf(portbuf, sizeof(portbuf), "%d", (int)args[1].as.integer);
            long long fd = alpha_tcp_listen(args[0].as.string, portbuf, 16); vm->sp-=argc; push(vm,int_val(fd)); return 0;
        }
        case BC_B_TCP_ACCEPT: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("tcp_accept expects int") }
            char peer[128]={0}; long long fd = alpha_tcp_accept((long long)args[0].as.integer, peer, (int)sizeof(peer)); vm->sp-=argc; push(vm,int_val(fd)); return 0;
        }
        case BC_B_TCP_SEND: {
            if (argc != 2 || args[0].kind != VAL_INT || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("tcp_send expects (int,string)") }
            const char *sv = args[1].as.string?args[1].as.string:"";
            long long n = alpha_tcp_send((long long)args[0].as.integer, sv, (int)strlen(sv)); vm->sp-=argc; push(vm,int_val(n)); return 0;
        }
        case BC_B_TCP_RECV: {
            if (argc != 2 || args[0].kind != VAL_INT || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("tcp_recv expects (int,int)") }
            int n = (int)args[1].as.integer; if (n < 0) n = 0; char *buf=(char*)malloc((size_t)n+1); if(!buf){ VM_BUILTIN_FAIL("out of memory") }
            int r = alpha_tcp_recv((long long)args[0].as.integer, buf, n); if (r < 0) { free(buf); vm->sp-=argc; push(vm,str_val("")); return 0; }
            buf[r]=0; Value v; v.kind=VAL_STRING; v.as.string=buf; vm->sp-=argc; push(vm,v); return 0;
        }
        case BC_B_TCP_CLOSE: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("tcp_close expects int") }
            int r = alpha_tcp_close((long long)args[0].as.integer); vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
        case BC_B_UDP_SOCKET: {
            vm->sp-=argc; push(vm,int_val(alpha_udp_socket())); return 0;
        }
        case BC_B_UDP_BIND: {
            if (argc != 3 || args[0].kind != VAL_INT || args[1].kind != VAL_STRING || args[2].kind != VAL_INT) { VM_BUILTIN_FAIL("udp_bind expects (int,string,int)") }
            char portbuf[32]; snprintf(portbuf, sizeof(portbuf), "%d", (int)args[2].as.integer);
            int r = (int)alpha_udp_bind((long long)args[0].as.integer, args[1].as.string, portbuf); vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
        case BC_B_UDP_SENDTO: {
            if (argc != 4 || args[0].kind != VAL_INT || args[1].kind != VAL_STRING || args[2].kind != VAL_INT || args[3].kind != VAL_STRING) { VM_BUILTIN_FAIL("udp_sendto expects (int,string,int,string)") }
            char portbuf[32]; snprintf(portbuf, sizeof(portbuf), "%d", (int)args[2].as.integer);
            const char *sv=args[3].as.string?args[3].as.string:""; long long n=alpha_udp_sendto((long long)args[0].as.integer,args[1].as.string,portbuf,sv,(long long)strlen(sv)); vm->sp-=argc; push(vm,int_val(n)); return 0;
        }
        case BC_B_UDP_RECVFROM: {
            if (argc != 2 || args[0].kind != VAL_INT || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("udp_recvfrom expects (int,int)") }
            int n=(int)args[1].as.integer; if(n<0)n=0; char *buf=(char*)malloc((size_t)n+1); char host[128]={0}; char portbuf[32]={0}; if(!buf){ VM_BUILTIN_FAIL("out of memory") }
            long long r=alpha_udp_recvfrom((long long)args[0].as.integer,buf,(long long)n,host,(int)sizeof(host),portbuf,(int)sizeof(portbuf)); if(r<0){ free(buf); vm->sp-=argc; push(vm,str_val("")); return 0; }
            buf[r]=0; Array *arr=(Array*)malloc(sizeof(Array)); arr->cap=3; arr->len=3; arr->items=(Value*)malloc(3*sizeof(Value));
            arr->items[0].kind=VAL_STRING; arr->items[0].as.string=buf;
            { size_t hl=strlen(host); char *h=(char*)malloc(hl+1); memcpy(h,host,hl+1); arr->items[1].kind=VAL_STRING; arr->items[1].as.string=h; }
            arr->items[2]=int_val(atoi(portbuf));
            Value v; v.kind=VAL_ARRAY; v.as.array=arr; vm->sp-=argc; push(vm,v); return 0;
        }
        case BC_B_DNS_RESOLVE: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("dns_resolve expects string") }
            char out[128]={0}; if(alpha_resolve(args[0].as.string?args[0].as.string:"", out, (int)sizeof(out))!=0){ vm->sp-=argc; push(vm, make_nil_v()); return 0; }
            vm->sp-=argc; push(vm,str_val(out)); return 0;
        }
        case BC_B_SLEEP_MS: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("sleep_ms expects int") }
            long long ms=args[0].as.integer; if(ms<0) ms=0;
#ifdef _WIN32
            Sleep((DWORD)ms);
#else
            struct timespec ts; ts.tv_sec=(time_t)(ms/1000); ts.tv_nsec=(long)((ms%1000)*1000000); nanosleep(&ts,NULL);
#endif
            vm->sp-=argc; push(vm,int_val(ms)); return 0;
        }
        case BC_B_CLOCK_MS: {
#ifdef _WIN32
            long long ms=(long long)GetTickCount64();
#else
            struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); long long ms=(long long)ts.tv_sec*1000LL + (long long)ts.tv_nsec/1000000LL;
#endif
            vm->sp-=argc; push(vm,int_val(ms)); return 0;
        }
        case BC_B_C_OPEN: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("c_open expects string") }
            void* h = alpha_dl_open(args[0].as.string?args[0].as.string:""); vm->sp-=argc; push(vm,int_val((long long)(intptr_t)h)); return 0;
        }
        case BC_B_C_CLOSE: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("c_close expects int") }
            int r = alpha_dl_close((void*)(intptr_t)args[0].as.integer); vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
        case BC_B_C_SYM: {
            if (argc != 2 || args[0].kind != VAL_INT || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("c_sym expects (int,string)") }
            void* sym = alpha_dl_sym((void*)(intptr_t)args[0].as.integer, args[1].as.string?args[1].as.string:""); vm->sp-=argc; push(vm,int_val((long long)(intptr_t)sym)); return 0;
        }
        case BC_B_C_CALL_INT: {
            if (argc < 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("c_call_int expects (int, ...)") }
            long long a[6]={0,0,0,0,0,0};
            for(size_t i=1;i<argc && i<=6;i++){ if(args[i].kind==VAL_INT) a[i-1]=args[i].as.integer; else if(args[i].kind==VAL_BOOL) a[i-1]=args[i].as.boolean?1:0; else if(args[i].kind==VAL_FLOAT) a[i-1]=(long long)args[i].as.number; else if(args[i].kind==VAL_STRING) a[i-1]=(long long)(intptr_t)args[i].as.string; else a[i-1]=0; }
            long long r = alpha_ffi_call_int((void*)(intptr_t)args[0].as.integer,a[0],a[1],a[2],a[3],a[4],a[5]); vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
        case BC_B_C_CALL_DOUBLE: {
            if (argc < 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("c_call_double expects (int, ...)") }
            double a[4]={0,0,0,0}; for(size_t i=1;i<argc && i<=4;i++){ if(args[i].kind==VAL_FLOAT) a[i-1]=args[i].as.number; else if(args[i].kind==VAL_INT) a[i-1]=(double)args[i].as.integer; else a[i-1]=0; }
            double r = alpha_ffi_call_double((void*)(intptr_t)args[0].as.integer,a[0],a[1],a[2],a[3]); vm->sp-=argc; push(vm,float_val(r)); return 0;
        }
        case BC_B_C_CALL_STRING: {
            if (argc != 2 || args[0].kind != VAL_INT || args[1].kind != VAL_STRING) { VM_BUILTIN_FAIL("c_call_string expects (int,string)") }
            const char* r = alpha_ffi_call_string((void*)(intptr_t)args[0].as.integer, args[1].as.string?args[1].as.string:"");
            vm->sp-=argc; push(vm,str_val(r?r:"")); return 0;
        }
        case BC_B_C_DLERROR: {
            const char* e = alpha_dl_error(); vm->sp-=argc; push(vm,str_val(e?e:"")); return 0;
        }
        case BC_B_C_CALL: {
            if (argc < 2 || args[0].kind != VAL_STRING || args[1].kind != VAL_INT) { VM_BUILTIN_FAIL("c_call expects (sig, sym, ...)") }
            const char* sig = args[0].as.string ? args[0].as.string : "";
            char ret = sig[0] ? sig[0] : 'v';
            const char* asig = (sig[0] && sig[1]) ? sig+1 : "";
            size_t ai=0; long long ia[6]={0,0,0,0,0,0}; double da[4]={0,0,0,0}; const char* sa=NULL;
            for(size_t i=2;i<argc;i++){ char k = asig[ai]?asig[ai]:'i'; ai++;
                if(k=='s'){ sa = (args[i].kind==VAL_STRING)?args[i].as.string:""; ia[0]=(long long)(intptr_t)sa; }
                else if(k=='d'){ double dv = (args[i].kind==VAL_FLOAT)?args[i].as.number:(args[i].kind==VAL_INT)?(double)args[i].as.integer:0.0; if(ai-1<4) da[ai-1]=dv; }
                else { long long iv=(args[i].kind==VAL_INT)?args[i].as.integer:(args[i].kind==VAL_BOOL)?(args[i].as.boolean?1:0):(args[i].kind==VAL_FLOAT)?(long long)args[i].as.number:0; if(ai-1<6) ia[ai-1]=iv; }
            }
            if(ret=='d'){ double rv=alpha_ffi_call_double((void*)(intptr_t)args[1].as.integer,da[0],da[1],da[2],da[3]); vm->sp-=argc; push(vm,float_val(rv)); return 0; }
            if(ret=='s'){ const char* rv=alpha_ffi_call_string((void*)(intptr_t)args[1].as.integer, sa?sa:""); vm->sp-=argc; push(vm,str_val(rv?rv:"")); return 0; }
            { long long rv=alpha_ffi_call_int((void*)(intptr_t)args[1].as.integer,ia[0],ia[1],ia[2],ia[3],ia[4],ia[5]); vm->sp-=argc; if(ret=='v') push(vm,make_nil_v()); else push(vm,int_val(rv)); return 0; }
        }
        case BC_B_ENV: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("env expects string") }
            const char* v = getenv(args[0].as.string ? args[0].as.string : "");
            vm->sp-=argc; if(!v) push(vm, make_nil_v()); else push(vm, str_val(v)); return 0;
        }
        case BC_B_PROC_RUN: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("proc_run expects string") }
            long long r = alpha_proc_run(args[0].as.string ? args[0].as.string : "");
            vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
        case BC_B_PROC_SPAWN: {
            if (argc != 1 || args[0].kind != VAL_STRING) { VM_BUILTIN_FAIL("proc_spawn expects string") }
            long long r = alpha_proc_spawn(args[0].as.string ? args[0].as.string : "");
            vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
        case BC_B_PROC_WAIT: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("proc_wait expects int") }
            long long r = alpha_proc_wait(args[0].as.integer);
            vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
        case BC_B_PROC_POLL: {
            if (argc != 1 || args[0].kind != VAL_INT) { VM_BUILTIN_FAIL("proc_poll expects int") }
            long long r = alpha_proc_poll(args[0].as.integer);
            vm->sp-=argc; push(vm,int_val(r)); return 0;
        }
    }
}

VMResult vm_run_chunk(Chunk *chunk) {
    VM vm;
    vm.chunk = chunk;
    vm.ip = chunk->code;
    /* frame 0 is the script frame: top-level block locals get stack slots */
    vm.frame_count = 1;
    vm.frames[0].base = 0;
    vm.frames[0].return_ip = 0;
    vm.frames[0].hbase = 0;
    vm.hcount = 0;
    vm.pending = 0;
    reset_stack(&vm);
    g_vm_cur = &vm;
    g_vm_exit = 0;

    /* globals: simple fixed array using const names as keys (demo subset) */
    typedef struct { const char *name; Value value; int defined; } G;
    G globals[256];
    memset(globals, 0, sizeof(globals));
    size_t gcount = 0;

#define READ_BYTE() (*vm.ip++)
#define READ_CONST() (vm.chunk->consts[READ_BYTE()])
#define READ_SHORT() (vm.ip += 2, (uint16_t)((vm.ip[-2] << 8) | vm.ip[-1]))
#define READ_STRING() (READ_CONST().as.string)

    for (;;) {
        g_vm_line = vm.chunk->lines ? vm.chunk->lines[(size_t)(vm.ip - vm.chunk->code)] : 0;
        uint8_t inst = READ_BYTE();
        switch (inst) {
            case BC_OP_CONST: push(&vm, READ_CONST()); break;
            case BC_OP_NIL: push(&vm, make_nil_v()); break;
            case BC_OP_TRUE: push(&vm, make_bool_v(1)); break;
            case BC_OP_FALSE: push(&vm, make_bool_v(0)); break;
            case BC_OP_POP: popv(&vm); break;
            case BC_OP_DEFINE_GLOBAL: {
                const char *name = READ_STRING();
                Value v = popv(&vm);
                int found = 0;
                /* Redefinition reuses the existing slot: GET/SET_GLOBAL resolve
                 * the first name match, so appending a duplicate would leave
                 * the old slot shadowing the new value. */
                for (size_t i = 0; i < gcount; i++) if (globals[i].name && strcmp(globals[i].name, name) == 0) { globals[i].value = v; found = 1; break; }
                if (!found && gcount < 256) { globals[gcount].name = name; globals[gcount].value = v; globals[gcount].defined = 1; gcount++; }
                break;
            }
            case BC_OP_GET_GLOBAL: {
                const char *name = READ_STRING();
                int found = 0;
                for (size_t i = 0; i < gcount; i++) if (globals[i].name && strcmp(globals[i].name, name) == 0) {
                    push(&vm, globals[i].value);
                    /* quicken: rewrite this instruction to a direct slot access */
                    size_t off = (size_t)(vm.ip - vm.chunk->code) - 2;
                    vm.chunk->code[off] = BC_OP_GET_GLOBAL_SLOT;
                    vm.chunk->code[off + 1] = (uint8_t)i;
                    found = 1;
                    break;
                }
                if (!found) VM_FAIL("undefined global '%s'", name);
                break;
            }
            case BC_OP_SET_GLOBAL: {
                const char *name = READ_STRING();
                int found = 0;
                for (size_t i = 0; i < gcount; i++) if (globals[i].name && strcmp(globals[i].name, name) == 0) {
                    globals[i].value = peek(&vm, 0);
                    size_t off = (size_t)(vm.ip - vm.chunk->code) - 2;
                    vm.chunk->code[off] = BC_OP_SET_GLOBAL_SLOT;
                    vm.chunk->code[off + 1] = (uint8_t)i;
                    found = 1;
                    break;
                }
                if (!found) VM_FAIL("undefined global '%s'", name);
                break;
            }
            case BC_OP_GET_GLOBAL_SLOT: {
                uint8_t slot = READ_BYTE();
                if (slot >= gcount || !globals[slot].defined) VM_FAIL("bad global slot %u", slot);
                push(&vm, globals[slot].value);
                break;
            }
            case BC_OP_SET_GLOBAL_SLOT: {
                uint8_t slot = READ_BYTE();
                if (slot >= gcount || !globals[slot].defined) VM_FAIL("bad global slot %u", slot);
                globals[slot].value = peek(&vm, 0);
                break;
            }
            case BC_OP_ADD: {
                Value b = popv(&vm), a = popv(&vm);
                double da,db; int ia,ib;
                if (a.kind == VAL_STRING && b.kind == VAL_STRING) {
                    size_t la=strlen(a.as.string), lb=strlen(b.as.string);
                    char *s=(char*)malloc(la+lb+1); if(!s) VM_FAIL("out of memory"); memcpy(s,a.as.string,la); memcpy(s+la,b.as.string,lb); s[la+lb]=0;
                    push(&vm, (Value){.kind=VAL_STRING, .as.string=s});
                } else if (as_num(a,&da,&ia) && as_num(b,&db,&ib)) {
                    if (ia && ib) push(&vm, make_int_v((long long)da + (long long)db)); else push(&vm, make_float_v(da+db));
                } else { VM_FAIL("bad operands for +"); }
                break;
            }
            case BC_OP_SUB: case BC_OP_MUL: case BC_OP_DIV: case BC_OP_MOD:
            case BC_OP_LT: case BC_OP_LE: case BC_OP_GT: case BC_OP_GE: {
                Value b = popv(&vm), a = popv(&vm);
                /* int op int keeps integer semantics (C truncation), like the interpreter */
                if ((inst == BC_OP_DIV || inst == BC_OP_MOD) && a.kind == VAL_INT && b.kind == VAL_INT) {
                    if (b.as.integer == 0) VM_FAIL(inst == BC_OP_DIV ? "integer division by zero" : "integer modulo by zero");
                    push(&vm, make_int_v(inst == BC_OP_DIV ? a.as.integer / b.as.integer : a.as.integer % b.as.integer));
                    break;
                }
                double da,db; int ia,ib;
                if (!as_num(a,&da,&ia) || !as_num(b,&db,&ib)) { VM_FAIL("numeric operands required"); }
                if (inst==BC_OP_LT) push(&vm, make_bool_v(da<db));
                else if (inst==BC_OP_LE) push(&vm, make_bool_v(da<=db));
                else if (inst==BC_OP_GT) push(&vm, make_bool_v(da>db));
                else if (inst==BC_OP_GE) push(&vm, make_bool_v(da>=db));
                else if (inst==BC_OP_ADD) {}
                else if (inst==BC_OP_SUB) { if(ia&&ib) push(&vm, make_int_v((long long)da-(long long)db)); else push(&vm, make_float_v(da-db)); }
                else if (inst==BC_OP_MUL) { if(ia&&ib) push(&vm, make_int_v((long long)da*(long long)db)); else push(&vm, make_float_v(da*db)); }
                else if (inst==BC_OP_DIV) { if (db==0.0) VM_FAIL("floating-point division by zero"); push(&vm, make_float_v(da/db)); }
                else if (inst==BC_OP_MOD) { if (db==0.0) VM_FAIL("floating-point modulo by zero"); push(&vm, make_float_v(fmod(da,db))); }
                break;
            }
            case BC_OP_NEG: {
                Value a = popv(&vm);
                if (a.kind==VAL_INT) push(&vm, make_int_v(-a.as.integer));
                else if (a.kind==VAL_FLOAT) push(&vm, make_float_v(-a.as.number));
                else { VM_FAIL("bad operand for neg"); }
                break;
            }
            case BC_OP_NOT: push(&vm, make_bool_v(!truthy(popv(&vm)))); break;
            case BC_OP_BIT_NOT: {
                Value a = popv(&vm); double da; int ia;
                if (!as_num(a,&da,&ia)) { VM_FAIL("numeric operand required for ~"); }
                push(&vm, make_int_v(~(long long)da)); break;
            }
            case BC_OP_BIT_AND: case BC_OP_BIT_OR: case BC_OP_BIT_XOR: case BC_OP_SHL: case BC_OP_SHR: {
                Value b = popv(&vm), a = popv(&vm); double da,db; int ia,ib;
                if (!as_num(a,&da,&ia) || !as_num(b,&db,&ib)) { VM_FAIL("numeric operands required for bitwise op"); }
                long long va=(long long)da, vb=(long long)db;
                if (inst==BC_OP_BIT_AND) push(&vm, make_int_v(va & vb));
                else if (inst==BC_OP_BIT_OR) push(&vm, make_int_v(va | vb));
                else if (inst==BC_OP_BIT_XOR) push(&vm, make_int_v(va ^ vb));
                else if (inst==BC_OP_SHL) push(&vm, make_int_v(va << vb));
                else push(&vm, make_int_v(va >> vb));
                break;
            }
            case BC_OP_EQ: { Value b=popv(&vm), a=popv(&vm); push(&vm, make_bool_v(values_equal(a,b))); break; }
            case BC_OP_NE: { Value b=popv(&vm), a=popv(&vm); push(&vm, make_bool_v(!values_equal(a,b))); break; }
            case BC_OP_JUMP: { uint16_t off=READ_SHORT(); vm.ip += off; break; }
            case BC_OP_JUMP_IF_FALSE: { uint16_t off=READ_SHORT(); if (!truthy(peek(&vm,0))) vm.ip += off; break; }
            case BC_OP_LOOP: { uint16_t off=READ_SHORT(); vm.ip -= off; break; }
            case BC_OP_PRINT: { print_val(popv(&vm)); fflush(stdout); break; }
            case BC_OP_PRINTLN: { print_val(popv(&vm)); printf("\n"); fflush(stdout); break; }
            case BC_OP_DUP: { push(&vm, peek(&vm, 0)); break; }
            case BC_OP_JUMP_IF_NIL: { uint16_t off=READ_SHORT(); if (peek(&vm,0).kind == VAL_NIL) vm.ip += off; break; }
            case BC_OP_HALT: return VM_OK;
            case BC_OP_NOP: break;
            case BC_OP_CALL: {
                uint16_t entry = READ_SHORT();
                uint8_t argc = READ_BYTE();
                if (vm.frame_count >= FRAME_MAX) { VM_FAIL("call stack overflow"); }
                if ((size_t)argc > (size_t)(vm.sp - vm.stack)) { VM_FAIL("bad call args"); }
                vm.frames[vm.frame_count].return_ip = (size_t)(vm.ip - vm.chunk->code);
                vm.frames[vm.frame_count].base = (size_t)(vm.sp - vm.stack) - argc;
                vm.frames[vm.frame_count].hbase = vm.hcount;
                vm.frame_count++;
                vm.ip = vm.chunk->code + entry;
                break;
            }
            case BC_OP_RETURN: {
                Value result = popv(&vm);
                /* RETURN inside a try-with-finally (same frame): run the
                 * finally body first; FIN_DONE completes the return. */
                int captured = 0;
                for (int i = vm.hcount - 1; i >= 0; i--) {
                    Handler *h = &vm.handlers[i];
                    if (h->fin_ip == 0xFFFF) continue;
                    if (vm.pending && h->fin_ip == vm.pending_fin) continue; /* no re-entry */
                    if (h->frames != vm.frame_count) continue; /* same frame only */
                    vm.pending = 1;
                    vm.pending_val = result;
                    vm.pending_fin = h->fin_ip;
                    vm.sp = vm.stack + h->sp_base;
                    vm.ip = vm.chunk->code + h->fin_ip;
                    captured = 1;
                    break;
                }
                if (captured) break;
                vm.pending = 0;
                if (vm.frame_count <= 0) return VM_OK;
                Frame fr = vm.frames[--vm.frame_count];
                vm.hcount = fr.hbase;
                vm.sp = vm.stack + fr.base;
                push(&vm, result);
                vm.ip = vm.chunk->code + fr.return_ip;
                break;
            }
            case BC_OP_GET_LOCAL: {
                uint8_t slot = READ_BYTE();
                if (vm.frame_count <= 0) { VM_FAIL("local outside function"); }
                size_t pos = vm.frames[vm.frame_count - 1].base + slot;
                if (pos >= (size_t)(vm.sp - vm.stack)) { VM_FAIL("bad local slot"); }
                push(&vm, vm.stack[pos]);
                break;
            }
            case BC_OP_SET_LOCAL: {
                uint8_t slot = READ_BYTE();
                if (vm.frame_count <= 0) { VM_FAIL("local outside function"); }
                size_t pos = vm.frames[vm.frame_count - 1].base + slot;
                if (pos >= (size_t)(vm.sp - vm.stack)) { VM_FAIL("bad local slot"); }
                vm.stack[pos] = peek(&vm, 0);
                break;
            }
            case BC_OP_NEW_ARRAY: {
                uint16_t n = READ_SHORT();
                if ((size_t)n > (size_t)(vm.sp - vm.stack)) { VM_FAIL("bad array size"); }
                Array *arr = (Array *)malloc(sizeof(Array));
                if (!arr) { VM_FAIL("out of memory"); }
                arr->len = n; arr->cap = n;
                arr->items = (Value *)malloc((n ? n : 1) * sizeof(Value));
                if (!arr->items) { VM_FAIL("out of memory"); }
                for (uint16_t i = 0; i < n; i++) arr->items[i] = vm.sp[(int)i - (int)n];
                vm.sp -= n;
                Value v; v.kind = VAL_ARRAY; v.as.array = arr;
                push(&vm, v);
                break;
            }
            case BC_OP_GET_INDEX: {
                Value idx = popv(&vm), obj = popv(&vm);
                if (obj.kind == VAL_ARRAY) {
                    if (idx.kind != VAL_INT) { VM_FAIL("array index must be int, got %s", vkind(idx)); }
                    long long i = idx.as.integer;
                    long long len = (long long)obj.as.array->len;
                    if (i < 0) i = len + i; /* negative index from end */
                    if (i < 0 || i >= len) { VM_FAIL("array index %lld out of bounds (length %zu)", idx.as.integer, obj.as.array->len); }
                    push(&vm, obj.as.array->items[i]);
                } else if (obj.kind == VAL_STRING) {
                    if (idx.kind != VAL_INT) { VM_FAIL("string index must be int, got %s", vkind(idx)); }
                    long long i = idx.as.integer;
                    size_t n = strlen(obj.as.string ? obj.as.string : "");
                    if (i < 0) i = (long long)n + i;
                    if (i < 0 || (size_t)i >= n) { VM_FAIL("string index %lld out of bounds (length %zu)", idx.as.integer, n); }
                    char *buf = (char *)malloc(2);
                    if (!buf) { VM_FAIL("out of memory"); }
                    buf[0] = obj.as.string[i]; buf[1] = 0;
                    Value v; v.kind = VAL_STRING; v.as.string = buf;
                    push(&vm, v);
                } else { VM_FAIL("cannot index %s", vkind(obj)); }
                break;
            }
            case BC_OP_SET_INDEX: {
                Value val = popv(&vm), idx = popv(&vm), obj = popv(&vm);
                if (obj.kind != VAL_ARRAY) { VM_FAIL("cannot index-assign into %s", vkind(obj)); }
                if (idx.kind != VAL_INT) { VM_FAIL("array index must be int, got %s", vkind(idx)); }
                long long i = idx.as.integer;
                long long len = (long long)obj.as.array->len;
                if (i < 0) i = len + i;
                if (i < 0 || i >= len) { VM_FAIL("array index %lld out of bounds (length %zu)", idx.as.integer, obj.as.array->len); }
                obj.as.array->items[i] = val;
                push(&vm, val);
                break;
            }
            case BC_OP_LEN: {
                Value v = popv(&vm);
                if (v.kind == VAL_ARRAY) push(&vm, make_int_v((long long)v.as.array->len));
                else if (v.kind == VAL_STRING) push(&vm, make_int_v((long long)strlen(v.as.string ? v.as.string : "")));
                else { VM_FAIL("len() expects array or string"); }
                break;
            }
            case BC_OP_BUILTIN: {
                uint8_t id = READ_BYTE();
                uint8_t argc = READ_BYTE();
                if (vm_builtin(&vm, id, argc) != 0) {
                    if (g_vm_cur && vm_dispatch_msg(g_vm_cur, g_builtin_err)) continue;
                    if (g_vm_line > 0) fprintf(stderr, "VM error at line %d: %s\n", g_vm_line, g_builtin_err);
                    else fprintf(stderr, "VM error: %s\n", g_builtin_err);
                    return VM_RUNTIME_ERROR;
                }
                break;
            }
            case BC_OP_PUSH_HANDLER: {
                uint16_t catch_ip = READ_SHORT();
                uint8_t eslot = READ_BYTE();
                uint16_t fin_ip = READ_SHORT();
                if (vm.hcount >= 64) VM_FAIL("handler stack overflow");
                Handler *h = &vm.handlers[vm.hcount++];
                h->catch_ip = catch_ip;
                h->e_slot = eslot;
                h->fin_ip = fin_ip;
                h->sp_base = (size_t)(vm.sp - vm.stack);
                h->frames = vm.frame_count;
                h->fired = 0;
                break;
            }
            case BC_OP_THROW: {
                Value v = popv(&vm);
                Vsb b = {0};
                vsb_add(&b, "");
                vsb_add_value(&b, v, 0);
                const char *msg = b.buf ? b.buf : "";
                if (!vm_dispatch_msg(&vm, msg)) {
                    if (g_vm_line > 0) fprintf(stderr, "VM error at line %d: %s\n", g_vm_line, msg);
                    else fprintf(stderr, "VM error: %s\n", msg);
                    return VM_RUNTIME_ERROR;
                }
                free(b.buf);
                break;
            }
            case BC_OP_POP_HANDLER: {
                if (vm.hcount > 0) vm.hcount--;
                break;
            }
            case BC_OP_POP_HANDLERS: {
                uint8_t d = READ_BYTE();
                vm.hcount -= (int)d;
                if (vm.hcount < 0) vm.hcount = 0;
                vm.pending = 0; /* break/continue abandon a pending return */
                break;
            }
            case BC_OP_FIN_DONE: {
                if (vm.pending) {
                    if (vm.frame_count <= 0) return VM_OK;
                    Frame fr = vm.frames[--vm.frame_count];
                    vm.hcount = fr.hbase;
                    vm.sp = vm.stack + fr.base;
                    push(&vm, vm.pending_val);
                    vm.ip = vm.chunk->code + fr.return_ip;
                    vm.pending = 0;
                }
                break;
            }
            case BC_OP_EXIT_MAIN: {
                Value v = popv(&vm);
                g_vm_exit = (v.kind == VAL_INT) ? (int)v.as.integer : 0;
                break;
            }
            default: VM_FAIL("unknown opcode %d", inst);
        }
    vm_dispatched: ;
    }
#undef READ_BYTE
#undef READ_CONST
#undef READ_SHORT
#undef READ_STRING
}

int vm_exit_code(void) { return g_vm_exit; }
