#include "interp.h"

#include <ctype.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#include <shellapi.h>
#define PATH_SEP '\\'
#else
#include <unistd.h>
#define PATH_SEP '/'
#endif

#include "ast.h"
#include "pqc.h"
#include "net.h"
#include "ffi.h"
#include "proc.h"
#include "parser.h"
#include "value.h"

/* ============================================================
 * Globals
 * ============================================================ */

typedef struct Binding {
    char *name;
    Value value;
    TypeKind decl_type;
    int is_const;
    struct Binding *next;
} Binding;

typedef struct Env {
    Binding *head;
    struct Env *parent;
} Env;

typedef enum { SIG_NONE = 0, SIG_RETURN, SIG_BREAK, SIG_CONTINUE } Signal;

/* service registry for `provide` / `needs` (typed dependency injection) */
typedef struct { char *name; Value val; } Service;

/* Runtime state (isolated in one struct; foundation for per-runtime isolation) */
typedef struct AlphaRuntime {
    Arena *arena;
    Env *globals;
    Array *args;
    char *current_file;

    char **loaded_modules;
    size_t loaded_modules_count, loaded_modules_cap;
    char **loading_modules;
    size_t loading_modules_count, loading_modules_cap;
    char **import_sources;
    size_t import_sources_count, import_sources_cap;

    /* struct type registry (v0.1.248): name -> definition, idempotent */
    StructDef *struct_defs[64];
    int struct_def_count;

    /* exception handling: stack of jmp_bufs; innermost `try` catches */
#define ERR_STACK_MAX 256
    jmp_buf err_jmps[ERR_STACK_MAX];
    int err_top;             /* number of active frames; innermost = err_top-1 */
    char err_msg[512];
    int err_line;

    /* random state */
    int g_rand_seeded;
    char **g_cur_fails;
    size_t g_cur_fails_count;

    /* services */
    /* Forward-declared in static Service { char *name; Value val; } typedef below. */
    Service *g_services;
    size_t g_services_count, g_services_cap;
} AlphaRuntime;

static AlphaRuntime g_rt = {0};

/* Back-compat macros so existing code continues to work during migration. */
#define g_arena g_rt.arena
#define g_globals g_rt.globals
#define g_args g_rt.args
#define g_current_file g_rt.current_file
#define g_loaded_modules g_rt.loaded_modules
#define g_loaded_modules_count g_rt.loaded_modules_count
#define g_loaded_modules_cap g_rt.loaded_modules_cap
#define g_loading_modules g_rt.loading_modules
#define g_loading_modules_count g_rt.loading_modules_count
#define g_loading_modules_cap g_rt.loading_modules_cap
#define g_import_sources g_rt.import_sources
#define g_import_sources_count g_rt.import_sources_count
#define g_import_sources_cap g_rt.import_sources_cap
#define g_struct_defs g_rt.struct_defs
#define g_struct_def_count g_rt.struct_def_count
#define g_rand_seeded g_rt.g_rand_seeded
#define g_cur_fails g_rt.g_cur_fails
#define g_cur_fails_count g_rt.g_cur_fails_count
#define g_services g_rt.g_services
#define g_services_count g_rt.g_services_count
#define g_services_cap g_rt.g_services_cap
#define g_err_jmps g_rt.err_jmps
#define g_err_top g_rt.err_top
#define g_err_msg g_rt.err_msg
#define g_err_line g_rt.err_line

/* ============================================================
 * Small utilities
 * ============================================================ */

const char *value_kind_name(ValueKind k) {
    switch (k) {
        case VAL_NIL: return "nil";
        case VAL_BOOL: return "bool";
        case VAL_INT: return "int";
        case VAL_FLOAT: return "float";
        case VAL_STRING: return "string";
        case VAL_ARRAY: return "array";
        case VAL_FUNC: return "func";
        case VAL_STRUCT: return "struct";
        default: return "?";
    }
}

static Value make_nil(void) { Value v; v.kind = VAL_NIL; v.as.integer = 0; return v; }
static Value make_bool(int b) { Value v; v.kind = VAL_BOOL; v.as.boolean = b != 0; return v; }
static Value make_int(long long i) { Value v; v.kind = VAL_INT; v.as.integer = i; return v; }
static Value make_float(double d) { Value v; v.kind = VAL_FLOAT; v.as.number = d; return v; }
static Value make_string(char *s) { Value v; v.kind = VAL_STRING; v.as.string = s; return v; }

/* growable array helpers: amortized push, arena-backed */
static Array *array_new(size_t cap) {
    Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
    if (!cap) cap = 1;
    a->cap = cap; a->len = 0;
    a->items = (Value *)arena_alloc(g_arena, cap * sizeof(Value));
    return a;
}
static void array_push(Array *a, Value v) {
    if (a->len >= a->cap) {
        a->cap *= 2;
        Value *ni = (Value *)arena_alloc(g_arena, a->cap * sizeof(Value));
        memcpy(ni, a->items, a->len * sizeof(Value));
        a->items = ni;
    }
    a->items[a->len++] = v;
}

/* rand() is seeded from the clock on first use unless srand() was called
 * explicitly (deterministic tests/tests seed themselves). */
static void ensure_rand_seeded(void) {
    if (!g_rand_seeded) { srand((unsigned int)time(NULL)); g_rand_seeded = 1; }
}

/* hex digit value or -1 */
static int hex_digit(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

_Noreturn static void rt_error(int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_err_msg, sizeof(g_err_msg), fmt, ap);
    va_end(ap);
    g_err_line = line;
    /* longjmp to innermost handler (base at index 0 = interp_run) */
    longjmp(g_err_jmps[g_err_top > 0 ? g_err_top - 1 : 0], 1);
}

/* ---------- string builder ---------- */

typedef struct { char *buf; size_t len; size_t cap; } StrBuf;

static void sb_init(StrBuf *sb) { sb->buf = NULL; sb->len = 0; sb->cap = 0; }

static void sb_reserve(StrBuf *sb, size_t extra) {
    if (sb->len + extra + 1 <= sb->cap) return;
    size_t newcap = sb->cap ? sb->cap * 2 : 32;
    while (newcap < sb->len + extra + 1) newcap *= 2;
    char *nb = (char *)arena_alloc(g_arena, newcap);
    if (sb->buf) memcpy(nb, sb->buf, sb->len);
    sb->buf = nb;
    sb->cap = newcap;
}

static void sb_append_n(StrBuf *sb, const char *s, size_t n) {
    sb_reserve(sb, n);
    memcpy(sb->buf + sb->len, s, n);
    sb->len += n;
    sb->buf[sb->len] = '\0';
}

static void sb_append(StrBuf *sb, const char *s) { sb_append_n(sb, s, strlen(s)); }

static void sb_append_char(StrBuf *sb, char c) { sb_reserve(sb, 1); sb->buf[sb->len++] = c; sb->buf[sb->len] = '\0'; }

/* typed effects: the fails set of the function currently executing, used
 * to check "handled or propagated" at call sites (see EXPR_CALL). */

static int fails_subset(char **needle, size_t nn, char **hay, size_t nh) {
    for (size_t i = 0; i < nn; i++) {
        int found = 0;
        for (size_t j = 0; j < nh; j++) { if (strcmp(needle[i], hay[j]) == 0) { found = 1; break; } }
        if (!found) return 0;
    }
    return 1;
}

static char *fails_join(char **names, size_t n) {
    StrBuf sb; sb_init(&sb);
    for (size_t i = 0; i < n; i++) { if (i) sb_append(&sb, ", "); sb_append(&sb, names[i]); }
    return sb.buf ? sb.buf : arena_strdup(g_arena, "");
}

static void svc_register(const char *name, Value v) {
    for (size_t i = 0; i < g_services_count; i++) {
        if (strcmp(g_services[i].name, name) == 0) { g_services[i].val = v; return; }
    }
    if (g_services_count >= g_services_cap) {
        g_services_cap = g_services_cap ? g_services_cap * 2 : 4;
        g_services = (Service *)realloc(g_services, g_services_cap * sizeof(Service));
    }
    g_services[g_services_count].name = arena_strdup(g_arena, name);
    g_services[g_services_count].val = v;
    g_services_count++;
}

static Value *svc_find(const char *name) {
    for (size_t i = 0; i < g_services_count; i++) {
        if (strcmp(g_services[i].name, name) == 0) return &g_services[i].val;
    }
    return NULL;
}

/* ---------- value -> JSON ---------- */
static void json_to_sb(StrBuf *sb, Value v);
static void json_to_sb(StrBuf *sb, Value v) {
    char tmp[64];
    switch (v.kind) {
        case VAL_NIL: sb_append(sb, "null"); break;
        case VAL_BOOL: sb_append(sb, v.as.boolean ? "true" : "false"); break;
        case VAL_INT: snprintf(tmp, sizeof(tmp), "%lld", v.as.integer); sb_append(sb, tmp); break;
        case VAL_FLOAT:
            if (isnan(v.as.number) || isinf(v.as.number)) sb_append(sb, "null");
            else { snprintf(tmp, sizeof(tmp), "%g", v.as.number); sb_append(sb, tmp); }
            break;
        case VAL_STRING: {
            sb_append_char(sb, '"');
            for (const unsigned char *p = (const unsigned char *)v.as.string; *p; p++) {
                unsigned char ch = *p;
                switch (ch) {
                    case '"': sb_append(sb, "\\\""); break;
                    case '\\': sb_append(sb, "\\\\"); break;
                    case '\n': sb_append(sb, "\\n"); break;
                    case '\r': sb_append(sb, "\\r"); break;
                    case '\t': sb_append(sb, "\\t"); break;
                    case '\b': sb_append(sb, "\\b"); break;
                    case '\f': sb_append(sb, "\\f"); break;
                    default:
                        if (ch < 0x20) { snprintf(tmp, sizeof(tmp), "\\u%04x", ch); sb_append(sb, tmp); }
                        else sb_append_char(sb, (char)ch);
                }
            }
            sb_append_char(sb, '"');
            break;
        }
        case VAL_ARRAY:
            sb_append_char(sb, '[');
            for (size_t i = 0; i < v.as.array->len; i++) { if (i) sb_append_char(sb, ','); json_to_sb(sb, v.as.array->items[i]); }
            sb_append_char(sb, ']');
            break;
        case VAL_STRUCT: {
            StructDef *d = v.as.strct->def;
            sb_append_char(sb, '{');
            for (size_t i = 0; i < d->count; i++) {
                if (i) sb_append_char(sb, ',');
                sb_append_char(sb, '"'); sb_append(sb, d->field_names[i]); sb_append_char(sb, '"');
                sb_append_char(sb, ':');
                json_to_sb(sb, v.as.strct->fields[i]);
            }
            sb_append_char(sb, '}');
            break;
        }
        case VAL_FUNC: sb_append(sb, "null"); break;
    }
}

/* ---------- value -> string ---------- */

static void value_to_sb(StrBuf *sb, Value v, int quote_strings) {
    char tmp[64];
    switch (v.kind) {
        case VAL_NIL: sb_append(sb, "nil"); break;
        case VAL_BOOL: sb_append(sb, v.as.boolean ? "true" : "false"); break;
        case VAL_INT:
            snprintf(tmp, sizeof(tmp), "%lld", v.as.integer);
            sb_append(sb, tmp);
            break;
        case VAL_FLOAT:
            snprintf(tmp, sizeof(tmp), "%g", v.as.number);
            sb_append(sb, tmp);
            break;
        case VAL_STRING:
            if (quote_strings) sb_append_char(sb, '"');
            sb_append(sb, v.as.string);
            if (quote_strings) sb_append_char(sb, '"');
            break;
        case VAL_ARRAY: {
            sb_append_char(sb, '[');
            for (size_t i = 0; i < v.as.array->len; i++) {
                if (i) sb_append(sb, ", ");
                value_to_sb(sb, v.as.array->items[i], 1);
            }
            sb_append_char(sb, ']');
            break;
        }
        case VAL_STRUCT: {
            StructDef *d = v.as.strct->def;
            sb_append(sb, d->name);
            sb_append_char(sb, '{');
            for (size_t i = 0; i < d->count; i++) {
                if (i) sb_append(sb, ", ");
                sb_append(sb, d->field_names[i]);
                sb_append(sb, ": ");
                value_to_sb(sb, v.as.strct->fields[i], 1);
            }
            sb_append_char(sb, '}');
            break;
        }
        case VAL_FUNC:
            snprintf(tmp, sizeof(tmp), "<func %s>", v.as.func->name ? v.as.func->name : "?");
            sb_append(sb, tmp);
            break;
    }
}

static char *value_to_string(Value v, int quote_strings) {
    StrBuf sb; sb_init(&sb);
    value_to_sb(&sb, v, quote_strings);
    if (!sb.buf) return arena_strdup(g_arena, "");
    return sb.buf;
}

/* ---------- truthiness ---------- */

static int value_truthy(Value v) {
    switch (v.kind) {
        case VAL_NIL: return 0;
        case VAL_BOOL: return v.as.boolean;
        case VAL_INT: return v.as.integer != 0;
        case VAL_FLOAT: return v.as.number != 0.0;
        case VAL_STRING: return v.as.string[0] != '\0';
        case VAL_ARRAY: return v.as.array->len != 0;
        case VAL_FUNC: return 1;
        case VAL_STRUCT: return 1;
        default: return 0;
    }
}

static int is_numeric(Value v) { return v.kind == VAL_INT || v.kind == VAL_FLOAT; }

static double as_double(Value v) {
    return v.kind == VAL_INT ? (double)v.as.integer : v.as.number;
}

/* ---------- equality ---------- */

static int value_equals(Value a, Value b) {
    if (is_numeric(a) && is_numeric(b)) {
        if (a.kind == VAL_INT && b.kind == VAL_INT) return a.as.integer == b.as.integer;
        return as_double(a) == as_double(b);
    }
    if (a.kind != b.kind) return 0;
    switch (a.kind) {
        case VAL_NIL: return 1;
        case VAL_BOOL: return a.as.boolean == b.as.boolean;
        case VAL_STRING: return strcmp(a.as.string, b.as.string) == 0;
        case VAL_FUNC: return a.as.func == b.as.func;
        case VAL_ARRAY: {
            if (a.as.array == b.as.array) return 1;
            if (a.as.array->len != b.as.array->len) return 0;
            for (size_t i = 0; i < a.as.array->len; i++)
                if (!value_equals(a.as.array->items[i], b.as.array->items[i])) return 0;
            return 1;
        }
        case VAL_STRUCT: {
            if (a.as.strct == b.as.strct) return 1;
            if (a.as.strct->def != b.as.strct->def) return 0;
            for (size_t i = 0; i < a.as.strct->def->count; i++)
                if (!value_equals(a.as.strct->fields[i], b.as.strct->fields[i])) return 0;
            return 1;
        }
        default: return 0;
    }
}

/* ============================================================
 * Environments
 * ============================================================ */

static Env *env_new(Env *parent) {
    Env *e = (Env *)arena_alloc_zero(g_arena, sizeof(Env));
    e->parent = parent;
    return e;
}

static Binding *env_find_binding(Env *e, const char *name) {
    for (Env *cur = e; cur; cur = cur->parent) {
        for (Binding *b = cur->head; b; b = b->next) {
            if (strcmp(b->name, name) == 0) return b;
        }
    }
    return NULL;
}

static Value *env_get(Env *e, const char *name) {
    Binding *b = env_find_binding(e, name);
    return b ? &b->value : NULL;
}

static Binding *env_define(Env *e, const char *name, Value v, TypeKind type, int is_const) {
    Binding *b = (Binding *)arena_alloc_zero(g_arena, sizeof(Binding));
    b->name = arena_strdup(g_arena, name);
    b->value = v;
    b->decl_type = type;
    b->is_const = is_const;
    b->next = e->head;
    e->head = b;
    return b;
}

/* ============================================================
 * Type checking (shallow)
 * ============================================================ */

/* Validate + possibly coerce. Returns value to store. */
static Value coerce_to_type(TypeKind declared, Value v, const char *what, int line) {
    switch (declared) {
        case TYPE_ANY:
            return v;
        case TYPE_INT:
            if (v.kind == VAL_INT) return v;
            rt_error(line, "%s: expected int, got %s", what, value_kind_name(v.kind));
        case TYPE_FLOAT:
            if (v.kind == VAL_FLOAT) return v;
            if (v.kind == VAL_INT) return make_float((double)v.as.integer);
            rt_error(line, "%s: expected float, got %s", what, value_kind_name(v.kind));
        case TYPE_BOOL:
            if (v.kind == VAL_BOOL) return v;
            rt_error(line, "%s: expected bool, got %s", what, value_kind_name(v.kind));
        case TYPE_STRING:
            if (v.kind == VAL_STRING) return v;
            rt_error(line, "%s: expected string, got %s", what, value_kind_name(v.kind));
        case TYPE_ARRAY:
            if (v.kind == VAL_ARRAY) return v;
            rt_error(line, "%s: expected array, got %s", what, value_kind_name(v.kind));
        case TYPE_STRUCT:
            if (v.kind == VAL_STRUCT) return v; /* loose: any struct (v0.1.248) */
            rt_error(line, "%s: expected struct, got %s", what, value_kind_name(v.kind));
        case TYPE_FUNC:
            if (v.kind == VAL_FUNC || v.kind == VAL_NIL) return v;
            rt_error(line, "%s: expected func, got %s", what, value_kind_name(v.kind));
        case TYPE_INFER:
            return v;
        case TYPE_VOID:
            rt_error(line, "%s: void cannot hold a value", what);
        default:
            return v;
    }
    return v; /* unreachable; rt_error does not return */
}

/* ============================================================
 * Forward decls
 * ============================================================ */

static Value eval(Env *env, Expr *e);
static Signal exec_stmt(Env *env, Stmt *s, Value *ret);
static Value call_func(Func *fn, Value *args, size_t nargs, int line);
static Value default_for_type(TypeKind t);
static StructDef *struct_def_find(const char *name);
static StructDef *struct_def_register(const Stmt *s);
static int struct_field_index(const StructDef *d, const char *name);
static char *join2_names(const char *a, const char *b);
static Value make_struct(StructDef *d);
static const char *type_name_of(Value v);
static int is_declare(Stmt *s);
static void hoist_declares(Env *env, Program *prog);
static TypeKind infer_decl_type(Value v);
static void args_push(Value **args, size_t *argc, size_t *cap, Value v);
static void args_push_spread(Value **args, size_t *argc, size_t *cap, Value sv, int line);

/* ============================================================
 * Builtins
 * ============================================================ */

typedef enum {
    B_PRINT, B_PRINTLN, B_EPRINT, B_EPRINTLN, B_FORMAT,
    B_LEN, B_TYPE,
    B_TO_STRING, B_TO_INT, B_TO_FLOAT, B_TO_BOOL,
    B_PUSH, B_POP, B_SHIFT, B_UNSHIFT, B_RANGE,
    B_SUBSTRING, B_CONTAINS, B_SPLIT, B_JOIN, B_TRIM, B_UPPER, B_LOWER, B_REPLACE,
    B_LINES, B_WORDS, B_SPLIT_ONCE, B_REPLACE_ONCE, B_TITLE, B_TO_HEX, B_TO_BIN, B_TO_OCT, B_FROM_HEX,
    B_TO_BASE, B_FROM_BASE, B_TO_JSON, B_FROM_JSON, B_TO_JSON_OBJECT, B_LOOKUP, B_HAS_KEY, B_KEYS, B_VALUES,
    B_FLATTEN_DEEP, B_CLONE, B_NTH, B_GET, B_COALESCE, B_IS_EMPTY, B_IS_BLANK,
    B_TRIM_LEFT, B_TRIM_RIGHT, B_CAPITALIZE, B_IS_EVEN, B_IS_ODD,
    B_STARTS_WITH, B_ENDS_WITH, B_INDEX_OF, B_REPEAT,
    B_REVERSE, B_SLICE, B_INCLUDES, B_SORT,
    B_CONCAT, B_SUM, B_IS_NULL, B_TAKE, B_DROP, B_SHUFFLE, B_PICK, B_CHUNK,
    B_ZIP, B_ENUMERATE, B_FREQUENCIES, B_MAP, B_FILTER, B_REDUCE, B_APPLY,
    B_FIND, B_FIND_INDEX, B_ANY, B_ALL, B_NONE, B_COUNT_IF, B_FOR_EACH, B_IDENTITY,
    B_REJECT, B_PARTITION, B_FLAT_MAP, B_SORT_BY, B_TAKE_WHILE, B_DROP_WHILE, B_MIN_BY, B_MAX_BY,
    B_GROUP_BY, B_COUNT_BY, B_PAIRWISE, B_SCAN, B_ROTATE, B_SWAP, B_INTERLEAVE, B_WINDOW,
    B_COMPACT, B_CARTESIAN, B_TRANSPOSE, B_UPDATE, B_SET, B_REMOVE_VALUE,
    B_IS_INT, B_IS_FLOAT, B_IS_BOOL, B_IS_STRING, B_IS_ARRAY, B_IS_FUNC, B_IS_STRUCT,
    B_COUNT_ELEM, B_UNIQUE, B_PRODUCT, B_AVERAGE, B_MEDIAN, B_TO_FIXED, B_VARIANCE, B_STDEV, B_MODE,
    B_SAMPLE_VARIANCE, B_SAMPLE_STDEV, B_PERCENTILE, B_IQR, B_ZSCORE, B_NORMALIZE,
    B_FIRST, B_LAST, B_INSERT, B_REMOVE,
    B_ORD, B_CHR, B_PAD_LEFT, B_PAD_RIGHT, B_FLATTEN,
    B_SIGN, B_GCD, B_LCM, B_TRUNC, B_RAND, B_RAND_INT, B_SRAND, B_NOW,
    B_IS_ALPHA, B_IS_DIGIT, B_IS_SPACE, B_IS_ALNUM,
    B_IS_UPPER, B_IS_LOWER,
    B_CHARS, B_IS_NUMERIC, B_LAST_INDEX_OF, B_SWAPCASE, B_IS_POSITIVE, B_IS_NEGATIVE, B_IS_ZERO, B_IS_NUMBER,
    B_ABS, B_MIN, B_MAX, B_CLAMP, B_LERP, B_SQRT, B_POW, B_FLOOR, B_CEIL, B_ROUND,
    B_ISQRT, B_CBRT, B_HYPOT, B_FMOD, B_EXP, B_LOG, B_LOG2, B_LOG10,
    B_SIN, B_COS, B_TAN, B_ASIN, B_ACOS, B_ATAN, B_ATAN2, B_SINH, B_COSH, B_TANH,
    B_EFFECTS,
    B_ASSERT, B_ASSERT_EQ, B_PANIC,
    B_READ_LINE, B_EXIT, B_ARGS, B_READ_FILE, B_WRITE_FILE, B_APPEND_FILE, B_FILE_EXISTS, B_READ_LINES, B_GETENV,
    B_WIN32_MSGBOX, B_WIN32_SHELL_OPEN, B_CWD,
    B_SHA3_256, B_SHA3_512, B_SHAKE256,
    B_TCP_CONNECT, B_TCP_LISTEN, B_TCP_ACCEPT, B_TCP_SEND, B_TCP_RECV, B_TCP_CLOSE,
    B_UDP_SOCKET, B_UDP_BIND, B_UDP_SENDTO, B_UDP_RECVFROM, B_DNS_RESOLVE,
    B_SLEEP_MS, B_CLOCK_MS,
    B_C_OPEN, B_C_CLOSE, B_C_SYM, B_C_CALL_INT, B_C_CALL_DOUBLE, B_C_CALL_STRING, B_C_DLERROR, B_C_CALL,
    B_ENV,
    B_PROC_RUN, B_PROC_SPAWN, B_PROC_WAIT, B_PROC_POLL,
    B_COUNT
} BuiltinId;

typedef struct { const char *name; int id; int arity; } BuiltinDef;

