#include "parser.h"

#include <setjmp.h>
#include <stdio.h>
#include <string.h>

/* ---------- parser state ---------- */

typedef struct {
    Lexer lx;
    Token cur;     /* current lookahead */
    Token prev;    /* last consumed */
    Arena *arena;
    jmp_buf jmp;
    char *err;
    size_t err_len;
    int err_line;
    int err_col;
} Parser;

/* ---------- type name ---------- */

const char *type_kind_name(TypeKind t) {
    switch (t) {
        case TYPE_VOID: return "void";
        case TYPE_INT: return "int";
        case TYPE_FLOAT: return "float";
        case TYPE_BOOL: return "bool";
        case TYPE_STRING: return "string";
        case TYPE_ARRAY: return "array";
        case TYPE_FUNC: return "func";
        case TYPE_STRUCT: return "struct";
        case TYPE_INFER: return "var";
        case TYPE_ANY: return "any";
        default: return "?";
    }
}

/* ---------- error ---------- */

_Noreturn static void parse_error(Parser *p, int line, int col, const char *msg) {
    if (p->err && p->err_len) snprintf(p->err, p->err_len, "%s", msg);
    p->err_line = line;
    p->err_col = col;
    longjmp(p->jmp, 1);
}

/* ---------- token stream ---------- */

static void advance(Parser *p) {
    p->prev = p->cur;
    p->cur = lexer_next(&p->lx);
    if (p->cur.kind == TK_ERROR) {
        parse_error(p, p->cur.line, p->cur.col, p->cur.text ? p->cur.text : "lexical error");
    }
}

static int check(Parser *p, TokenKind k) { return p->cur.kind == k; }

static int match(Parser *p, TokenKind k) {
    if (check(p, k)) { advance(p); return 1; }
    return 0;
}

static void expect(Parser *p, TokenKind k, const char *msg) {
    if (check(p, k)) { advance(p); return; }
    char buf[256];
    snprintf(buf, sizeof(buf), "%s (found %s)", msg, token_kind_name(p->cur.kind));
    parse_error(p, p->cur.line, p->cur.col, buf);
}

/* ---------- arena helpers ---------- */

static Expr *new_expr(Parser *p, ExprKind kind, int line) {
    Expr *e = (Expr *)arena_alloc_zero(p->arena, sizeof(Expr));
    e->kind = kind;
    e->line = line;
    return e;
}

static Stmt *new_stmt(Parser *p, StmtKind kind, int line) {
    Stmt *s = (Stmt *)arena_alloc_zero(p->arena, sizeof(Stmt));
    s->kind = kind;
    s->line = line;
    return s;
}

typedef struct { void **items; size_t count; size_t cap; } PtrVec;

static void vec_push(Parser *p, PtrVec *v, void *item) {
    if (v->count >= v->cap) {
        size_t newcap = v->cap ? v->cap * 2 : 4;
        void **ni = (void **)arena_alloc(p->arena, newcap * sizeof(void *));
        if (v->items) memcpy(ni, v->items, v->count * sizeof(void *));
        v->items = ni;
        v->cap = newcap;
    }
    v->items[v->count++] = item;
}

/* Parse an optional "kw I1, I2" clause (needs/fails). Returns the names
 * (PtrVec-owned) and count; NULL/0 if the clause is absent. */
static char **parse_kind_clause(Parser *p, TokenKind kw, size_t *count) {
    *count = 0;
    if (!match(p, kw)) return NULL;
    PtrVec names = {0};
    do {
        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected an identifier in the clause");
        vec_push(p, &names, p->cur.text);
        advance(p);
    } while (match(p, TK_COMMA));
    *count = names.count;
    return (char **)names.items;
}

/* ---------- forward decls ---------- */

static Expr *parse_primary(Parser *p);
static Expr *parse_postfix(Parser *p);
static Expr *parse_unary(Parser *p);
static Expr *parse_binary(Parser *p, int min_prec);
static Expr *parse_assign(Parser *p);
static Expr *parse_expression(Parser *p);
static Stmt *parse_statement(Parser *p);
static int is_type_start(Parser *p);
static Stmt *parse_block(Parser *p);

/* ---------- types ---------- */

/* registered `typedef` aliases (name -> underlying TypeKind) */
#define TYPEDEF_MAX 256
static char g_typedef_names[TYPEDEF_MAX][64];
static TypeKind g_typedef_kinds[TYPEDEF_MAX];
static int g_typedef_count = 0;

static int find_typedef(const char *name) {
    for (int i = 0; i < g_typedef_count; i++) if (strcmp(g_typedef_names[i], name) == 0) return i;
    return -1;
}

static int is_type_keyword(TokenKind k) {
    return k == TK_KW_INT || k == TK_KW_FLOAT || k == TK_KW_BOOL ||
           k == TK_KW_STRING || k == TK_KW_VOID || k == TK_KW_ARRAY ||
           k == TK_KW_FUNC || k == TK_KW_VAR ||
           k == TK_KW_CHAR || k == TK_KW_DOUBLE || k == TK_KW_LONG ||
           k == TK_KW_SHORT || k == TK_KW_SIGNED || k == TK_KW_UNSIGNED;
}

static TypeKind type_from_keyword(TokenKind k) {
    switch (k) {
        case TK_KW_INT: return TYPE_INT;
        case TK_KW_CHAR: return TYPE_INT; /* Alpha has no distinct char type */
        case TK_KW_DOUBLE: return TYPE_FLOAT; /* Alpha float is double */
        case TK_KW_LONG: return TYPE_INT; /* Alpha int is long long */
        case TK_KW_SHORT: return TYPE_INT;
        case TK_KW_SIGNED: return TYPE_INT;
        case TK_KW_UNSIGNED: return TYPE_INT;
        case TK_KW_FLOAT: return TYPE_FLOAT;
        case TK_KW_BOOL: return TYPE_BOOL;
        case TK_KW_STRING: return TYPE_STRING;
        case TK_KW_VOID: return TYPE_VOID;
        case TK_KW_ARRAY: return TYPE_ARRAY;
        case TK_KW_FUNC: return TYPE_FUNC;
        case TK_KW_VAR: return TYPE_INFER;
        default: return TYPE_ANY;
    }
}

static TypeKind parse_type(Parser *p) {
    TypeKind t;
    if (p->cur.kind == TK_IDENT && find_typedef(p->cur.text ? p->cur.text : "") >= 0) {
        t = g_typedef_kinds[find_typedef(p->cur.text)];
        advance(p);
    } else if (is_type_keyword(p->cur.kind)) {
        t = type_from_keyword(p->cur.kind);
        advance(p);
    } else {
        parse_error(p, p->cur.line, p->cur.col,
                    "expected a type name (int, float, bool, string, array, func, void)");
    }
    if (p->cur.kind == TK_LBRACKET) {
        /* only consume as array type suffix when it's `[]` */
        Lexer saved_lx = p->lx;
        Token saved_cur = p->cur;
        Token saved_prev = p->prev;
        advance(p); /* consume '[' */
        if (match(p, TK_RBRACKET)) {
            t = TYPE_ARRAY;
        } else {
            /* not a type suffix (likely destructuring); restore */
            p->lx = saved_lx;
            p->cur = saved_cur;
            p->prev = saved_prev;
        }
    }
    return t;
}

/* ---------- expressions ---------- */

typedef struct { TokenKind tok; OpKind op; int prec; } BinInfo;

