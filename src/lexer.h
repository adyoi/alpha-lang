/* lexer.h - tokenizer for the Alpha language. */
#ifndef ALPHA_LEXER_H
#define ALPHA_LEXER_H

#include <stddef.h>

#include "arena.h"

typedef enum {
    TK_EOF = 0,
    TK_IDENT,
    TK_INT,
    TK_FLOAT,
    TK_STRING,
    TK_STRING_INTERP,

    /* keywords */
    TK_KW_INT,
    TK_KW_FLOAT,
    TK_KW_BOOL,
    TK_KW_STRING,
    TK_KW_VOID,
    TK_KW_ARRAY,
    TK_KW_IF,
    TK_KW_ELSE,
    TK_KW_SWITCH,
    TK_KW_TRY,
    TK_KW_CATCH,
    TK_KW_THROW,
    TK_KW_FINALLY,
    TK_KW_FAILS,
    TK_KW_NEEDS,
    TK_KW_PROVIDE,
    TK_KW_IN,
    TK_KW_CASE,
    TK_KW_DEFAULT,
    TK_KW_WHILE,
    TK_KW_DO,
    TK_KW_FOR,
    TK_KW_RETURN,
    TK_KW_BREAK,
    TK_KW_CONTINUE,
    TK_KW_TRUE,
    TK_KW_FALSE,
    TK_KW_NULL,
    TK_KW_CONST,
    TK_KW_ENUM,
    TK_KW_STRUCT,
    TK_KW_TYPEDEF,
    TK_KW_SIZEOF,
    TK_KW_ALIGNOF,
    TK_KW_NORETURN,
    TK_KW_INLINE,
    TK_KW_THREAD_LOCAL,
    TK_KW_ATOMIC,
    TK_KW_STATIC,
    TK_KW_REGISTER,
    TK_KW_VOLATILE,
    TK_KW_EXTERN,
    TK_KW_AUTO,
    TK_KW_STATIC_ASSERT,
    TK_KW_IMPORT,
    TK_KW_FUNC,
    TK_KW_VAR,
    TK_KW_CHAR,
    TK_KW_DOUBLE,
    TK_KW_LONG,
    TK_KW_SHORT,
    TK_KW_SIGNED,
    TK_KW_UNSIGNED,
    TK_KW_RESTRICT,

    /* punctuation */
    TK_LPAREN,     /* ( */
    TK_RPAREN,     /* ) */
    TK_LBRACE,     /* { */
    TK_RBRACE,     /* } */
    TK_LBRACKET,   /* [ */
    TK_RBRACKET,   /* ] */
    TK_SEMI,       /* ; */
    TK_COMMA,      /* , */
    TK_COLON,      /* : */
    TK_DOT,        /* . */
    TK_QUESTION,   /* ? */
    TK_QUESTION_QUESTION, /* ?? */
    TK_QUESTION_QUESTION_ASSIGN, /* ??= */
    TK_QUESTION_DOT, /* ?. */

    TK_PLUS,       /* + */
    TK_MINUS,      /* - */
    TK_STAR,       /* * */
    TK_SLASH,      /* / */
    TK_PERCENT,    /* % */

    TK_ASSIGN,     /* = */
    TK_EQ,         /* == */
    TK_NEQ,        /* != */
    TK_LT,         /* < */
    TK_LE,         /* <= */
    TK_GT,         /* > */
    TK_GE,         /* >= */

    TK_AND,        /* && */
    TK_OR,         /* || */
    TK_NOT,        /* ! */

    TK_AMP,        /* & */
    TK_PIPE,       /* | */
    TK_PIPE_GT,    /* |> */
    TK_CARET,      /* ^ */
    TK_TILDE,      /* ~ */
    TK_LSHIFT,     /* << */
    TK_RSHIFT,     /* >> */
    TK_STAR_STAR,  /* ** */
    TK_DOTDOT,     /* .. */
    TK_DOTDOT_EQ,  /* ..= */
    TK_ELLIPSIS,   /* ... */

    TK_PLUS_ASSIGN,    /* += */
    TK_MINUS_ASSIGN,   /* -= */
    TK_STAR_ASSIGN,    /* *= */
    TK_SLASH_ASSIGN,   /* /= */
    TK_PERCENT_ASSIGN, /* %= */
    TK_AMP_ASSIGN,     /* &= */
    TK_PIPE_ASSIGN,    /* |= */
    TK_CARET_ASSIGN,   /* ^= */
    TK_LSHIFT_ASSIGN,  /* <<= */
    TK_RSHIFT_ASSIGN,  /* >>= */
    TK_STAR_STAR_ASSIGN, /* **= */

    TK_PLUS_PLUS,      /* ++ */
    TK_MINUS_MINUS,    /* -- */

    TK_ERROR
} TokenKind;

typedef struct {
    TokenKind kind;
    int line;
    int col;
    /* text payload (owned by arena):
       TK_IDENT: identifier text
       TK_STRING: decoded string contents
       TK_ERROR: human readable message
       others: NULL */
    char *text;
    long long int_value;
    double float_value;
    /* string interpolation parts: [lit0, expr0, lit1, expr1, ..., litN] */
    char **interp_parts;
    int interp_count;
} Token;

typedef struct Lexer {
    const char *src;
    size_t len;
    size_t pos;
    int line;
    int col;
    int at_start;       /* 1 until the first lexer_next call (shebang/BOM window) */
    Arena *arena;
    const char *filename;
} Lexer;

void lexer_init(Lexer *lx, const char *src, Arena *arena);

/* Produce the next token. Never returns NULL; EOF yields TK_EOF,
   invalid input yields TK_ERROR. */
Token lexer_next(Lexer *lx);

const char *token_kind_name(TokenKind k);

#endif /* ALPHA_LEXER_H */
