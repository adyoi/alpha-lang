/* value.h - runtime values. */
#ifndef ALPHA_VALUE_H
#define ALPHA_VALUE_H

#include <stdbool.h>
#include <stddef.h>

#include "ast.h"

typedef enum {
    VAL_NIL,
    VAL_BOOL,
    VAL_INT,
    VAL_FLOAT,
    VAL_STRING,
    VAL_ARRAY,
    VAL_FUNC,
    VAL_STRUCT
} ValueKind;

typedef struct Value Value;
typedef struct { Value *items; size_t len; size_t cap; } Array;

/* struct type declaration (v0.1.248): name + ordered field names/types */
typedef struct {
    char *name;
    char **field_names;
    TypeKind *field_types;
    size_t count;
} StructDef;

struct Env;                 /* interp.c environment chain (closure capture) */

typedef struct Func {
    char *name;
    Param *params;          /* param names + declared types */
    size_t param_count;
    TypeKind return_type;
    Stmt *body;             /* NULL for builtins */
    bool is_builtin;
    int builtin_id;
    struct Env *captured;   /* closure: defining env (NULL = globals) */
    char **needs;           /* services declared via `needs` (NULL if none) */
    size_t need_count;
    char **fails;           /* effect kinds declared via `fails` (NULL if none) */
    size_t fail_count;
} Func;

typedef struct {
    StructDef *def;
    Value *fields;          /* one value per declared field, in order */
} StructValue;

struct Value {
    ValueKind kind;
    union {
        bool boolean;
        long long integer;
        double number;
        char *string;       /* arena-owned, immutable */
        Array *array;       /* arena-owned, shared reference */
        Func *func;         /* arena-owned */
        StructValue *strct; /* arena-owned */
    } as;
};

const char *value_kind_name(ValueKind k);

#endif /* ALPHA_VALUE_H */