static const BinInfo BIN_TABLE[] = {
    {TK_PIPE_GT, OP_PIPE, 1},
    {TK_OR, OP_OR, 1},
    {TK_QUESTION_QUESTION, OP_NULL_COALESCE, 1},
    {TK_AND, OP_AND, 2},
    {TK_PIPE, OP_BITOR, 3},
    {TK_CARET, OP_BITXOR, 4},
    {TK_AMP, OP_BITAND, 5},
    {TK_EQ, OP_EQ, 6}, {TK_NEQ, OP_NEQ, 6},
    {TK_LT, OP_LT, 7}, {TK_LE, OP_LE, 7}, {TK_GT, OP_GT, 7}, {TK_GE, OP_GE, 7}, {TK_KW_IN, OP_IN, 7},
    {TK_LSHIFT, OP_LSHIFT, 8}, {TK_RSHIFT, OP_RSHIFT, 8},
    {TK_DOTDOT, OP_RANGE, 8},
    {TK_DOTDOT_EQ, OP_RANGE_INCL, 8},
    {TK_PLUS, OP_ADD, 9}, {TK_MINUS, OP_SUB, 9},
    {TK_STAR, OP_MUL, 10}, {TK_SLASH, OP_DIV, 10}, {TK_PERCENT, OP_MOD, 10},
    {TK_STAR_STAR, OP_POW, 11},
    {TK_EOF, OP_ADD, -1}
};

static int bin_prec(TokenKind k, OpKind *op_out) {
    for (const BinInfo *b = BIN_TABLE; b->prec >= 0; b++) {
        if (b->tok == k) { *op_out = b->op; return b->prec; }
    }
    return -1;
}

static void check_assign_target(Parser *p, Expr *target) {
    if (target->kind != EXPR_VAR && target->kind != EXPR_INDEX && target->kind != EXPR_FIELD) {
        parse_error(p, target->line, p->cur.col, "invalid assignment target");
    }
}

static AssignOp assign_op_from_token(TokenKind k) {
    switch (k) {
        case TK_PLUS_ASSIGN: return ASSIGN_ADD;
        case TK_MINUS_ASSIGN: return ASSIGN_SUB;
        case TK_STAR_ASSIGN: return ASSIGN_MUL;
        case TK_SLASH_ASSIGN: return ASSIGN_DIV;
        case TK_PERCENT_ASSIGN: return ASSIGN_MOD;
        case TK_AMP_ASSIGN: return ASSIGN_BITAND;
        case TK_PIPE_ASSIGN: return ASSIGN_BITOR;
        case TK_CARET_ASSIGN: return ASSIGN_BITXOR;
        case TK_LSHIFT_ASSIGN: return ASSIGN_LSHIFT;
        case TK_RSHIFT_ASSIGN: return ASSIGN_RSHIFT;
        case TK_STAR_STAR_ASSIGN: return ASSIGN_POW;
        default: return ASSIGN_SET;
    }
}

static Expr *parse_expr_from_source(Parser *parent, const char *src, int line) {
    (void)line;
    Parser sub;
    memset(&sub, 0, sizeof(sub));
    lexer_init(&sub.lx, src, parent->arena);
    sub.arena = parent->arena;
    sub.err = parent->err;
    sub.err_len = parent->err_len;
    sub.err_line = 0;
    sub.err_col = 0;
    if (setjmp(sub.jmp) != 0) {
        parent->err_line = sub.err_line;
        parent->err_col = sub.err_col;
        longjmp(parent->jmp, 1);
    }
    advance(&sub);
    Expr *e = parse_expression(&sub);
    if (!check(&sub, TK_EOF)) {
        parse_error(parent, sub.cur.line, sub.cur.col, "unexpected token in string interpolation expression");
    }
    return e;
}

static Expr *parse_primary(Parser *p) {
    int line = p->cur.line;
    Token t = p->cur;

    /* C11 _Alignof ( type ) -> alignment */
    if (t.kind == TK_KW_ALIGNOF) {
        advance(p);
        expect(p, TK_LPAREN, "expected '(' after '_Alignof'");
        Expr *e = new_expr(p, EXPR_ALIGNOF, line);
        e->as.sizeof_type = parse_type(p);
        expect(p, TK_RPAREN, "expected ')' after _Alignof");
        return e;
    }

    /* sizeof ( type ) -> compile-time-ish size; also sizeof (expr) returns size of value's type at runtime */
    if (t.kind == TK_KW_SIZEOF) {
        advance(p);
        expect(p, TK_LPAREN, "expected '(' after 'sizeof'");
        Expr *e = new_expr(p, EXPR_SIZEOF, line);
        e->as.sizeof_type = TYPE_ANY;
        /* try type-name first */
        if (is_type_start(p)) {
            /* lookahead: type followed by ')' -> sizeof(type) */
            /* parse_type then expect ')' */
            TypeKind tk = parse_type(p);
            e->as.sizeof_type = tk;
        } else {
            /* sizeof(expr): we don't keep it; evaluate type at runtime is overkill. */
            /* represent as TYPE_ANY + a wrapped expr is not supported in this subset; */
            /* simplest: parse and discard, treat as TYPE_ANY size. But better: unsupported. */
            parse_error(p, p->cur.line, p->cur.col, "sizeof expects a type name");
        }
        expect(p, TK_RPAREN, "expected ')' after sizeof");
        return e;
    }

    if (t.kind == TK_INT) {
        advance(p);
        Expr *e = new_expr(p, EXPR_INT, line);
        e->as.int_value = t.int_value;
        return e;
    }
    if (t.kind == TK_FLOAT) {
        advance(p);
        Expr *e = new_expr(p, EXPR_FLOAT, line);
        e->as.float_value = t.float_value;
        return e;
    }
    if (t.kind == TK_STRING) {
        advance(p);
        Expr *e = new_expr(p, EXPR_STRING, line);
        e->as.string_value = t.text;
        return e;
    }
    if (t.kind == TK_STRING_INTERP) {
        advance(p);
        int total = t.interp_count; /* lit, expr, lit, ... lit */
        size_t expr_count = (total > 0) ? (size_t)((total - 1) / 2) : 0;
        Expr *e = new_expr(p, EXPR_INTERP, line);
        e->as.interp.count = expr_count;
        e->as.interp.parts = (char **)arena_alloc(p->arena, (expr_count + 1) * sizeof(char*));
        e->as.interp.exprs = (Expr **)arena_alloc(p->arena, (expr_count ? expr_count : 1) * sizeof(Expr*));
        for (size_t i = 0; i < expr_count + 1; i++) {
            e->as.interp.parts[i] = t.interp_parts[i * 2];
        }
        for (size_t i = 0; i < expr_count; i++) {
            const char *src = t.interp_parts[i * 2 + 1];
            e->as.interp.exprs[i] = parse_expr_from_source(p, src, line);
        }
        return e;
    }
    if (t.kind == TK_KW_TRUE) { advance(p); Expr *e = new_expr(p, EXPR_BOOL, line); e->as.bool_value = true; return e; }
    if (t.kind == TK_KW_FALSE) { advance(p); Expr *e = new_expr(p, EXPR_BOOL, line); e->as.bool_value = false; return e; }
    if (t.kind == TK_KW_NULL) { advance(p); return new_expr(p, EXPR_NIL, line); }

    if (t.kind == TK_KW_FUNC) {
        /* anonymous function expression: func(params) { body } */
        advance(p); /* consume 'func' */
        expect(p, TK_LPAREN, "expected '(' after 'func' in anonymous function");
        PtrVec params = {0};
        int saw_default = 0;
        if (!check(p, TK_RPAREN)) {
            do {
                if (check(p, TK_RPAREN)) break;
                TypeKind ptype = parse_type(p);
                if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected parameter name");
                Param *param = (Param *)arena_alloc_zero(p->arena, sizeof(Param));
                param->type = ptype;
                param->name = p->cur.text;
                advance(p);
                param->default_value = NULL;
                if (match(p, TK_ASSIGN)) { param->default_value = parse_expression(p); saw_default = 1; }
                else if (saw_default) { parse_error(p, p->cur.line, p->cur.col, "parameter without default cannot follow a default parameter"); }
                vec_push(p, &params, param);
            } while (match(p, TK_COMMA));
        }
        expect(p, TK_RPAREN, "expected ')' after parameters");
        if (!check(p, TK_LBRACE)) parse_error(p, p->cur.line, p->cur.col, "expected '{' for anonymous function body");
        Stmt *body = parse_block(p);
        Expr *e = new_expr(p, EXPR_FUNC, line);
        e->as.func_lit.return_type = TYPE_ANY;
        e->as.func_lit.param_count = params.count;
        Param *parr = (Param *)arena_alloc_zero(p->arena, sizeof(Param) * (params.count ? params.count : 1));
        for (size_t i = 0; i < params.count; i++) parr[i] = *(Param *)params.items[i];
        e->as.func_lit.params = parr;
        e->as.func_lit.body = body;
        return e;
    }

    if (t.kind == TK_IDENT) {
        int td = find_typedef(t.text ? t.text : "");
        advance(p);
        if (td >= 0 && g_typedef_kinds[td] == TYPE_STRUCT && check(p, TK_LBRACE)) {
            /* struct literal: Name{a, b} / Name{x: a} (positional and keyed
             * may be mixed; positional fills fields in declaration order) */
            advance(p); /* '{' */
            PtrVec items = {0};
            PtrVec keys = {0};
            if (!check(p, TK_RBRACE)) {
                do {
                    if (check(p, TK_RBRACE)) break; /* trailing comma */
                    if (check(p, TK_IDENT)) {
                        /* keyed field? IDENT ':' */
                        Lexer slx = p->lx;
                        Token scur = p->cur, sprev = p->prev;
                        char *k = p->cur.text;
                        advance(p);
                        if (check(p, TK_COLON)) {
                            advance(p);
                            vec_push(p, &keys, k);
                            vec_push(p, &items, parse_expression(p));
                        } else {
                            p->lx = slx; p->cur = scur; p->prev = sprev;
                            vec_push(p, &keys, NULL);
                            vec_push(p, &items, parse_expression(p));
                        }
                    } else {
                        vec_push(p, &keys, NULL);
                        vec_push(p, &items, parse_expression(p));
                    }
                } while (match(p, TK_COMMA));
            }
            expect(p, TK_RBRACE, "expected '}' after struct literal fields");
            Expr *e = new_expr(p, EXPR_STRUCT, line);
            e->as.struct_lit.type_name = t.text;
            e->as.struct_lit.count = items.count;
            e->as.struct_lit.items = (Expr **)items.items;
            e->as.struct_lit.keys = keys.count ? (char **)keys.items : NULL;
            return e;
        }
        Expr *e = new_expr(p, EXPR_VAR, line);
        e->as.var_name = t.text;
        return e;
    }

    if (match(p, TK_LPAREN)) {
        Expr *e = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')'");
        return e;
    }

    if (match(p, TK_LBRACKET)) { /* array literal */
        PtrVec items = {0};
        if (!check(p, TK_RBRACKET)) {
            do {
                if (check(p, TK_RBRACKET)) break; /* trailing comma */
                if (match(p, TK_ELLIPSIS)) {
                    int sline = p->prev.line;
                    Expr *inner = parse_expression(p);
                    Expr *sp = new_expr(p, EXPR_SPREAD, sline);
                    sp->as.spread_expr = inner;
                    vec_push(p, &items, sp);
                } else {
                    Expr *item = parse_expression(p);
                    vec_push(p, &items, item);
                }
            } while (match(p, TK_COMMA));
        }
        expect(p, TK_RBRACKET, "expected ']' after array literal");
        Expr *e = new_expr(p, EXPR_ARRAY, line);
        e->as.array.count = items.count;
        e->as.array.items = (Expr **)items.items;
        return e;
    }

    char buf[160];
    snprintf(buf, sizeof(buf), "unexpected token %s", token_kind_name(t.kind));
    parse_error(p, line, t.col, buf);
}