static const BuiltinDef BUILTINS[] = {
    {"print", B_PRINT, -1},
    {"println", B_PRINTLN, -1},
    {"puts", B_PRINTLN, -1},
    {"echo", B_PRINTLN, -1},
    {"format", B_FORMAT, -1},
    {"eprint", B_EPRINT, -1},
    {"eprintln", B_EPRINTLN, -1},
    {"warn", B_EPRINTLN, -1},
    {"len", B_LEN, 1},
    {"size", B_LEN, 1},
    {"strlen", B_LEN, 1},
    {"type", B_TYPE, 1},
    {"typeof", B_TYPE, 1},
    {"to_string", B_TO_STRING, 1},
    {"str", B_TO_STRING, 1},
    {"to_str", B_TO_STRING, 1},
    {"stringify", B_TO_STRING, 1},
    {"to_int", B_TO_INT, 1},
    {"integer", B_TO_INT, 1},
    {"parse_int", B_TO_INT, 1},
    {"to_float", B_TO_FLOAT, 1},
    {"number", B_TO_FLOAT, 1},
    {"parse_float", B_TO_FLOAT, 1},
    {"to_bool", B_TO_BOOL, 1},
    {"boolean", B_TO_BOOL, 1},
    {"parse_bool", B_TO_BOOL, 1},
    {"push", B_PUSH, -1},
    {"append", B_PUSH, -1},
    {"pop", B_POP, 1},
    {"shift", B_SHIFT, 1},
    {"unshift", B_UNSHIFT, -1},
    {"concat", B_CONCAT, 2},
    {"first", B_FIRST, 1},
    {"head", B_FIRST, 1},
    {"ord", B_ORD, 1},
    {"ascii", B_ORD, 1},
    {"chr", B_CHR, 1},
    {"pad_left", B_PAD_LEFT, 3},
    {"pad_right", B_PAD_RIGHT, 3},
    {"flatten", B_FLATTEN, 1},
    {"flatten_deep", B_FLATTEN_DEEP, 1},
    {"clone", B_CLONE, 1},
    {"nth", B_NTH, 2},
    {"get", B_GET, 3},
    {"coalesce", B_COALESCE, -1},
    {"is_empty", B_IS_EMPTY, 1},
    {"empty", B_IS_EMPTY, 1},
    {"is_blank", B_IS_BLANK, 1},
    {"take", B_TAKE, 2},
    {"drop", B_DROP, 2},
    {"shuffle", B_SHUFFLE, 1},
    {"pick", B_PICK, 1},
    {"chunk", B_CHUNK, 2},
    {"zip", B_ZIP, 2},
    {"enumerate", B_ENUMERATE, 1},
    {"frequencies", B_FREQUENCIES, 1},
    {"map", B_MAP, 2},
    {"filter", B_FILTER, 2},
    {"reduce", B_REDUCE, 3},
    {"apply", B_APPLY, 2},
    {"find", B_FIND, 2},
    {"find_index", B_FIND_INDEX, 2},
    {"any", B_ANY, 2},
    {"some", B_ANY, 2},
    {"all", B_ALL, 2},
    {"every", B_ALL, 2},
    {"none", B_NONE, 2},
    {"count_if", B_COUNT_IF, 2},
    {"for_each", B_FOR_EACH, 2},
    {"identity", B_IDENTITY, 1},
    {"reject", B_REJECT, 2},
    {"partition", B_PARTITION, 2},
    {"flat_map", B_FLAT_MAP, 2},
    {"sort_by", B_SORT_BY, 2},
    {"take_while", B_TAKE_WHILE, 2},
    {"drop_while", B_DROP_WHILE, 2},
    {"min_by", B_MIN_BY, 2},
    {"max_by", B_MAX_BY, 2},
    {"group_by", B_GROUP_BY, 2},
    {"count_by", B_COUNT_BY, 2},
    {"pairwise", B_PAIRWISE, 1},
    {"scan", B_SCAN, 3},
    {"rotate", B_ROTATE, 2},
    {"swap", B_SWAP, 3},
    {"interleave", B_INTERLEAVE, 2},
    {"window", B_WINDOW, 2},
    {"compact", B_COMPACT, 1},
    {"cartesian", B_CARTESIAN, 2},
    {"transpose", B_TRANSPOSE, 1},
    {"update", B_UPDATE, 3},
    {"set", B_SET, 3},
    {"remove_value", B_REMOVE_VALUE, 2},
    {"last", B_LAST, 1},
    {"insert", B_INSERT, 3},
    {"remove", B_REMOVE, 2},
    {"remove_at", B_REMOVE, 2},
    {"sum", B_SUM, 1},
    {"is_null", B_IS_NULL, 1},
    {"is_nil", B_IS_NULL, 1},
    {"is_none", B_IS_NULL, 1},
    {"is_int", B_IS_INT, 1},
    {"is_integer", B_IS_INT, 1},
    {"is_float", B_IS_FLOAT, 1},
    {"is_number", B_IS_NUMBER, 1},
    {"is_num", B_IS_NUMBER, 1},
    {"is_bool", B_IS_BOOL, 1},
    {"is_boolean", B_IS_BOOL, 1},
    {"is_string", B_IS_STRING, 1},
    {"is_str", B_IS_STRING, 1},
    {"is_array", B_IS_ARRAY, 1},
    {"is_list", B_IS_ARRAY, 1},
    {"is_func", B_IS_FUNC, 1},
    {"is_function", B_IS_FUNC, 1},
    {"is_struct", B_IS_STRUCT, 1},
    {"is_alpha", B_IS_ALPHA, 1},
    {"is_digit", B_IS_DIGIT, 1},
    {"is_space", B_IS_SPACE, 1},
    {"is_alnum", B_IS_ALNUM, 1},
    {"is_upper", B_IS_UPPER, 1},
    {"is_lower", B_IS_LOWER, 1},
    {"chars", B_CHARS, 1},
    {"is_numeric", B_IS_NUMERIC, 1},
    {"count", B_COUNT_ELEM, 2},
    {"unique", B_UNIQUE, 1},
    {"uniq", B_UNIQUE, 1},
    {"product", B_PRODUCT, 1},
    {"average", B_AVERAGE, 1},
    {"avg", B_AVERAGE, 1},
    {"median", B_MEDIAN, 1},
    {"variance", B_VARIANCE, 1},
    {"stdev", B_STDEV, 1},
    {"mode", B_MODE, 1},
    {"sample_variance", B_SAMPLE_VARIANCE, 1},
    {"sample_stdev", B_SAMPLE_STDEV, 1},
    {"percentile", B_PERCENTILE, 2},
    {"iqr", B_IQR, 1},
    {"zscore", B_ZSCORE, 1},
    {"normalize", B_NORMALIZE, 1},
    {"range", B_RANGE, -1},
    {"substring", B_SUBSTRING, 3},
    {"substr", B_SUBSTRING, 3},
    {"contains", B_CONTAINS, 2},
    {"has", B_CONTAINS, 2},
    {"split", B_SPLIT, 2},
    {"join", B_JOIN, 2},
    {"trim", B_TRIM, 1},
    {"strip", B_TRIM, 1},
    {"trim_left", B_TRIM_LEFT, 1},
    {"ltrim", B_TRIM_LEFT, 1},
    {"lstrip", B_TRIM_LEFT, 1},
    {"capitalize", B_CAPITALIZE, 1},
    {"title", B_TITLE, 1},
    {"to_hex", B_TO_HEX, 1},
    {"to_bin", B_TO_BIN, 1},
    {"to_oct", B_TO_OCT, 1},
    {"from_hex", B_FROM_HEX, 1},
    {"hex", B_TO_HEX, 1},
    {"bin", B_TO_BIN, 1},
    {"oct", B_TO_OCT, 1},
    {"unhex", B_FROM_HEX, 1},
    {"to_base", B_TO_BASE, 2},
    {"from_base", B_FROM_BASE, 2},
    {"to_json", B_TO_JSON, 1},
    {"from_json", B_FROM_JSON, 1},
    {"to_json_object", B_TO_JSON_OBJECT, 1},
    {"lookup", B_LOOKUP, 2},
    {"has_key", B_HAS_KEY, 2},
    {"contains_key", B_HAS_KEY, 2},
    {"keys", B_KEYS, 1},
    {"values", B_VALUES, 1},
    {"is_even", B_IS_EVEN, 1},
    {"is_odd", B_IS_ODD, 1},
    {"is_positive", B_IS_POSITIVE, 1},
    {"is_negative", B_IS_NEGATIVE, 1},
    {"is_zero", B_IS_ZERO, 1},
    {"trim_right", B_TRIM_RIGHT, 1},
    {"rtrim", B_TRIM_RIGHT, 1},
    {"rstrip", B_TRIM_RIGHT, 1},
    {"upper", B_UPPER, 1},
    {"uppercase", B_UPPER, 1},
    {"to_upper", B_UPPER, 1},
    {"swapcase", B_SWAPCASE, 1},
    {"lower", B_LOWER, 1},
    {"lowercase", B_LOWER, 1},
    {"to_lower", B_LOWER, 1},
    {"replace", B_REPLACE, 3},
    {"lines", B_LINES, 1},
    {"words", B_WORDS, 1},
    {"split_once", B_SPLIT_ONCE, 2},
    {"replace_once", B_REPLACE_ONCE, 3},
    {"starts_with", B_STARTS_WITH, 2},
    {"startswith", B_STARTS_WITH, 2},
    {"ends_with", B_ENDS_WITH, 2},
    {"endswith", B_ENDS_WITH, 2},
    {"index_of", B_INDEX_OF, 2},
    {"index", B_INDEX_OF, 2},
    {"last_index_of", B_LAST_INDEX_OF, 2},
    {"rfind", B_LAST_INDEX_OF, 2},
    {"repeat", B_REPEAT, 2},
    {"reverse", B_REVERSE, 1},
    {"reversed", B_REVERSE, 1},
    {"slice", B_SLICE, 3},
    {"includes", B_INCLUDES, 2},
    {"sort", B_SORT, 1},
    {"sorted", B_SORT, 1},
    {"abs", B_ABS, 1},
    {"min", B_MIN, -1},
    {"max", B_MAX, -1},
    {"clamp", B_CLAMP, 3},
    {"lerp", B_LERP, 3},
    {"sqrt", B_SQRT, 1},
    {"pow", B_POW, 2},
    {"floor", B_FLOOR, 1},
    {"ceil", B_CEIL, 1},
    {"round", B_ROUND, -1},
    {"to_fixed", B_TO_FIXED, 2},
    {"rand", B_RAND, 0},
    {"rand_int", B_RAND_INT, 2},
    {"randint", B_RAND_INT, 2},
    {"srand", B_SRAND, 1},
    {"now", B_NOW, 0},
    {"trunc", B_TRUNC, 1},
    {"sign", B_SIGN, 1},
    {"gcd", B_GCD, 2},
    {"lcm", B_LCM, 2},
    {"isqrt", B_ISQRT, 1},
    {"cbrt", B_CBRT, 1},
    {"hypot", B_HYPOT, 2},
    {"fmod", B_FMOD, 2},
    {"exp", B_EXP, 1},
    {"log", B_LOG, 1},
    {"log2", B_LOG2, 1},
    {"log10", B_LOG10, 1},
    {"sin", B_SIN, 1},
    {"cos", B_COS, 1},
    {"tan", B_TAN, 1},
    {"asin", B_ASIN, 1},
    {"acos", B_ACOS, 1},
    {"atan", B_ATAN, 1},
    {"atan2", B_ATAN2, 2},
    {"sinh", B_SINH, 1},
    {"cosh", B_COSH, 1},
    {"tanh", B_TANH, 1},
    {"effects", B_EFFECTS, 1},
    {"assert", B_ASSERT, -1},
    {"panic", B_PANIC, 1},
    {"assert_eq", B_ASSERT_EQ, 2},
    {"read_line", B_READ_LINE, 0},
    {"read_file", B_READ_FILE, 1},
    {"write_file", B_WRITE_FILE, 2},
    {"append_file", B_APPEND_FILE, 2},
    {"file_exists", B_FILE_EXISTS, 1},
    {"read_lines", B_READ_LINES, 1},
    {"getenv", B_GETENV, 1},
    {"get_env", B_GETENV, 1},
    {"cwd", B_CWD, 0},
    {"win32_msgbox", B_WIN32_MSGBOX, 2},
    {"win32_shell_open", B_WIN32_SHELL_OPEN, 1},
    {"exit", B_EXIT, 1},
    {"args", B_ARGS, 0},
    {"sha3_256", B_SHA3_256, 1},
    {"sha3_512", B_SHA3_512, 1},
    {"shake256", B_SHAKE256, 2},
    {"tcp_connect", B_TCP_CONNECT, 3},
    {"tcp_listen", B_TCP_LISTEN, 3},
    {"tcp_accept", B_TCP_ACCEPT, 1},
    {"tcp_send", B_TCP_SEND, 2},
    {"tcp_recv", B_TCP_RECV, 2},
    {"tcp_close", B_TCP_CLOSE, 1},
    {"udp_socket", B_UDP_SOCKET, 0},
    {"udp_bind", B_UDP_BIND, 3},
    {"udp_sendto", B_UDP_SENDTO, 4},
    {"udp_recvfrom", B_UDP_RECVFROM, 2},
    {"dns_resolve", B_DNS_RESOLVE, 1},
    {"sleep_ms", B_SLEEP_MS, 1},
    {"clock_ms", B_CLOCK_MS, 0},
    {"c_open", B_C_OPEN, 1},
    {"c_close", B_C_CLOSE, 1},
    {"c_sym", B_C_SYM, 2},
    {"c_call_int", B_C_CALL_INT, -1},
    {"c_call_double", B_C_CALL_DOUBLE, -1},
    {"c_call_string", B_C_CALL_STRING, 2},
    {"c_dlerror", B_C_DLERROR, 0},
    {"c_call", B_C_CALL, -1},
    {"env", B_ENV, 1},
    {"proc_run", B_PROC_RUN, 1},
    {"proc_spawn", B_PROC_SPAWN, 1},
    {"proc_wait", B_PROC_WAIT, 1},
    {"proc_poll", B_PROC_POLL, 1},
    {NULL, 0, 0}
};

static void check_arity(const char *name, int want, size_t got, int line) {
    if (want >= 0 && (int)got != want)
        rt_error(line, "%s expects %d argument(s), got %zu", name, want, got);
}

static Value require_string(const char *name, Value v, int line) {
    if (v.kind != VAL_STRING) rt_error(line, "%s expects a string, got %s", name, value_kind_name(v.kind));
    return v;
}

static Value require_array(const char *name, Value v, int line) {
    if (v.kind != VAL_ARRAY) rt_error(line, "%s expects an array, got %s", name, value_kind_name(v.kind));
    return v;
}

static char *arena_string_of(Value v) { return value_to_string(v, 0); }

/* parse a string into a long long; error on garbage */
static long long parse_int_strict(const char *s, int line) {
    while (isspace((unsigned char)*s)) s++;
    if (*s == '\0') rt_error(line, "to_int: empty string");
    char *end = NULL;
    long long r = strtoll(s, &end, 10);
    if (end == s) rt_error(line, "to_int: cannot parse integer from \"%s\"", s);
    while (end && isspace((unsigned char)*end)) end++;
    if (end && *end != '\0') rt_error(line, "to_int: trailing characters in \"%s\"", s);
    return r;
}

/* ---------- JSON parser ---------- */
typedef struct { const char *p; int line; } JParser;

static Value json_parse_value(JParser *j);

static void json_ws(JParser *j) { while (*j->p==' '||*j->p=='\t'||*j->p=='\n'||*j->p=='\r') j->p++; }

_Noreturn static void json_err(JParser *j, const char *msg) { rt_error(j->line, "from_json: %s", msg); }

static int json_hex4(JParser *j, int *out) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        int c = (unsigned char)j->p[i]; int hv;
        if (c>='0'&&c<='9') hv=c-'0'; else if (c>='a'&&c<='f') hv=c-'a'+10; else if (c>='A'&&c<='F') hv=c-'A'+10; else return 0;
        v = v*16 + hv;
    }
    j->p += 4; *out = v; return 1;
}

static void json_utf8(StrBuf *sb, unsigned cp) {
    if (cp < 0x80) sb_append_char(sb, (char)cp);
    else if (cp < 0x800) { sb_append_char(sb, (char)(0xC0|(cp>>6))); sb_append_char(sb, (char)(0x80|(cp&0x3F))); }
    else { sb_append_char(sb, (char)(0xE0|(cp>>12))); sb_append_char(sb, (char)(0x80|((cp>>6)&0x3F))); sb_append_char(sb, (char)(0x80|(cp&0x3F))); }
}

static Value json_parse_string(JParser *j) {
    /* assumes *j->p == '"' */
    j->p++;
    StrBuf sb; sb_init(&sb);
    while (*j->p && *j->p != '"') {
        unsigned char ch = (unsigned char)*j->p;
        if (ch == '\\') {
            j->p++;
            switch (*j->p) {
                case '"': sb_append_char(&sb, '"'); break;
                case '\\': sb_append_char(&sb, '\\'); break;
                case '/': sb_append_char(&sb, '/'); break;
                case 'n': sb_append_char(&sb, '\n'); break;
                case 'r': sb_append_char(&sb, '\r'); break;
                case 't': sb_append_char(&sb, '\t'); break;
                case 'b': sb_append_char(&sb, '\b'); break;
                case 'f': sb_append_char(&sb, '\f'); break;
                case 'u': { int cp; j->p++; if (!json_hex4(j, &cp)) json_err(j, "invalid \\u escape"); json_utf8(&sb, (unsigned)cp); j->p--; break; }
                default: json_err(j, "invalid escape in string");
            }
            j->p++;
        } else {
            sb_append_char(&sb, (char)ch); j->p++;
        }
    }
    if (*j->p != '"') json_err(j, "unterminated string");
    j->p++;
    return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, ""));
}

static Value json_parse_array(JParser *j) {
    j->p++; /* [ */
    Array *a = array_new(8);
    json_ws(j);
    if (*j->p == ']') { j->p++; Value v; v.kind=VAL_ARRAY; v.as.array=a; return v; }
    for (;;) {
        Value item = json_parse_value(j);
        array_push(a, item);
        json_ws(j);
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == ']') { j->p++; break; }
        json_err(j, "expected ',' or ']' in array");
    }
    Value v; v.kind=VAL_ARRAY; v.as.array=a; return v;
}

/* JSON object -> array of [key, value] pairs (no map type) */
static Value json_parse_object(JParser *j) {
    j->p++; /* { */
    Array *a = array_new(8);
    json_ws(j);
    if (*j->p == '}') { j->p++; Value v; v.kind=VAL_ARRAY; v.as.array=a; return v; }
    for (;;) {
        json_ws(j);
        if (*j->p != '"') json_err(j, "expected string key in object");
        Value key = json_parse_string(j);
        json_ws(j);
        if (*j->p != ':') json_err(j, "expected ':' in object");
        j->p++;
        Value val = json_parse_value(j);
        Array *pair = array_new(2); pair->len = 2;
        pair->items[0] = key; pair->items[1] = val;
        Value pv; pv.kind = VAL_ARRAY; pv.as.array = pair;
        array_push(a, pv);
        json_ws(j);
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == '}') { j->p++; break; }
        json_err(j, "expected ',' or '}' in object");
    }
    Value v; v.kind=VAL_ARRAY; v.as.array=a; return v;
}

static Value json_parse_value(JParser *j) {
    json_ws(j);
    char c = *j->p;
    if (c == '{') return json_parse_object(j);
    if (c == 'n') { if (strncmp(j->p,"null",4)==0){j->p+=4;return make_nil();} json_err(j,"invalid literal"); }
    if (c == 't') { if (strncmp(j->p,"true",4)==0){j->p+=4;return make_bool(1);} json_err(j,"invalid literal"); }
    if (c == 'f') { if (strncmp(j->p,"false",5)==0){j->p+=5;return make_bool(0);} json_err(j,"invalid literal"); }
    if (c == '"') return json_parse_string(j);
    if (c == '[') return json_parse_array(j);
    if (c == '-' || (c >= '0' && c <= '9')) {
        const char *start = j->p;
        int is_float = 0;
        if (*j->p == '-') j->p++;
        while (*j->p >= '0' && *j->p <= '9') j->p++;
        if (*j->p == '.') { is_float=1; j->p++; while (*j->p>='0'&&*j->p<='9') j->p++; }
        if (*j->p=='e'||*j->p=='E') { is_float=1; j->p++; if (*j->p=='+'||*j->p=='-') j->p++; while (*j->p>='0'&&*j->p<='9') j->p++; }
        size_t len = (size_t)(j->p - start);
        if (len == 0 || (len == 1 && start[0]=='-')) json_err(j, "invalid number");
        char *tmp = arena_strndup(g_arena, start, len);
        if (is_float) return make_float(strtod(tmp, NULL));
        return make_int(strtoll(tmp, NULL, 10));
    }
    json_err(j, "unexpected character");
}

static Value json_parse(const char *src, int line) {
    JParser j; j.p = src; j.line = line;
    Value v = json_parse_value(&j);
    json_ws(&j);
    if (*j.p != '\0') json_err(&j, "trailing characters");
    return v;
}

/* recursive flatten into `out` */
static void flatten_deep_into(Array *out, Value v) {
    if (v.kind != VAL_ARRAY) {
        array_push(out, v); return;
    }
    for (size_t i = 0; i < v.as.array->len; i++) flatten_deep_into(out, v.as.array->items[i]);
}

/* deep copy a value */
static Value value_clone(Value v) {
    if (v.kind == VAL_STRUCT) {
        StructDef *d = v.as.strct->def;
        StructValue *n = (StructValue *)arena_alloc_zero(g_arena, sizeof(StructValue));
        n->def = d;
        n->fields = (Value *)arena_alloc(g_arena, (d->count ? d->count : 1) * sizeof(Value));
        for (size_t i = 0; i < d->count; i++) n->fields[i] = value_clone(v.as.strct->fields[i]);
        Value out; out.kind = VAL_STRUCT; out.as.strct = n; return out;
    }
    if (v.kind != VAL_ARRAY) return v; /* strings immutable; funcs shared */
    Array *a = v.as.array;
    Array *n = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
    n->cap = a->len ? a->len : 1; n->len = a->len; n->items = (Value *)arena_alloc(g_arena, n->cap * sizeof(Value));
    for (size_t i = 0; i < a->len; i++) n->items[i] = value_clone(a->items[i]);
    Value out; out.kind = VAL_ARRAY; out.as.array = n; return out;
}

static char *get_cwd_arena(void);

