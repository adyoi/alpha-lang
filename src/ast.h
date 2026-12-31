/* ast.h - abstract syntax tree for the Alpha language. */
#ifndef ALPHA_AST_H
#define ALPHA_AST_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    TYPE_VOID,
    TYPE_INT,
    TYPE_FLOAT,
    TYPE_BOOL,
    TYPE_STRING,
    TYPE_ARRAY,
    TYPE_FUNC,
    TYPE_STRUCT,
    TYPE_INFER,
    TYPE_ANY
} TypeKind;

const char *type_kind_name(TypeKind t); /* defined in parser.c */

/* ---------- expressions ---------- */

typedef enum {
    EXPR_INT,
    EXPR_FLOAT,
    EXPR_BOOL,
    EXPR_STRING,
    EXPR_NIL,
    EXPR_VAR,
    EXPR_UNARY,
    EXPR_BINARY,
    EXPR_ASSIGN,
    EXPR_CALL,
    EXPR_INDEX,
    EXPR_ARRAY,
    EXPR_OPT_INDEX,
    EXPR_SLICE,
    EXPR_SIZEOF,
    EXPR_ALIGNOF,
    EXPR_INCDEC,
    EXPR_TERNARY,
    EXPR_INTERP,
    EXPR_SPREAD,
    EXPR_FUNC,
    EXPR_DESTRUCT_ASSIGN,
    EXPR_FIELD,      /* object.name: struct field / method / enum member */
    EXPR_STRUCT      /* Type{a, b} / Type{x: a}: struct literal */
} ExprKind;

typedef enum {
    OP_NEG,   /* unary - */
    OP_NOT,   /* unary ! */
    OP_BITNOT,/* unary ~ */
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD,
    OP_EQ, OP_NEQ, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_AND, OP_OR, OP_NULL_COALESCE,
    OP_BITAND, OP_BITOR, OP_BITXOR, OP_LSHIFT, OP_RSHIFT,
    OP_POW,
    OP_IN,
    OP_RANGE,
    OP_RANGE_INCL,
    OP_PIPE
} OpKind;

typedef enum {
    ASSIGN_SET,
    ASSIGN_ADD, ASSIGN_SUB, ASSIGN_MUL, ASSIGN_DIV, ASSIGN_MOD,
    ASSIGN_BITAND, ASSIGN_BITOR, ASSIGN_BITXOR, ASSIGN_LSHIFT, ASSIGN_RSHIFT,
    ASSIGN_POW
} AssignOp;

typedef struct Expr Expr;

struct Expr {
    ExprKind kind;
    int line;
    union {
        long long int_value;
        double float_value;
        bool bool_value;
        char *string_value;                 /* EXPR_STRING */
        char *var_name;                     /* EXPR_VAR */
        struct { OpKind op; Expr *operand; } unary;
        struct { OpKind op; Expr *left; Expr *right; } binary;
        struct { AssignOp op; Expr *target; Expr *value; } assign;
        struct { Expr *callee; Expr **args; size_t arg_count; } call;
        struct { Expr *object; Expr *index; } index;
        struct { Expr *object; Expr *start; Expr *end; Expr *step; bool has_start; bool has_end; bool has_step; } slice; /* EXPR_SLICE */
        TypeKind sizeof_type; /* EXPR_SIZEOF */
        struct { Expr **items; size_t count; } array; /* EXPR_ARRAY */
        struct { Expr *target; bool is_inc; bool is_prefix; } incdec; /* EXPR_INCDEC */
        struct { Expr *cond; Expr *then_expr; Expr *else_expr; } ternary; /* EXPR_TERNARY */
        struct { char **parts; Expr **exprs; size_t count; } interp; /* EXPR_INTERP: count exprs, count+1 parts */
        Expr *spread_expr; /* EXPR_SPREAD */
        struct { TypeKind return_type; void *params; size_t param_count; void *body; } func_lit; /* EXPR_FUNC: params=Param*, body=Stmt* */
        struct { char **names; size_t count; char *rest_name; int rest_index; Expr *value; } destruct_assign;
        struct { Expr *object; char *name; } field;                                            /* EXPR_FIELD */
        struct { char *type_name; Expr **items; size_t count; char **keys; } struct_lit;      /* EXPR_STRUCT */ /* EXPR_DESTRUCT_ASSIGN */
    } as;
};