static Expr *parse_postfix(Parser *p) {
    Expr *expr = parse_primary(p);
    for (;;) {
        if (match(p, TK_LPAREN)) { /* call */
            PtrVec args = {0};
            if (!check(p, TK_RPAREN)) {
                do {
                    if (check(p, TK_RPAREN)) break; /* trailing comma */
                    if (match(p, TK_ELLIPSIS)) {
                        int sline = p->prev.line;
                        Expr *inner = parse_expression(p);
                        Expr *sp = new_expr(p, EXPR_SPREAD, sline);
                        sp->as.spread_expr = inner;
                        vec_push(p, &args, sp);
                    } else {
                        Expr *arg = parse_expression(p);
                        vec_push(p, &args, arg);
                    }
                } while (match(p, TK_COMMA));
            }
            expect(p, TK_RPAREN, "expected ')' after arguments");
            Expr *call = new_expr(p, EXPR_CALL, expr->line);
            call->as.call.callee = expr;
            call->as.call.arg_count = args.count;
            call->as.call.args = (Expr **)args.items;
            expr = call;
            continue;
        }
        if (match(p, TK_LBRACKET)) { /* index or slice */
            int line = p->prev.line;
            Expr *start = NULL; Expr *end = NULL; Expr *step = NULL;
            int has_start = 0, has_end = 0, has_step = 0;
            if (check(p, TK_COLON)) {
                has_start = 0;
            } else {
                start = parse_expression(p);
                has_start = 1;
            }
            if (match(p, TK_COLON)) {
                if (!check(p, TK_COLON) && !check(p, TK_RBRACKET)) { end = parse_expression(p); has_end = 1; }
                if (match(p, TK_COLON)) {
                    if (!check(p, TK_RBRACKET)) { step = parse_expression(p); has_step = 1; }
                }
                expect(p, TK_RBRACKET, "expected ']' after slice");
                Expr *sl = new_expr(p, EXPR_SLICE, line);
                sl->as.slice.object = expr;
                sl->as.slice.start = start;
                sl->as.slice.end = end;
                sl->as.slice.step = step;
                sl->as.slice.has_start = has_start != 0;
                sl->as.slice.has_end = has_end != 0;
                sl->as.slice.has_step = has_step != 0;
                expr = sl;
                continue;
            }
            expect(p, TK_RBRACKET, "expected ']' after index");
            Expr *idx = new_expr(p, EXPR_INDEX, line);
            idx->as.index.object = expr;
            idx->as.index.index = start;
            expr = idx;
            continue;
        }
        if (match(p, TK_QUESTION_DOT)) { /* a?.[i] : optional index; null-safe */
            if (!match(p, TK_LBRACKET)) parse_error(p, p->cur.line, p->cur.col, "expected '[' after '?.'");
            int line = p->cur.line;
            Expr *index = parse_expression(p);
            expect(p, TK_RBRACKET, "expected ']' after optional index");
            Expr *idx = new_expr(p, EXPR_OPT_INDEX, line);
            idx->as.index.object = expr;
            idx->as.index.index = index;
            expr = idx;
            continue;
        }
        if (match(p, TK_DOT)) { /* field / method / enum-member access: obj.name */
            if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected member name after '.'");
            char *member = p->cur.text;
            advance(p);
            Expr *fe = new_expr(p, EXPR_FIELD, expr->line);
            fe->as.field.object = expr;
            fe->as.field.name = member;
            expr = fe;
            continue;
        }
        break;
    }
    return expr;
}