static Value call_builtin(Func *fn, Value *args, size_t n, int line) {
    switch (fn->builtin_id) {
        case B_PRINT:
        case B_PRINTLN: {
            for (size_t i = 0; i < n; i++) {
                if (i) fputc(' ', stdout);
                char *s = arena_string_of(args[i]);
                fputs(s, stdout);
            }
            if (fn->builtin_id == B_PRINTLN) fputc('\n', stdout);
            fflush(stdout);
            return make_nil();
        }
        case B_EPRINT:
        case B_EPRINTLN: {
            for (size_t i = 0; i < n; i++) {
                if (i) fputc(' ', stderr);
                char *s = arena_string_of(args[i]);
                fputs(s, stderr);
            }
            if (fn->builtin_id == B_EPRINTLN) fputc('\n', stderr);
            fflush(stderr);
            return make_nil();
        }
        case B_FORMAT: {
            /* printf-style: %s %d %i %f %g %c %%  (no width/precision in this subset) */
            if (n < 1) rt_error(line, "format expects a format string");
            Value fmtv = require_string("format", args[0], line);
            const char *fmt = fmtv.as.string;
            StrBuf sb; sb_init(&sb);
            size_t ai = 1;
            char tmp[128];
            for (const char *p = fmt; *p; p++) {
                if (*p != '%') { sb_append_char(&sb, *p); continue; }
                p++;
                if (*p == '\0') { sb_append_char(&sb, '%'); break; }
                char spec = *p;
                if (spec == '%') { sb_append_char(&sb, '%'); continue; }
                if (ai >= n) rt_error(line, "format: not enough arguments for '%%%c'", spec);
                Value a = args[ai++];
                switch (spec) {
                    case 's': { char *s = arena_string_of(a); sb_append(&sb, s); break; }
                    case 'd': case 'i': {
                        long long iv;
                        if (a.kind == VAL_INT) iv = a.as.integer;
                        else if (a.kind == VAL_FLOAT) iv = (long long)a.as.number;
                        else if (a.kind == VAL_BOOL) iv = a.as.boolean ? 1 : 0;
                        else rt_error(line, "format %%%c expects a number", spec);
                        snprintf(tmp, sizeof(tmp), "%lld", iv); sb_append(&sb, tmp); break;
                    }
                    case 'f': {
                        if (!is_numeric(a)) rt_error(line, "format %%f expects a number");
                        snprintf(tmp, sizeof(tmp), "%f", as_double(a)); sb_append(&sb, tmp); break;
                    }
                    case 'g': {
                        if (!is_numeric(a)) rt_error(line, "format %%g expects a number");
                        snprintf(tmp, sizeof(tmp), "%g", as_double(a)); sb_append(&sb, tmp); break;
                    }
                    case 'c': {
                        long long iv;
                        if (a.kind == VAL_INT) iv = a.as.integer;
                        else if (a.kind == VAL_STRING && a.as.string[0]) iv = (unsigned char)a.as.string[0];
                        else rt_error(line, "format %%c expects an int or non-empty string");
                        sb_append_char(&sb, (char)(unsigned char)iv); break;
                    }
                    default:
                        rt_error(line, "format: unknown conversion '%%%c'", spec);
                }
            }
            return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, ""));
        }
        case B_LEN: {
            check_arity(fn->name, 1, n, line);
            Value v = args[0];
            if (v.kind == VAL_STRING) return make_int((long long)strlen(v.as.string));
            if (v.kind == VAL_ARRAY) return make_int((long long)v.as.array->len);
            rt_error(line, "len expects string or array, got %s", value_kind_name(v.kind));
        }
        case B_TYPE:
            check_arity(fn->name, 1, n, line);
            return make_string(arena_strdup(g_arena, value_kind_name(args[0].kind)));
        case B_TO_STRING:
            check_arity(fn->name, 1, n, line);
            return make_string(arena_string_of(args[0]));
        case B_TO_JSON:
            check_arity(fn->name, 1, n, line);
            { StrBuf sb; sb_init(&sb); json_to_sb(&sb, args[0]); return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, "")); }
        case B_FROM_JSON:
            check_arity(fn->name, 1, n, line);
            { Value s = require_string("from_json", args[0], line); return json_parse(s.as.string, line); }
        case B_TO_INT: {
            check_arity(fn->name, 1, n, line);
            Value v = args[0];
            if (v.kind == VAL_INT) return v;
            if (v.kind == VAL_FLOAT) return make_int((long long)v.as.number);
            if (v.kind == VAL_BOOL) return make_int(v.as.boolean ? 1 : 0);
            if (v.kind == VAL_STRING) return make_int(parse_int_strict(v.as.string, line));
            rt_error(line, "to_int cannot convert %s", value_kind_name(v.kind));
        }
        case B_TO_FLOAT: {
            check_arity(fn->name, 1, n, line);
            Value v = args[0];
            if (v.kind == VAL_FLOAT) return v;
            if (v.kind == VAL_INT) return make_float((double)v.as.integer);
            if (v.kind == VAL_BOOL) return make_float(v.as.boolean ? 1.0 : 0.0);
            if (v.kind == VAL_STRING) {
                char *end = NULL;
                double d = strtod(v.as.string, &end);
                if (end == v.as.string) rt_error(line, "to_float: cannot parse float from \"%s\"", v.as.string);
                return make_float(d);
            }
            rt_error(line, "to_float cannot convert %s", value_kind_name(v.kind));
        }
        case B_TO_HEX:
        case B_TO_BIN:
        case B_TO_OCT: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "%s expects int", fn->name);
            long long x = args[0].as.integer;
            const char *digits = "0123456789abcdef";
            int base = fn->builtin_id == B_TO_HEX ? 16 : (fn->builtin_id == B_TO_BIN ? 2 : 8);
            unsigned long long ux; int neg = 0;
            if (x < 0) { neg = 1; ux = (unsigned long long)(-(x + 1)) + 1ULL; } else ux = (unsigned long long)x;
            char tmp[72]; size_t n = 0;
            if (ux == 0) tmp[n++] = '0';
            while (ux) { tmp[n++] = digits[ux % (unsigned)base]; ux /= (unsigned)base; }
            size_t outlen = n + (neg ? 1 : 0);
            char *out = (char *)arena_alloc(g_arena, outlen + 1);
            size_t k = 0; if (neg) out[k++] = '-';
            while (n) out[k++] = tmp[--n];
            out[k] = '\0';
            return make_string(out);
        }
        case B_FROM_HEX: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("from_hex", args[0], line);
            const char *p = s.as.string;
            int neg = 0;
            if (*p == '+' || *p == '-') { neg = (*p == '-'); p++; }
            if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
            if (*p == '\0') rt_error(line, "from_hex: empty hex string");
            long long val = 0;
            for (const char *q = p; *q; q++) {
                int hv = hex_digit((unsigned char)*q);
                if (hv < 0) rt_error(line, "from_hex: invalid hex digit '%c'", *q);
                val = val * 16 + hv;
            }
            return make_int(neg ? -val : val);
        }
        case B_COALESCE: {
            for (size_t i = 0; i < n; i++) if (args[i].kind != VAL_NIL) return args[i];
            return make_nil();
        }
        case B_IS_EMPTY: {
            check_arity(fn->name, 1, n, line);
            Value v = args[0];
            if (v.kind == VAL_NIL) return make_bool(1);
            if (v.kind == VAL_STRING) return make_bool(v.as.string[0] == '\0');
            if (v.kind == VAL_ARRAY) return make_bool(v.as.array->len == 0);
            return make_bool(0);
        }
        case B_IS_BLANK: {
            check_arity(fn->name, 1, n, line);
            Value v = require_string("is_blank", args[0], line);
            for (const unsigned char *p = (const unsigned char *)v.as.string; *p; p++) if (!isspace(*p)) return make_bool(0);
            return make_bool(1);
        }
        case B_FLATTEN_DEEP: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("flatten_deep", args[0], line);
            Array *out = array_new(8);
            flatten_deep_into(out, arr);
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_CLONE: {
            check_arity(fn->name, 1, n, line);
            return value_clone(args[0]);
        }
        case B_NTH: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("nth", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "nth: index must be int");
            long long i = args[1].as.integer;
            long long len = (long long)arr.as.array->len;
            if (i < 0) i = len + i;
            if (i < 0 || i >= len) return make_nil();
            return arr.as.array->items[i];
        }
        case B_GET: {
            check_arity(fn->name, 3, n, line);
            Value arr = require_array("get", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "get: index must be int");
            long long i = args[1].as.integer;
            long long len = (long long)arr.as.array->len;
            if (i < 0) i = len + i;
            if (i < 0 || i >= len) return args[2];
            return arr.as.array->items[i];
        }
        case B_TO_JSON_OBJECT: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("to_json_object", args[0], line);
            StrBuf sb; sb_init(&sb); sb_append_char(&sb, '{');
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value pair = arr.as.array->items[i];
                if (pair.kind != VAL_ARRAY || pair.as.array->len < 1) rt_error(line, "to_json_object: each item must be a [key, value] array");
                /* key rendered as JSON string */
                Value keyv = pair.as.array->items[0];
                char keybuf[64]; const char *keystr;
                if (keyv.kind == VAL_STRING) keystr = keyv.as.string;
                else if (keyv.kind == VAL_INT) { snprintf(keybuf, sizeof(keybuf), "%lld", keyv.as.integer); keystr = keybuf; }
                else if (keyv.kind == VAL_BOOL) keystr = keyv.as.boolean ? "true" : "false";
                else rt_error(line, "to_json_object: key must be string/int/bool");
                if (i) sb_append_char(&sb, ',');
                /* reuse json_to_sb on a temp string value for the key */
                Value kstr = make_string(arena_strdup(g_arena, keystr));
                json_to_sb(&sb, kstr);
                sb_append_char(&sb, ':');
                Value val = pair.as.array->len >= 2 ? pair.as.array->items[1] : make_nil();
                json_to_sb(&sb, val);
            }
            sb_append_char(&sb, '}');
            return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, ""));
        }
        case B_LOOKUP:
        case B_HAS_KEY: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value pair = arr.as.array->items[i];
                if (pair.kind == VAL_ARRAY && pair.as.array->len >= 1 && value_equals(pair.as.array->items[0], args[1])) {
                    if (fn->builtin_id == B_HAS_KEY) return make_bool(1);
                    return pair.as.array->len >= 2 ? pair.as.array->items[1] : make_nil();
                }
            }
            return fn->builtin_id == B_HAS_KEY ? make_bool(0) : make_nil();
        }
        case B_KEYS:
        case B_VALUES: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array(fn->name, args[0], line);
            int want_keys = fn->builtin_id == B_KEYS;
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value pair = arr.as.array->items[i];
                if (pair.kind != VAL_ARRAY || pair.as.array->len < 1) continue;
                Value item = want_keys ? pair.as.array->items[0] : (pair.as.array->len >= 2 ? pair.as.array->items[1] : make_nil());
                array_push(out, item);
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_TO_BASE: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT || args[1].kind != VAL_INT) rt_error(line, "to_base expects ints");
            long long x = args[0].as.integer;
            long long base = args[1].as.integer;
            if (base < 2 || base > 36) rt_error(line, "to_base: base must be 2..36");
            const char *digits = "0123456789abcdefghijklmnopqrstuvwxyz";
            unsigned long long ux; int neg = 0;
            if (x < 0) { neg = 1; ux = (unsigned long long)(-(x + 1)) + 1ULL; } else ux = (unsigned long long)x;
            char tmp[72]; size_t n = 0;
            if (ux == 0) tmp[n++] = '0';
            while (ux) { tmp[n++] = digits[ux % (unsigned long long)base]; ux /= (unsigned long long)base; }
            size_t outlen = n + (neg ? 1 : 0);
            char *out = (char *)arena_alloc(g_arena, outlen + 1);
            size_t k = 0; if (neg) out[k++] = '-';
            while (n) out[k++] = tmp[--n];
            out[k] = '\0';
            return make_string(out);
        }
        case B_FROM_BASE: {
            check_arity(fn->name, 2, n, line);
            Value s = require_string("from_base", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "from_base: base must be int");
            long long base = args[1].as.integer;
            if (base < 2 || base > 36) rt_error(line, "from_base: base must be 2..36");
            const char *p = s.as.string; int neg = 0;
            if (*p == '+' || *p == '-') { neg = (*p == '-'); p++; }
            if (*p == '\0') rt_error(line, "from_base: empty string");
            long long val = 0;
            for (const char *q = p; *q; q++) {
                int c = (unsigned char)*q;
                int dv;
                if (c >= '0' && c <= '9') dv = c - '0';
                else if (c >= 'a' && c <= 'z') dv = c - 'a' + 10;
                else if (c >= 'A' && c <= 'Z') dv = c - 'A' + 10;
                else dv = -1;
                if (dv < 0 || dv >= base) rt_error(line, "from_base: invalid digit '%c' for base %lld", *q, base);
                val = val * base + dv;
            }
            return make_int(neg ? -val : val);
        }
        case B_TO_BOOL:
            check_arity(fn->name, 1, n, line);
            return make_bool(value_truthy(args[0]));
        case B_PUSH: {
            if (n < 2) rt_error(line, "push expects at least 2 arguments, got %zu", n);
            Value arr = require_array("push", args[0], line);
            Array *a = arr.as.array;
            for (size_t i = 1; i < n; i++) {
                array_push(a, args[i]);
            }
            return make_nil();
        }
        case B_POP: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("pop", args[0], line);
            if (arr.as.array->len == 0) rt_error(line, "pop from empty array");
            return arr.as.array->items[--arr.as.array->len];
        }
        case B_SHIFT: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("shift", args[0], line);
            if (arr.as.array->len == 0) rt_error(line, "shift from empty array");
            Value first = arr.as.array->items[0];
            for (size_t i = 1; i < arr.as.array->len; i++) arr.as.array->items[i - 1] = arr.as.array->items[i];
            arr.as.array->len--;
            return first;
        }
        case B_UNSHIFT: {
            if (n < 2) rt_error(line, "unshift expects at least 2 arguments, got %zu", n);
            Value arr = require_array("unshift", args[0], line);
            Array *a = arr.as.array;
            size_t add = n - 1;
            size_t newlen = a->len + add;
            if (newlen > a->cap) {
                size_t newcap = a->cap ? a->cap * 2 : 4;
                if (newcap < newlen) newcap = newlen;
                Value *ni = (Value *)arena_alloc(g_arena, newcap * sizeof(Value));
                if (a->items) memcpy(ni, a->items, a->len * sizeof(Value));
                a->items = ni; a->cap = newcap;
            }
            /* move existing elements right */
            for (size_t i = a->len; i > 0; i--) a->items[i + add - 1] = a->items[i - 1];
            for (size_t i = 0; i < add; i++) a->items[i] = args[i + 1];
            a->len = newlen;
            return make_nil();
        }
        case B_RANGE: {
            /* range(n) | range(start, end) | range(start, end, step) */
            if (n < 1 || n > 3) rt_error(line, "range expects 1 to 3 arguments, got %zu", n);
            long long start, end, step;
            if (n == 1) {
                if (args[0].kind != VAL_INT) rt_error(line, "range expects int, got %s", value_kind_name(args[0].kind));
                start = 0; end = args[0].as.integer; step = 1;
                if (end < 0) rt_error(line, "range count must be >= 0");
            } else {
                if (args[0].kind != VAL_INT || args[1].kind != VAL_INT) rt_error(line, "range expects int args");
                start = args[0].as.integer; end = args[1].as.integer;
                if (n == 3) {
                    if (args[2].kind != VAL_INT) rt_error(line, "range step must be int");
                    step = args[2].as.integer;
                } else step = 1;
                if (step == 0) rt_error(line, "range step must not be 0");
            }
            long long count = 0;
            if (step > 0) { if (end > start) count = (end - start + step - 1) / step; }
            else { if (end < start) count = (start - end + (-step) - 1) / (-step); }
            Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            a->cap = (size_t)count ? (size_t)count : 1;
            a->items = (Value *)arena_alloc(g_arena, a->cap * sizeof(Value));
            a->len = (size_t)count;
            long long v = start;
            for (long long i = 0; i < count; i++) { a->items[i] = make_int(v); v += step; }
            Value out; out.kind = VAL_ARRAY; out.as.array = a; return out;
        }
        case B_SUBSTRING: {
            check_arity(fn->name, 3, n, line);
            Value s = require_string("substring", args[0], line);
            if (args[1].kind != VAL_INT || args[2].kind != VAL_INT) rt_error(line, "substring: start and length must be int");
            long long len = (long long)strlen(s.as.string);
            long long start = args[1].as.integer;
            long long length = args[2].as.integer;
            if (start < 0 || length < 0) rt_error(line, "substring: negative start/length");
            if (start > len) start = len;
            if (start + length > len) length = len - start;
            return make_string(arena_strndup(g_arena, s.as.string + start, (size_t)length));
        }
        case B_CONTAINS: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind == VAL_ARRAY) {
                for (size_t i = 0; i < args[0].as.array->len; i++) if (value_equals(args[0].as.array->items[i], args[1])) return make_bool(1);
                return make_bool(0);
            }
            Value s = require_string("contains", args[0], line);
            Value sub = require_string("contains", args[1], line);
            return make_bool(strstr(s.as.string, sub.as.string) != NULL);
        }
        case B_SPLIT: {
            check_arity(fn->name, 2, n, line);
            Value s = require_string("split", args[0], line);
            Value sep = require_string("split", args[1], line);
            Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            size_t cap = 8;
            a->items = (Value *)arena_alloc(g_arena, cap * sizeof(Value));
            a->cap = cap;
            const char *text = s.as.string;
            const char *sepstr = sep.as.string;
            size_t seplen = strlen(sepstr);
            if (seplen == 0) rt_error(line, "split: separator must not be empty");
            const char *p = text;
            const char *hit;
            while ((hit = strstr(p, sepstr)) != NULL) {
                array_push(a, make_string(arena_strndup(g_arena, p, (size_t)(hit - p))));
                p = hit + seplen;
            }
            array_push(a, make_string(arena_strdup(g_arena, p)));
            Value v; v.kind = VAL_ARRAY; v.as.array = a; return v;
        }
        case B_JOIN: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("join", args[0], line);
            Value sep = require_string("join", args[1], line);
            StrBuf sb; sb_init(&sb);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                if (i) sb_append(&sb, sep.as.string);
                char *s = arena_string_of(arr.as.array->items[i]);
                sb_append(&sb, s);
            }
            return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, ""));
        }
        case B_TRIM: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("trim", args[0], line);
            const char *start = s.as.string;
            while (*start && isspace((unsigned char)*start)) start++;
            size_t len = strlen(start);
            while (len > 0 && isspace((unsigned char)start[len - 1])) len--;
            return make_string(arena_strndup(g_arena, start, len));
        }
        case B_TRIM_LEFT: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("trim_left", args[0], line);
            const char *start = s.as.string;
            while (*start && isspace((unsigned char)*start)) start++;
            return make_string(arena_strdup(g_arena, start));
        }
        case B_TRIM_RIGHT: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("trim_right", args[0], line);
            size_t len = strlen(s.as.string);
            while (len > 0 && isspace((unsigned char)s.as.string[len - 1])) len--;
            return make_string(arena_strndup(g_arena, s.as.string, len));
        }
        case B_CAPITALIZE: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("capitalize", args[0], line);
            size_t len = strlen(s.as.string);
            char *out = (char *)arena_alloc(g_arena, len + 1);
            for (size_t i = 0; i < len; i++) out[i] = (char)tolower((unsigned char)s.as.string[i]);
            if (len > 0) out[0] = (char)toupper((unsigned char)out[0]);
            out[len] = '\0';
            return make_string(out);
        }
        case B_TITLE: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("title", args[0], line);
            size_t len = strlen(s.as.string);
            char *out = (char *)arena_alloc(g_arena, len + 1);
            int at_start = 1;
            for (size_t i = 0; i < len; i++) {
                unsigned char ch = (unsigned char)s.as.string[i];
                if (isspace(ch)) { out[i] = (char)ch; at_start = 1; }
                else { out[i] = at_start ? (char)toupper(ch) : (char)tolower(ch); at_start = 0; }
            }
            out[len] = '\0';
            return make_string(out);
        }
        case B_IS_EVEN:
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "is_even expects int");
            return make_bool(args[0].as.integer % 2 == 0);
        case B_IS_ODD:
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "is_odd expects int");
            return make_bool(args[0].as.integer % 2 != 0);
        case B_IS_POSITIVE:
            check_arity(fn->name, 1, n, line);
            if (args[0].kind == VAL_INT) return make_bool(args[0].as.integer > 0);
            if (args[0].kind == VAL_FLOAT) return make_bool(args[0].as.number > 0);
            rt_error(line, "is_positive expects number");
        case B_IS_NEGATIVE:
            check_arity(fn->name, 1, n, line);
            if (args[0].kind == VAL_INT) return make_bool(args[0].as.integer < 0);
            if (args[0].kind == VAL_FLOAT) return make_bool(args[0].as.number < 0);
            rt_error(line, "is_negative expects number");
        case B_IS_ZERO:
            check_arity(fn->name, 1, n, line);
            if (args[0].kind == VAL_INT) return make_bool(args[0].as.integer == 0);
            if (args[0].kind == VAL_FLOAT) return make_bool(args[0].as.number == 0.0);
            rt_error(line, "is_zero expects number");
        case B_UPPER: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("upper", args[0], line);
            size_t len = strlen(s.as.string);
            char *out = (char *)arena_alloc(g_arena, len + 1);
            for (size_t i = 0; i < len; i++) out[i] = (char)toupper((unsigned char)s.as.string[i]);
            out[len] = '\0';
            return make_string(out);
        }
        case B_SWAPCASE: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("swapcase", args[0], line);
            size_t len = strlen(s.as.string);
            char *out = (char *)arena_alloc(g_arena, len + 1);
            for (size_t i = 0; i < len; i++) {
                unsigned char c = (unsigned char)s.as.string[i];
                if (isupper(c)) out[i] = (char)tolower(c);
                else if (islower(c)) out[i] = (char)toupper(c);
                else out[i] = (char)c;
            }
            out[len] = '\0';
            return make_string(out);
        }
        case B_LOWER: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("lower", args[0], line);
            size_t len = strlen(s.as.string);
            char *out = (char *)arena_alloc(g_arena, len + 1);
            for (size_t i = 0; i < len; i++) out[i] = (char)tolower((unsigned char)s.as.string[i]);
            out[len] = '\0';
            return make_string(out);
        }
        case B_REPLACE: {
            check_arity(fn->name, 3, n, line);
            if (args[0].kind == VAL_ARRAY) { /* array replace: all occurrences == */
                Value arr = args[0];
                Array *out = array_new(8);
                for (size_t i = 0; i < arr.as.array->len; i++) {
                    Value it = value_equals(arr.as.array->items[i], args[1]) ? args[2] : arr.as.array->items[i];
                    array_push(out, it);
                }
                Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
            }
            Value s = require_string("replace", args[0], line);
            Value from = require_string("replace", args[1], line);
            Value to = require_string("replace", args[2], line);
            size_t fromlen = strlen(from.as.string);
            if (fromlen == 0) rt_error(line, "replace: 'from' must not be empty");
            StrBuf sb; sb_init(&sb);
            const char *p = s.as.string;
            const char *hit;
            while ((hit = strstr(p, from.as.string)) != NULL) {
                sb_append_n(&sb, p, (size_t)(hit - p));
                sb_append(&sb, to.as.string);
                p = hit + fromlen;
            }
            sb_append(&sb, p);
            return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, ""));
        }
        case B_REPLACE_ONCE: { /* replace first occurrence only */
            check_arity(fn->name, 3, n, line);
            Value s = require_string("replace_once", args[0], line);
            Value from = require_string("replace_once", args[1], line);
            Value to = require_string("replace_once", args[2], line);
            size_t fromlen = strlen(from.as.string);
            if (fromlen == 0) rt_error(line, "replace_once: 'from' must not be empty");
            const char *hit = strstr(s.as.string, from.as.string);
            if (!hit) return s;
            const char *tail = hit + fromlen;
            size_t prefix = (size_t)(hit - s.as.string);
            size_t tolen = strlen(to.as.string);
            size_t taillen = strlen(tail);
            size_t outlen = prefix + tolen + taillen;
            char *out = (char *)arena_alloc(g_arena, outlen + 1);
            memcpy(out, s.as.string, prefix);
            memcpy(out + prefix, to.as.string, tolen);
            memcpy(out + prefix + tolen, tail, taillen);
            out[outlen] = '\0';
            return make_string(out);
        }
        case B_LINES: { /* split on \n, tolerate \r\n, no trailing empty */
            check_arity(fn->name, 1, n, line);
            Value s = require_string("lines", args[0], line);
            Array *out = array_new(8);
            const char *base = s.as.string;
            const char *p = base;
            for (;;) {
                const char *nl = strchr(p, '\n');
                if (nl) {
                    size_t len = (size_t)(nl - p);
                    size_t eff = len; if (eff > 0 && p[eff - 1] == '\r') eff--;
                    array_push(out, make_string(arena_strndup(g_arena, p, eff)));
                    p = nl + 1;
                } else {
                    size_t len = strlen(p);
                    size_t eff = len; if (eff > 0 && p[eff - 1] == '\r') eff--;
                    int skip_empty = (len == 0) && (p == base || p[-1] == '\n');
                    if (!skip_empty) {
                        array_push(out, make_string(arena_strndup(g_arena, p, eff)));
                    }
                    break;
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_WORDS: { /* split on runs of whitespace */
            check_arity(fn->name, 1, n, line);
            Value s = require_string("words", args[0], line);
            Array *out = array_new(8);
            const char *p = s.as.string;
            while (*p) {
                while (*p && isspace((unsigned char)*p)) p++;
                if (!*p) break;
                const char *start = p;
                while (*p && !isspace((unsigned char)*p)) p++;
                array_push(out, make_string(arena_strndup(g_arena, start, (size_t)(p - start))));
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_SPLIT_ONCE: { /* [before, after] at first sep, else [s] */
            check_arity(fn->name, 2, n, line);
            Value s = require_string("split_once", args[0], line);
            Value sep = require_string("split_once", args[1], line);
            size_t seplen = strlen(sep.as.string);
            if (seplen == 0) rt_error(line, "split_once: separator must not be empty");
            const char *hit = strstr(s.as.string, sep.as.string);
            Array *pair = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            if (!hit) { pair->cap = 1; pair->len = 1; pair->items = (Value *)arena_alloc(g_arena, sizeof(Value)); pair->items[0] = s; }
            else {
                pair->cap = 2; pair->len = 2; pair->items = (Value *)arena_alloc(g_arena, 2 * sizeof(Value));
                pair->items[0] = make_string(arena_strndup(g_arena, s.as.string, (size_t)(hit - s.as.string)));
                pair->items[1] = make_string(arena_strdup(g_arena, hit + seplen));
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = pair; return v;
        }
        case B_STARTS_WITH: {
            check_arity(fn->name, 2, n, line);
            Value s = require_string("starts_with", args[0], line);
            Value p = require_string("starts_with", args[1], line);
            size_t pl = strlen(p.as.string);
            return make_bool(strncmp(s.as.string, p.as.string, pl) == 0);
        }
        case B_ENDS_WITH: {
            check_arity(fn->name, 2, n, line);
            Value s = require_string("ends_with", args[0], line);
            Value suf = require_string("ends_with", args[1], line);
            size_t sl = strlen(s.as.string), sufl = strlen(suf.as.string);
            if (sufl > sl) return make_bool(0);
            return make_bool(strcmp(s.as.string + (sl - sufl), suf.as.string) == 0);
        }
        case B_INDEX_OF: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind == VAL_ARRAY) { /* array form: element index or -1 */
                Value arr = args[0];
                for (size_t i = 0; i < arr.as.array->len; i++)
                    if (value_equals(arr.as.array->items[i], args[1])) return make_int((long long)i);
                return make_int(-1);
            }
            Value s = require_string("index_of", args[0], line);
            Value sub = require_string("index_of", args[1], line);
            const char *hit = strstr(s.as.string, sub.as.string);
            return make_int(hit ? (long long)(hit - s.as.string) : -1);
        }
        case B_LAST_INDEX_OF: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind == VAL_ARRAY) {
                Value arr = args[0];
                for (size_t i = arr.as.array->len; i > 0; i--)
                    if (value_equals(arr.as.array->items[i - 1], args[1])) return make_int((long long)(i - 1));
                return make_int(-1);
            }
            Value s = require_string("last_index_of", args[0], line);
            Value sub = require_string("last_index_of", args[1], line);
            const char *hay = s.as.string; const char *nd = sub.as.string;
            size_t hlen = strlen(hay); size_t nlen = strlen(nd);
            if (nlen == 0) return make_int((long long)hlen);
            long long found = -1;
            for (size_t i = 0; i + nlen <= hlen; i++) {
                if (memcmp(hay + i, nd, nlen) == 0) found = (long long)i;
            }
            return make_int(found);
        }
        case B_REPEAT: {
            check_arity(fn->name, 2, n, line);
            if (args[1].kind != VAL_INT) rt_error(line, "repeat: count must be int");
            long long count = args[1].as.integer;
            if (count < 0) rt_error(line, "repeat: count must be >= 0");
            if (args[0].kind == VAL_STRING) {
                Value s = args[0];
                size_t sl = strlen(s.as.string);
                char *out = (char *)arena_alloc(g_arena, sl * (size_t)count + 1);
                for (long long i = 0; i < count; i++) memcpy(out + (size_t)i * sl, s.as.string, sl);
                out[sl * (size_t)count] = '\0';
                return make_string(out);
            }
            if (args[0].kind == VAL_ARRAY) {
                Array *src = args[0].as.array;
                size_t total = src->len * (size_t)count;
                Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                a->cap = total ? total : 1;
                a->items = (Value *)arena_alloc(g_arena, a->cap * sizeof(Value));
                a->len = total;
                for (long long i = 0; i < count; i++) {
                    for (size_t j = 0; j < src->len; j++) a->items[(size_t)i * src->len + j] = src->items[j];
                }
                Value out; out.kind = VAL_ARRAY; out.as.array = a; return out;
            }
            rt_error(line, "repeat expects string or array, got %s", value_kind_name(args[0].kind));
        }
        case B_REVERSE: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind == VAL_STRING) { /* reverse a string (byte-wise) */
                const char *s = args[0].as.string;
                size_t slen = strlen(s);
                char *out = (char *)arena_alloc(g_arena, slen + 1);
                for (size_t i = 0; i < slen; i++) out[i] = s[slen - 1 - i];
                out[slen] = '\0';
                return make_string(out);
            }
            Value arr = require_array("reverse", args[0], line);
            size_t len = arr.as.array->len;
            Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            a->cap = len ? len : 1; a->len = len;
            a->items = (Value *)arena_alloc(g_arena, a->cap * sizeof(Value));
            for (size_t i = 0; i < len; i++) a->items[i] = arr.as.array->items[len - 1 - i];
            Value v; v.kind = VAL_ARRAY; v.as.array = a; return v;
        }
        case B_SLICE: {
            check_arity(fn->name, 3, n, line);
            if (args[1].kind != VAL_INT || args[2].kind != VAL_INT) rt_error(line, "slice: start and end must be int");
            long long start = args[1].as.integer, end = args[2].as.integer;
            if (args[0].kind == VAL_STRING) { /* string slice (byte-wise) [start,end) */
                const char *s = args[0].as.string;
                long long len = (long long)strlen(s);
                if (start < 0) start = len + start;
                if (end < 0) end = len + end;
                if (start < 0) start = 0;
                if (end < 0) end = 0;
                if (end > len) end = len;
                if (start > len) start = len;
                if (end < start) end = start;
                return make_string(arena_strndup(g_arena, s + start, (size_t)(end - start)));
            }
            Value arr = require_array("slice", args[0], line);
            long long len = (long long)arr.as.array->len;
            if (start < 0) start = len + start;
            if (end < 0) end = len + end;
            if (start < 0) start = 0;
            if (end < 0) end = 0;
            if (end > len) end = len;
            if (start > len) start = len;
            if (end < start) end = start;
            size_t count = (size_t)(end - start);
            Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            a->cap = count ? count : 1; a->len = count;
            a->items = (Value *)arena_alloc(g_arena, a->cap * sizeof(Value));
            for (size_t i = 0; i < count; i++) a->items[i] = arr.as.array->items[(size_t)start + i];
            Value v; v.kind = VAL_ARRAY; v.as.array = a; return v;
        }
        case B_INCLUDES: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("includes", args[0], line);
            for (size_t i = 0; i < arr.as.array->len; i++)
                if (value_equals(arr.as.array->items[i], args[1])) return make_bool(1);
            return make_bool(0);
        }
        case B_SORT: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("sort", args[0], line);
            size_t len = arr.as.array->len;
            Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            a->cap = len ? len : 1; a->len = len;
            a->items = (Value *)arena_alloc(g_arena, a->cap * sizeof(Value));
            for (size_t i = 0; i < len; i++) a->items[i] = arr.as.array->items[i];
            /* simple insertion sort; numbers numeric, strings lexicographic */
            int numeric = len > 0;
            for (size_t i = 0; i < len; i++) if (!is_numeric(a->items[i])) numeric = 0;
            int stringy = len > 0;
            for (size_t i = 0; i < len; i++) if (a->items[i].kind != VAL_STRING) stringy = 0;
            if (len > 0 && !numeric && !stringy) rt_error(line, "sort: array must contain only numbers or only strings");
            for (size_t i = 1; i < len; i++) {
                Value key = a->items[i];
                size_t j = i;
                while (j > 0) {
                    Value prev = a->items[j - 1];
                    int swap;
                    if (numeric) swap = as_double(prev) > as_double(key);
                    else swap = strcmp(prev.as.string, key.as.string) > 0;
                    if (!swap) break;
                    a->items[j] = prev; j--;
                }
                a->items[j] = key;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = a; return v;
        }
        /* ---- math ---- */
        case B_ABS: {
            check_arity(fn->name, 1, n, line);
            Value x = args[0];
            if (x.kind == VAL_INT) return make_int(x.as.integer < 0 ? -x.as.integer : x.as.integer);
            if (x.kind == VAL_FLOAT) return make_float(fabs(x.as.number));
            rt_error(line, "abs expects a number");
        }
        case B_MIN:
        case B_MAX: {
            /* variadic (n >= 1) or single array arg */
            if (n < 1) rt_error(line, "%s expects at least 1 argument", fn->name);
            int want_min = fn->builtin_id == B_MIN;
            Value *vals = args;
            size_t count = n;
            if (n == 1 && args[0].kind == VAL_ARRAY) {
                vals = args[0].as.array->items;
                count = args[0].as.array->len;
                if (count < 1) rt_error(line, "%s: empty array", fn->name);
            }
            int all_int = 1;
            for (size_t i = 0; i < count; i++) {
                if (!is_numeric(vals[i])) rt_error(line, "%s expects numbers", fn->name);
                if (vals[i].kind != VAL_INT) all_int = 0;
            }
            if (all_int) {
                long long best = vals[0].as.integer;
                for (size_t i = 1; i < count; i++) {
                    long long v = vals[i].as.integer;
                    if (want_min ? (v < best) : (v > best)) best = v;
                }
                return make_int(best);
            }
            double best = as_double(vals[0]);
            for (size_t i = 1; i < count; i++) {
                double v = as_double(vals[i]);
                if (want_min ? (v < best) : (v > best)) best = v;
            }
            return make_float(best);
        }
        case B_CLAMP: {
            check_arity(fn->name, 3, n, line);
            if (!is_numeric(args[0]) || !is_numeric(args[1]) || !is_numeric(args[2])) rt_error(line, "clamp expects numbers");
            double x = as_double(args[0]), lo = as_double(args[1]), hi = as_double(args[2]);
            double r = x < lo ? lo : (x > hi ? hi : x);
            if (args[0].kind == VAL_INT && args[1].kind == VAL_INT && args[2].kind == VAL_INT)
                return make_int((long long)r);
            return make_float(r);
        }
        case B_LERP: {
            check_arity(fn->name, 3, n, line);
            if (!is_numeric(args[0]) || !is_numeric(args[1]) || !is_numeric(args[2])) rt_error(line, "lerp expects numbers");
            double a = as_double(args[0]), b = as_double(args[1]), t = as_double(args[2]);
            return make_float(a + (b - a) * t);
        }
        case B_SQRT: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "sqrt expects a number");
            double x = as_double(args[0]);
            if (x < 0) rt_error(line, "sqrt of negative number");
            return make_float(sqrt(x));
        }
        case B_POW: {
            check_arity(fn->name, 2, n, line);
            if (!is_numeric(args[0]) || !is_numeric(args[1])) rt_error(line, "pow expects numbers");
            return make_float(pow(as_double(args[0]), as_double(args[1])));
        }
        case B_FLOOR: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "floor expects a number");
            return make_float(floor(as_double(args[0])));
        }
        case B_CEIL: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "ceil expects a number");
            return make_float(ceil(as_double(args[0])));
        }
        case B_ROUND: {
            if (n < 1 || n > 2) rt_error(line, "round expects 1 or 2 arguments, got %zu", n);
            if (!is_numeric(args[0])) rt_error(line, "round expects a number");
            double x = as_double(args[0]);
            if (n == 1) return make_float(round(x));
            if (args[1].kind != VAL_INT) rt_error(line, "round: digits must be int");
            long long d = args[1].as.integer;
            double mult = pow(10.0, (double)d);
            return make_float(round(x * mult) / mult);
        }
        case B_TO_FIXED: {
            check_arity(fn->name, 2, n, line);
            if (!is_numeric(args[0])) rt_error(line, "to_fixed expects a number");
            if (args[1].kind != VAL_INT) rt_error(line, "to_fixed: digits must be int");
            long long d = args[1].as.integer;
            if (d < 0) rt_error(line, "to_fixed: digits must be >= 0");
            char tmp[512];
            snprintf(tmp, sizeof(tmp), "%.*f", (int)d, as_double(args[0]));
            return make_string(arena_strdup(g_arena, tmp));
        }
        case B_TRUNC: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "trunc expects a number");
            return make_float(trunc(as_double(args[0])));
        }
        case B_ISQRT: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "isqrt expects a number");
            double x = as_double(args[0]);
            if (x < 0) rt_error(line, "isqrt of negative number");
            long long r = (long long)sqrt(x);
            while (r > 0 && r * r > x) r--;       /* correct float rounding */
            while ((r + 1) * (r + 1) <= x) r++;
            return make_int(r);
        }
        case B_CBRT: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "cbrt expects a number");
            return make_float(cbrt(as_double(args[0])));
        }
        case B_HYPOT: {
            check_arity(fn->name, 2, n, line);
            if (!is_numeric(args[0]) || !is_numeric(args[1])) rt_error(line, "hypot expects numbers");
            return make_float(hypot(as_double(args[0]), as_double(args[1])));
        }
        case B_FMOD: {
            check_arity(fn->name, 2, n, line);
            if (!is_numeric(args[0]) || !is_numeric(args[1])) rt_error(line, "fmod expects numbers");
            return make_float(fmod(as_double(args[0]), as_double(args[1])));
        }
        case B_EXP: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "exp expects a number");
            return make_float(exp(as_double(args[0])));
        }
        case B_LOG: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "log expects a number");
            return make_float(log(as_double(args[0])));
        }
        case B_LOG2: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "log2 expects a number");
            return make_float(log2(as_double(args[0])));
        }
        case B_LOG10: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "log10 expects a number");
            return make_float(log10(as_double(args[0])));
        }
        case B_SIN: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "sin expects a number");
            return make_float(sin(as_double(args[0])));
        }
        case B_COS: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "cos expects a number");
            return make_float(cos(as_double(args[0])));
        }
        case B_TAN: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "tan expects a number");
            return make_float(tan(as_double(args[0])));
        }
        case B_ASIN: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "asin expects a number");
            return make_float(asin(as_double(args[0])));
        }
        case B_ACOS: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "acos expects a number");
            return make_float(acos(as_double(args[0])));
        }
        case B_ATAN: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "atan expects a number");
            return make_float(atan(as_double(args[0])));
        }
        case B_ATAN2: {
            check_arity(fn->name, 2, n, line);
            if (!is_numeric(args[0]) || !is_numeric(args[1])) rt_error(line, "atan2 expects numbers");
            return make_float(atan2(as_double(args[0]), as_double(args[1])));
        }
        case B_SINH: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "sinh expects a number");
            return make_float(sinh(as_double(args[0])));
        }
        case B_COSH: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "cosh expects a number");
            return make_float(cosh(as_double(args[0])));
        }
        case B_TANH: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "tanh expects a number");
            return make_float(tanh(as_double(args[0])));
        }
        case B_EFFECTS: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_FUNC) rt_error(line, "effects expects a function");
            Func *f = args[0].as.func;
            Array *out = array_new(f->fail_count ? f->fail_count : 1);
            for (size_t i = 0; i < f->fail_count; i++) array_push(out, make_string(f->fails[i]));
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_RAND: {
            check_arity(fn->name, 0, n, line);
            ensure_rand_seeded();
            return make_float((double)rand() / ((double)RAND_MAX + 1.0));
        }
        case B_RAND_INT: {
            check_arity(fn->name, 2, n, line);
            ensure_rand_seeded();
            if (args[0].kind != VAL_INT || args[1].kind != VAL_INT) rt_error(line, "rand_int expects ints");
            long long lo = args[0].as.integer, hi = args[1].as.integer;
            if (hi <= lo) rt_error(line, "rand_int: require lo < hi");
            return make_int(lo + (long long)(rand() % (int)(hi - lo)));
        }
        case B_SRAND: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "srand expects int");
            srand((unsigned int)args[0].as.integer);
            g_rand_seeded = 1;
            return make_nil();
        }
        case B_NOW: {
            check_arity(fn->name, 0, n, line);
            return make_int((long long)time(NULL));
        }
        case B_SIGN: {
            check_arity(fn->name, 1, n, line);
            if (!is_numeric(args[0])) rt_error(line, "sign expects a number");
            double x = as_double(args[0]);
            return make_int(x > 0 ? 1 : (x < 0 ? -1 : 0));
        }
        case B_GCD: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT || args[1].kind != VAL_INT) rt_error(line, "gcd expects ints");
            long long a = args[0].as.integer, b = args[1].as.integer;
            if (a < 0) a = -a;
            if (b < 0) b = -b;
            while (b != 0) { long long t = a % b; a = b; b = t; }
            return make_int(a);
        }
        case B_LCM: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT || args[1].kind != VAL_INT) rt_error(line, "lcm expects ints");
            long long a = args[0].as.integer, b = args[1].as.integer;
            if (a == 0 || b == 0) return make_int(0);
            long long aa = a < 0 ? -a : a, bb = b < 0 ? -b : b;
            long long g = aa, h = bb;
            while (h != 0) { long long t = g % h; g = h; h = t; }
            return make_int((aa / g) * bb);
        }
        case B_SET: {
            check_arity(fn->name, 3, n, line);
            Value arr = require_array("set", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "set: index must be int");
            long long len = (long long)arr.as.array->len;
            long long idx = args[1].as.integer;
            if (idx < 0) idx = len + idx;
            if (idx < 0 || idx >= len) rt_error(line, "set: index %lld out of bounds (length %lld)", args[1].as.integer, len);
            arr.as.array->items[idx] = args[2];
            return make_nil();
        }
        case B_REMOVE_VALUE: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("remove_value", args[0], line);
            Array *a = arr.as.array;
            long long len = (long long)a->len;
            for (long long i = 0; i < len; i++) {
                if (value_equals(a->items[i], args[1])) {
                    for (long long j = i; j < len - 1; j++) a->items[j] = a->items[j + 1];
                    a->len--;
                    return make_bool(1);
                }
            }
            return make_bool(0);
        }
        case B_COMPACT: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("compact", args[0], line);
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value it = arr.as.array->items[i];
                if (it.kind == VAL_NIL) continue;
                array_push(out, it);
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_CARTESIAN: {
            check_arity(fn->name, 2, n, line);
            Value a = require_array("cartesian", args[0], line);
            Value b = require_array("cartesian", args[1], line);
            size_t la = a.as.array->len, lb = b.as.array->len;
            size_t count = la * lb;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = count ? count : 1; out->len = count; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            size_t k = 0;
            for (size_t i = 0; i < la; i++) for (size_t j = 0; j < lb; j++) {
                Array *pair = array_new(2); pair->len = 2;
                pair->items[0] = a.as.array->items[i]; pair->items[1] = b.as.array->items[j];
                Value pv; pv.kind = VAL_ARRAY; pv.as.array = pair; out->items[k++] = pv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_TRANSPOSE: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("transpose", args[0], line);
            size_t rows = arr.as.array->len;
            size_t cols = 0;
            for (size_t i = 0; i < rows; i++) {
                Value row = arr.as.array->items[i];
                if (row.kind != VAL_ARRAY) rt_error(line, "transpose: expected array of arrays");
                if (row.as.array->len > cols) cols = row.as.array->len;
            }
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = cols ? cols : 1; out->len = cols; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t c = 0; c < cols; c++) {
                Array *newrow = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                newrow->cap = rows ? rows : 1; newrow->len = rows; newrow->items = (Value *)arena_alloc(g_arena, newrow->cap * sizeof(Value));
                for (size_t r = 0; r < rows; r++) {
                    Value row = arr.as.array->items[r];
                    newrow->items[r] = (c < row.as.array->len) ? row.as.array->items[c] : make_nil();
                }
                Value rv; rv.kind = VAL_ARRAY; rv.as.array = newrow; out->items[c] = rv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_UPDATE: {
            check_arity(fn->name, 3, n, line);
            Value arr = require_array("update", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "update: index must be int");
            if (args[2].kind != VAL_FUNC) rt_error(line, "update: third arg must be a function");
            long long len = (long long)arr.as.array->len;
            long long idx = args[1].as.integer;
            if (idx < 0) idx = len + idx;
            if (idx < 0 || idx >= len) rt_error(line, "update: index %lld out of bounds (length %lld)", args[1].as.integer, len);
            Value cur = arr.as.array->items[idx];
            arr.as.array->items[idx] = call_func(args[2].as.func, &cur, 1, line);
            return make_nil();
        }
        case B_ROTATE: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("rotate", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "rotate: shift must be int");
            long long len = (long long)arr.as.array->len;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = len ? (size_t)len : 1; out->len = (size_t)len; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            if (len > 0) {
                long long shift = args[1].as.integer % len; if (shift < 0) shift += len;
                for (long long i = 0; i < len; i++) out->items[i] = arr.as.array->items[(size_t)((i + shift) % len)];
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_SWAP: {
            check_arity(fn->name, 3, n, line);
            Value arr = require_array("swap", args[0], line);
            if (args[1].kind != VAL_INT || args[2].kind != VAL_INT) rt_error(line, "swap: indices must be int");
            long long len = (long long)arr.as.array->len;
            long long i = args[1].as.integer, j = args[2].as.integer;
            if (i < 0) i = len + i;
            if (j < 0) j = len + j;
            if (i < 0 || i >= len || j < 0 || j >= len) rt_error(line, "swap: index out of bounds (length %lld)", len);
            Value tmp = arr.as.array->items[i]; arr.as.array->items[i] = arr.as.array->items[j]; arr.as.array->items[j] = tmp;
            return make_nil();
        }
        case B_INTERLEAVE: {
            check_arity(fn->name, 2, n, line);
            Value a = require_array("interleave", args[0], line);
            Value b = require_array("interleave", args[1], line);
            size_t la = a.as.array->len, lb = b.as.array->len;
            size_t count = la + lb;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = count ? count : 1; out->len = count; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            size_t k = 0, m = la < lb ? la : lb;
            for (size_t i = 0; i < m; i++) { out->items[k++] = a.as.array->items[i]; out->items[k++] = b.as.array->items[i]; }
            for (size_t i = m; i < la; i++) out->items[k++] = a.as.array->items[i];
            for (size_t i = m; i < lb; i++) out->items[k++] = b.as.array->items[i];
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_WINDOW: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("window", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "window: size must be int");
            long long size = args[1].as.integer;
            if (size <= 0) rt_error(line, "window: size must be > 0");
            size_t len = arr.as.array->len;
            size_t count = len >= (size_t)size ? len - (size_t)size + 1 : 0;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = count ? count : 1; out->len = count; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < count; i++) {
                Array *sub = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                sub->cap = (size_t)size; sub->len = (size_t)size; sub->items = (Value *)arena_alloc(g_arena, (size_t)size * sizeof(Value));
                for (size_t j = 0; j < (size_t)size; j++) sub->items[j] = arr.as.array->items[i + j];
                Value sv; sv.kind = VAL_ARRAY; sv.as.array = sub; out->items[i] = sv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_GROUP_BY:
        case B_COUNT_BY: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            int want_group = fn->builtin_id == B_GROUP_BY;
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                Value key = call_func(f, &a1, 1, line);
                if (!is_numeric(key) && key.kind != VAL_STRING) rt_error(line, "%s: keyfunc must return number or string", fn->name);
                int found = -1;
                for (size_t j = 0; j < out->len; j++) { Value pair = out->items[j]; if (value_equals(pair.as.array->items[0], key)) { found = (int)j; break; } }
                if (found < 0) {
                    Array *pair = array_new(2); pair->len = 2;
                    pair->items[0] = key;
                    if (want_group) { Array *grp = array_new(4); Value gv; gv.kind = VAL_ARRAY; gv.as.array = grp; pair->items[1] = gv; }
                    else pair->items[1] = make_int(0);
                    Value pv; pv.kind = VAL_ARRAY; pv.as.array = pair;
                    array_push(out, pv); found = (int)out->len - 1;
                }
                Array *pair = out->items[found].as.array;
                if (want_group) {
                    Array *grp = pair->items[1].as.array;
                    array_push(grp, a1);
                } else {
                    pair->items[1] = make_int(pair->items[1].as.integer + 1);
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_PAIRWISE: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("pairwise", args[0], line);
            size_t len = arr.as.array->len;
            size_t count = len >= 2 ? len - 1 : 0;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = count ? count : 1; out->len = count; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < count; i++) {
                Array *pair = array_new(2); pair->len = 2;
                pair->items[0] = arr.as.array->items[i]; pair->items[1] = arr.as.array->items[i + 1];
                Value pv; pv.kind = VAL_ARRAY; pv.as.array = pair; out->items[i] = pv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_SCAN: {
            check_arity(fn->name, 3, n, line);
            Value arr = require_array("scan", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "scan: second arg must be a function");
            Func *f = args[1].as.func;
            size_t len = arr.as.array->len;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = len + 1; out->len = 0; out->items = (Value *)arena_alloc(g_arena, (len + 1) * sizeof(Value));
            Value acc = args[2]; out->items[out->len++] = acc;
            for (size_t i = 0; i < len; i++) { Value a2[2]; a2[0] = acc; a2[1] = arr.as.array->items[i]; acc = call_func(f, a2, 2, line); out->items[out->len++] = acc; }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_TAKE_WHILE:
        case B_DROP_WHILE: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            size_t len = arr.as.array->len;
            size_t count = 0;
            int want_take = fn->builtin_id == B_TAKE_WHILE;
            if (want_take) {
                while (count < len) { Value a1 = arr.as.array->items[count]; if (!value_truthy(call_func(f, &a1, 1, line))) break; count++; }
            } else {
                while (count < len) { Value a1 = arr.as.array->items[count]; if (!value_truthy(call_func(f, &a1, 1, line))) break; count++; }
            }
            size_t start = want_take ? 0 : count;
            size_t outlen = want_take ? count : (len - count);
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = outlen ? outlen : 1; out->len = outlen; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < outlen; i++) out->items[i] = arr.as.array->items[start + i];
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_MIN_BY:
        case B_MAX_BY: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            if (arr.as.array->len == 0) rt_error(line, "%s: empty array", fn->name);
            int want_min = fn->builtin_id == B_MIN_BY;
            size_t best_i = 0; int have = 0; double best_d = 0;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                Value key = call_func(f, &a1, 1, line);
                if (!is_numeric(key)) rt_error(line, "%s: keyfunc must return a number", fn->name);
                double d = as_double(key);
                if (!have) { best_i = i; best_d = d; have = 1; }
                else if (want_min ? (d < best_d) : (d > best_d)) { best_i = i; best_d = d; }
            }
            
            return arr.as.array->items[best_i];
        }
        case B_REJECT: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("reject", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "reject: second arg must be a function");
            Func *f = args[1].as.func;
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                if (!value_truthy(call_func(f, &a1, 1, line))) {
                    array_push(out, a1);
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_PARTITION: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("partition", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "partition: second arg must be a function");
            Func *f = args[1].as.func;
            Array *yes = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            Array *no = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            size_t cap = 8;
            yes->items = (Value *)arena_alloc(g_arena, cap * sizeof(Value)); yes->cap = cap; yes->len = 0;
            no->items = (Value *)arena_alloc(g_arena, cap * sizeof(Value)); no->cap = cap; no->len = 0;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                Array *dst = value_truthy(call_func(f, &a1, 1, line)) ? yes : no;
                array_push(dst, a1);
            }
            Value yv; yv.kind = VAL_ARRAY; yv.as.array = yes;
            Value nv; nv.kind = VAL_ARRAY; nv.as.array = no;
            Array *pair = array_new(2); pair->len = 2;
            pair->items[0] = yv; pair->items[1] = nv;
            Value v; v.kind = VAL_ARRAY; v.as.array = pair; return v;
        }
        case B_FLAT_MAP: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("flat_map", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "flat_map: second arg must be a function");
            Func *f = args[1].as.func;
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                Value r = call_func(f, &a1, 1, line);
                if (r.kind == VAL_ARRAY) {
                    for (size_t j = 0; j < r.as.array->len; j++) {
                        array_push(out, r.as.array->items[j]);
                    }
                } else {
                    array_push(out, r);
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_SORT_BY: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("sort_by", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "sort_by: second arg must be a function");
            Func *f = args[1].as.func;
            size_t len = arr.as.array->len;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = len ? len : 1; out->len = len; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            Value *keys = (Value *)arena_alloc(g_arena, (len ? len : 1) * sizeof(Value));
            int numeric = len > 0, stringy = len > 0;
            for (size_t i = 0; i < len; i++) {
                out->items[i] = arr.as.array->items[i];
                Value a1 = arr.as.array->items[i];
                keys[i] = call_func(f, &a1, 1, line);
                if (!is_numeric(keys[i])) numeric = 0;
                if (keys[i].kind != VAL_STRING) stringy = 0;
            }
            if (len > 0 && !numeric && !stringy) rt_error(line, "sort_by: keys must all be numbers or all strings");
            /* stable insertion sort */
            for (size_t i = 1; i < len; i++) {
                Value kv = keys[i]; Value vv = out->items[i]; size_t j = i;
                while (j > 0) {
                    int swap;
                    if (numeric) swap = as_double(keys[j - 1]) > as_double(kv);
                    else swap = strcmp(keys[j - 1].as.string, kv.as.string) > 0;
                    if (!swap) break;
                    keys[j] = keys[j - 1]; out->items[j] = out->items[j - 1]; j--;
                }
                keys[j] = kv; out->items[j] = vv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_FIND:
        case B_FIND_INDEX: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                if (value_truthy(call_func(f, &a1, 1, line)))
                    return fn->builtin_id == B_FIND ? a1 : make_int((long long)i);
            }
            return fn->builtin_id == B_FIND ? make_nil() : make_int(-1);
        }
        case B_ANY:
        case B_ALL: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            int want_any = fn->builtin_id == B_ANY;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                int truthy = value_truthy(call_func(f, &a1, 1, line));
                if (want_any && truthy) return make_bool(1);
                if (!want_any && !truthy) return make_bool(0);
            }
            return make_bool(want_any ? 0 : 1);
        }
        case B_NONE: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                if (value_truthy(call_func(f, &a1, 1, line))) return make_bool(0);
            }
            return make_bool(1);
        }
        case B_COUNT_IF: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            long long count = 0;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                if (value_truthy(call_func(f, &a1, 1, line))) count++;
            }
            return make_int(count);
        }
        case B_FOR_EACH: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "%s: second arg must be a function", fn->name);
            Func *f = args[1].as.func;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                call_func(f, &a1, 1, line);
            }
            return make_nil();
        }
        case B_IDENTITY:
            check_arity(fn->name, 1, n, line);
            return args[0];
        case B_MAP: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("map", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "map: second arg must be a function");
            Func *f = args[1].as.func;
            size_t len = arr.as.array->len;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = len ? len : 1; out->len = len; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < len; i++) { Value a1 = arr.as.array->items[i]; out->items[i] = call_func(f, &a1, 1, line); }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_FILTER: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("filter", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "filter: second arg must be a function");
            Func *f = args[1].as.func;
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value a1 = arr.as.array->items[i];
                if (value_truthy(call_func(f, &a1, 1, line))) {
                    array_push(out, a1);
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_REDUCE: {
            check_arity(fn->name, 3, n, line);
            Value arr = require_array("reduce", args[0], line);
            if (args[1].kind != VAL_FUNC) rt_error(line, "reduce: second arg must be a function");
            Func *f = args[1].as.func;
            Value acc = args[2];
            for (size_t i = 0; i < arr.as.array->len; i++) { Value a2[2]; a2[0] = acc; a2[1] = arr.as.array->items[i]; acc = call_func(f, a2, 2, line); }
            return acc;
        }
        case B_APPLY: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_FUNC) rt_error(line, "apply: first arg must be a function");
            Value arr = require_array("apply", args[1], line);
            return call_func(args[0].as.func, arr.as.array->items, arr.as.array->len, line);
        }
        case B_ZIP: {
            check_arity(fn->name, 2, n, line);
            Value a = require_array("zip", args[0], line);
            Value b = require_array("zip", args[1], line);
            size_t la = a.as.array->len, lb = b.as.array->len;
            size_t count = la < lb ? la : lb;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = count ? count : 1; out->len = count; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < count; i++) {
                Array *pair = array_new(2); pair->len = 2;
                pair->items[0] = a.as.array->items[i]; pair->items[1] = b.as.array->items[i];
                Value pv; pv.kind = VAL_ARRAY; pv.as.array = pair; out->items[i] = pv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_ENUMERATE: {
            check_arity(fn->name, 1, n, line);
            Value a = require_array("enumerate", args[0], line);
            size_t len = a.as.array->len;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = len ? len : 1; out->len = len; out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < len; i++) {
                Array *pair = array_new(2); pair->len = 2;
                pair->items[0] = make_int((long long)i); pair->items[1] = a.as.array->items[i];
                Value pv; pv.kind = VAL_ARRAY; pv.as.array = pair; out->items[i] = pv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_FREQUENCIES: {
            check_arity(fn->name, 1, n, line);
            Value a = require_array("frequencies", args[0], line);
            Array *out = array_new(8);
            for (size_t i = 0; i < a.as.array->len; i++) {
                Value key = a.as.array->items[i];
                /* find existing [key,count] */
                int found = -1;
                for (size_t j = 0; j < out->len; j++) {
                    Value pair = out->items[j];
                    if (pair.kind == VAL_ARRAY && pair.as.array->len == 2 && value_equals(pair.as.array->items[0], key)) { found = (int)j; break; }
                }
                if (found >= 0) {
                    Value pair = out->items[found];
                    pair.as.array->items[1] = make_int(pair.as.array->items[1].as.integer + 1);
                } else {
                    Array *pair = array_new(2); pair->len = 2;
                    pair->items[0] = key; pair->items[1] = make_int(1);
                    Value pv; pv.kind = VAL_ARRAY; pv.as.array = pair;
                    array_push(out, pv);
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_TAKE:
        case B_DROP: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array(fn->name, args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "%s: count must be int", fn->name);
            long long len = (long long)arr.as.array->len;
            long long k = args[1].as.integer; if (k < 0) k = 0;
            size_t start, count;
            if (fn->builtin_id == B_TAKE) { start = 0; count = (size_t)(k > len ? len : k); }
            else { long long s = k > len ? len : k; start = (size_t)s; count = (size_t)(len - s); }
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = count ? count : 1; out->len = count;
            out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < count; i++) out->items[i] = arr.as.array->items[start + i];
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_SHUFFLE: {
            check_arity(fn->name, 1, n, line);
            ensure_rand_seeded();
            Value arr = require_array("shuffle", args[0], line);
            size_t len = arr.as.array->len;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = len ? len : 1; out->len = len;
            out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < len; i++) out->items[i] = arr.as.array->items[i];
            /* Fisher-Yates */
            for (size_t i = len; i > 1; i--) { size_t j = (size_t)(rand() % (int)i); Value tmp = out->items[i-1]; out->items[i-1] = out->items[j]; out->items[j] = tmp; }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_PICK: {
            check_arity(fn->name, 1, n, line);
            ensure_rand_seeded();
            Value arr = require_array("pick", args[0], line);
            if (arr.as.array->len == 0) rt_error(line, "pick: empty array");
            return arr.as.array->items[(size_t)(rand() % (int)arr.as.array->len)];
        }
        case B_CHUNK: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("chunk", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "chunk: size must be int");
            long long size = args[1].as.integer;
            if (size <= 0) rt_error(line, "chunk: size must be > 0");
            size_t len = arr.as.array->len;
            size_t nchunks = (len + (size_t)size - 1) / (size_t)size;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = nchunks ? nchunks : 1; out->len = nchunks;
            out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t c = 0; c < nchunks; c++) {
                size_t start = c * (size_t)size;
                size_t cnt = len - start; if (cnt > (size_t)size) cnt = (size_t)size;
                Array *sub = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                sub->cap = cnt ? cnt : 1; sub->len = cnt; sub->items = (Value *)arena_alloc(g_arena, sub->cap * sizeof(Value));
                for (size_t i = 0; i < cnt; i++) sub->items[i] = arr.as.array->items[start + i];
                Value sv; sv.kind = VAL_ARRAY; sv.as.array = sub; out->items[c] = sv;
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_CONCAT: {
            check_arity(fn->name, 2, n, line);
            Value a = require_array("concat", args[0], line);
            Value b = require_array("concat", args[1], line);
            size_t la = a.as.array->len, lb = b.as.array->len;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = (la + lb) ? (la + lb) : 1; out->len = la + lb;
            out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < la; i++) out->items[i] = a.as.array->items[i];
            for (size_t i = 0; i < lb; i++) out->items[la + i] = b.as.array->items[i];
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_SUM: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("sum", args[0], line);
            int all_int = 1; long long isum = 0; double fsum = 0.0;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value it = arr.as.array->items[i];
                if (!is_numeric(it)) rt_error(line, "sum: array contains non-number");
                if (it.kind != VAL_INT) all_int = 0;
                isum += (it.kind == VAL_INT) ? it.as.integer : (long long)it.as.number;
                fsum += as_double(it);
            }
            if (all_int) return make_int(isum);
            return make_float(fsum);
        }
        case B_IS_NULL:
            check_arity(fn->name, 1, n, line);
            return make_bool(args[0].kind == VAL_NIL);
        case B_IS_INT: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_INT);
        case B_IS_FLOAT: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_FLOAT);
        case B_IS_NUMBER: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_INT || args[0].kind == VAL_FLOAT);
        case B_IS_BOOL: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_BOOL);
        case B_IS_STRING: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_STRING);
        case B_IS_ARRAY: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_ARRAY);
        case B_IS_FUNC: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_FUNC);
        case B_IS_STRUCT: check_arity(fn->name, 1, n, line); return make_bool(args[0].kind == VAL_STRUCT);
        case B_IS_ALPHA: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("is_alpha", args[0], line);
            size_t len = strlen(s.as.string);
            if (len == 0) return make_bool(0);
            for (size_t i = 0; i < len; i++) if (!isalpha((unsigned char)s.as.string[i])) return make_bool(0);
            return make_bool(1);
        }
        case B_IS_DIGIT: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("is_digit", args[0], line);
            size_t len = strlen(s.as.string);
            if (len == 0) return make_bool(0);
            for (size_t i = 0; i < len; i++) if (!isdigit((unsigned char)s.as.string[i])) return make_bool(0);
            return make_bool(1);
        }
        case B_IS_NUMERIC: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("is_numeric", args[0], line);
            size_t len = strlen(s.as.string);
            if (len == 0) return make_bool(0);
            for (size_t i = 0; i < len; i++) if (!isdigit((unsigned char)s.as.string[i])) return make_bool(0);
            return make_bool(1);
        }
        case B_IS_SPACE: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("is_space", args[0], line);
            size_t len = strlen(s.as.string);
            if (len == 0) return make_bool(0);
            for (size_t i = 0; i < len; i++) if (!isspace((unsigned char)s.as.string[i])) return make_bool(0);
            return make_bool(1);
        }
        case B_IS_ALNUM: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("is_alnum", args[0], line);
            size_t len = strlen(s.as.string);
            if (len == 0) return make_bool(0);
            for (size_t i = 0; i < len; i++) if (!isalnum((unsigned char)s.as.string[i])) return make_bool(0);
            return make_bool(1);
        }
        case B_IS_UPPER: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("is_upper", args[0], line);
            size_t len = strlen(s.as.string);
            if (len == 0) return make_bool(0);
            int has = 0;
            for (size_t i = 0; i < len; i++) { unsigned char c = (unsigned char)s.as.string[i]; if (islower(c)) return make_bool(0); if (isupper(c)) has = 1; }
            return make_bool(has);
        }
        case B_IS_LOWER: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("is_lower", args[0], line);
            size_t len = strlen(s.as.string);
            if (len == 0) return make_bool(0);
            int has = 0;
            for (size_t i = 0; i < len; i++) { unsigned char c = (unsigned char)s.as.string[i]; if (isupper(c)) return make_bool(0); if (islower(c)) has = 1; }
            return make_bool(has);
        }
        case B_CHARS: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("chars", args[0], line);
            size_t len = strlen(s.as.string);
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->items = (Value *)arena_alloc(g_arena, (len ? len : 1) * sizeof(Value));
            out->cap = len ? len : 1; out->len = len;
            for (size_t i = 0; i < len; i++) out->items[i] = make_string(arena_strndup(g_arena, s.as.string + i, 1));
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_COUNT_ELEM: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind == VAL_STRING) {
                Value needle = require_string("count", args[1], line);
                const char *hay = args[0].as.string;
                const char *nd = needle.as.string;
                size_t nlen = strlen(nd);
                if (nlen == 0) return make_int((long long)strlen(hay) + 1);
                long long c = 0;
                const char *p = hay;
                while ((p = strstr(p, nd)) != NULL) { c++; p += nlen; }
                return make_int(c);
            }
            Value arr = require_array("count", args[0], line);
            long long c = 0;
            for (size_t i = 0; i < arr.as.array->len; i++) if (value_equals(arr.as.array->items[i], args[1])) c++;
            return make_int(c);
        }
        case B_UNIQUE: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("unique", args[0], line);
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value it = arr.as.array->items[i];
                int seen = 0;
                for (size_t j = 0; j < out->len; j++) if (value_equals(out->items[j], it)) { seen = 1; break; }
                if (!seen) {
                    array_push(out, it);
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_PRODUCT: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("product", args[0], line);
            int all_int = 1; long long iprod = 1; double fprod = 1.0;
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value it = arr.as.array->items[i];
                if (!is_numeric(it)) rt_error(line, "product: array contains non-number");
                if (it.kind != VAL_INT) all_int = 0;
                iprod *= (it.kind == VAL_INT) ? it.as.integer : (long long)it.as.number;
                fprod *= as_double(it);
            }
            if (all_int) return make_int(iprod);
            return make_float(fprod);
        }
        case B_AVERAGE: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("average", args[0], line);
            size_t len = arr.as.array->len;
            if (len == 0) rt_error(line, "average: empty array");
            double sum = 0.0;
            for (size_t i = 0; i < len; i++) { Value it = arr.as.array->items[i]; if (!is_numeric(it)) rt_error(line, "average: array contains non-number"); sum += as_double(it); }
            return make_float(sum / (double)len);
        }
        case B_MEDIAN: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("median", args[0], line);
            size_t len = arr.as.array->len;
            if (len == 0) rt_error(line, "median: empty array");
            Value *tmp = (Value *)arena_alloc(g_arena, len * sizeof(Value));
            for (size_t i = 0; i < len; i++) { Value it = arr.as.array->items[i]; if (!is_numeric(it)) rt_error(line, "median: array contains non-number"); tmp[i] = it; }
            /* insertion sort numeric */
            for (size_t i = 1; i < len; i++) { Value k = tmp[i]; size_t j = i; while (j > 0 && as_double(tmp[j-1]) > as_double(k)) { tmp[j] = tmp[j-1]; j--; } tmp[j] = k; }
            if (len % 2 == 1) return make_float(as_double(tmp[len / 2]));
            return make_float((as_double(tmp[len/2 - 1]) + as_double(tmp[len/2])) / 2.0);
        }
        case B_VARIANCE:
        case B_STDEV: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array(fn->name, args[0], line);
            size_t len = arr.as.array->len;
            if (len == 0) rt_error(line, "%s: empty array", fn->name);
            double sum = 0.0;
            for (size_t i = 0; i < len; i++) { Value it = arr.as.array->items[i]; if (!is_numeric(it)) rt_error(line, "%s: array contains non-number", fn->name); sum += as_double(it); }
            double mean = sum / (double)len;
            double sq = 0.0;
            for (size_t i = 0; i < len; i++) { double d = as_double(arr.as.array->items[i]) - mean; sq += d * d; }
            double var = sq / (double)len;
            return make_float(fn->builtin_id == B_STDEV ? sqrt(var) : var);
        }
        case B_MODE: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("mode", args[0], line);
            size_t len = arr.as.array->len;
            if (len == 0) rt_error(line, "mode: empty array");
            size_t best_count = 0; Value best = make_nil();
            for (size_t i = 0; i < len; i++) {
                Value cand = arr.as.array->items[i];
                size_t cnt = 0;
                for (size_t k = 0; k < len; k++) if (value_equals(arr.as.array->items[k], cand)) cnt++;
                if (cnt > best_count) { best_count = cnt; best = cand; } /* strict > keeps first-occurrence on ties */
            }
            return best;
        }
        case B_SAMPLE_VARIANCE:
        case B_SAMPLE_STDEV: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array(fn->name, args[0], line);
            size_t len = arr.as.array->len;
            if (len < 2) rt_error(line, "%s: need at least 2 elements", fn->name);
            double sum = 0.0;
            for (size_t i = 0; i < len; i++) { Value it = arr.as.array->items[i]; if (!is_numeric(it)) rt_error(line, "%s: array contains non-number", fn->name); sum += as_double(it); }
            double mean = sum / (double)len;
            double sq = 0.0;
            for (size_t i = 0; i < len; i++) { double d = as_double(arr.as.array->items[i]) - mean; sq += d * d; }
            double var = sq / (double)(len - 1); /* sample (Bessel correction) */
            return make_float(fn->builtin_id == B_SAMPLE_STDEV ? sqrt(var) : var);
        }
        case B_PERCENTILE: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("percentile", args[0], line);
            if (!is_numeric(args[1])) rt_error(line, "percentile: p must be a number");
            size_t len = arr.as.array->len;
            if (len == 0) rt_error(line, "percentile: empty array");
            double p = as_double(args[1]);
            if (p < 0.0 || p > 100.0) rt_error(line, "percentile: p must be 0..100");
            Value *tmp = (Value *)arena_alloc(g_arena, len * sizeof(Value));
            for (size_t i = 0; i < len; i++) { Value it = arr.as.array->items[i]; if (!is_numeric(it)) rt_error(line, "percentile: array contains non-number"); tmp[i] = it; }
            for (size_t i = 1; i < len; i++) { Value k = tmp[i]; size_t j = i; while (j > 0 && as_double(tmp[j-1]) > as_double(k)) { tmp[j] = tmp[j-1]; j--; } tmp[j] = k; }
            if (len == 1) return make_float(as_double(tmp[0]));
            double rank = (p / 100.0) * (double)(len - 1);
            size_t lo = (size_t)rank; size_t hi = lo + 1; if (hi > len - 1) hi = len - 1;
            double frac = rank - (double)lo;
            double v = as_double(tmp[lo]) + frac * (as_double(tmp[hi]) - as_double(tmp[lo]));
            return make_float(v);
        }
        case B_IQR: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("iqr", args[0], line);
            size_t len = arr.as.array->len;
            if (len == 0) rt_error(line, "iqr: empty array");
            Value *tmp = (Value *)arena_alloc(g_arena, len * sizeof(Value));
            for (size_t i = 0; i < len; i++) { Value it = arr.as.array->items[i]; if (!is_numeric(it)) rt_error(line, "iqr: array contains non-number"); tmp[i] = it; }
            for (size_t i = 1; i < len; i++) { Value k = tmp[i]; size_t j = i; while (j > 0 && as_double(tmp[j-1]) > as_double(k)) { tmp[j] = tmp[j-1]; j--; } tmp[j] = k; }
            double q1, q3;
            if (len == 1) { q1 = q3 = as_double(tmp[0]); }
            else {
                /* Q1 = percentile 25, Q3 = percentile 75 (linear interp) */
                double r1 = 0.25 * (double)(len - 1), r3 = 0.75 * (double)(len - 1);
                size_t lo1 = (size_t)r1, hi1 = lo1 + 1; if (hi1 > len - 1) hi1 = len - 1; double f1 = r1 - (double)lo1;
                size_t lo3 = (size_t)r3, hi3 = lo3 + 1; if (hi3 > len - 1) hi3 = len - 1; double f3 = r3 - (double)lo3;
                q1 = as_double(tmp[lo1]) + f1 * (as_double(tmp[hi1]) - as_double(tmp[lo1]));
                q3 = as_double(tmp[lo3]) + f3 * (as_double(tmp[hi3]) - as_double(tmp[lo3]));
            }
            return make_float(q3 - q1);
        }
        case B_ZSCORE:
        case B_NORMALIZE: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array(fn->name, args[0], line);
            size_t len = arr.as.array->len;
            if (len == 0) rt_error(line, "%s: empty array", fn->name);
            /* validate numeric + gather */
            Value *tmp = (Value *)arena_alloc(g_arena, len * sizeof(Value));
            double minv = 0, maxv = 0, sum = 0.0;
            for (size_t i = 0; i < len; i++) {
                Value it = arr.as.array->items[i]; if (!is_numeric(it)) rt_error(line, "%s: array contains non-number", fn->name);
                tmp[i] = it; double d = as_double(it); sum += d;
                if (i == 0) { minv = maxv = d; } else { if (d < minv) minv = d; if (d > maxv) maxv = d; }
            }
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = len; out->len = len; out->items = (Value *)arena_alloc(g_arena, len * sizeof(Value));
            if (fn->builtin_id == B_ZSCORE) {
                double mean = sum / (double)len; double sq = 0.0;
                for (size_t i = 0; i < len; i++) { double d = as_double(tmp[i]) - mean; sq += d * d; }
                double stdev = sqrt(sq / (double)len);
                for (size_t i = 0; i < len; i++) out->items[i] = make_float(stdev == 0.0 ? 0.0 : (as_double(tmp[i]) - mean) / stdev);
            } else {
                double range = maxv - minv;
                for (size_t i = 0; i < len; i++) out->items[i] = make_float(range == 0.0 ? 0.0 : (as_double(tmp[i]) - minv) / range);
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_ORD: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("ord", args[0], line);
            if (s.as.string[0] == '\0') rt_error(line, "ord: empty string");
            return make_int((long long)(unsigned char)s.as.string[0]);
        }
        case B_CHR: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "chr expects int");
            long long code = args[0].as.integer;
            if (code < 1 || code > 255) rt_error(line, "chr: byte value must be in 1..255");
            char *out = (char *)arena_alloc(g_arena, 2);
            out[0] = (char)(unsigned char)code; out[1] = '\0';
            return make_string(out);
        }
        case B_PAD_LEFT:
        case B_PAD_RIGHT: {
            check_arity(fn->name, 3, n, line);
            Value s = require_string(fn->name, args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "%s: width must be int", fn->name);
            Value pad = require_string(fn->name, args[2], line);
            long long width = args[1].as.integer;
            size_t sl = strlen(s.as.string);
            if (width < 0 || (size_t)width <= sl) return s; /* nothing to pad */
            size_t need = (size_t)width - sl;
            size_t pl = strlen(pad.as.string);
            if (pl == 0) rt_error(line, "%s: pad string must not be empty", fn->name);
            char *padbuf = (char *)arena_alloc(g_arena, need + 1);
            for (size_t i = 0; i < need; i++) padbuf[i] = pad.as.string[i % pl];
            padbuf[need] = '\0';
            StrBuf sb; sb_init(&sb);
            if (fn->builtin_id == B_PAD_LEFT) { sb_append(&sb, padbuf); sb_append(&sb, s.as.string); }
            else { sb_append(&sb, s.as.string); sb_append(&sb, padbuf); }
            return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, ""));
        }
        case B_FLATTEN: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("flatten", args[0], line);
            Array *out = array_new(8);
            for (size_t i = 0; i < arr.as.array->len; i++) {
                Value it = arr.as.array->items[i];
                if (it.kind == VAL_ARRAY) {
                    for (size_t j = 0; j < it.as.array->len; j++) {
                        array_push(out, it.as.array->items[j]);
                    }
                } else {
                    array_push(out, it);
                }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_FIRST: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("first", args[0], line);
            if (arr.as.array->len == 0) rt_error(line, "first: empty array");
            return arr.as.array->items[0];
        }
        case B_LAST: {
            check_arity(fn->name, 1, n, line);
            Value arr = require_array("last", args[0], line);
            if (arr.as.array->len == 0) rt_error(line, "last: empty array");
            return arr.as.array->items[arr.as.array->len - 1];
        }
        case B_INSERT: {
            check_arity(fn->name, 3, n, line);
            Value arr = require_array("insert", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "insert: index must be int");
            Array *a = arr.as.array;
            long long idx = args[1].as.integer;
            long long len = (long long)a->len;
            if (idx < 0) idx = len + idx;
            if (idx < 0) idx = 0;
            if (idx > len) idx = len; /* clamp to allow append */
            if (a->len >= a->cap) {
                size_t newcap = a->cap ? a->cap * 2 : 4;
                Value *ni = (Value *)arena_alloc(g_arena, newcap * sizeof(Value));
                if (a->items) memcpy(ni, a->items, a->len * sizeof(Value));
                a->items = ni; a->cap = newcap;
            }
            for (long long i = len; i > idx; i--) a->items[i] = a->items[i - 1];
            a->items[idx] = args[2];
            a->len++;
            return make_nil();
        }
        case B_REMOVE: {
            check_arity(fn->name, 2, n, line);
            Value arr = require_array("remove", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "remove: index must be int");
            Array *a = arr.as.array;
            long long idx = args[1].as.integer;
            long long len = (long long)a->len;
            if (idx < 0) idx = len + idx;
            if (idx < 0 || idx >= len) rt_error(line, "remove: index %lld out of bounds (length %lld)", args[1].as.integer, len);
            Value removed = a->items[idx];
            for (long long i = idx; i < len - 1; i++) a->items[i] = a->items[i + 1];
            a->len--;
            return removed;
        }
        case B_ASSERT: {
            if (n < 1) rt_error(line, "assert expects at least 1 argument");
            if (!value_truthy(args[0])) {
                const char *msg = "assertion failed";
                if (n >= 2) { Value m = require_string("assert", args[1], line); msg = m.as.string; }
                rt_error(line, "%s", msg);
            }
            return make_nil();
        }
        case B_ASSERT_EQ: {
            check_arity(fn->name, 2, n, line);
            if (!value_equals(args[0], args[1])) {
                char *a = arena_string_of(args[0]);
                char *b = arena_string_of(args[1]);
                rt_error(line, "assert_eq failed: %s != %s", a, b);
            }
            return make_nil();
        }
        case B_PANIC: {
            check_arity(fn->name, 1, n, line);
            Value m = require_string("panic", args[0], line);
            rt_error(line, "%s", m.as.string);
            return make_nil();
        }
        case B_READ_LINE: {
            check_arity(fn->name, 0, n, line);
            size_t cap = 128;
            size_t len = 0;
            char *buf = (char *)malloc(cap);
            int c;
            while ((c = getchar()) != EOF && c != '\n') {
                if (len + 1 >= cap) { cap *= 2; buf = (char *)realloc(buf, cap); }
                buf[len++] = (char)c;
            }
            /* strip trailing \r */
            if (len > 0 && buf[len - 1] == '\r') len--;
            buf[len] = '\0';
            char *out = arena_strdup(g_arena, buf);
            free(buf);
            return make_string(out);
        }
        case B_READ_FILE: {
            check_arity(fn->name, 1, n, line);
            Value path = require_string("read_file", args[0], line);
            FILE *f = fopen(path.as.string, "rb");
            if (!f) rt_error(line, "read_file: cannot open '%s'", path.as.string);
            StrBuf sb; sb_init(&sb);
            char chunk[4096]; size_t got;
            while ((got = fread(chunk, 1, sizeof(chunk), f)) > 0) sb_append_n(&sb, chunk, got);
            fclose(f);
            return make_string(sb.buf ? sb.buf : arena_strdup(g_arena, ""));
        }
        case B_WRITE_FILE:
        case B_APPEND_FILE: {
            check_arity(fn->name, 2, n, line);
            Value path = require_string(fn->name, args[0], line);
            Value content = require_string(fn->name, args[1], line);
            const char *mode = fn->builtin_id == B_WRITE_FILE ? "wb" : "ab";
            FILE *f = fopen(path.as.string, mode);
            if (!f) return make_bool(0);
            size_t len = strlen(content.as.string);
            size_t wrote = len ? fwrite(content.as.string, 1, len, f) : 0;
            int ok = (wrote == len) && (fclose(f) == 0);
            return make_bool(ok);
        }
        case B_FILE_EXISTS: {
            check_arity(fn->name, 1, n, line);
            Value path = require_string("file_exists", args[0], line);
            FILE *f = fopen(path.as.string, "rb");
            if (f) { fclose(f); return make_bool(1); }
            return make_bool(0);
        }
        case B_READ_LINES: {
            check_arity(fn->name, 1, n, line);
            Value path = require_string("read_lines", args[0], line);
            FILE *f = fopen(path.as.string, "rb");
            if (!f) rt_error(line, "read_lines: cannot open '%s'", path.as.string);
            StrBuf sb; sb_init(&sb);
            char chunk[4096]; size_t got;
            while ((got = fread(chunk, 1, sizeof(chunk), f)) > 0) sb_append_n(&sb, chunk, got);
            fclose(f);
            /* split lines like `lines()` */
            Array *out = array_new(8);
            const char *base = sb.buf ? sb.buf : ""; const char *p = base;
            for (;;) {
                const char *nl = strchr(p, '\n');
                if (nl) { size_t len = (size_t)(nl - p); size_t eff = len; if (eff > 0 && p[eff-1]=='\r') eff--;
                    array_push(out, make_string(arena_strndup(g_arena, p, eff))); p = nl + 1; }
                else { size_t len = strlen(p); size_t eff = len; if (eff > 0 && p[eff-1]=='\r') eff--; int prev_nl = (p > base && p[-1]=='\n');
                    if (!(len == 0 && (p == base || prev_nl))) { array_push(out, make_string(arena_strndup(g_arena, p, eff))); }
                    break; }
            }
            Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
        }
        case B_GETENV: {
            check_arity(fn->name, 1, n, line);
            Value name = require_string("getenv", args[0], line);
            const char *val = getenv(name.as.string);
            if (!val) return make_nil();
            return make_string(arena_strdup(g_arena, val));
        }
        case B_CWD: {
            check_arity(fn->name, 0, n, line);
            return make_string(get_cwd_arena());
        }
        case B_WIN32_MSGBOX: {
            check_arity(fn->name, 2, n, line);
            Value title = require_string("win32_msgbox", args[0], line);
            Value text = require_string("win32_msgbox", args[1], line);
#ifdef _WIN32
            int r = MessageBoxA(NULL, text.as.string, title.as.string, MB_OK | MB_ICONINFORMATION);
            return make_int((long long)r);
#else
            (void)title; (void)text;
            rt_error(line, "win32_msgbox is only available on Windows");
#endif
        }
        case B_WIN32_SHELL_OPEN: {
            check_arity(fn->name, 1, n, line);
            Value path = require_string("win32_shell_open", args[0], line);
#ifdef _WIN32
            HINSTANCE r = ShellExecuteA(NULL, "open", path.as.string, NULL, NULL, SW_SHOWNORMAL);
            return make_bool(((INT_PTR)r) > 32);
#else
            (void)path;
            rt_error(line, "win32_shell_open is only available on Windows");
#endif
        }
        case B_SHA3_256: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("sha3_256", args[0], line);
            uint8_t out[32]; char hex[65];
            alpha_sha3_256((const uint8_t*)s.as.string, strlen(s.as.string), out);
            alpha_bytes_to_hex(out, 32, hex);
            return make_string(arena_strdup(g_arena, hex));
        }
        case B_SHA3_512: {
            check_arity(fn->name, 1, n, line);
            Value s = require_string("sha3_512", args[0], line);
            uint8_t out[64]; char hex[129];
            alpha_sha3_512((const uint8_t*)s.as.string, strlen(s.as.string), out);
            alpha_bytes_to_hex(out, 64, hex);
            return make_string(arena_strdup(g_arena, hex));
        }
        case B_SHAKE256: {
            check_arity(fn->name, 2, n, line);
            Value sv = require_string("shake256", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "shake256() outlen must be int");
            long long outlen = args[1].as.integer;
            if (outlen < 0 || outlen > 4096) rt_error(line, "shake256: outlen must be 0..4096");
            uint8_t *outb = (uint8_t*)arena_alloc(g_arena, (size_t)outlen);
            char *hex = (char*)arena_alloc(g_arena, (size_t)outlen * 2 + 1);
            alpha_shake256((const uint8_t*)sv.as.string, strlen(sv.as.string), outb, (size_t)outlen);
            alpha_bytes_to_hex(outb, (size_t)outlen, hex);
            return make_string(hex);
        }
        case B_TCP_CONNECT: {
            check_arity(fn->name, 3, n, line);
            Value host = require_string("tcp_connect", args[0], line);
            Value port = require_string("tcp_connect", args[1], line);
            if (args[2].kind != VAL_INT) rt_error(line, "tcp_connect() timeout_ms must be int");
            return make_int(alpha_tcp_connect(host.as.string, port.as.string, (int)args[2].as.integer));
        }
        case B_TCP_LISTEN: {
            check_arity(fn->name, 3, n, line);
            Value host = require_string("tcp_listen", args[0], line);
            Value port = require_string("tcp_listen", args[1], line);
            if (args[2].kind != VAL_INT) rt_error(line, "tcp_listen() backlog must be int");
            return make_int(alpha_tcp_listen(host.as.string, port.as.string, (int)args[2].as.integer));
        }
        case B_TCP_ACCEPT: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "tcp_accept() fd must be int");
            char peer[160]; peer[0]=0;
            long long cfd = alpha_tcp_accept(args[0].as.integer, peer, (int)sizeof(peer));
            /* return array [fd, peer] */
            Value arr; arr.kind = VAL_ARRAY; arr.as.array = array_new(2);
            array_push(arr.as.array, make_int(cfd));
            array_push(arr.as.array, make_string(arena_strdup(g_arena, peer)));
            return arr;
        }
        case B_TCP_SEND: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "tcp_send() fd must be int");
            Value data = require_string("tcp_send", args[1], line);
            return make_int(alpha_tcp_send(args[0].as.integer, data.as.string, (long long)strlen(data.as.string)));
        }
        case B_TCP_RECV: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "tcp_recv() fd must be int");
            if (args[1].kind != VAL_INT) rt_error(line, "tcp_recv() max_len must be int");
            long long maxlen = args[1].as.integer; if (maxlen < 0) maxlen = 0; if (maxlen > 65536) maxlen = 65536;
            char *buf = (char*)arena_alloc(g_arena, (size_t)maxlen + 1);
            long long n = alpha_tcp_recv(args[0].as.integer, buf, maxlen);
            if (n < 0) return make_nil();
            buf[n] = 0;
            return make_string(buf);
        }
        case B_TCP_CLOSE: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "tcp_close() fd must be int");
            return make_int(alpha_tcp_close(args[0].as.integer));
        }
        case B_UDP_SOCKET: {
            check_arity(fn->name, 0, n, line);
            return make_int(alpha_udp_socket());
        }
        case B_UDP_BIND: {
            check_arity(fn->name, 3, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "udp_bind() fd must be int");
            Value host = require_string("udp_bind", args[1], line);
            Value port = require_string("udp_bind", args[2], line);
            return make_int(alpha_udp_bind(args[0].as.integer, host.as.string, port.as.string));
        }
        case B_UDP_SENDTO: {
            check_arity(fn->name, 4, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "udp_sendto() fd must be int");
            Value host = require_string("udp_sendto", args[1], line);
            Value port = require_string("udp_sendto", args[2], line);
            Value data = require_string("udp_sendto", args[3], line);
            return make_int(alpha_udp_sendto(args[0].as.integer, host.as.string, port.as.string, data.as.string, (long long)strlen(data.as.string)));
        }
        case B_UDP_RECVFROM: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "udp_recvfrom() fd must be int");
            if (args[1].kind != VAL_INT) rt_error(line, "udp_recvfrom() max_len must be int");
            long long maxlen = args[1].as.integer; if (maxlen < 0) maxlen = 0; if (maxlen > 65536) maxlen = 65536;
            char *buf = (char*)arena_alloc(g_arena, (size_t)maxlen + 1);
            char host[128]={0}; char port[32]={0};
            long long n = alpha_udp_recvfrom(args[0].as.integer, buf, maxlen, host, (int)sizeof(host), port, (int)sizeof(port));
            if (n < 0) return make_nil();
            buf[n] = 0;
            Value arr; arr.kind = VAL_ARRAY; arr.as.array = array_new(4);
            array_push(arr.as.array, make_string(buf));
            array_push(arr.as.array, make_string(arena_strdup(g_arena, host)));
            array_push(arr.as.array, make_string(arena_strdup(g_arena, port)));
            return arr;
        }
        case B_DNS_RESOLVE: {
            check_arity(fn->name, 1, n, line);
            Value host = require_string("dns_resolve", args[0], line);
            char out[128]={0};
            if (alpha_resolve(host.as.string, out, (int)sizeof(out)) != 0) return make_nil();
            return make_string(arena_strdup(g_arena, out));
        }
        case B_SLEEP_MS: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "sleep_ms() ms must be int");
            long long ms = args[0].as.integer; if (ms < 0) ms = 0;