/* ---------- statements ---------- */

typedef enum {
    STMT_EXPR,
    STMT_VAR_DECL,
    STMT_BLOCK,
    STMT_IF,
    STMT_SWITCH,
    STMT_TRY,
    STMT_ENUM,
    STMT_STRUCT,
    STMT_TYPEDEF,
    STMT_EMPTY,
    STMT_STATIC_ASSERT,
    STMT_IMPORT,
    STMT_THROW,
    STMT_PROVIDE,
    STMT_WHILE,
    STMT_DO_WHILE,
    STMT_FOR,
    STMT_FOR_IN,
    STMT_RETURN,
    STMT_BREAK,
    STMT_CONTINUE,
    STMT_FUNC,
    STMT_VAR_DECLS,
    STMT_DESTRUCT_ARRAY
} StmtKind;

typedef struct Stmt Stmt;

typedef struct {
    TypeKind type;
    char *name;
    Expr *default_value; /* NULL if no default */
} Param;

typedef struct EnumMember { char *name; long long value; } EnumMember;

typedef struct SwitchCase {
    Expr **matches;     /* NULL for default */
    size_t match_count;
    Stmt **stmts;
    size_t count;
} SwitchCase;

struct Stmt {
    StmtKind kind;
    int line;
    union {
        Expr *expr;                                            /* STMT_EXPR */
        struct { TypeKind type; char *name; Expr *init; bool has_init; bool is_const; char *sname; } var_decl; /* sname: struct type name for zero-init */
        struct { Stmt **stmts; size_t count; } block;
        struct { Expr *cond; Stmt *then_branch; Stmt *else_branch; } if_stmt;
        struct { Expr *cond; SwitchCase *cases; size_t case_count; } switch_stmt;
        struct { Stmt *try_block; Stmt *catch_block; char *catch_name; Stmt *finally_block; } try_stmt; /* STMT_TRY */
        struct { char *name; EnumMember *members; size_t count; } enum_decl; /* STMT_ENUM */
        struct { char *name; char **field_names; TypeKind *field_types; size_t count; } struct_decl; /* STMT_STRUCT */
        struct { TypeKind type; char *name; } typedef_decl; /* STMT_TYPEDEF */
        struct { Expr *value; } throw_stmt; /* STMT_THROW */
        struct { char *name; Expr *value; } provide; /* STMT_PROVIDE */
        struct { Expr *cond; char *msg; } static_assert_stmt; /* STMT_STATIC_ASSERT */
        struct { char *path; } import_stmt; /* STMT_IMPORT */
        struct { Expr *cond; Stmt *body; } while_stmt;
        struct { Expr *cond; Stmt *body; } do_while_stmt;
        struct { Stmt *init; Expr *cond; Expr *post; Stmt *body; } for_stmt;
        struct { TypeKind type; char *name; TypeKind index_type; char *index_name; Expr *iterable; Stmt *body; } for_in;
        struct { Expr *value; bool has_value; } return_stmt;
        struct {
            TypeKind return_type;
            char *name;
            Param *params;
            size_t param_count;
            Stmt *body;      /* block */
            char **needs;     /* services from `needs A, B` (NULL if none) */
            size_t need_count;
            char **fails;     /* effect kinds from `fails E1, E2` (NULL if none) */
            size_t fail_count;
        } func;
        struct { TypeKind type; char **names; size_t count; Expr *init; bool is_const; char *rest_name; int rest_index; } destruct; /* STMT_DESTRUCT_ARRAY */
    } as;
};

/* ---------- program ---------- */

typedef struct {
    Stmt **stmts;
    size_t count;
} Program;

#endif /* ALPHA_AST_H */