static Expr *parse_unary(Parser *p) {
    int line = p->cur.line;
    if (match(p, TK_NOT)) {
        Expr *operand = parse_unary(p);
        Expr *e = new_expr(p, EXPR_UNARY, line);
        e->as.unary.op = OP_NOT;
        e->as.unary.operand = operand;
        return e;
    }
    if (match(p, TK_TILDE)) {
        Expr *operand = parse_unary(p);
        Expr *e = new_expr(p, EXPR_UNARY, line);
        e->as.unary.op = OP_BITNOT;
        e->as.unary.operand = operand;
        return e;
    }
    if (match(p, TK_MINUS)) {
        Expr *operand = parse_unary(p);
        Expr *e = new_expr(p, EXPR_UNARY, line);
        e->as.unary.op = OP_NEG;
        e->as.unary.operand = operand;
        return e;
    }
    /* prefix ++ / -- */
    if (check(p, TK_PLUS_PLUS) || check(p, TK_MINUS_MINUS)) {
        int is_inc = check(p, TK_PLUS_PLUS);
        advance(p);
        Expr *target = parse_unary(p);
        check_assign_target(p, target);
        Expr *node = new_expr(p, EXPR_INCDEC, line);
        node->as.incdec.target = target;
        node->as.incdec.is_inc = is_inc != 0;
        node->as.incdec.is_prefix = true;
        return node;
    }
    if (match(p, TK_PLUS)) {
        return parse_unary(p); /* unary plus */
    }
    return parse_postfix(p);
}

static Expr *parse_binary(Parser *p, int min_prec) {
    Expr *left = parse_unary(p);
    for (;;) {
        OpKind op = OP_ADD;
        int prec = bin_prec(p->cur.kind, &op);
        if (prec < min_prec) break;
        int line = p->cur.line;
        advance(p);
        int next_min = (op == OP_POW) ? prec : (prec + 1); /* ** is right-associative */
        Expr *right = parse_binary(p, next_min);
        Expr *node = new_expr(p, EXPR_BINARY, line);
        node->as.binary.op = op;
        node->as.binary.left = left;
        node->as.binary.right = right;
        left = node;
    }
    return left;
}

/* ternary: cond ? a : b  (right-associative; short-circuit; prec just below ||, above =) */
static Expr *parse_ternary(Parser *p) {
    Expr *cond = parse_binary(p, 1);
    if (match(p, TK_QUESTION)) {
        int line = p->cur.line;
        Expr *then_expr = parse_expression(p);   /* middle may contain ':' ... it ends at ':' */
        expect(p, TK_COLON, "expected ':' in ternary '? :'");
        Expr *else_expr = parse_ternary(p);      /* right-associative */
        Expr *node = new_expr(p, EXPR_TERNARY, line);
        node->as.ternary.cond = cond;
        node->as.ternary.then_expr = then_expr;
        node->as.ternary.else_expr = else_expr;
        return node;
    }
    return cond;
}

static Expr *parse_assign(Parser *p) {
    Expr *left = parse_ternary(p);

    TokenKind k = p->cur.kind;
    if (k == TK_ASSIGN && left->kind == EXPR_ARRAY) {
        /* destructuring assignment: [a, b, ...rest] = expr */
        int line = p->cur.line;
        PtrVec names = {0};
        char *rest_name = NULL;
        int rest_index = -1;
        for (size_t i = 0; i < left->as.array.count; i++) {
            Expr *it = left->as.array.items[i];
            if (it->kind == EXPR_SPREAD) {
                if (rest_name) parse_error(p, it->line, p->cur.col, "only one rest element allowed in destructuring");
                if (it->as.spread_expr->kind != EXPR_VAR) parse_error(p, it->line, p->cur.col, "rest destructuring target must be identifier");
                rest_name = it->as.spread_expr->as.var_name;
                rest_index = (int)names.count;
                if (i != left->as.array.count - 1) parse_error(p, it->line, p->cur.col, "rest element must be last in destructuring");
                continue;
            }
            if (it->kind != EXPR_VAR) parse_error(p, it->line, p->cur.col, "destructuring assignment target must be identifier");
            vec_push(p, &names, it->as.var_name);
        }
        advance(p); /* consume '=' */
        Expr *value = parse_assign(p);
        Expr *node = new_expr(p, EXPR_DESTRUCT_ASSIGN, line);
        node->as.destruct_assign.names = (char **)names.items;
        node->as.destruct_assign.count = names.count;
        node->as.destruct_assign.rest_name = rest_name;
        node->as.destruct_assign.rest_index = rest_index;
        node->as.destruct_assign.value = value;
        return node;
    }
    if (k == TK_ASSIGN || k == TK_PLUS_ASSIGN || k == TK_MINUS_ASSIGN ||
        k == TK_STAR_ASSIGN || k == TK_SLASH_ASSIGN || k == TK_PERCENT_ASSIGN ||
        k == TK_AMP_ASSIGN || k == TK_PIPE_ASSIGN || k == TK_CARET_ASSIGN ||
        k == TK_LSHIFT_ASSIGN || k == TK_RSHIFT_ASSIGN || k == TK_STAR_STAR_ASSIGN) {
        check_assign_target(p, left);
        AssignOp op = assign_op_from_token(k);
        int line = p->cur.line;
        advance(p);
        Expr *value = parse_assign(p); /* right-associative */
        Expr *node = new_expr(p, EXPR_ASSIGN, line);
        node->as.assign.op = op;
        node->as.assign.target = left;
        node->as.assign.value = value;
        return node;
    }

    /* null-coalescing assignment: a ??= b  ->  a ?? (a = b)  (RHS only if a is null) */
    if (k == TK_QUESTION_QUESTION_ASSIGN) {
        check_assign_target(p, left);
        int line = p->cur.line;
        advance(p);
        Expr *rhs = parse_assign(p); /* right-associative */
        Expr *assign = new_expr(p, EXPR_ASSIGN, line);
        assign->as.assign.op = ASSIGN_SET;
        assign->as.assign.target = left;
        assign->as.assign.value = rhs;
        Expr *node = new_expr(p, EXPR_BINARY, line);
        node->as.binary.op = OP_NULL_COALESCE;
        node->as.binary.left = left;
        node->as.binary.right = assign;
        return node;
    }

    /* postfix ++ / -- */
    if (check(p, TK_PLUS_PLUS) || check(p, TK_MINUS_MINUS)) {
        check_assign_target(p, left);
        int line = p->cur.line;
        int is_inc = check(p, TK_PLUS_PLUS);
        advance(p);
        Expr *node = new_expr(p, EXPR_INCDEC, line);
        node->as.incdec.target = left;
        node->as.incdec.is_inc = is_inc != 0;
        node->as.incdec.is_prefix = false;
        return node;
    }

    return left;
}

static Expr *parse_expression(Parser *p) { return parse_assign(p); }

/* ---------- statements ---------- */

static int is_type_start(Parser *p) {
    if (is_type_keyword(p->cur.kind) || p->cur.kind == TK_KW_CONST) return 1;
    if (p->cur.kind == TK_IDENT && find_typedef(p->cur.text ? p->cur.text : "") >= 0) return 1;
    return 0;
}

static Stmt *parse_var_decl_rest(Parser *p, TypeKind type, char *name, int line, int is_const, char *sname);