#ifdef _WIN32
            Sleep((DWORD)ms);
#else
            struct timespec ts; ts.tv_sec = (time_t)(ms / 1000); ts.tv_nsec = (long)((ms % 1000) * 1000000); nanosleep(&ts, NULL);
#endif
            return make_int(ms);
        }
        case B_CLOCK_MS: {
            check_arity(fn->name, 0, n, line);
#ifdef _WIN32
            return make_int((long long)GetTickCount64());
#else
            struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
            return make_int((long long)ts.tv_sec * 1000LL + (long long)ts.tv_nsec / 1000000LL);
#endif
        }
        case B_C_OPEN: {
            check_arity(fn->name, 1, n, line);
            Value p = require_string("c_open", args[0], line);
            void* h = alpha_dl_open(p.as.string);
            return make_int((long long)(intptr_t)h);
        }
        case B_C_CLOSE: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "c_close() expects int handle");
            return make_int(alpha_dl_close((void*)(intptr_t)args[0].as.integer));
        }
        case B_C_SYM: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "c_sym() expects int handle");
            Value name = require_string("c_sym", args[1], line);
            void* sym = alpha_dl_sym((void*)(intptr_t)args[0].as.integer, name.as.string);
            return make_int((long long)(intptr_t)sym);
        }
        case B_C_CALL_INT: {
            if (n < 1) rt_error(line, "c_call_int() expects at least 1 arg (symbol handle)");
            if (args[0].kind != VAL_INT) rt_error(line, "c_call_int() expects int symbol handle");
            long long a[6] = {0,0,0,0,0,0};
            for (size_t i = 1; i < n && i <= 6; i++) {
                if (args[i].kind == VAL_INT) a[i-1] = args[i].as.integer;
                else if (args[i].kind == VAL_BOOL) a[i-1] = args[i].as.boolean ? 1 : 0;
                else if (args[i].kind == VAL_FLOAT) a[i-1] = (long long)args[i].as.number;
                else if (args[i].kind == VAL_STRING) a[i-1] = (long long)(intptr_t)args[i].as.string;
                else if (args[i].kind == VAL_NIL) a[i-1] = 0;
                else rt_error(line, "c_call_int() unsupported arg type: %s", value_kind_name(args[i].kind));
            }
            return make_int(alpha_ffi_call_int((void*)(intptr_t)args[0].as.integer, a[0],a[1],a[2],a[3],a[4],a[5]));
        }
        case B_C_CALL_DOUBLE: {
            if (n < 1) rt_error(line, "c_call_double() expects at least 1 arg (symbol handle)");
            if (args[0].kind != VAL_INT) rt_error(line, "c_call_double() expects int symbol handle");
            double a[4] = {0,0,0,0};
            for (size_t i = 1; i < n && i <= 4; i++) {
                if (args[i].kind == VAL_FLOAT) a[i-1] = args[i].as.number;
                else if (args[i].kind == VAL_INT) a[i-1] = (double)args[i].as.integer;
                else rt_error(line, "c_call_double() expects numeric args");
            }
            return make_float(alpha_ffi_call_double((void*)(intptr_t)args[0].as.integer, a[0],a[1],a[2],a[3]));
        }
        case B_C_CALL_STRING: {
            check_arity(fn->name, 2, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "c_call_string() expects int symbol handle");
            Value sarg = require_string("c_call_string", args[1], line);
            const char* r = alpha_ffi_call_string((void*)(intptr_t)args[0].as.integer, sarg.as.string);
            return make_string(arena_strdup(g_arena, r ? r : ""));
        }
        case B_C_DLERROR: {
            check_arity(fn->name, 0, n, line);
            const char* e = alpha_dl_error();
            return make_string(arena_strdup(g_arena, e ? e : ""));
        }
        case B_C_CALL: {
            if (n < 2) rt_error(line, "c_call() expects (sig, sym, ...args)");
            Value sig = require_string("c_call", args[0], line);
            if (args[1].kind != VAL_INT) rt_error(line, "c_call() expects int symbol handle");
            const char* s = sig.as.string ? sig.as.string : "";
            char ret = s[0] ? s[0] : 'v';
            const char* a = (s[0] && s[1]) ? s+1 : "";
            size_t ai = 0;
            long long ia[6]={0,0,0,0,0,0}; double da[4]={0,0,0,0}; const char* sa = NULL;
            for (size_t i=2;i<n;i++){
                char k = a[ai] ? a[ai] : 'i'; ai++;
                if (k=='s'){ if(args[i].kind!=VAL_STRING) rt_error(line,"c_call() arg %zu expects string", i-1); sa = args[i].as.string; ia[0]=(long long)(intptr_t)sa; }
                else if (k=='d'){ double dv = (args[i].kind==VAL_FLOAT)?args[i].as.number: (args[i].kind==VAL_INT)?(double)args[i].as.integer:0.0; if(ai-1 < 4) da[ai-1]=dv; }
                else { long long iv = (args[i].kind==VAL_INT)?args[i].as.integer:(args[i].kind==VAL_BOOL)?(args[i].as.boolean?1:0):(args[i].kind==VAL_FLOAT)?(long long)args[i].as.number:(args[i].kind==VAL_STRING)?(long long)(intptr_t)args[i].as.string:0; if(ai-1 < 6) ia[ai-1]=iv; }
            }
            if (ret=='d') return make_float(alpha_ffi_call_double((void*)(intptr_t)args[1].as.integer, da[0],da[1],da[2],da[3]));
            if (ret=='s') { const char* r = alpha_ffi_call_string((void*)(intptr_t)args[1].as.integer, sa?sa:""); return make_string(arena_strdup(g_arena, r?r:"")); }
            /* i or v */
            { long long r = alpha_ffi_call_int((void*)(intptr_t)args[1].as.integer, ia[0],ia[1],ia[2],ia[3],ia[4],ia[5]); if(ret=='v') return make_nil(); return make_int(r); }
        }
        case B_ENV: {
            check_arity(fn->name, 1, n, line);
            Value name = require_string("env", args[0], line);
            const char* v = getenv(name.as.string);
            if (!v) return make_nil();
            return make_string(arena_strdup(g_arena, v));
        }
        case B_PROC_RUN: {
            check_arity(fn->name, 1, n, line);
            Value cmd = require_string("proc_run", args[0], line);
            return make_int(alpha_proc_run(cmd.as.string));
        }
        case B_PROC_SPAWN: {
            check_arity(fn->name, 1, n, line);
            Value cmd = require_string("proc_spawn", args[0], line);
            return make_int(alpha_proc_spawn(cmd.as.string));
        }
        case B_PROC_WAIT: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "proc_wait() expects int");
            return make_int(alpha_proc_wait(args[0].as.integer));
        }
        case B_PROC_POLL: {
            check_arity(fn->name, 1, n, line);
            if (args[0].kind != VAL_INT) rt_error(line, "proc_poll() expects int");
            return make_int(alpha_proc_poll(args[0].as.integer));
        }
        case B_EXIT: {
            check_arity(fn->name, 1, n, line);
            int code = 0;
            if (args[0].kind == VAL_INT) code = (int)args[0].as.integer;
            fflush(stdout);
            arena_free_all(g_arena);
            exit(code);
        }
        case B_ARGS: {
            check_arity(fn->name, 0, n, line);
            Value v; v.kind = VAL_ARRAY; v.as.array = g_args; return v;
        }
        default:
            rt_error(line, "unknown builtin");
    }
}