static Stmt *parse_statement(Parser *p) {
    int line = p->cur.line;

    if (check(p, TK_LBRACE)) return parse_block(p);

    if (match(p, TK_SEMI)) return new_stmt(p, STMT_EMPTY, line); /* empty statement `;` */

    if (match(p, TK_KW_STATIC_ASSERT)) {
        expect(p, TK_LPAREN, "expected '(' after '_Static_assert'");
        Expr *cond = parse_expression(p);
        char *msg = "static assertion failed";
        if (match(p, TK_COMMA)) {
            if (p->cur.kind != TK_STRING) parse_error(p, p->cur.line, p->cur.col, "expected string literal in _Static_assert");
            msg = p->cur.text;
            advance(p);
        }
        expect(p, TK_RPAREN, "expected ')' after _Static_assert");
        expect(p, TK_SEMI, "expected ';' after _Static_assert");
        Stmt *s = new_stmt(p, STMT_STATIC_ASSERT, line);
        s->as.static_assert_stmt.cond = cond;
        s->as.static_assert_stmt.msg = msg;
        return s;
    }

    if (match(p, TK_KW_IMPORT)) {
        if (p->cur.kind != TK_STRING) parse_error(p, p->cur.line, p->cur.col, "expected string literal after 'import'");
        char *path = p->cur.text;
        advance(p);
        expect(p, TK_SEMI, "expected ';' after import path");
        Stmt *s = new_stmt(p, STMT_IMPORT, line);
        s->as.import_stmt.path = path;
        return s;
    }

    if (match(p, TK_KW_IF)) {
        expect(p, TK_LPAREN, "expected '(' after 'if'");
        Expr *cond = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after if condition");
        Stmt *then_branch = parse_statement(p);
        Stmt *else_branch = NULL;
        if (match(p, TK_KW_ELSE)) else_branch = parse_statement(p);
        Stmt *s = new_stmt(p, STMT_IF, line);
        s->as.if_stmt.cond = cond;
        s->as.if_stmt.then_branch = then_branch;
        s->as.if_stmt.else_branch = else_branch;
        return s;
    }

    if (match(p, TK_KW_WHILE)) {
        expect(p, TK_LPAREN, "expected '(' after 'while'");
        Expr *cond = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after while condition");
        Stmt *body = parse_statement(p);
        Stmt *s = new_stmt(p, STMT_WHILE, line);
        s->as.while_stmt.cond = cond;
        s->as.while_stmt.body = body;
        return s;
    }

    /* switch (expr) { case e: ... default: ... } */
    if (match(p, TK_KW_SWITCH)) {
        expect(p, TK_LPAREN, "expected '(' after 'switch'");
        Expr *cond = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after switch expression");
        expect(p, TK_LBRACE, "expected '{' for switch body");
        PtrVec cases = {0};
        int seen_default = 0;
        while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
            PtrVec match_exprs = {0};
            int is_default = 0;
            if (match(p, TK_KW_CASE)) {
                Expr *m = parse_expression(p);
                vec_push(p, &match_exprs, m);
                while (match(p, TK_COMMA)) {
                    Expr *m2 = parse_expression(p);
                    vec_push(p, &match_exprs, m2);
                }
                expect(p, TK_COLON, "expected ':' after case expression");
            } else if (match(p, TK_KW_DEFAULT)) {
                if (seen_default) parse_error(p, p->cur.line, p->cur.col, "duplicate 'default' in switch");
                seen_default = 1;
                is_default = 1;
                expect(p, TK_COLON, "expected ':' after 'default'");
            } else {
                parse_error(p, p->cur.line, p->cur.col, "expected 'case' or 'default' in switch");
            }
            PtrVec body = {0};
            while (!check(p, TK_KW_CASE) && !check(p, TK_KW_DEFAULT) &&
                   !check(p, TK_RBRACE) && !check(p, TK_EOF)) {
                Stmt *st = parse_statement(p);
                vec_push(p, &body, st);
            }
            SwitchCase *sc = (SwitchCase *)arena_alloc_zero(p->arena, sizeof(SwitchCase));
            if (!is_default && match_exprs.count > 0) {
                sc->matches = (Expr **)match_exprs.items;
                sc->match_count = match_exprs.count;
            } else {
                sc->matches = NULL;
                sc->match_count = 0;
            }
            sc->count = body.count;
            sc->stmts = (Stmt **)body.items;
            vec_push(p, &cases, sc);
        }
        expect(p, TK_RBRACE, "expected '}' after switch body");
        Stmt *s = new_stmt(p, STMT_SWITCH, line);
        s->as.switch_stmt.cond = cond;
        s->as.switch_stmt.case_count = cases.count;
        /* convert vector of SwitchCase* into contiguous SwitchCase array */
        SwitchCase *arr = (SwitchCase *)arena_alloc_zero(p->arena, sizeof(SwitchCase) * (cases.count ? cases.count : 1));
        for (size_t i = 0; i < cases.count; i++) arr[i] = *(SwitchCase *)cases.items[i];
        s->as.switch_stmt.cases = arr;
        return s;
    }

    /* do { body } while (cond); */
    if (match(p, TK_KW_DO)) {
        Stmt *body = parse_statement(p);
        expect(p, TK_KW_WHILE, "expected 'while' after do-body");
        expect(p, TK_LPAREN, "expected '(' after 'while'");
        Expr *cond = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after while condition");
        expect(p, TK_SEMI, "expected ';' after do-while");
        Stmt *s = new_stmt(p, STMT_DO_WHILE, line);
        s->as.do_while_stmt.cond = cond;
        s->as.do_while_stmt.body = body;
        return s;
    }

    /* try { } catch (e) { } */
    /* typedef type name;  (type alias) */
    if (match(p, TK_KW_TYPEDEF)) {
        TypeKind t = parse_type(p);
        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected alias name after typedef");
        char *name = p->cur.text; advance(p);
        expect(p, TK_SEMI, "expected ';' after typedef");
        if (g_typedef_count < TYPEDEF_MAX) {
            size_t nl = strlen(name); if (nl >= sizeof(g_typedef_names[0])) nl = sizeof(g_typedef_names[0]) - 1;
            memcpy(g_typedef_names[g_typedef_count], name, nl); g_typedef_names[g_typedef_count][nl] = '\0';
            g_typedef_kinds[g_typedef_count] = t; g_typedef_count++;
        }
        /* also emit a STMT_TYPEDEF (no-op at runtime) for completeness */
        Stmt *s = new_stmt(p, STMT_TYPEDEF, line);
        s->as.typedef_decl.type = t; s->as.typedef_decl.name = name;
        return s;
    }

    /* struct Name { type field1; type field2; ... }; */
    if (check(p, TK_KW_STRUCT)) {
        int dline = p->cur.line;
        advance(p);
        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected struct name");
        char *sname = p->cur.text;
        advance(p);
        /* register the name as a TYPE_STRUCT alias first so recursive field
         * types and later declarations/expressions resolve through it */
        if (g_typedef_count < TYPEDEF_MAX) {
            size_t nl = strlen(sname);
            if (nl >= sizeof(g_typedef_names[0])) nl = sizeof(g_typedef_names[0]) - 1;
            memcpy(g_typedef_names[g_typedef_count], sname, nl);
            g_typedef_names[g_typedef_count][nl] = '\0';
            g_typedef_kinds[g_typedef_count] = TYPE_STRUCT;
            g_typedef_count++;
        }
        expect(p, TK_LBRACE, "expected '{' for struct body");
        char **fld_names = NULL;
        TypeKind *fld_types = NULL;
        size_t fld_count = 0, fld_cap = 0;
        while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
            if (!(is_type_start(p) ||
                  (p->cur.kind == TK_IDENT && find_typedef(p->cur.text ? p->cur.text : "") >= 0)))
                parse_error(p, p->cur.line, p->cur.col,
                            "expected a field type (int, float, bool, string, array, func, void, or a struct/typedef name)");
            TypeKind ftype = parse_type(p);
            if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected field name");
            char *fname = p->cur.text;
            advance(p);
            if (fld_count >= fld_cap) {
                fld_cap = fld_cap ? fld_cap * 2 : 4;
                fld_names = (char **)arena_alloc(p->arena, fld_cap * sizeof(char *));
                fld_types = (TypeKind *)arena_alloc(p->arena, fld_cap * sizeof(TypeKind));
            }
            fld_names[fld_count] = fname;
            fld_types[fld_count] = ftype;
            fld_count++;
            if (!match(p, TK_SEMI)) parse_error(p, p->cur.line, p->cur.col, "expected ';' after struct field");
        }
        expect(p, TK_RBRACE, "expected '}' after struct body");
        match(p, TK_SEMI); /* optional trailing ';' */
        Stmt *s = new_stmt(p, STMT_STRUCT, dline);
        s->as.struct_decl.name = sname;
        s->as.struct_decl.count = fld_count;
        s->as.struct_decl.field_names = fld_names;
        s->as.struct_decl.field_types = fld_types;
        return s;
    }

    /* enum Name { A, B, C = n, ... } */
    if (match(p, TK_KW_ENUM)) {
        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected enum name");
        char *ename = p->cur.text; advance(p);
        expect(p, TK_LBRACE, "expected '{' for enum body");
        PtrVec members = {0};
        long long next_val = 0;
        if (!check(p, TK_RBRACE)) {
            do {
                if (check(p, TK_RBRACE)) break; /* trailing comma */
                if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected enum member name");
                EnumMember *m = (EnumMember *)arena_alloc_zero(p->arena, sizeof(EnumMember));
                m->name = p->cur.text; advance(p);
                if (match(p, TK_ASSIGN)) {
                    int neg = 0;
                    if (match(p, TK_MINUS)) neg = 1;
                    if (!check(p, TK_INT)) parse_error(p, p->cur.line, p->cur.col, "expected integer value for enum member");
                    long long v = p->cur.int_value; advance(p);
                    next_val = neg ? -v : v;
                }
                m->value = next_val++;
                vec_push(p, &members, m);
            } while (match(p, TK_COMMA));
        }
        expect(p, TK_RBRACE, "expected '}' after enum body");
        Stmt *s = new_stmt(p, STMT_ENUM, line);
        s->as.enum_decl.name = ename;
        s->as.enum_decl.count = members.count;
        EnumMember *arr = (EnumMember *)arena_alloc_zero(p->arena, sizeof(EnumMember) * (members.count ? members.count : 1));
        for (size_t i = 0; i < members.count; i++) arr[i] = *(EnumMember *)members.items[i];
        s->as.enum_decl.members = arr;
        return s;
    }

    if (match(p, TK_KW_TRY)) {
        if (!check(p, TK_LBRACE)) parse_error(p, p->cur.line, p->cur.col, "expected '{' after 'try'");
        Stmt *try_block = parse_block(p);
        if (!match(p, TK_KW_CATCH)) parse_error(p, p->cur.line, p->cur.col, "expected 'catch' after try-block");
        char *catch_name = NULL;
        if (match(p, TK_LPAREN)) {
            if (check(p, TK_IDENT)) { catch_name = p->cur.text; advance(p); }
            expect(p, TK_RPAREN, "expected ')' after catch name");
        }
        if (!check(p, TK_LBRACE)) parse_error(p, p->cur.line, p->cur.col, "expected '{' for catch body");
        Stmt *catch_block = parse_block(p);
        /* optional finally */
        Stmt *finally_block = NULL;
        if (match(p, TK_KW_FINALLY)) {
            if (!check(p, TK_LBRACE)) parse_error(p, p->cur.line, p->cur.col, "expected '{' for finally body");
            finally_block = parse_block(p);
        }
        Stmt *s = new_stmt(p, STMT_TRY, line);
        s->as.try_stmt.try_block = try_block;
        s->as.try_stmt.catch_block = catch_block;
        s->as.try_stmt.catch_name = catch_name;
        s->as.try_stmt.finally_block = finally_block;
        return s;
    }

    /* throw expr; */
    if (match(p, TK_KW_THROW)) {
        Stmt *s = new_stmt(p, STMT_THROW, line);
        s->as.throw_stmt.value = parse_expression(p);
        expect(p, TK_SEMI, "expected ';' after throw");
        return s;
    }

    /* provide Name = expr; */
    if (match(p, TK_KW_PROVIDE)) {
        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected a service name after 'provide'");
        char *svc = p->cur.text;
        advance(p);
        expect(p, TK_ASSIGN, "expected '=' after the service name in 'provide'");
        Stmt *s = new_stmt(p, STMT_PROVIDE, line);
        s->as.provide.name = svc;
        s->as.provide.value = parse_expression(p);
        expect(p, TK_SEMI, "expected ';' after provide");
        return s;
    }

    if (match(p, TK_KW_FOR)) {
        expect(p, TK_LPAREN, "expected '(' after 'for'");

        /* for-in: for (name in array) | for (type name in array)
           Also: for (i, v in array) | for (int i, type v in array)
           Try for-in first with backtracking; restore lexer+token if not `in`. */
        {
            Lexer saved_lx = p->lx;
            Token saved_cur = p->cur;
            int for_in = 0;
            TypeKind fi_type = TYPE_ANY;
            char *fi_name = NULL;
            TypeKind fi_index_type = TYPE_ANY;
            char *fi_index_name = NULL;

            TypeKind t = TYPE_ANY;
            if (is_type_start(p)) t = parse_type(p);   /* e.g. int, string, array */
            if (check(p, TK_IDENT)) {
                char *nm = p->cur.text;
                advance(p);
                if (check(p, TK_KW_IN)) {
                    for_in = 1; fi_type = t; fi_name = nm;
                } else if (check(p, TK_COMMA)) {
                    /* two-var form: first is index, second is value */
                    Token saved2_lx_cur = p->cur; /* comma */
                    Lexer saved2_lx = p->lx;
                    advance(p); /* consume ',' */
                    TypeKind t2 = TYPE_ANY;
                    if (is_type_start(p)) t2 = parse_type(p);
                    if (check(p, TK_IDENT)) {
                        char *nm2 = p->cur.text;
                        advance(p);
                        if (check(p, TK_KW_IN)) {
                            for_in = 1;
                            fi_index_type = t;
                            fi_index_name = nm;
                            fi_type = t2;
                            fi_name = nm2;
                        } else {
                            p->lx = saved2_lx; p->cur = saved2_lx_cur; /* rewind to comma; will fail below */
                        }
                    } else {
                        p->lx = saved2_lx; p->cur = saved2_lx_cur;
                    }
                }
            }

            if (for_in) {
                advance(p); /* consume 'in' */
                Expr *iterable = parse_expression(p);
                expect(p, TK_RPAREN, "expected ')' after for-in iterable");
                Stmt *body = parse_statement(p);
                Stmt *s = new_stmt(p, STMT_FOR_IN, line);
                s->as.for_in.type = fi_type;
                s->as.for_in.name = fi_name;
                s->as.for_in.index_type = fi_index_type;
                s->as.for_in.index_name = fi_index_name;
                s->as.for_in.iterable = iterable;
                s->as.for_in.body = body;
                return s;
            }

            /* not for-in: rewind for classic `for` parsing */
            p->lx = saved_lx;
            p->cur = saved_cur;
        }
        Stmt *init = NULL;
        if (!check(p, TK_SEMI)) {
            if (is_type_start(p)) {
                int dline = p->cur.line;
                int is_const = match(p, TK_KW_CONST);
                char *sname = NULL;
                if (p->cur.kind == TK_IDENT) {
                    int td0 = find_typedef(p->cur.text ? p->cur.text : "");
                    if (td0 >= 0 && g_typedef_kinds[td0] == TYPE_STRUCT) sname = p->cur.text;
                }
                TypeKind type = parse_type(p);
                if (match(p, TK_LBRACKET)) {
                    PtrVec names = {0};
                    char *rest_name = NULL;
                    int rest_index = -1;
                    if (!check(p, TK_RBRACKET)) {
                        do {
                            if (check(p, TK_RBRACKET)) break;
                            if (match(p, TK_ELLIPSIS)) {
                                if (rest_name) parse_error(p, p->cur.line, p->cur.col, "only one rest element allowed in destructuring");
                                if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected identifier after '...' in destructuring");
                                rest_name = p->cur.text;
                                rest_index = (int)names.count;
                                advance(p);
                                break;
                            }
                            if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected identifier in destructuring");
                            vec_push(p, &names, p->cur.text);
                            advance(p);
                        } while (match(p, TK_COMMA));
                    }
                    expect(p, TK_RBRACKET, "expected ']' after destructuring names");
                    expect(p, TK_ASSIGN, "destructuring declaration requires '='");
                    Expr *dinit = parse_expression(p);
                    expect(p, TK_SEMI, "expected ';' after destructuring declaration");
                    Stmt *ds = new_stmt(p, STMT_DESTRUCT_ARRAY, dline);
                    ds->as.destruct.type = type;
                    ds->as.destruct.count = names.count;
                    ds->as.destruct.names = (char **)names.items;
                    ds->as.destruct.init = dinit;
                    ds->as.destruct.is_const = is_const != 0;
                    ds->as.destruct.rest_name = rest_name;
                    ds->as.destruct.rest_index = rest_index;
                    init = ds;
                } else {
                    if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected variable name");
                    char *name = p->cur.text;
                    advance(p);
                    init = parse_var_decl_rest(p, type, name, dline, is_const, sname); /* consumes ';' */
                }
            } else {
                Expr *e = parse_expression(p);
                init = new_stmt(p, STMT_EXPR, line);
                init->as.expr = e;
                expect(p, TK_SEMI, "expected ';' after for-init");
            }
        } else {
            expect(p, TK_SEMI, "expected ';' after for-init");
        }

        Expr *cond = NULL;
        if (!check(p, TK_SEMI)) cond = parse_expression(p);
        expect(p, TK_SEMI, "expected ';' after for condition");

        Expr *post = NULL;
        if (!check(p, TK_RPAREN)) post = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after for clauses");

        Stmt *body = parse_statement(p);
        Stmt *s = new_stmt(p, STMT_FOR, line);
        s->as.for_stmt.init = init;
        s->as.for_stmt.cond = cond;
        s->as.for_stmt.post = post;
        s->as.for_stmt.body = body;
        return s;
    }

    if (match(p, TK_KW_RETURN)) {
        Stmt *s = new_stmt(p, STMT_RETURN, line);
        if (!check(p, TK_SEMI)) {
            s->as.return_stmt.value = parse_expression(p);
            s->as.return_stmt.has_value = true;
        }
        expect(p, TK_SEMI, "expected ';' after return");
        return s;
    }

    if (match(p, TK_KW_BREAK)) {
        expect(p, TK_SEMI, "expected ';' after 'break'");
        return new_stmt(p, STMT_BREAK, line);
    }

    if (match(p, TK_KW_CONTINUE)) {
        expect(p, TK_SEMI, "expected ';' after 'continue'");
        return new_stmt(p, STMT_CONTINUE, line);
    }

    /* method declaration with receiver: func (recv Type) name(params) RetType { body }
     * desugars to a plain function whose first parameter is the receiver,
     * registered under the joined name "TypeName.name" (methods are values
     * like any function; `recv.name(...)` prepends the receiver). */
    if (check(p, TK_KW_FUNC)) {
        Lexer saved_lx = p->lx;
        Token saved_cur = p->cur;
        Token saved_prev = p->prev;
        int is_method = 0;
        char *recv_name = NULL;
        char *recv_type_name = NULL;
        TypeKind recv_type = TYPE_ANY;
        char *method_name = NULL;
        int mline = 0;
        advance(p); /* func */
        if (match(p, TK_LPAREN) && check(p, TK_IDENT)) {
            recv_name = p->cur.text;
            advance(p);
            if (is_type_start(p)) {
                recv_type_name = (p->cur.kind == TK_IDENT) ? p->cur.text : NULL;
                recv_type = parse_type(p);
                if (!recv_type_name) recv_type_name = (char *)type_kind_name(recv_type);
                if (match(p, TK_RPAREN) && check(p, TK_IDENT)) {
                    method_name = p->cur.text;
                    mline = p->cur.line;
                    advance(p);
                    if (check(p, TK_LPAREN)) is_method = 1;
                }
            }
        }
        if (!is_method) {
            p->lx = saved_lx;
            p->cur = saved_cur;
            p->prev = saved_prev;
        } else {
            expect(p, TK_LPAREN, "expected '(' after method name");
            PtrVec params = {0};
            int saw_default = 0;
            if (!check(p, TK_RPAREN)) {
                do {
                    if (check(p, TK_RPAREN)) break; /* trailing comma */
                    TypeKind ptype = parse_type(p);
                    if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected parameter name");
                    Param *param = (Param *)arena_alloc_zero(p->arena, sizeof(Param));
                    param->type = ptype;
                    param->name = p->cur.text;
                    advance(p);
                    param->default_value = NULL;
                    if (match(p, TK_ASSIGN)) { param->default_value = parse_expression(p); saw_default = 1; }
                    else if (saw_default) { parse_error(p, p->cur.line, p->cur.col, "parameter without default cannot follow a default parameter"); }
                    vec_push(p, &params, param);
                } while (match(p, TK_COMMA));
            }
            expect(p, TK_RPAREN, "expected ')' after parameters");
            TypeKind rtype = parse_type(p);
            size_t mneed_count = 0;
            char **mneeds = parse_kind_clause(p, TK_KW_NEEDS, &mneed_count);
            size_t mfail_count = 0;
            char **mfails = parse_kind_clause(p, TK_KW_FAILS, &mfail_count);
            if (!check(p, TK_LBRACE)) parse_error(p, p->cur.line, p->cur.col, "expected '{' for method body");
            Stmt *body = parse_block(p);
            size_t ta = strlen(recv_type_name), tb = strlen(method_name);
            char *joined = (char *)arena_alloc(p->arena, ta + 1 + tb + 1);
            memcpy(joined, recv_type_name, ta);
            joined[ta] = '.';
            memcpy(joined + ta + 1, method_name, tb);
            joined[ta + tb + 1] = '\0';
            /* receiver becomes the first parameter */
            Param *all = (Param *)arena_alloc_zero(p->arena, sizeof(Param) * (params.count + 1));
            all[0].type = recv_type;
            all[0].name = recv_name;
            all[0].default_value = NULL;
            for (size_t i = 0; i < params.count; i++) all[i + 1] = *(Param *)params.items[i];
            Stmt *s = new_stmt(p, STMT_FUNC, mline);
            s->as.func.return_type = rtype;
            s->as.func.name = joined;
            s->as.func.param_count = params.count + 1;
            s->as.func.params = all;
            s->as.func.body = body;
            s->as.func.needs = mneeds;
            s->as.func.need_count = mneed_count;
            s->as.func.fails = mfails;
            s->as.func.fail_count = mfail_count;
            return s;
        }
    }

    /* function declaration OR variable declaration starting with a type */
    (void)match(p, TK_KW_STATIC); /* C `static`; no-op */
    (void)match(p, TK_KW_REGISTER); /* C `register`; no-op */
    (void)match(p, TK_KW_VOLATILE); /* C `volatile`; no-op */
    (void)match(p, TK_KW_EXTERN); /* C `extern`; no-op */
    (void)match(p, TK_KW_AUTO); /* C `auto`; no-op storage class */
    (void)match(p, TK_KW_RESTRICT); /* C99 `restrict`; no-op */
    (void)match(p, TK_KW_NORETURN); /* C11 `_Noreturn` annotation on functions; no-op */
    (void)match(p, TK_KW_INLINE); /* C-style `inline` annotation; no-op */
    (void)match(p, TK_KW_THREAD_LOCAL); /* C11 `_Thread_local`; no-op (single-threaded) */
    (void)match(p, TK_KW_ATOMIC); /* C11 `_Atomic`; no-op (single-threaded) */
    if (is_type_start(p)) {
        Lexer saved_lx = p->lx;
        Token saved_cur = p->cur;
        Token saved_prev = p->prev;
        int dline = p->cur.line;
        int is_const = match(p, TK_KW_CONST);
        char *sname = NULL;
        if (p->cur.kind == TK_IDENT) {
            int td0 = find_typedef(p->cur.text ? p->cur.text : "");
            if (td0 >= 0 && g_typedef_kinds[td0] == TYPE_STRUCT) sname = p->cur.text;
        }
        TypeKind type = parse_type(p);
        if (match(p, TK_LBRACKET)) { /* destructuring decl: type [a,b,...rest] = expr; */
            PtrVec names = {0};
            char *rest_name = NULL;
            int rest_index = -1;
            if (!check(p, TK_RBRACKET)) {
                do {
                    if (check(p, TK_RBRACKET)) break;
                    if (match(p, TK_ELLIPSIS)) {
                        if (rest_name) parse_error(p, p->cur.line, p->cur.col, "only one rest element allowed in destructuring");
                        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected identifier after '...' in destructuring");
                        rest_name = p->cur.text;
                        rest_index = (int)names.count;
                        advance(p);
                        /* rest must be last */
                        break;
                    }
                    if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected identifier in destructuring");
                    vec_push(p, &names, p->cur.text);
                    advance(p);
                } while (match(p, TK_COMMA));
            }
            expect(p, TK_RBRACKET, "expected ']' after destructuring names");
            expect(p, TK_ASSIGN, "destructuring declaration requires '='");
            Expr *init = parse_expression(p);
            expect(p, TK_SEMI, "expected ';' after destructuring declaration");
            Stmt *s = new_stmt(p, STMT_DESTRUCT_ARRAY, dline);
            s->as.destruct.type = type;
            s->as.destruct.count = names.count;
            s->as.destruct.names = (char **)names.items;
            s->as.destruct.init = init;
            s->as.destruct.is_const = is_const != 0;
            s->as.destruct.rest_name = rest_name;
            s->as.destruct.rest_index = rest_index;
            return s;
        }
        if (check(p, TK_LBRACE) && type == TYPE_STRUCT) {
            /* bare struct literal statement (Name{...}): rewind so the
             * expression-statement path parses the literal */
            p->lx = saved_lx;
            p->cur = saved_cur;
            p->prev = saved_prev;
        } else {
        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected name after type");
        char *name = p->cur.text;
        advance(p);

        if (check(p, TK_LPAREN)) { /* function */
            if (is_const) parse_error(p, dline, p->cur.col, "'const' cannot apply to functions");
            advance(p); /* consume '(' */
            PtrVec params = {0};
            int saw_default = 0;
            if (!check(p, TK_RPAREN)) {
                do {
                    if (check(p, TK_RPAREN)) break; /* trailing comma */
                    TypeKind ptype = parse_type(p);
                    if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected parameter name");
                    Param *param = (Param *)arena_alloc_zero(p->arena, sizeof(Param));
                    param->type = ptype;
                    param->name = p->cur.text;
                    advance(p);
                    param->default_value = NULL;
                    if (match(p, TK_ASSIGN)) {
                        param->default_value = parse_expression(p);
                        saw_default = 1;
                    } else if (saw_default) {
                        parse_error(p, p->cur.line, p->cur.col, "parameter without default cannot follow a default parameter");
                    }
                    vec_push(p, &params, param);
                } while (match(p, TK_COMMA));
            }
            expect(p, TK_RPAREN, "expected ')' after parameters");
            size_t need_count = 0;
            char **needs = parse_kind_clause(p, TK_KW_NEEDS, &need_count);
            size_t fail_count = 0;
            char **fails = parse_kind_clause(p, TK_KW_FAILS, &fail_count);
            if (!check(p, TK_LBRACE)) parse_error(p, p->cur.line, p->cur.col, "expected '{' for function body");
            Stmt *body = parse_block(p);
            Stmt *s = new_stmt(p, STMT_FUNC, dline);
            s->as.func.return_type = type;
            s->as.func.name = name;
            s->as.func.param_count = params.count;
            s->as.func.needs = needs;
            s->as.func.need_count = need_count;
            s->as.func.fails = fails;
            s->as.func.fail_count = fail_count;
            Param *parr = (Param *)arena_alloc_zero(p->arena, sizeof(Param) * (params.count ? params.count : 1));
            for (size_t i = 0; i < params.count; i++) parr[i] = *(Param *)params.items[i];
            s->as.func.params = parr;
            s->as.func.body = body;
            return s;
        }

        return parse_var_decl_rest(p, type, name, dline, is_const, sname);
        }
    }

    /* expression statement */
    Expr *e = parse_expression(p);
    expect(p, TK_SEMI, "expected ';' after expression");
    Stmt *s = new_stmt(p, STMT_EXPR, line);
    s->as.expr = e;
    return s;
}