/* ============================================================
 * Calling
 * ============================================================ */

static Value call_func(Func *fn, Value *args, size_t nargs, int line) {
    if (fn->is_builtin) return call_builtin(fn, args, nargs, line);

    size_t min_args = fn->param_count;
    while (min_args > 0 && fn->params[min_args - 1].default_value != NULL) min_args--;
    if (nargs < min_args || nargs > fn->param_count) {
        if (min_args == fn->param_count)
            rt_error(line, "%s expects %zu argument(s), got %zu", fn->name, fn->param_count, nargs);
        rt_error(line, "%s expects %zu to %zu argument(s), got %zu", fn->name, min_args, fn->param_count, nargs);
    }

    Env *call_env = env_new(fn->captured ? fn->captured : g_globals);
    /* closures run in their defining env (then globals); hoisted top-level
     * functions (captured == NULL) see globals + params only */
    env_define(call_env, "__func__", make_string(fn->name), TYPE_STRING, 1); /* C99 */
    env_define(call_env, "__FUNCTION__", make_string(fn->name), TYPE_STRING, 1); /* GCC compat */
    env_define(call_env, "__PRETTY_FUNCTION__", make_string(fn->name), TYPE_STRING, 1); /* GCC compat */

    /* needs: resolve each required service from the registry and inject it
     * into the call scope, so the body can use it by name */
    for (size_t i = 0; i < fn->need_count; i++) {
        Value *sv = svc_find(fn->needs[i]);
        if (!sv) rt_error(line, "service '%s' is not provided (add: provide %s = ...)", fn->needs[i], fn->needs[i]);
        env_define(call_env, fn->needs[i], *sv, TYPE_ANY, 0);
    }

    for (size_t i = 0; i < fn->param_count; i++) {
        char what[256];
        snprintf(what, sizeof(what), "argument '%s' of %s", fn->params[i].name, fn->name);
        Value raw;
        if (i < nargs) {
            raw = args[i];
        } else {
            raw = eval(call_env, fn->params[i].default_value);
        }
        Value v = coerce_to_type(fn->params[i].type, raw, what, line);
        env_define(call_env, fn->params[i].name, v, fn->params[i].type, 0);
    }

    /* effects: track this function's fails set so nested calls can check
     * handled-or-propagated. A longjmp out of a caught error leaves it
     * stale, but calls inside the catching try are covered by g_err_top. */
    char **saved_fails = g_cur_fails;
    size_t saved_fails_n = g_cur_fails_count;
    g_cur_fails = fn->fails;
    g_cur_fails_count = fn->fail_count;

    Value ret = make_nil();
    Signal sig = exec_stmt(call_env, fn->body, &ret);
    g_cur_fails = saved_fails;
    g_cur_fails_count = saved_fails_n;
    /* body is a block; any SIG_RETURN carries value in ret */

    if (sig == SIG_BREAK || sig == SIG_CONTINUE) {
        rt_error(line, "%s: '%s' outside of a loop", fn->name, sig == SIG_BREAK ? "break" : "continue");
    }

    if (fn->return_type == TYPE_VOID) {
        return make_nil();
    }

    if (sig != SIG_RETURN) {
        rt_error(line, "%s: missing return of %s", fn->name, type_kind_name(fn->return_type));
    }

    char what[256];
    snprintf(what, sizeof(what), "return value of %s", fn->name);
    return coerce_to_type(fn->return_type, ret, what, line);
}

/* ============================================================
 * Assignment
 * ============================================================ */

static Value get_index(Value obj, Value index, int line) {
    if (obj.kind == VAL_ARRAY) {
        if (index.kind != VAL_INT) rt_error(line, "array index must be int, got %s", value_kind_name(index.kind));
        long long i = index.as.integer;
        long long len = (long long)obj.as.array->len;
        if (i < 0) i = len + i;
        if (i < 0 || i >= len)
            rt_error(line, "array index %lld out of bounds (length %zu)", index.as.integer, obj.as.array->len);
        return obj.as.array->items[i];
    }
    if (obj.kind == VAL_STRING) {
        if (index.kind != VAL_INT) rt_error(line, "string index must be int, got %s", value_kind_name(index.kind));
        long long i = index.as.integer;
        long long len = (long long)strlen(obj.as.string);
        if (i < 0) i = len + i;
        if (i < 0 || i >= len) rt_error(line, "string index %lld out of bounds (length %zu)", index.as.integer, (size_t)len);
        return make_string(arena_strndup(g_arena, obj.as.string + i, 1));
    }
    rt_error(line, "cannot index %s", value_kind_name(obj.kind));
}

static void set_index(Value obj, Value index, Value value, int line) {
    if (obj.kind != VAL_ARRAY) rt_error(line, "cannot index-assign into %s", value_kind_name(obj.kind));
    if (index.kind != VAL_INT) rt_error(line, "array index must be int, got %s", value_kind_name(index.kind));
    long long i = index.as.integer;
    long long len = (long long)obj.as.array->len;
    if (i < 0) i = len + i;
    if (i < 0 || i >= len)
        rt_error(line, "array index %lld out of bounds (length %zu)", index.as.integer, obj.as.array->len);
    obj.as.array->items[i] = value;
}

/* read current value at assignment target (for compound ops) */
static Value read_target(Env *env, Expr *target) {
    if (target->kind == EXPR_VAR) {
        Value *v = env_get(env, target->as.var_name);
        if (!v) rt_error(target->line, "undefined variable '%s'", target->as.var_name);
        return *v;
    }
    if (target->kind == EXPR_FIELD) {
        Value obj = eval(env, target->as.field.object);
        if (obj.kind != VAL_STRUCT) rt_error(target->line, "field of %s", value_kind_name(obj.kind));
        int idx = struct_field_index(obj.as.strct->def, target->as.field.name);
        if (idx < 0) rt_error(target->line, "%s has no field '%s'", obj.as.strct->def->name, target->as.field.name);
        return obj.as.strct->fields[idx];
    }
    /* EXPR_INDEX */
    Value obj = eval(env, target->as.index.object);
    Value idx = eval(env, target->as.index.index);
    return get_index(obj, idx, target->line);
}

static Value do_assign(Env *env, Expr *target, Value value, int line) {
    if (target->kind == EXPR_VAR) {
        Binding *b = env_find_binding(env, target->as.var_name);
        if (!b) rt_error(line, "assignment to undefined variable '%s'", target->as.var_name);
        if (b->is_const) rt_error(line, "cannot assign to const variable '%s'", target->as.var_name);
        b->value = coerce_to_type(b->decl_type, value, target->as.var_name, line);
        return b->value;
    }
    if (target->kind == EXPR_FIELD) {
        Value obj = eval(env, target->as.field.object);
        if (obj.kind != VAL_STRUCT) rt_error(line, "cannot assign field of %s", value_kind_name(obj.kind));
        StructDef *d = obj.as.strct->def;
        int idx = struct_field_index(d, target->as.field.name);
        if (idx < 0) rt_error(line, "%s has no field '%s'", d->name, target->as.field.name);
        Value cv = coerce_to_type(d->field_types[idx], value, target->as.field.name, line);
        obj.as.strct->fields[idx] = cv;
        return cv;
    }
    /* EXPR_INDEX */
    Value obj = eval(env, target->as.index.object);
    Value idx = eval(env, target->as.index.index);
    set_index(obj, idx, value, line);
    return value;
}

/* ============================================================
 * Binary operations
 * ============================================================ */

static Value apply_binary(OpKind op, Value a, Value b, int line);

/* compound assignment: read current, apply op, then store */
static Value apply_assign_op(Env *env, Expr *target, AssignOp op, Value rhs, int line) {
    if (op == ASSIGN_SET) return do_assign(env, target, rhs, line);
    OpKind binop = OP_ADD;
    switch (op) {
        case ASSIGN_ADD: binop = OP_ADD; break;
        case ASSIGN_SUB: binop = OP_SUB; break;
        case ASSIGN_MUL: binop = OP_MUL; break;
        case ASSIGN_DIV: binop = OP_DIV; break;
        case ASSIGN_MOD: binop = OP_MOD; break;
        case ASSIGN_BITAND: binop = OP_BITAND; break;
        case ASSIGN_BITOR: binop = OP_BITOR; break;
        case ASSIGN_BITXOR: binop = OP_BITXOR; break;
        case ASSIGN_LSHIFT: binop = OP_LSHIFT; break;
        case ASSIGN_RSHIFT: binop = OP_RSHIFT; break;
        case ASSIGN_POW: binop = OP_POW; break;
        default: break;
    }
    if (target->kind == EXPR_FIELD) {
        /* evaluate the object exactly once for read and write */
        Value obj = eval(env, target->as.field.object);
        if (obj.kind != VAL_STRUCT) rt_error(line, "field of %s", value_kind_name(obj.kind));
        StructDef *d = obj.as.strct->def;
        int idx = struct_field_index(d, target->as.field.name);
        if (idx < 0) rt_error(line, "%s has no field '%s'", d->name, target->as.field.name);
        Value cur = obj.as.strct->fields[idx];
        Value combined = apply_binary(binop, cur, rhs, line);
        obj.as.strct->fields[idx] = coerce_to_type(d->field_types[idx], combined, target->as.field.name, line);
        return combined;
    }
    if (target->kind == EXPR_INDEX) {
        /* evaluate object + index exactly once for read and write */
        Value obj = eval(env, target->as.index.object);
        Value idx = eval(env, target->as.index.index);
        Value cur = get_index(obj, idx, line);
        Value combined = apply_binary(binop, cur, rhs, line);
        set_index(obj, idx, combined, line);
        return combined;
    }
    /* EXPR_VAR */
    Value cur = read_target(env, target);
    Value combined = apply_binary(binop, cur, rhs, line);
    return do_assign(env, target, combined, line);
}