static Stmt *parse_var_decl_rest(Parser *p, TypeKind type, char *name, int line, int is_const, char *sname) {
    PtrVec decls = {0};
    /* first declarator */
    {
        Expr *init = NULL;
        int has_init = 0;
        if (match(p, TK_ASSIGN)) {
            init = parse_expression(p);
            has_init = 1;
        }
        if (type == TYPE_INFER && !has_init) {
            parse_error(p, line, p->cur.col, "'var' declaration requires an initializer");
        }
        Stmt *s = new_stmt(p, STMT_VAR_DECL, line);
        s->as.var_decl.is_const = is_const != 0;
        s->as.var_decl.type = type;
        s->as.var_decl.name = name;
        s->as.var_decl.init = init;
        s->as.var_decl.has_init = has_init != 0;
        s->as.var_decl.sname = sname;
        vec_push(p, &decls, s);
    }
    /* additional declarators: , name (= expr)? */
    while (match(p, TK_COMMA)) {
        int dline = p->cur.line;
        if (!check(p, TK_IDENT)) parse_error(p, p->cur.line, p->cur.col, "expected variable name after ','");
        char *n2 = p->cur.text;
        advance(p);
        Expr *init2 = NULL;
        int has_init2 = 0;
        if (match(p, TK_ASSIGN)) {
            init2 = parse_expression(p);
            has_init2 = 1;
        }
        if (type == TYPE_INFER && !has_init2) {
            parse_error(p, dline, p->cur.col, "'var' declaration requires an initializer");
        }
        Stmt *s2 = new_stmt(p, STMT_VAR_DECL, dline);
        s2->as.var_decl.is_const = is_const != 0;
        s2->as.var_decl.type = type;
        s2->as.var_decl.name = n2;
        s2->as.var_decl.init = init2;
        s2->as.var_decl.has_init = has_init2 != 0;
        s2->as.var_decl.sname = sname;
        vec_push(p, &decls, s2);
    }
    expect(p, TK_SEMI, "expected ';' after variable declaration");
    if (decls.count == 1) return (Stmt *)decls.items[0];
    Stmt *blk = new_stmt(p, STMT_VAR_DECLS, line);
    blk->as.block.count = decls.count;
    blk->as.block.stmts = (Stmt **)decls.items;
    return blk;
}