static Value apply_binary(OpKind op, Value a, Value b, int line) {
    /* short-circuit handled in eval; here both are already evaluated */
    switch (op) {
        case OP_ADD:
            if (a.kind == VAL_STRING && b.kind == VAL_STRING) {
                size_t la = strlen(a.as.string), lb = strlen(b.as.string);
                char *out = (char *)arena_alloc(g_arena, la + lb + 1);
                memcpy(out, a.as.string, la);
                memcpy(out + la, b.as.string, lb);
                out[la + lb] = '\0';
                return make_string(out);
            }
            if (a.kind == VAL_ARRAY && b.kind == VAL_ARRAY) {
                size_t la = a.as.array->len, lb = b.as.array->len;
                Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                out->cap = (la + lb) ? (la + lb) : 1;
                out->len = la + lb;
                out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
                for (size_t i = 0; i < la; i++) out->items[i] = a.as.array->items[i];
                for (size_t i = 0; i < lb; i++) out->items[la + i] = b.as.array->items[i];
                Value rv; rv.kind = VAL_ARRAY; rv.as.array = out; return rv;
            }
            if (is_numeric(a) && is_numeric(b)) {
                if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer + b.as.integer);
                return make_float(as_double(a) + as_double(b));
            }
            rt_error(line, "cannot add %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_SUB:
            if (is_numeric(a) && is_numeric(b)) {
                if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer - b.as.integer);
                return make_float(as_double(a) - as_double(b));
            }
            rt_error(line, "cannot subtract %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_MUL:
            if (is_numeric(a) && is_numeric(b)) {
                if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer * b.as.integer);
                return make_float(as_double(a) * as_double(b));
            }
            if (a.kind == VAL_STRING && b.kind == VAL_INT) {
                long long n = b.as.integer;
                if (n <= 0) return make_string("");
                size_t la = strlen(a.as.string);
                size_t total = la * (size_t)n;
                char *out = (char *)arena_alloc(g_arena, total + 1);
                for (long long i = 0; i < n; i++) memcpy(out + (size_t)i * la, a.as.string, la);
                out[total] = '\0';
                return make_string(out);
            }
            if (a.kind == VAL_INT && b.kind == VAL_STRING) {
                long long n = a.as.integer;
                if (n <= 0) return make_string("");
                size_t lb = strlen(b.as.string);
                size_t total = lb * (size_t)n;
                char *out = (char *)arena_alloc(g_arena, total + 1);
                for (long long i = 0; i < n; i++) memcpy(out + (size_t)i * lb, b.as.string, lb);
                out[total] = '\0';
                return make_string(out);
            }
            if (a.kind == VAL_ARRAY && b.kind == VAL_INT) {
                long long n = b.as.integer;
                size_t la = a.as.array->len;
                size_t count = (n <= 0 || la == 0) ? 0 : la * (size_t)n;
                Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                out->cap = count ? count : 1; out->len = count;
                out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
                for (size_t i = 0; i < count; i++) out->items[i] = a.as.array->items[i % la];
                Value rv; rv.kind = VAL_ARRAY; rv.as.array = out; return rv;
            }
            if (a.kind == VAL_INT && b.kind == VAL_ARRAY) {
                long long n = a.as.integer;
                size_t lb = b.as.array->len;
                size_t count = (n <= 0 || lb == 0) ? 0 : lb * (size_t)n;
                Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                out->cap = count ? count : 1; out->len = count;
                out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
                for (size_t i = 0; i < count; i++) out->items[i] = b.as.array->items[i % lb];
                Value rv; rv.kind = VAL_ARRAY; rv.as.array = out; return rv;
            }
            rt_error(line, "cannot multiply %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_DIV:
            if (is_numeric(a) && is_numeric(b)) {
                if (a.kind == VAL_INT && b.kind == VAL_INT) {
                    if (b.as.integer == 0) rt_error(line, "integer division by zero");
                    /* C truncation semantics */
                    return make_int(a.as.integer / b.as.integer);
                }
                double d = as_double(b);
                if (d == 0.0) rt_error(line, "floating-point division by zero");
                return make_float(as_double(a) / d);
            }
            rt_error(line, "cannot divide %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_MOD:
            if (a.kind == VAL_INT && b.kind == VAL_INT) {
                if (b.as.integer == 0) rt_error(line, "integer modulo by zero");
                return make_int(a.as.integer % b.as.integer);
            }
            if (is_numeric(a) && is_numeric(b)) {
                double d = as_double(b);
                if (d == 0.0) rt_error(line, "floating-point modulo by zero");
                return make_float(fmod(as_double(a), d));
            }
            rt_error(line, "cannot modulo %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_POW:
            if (is_numeric(a) && is_numeric(b)) {
                if (a.kind == VAL_INT && b.kind == VAL_INT && b.as.integer >= 0) {
                    long long base = a.as.integer;
                    long long exp = b.as.integer;
                    long long res = 1;
                    while (exp > 0) {
                        if (exp & 1) res *= base;
                        base *= base;
                        exp >>= 1;
                    }
                    return make_int(res);
                }
                return make_float(pow(as_double(a), as_double(b)));
            }
            rt_error(line, "cannot exponentiate %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_BITAND:
            if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer & b.as.integer);
            rt_error(line, "bitwise & expects ints, got %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_BITOR:
            if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer | b.as.integer);
            rt_error(line, "bitwise | expects ints, got %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_BITXOR:
            if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer ^ b.as.integer);
            rt_error(line, "bitwise ^ expects ints, got %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_LSHIFT:
            if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer << b.as.integer);
            rt_error(line, "shift << expects ints, got %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_RSHIFT:
            if (a.kind == VAL_INT && b.kind == VAL_INT) return make_int(a.as.integer >> b.as.integer);
            rt_error(line, "shift >> expects ints, got %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_IN: {
            if (b.kind == VAL_ARRAY) {
                for (size_t i = 0; i < b.as.array->len; i++) {
                    if (value_equals(a, b.as.array->items[i])) return make_bool(1);
                }
                return make_bool(0);
            }
            if (b.kind == VAL_STRING) {
                if (a.kind != VAL_STRING) rt_error(line, "'in' string expects string needle, got %s", value_kind_name(a.kind));
                return make_bool(strstr(b.as.string, a.as.string) != NULL);
            }
            rt_error(line, "'in' expects array or string, got %s", value_kind_name(b.kind));
        }
        case OP_RANGE:
        case OP_RANGE_INCL: {
            if (a.kind != VAL_INT || b.kind != VAL_INT)
                rt_error(line, "range '..' expects ints, got %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
            long long start = a.as.integer;
            long long end = b.as.integer;
            long long limit = (op == OP_RANGE_INCL) ? (end + 1) : end;
            size_t count = (limit > start) ? (size_t)(limit - start) : 0;
            Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            out->cap = count ? count : 1; out->len = count;
            out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
            for (size_t i = 0; i < count; i++) out->items[i] = make_int(start + (long long)i);
            Value rv; rv.kind = VAL_ARRAY; rv.as.array = out; return rv;
        }
        case OP_EQ: return make_bool(value_equals(a, b));
        case OP_NEQ: return make_bool(!value_equals(a, b));
        case OP_LT:
            if (is_numeric(a) && is_numeric(b)) return make_bool(as_double(a) < as_double(b));
            if (a.kind == VAL_STRING && b.kind == VAL_STRING) return make_bool(strcmp(a.as.string, b.as.string) < 0);
            rt_error(line, "cannot compare %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_LE:
            if (is_numeric(a) && is_numeric(b)) return make_bool(as_double(a) <= as_double(b));
            if (a.kind == VAL_STRING && b.kind == VAL_STRING) return make_bool(strcmp(a.as.string, b.as.string) <= 0);
            rt_error(line, "cannot compare %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_GT:
            if (is_numeric(a) && is_numeric(b)) return make_bool(as_double(a) > as_double(b));
            if (a.kind == VAL_STRING && b.kind == VAL_STRING) return make_bool(strcmp(a.as.string, b.as.string) > 0);
            rt_error(line, "cannot compare %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_GE:
            if (is_numeric(a) && is_numeric(b)) return make_bool(as_double(a) >= as_double(b));
            if (a.kind == VAL_STRING && b.kind == VAL_STRING) return make_bool(strcmp(a.as.string, b.as.string) >= 0);
            rt_error(line, "cannot compare %s and %s", value_kind_name(a.kind), value_kind_name(b.kind));
        case OP_AND: return make_bool(value_truthy(a) && value_truthy(b));
        case OP_OR: return make_bool(value_truthy(a) || value_truthy(b));
        default:
            rt_error(line, "unknown binary operator");
    }
}

/* ++ / -- on an assignable target; target evaluated once; C-like old/new value */
static Value do_incdec(Env *env, Expr *target, int is_inc, int is_prefix, int line) {
    OpKind op = is_inc ? OP_ADD : OP_SUB;
    Value one = make_int(1);

    if (target->kind == EXPR_VAR) {
        Binding *b = env_find_binding(env, target->as.var_name);
        if (!b) rt_error(line, "undefined variable '%s'", target->as.var_name);
        if (b->is_const) rt_error(line, "cannot modify const variable '%s'", target->as.var_name);
        Value cur = b->value;
        Value newv = apply_binary(op, cur, one, line);
        b->value = coerce_to_type(b->decl_type, newv, target->as.var_name, line);
        return is_prefix ? b->value : cur;
    }

    if (target->kind == EXPR_FIELD) {
        Value obj = eval(env, target->as.field.object);
        if (obj.kind != VAL_STRUCT) rt_error(line, "field of %s", value_kind_name(obj.kind));
        StructDef *d = obj.as.strct->def;
        int idx = struct_field_index(d, target->as.field.name);
        if (idx < 0) rt_error(line, "%s has no field '%s'", d->name, target->as.field.name);
        Value cur = obj.as.strct->fields[idx];
        Value newv = apply_binary(op, cur, one, line);
        obj.as.strct->fields[idx] = coerce_to_type(d->field_types[idx], newv, target->as.field.name, line);
        return is_prefix ? obj.as.strct->fields[idx] : cur;
    }

    /* EXPR_INDEX */
    Value obj = eval(env, target->as.index.object);
    Value idx = eval(env, target->as.index.index);
    Value cur = get_index(obj, idx, line);
    Value newv = apply_binary(op, cur, one, line);
    set_index(obj, idx, newv, line);
    return is_prefix ? newv : cur;
}

/* ============================================================
 * Evaluation
 * ============================================================ */

static Value eval(Env *env, Expr *e) {
    switch (e->kind) {
        case EXPR_INT: return make_int(e->as.int_value);
        case EXPR_FLOAT: return make_float(e->as.float_value);
        case EXPR_BOOL: return make_bool(e->as.bool_value);
        case EXPR_STRING: return make_string(e->as.string_value);
        case EXPR_INTERP: {
            /* build concatenated string: parts[0] + expr0 + parts[1] + ... */
            size_t total = 0;
            size_t count = e->as.interp.count;
            /* compute size */
            char **strs = (char **)arena_alloc(g_arena, (count * 2 + 1) * sizeof(char*));
            size_t nstrs = 0;
            for (size_t i = 0; i < count; i++) {
                strs[nstrs++] = e->as.interp.parts[i];
                Value v = eval(env, e->as.interp.exprs[i]);
                strs[nstrs++] = arena_string_of(v);
            }
            strs[nstrs++] = e->as.interp.parts[count];
            for (size_t i = 0; i < nstrs; i++) total += strlen(strs[i]);
            char *out = (char *)arena_alloc(g_arena, total + 1);
            size_t pos = 0;
            for (size_t i = 0; i < nstrs; i++) {
                size_t len = strlen(strs[i]);
                memcpy(out + pos, strs[i], len);
                pos += len;
            }
            out[pos] = '\0';
            return make_string(out);
        }
        case EXPR_NIL: return make_nil();
        case EXPR_VAR: {
            Value *v = env_get(env, e->as.var_name);
            if (!v) rt_error(e->line, "undefined variable '%s'", e->as.var_name);
            return *v;
        }
        case EXPR_UNARY: {
            Value operand = eval(env, e->as.unary.operand);
            if (e->as.unary.op == OP_NOT) return make_bool(!value_truthy(operand));
            if (e->as.unary.op == OP_BITNOT) {
                if (operand.kind != VAL_INT) rt_error(e->line, "bitwise ~ expects int, got %s", value_kind_name(operand.kind));
                return make_int(~operand.as.integer);
            }
            /* OP_NEG */
            if (operand.kind == VAL_INT) return make_int(-operand.as.integer);
            if (operand.kind == VAL_FLOAT) return make_float(-operand.as.number);
            rt_error(e->line, "cannot negate %s", value_kind_name(operand.kind));
        }
        case EXPR_BINARY: {
            OpKind op = e->as.binary.op;
            /* short-circuit */
            if (op == OP_AND) {
                Value l = eval(env, e->as.binary.left);
                if (!value_truthy(l)) return make_bool(0);
                Value r = eval(env, e->as.binary.right);
                return make_bool(value_truthy(r));
            }
            if (op == OP_OR) {
                Value l = eval(env, e->as.binary.left);
                if (value_truthy(l)) return make_bool(1);
                Value r = eval(env, e->as.binary.right);
                return make_bool(value_truthy(r));
            }
            if (op == OP_NULL_COALESCE) { /* a ?? b : short-circuit on non-null */
                Value l = eval(env, e->as.binary.left);
                if (l.kind != VAL_NIL) return l;
                return eval(env, e->as.binary.right);
            }
            if (op == OP_PIPE) {
                Value l = eval(env, e->as.binary.left);
                Expr *rhs = e->as.binary.right;
                if (rhs->kind == EXPR_CALL) {
                    Value callee = eval(env, rhs->as.call.callee);
                    if (callee.kind != VAL_FUNC) rt_error(e->line, "pipe target is not callable (got %s)", value_kind_name(callee.kind));
                    size_t cap = rhs->as.call.arg_count + 2;
                    Value *args = (Value *)arena_alloc(g_arena, cap * sizeof(Value));
                    size_t argc = 0;
                    args_push(&args, &argc, &cap, l);
                    for (size_t i = 0; i < rhs->as.call.arg_count; i++) {
                        Expr *arg = rhs->as.call.args[i];
                        if (arg->kind == EXPR_SPREAD) {
                            args_push_spread(&args, &argc, &cap, eval(env, arg->as.spread_expr), e->line);
                        } else {
                            args_push(&args, &argc, &cap, eval(env, arg));
                        }
                    }
                    return call_func(callee.as.func, args, argc, e->line);
                } else {
                    Value callee = eval(env, rhs);
                    if (callee.kind != VAL_FUNC) rt_error(e->line, "pipe target is not callable (got %s)", value_kind_name(callee.kind));
                    return call_func(callee.as.func, &l, 1, e->line);
                }
            }
            Value l = eval(env, e->as.binary.left);
            Value r = eval(env, e->as.binary.right);
            return apply_binary(op, l, r, e->line);
        }
        case EXPR_ASSIGN: {
            Value value = eval(env, e->as.assign.value);
            return apply_assign_op(env, e->as.assign.target, e->as.assign.op, value, e->line);
        }
        case EXPR_DESTRUCT_ASSIGN: {
            Value src = eval(env, e->as.destruct_assign.value);
            if (src.kind != VAL_ARRAY) rt_error(e->line, "destructuring assignment expects array, got %s", value_kind_name(src.kind));
            if (src.as.array->len < e->as.destruct_assign.count)
                rt_error(e->line, "destructuring assignment expected at least %zu value(s), got %zu", e->as.destruct_assign.count, src.as.array->len);
            for (size_t i = 0; i < e->as.destruct_assign.count; i++) {
                Expr tmp;
                memset(&tmp, 0, sizeof(tmp));
                tmp.kind = EXPR_VAR;
                tmp.line = e->line;
                tmp.as.var_name = e->as.destruct_assign.names[i];
                do_assign(env, &tmp, src.as.array->items[i], e->line);
            }
            if (e->as.destruct_assign.rest_name) {
                size_t start = e->as.destruct_assign.count;
                size_t rest_len = (src.as.array->len > start) ? (src.as.array->len - start) : 0;
                Array *ra = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                ra->cap = rest_len ? rest_len : 1;
                ra->items = (Value *)arena_alloc(g_arena, ra->cap * sizeof(Value));
                ra->len = rest_len;
                for (size_t i = 0; i < rest_len; i++) ra->items[i] = src.as.array->items[start + i];
                Value rv; rv.kind = VAL_ARRAY; rv.as.array = ra;
                Expr tmp;
                memset(&tmp, 0, sizeof(tmp));
                tmp.kind = EXPR_VAR;
                tmp.line = e->line;
                tmp.as.var_name = e->as.destruct_assign.rest_name;
                do_assign(env, &tmp, rv, e->line);
            }
            return src;
        }
        case EXPR_CALL: {
            /* method-call sugar: obj.name(args) passes obj as the receiver
             * (first parameter of the "TypeName.name" method function).
             * A func-typed field of the same name wins over the method. */
            Value callee;
            Value recv;
            int has_recv = 0;
            Expr *callee_e = e->as.call.callee;
            if (callee_e->kind == EXPR_FIELD) {
                Value obj = eval(env, callee_e->as.field.object);
                int fidx = (obj.kind == VAL_STRUCT)
                             ? struct_field_index(obj.as.strct->def, callee_e->as.field.name)
                             : -1;
                if (fidx >= 0) {
                    callee = obj.as.strct->fields[fidx]; /* func-typed field */
                } else {
                    char *mn = join2_names(type_name_of(obj), callee_e->as.field.name);
                    Value *mv = env_get(env, mn);
                    if (mv && mv->kind == VAL_FUNC) {
                        callee = *mv;
                        recv = obj;
                        has_recv = 1;
                    } else {
                        callee = eval(env, callee_e); /* generic path (enum funcs, errors) */
                    }
                }
            } else {
                callee = eval(env, callee_e);
            }
            if (callee.kind != VAL_FUNC)
                rt_error(e->line, "cannot call %s", value_kind_name(callee.kind));
            /* typed effects: a call to a `fails` function must be handled
             * (inside a try) or propagated (the caller declares the same
             * effects). Builtins carry no fails set. */
            if (callee.as.func->fail_count > 0 && !callee.as.func->is_builtin) {
                int covered = (g_err_top > 1) /* base frame is 1; > 1 means inside a user try */
                    || fails_subset(callee.as.func->fails, callee.as.func->fail_count, g_cur_fails, g_cur_fails_count);
                if (!covered) {
                    rt_error(e->line, "unhandled effect: %s may fail with %s (call it inside try, or declare the same fails on the caller)",
                             callee.as.func->name, fails_join(callee.as.func->fails, callee.as.func->fail_count));
                }
            }
            size_t n = e->as.call.arg_count;
            size_t cap = n + (has_recv ? 1 : 0);
            if (!cap) cap = 1;
            Value *args = (Value *)arena_alloc(g_arena, cap * sizeof(Value));
            size_t argc = 0;
            if (has_recv) args_push(&args, &argc, &cap, recv);
            for (size_t i = 0; i < n; i++) {
                Expr *arg = e->as.call.args[i];
                if (arg->kind == EXPR_SPREAD) {
                    args_push_spread(&args, &argc, &cap, eval(env, arg->as.spread_expr), e->line);
                } else {
                    args_push(&args, &argc, &cap, eval(env, arg));
                }
            }
            return call_func(callee.as.func, args, argc, e->line);
        }
        case EXPR_INDEX: {
            Value obj = eval(env, e->as.index.object);
            Value idx = eval(env, e->as.index.index);
            return get_index(obj, idx, e->line);
        }
        case EXPR_OPT_INDEX: {
            Value obj = eval(env, e->as.index.object);
            if (obj.kind == VAL_NIL) return make_nil();   /* short-circuit: don't eval index */
            Value idx = eval(env, e->as.index.index);
            return get_index(obj, idx, e->line);
        }
        case EXPR_SLICE: {
            Value obj = eval(env, e->as.slice.object);
            long long slen = 0;
            if (obj.kind == VAL_ARRAY) slen = (long long)obj.as.array->len;
            else if (obj.kind == VAL_STRING) slen = (long long)strlen(obj.as.string);
            else rt_error(e->line, "slice expects array or string, got %s", value_kind_name(obj.kind));
            long long start = 0;
            long long end = slen;
            long long step = 1;
            if (e->as.slice.has_start) {
                Value sv = eval(env, e->as.slice.start);
                if (sv.kind != VAL_INT) rt_error(e->line, "slice start must be int");
                start = sv.as.integer;
            }
            if (e->as.slice.has_end) {
                Value ev = eval(env, e->as.slice.end);
                if (ev.kind != VAL_INT) rt_error(e->line, "slice end must be int");
                end = ev.as.integer;
            }
            if (e->as.slice.has_step) {
                Value stv = eval(env, e->as.slice.step);
                if (stv.kind != VAL_INT) rt_error(e->line, "slice step must be int");
                step = stv.as.integer;
                if (step == 0) rt_error(e->line, "slice step cannot be zero");
            }
            if (step > 0) {
                if (start < 0) start = slen + start;
                if (end < 0) end = slen + end;
                if (start < 0) start = 0;
                if (end < 0) end = 0;
                if (start > slen) start = slen;
                if (end > slen) end = slen;
                if (end < start) end = start;
            } else {
                /* negative step */
                if (!e->as.slice.has_start) start = slen - 1;
                else if (start < 0) start = slen + start;
                if (!e->as.slice.has_end) end = -1;
                else if (end < 0) end = slen + end;
                if (start >= slen) start = slen - 1;
                if (end >= slen) end = slen - 1;
                if (start < -1) start = -1;
                if (end < -1) end = -1;
            }
            if (obj.kind == VAL_ARRAY) {
                size_t cap = 0;
                if (step > 0) cap = (size_t)((end - start + step - 1) / step);
                else cap = (size_t)((start - end + (-step) - 1) / (-step)); // cppcheck-suppress zerodivcond (step != 0)
                Array *out = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                out->cap = cap ? cap : 1; out->len = 0;
                out->items = (Value *)arena_alloc(g_arena, out->cap * sizeof(Value));
                if (step > 0) {
                    for (long long i = start; i < end; i += step) out->items[out->len++] = obj.as.array->items[(size_t)i];
                } else {
                    for (long long i = start; i > end; i += step) {
                        if (i >= 0 && i < slen) out->items[out->len++] = obj.as.array->items[(size_t)i];
                    }
                }
                Value v; v.kind = VAL_ARRAY; v.as.array = out; return v;
            } else {
                size_t cap = 0;
                if (step > 0) cap = (size_t)((end - start + step - 1) / step);
                else cap = (size_t)((start - end + (-step) - 1) / (-step)); // cppcheck-suppress zerodivcond (step != 0)
                char *buf = (char *)arena_alloc(g_arena, cap + 1);
                size_t n = 0;
                if (step > 0) {
                    for (long long i = start; i < end; i += step) buf[n++] = obj.as.string[i];
                } else {
                    for (long long i = start; i > end; i += step) {
                        if (i >= 0 && i < slen) buf[n++] = obj.as.string[i];
                    }
                }
                buf[n] = '\0';
                return make_string(buf);
            }
        }
        case EXPR_SIZEOF: {
            switch (e->as.sizeof_type) {
                case TYPE_INT: return make_int((long long)sizeof(long long));
                case TYPE_FLOAT: return make_int((long long)sizeof(double));
                case TYPE_BOOL: return make_int((long long)sizeof(bool));
                case TYPE_STRING: return make_int((long long)sizeof(char *));
                case TYPE_ARRAY: return make_int((long long)sizeof(Array *));
                case TYPE_STRUCT: return make_int((long long)sizeof(StructValue));
                case TYPE_VOID: return make_int(0);
                default: return make_int((long long)sizeof(Value));
            }
        }
        case EXPR_ALIGNOF: {
            switch (e->as.sizeof_type) {
                case TYPE_INT: return make_int((long long)_Alignof(long long));
                case TYPE_FLOAT: return make_int((long long)_Alignof(double));
                case TYPE_BOOL: return make_int((long long)_Alignof(bool));
                case TYPE_STRING: return make_int((long long)_Alignof(char *));
                case TYPE_ARRAY: return make_int((long long)_Alignof(Array *));
                case TYPE_STRUCT: return make_int((long long)_Alignof(StructValue));
                case TYPE_VOID: return make_int(1);
                default: return make_int((long long)_Alignof(Value));
            }
        }
        case EXPR_FUNC: {
            Func *fn = (Func *)arena_alloc_zero(g_arena, sizeof(Func));
            fn->name = "<func>";
            fn->params = e->as.func_lit.params;
            fn->param_count = e->as.func_lit.param_count;
            fn->return_type = e->as.func_lit.return_type;
            fn->body = e->as.func_lit.body;
            fn->is_builtin = false;
            fn->captured = env; /* closure: capture the defining env */
            Value v; v.kind = VAL_FUNC; v.as.func = fn; return v;
        }
        case EXPR_ARRAY: {
            size_t n = e->as.array.count;
            size_t cap = n ? n : 1;
            Value *items = (Value *)arena_alloc(g_arena, cap * sizeof(Value));
            size_t len = 0;
            for (size_t i = 0; i < n; i++) {
                if (e->as.array.items[i]->kind == EXPR_SPREAD) {
                    args_push_spread(&items, &len, &cap, eval(env, e->as.array.items[i]->as.spread_expr), e->line);
                } else {
                    args_push(&items, &len, &cap, eval(env, e->as.array.items[i]));
                }
            }
            Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            a->cap = cap; a->len = len; a->items = items;
            Value v; v.kind = VAL_ARRAY; v.as.array = a; return v;
        }
        case EXPR_FIELD: {
            /* enum-style "Name.MEMBER": prefer the joined global when the
             * object is a plain variable (enums define joined names) */
            if (e->as.field.object->kind == EXPR_VAR) {
                char *joined = join2_names(e->as.field.object->as.var_name, e->as.field.name);
                Value *v = env_get(env, joined);
                if (v) return *v;
            }
            Value obj = eval(env, e->as.field.object);
            if (obj.kind == VAL_STRUCT) {
                StructDef *d = obj.as.strct->def;
                int idx = struct_field_index(d, e->as.field.name);
                if (idx >= 0) return obj.as.strct->fields[idx];
                char *mn = join2_names(d->name, e->as.field.name);
                Value *mv = env_get(env, mn);
                if (mv && mv->kind == VAL_FUNC) return *mv; /* method value */
                rt_error(e->line, "%s has no field or method '%s'", d->name, e->as.field.name);
            }
            /* named-type method value, e.g. "string.shout" */
            char *tn = join2_names(type_name_of(obj), e->as.field.name);
            Value *mv2 = env_get(env, tn);
            if (mv2 && mv2->kind == VAL_FUNC) return *mv2;
            rt_error(e->line, "cannot access '.%s' on %s", e->as.field.name, value_kind_name(obj.kind));
        }
        case EXPR_STRUCT: {
            StructDef *d = struct_def_find(e->as.struct_lit.type_name);
            if (!d) rt_error(e->line, "unknown struct type '%s'", e->as.struct_lit.type_name);
            Value sv = make_struct(d);
            StructValue *st = sv.as.strct;
            size_t pos = 0;
            for (size_t i = 0; i < e->as.struct_lit.count; i++) {
                Value v = eval(env, e->as.struct_lit.items[i]);
                int idx;
                if (e->as.struct_lit.keys && e->as.struct_lit.keys[i]) {
                    idx = struct_field_index(d, e->as.struct_lit.keys[i]);
                    if (idx < 0) rt_error(e->line, "%s has no field '%s'", d->name, e->as.struct_lit.keys[i]);
                } else {
                    idx = (int)pos++;
                    if (idx >= (int)d->count) rt_error(e->line, "%s{...}: too many positional values", d->name);
                }
                st->fields[idx] = coerce_to_type(d->field_types[idx], v, d->field_names[idx], e->line);
            }
            return sv;
        }
        case EXPR_INCDEC:
            return do_incdec(env, e->as.incdec.target, e->as.incdec.is_inc, e->as.incdec.is_prefix, e->line);
        case EXPR_TERNARY: {
            Value cond = eval(env, e->as.ternary.cond);
            if (value_truthy(cond)) return eval(env, e->as.ternary.then_expr);
            return eval(env, e->as.ternary.else_expr);
        }
        default:
            rt_error(e->line, "unknown expression");
    }
}

/* ============================================================
 * Statement execution
 * ============================================================ */

static Value default_for_type(TypeKind t) {
    switch (t) {
        case TYPE_INT: return make_int(0);
        case TYPE_FLOAT: return make_float(0.0);
        case TYPE_BOOL: return make_bool(0);
        case TYPE_STRING: return make_string(arena_strdup(g_arena, ""));
        case TYPE_ARRAY: {
            Array *a = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
            a->cap = 1; a->len = 0; a->items = (Value *)arena_alloc(g_arena, sizeof(Value));
            Value v; v.kind = VAL_ARRAY; v.as.array = a; return v;
        }
        default: return make_nil();
    }
}

/* ---------- structs (v0.1.248) ---------- */

static StructDef *struct_def_find(const char *name) {
    for (int i = 0; i < g_struct_def_count; i++)
        if (strcmp(g_struct_defs[i]->name, name) == 0) return g_struct_defs[i];
    return NULL;
}

static StructDef *struct_def_register(const Stmt *s) {
    StructDef *d = struct_def_find(s->as.struct_decl.name);
    if (d) return d; /* idempotent: the first declaration wins */
    if (g_struct_def_count >= 64) return NULL;
    d = (StructDef *)arena_alloc_zero(g_arena, sizeof(StructDef));
    d->name = arena_strdup(g_arena, s->as.struct_decl.name);
    d->count = s->as.struct_decl.count;
    d->field_names = s->as.struct_decl.field_names;
    d->field_types = s->as.struct_decl.field_types;
    g_struct_defs[g_struct_def_count++] = d;
    return d;
}

static int struct_field_index(const StructDef *d, const char *name) {
    for (size_t i = 0; i < d->count; i++)
        if (strcmp(d->field_names[i], name) == 0) return (int)i;
    return -1;
}

static char *join2_names(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    char *out = (char *)arena_alloc(g_arena, la + 1 + lb + 1);
    memcpy(out, a, la);
    out[la] = '.';
    memcpy(out + la + 1, b, lb);
    out[la + lb + 1] = '\0';
    return out;
}

/* zero-valued struct instance: each field gets its type's default */
static Value make_struct(StructDef *d) {
    StructValue *sv = (StructValue *)arena_alloc_zero(g_arena, sizeof(StructValue));
    sv->def = d;
    sv->fields = (Value *)arena_alloc_zero(g_arena, (d->count ? d->count : 1) * sizeof(Value));
    for (size_t i = 0; i < d->count; i++) sv->fields[i] = default_for_type(d->field_types[i]);
    Value v; v.kind = VAL_STRUCT; v.as.strct = sv;
    return v;
}

static const char *type_name_of(Value v) {
    if (v.kind == VAL_STRUCT) return v.as.strct->def->name;
    return value_kind_name(v.kind);
}

/* ---------- shared helpers (dedup, v0.1.249) ---------- */

/* top-level declarations: structs register, functions bind first-class */
static int is_declare(Stmt *s) { return s->kind == STMT_FUNC || s->kind == STMT_STRUCT; }

static void hoist_declares(Env *env, Program *prog) {
    for (size_t i = 0; i < prog->count; i++) {
        Stmt *s = prog->stmts[i];
        if (s->kind == STMT_STRUCT) { struct_def_register(s); continue; }
        if (s->kind != STMT_FUNC) continue;
        Func *fn = (Func *)arena_alloc_zero(g_arena, sizeof(Func));
        fn->name = s->as.func.name;
        fn->params = s->as.func.params;
        fn->param_count = s->as.func.param_count;
        fn->return_type = s->as.func.return_type;
        fn->body = s->as.func.body;
        fn->needs = s->as.func.needs;
        fn->need_count = s->as.func.need_count;
        fn->fails = s->as.func.fails;
        fn->fail_count = s->as.func.fail_count;
        fn->is_builtin = false;
        Value v; v.kind = VAL_FUNC; v.as.func = fn;
        env_define(env, s->as.func.name, v, TYPE_ANY, 0);
    }
}

static TypeKind infer_decl_type(Value v) {
    switch (v.kind) {
        case VAL_INT: return TYPE_INT;
        case VAL_FLOAT: return TYPE_FLOAT;
        case VAL_BOOL: return TYPE_BOOL;
        case VAL_STRING: return TYPE_STRING;
        case VAL_ARRAY: return TYPE_ARRAY;
        case VAL_FUNC: return TYPE_FUNC;
        case VAL_STRUCT: return TYPE_STRUCT;
        default: return TYPE_ANY; /* nil or unknown */
    }
}

/* growable Value buffer shared by call args, array literals and spreads */
static Value *args_reserve(Value **args, size_t *argc, size_t *cap, size_t need) {
    if (*argc + need > *cap) {
        size_t nc = *cap ? *cap : 4;
        while (nc < *argc + need) nc *= 2;
        Value *na = (Value *)arena_alloc(g_arena, nc * sizeof(Value));
        if (*args && *argc) memcpy(na, *args, *argc * sizeof(Value));
        *args = na;
        *cap = nc;
    }
    return *args;
}

static void args_push(Value **args, size_t *argc, size_t *cap, Value v) {
    Value *a = args_reserve(args, argc, cap, 1);
    a[(*argc)++] = v;
}

static void args_push_spread(Value **args, size_t *argc, size_t *cap, Value sv, int line) {
    if (sv.kind != VAL_ARRAY) rt_error(line, "spread expects array, got %s", value_kind_name(sv.kind));
    Value *a = args_reserve(args, argc, cap, sv.as.array->len);
    for (size_t j = 0; j < sv.as.array->len; j++) a[(*argc)++] = sv.as.array->items[j];
}

static Signal exec_block_in_env(Env *env, Stmt **stmts, size_t count, Value *ret) {
    for (size_t i = 0; i < count; i++) {
        Signal sig = exec_stmt(env, stmts[i], ret);
        if (sig != SIG_NONE) return sig;
    }
    return SIG_NONE;
}

static char *get_cwd_arena(void) {
    char buf[1024];
#ifdef _WIN32
    if (_getcwd(buf, sizeof(buf))) return arena_strdup(g_arena, buf);
#else
    if (getcwd(buf, sizeof(buf))) return arena_strdup(g_arena, buf);
#endif
    return arena_strdup(g_arena, ".");
}

static char *slurp_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long size = ftell(f);
    if (size < 0) { fclose(f); return NULL; }
    rewind(f);
    char *buf = (char *)malloc((size_t)size + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)size, f);
    buf[got] = '\0';
    fclose(f);
    return buf;
}

static char *path_dirname_dup(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *sep = slash;
    if (!sep || (bslash && bslash > sep)) sep = bslash;
    if (!sep) return arena_strdup(g_arena, ".");
    size_t len = (size_t)(sep - path);
    if (len == 0) len = 1;
    char *out = (char *)arena_alloc(g_arena, len + 1);
    memcpy(out, path, len);
    out[len] = '\0';
    return out;
}

static int path_is_abs(const char *p) {
    if (!p || !p[0]) return 0;
    if (p[0] == '/' || p[0] == '\\') return 1;
    if (isalpha((unsigned char)p[0]) && p[1] == ':') return 1;
    return 0;
}

static char *path_join_arena(const char *dir, const char *rel) {
    size_t dl = strlen(dir);
    size_t rl = strlen(rel);
    int need_sep = (dl > 0 && dir[dl-1] != '/' && dir[dl-1] != '\\');
    char *out = (char *)arena_alloc(g_arena, dl + (need_sep ? 1 : 0) + rl + 1);
    memcpy(out, dir, dl);
    size_t pos = dl;
    if (need_sep) out[pos++] = '/';
    memcpy(out + pos, rel, rl);
    out[pos + rl] = '\0';
    return out;
}

static char *path_normalize_arena(const char *path) {
    size_t n = strlen(path);
    char *tmp = (char *)arena_alloc(g_arena, n + 1);
    for (size_t i = 0; i < n; i++) tmp[i] = (path[i] == '\\') ? '/' : path[i];
    tmp[n] = '\0';
    char *out = (char *)arena_alloc(g_arena, n + 2);
    size_t out_len = 0;
    size_t i = 0;
    size_t prefix_len = 0;
    if (n >= 2 && isalpha((unsigned char)tmp[0]) && tmp[1] == ':') {
        out[out_len++] = tmp[0]; out[out_len++] = ':'; i = 2;
        if (i < n && tmp[i] == '/') { out[out_len++] = '/'; i++; }
        prefix_len = out_len;
    } else if (n > 0 && tmp[0] == '/') {
        out[out_len++] = '/'; i = 1; prefix_len = out_len;
    }
    size_t seg_starts[256];
    size_t seg_count = 0;
    while (i < n) {
        while (i < n && tmp[i] == '/') i++;
        if (i >= n) break;
        size_t start = i;
        while (i < n && tmp[i] != '/') i++;
        size_t len = i - start;
        if (len == 1 && tmp[start] == '.') {
            continue;
        } else if (len == 2 && tmp[start] == '.' && tmp[start+1] == '.') {
            if (seg_count > 0) {
                out_len = seg_starts[seg_count - 1];
                seg_count--;
            } else {
                if (prefix_len == 0) {
                    if (out_len > 0 && out[out_len-1] != '/') out[out_len++] = '/';
                    if (seg_count < 256) seg_starts[seg_count++] = out_len;
                    memcpy(out + out_len, "..", 2); out_len += 2;
                }
                /* absolute: drop */
            }
        } else {
            if (out_len > prefix_len && out[out_len-1] != '/') out[out_len++] = '/';
            if (seg_count < 256) seg_starts[seg_count++] = out_len;
            memcpy(out + out_len, tmp + start, len);
            out_len += len;
        }
    }
    if (out_len == 0) { out[out_len++] = '.'; }
    out[out_len] = '\0';
    return out;
}

static int path_eq(const char *a, const char *b) {
#ifdef _WIN32
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (tolower(ca) != tolower(cb)) return 0;
    }
    return *a == *b;
#else
    return strcmp(a, b) == 0;
#endif
}

static void exec_program_in_env(Env *env, Program *prog) {
    hoist_declares(env, prog);
    Value dummy = make_nil();
    for (size_t i = 0; i < prog->count; i++) {
        Stmt *s = prog->stmts[i];
        if (is_declare(s)) continue;
        Signal sig = exec_stmt(env, s, &dummy);
        if (sig == SIG_BREAK || sig == SIG_CONTINUE)
            rt_error(s->line, "'%s' outside of a loop", sig == SIG_BREAK ? "break" : "continue");
        if (sig == SIG_RETURN)
            rt_error(s->line, "'return' outside of a function");
    }
}

static void import_module(const char *import_path, int line) {
    const char *base = g_current_file ? g_current_file : ".";
    char *dir = path_dirname_dup(base);
    char *joined = path_is_abs(import_path) ? arena_strdup(g_arena, import_path) : path_join_arena(dir, import_path);
    char *full = path_normalize_arena(joined);

    for (size_t i = 0; i < g_loading_modules_count; i++) {
        if (path_eq(g_loading_modules[i], full)) rt_error(line, "import cycle detected: '%s'", full);
    }
    for (size_t i = 0; i < g_loaded_modules_count; i++) {
        if (path_eq(g_loaded_modules[i], full)) return; /* cached */
    }

    char *source = slurp_file(full);
    if (!source && !path_is_abs(import_path)) {
        /* dependency resolution fallbacks: ./deps/<path>, ./libs/<path>, cwd/deps/<path>, cwd/libs/<path> */
        const char *prefixes[] = { "deps", "libs", NULL };
        for (int pi = 0; pi < 4 && !source; pi++) {
            const char *pre = prefixes[pi % 2];
            const char *base2 = (pi < 2) ? dir : ".";
            char *joined2 = path_join_arena(base2, pre);
            char *joined3 = path_join_arena(joined2, import_path);
            char *full2 = path_normalize_arena(joined3);
            source = slurp_file(full2);
            if (source) { full = full2; joined = joined3; }
        }
        /* ALPHA_PATH: semicolon/colon separated search roots */
        if (!source) {
            const char *ap = getenv("ALPHA_PATH");
            if (ap && ap[0]) {
                char *buf = arena_strdup(g_arena, ap);
                for (char *p = buf; *p && !source; ) {
                    char *sep = p;
                    while (*sep && *sep != ';' && *sep != ':') sep++;
                    char saved = *sep; *sep = 0;
                    if (*p) {
                        char *j2 = path_join_arena(p, import_path);
                        char *f2 = path_normalize_arena(j2);
                        source = slurp_file(f2);
                        if (source) { full = f2; joined = j2; }
                    }
                    if (!saved) break;
                    p = sep + 1;
                }
            }
        }
    }
    if (!source) rt_error(line, "cannot import '%s' (resolved to '%s')", import_path, full);

    /* stash source so it lives as long as program (parser may reference it indirectly? tokens copy text to arena) */
    if (g_import_sources_count + 1 > g_import_sources_cap) {
        size_t nc = g_import_sources_cap == 0 ? 8 : g_import_sources_cap * 2;
        char **ns = (char **)realloc(g_import_sources, nc * sizeof(char *));
        if (!ns) { free(source); rt_error(line, "out of memory importing '%s'", full); }
        g_import_sources = ns; g_import_sources_cap = nc;
    }
    g_import_sources[g_import_sources_count++] = source;

    /* push loading */
    if (g_loading_modules_count + 1 > g_loading_modules_cap) {
        size_t nc = g_loading_modules_cap == 0 ? 8 : g_loading_modules_cap * 2;
        char **nl = (char **)realloc(g_loading_modules, nc * sizeof(char *));
        if (!nl) rt_error(line, "out of memory importing '%s'", full);
        g_loading_modules = nl; g_loading_modules_cap = nc;
    }
    g_loading_modules[g_loading_modules_count++] = full;

    Program prog;
    memset(&prog, 0, sizeof(prog));
    char err[512]; err[0] = '\0'; int err_line = 0, err_col = 0;
    if (!parse_program(source, full, g_arena, &prog, err, sizeof(err), &err_line, &err_col)) {
        g_loading_modules_count--;
        rt_error(line, "parse error in import '%s' (%s:%d:%d): %s", import_path, full, err_line, err_col, err);
    }

    char *prev_file = g_current_file;
    g_current_file = full;
    exec_program_in_env(g_globals, &prog);
    g_current_file = prev_file;

    /* pop loading, mark loaded */
    g_loading_modules_count--;
    if (g_loaded_modules_count + 1 > g_loaded_modules_cap) {
        size_t nc = g_loaded_modules_cap == 0 ? 8 : g_loaded_modules_cap * 2;
        char **nl = (char **)realloc(g_loaded_modules, nc * sizeof(char *));
        if (!nl) rt_error(line, "out of memory importing '%s'", full);
        g_loaded_modules = nl; g_loaded_modules_cap = nc;
    }
    g_loaded_modules[g_loaded_modules_count++] = full;
}

static Signal exec_stmt(Env *env, Stmt *s, Value *ret) {
    switch (s->kind) {
        case STMT_EXPR:
            eval(env, s->as.expr);
            return SIG_NONE;

        case STMT_VAR_DECL: {
            Value v;
            if (s->as.var_decl.has_init) v = eval(env, s->as.var_decl.init);
            else if (s->as.var_decl.type == TYPE_STRUCT && s->as.var_decl.sname) {
                StructDef *d = struct_def_find(s->as.var_decl.sname);
                if (!d) rt_error(s->line, "unknown struct type '%s'", s->as.var_decl.sname);
                v = make_struct(d); /* zero-valued struct declaration */
            }
            else v = default_for_type(s->as.var_decl.type);
            TypeKind decl_type = s->as.var_decl.type;
            if (decl_type == TYPE_INFER) {
                env_define(env, s->as.var_decl.name, v, infer_decl_type(v), s->as.var_decl.is_const);
                return SIG_NONE;
            }
            v = coerce_to_type(s->as.var_decl.type, v, s->as.var_decl.name, s->line);
            env_define(env, s->as.var_decl.name, v, s->as.var_decl.type, s->as.var_decl.is_const);
            return SIG_NONE;
        }
        case STMT_DESTRUCT_ARRAY: {
            Value src = eval(env, s->as.destruct.init);
            if (src.kind != VAL_ARRAY) rt_error(s->line, "array destructuring expects array, got %s", value_kind_name(src.kind));
            if (src.as.array->len < s->as.destruct.count)
                rt_error(s->line, "array destructuring expected at least %zu value(s), got %zu", s->as.destruct.count, src.as.array->len);
            for (size_t i = 0; i < s->as.destruct.count; i++) {
                Value v = src.as.array->items[i];
                TypeKind decl_type = s->as.destruct.type;
                if (decl_type == TYPE_INFER) {
                    env_define(env, s->as.destruct.names[i], v, infer_decl_type(v), s->as.destruct.is_const);
                } else {
                    v = coerce_to_type(s->as.destruct.type, v, s->as.destruct.names[i], s->line);
                    env_define(env, s->as.destruct.names[i], v, s->as.destruct.type, s->as.destruct.is_const);
                }
            }
            if (s->as.destruct.rest_name) {
                size_t start = s->as.destruct.count;
                size_t rest_len = (src.as.array->len > start) ? (src.as.array->len - start) : 0;
                Array *ra = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
                ra->cap = rest_len ? rest_len : 1;
                ra->items = (Value *)arena_alloc(g_arena, ra->cap * sizeof(Value));
                ra->len = rest_len;
                for (size_t i = 0; i < rest_len; i++) ra->items[i] = src.as.array->items[start + i];
                Value rv; rv.kind = VAL_ARRAY; rv.as.array = ra;
                TypeKind rtype = (s->as.destruct.type == TYPE_INFER) ? TYPE_ARRAY : s->as.destruct.type;
                if (rtype != TYPE_ARRAY && rtype != TYPE_ANY) {
                    /* rest is always an array; coerce only if compatible */
                    env_define(env, s->as.destruct.rest_name, rv, TYPE_ARRAY, s->as.destruct.is_const);
                } else {
                    env_define(env, s->as.destruct.rest_name, rv, rtype, s->as.destruct.is_const);
                }
            }
            return SIG_NONE;
        }

        case STMT_BLOCK: {
            Env *child = env_new(env);
            return exec_block_in_env(child, s->as.block.stmts, s->as.block.count, ret);
        }
        case STMT_VAR_DECLS: {
            for (size_t i = 0; i < s->as.block.count; i++) {
                Signal sig = exec_stmt(env, s->as.block.stmts[i], ret);
                if (sig != SIG_NONE) return sig;
            }
            return SIG_NONE;
        }

        case STMT_IF: {
            Value cond = eval(env, s->as.if_stmt.cond);
            if (value_truthy(cond)) return exec_stmt(env, s->as.if_stmt.then_branch, ret);
            if (s->as.if_stmt.else_branch) return exec_stmt(env, s->as.if_stmt.else_branch, ret);
            return SIG_NONE;
        }

        case STMT_STRUCT: {
            if (!struct_def_register(s)) rt_error(s->line, "too many struct definitions");
            return SIG_NONE;
        }
        case STMT_TYPEDEF: return SIG_NONE; /* alias handled at parse time */
        case STMT_EMPTY: return SIG_NONE; /* empty statement `;` */

        case STMT_STATIC_ASSERT: {
            Value v = eval(env, s->as.static_assert_stmt.cond);
            if (v.kind != VAL_BOOL) rt_error(s->line, "_Static_assert condition must be bool");
            if (!v.as.boolean) rt_error(s->line, "%s", s->as.static_assert_stmt.msg);
            return SIG_NONE;
        }

        case STMT_IMPORT:
            import_module(s->as.import_stmt.path, s->line);
            return SIG_NONE;

        case STMT_ENUM: {
            for (size_t i = 0; i < s->as.enum_decl.count; i++) {
                EnumMember *m = &s->as.enum_decl.members[i];
                env_define(env, m->name, make_int(m->value), TYPE_INT, 1); /* const int */
                /* namespaced access Name.MEMBER */
                size_t nl = strlen(s->as.enum_decl.name), ml = strlen(m->name);
                char *combo = (char *)arena_alloc(g_arena, nl + 1 + ml + 1);
                memcpy(combo, s->as.enum_decl.name, nl); combo[nl] = '.'; memcpy(combo + nl + 1, m->name, ml); combo[nl + 1 + ml] = '\0';
                env_define(env, combo, make_int(m->value), TYPE_INT, 1);
            }
            return SIG_NONE;
        }

        case STMT_TRY: {
            int saved = g_err_top;
            Signal sig = SIG_NONE;
            if (saved + 1 >= ERR_STACK_MAX) rt_error(s->line, "too many nested try blocks");
            if (setjmp(g_err_jmps[saved]) == 0) {
                g_err_top = saved + 1;
                Env *try_env = env_new(env);
                sig = exec_block_in_env(try_env, s->as.try_stmt.try_block->as.block.stmts, s->as.try_stmt.try_block->as.block.count, ret);
                g_err_top = saved;
            } else {
                /* caught */
                g_err_top = saved;
                Env *catch_env = env_new(env);
                if (s->as.try_stmt.catch_name) env_define(catch_env, s->as.try_stmt.catch_name, make_string(arena_strdup(g_arena, g_err_msg)), TYPE_ANY, 0);
                sig = exec_block_in_env(catch_env, s->as.try_stmt.catch_block->as.block.stmts, s->as.try_stmt.catch_block->as.block.count, ret);
            }
            /* finally always runs; then propagate original signal */
            if (s->as.try_stmt.finally_block) {
                Env *fin_env = env_new(env);
                exec_block_in_env(fin_env, s->as.try_stmt.finally_block->as.block.stmts, s->as.try_stmt.finally_block->as.block.count, ret);
            }
            return sig;
        }

        case STMT_THROW: {
            Value v = eval(env, s->as.throw_stmt.value);
            char *msg;
            if (v.kind == VAL_STRING) msg = v.as.string;
            else msg = value_to_string(v, 0);
            rt_error(s->line, "%s", msg);
        }

        case STMT_PROVIDE: {
            svc_register(s->as.provide.name, eval(env, s->as.provide.value));
            return SIG_NONE;
        }

        case STMT_SWITCH: {
            Value cond = eval(env, s->as.switch_stmt.cond);
            size_t ncases = s->as.switch_stmt.case_count;
            long start = -1;
            long default_idx = -1;
            for (size_t i = 0; i < ncases; i++) {
                SwitchCase *sc = &s->as.switch_stmt.cases[i];
                if (sc->match_count == 0 || sc->matches == NULL) { default_idx = (long)i; continue; }
                for (size_t k = 0; k < sc->match_count; k++) {
                    Value m = eval(env, sc->matches[k]);
                    if (value_equals(cond, m)) { start = (long)i; break; }
                    /* range/array case: match if cond is contained in array */
                    if (m.kind == VAL_ARRAY && cond.kind != VAL_ARRAY) {
                        int found = 0;
                        for (size_t mi = 0; mi < m.as.array->len; mi++) {
                            if (value_equals(cond, m.as.array->items[mi])) { found = 1; break; }
                        }
                        if (found) { start = (long)i; break; }
                    }
                }
                if (start >= 0) break;
            }
            if (start < 0) start = default_idx;
            if (start < 0) return SIG_NONE; /* no match, no default */

            Env *sw_env = env_new(env);
            /* C-style fallthrough: run cases from `start` onward until break/return */
            for (long i = start; i < (long)ncases; i++) {
                SwitchCase *sc = &s->as.switch_stmt.cases[i];
                for (size_t j = 0; j < sc->count; j++) {
                    Signal sig = exec_stmt(sw_env, sc->stmts[j], ret);
                    if (sig == SIG_BREAK) return SIG_NONE;
                    if (sig == SIG_RETURN) return SIG_RETURN;
                    if (sig == SIG_CONTINUE) return SIG_CONTINUE; /* propagate to enclosing loop */
                }
            }
            return SIG_NONE;
        }

        case STMT_WHILE: {
            for (;;) {
                Value cond = eval(env, s->as.while_stmt.cond);
                if (!value_truthy(cond)) break;
                Env *body_env = env_new(env);
                Signal sig = exec_stmt(body_env, s->as.while_stmt.body, ret);
                if (sig == SIG_BREAK) break;
                if (sig == SIG_RETURN) return SIG_RETURN;
                /* SIG_CONTINUE falls through */
            }
            return SIG_NONE;
        }

        case STMT_DO_WHILE: {
            for (;;) {
                Env *body_env = env_new(env);
                Signal sig = exec_stmt(body_env, s->as.do_while_stmt.body, ret);
                if (sig == SIG_BREAK) break;
                if (sig == SIG_RETURN) return SIG_RETURN;
                /* SIG_CONTINUE falls through to condition check */
                Value cond = eval(env, s->as.do_while_stmt.cond);
                if (!value_truthy(cond)) break;
            }
            return SIG_NONE;
        }

        case STMT_FOR_IN: {
            Value iter = eval(env, s->as.for_in.iterable);
            if (iter.kind != VAL_ARRAY && iter.kind != VAL_STRING)
                rt_error(s->line, "for-in requires an array or string, got %s", value_kind_name(iter.kind));
            Env *loop_env = env_new(env);
            Binding *ib = NULL;
            if (s->as.for_in.index_name) {
                ib = env_define(loop_env, s->as.for_in.index_name, make_int(0), s->as.for_in.index_type, 0);
            }
            Binding *b = env_define(loop_env, s->as.for_in.name, make_nil(), s->as.for_in.type, 0);
            if (iter.kind == VAL_ARRAY) {
                size_t len = iter.as.array->len; /* capture once */
                for (size_t i = 0; i < len; i++) {
                    Value elem = (i < iter.as.array->len) ? iter.as.array->items[i] : make_nil();
                    if (ib) ib->value = coerce_to_type(s->as.for_in.index_type, make_int((long long)i), s->as.for_in.index_name, s->line);
                    b->value = coerce_to_type(s->as.for_in.type, elem, s->as.for_in.name, s->line);
                    Env *body_env = env_new(loop_env);
                    Signal sig = exec_stmt(body_env, s->as.for_in.body, ret);
                    if (sig == SIG_BREAK) break;
                    if (sig == SIG_RETURN) return SIG_RETURN;
                    /* SIG_CONTINUE falls through */
                }
            } else {
                size_t len = strlen(iter.as.string);
                for (size_t i = 0; i < len; i++) {
                    char ch[2]; ch[0] = iter.as.string[i]; ch[1] = '\0';
                    Value elem = make_string(arena_strdup(g_arena, ch));
                    if (ib) ib->value = coerce_to_type(s->as.for_in.index_type, make_int((long long)i), s->as.for_in.index_name, s->line);
                    b->value = coerce_to_type(s->as.for_in.type, elem, s->as.for_in.name, s->line);
                    Env *body_env = env_new(loop_env);
                    Signal sig = exec_stmt(body_env, s->as.for_in.body, ret);
                    if (sig == SIG_BREAK) break;
                    if (sig == SIG_RETURN) return SIG_RETURN;
                    /* SIG_CONTINUE falls through */
                }
            }
            return SIG_NONE;
        }

        case STMT_FOR: {
            Env *loop_env = env_new(env);
            if (s->as.for_stmt.init) exec_stmt(loop_env, s->as.for_stmt.init, ret);
            for (;;) {
                if (s->as.for_stmt.cond) {
                    Value cond = eval(loop_env, s->as.for_stmt.cond);
                    if (!value_truthy(cond)) break;
                }
                Env *body_env = env_new(loop_env);
                Signal sig = exec_stmt(body_env, s->as.for_stmt.body, ret);
                if (sig == SIG_BREAK) break;
                if (sig == SIG_RETURN) return SIG_RETURN;
                /* run post even after continue */
                if (s->as.for_stmt.post) eval(loop_env, s->as.for_stmt.post);
            }
            return SIG_NONE;
        }

        case STMT_RETURN: {
            Value v = make_nil();
            if (s->as.return_stmt.has_value) v = eval(env, s->as.return_stmt.value);
            *ret = v;
            return SIG_RETURN;
        }

        case STMT_BREAK: return SIG_BREAK;
        case STMT_CONTINUE: return SIG_CONTINUE;

        case STMT_FUNC: {
            /* register in current env (top-level ones are hoisted beforehand) */
            Func *fn = (Func *)arena_alloc_zero(g_arena, sizeof(Func));
            fn->name = s->as.func.name;
            fn->params = s->as.func.params;
            fn->param_count = s->as.func.param_count;
            fn->return_type = s->as.func.return_type;
            fn->body = s->as.func.body;
            fn->is_builtin = false;
            fn->needs = s->as.func.needs;
            fn->need_count = s->as.func.need_count;
            fn->fails = s->as.func.fails;
            fn->fail_count = s->as.func.fail_count;
            fn->captured = env; /* nested named function: closure */
            Value v; v.kind = VAL_FUNC; v.as.func = fn;
            env_define(env, s->as.func.name, v, TYPE_ANY, 0);
            return SIG_NONE;
        }

        default:
            rt_error(s->line, "unknown statement");
    }
}

/* ============================================================
 * Entry point
 * ============================================================ */

static void register_builtins(Env *env) {
    for (const BuiltinDef *b = BUILTINS; b->name; b++) {
        Func *fn = (Func *)arena_alloc_zero(g_arena, sizeof(Func));
        fn->name = arena_strdup(g_arena, b->name);
        fn->is_builtin = true;
        fn->builtin_id = b->id;
        fn->return_type = TYPE_ANY;
        Value v; v.kind = VAL_FUNC; v.as.func = fn;
        env_define(env, b->name, v, TYPE_ANY, 0);
    }
}

int interp_run(Program *prog, int argc, char **argv, Arena *arena, const char *source_file) {
    memset(&g_rt, 0, sizeof(g_rt));
    g_arena = arena;
    g_globals = env_new(NULL);
    const char *sf = source_file;
    if (sf && !path_is_abs(sf)) {
        char *cwd = get_cwd_arena();
        sf = path_join_arena(cwd, sf);
    }
    g_current_file = sf ? path_normalize_arena(sf) : NULL;
    g_loaded_modules_count = 0;
    g_loading_modules_count = 0;
    g_import_sources_count = 0;
    if (g_current_file) {
        g_loaded_modules_cap = 8;
        g_loaded_modules = (char **)malloc(g_loaded_modules_cap * sizeof(char *));
        if (g_loaded_modules) g_loaded_modules[g_loaded_modules_count++] = g_current_file;
        else g_loaded_modules_cap = 0;
    }

    /* args array */
    g_args = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
    g_args->cap = (size_t)(argc > 0 ? argc : 1);
    g_args->items = (Value *)arena_alloc(g_arena, g_args->cap * sizeof(Value));
    g_args->len = (size_t)argc;
    for (int i = 0; i < argc; i++) g_args->items[i] = make_string(arena_strdup(g_arena, argv[i]));

    register_builtins(g_globals);

    /* base handler at index 0; uncaught errors land here */
    g_err_top = 0;
    if (setjmp(g_err_jmps[g_err_top]) != 0) {
        g_err_top = 0;
        if (g_err_line > 0) fprintf(stderr, "alpha: runtime error at line %d: %s\n", g_err_line, g_err_msg);
        else fprintf(stderr, "alpha: runtime error: %s\n", g_err_msg);
        for (size_t i = 0; i < g_import_sources_count; i++) free(g_import_sources[i]);
        free(g_import_sources); g_import_sources = NULL; g_import_sources_count = g_import_sources_cap = 0;
        free(g_loaded_modules); g_loaded_modules = NULL; g_loaded_modules_count = g_loaded_modules_cap = 0;
        free(g_loading_modules); g_loading_modules = NULL; g_loading_modules_count = g_loading_modules_cap = 0;
        return 1;
    }
    g_err_top = 1;

    /* hoist top-level declarations (functions + structs) */
    hoist_declares(g_globals, prog);

    /* execute top-level statements (non-declarations) in order */
    Value dummy = make_nil();
    for (size_t i = 0; i < prog->count; i++) {
        Stmt *s = prog->stmts[i];
        if (is_declare(s)) continue;
        Signal sig = exec_stmt(g_globals, s, &dummy);
        if (sig == SIG_BREAK || sig == SIG_CONTINUE)
            rt_error(s->line, "'%s' outside of a loop", sig == SIG_BREAK ? "break" : "continue");
        if (sig == SIG_RETURN)
            rt_error(s->line, "'return' outside of a function");
    }

    /* call main() if present */
    int exit_code = 0;
    Value *mainv = env_get(g_globals, "main");
    if (mainv && mainv->kind == VAL_FUNC && !mainv->as.func->is_builtin) {
        Func *m = mainv->as.func;
        if (m->param_count != 0) rt_error(m->body ? m->body->line : 0, "main must take no arguments");
        Value ret = call_func(m, NULL, 0, 0);
        if (ret.kind == VAL_INT) exit_code = (int)ret.as.integer;
    }

    for (size_t i = 0; i < g_import_sources_count; i++) free(g_import_sources[i]);
    free(g_import_sources); g_import_sources = NULL; g_import_sources_count = g_import_sources_cap = 0;
    free(g_loaded_modules); g_loaded_modules = NULL; g_loaded_modules_count = g_loaded_modules_cap = 0;
    free(g_loading_modules); g_loading_modules = NULL; g_loading_modules_count = g_loading_modules_cap = 0;
    return exit_code;
}

/* ---------- REPL ---------- */

/* Execute one parsed REPL input. setjmp lives at this function's scope (same
 * shape as interp_run), so runtime errors unwind here and the REPL continues. */
static int repl_exec(Program *prog) {
    g_err_top = 0;
    if (setjmp(g_err_jmps[0]) != 0) {
        g_err_top = 0;
        if (g_err_line > 0) fprintf(stderr, "runtime error at line %d: %s\n", g_err_line, g_err_msg);
        else fprintf(stderr, "runtime error: %s\n", g_err_msg);
        return 1;
    }
    g_err_top = 1;

    /* hoist declarations from this input */
    hoist_declares(g_globals, prog);
    Value dummy = make_nil();
    for (size_t i = 0; i < prog->count; i++) {
        Stmt *s = prog->stmts[i];
        if (is_declare(s)) continue;
        if (s->kind == STMT_EXPR) {
            /* echo expression results like a classic REPL */
            Value v = eval(g_globals, s->as.expr);
            if (v.kind != VAL_NIL) printf("%s\n", value_to_string(v, 0));
            continue;
        }
        Signal sig = exec_stmt(g_globals, s, &dummy);
        if (sig == SIG_BREAK || sig == SIG_CONTINUE)
            rt_error(s->line, "'%s' outside of a loop", sig == SIG_BREAK ? "break" : "continue");
        if (sig == SIG_RETURN)
            rt_error(s->line, "'return' outside of a function");
    }
    g_err_top = 0;
    return 0;
}

/* Heuristic: does the accumulated REPL input need more lines? Tracks bracket
 * depth and unterminated strings/comments. */
static int repl_needs_more(const char *s) {
    int depth = 0;
    int in_str = 0, in_chr = 0, in_line = 0, in_block = 0, esc = 0;
    for (const char *p = s; *p; p++) {
        char ch = *p;
        if (in_line) { if (ch == '\n') in_line = 0; continue; }
        if (in_block) { if (ch == '*' && p[1] == '/') { in_block = 0; p++; } continue; }
        if (in_str) { if (esc) esc = 0; else if (ch == '\\') esc = 1; else if (ch == '"') in_str = 0; continue; }
        if (in_chr) { if (esc) esc = 0; else if (ch == '\\') esc = 1; else if (ch == '\'') in_chr = 0; continue; }
        if (ch == '"') in_str = 1;
        else if (ch == '\'') in_chr = 1;
        else if (ch == '/' && p[1] == '/') { in_line = 1; p++; }
        else if (ch == '/' && p[1] == '*') { in_block = 1; p++; }
        else if (ch == '{' || ch == '(' || ch == '[') depth++;
        else if (ch == '}' || ch == ')' || ch == ']') depth--;
    }
    return in_str || in_chr || in_block || depth > 0;
}

int interp_repl(Arena *arena) {
    g_arena = arena;
    g_globals = env_new(NULL);
    g_current_file = NULL;
    g_loaded_modules_count = 0;
    g_loading_modules_count = 0;
    g_import_sources_count = 0;
    g_args = (Array *)arena_alloc_zero(g_arena, sizeof(Array));
    g_args->cap = 1;
    g_args->items = (Value *)arena_alloc(g_arena, sizeof(Value));
    g_args->len = 0;
    register_builtins(g_globals);
    g_err_top = 0;

    char line[4096];
    char input[16384];
    size_t ilen = 0;
    input[0] = '\0';
    enum { REPL_HIST_MAX = 100 };
    static char *hist[REPL_HIST_MAX];
    int hist_count = 0;
    printf("Alpha REPL (type 'exit' or Ctrl-D to quit; 'history', 'clear')\n");
    for (;;) {
        printf(ilen == 0 ? "> " : ".. "); fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) { printf("\n"); break; }
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (ilen == 0) {
            if (n == 0) continue;
            if (strcmp(line, "exit") == 0 || strcmp(line, "quit") == 0) break;
            if (strcmp(line, "history") == 0) {
                for (int i = 0; i < hist_count; i++) printf("%3d  %s\n", i + 1, hist[i]);
                continue;
            }
            if (strcmp(line, "clear") == 0) { hist_count = 0; continue; }
        }
        if (ilen + n + 2 > sizeof(input)) { fprintf(stderr, "input too long, discarded\n"); ilen = 0; input[0] = '\0'; continue; }
        if (ilen > 0) input[ilen++] = '\n';
        memcpy(input + ilen, line, n + 1);
        ilen += n;
        if (repl_needs_more(input)) continue;

        if (hist_count < REPL_HIST_MAX) hist[hist_count++] = arena_strdup(g_arena, input);
        else {
            memmove(hist, hist + 1, (REPL_HIST_MAX - 1) * sizeof(char *));
            hist[REPL_HIST_MAX - 1] = arena_strdup(g_arena, input);
        }

        char err[512]; err[0] = '\0';
        int err_line = 0, err_col = 0;
        Program prog;
        memset(&prog, 0, sizeof(prog));
        if (!parse_program(input, "<repl>", g_arena, &prog, err, sizeof(err), &err_line, &err_col)) {
            fprintf(stderr, "parse error: %s\n", err);
        } else {
            repl_exec(&prog);
        }
        ilen = 0;
        input[0] = '\0';
    }

    for (size_t i = 0; i < g_import_sources_count; i++) free(g_import_sources[i]);
    free(g_import_sources); g_import_sources = NULL; g_import_sources_count = g_import_sources_cap = 0;
    free(g_loaded_modules); g_loaded_modules = NULL; g_loaded_modules_count = g_loaded_modules_cap = 0;
    free(g_loading_modules); g_loading_modules = NULL; g_loading_modules_count = g_loading_modules_cap = 0;
    return 0;
}