static Stmt *parse_block(Parser *p) {
    int line = p->cur.line;
    expect(p, TK_LBRACE, "expected '{'");
    PtrVec stmts = {0};
    while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
        Stmt *s = parse_statement(p);
        vec_push(p, &stmts, s);
    }
    expect(p, TK_RBRACE, "expected '}'");
    Stmt *s = new_stmt(p, STMT_BLOCK, line);
    s->as.block.count = stmts.count;
    s->as.block.stmts = (Stmt **)stmts.items;
    return s;
}

/* ---------- top-level ---------- */

int parse_program(const char *src,
                  const char *filename,
                  Arena *arena,
                  Program *out,
                  char *err, size_t err_len,
                  int *err_line, int *err_col) {
    Parser p;
    memset(&p, 0, sizeof(p));
    p.arena = arena;
    p.err = err;
    p.err_len = err_len;
    lexer_init(&p.lx, src, arena);
    p.lx.filename = filename ? filename : "<input>";

    if (setjmp(p.jmp)) {
        if (err_line) *err_line = p.err_line;
        if (err_col) *err_col = p.err_col;
        return 0;
    }

    advance(&p); /* prime */

    PtrVec stmts = {0};
    while (!check(&p, TK_EOF)) {
        Stmt *s = parse_statement(&p);
        vec_push(&p, &stmts, s);
    }

    out->count = stmts.count;
    out->stmts = (Stmt **)stmts.items;
    return 1;
}

