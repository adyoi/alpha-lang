#include "lexer.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "version.h"

/* ---------- keyword table ---------- */

typedef struct { const char *name; TokenKind kind; } Keyword;

static const Keyword KEYWORDS[] = {
    {"int", TK_KW_INT},
    {"float", TK_KW_FLOAT},
    {"bool", TK_KW_BOOL},
    {"_Bool", TK_KW_BOOL}, /* C11 */
    {"string", TK_KW_STRING},
    {"void", TK_KW_VOID},
    {"array", TK_KW_ARRAY},
    {"switch", TK_KW_SWITCH},
    {"try", TK_KW_TRY},
    {"catch", TK_KW_CATCH},
    {"finally", TK_KW_FINALLY},
    {"throw", TK_KW_THROW},
    {"fails", TK_KW_FAILS},
    {"needs", TK_KW_NEEDS},
    {"provide", TK_KW_PROVIDE},
    {"in", TK_KW_IN},
    {"case", TK_KW_CASE},
    {"default", TK_KW_DEFAULT},
    {"if", TK_KW_IF},
    {"else", TK_KW_ELSE},
    {"while", TK_KW_WHILE},
    {"do", TK_KW_DO},
    {"for", TK_KW_FOR},
    {"return", TK_KW_RETURN},
    {"break", TK_KW_BREAK},
    {"continue", TK_KW_CONTINUE},
    {"true", TK_KW_TRUE},
    {"false", TK_KW_FALSE},
    {"null", TK_KW_NULL},
    {"NULL", TK_KW_NULL}, /* C-style NULL alias */
    {"nil", TK_KW_NULL}, /* nil alias */
    {"const", TK_KW_CONST},
    {"enum", TK_KW_ENUM},
    {"struct", TK_KW_STRUCT},
    {"typedef", TK_KW_TYPEDEF},
    {"sizeof", TK_KW_SIZEOF},
    {"_Alignof", TK_KW_ALIGNOF},
    {"_Noreturn", TK_KW_NORETURN}, /* C11 */
    {"inline", TK_KW_INLINE}, /* C-like; no-op */
    {"_Thread_local", TK_KW_THREAD_LOCAL}, /* C11; no-op (single-threaded) */
    {"_Atomic", TK_KW_ATOMIC}, /* C11; no-op (single-threaded) */
    {"static", TK_KW_STATIC}, /* C; no-op */
    {"register", TK_KW_REGISTER}, /* C; no-op */
    {"volatile", TK_KW_VOLATILE}, /* C; no-op */
    {"extern", TK_KW_EXTERN}, /* C; no-op */
    {"auto", TK_KW_AUTO}, /* C; no-op storage class */
    {"_Static_assert", TK_KW_STATIC_ASSERT}, /* C11 */
    {"_static_assert", TK_KW_STATIC_ASSERT}, /* C23 alternative spelling */
    {"static_assert", TK_KW_STATIC_ASSERT}, /* C23 convenience */
    {"import", TK_KW_IMPORT},
    {"func", TK_KW_FUNC},
    {"var", TK_KW_VAR},
    {"char", TK_KW_CHAR}, /* C; maps to int in Alpha */
    {"double", TK_KW_DOUBLE}, /* C; maps to float in Alpha */
    {"long", TK_KW_LONG}, /* C; maps to int in Alpha */
    {"short", TK_KW_SHORT}, /* C; maps to int in Alpha */
    {"signed", TK_KW_SIGNED}, /* C; maps to int in Alpha */
    {"unsigned", TK_KW_UNSIGNED}, /* C; maps to int in Alpha */
    {"restrict", TK_KW_RESTRICT}, /* C99; no-op */
    {"and", TK_AND}, /* C iso646 */
    {"or", TK_OR},   /* C iso646 */
    {"not", TK_NOT}, /* C iso646 */
    {"not_eq", TK_NEQ}, /* C iso646 */
    {NULL, TK_EOF}
};

/* ---------- helpers ---------- */

static long long g_counter = 0;

void lexer_init(Lexer *lx, const char *src, Arena *arena) {
    lx->src = src ? src : "";
    lx->len = strlen(lx->src);
    lx->pos = 0;
    lx->line = 1;
    lx->col = 1;
    lx->at_start = 1;
    lx->arena = arena;
    lx->filename = "<input>";
    g_counter = 0;
    /* skip a leading UTF-8 byte-order mark, if present */
    if (lx->len >= 3 &&
        (unsigned char)lx->src[0] == 0xEF &&
        (unsigned char)lx->src[1] == 0xBB &&
        (unsigned char)lx->src[2] == 0xBF) {
        lx->pos = 3;
    }
}

static int peek(const Lexer *lx) {
    if (lx->pos >= lx->len) return -1;
    return (unsigned char)lx->src[lx->pos];
}

static int peek2(const Lexer *lx) {
    if (lx->pos + 1 >= lx->len) return -1;
    return (unsigned char)lx->src[lx->pos + 1];
}

static int peek3(const Lexer *lx) {
    if (lx->pos + 2 >= lx->len) return -1;
    return (unsigned char)lx->src[lx->pos + 2];
}
static int lx_eof(Lexer *lx) { return peek(lx) < 0; }

static int advance(Lexer *lx) {
    int c = peek(lx);
    if (c < 0) return -1;
    lx->pos++;
    if (c == '\n') { lx->line++; lx->col = 1; }
    else lx->col++;
    return c;
}

static Token make_token(TokenKind kind, int line, int col) {
    Token t;
    t.kind = kind;
    t.line = line;
    t.col = col;
    t.text = NULL;
    t.int_value = 0;
    t.float_value = 0.0;
    t.interp_parts = NULL;
    t.interp_count = 0;
    return t;
}

static Token make_error(Lexer *lx, const char *msg, int line, int col) {
    Token t = make_token(TK_ERROR, line, col);
    t.text = arena_strdup(lx->arena, msg);
    return t;
}

/* Skip whitespace and comments.
   Returns 1 on success, 0 if an unterminated block comment is found
   (and *err_line is set to the comment's start line). */
static int skip_ws_and_comments(Lexer *lx, int *err_line) {
    for (;;) {
        int c = peek(lx);
        if (c < 0) return 1;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') {
            advance(lx);
            continue;
        }
        if (c == '/' && peek2(lx) == '/') {
            while (peek(lx) >= 0 && peek(lx) != '\n') advance(lx);
            continue;
        }
        if (c == '/' && peek2(lx) == '*') {
            int start_line = lx->line;
            advance(lx); advance(lx);
            int closed = 0;
            while (peek(lx) >= 0) {
                if (peek(lx) == '*' && peek2(lx) == '/') {
                    advance(lx); advance(lx);
                    closed = 1;
                    break;
                }
                advance(lx);
            }
            if (!closed) { *err_line = start_line; return 0; }
            continue;
        }
        return 1;
    }
}

/* ---------- string scanning ---------- */

static int hex_value(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void sbuf_push(Arena *a, char **buf, size_t *n, size_t *cap, char ch) {
    if (*n + 1 >= *cap) {
        size_t nc = (*cap) * 2;
        char *nb = (char *)arena_alloc(a, nc);
        memcpy(nb, *buf, *n);
        *buf = nb; *cap = nc;
    }
    (*buf)[(*n)++] = ch;
    (*buf)[*n] = '\0';
}

static void sbuf_push_utf8(Arena *a, char **buf, size_t *n, size_t *cap, unsigned long cp) {
    if (cp <= 0x7F) {
        sbuf_push(a, buf, n, cap, (char)cp);
    } else if (cp <= 0x7FF) {
        sbuf_push(a, buf, n, cap, (char)(0xC0 | ((cp >> 6) & 0x1F)));
        sbuf_push(a, buf, n, cap, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        sbuf_push(a, buf, n, cap, (char)(0xE0 | ((cp >> 12) & 0x0F)));
        sbuf_push(a, buf, n, cap, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sbuf_push(a, buf, n, cap, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        sbuf_push(a, buf, n, cap, (char)(0xF0 | ((cp >> 18) & 0x07)));
        sbuf_push(a, buf, n, cap, (char)(0x80 | ((cp >> 12) & 0x3F)));
        sbuf_push(a, buf, n, cap, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sbuf_push(a, buf, n, cap, (char)(0x80 | (cp & 0x3F)));
    } else {
        sbuf_push(a, buf, n, cap, '?');
    }
}

/* Scan a string literal; lx is positioned just after the opening quote.
   Supports interpolation: "hello ${expr}" */
static Token scan_string(Lexer *lx, int start_line, int start_col) {
    size_t cap = 16;
    size_t n = 0;
    char *buf = (char *)arena_alloc(lx->arena, cap);
    buf[0] = '\0';
    /* interpolation parts: lit, expr, lit, expr, ..., lit */
    char **parts = NULL;
    int parts_count = 0;
    int parts_cap = 0;
    int has_interp = 0;

    #define PUSH_PART(P) do { \
        if (parts_count >= parts_cap) { \
            int nc = parts_cap ? parts_cap * 2 : 4; \
            char **np = (char **)arena_alloc(lx->arena, nc * sizeof(char*)); \
            if (parts) memcpy(np, parts, parts_count * sizeof(char*)); \
            parts = np; parts_cap = nc; \
        } \
        parts[parts_count++] = (P); \
    } while(0)

    for (;;) {
        int c = peek(lx);
        if (c < 0) return make_error(lx, "unterminated string literal", start_line, start_col);
        if (c == '"') { advance(lx); break; }

        /* interpolation start */
        if (c == '$' && peek2(lx) == '{') {
            has_interp = 1;
            advance(lx); /* $ */
            advance(lx); /* { */
            buf[n] = '\0';
            PUSH_PART(arena_strndup(lx->arena, buf, n));
            /* reset literal buffer */
            n = 0; cap = 16; buf = (char *)arena_alloc(lx->arena, cap); buf[0] = '\0';
            /* capture expression source until matching } */
            size_t ec = 16, en = 0;
            char *eb = (char *)arena_alloc(lx->arena, ec);
            eb[0] = '\0';
            int depth = 1;
            while (!lx_eof(lx) && depth > 0) {
                int ch = peek(lx);
                if (ch == '"' ) {
                    /* consume string literal inside expr */
                    sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    while (!lx_eof(lx)) {
                        int sc = peek(lx);
                        if (sc == '\\') {
                            sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                            if (!lx_eof(lx)) sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                            continue;
                        }
                        sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                        if (sc == '"') break;
                    }
                    continue;
                }
                if (ch == '\'') {
                    sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    while (!lx_eof(lx) && peek(lx) != '\'') {
                        int cc = peek(lx);
                        if (cc == '\\') { sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx)); if (lx_eof(lx)) break; }
                        sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    }
                    if (!lx_eof(lx) && peek(lx) == '\'') sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    continue;
                }
                if (ch == '`') {
                    sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    while (!lx_eof(lx) && peek(lx) != '`') {
                        sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    }
                    if (!lx_eof(lx) && peek(lx) == '`') sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    continue;
                }
                if (ch == '{') { depth++; sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx)); continue; }
                if (ch == '}') {
                    depth--;
                    if (depth == 0) { advance(lx); break; }
                    sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
                    continue;
                }
                sbuf_push(lx->arena, &eb, &en, &ec, (char)advance(lx));
            }
            if (depth != 0) return make_error(lx, "unterminated ${...} in string interpolation", start_line, start_col);
            eb[en] = '\0';
            PUSH_PART(arena_strndup(lx->arena, eb, en));
            continue;
        }

        advance(lx);
        char out;
        if (c == '\\') {
            int e = peek(lx);
            if (e < 0) return make_error(lx, "unterminated string literal", start_line, start_col);
            advance(lx);
            switch (e) {
                case 'n': out = '\n'; break;
                case 't': out = '\t'; break;
                case 'r': out = '\r'; break;
                case '0': out = '\0'; break;
                case '\\': out = '\\'; break;
                case '"': out = '"'; break;
                case '\'': out = '\''; break;
                case 'a': out = '\a'; break;
                case 'b': out = '\b'; break;
                case 'f': out = '\f'; break;
                case 'v': out = '\v'; break;
                case 'x': {
                    int h1 = hex_value(peek(lx));
                    if (h1 < 0) return make_error(lx, "invalid \\x escape in string", lx->line, lx->col);
                    advance(lx);
                    int h2 = hex_value(peek(lx));
                    if (h2 < 0) return make_error(lx, "invalid \\x escape in string", lx->line, lx->col);
                    advance(lx);
                    out = (char)(h1 * 16 + h2);
                    break;
                }
                case 'u':
                case 'U': {
                    int nd = (e == 'u') ? 4 : 8;
                    unsigned long cp = 0;
                    for (int i = 0; i < nd; i++) {
                        int hv = hex_value(peek(lx));
                        if (hv < 0) return make_error(lx, "invalid \\u/\\U escape in string", lx->line, lx->col);
                        advance(lx);
                        cp = (cp << 4) | (unsigned long)hv;
                    }
                    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                        return make_error(lx, "invalid unicode codepoint in string", lx->line, lx->col);
                    sbuf_push_utf8(lx->arena, &buf, &n, &cap, cp);
                    continue;
                }
                default:
                    return make_error(lx, "unknown escape sequence in string", lx->line, lx->col);
            }
        } else {
            out = (char)c;
        }

        sbuf_push(lx->arena, &buf, &n, &cap, out);
    }

    buf[n] = '\0';
    if (!has_interp) {
        Token t = make_token(TK_STRING, start_line, start_col);
        t.text = buf;
        return t;
    }
    /* push trailing literal */
    PUSH_PART(arena_strndup(lx->arena, buf, n));
    Token t = make_token(TK_STRING_INTERP, start_line, start_col);
    t.interp_parts = parts;
    t.interp_count = parts_count;
    t.text = buf; /* last literal, also convenient */
    return t;
    #undef PUSH_PART
}

/* ---------- number scanning ---------- */

static char *strip_underscores(Arena *arena, const char *s, size_t len) {
    char *out = (char *)arena_alloc(arena, len + 1);
    size_t j = 0;
    for (size_t i = 0; i < len; i++) if (s[i] != '_') out[j++] = s[i];
    out[j] = '\0';
    return out;
}

static Token scan_number(Lexer *lx, int start_line, int start_col) {
    size_t start = lx->pos;
    int is_float = 0;

    /* C-style hexadecimal integer literal: 0x / 0X */
    if (peek(lx) == '0' && (peek2(lx) == 'x' || peek2(lx) == 'X')) {
        advance(lx); advance(lx); /* skip 0x */
        size_t hstart = lx->pos;
        while (peek(lx) >= 0 && (isxdigit(peek(lx)) || (peek(lx) == '_' && isxdigit(peek2(lx))))) advance(lx);
        if (lx->pos == hstart) return make_error(lx, "invalid hexadecimal literal", start_line, start_col);
        size_t hlen = lx->pos - hstart;
        /* C11 integer suffixes (value unchanged): u/U, l/L, ll/LL, in either order */
        while (peek(lx) == 'u' || peek(lx) == 'U' || peek(lx) == 'l' || peek(lx) == 'L') advance(lx);
        if (peek(lx) >= 0 && (isalpha(peek(lx)) || peek(lx) == '_'))
            return make_error(lx, "invalid numeric literal", start_line, start_col);
        char *htext = strip_underscores(lx->arena, lx->src + hstart, hlen);
        Token ht = make_token(TK_INT, start_line, start_col);
        ht.int_value = strtoll(htext, NULL, 16);
        return ht;
    }

    /* C23/GCC-style binary integer literal: 0b / 0B */
    if (peek(lx) == '0' && (peek2(lx) == 'b' || peek2(lx) == 'B')) {
        advance(lx); advance(lx); /* skip 0b */
        size_t bstart = lx->pos;
        while (peek(lx) == '0' || peek(lx) == '1' || (peek(lx) == '_' && (peek2(lx) == '0' || peek2(lx) == '1'))) advance(lx);
        if (lx->pos == bstart) return make_error(lx, "invalid binary literal", start_line, start_col);
        size_t blen = lx->pos - bstart;
        while (peek(lx) == 'u' || peek(lx) == 'U' || peek(lx) == 'l' || peek(lx) == 'L') advance(lx);
        if (peek(lx) >= 0 && (isalpha(peek(lx)) || peek(lx) == '_'))
            return make_error(lx, "invalid numeric literal", start_line, start_col);
        char *btext = strip_underscores(lx->arena, lx->src + bstart, blen);
        Token bt = make_token(TK_INT, start_line, start_col);
        bt.int_value = strtoll(btext, NULL, 2);
        return bt;
    }

    /* Octal integer literal: 0o / 0O */
    if (peek(lx) == '0' && (peek2(lx) == 'o' || peek2(lx) == 'O')) {
        advance(lx); advance(lx); /* skip 0o */
        size_t ostart = lx->pos;
        while ((peek(lx) >= '0' && peek(lx) <= '7') || (peek(lx) == '_' && peek2(lx) >= '0' && peek2(lx) <= '7')) advance(lx);
        if (lx->pos == ostart) return make_error(lx, "invalid octal literal", start_line, start_col);
        size_t olen = lx->pos - ostart;
        while (peek(lx) == 'u' || peek(lx) == 'U' || peek(lx) == 'l' || peek(lx) == 'L') advance(lx);
        if (peek(lx) >= 0 && (isalpha(peek(lx)) || peek(lx) == '_'))
            return make_error(lx, "invalid numeric literal", start_line, start_col);
        char *otext = strip_underscores(lx->arena, lx->src + ostart, olen);
        Token ot = make_token(TK_INT, start_line, start_col);
        ot.int_value = strtoll(otext, NULL, 8);
        return ot;
    }

    while (peek(lx) >= 0 && (isdigit(peek(lx)) || (peek(lx) == '_' && isdigit(peek2(lx))))) advance(lx);

    if (peek(lx) == '.' && peek2(lx) != '.') {
        is_float = 1;
        advance(lx);
        while (peek(lx) >= 0 && (isdigit(peek(lx)) || (peek(lx) == '_' && isdigit(peek2(lx))))) advance(lx);
    }

    if (peek(lx) == 'e' || peek(lx) == 'E') {
        int e1 = peek2(lx);
        int e2 = peek3(lx);
        if (isdigit(e1) || ((e1 == '+' || e1 == '-') && isdigit(e2))) {
            is_float = 1;
            advance(lx); /* e */
            if (peek(lx) == '+' || peek(lx) == '-') advance(lx);
            while (peek(lx) >= 0 && (isdigit(peek(lx)) || (peek(lx) == '_' && isdigit(peek2(lx))))) advance(lx);
        }
    }

    size_t len = lx->pos - start;
    char *text = strip_underscores(lx->arena, lx->src + start, len);

    /* C11 integer suffixes (value unchanged): u/U, l/L, ll/LL, in either order */
    if (!is_float) while (peek(lx) == 'u' || peek(lx) == 'U' || peek(lx) == 'l' || peek(lx) == 'L') advance(lx);

    /* reject identifier immediately following number, e.g. 123abc */
    if (peek(lx) >= 0 && (isalpha(peek(lx)) || peek(lx) == '_')) {
        return make_error(lx, "invalid numeric literal", start_line, start_col);
    }

    Token t;
    if (is_float) {
        t = make_token(TK_FLOAT, start_line, start_col);
        t.float_value = strtod(text, NULL);
    } else {
        t = make_token(TK_INT, start_line, start_col);
        t.int_value = strtoll(text, NULL, 10);
    }
    return t;
}

/* ---------- main entry ---------- */

Token lexer_next(Lexer *lx) {
    /* shebang on first line: #! ... (only at the very start, BOM-aware) */
    if (lx->at_start) {
        lx->at_start = 0;
        if (peek(lx) == '#' && peek2(lx) == '!') {
            while (peek(lx) >= 0 && peek(lx) != '\n') advance(lx);
        }
    }
    int err_line = 0;
    if (!skip_ws_and_comments(lx, &err_line)) {
        return make_error(lx, "unterminated block comment", err_line, 1);
    }

    int line = lx->line;
    int col = lx->col;
    int c = peek(lx);

    if (c < 0) return make_token(TK_EOF, line, col);

    /* identifiers / keywords */
    if (isalpha(c) || c == '_') {
        size_t start = lx->pos;
        while (peek(lx) >= 0 && (isalnum(peek(lx)) || peek(lx) == '_')) advance(lx);
        size_t len = lx->pos - start;
        char *text = arena_strndup(lx->arena, lx->src + start, len);
        if (strcmp(text, "__LINE__") == 0) {
            Token t = make_token(TK_INT, line, col);
            t.int_value = line;
            return t;
        }
        if (strcmp(text, "__FILE__") == 0) {
            Token t = make_token(TK_STRING, line, col);
            t.text = (char *)lx->filename;
            return t;
        }
        if (strcmp(text, "__ALPHA__") == 0) {
            Token t = make_token(TK_INT, line, col);
            t.int_value = 1;
            return t;
        }
        if (strcmp(text, "__VERSION__") == 0) {
            Token t = make_token(TK_STRING, line, col);
            t.text = (char *)ALPHA_VERSION;
            return t;
        }
        if (strcmp(text, "__COUNTER__") == 0) {
            Token t = make_token(TK_INT, line, col);
            t.int_value = g_counter++;
            return t;
        }
        if (strcmp(text, "__STDC__") == 0) {
            Token t = make_token(TK_INT, line, col);
            t.int_value = 1;
            return t;
        }
        for (const Keyword *kw = KEYWORDS; kw->name; kw++) {
            if (strcmp(text, kw->name) == 0) return make_token(kw->kind, line, col);
        }
        Token t = make_token(TK_IDENT, line, col);
        t.text = text;
        return t;
    }

    /* numbers */
    if (isdigit(c)) return scan_number(lx, line, col);

    /* string literals */
    if (c == '"') {
        advance(lx); /* consume opening quote */
        return scan_string(lx, line, col);
    }

    advance(lx);
    switch (c) {
        case '(': return make_token(TK_LPAREN, line, col);
        case ')': return make_token(TK_RPAREN, line, col);
        case '{': return make_token(TK_LBRACE, line, col);
        case '}': return make_token(TK_RBRACE, line, col);
        case '[': return make_token(TK_LBRACKET, line, col);
        case ']': return make_token(TK_RBRACKET, line, col);
        case ';': return make_token(TK_SEMI, line, col);
        case ',': return make_token(TK_COMMA, line, col);
        case ':': return make_token(TK_COLON, line, col);
        case '.':
            if (peek(lx) == '.') {
                advance(lx);
                if (peek(lx) == '.') { advance(lx); return make_token(TK_ELLIPSIS, line, col); }
                if (peek(lx) == '=') { advance(lx); return make_token(TK_DOTDOT_EQ, line, col); }
                return make_token(TK_DOTDOT, line, col);
            }
            return make_token(TK_DOT, line, col);
        case '?':
            if (peek(lx) == '?') {
                advance(lx); /* consume second '?' */
                if (peek(lx) == '=') { advance(lx); return make_token(TK_QUESTION_QUESTION_ASSIGN, line, col); }
                return make_token(TK_QUESTION_QUESTION, line, col);
            }
            if (peek(lx) == '.') { advance(lx); return make_token(TK_QUESTION_DOT, line, col); }
            return make_token(TK_QUESTION, line, col);

        case '+':
            if (peek(lx) == '+') { advance(lx); return make_token(TK_PLUS_PLUS, line, col); }
            if (peek(lx) == '=') { advance(lx); return make_token(TK_PLUS_ASSIGN, line, col); }
            return make_token(TK_PLUS, line, col);
        case '-':
            if (peek(lx) == '-') { advance(lx); return make_token(TK_MINUS_MINUS, line, col); }
            if (peek(lx) == '=') { advance(lx); return make_token(TK_MINUS_ASSIGN, line, col); }
            return make_token(TK_MINUS, line, col);
        case '*':
            if (peek(lx) == '*') {
                advance(lx);
                if (peek(lx) == '=') { advance(lx); return make_token(TK_STAR_STAR_ASSIGN, line, col); }
                return make_token(TK_STAR_STAR, line, col);
            }
            if (peek(lx) == '=') { advance(lx); return make_token(TK_STAR_ASSIGN, line, col); }
            return make_token(TK_STAR, line, col);
        case '/':
            if (peek(lx) == '=') { advance(lx); return make_token(TK_SLASH_ASSIGN, line, col); }
            return make_token(TK_SLASH, line, col);
        case '%':
            if (peek(lx) == '=') { advance(lx); return make_token(TK_PERCENT_ASSIGN, line, col); }
            return make_token(TK_PERCENT, line, col);

        case '=':
            if (peek(lx) == '=') { advance(lx); return make_token(TK_EQ, line, col); }
            return make_token(TK_ASSIGN, line, col);
        case '!':
            if (peek(lx) == '=') { advance(lx); return make_token(TK_NEQ, line, col); }
            return make_token(TK_NOT, line, col);
        case '<':
            if (peek(lx) == '=') { advance(lx); return make_token(TK_LE, line, col); }
            if (peek(lx) == '<') {
                advance(lx);
                if (peek(lx) == '=') { advance(lx); return make_token(TK_LSHIFT_ASSIGN, line, col); }
                return make_token(TK_LSHIFT, line, col);
            }
            return make_token(TK_LT, line, col);
        case '>':
            if (peek(lx) == '=') { advance(lx); return make_token(TK_GE, line, col); }
            if (peek(lx) == '>') {
                advance(lx);
                if (peek(lx) == '=') { advance(lx); return make_token(TK_RSHIFT_ASSIGN, line, col); }
                return make_token(TK_RSHIFT, line, col);
            }
            return make_token(TK_GT, line, col);
        case '&':
            if (peek(lx) == '&') { advance(lx); return make_token(TK_AND, line, col); }
            if (peek(lx) == '=') { advance(lx); return make_token(TK_AMP_ASSIGN, line, col); }
            return make_token(TK_AMP, line, col);
        case '|':
            if (peek(lx) == '|') { advance(lx); return make_token(TK_OR, line, col); }
            if (peek(lx) == '=') { advance(lx); return make_token(TK_PIPE_ASSIGN, line, col); }
            if (peek(lx) == '>') { advance(lx); return make_token(TK_PIPE_GT, line, col); }
            return make_token(TK_PIPE, line, col);
        case '^':
            if (peek(lx) == '=') { advance(lx); return make_token(TK_CARET_ASSIGN, line, col); }
            return make_token(TK_CARET, line, col);
        case '~':
            return make_token(TK_TILDE, line, col);

        case '\'': {
            int ch = peek(lx);
            if (ch < 0 || ch == '\n') return make_error(lx, "unterminated char literal", line, col);
            if (ch == '\'') return make_error(lx, "empty char literal", line, col);
            long long val = 0;
            if (ch == '\\') {
                advance(lx); /* consume \ */
                int e = peek(lx);
                if (e < 0) return make_error(lx, "unterminated char literal", line, col);
                advance(lx);
                switch (e) {
                    case 'n': val = '\n'; break;
                    case 't': val = '\t'; break;
                    case 'r': val = '\r'; break;
                    case '0': val = '\0'; break;
                    case '\\': val = '\\'; break;
                    case '"': val = '"'; break;
                    case '\'': val = '\''; break;
                    case 'a': val = '\a'; break;
                    case 'b': val = '\b'; break;
                    case 'f': val = '\f'; break;
                    case 'v': val = '\v'; break;
                    case 'x': {
                        int h1 = hex_value(peek(lx));
                        int h2 = (h1 >= 0) ? hex_value(peek2(lx)) : -1;
                        if (h1 < 0 || h2 < 0) return make_error(lx, "invalid \\x escape in char literal", line, col);
                        advance(lx); advance(lx);
                        val = (h1 << 4) | h2;
                        break;
                    }
                    case 'u':
                    case 'U': {
                        int nd = (e == 'u') ? 4 : 8;
                        unsigned long cp = 0;
                        for (int i = 0; i < nd; i++) {
                            int hv = hex_value(peek(lx));
                            if (hv < 0) return make_error(lx, "invalid \\u/\\U escape in char literal", line, col);
                            advance(lx);
                            cp = (cp << 4) | (unsigned long)hv;
                        }
                        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                            return make_error(lx, "invalid unicode codepoint in char literal", line, col);
                        val = (long long)cp;
                        break;
                    }
                    default: return make_error(lx, "unknown escape in char literal", line, col);
                }
            } else {
                val = (unsigned char)ch;
                advance(lx);
            }
            if (peek(lx) != '\'') return make_error(lx, "unterminated char literal (expected closing ')", line, col);
            advance(lx); /* consume closing quote */
            Token t = make_token(TK_INT, line, col);
            t.int_value = val;
            return t;
        }

        case '`': {
            /* raw string literal: no escape processing */
            size_t cap = 16, n = 0;
            char *buf = (char *)arena_alloc(lx->arena, cap);
            for (;;) {
                int ch = peek(lx);
                if (ch < 0) return make_error(lx, "unterminated raw string literal", line, col);
                if (ch == '`') { advance(lx); break; }
                advance(lx);
                if (n + 1 >= cap) { size_t ncap = cap * 2; char *nb = (char *)arena_alloc(lx->arena, ncap); memcpy(nb, buf, n); buf = nb; cap = ncap; }
                buf[n++] = (char)ch;
            }
            buf[n] = '\0';
            Token t = make_token(TK_STRING, line, col);
            t.text = buf;
            return t;
        }

        default:
            break;
    }

    {
        char msg[64];
        snprintf(msg, sizeof(msg), "unexpected character '%c'", c);
        return make_error(lx, msg, line, col);
    }
}

const char *token_kind_name(TokenKind k) {
    switch (k) {
        case TK_EOF: return "end of file";
        case TK_IDENT: return "identifier";
        case TK_INT: return "integer";
        case TK_FLOAT: return "float";
        case TK_STRING: return "string";
        case TK_KW_INT: return "'int'";
        case TK_KW_FLOAT: return "'float'";
        case TK_KW_BOOL: return "'bool'";
        case TK_KW_STRING: return "'string'";
        case TK_KW_VOID: return "'void'";
        case TK_KW_ARRAY: return "'array'";
        case TK_KW_IF: return "'if'";
        case TK_KW_ELSE: return "'else'";
        case TK_KW_SWITCH: return "'switch'";
        case TK_KW_TRY: return "'try'";
        case TK_KW_CATCH: return "'catch'";
        case TK_KW_THROW: return "'throw'";
        case TK_KW_FAILS: return "'fails'";
        case TK_KW_NEEDS: return "'needs'";
        case TK_KW_PROVIDE: return "'provide'";
        case TK_KW_FINALLY: return "'finally'";
        case TK_KW_IN: return "'in'";
        case TK_KW_CASE: return "'case'";
        case TK_KW_DEFAULT: return "'default'";
        case TK_KW_WHILE: return "'while'";
        case TK_KW_DO: return "'do'";
        case TK_KW_FOR: return "'for'";
        case TK_KW_RETURN: return "'return'";
        case TK_KW_BREAK: return "'break'";
        case TK_KW_CONTINUE: return "'continue'";
        case TK_KW_TRUE: return "'true'";
        case TK_KW_FALSE: return "'false'";
        case TK_KW_NULL: return "'null'";
        case TK_KW_CONST: return "'const'";
        case TK_KW_ENUM: return "'enum'";
        case TK_KW_STRUCT: return "'struct'";
        case TK_KW_TYPEDEF: return "'typedef'";
        case TK_KW_SIZEOF: return "'sizeof'";
        case TK_KW_ALIGNOF: return "'_Alignof'";
        case TK_KW_NORETURN: return "'_Noreturn'";
        case TK_KW_INLINE: return "'inline'";
        case TK_KW_THREAD_LOCAL: return "'_Thread_local'";
        case TK_KW_ATOMIC: return "'_Atomic'";
        case TK_KW_STATIC: return "'static'";
        case TK_KW_REGISTER: return "'register'";
        case TK_KW_VOLATILE: return "'volatile'";
        case TK_KW_EXTERN: return "'extern'";
        case TK_KW_AUTO: return "'auto'";
        case TK_KW_STATIC_ASSERT: return "'_Static_assert'";
        case TK_KW_CHAR: return "'char'";
        case TK_KW_DOUBLE: return "'double'";
        case TK_KW_LONG: return "'long'";
        case TK_KW_SHORT: return "'short'";
        case TK_KW_SIGNED: return "'signed'";
        case TK_KW_UNSIGNED: return "'unsigned'";
        case TK_KW_RESTRICT: return "'restrict'";
        case TK_LPAREN: return "'('";
        case TK_RPAREN: return "')'";
        case TK_LBRACE: return "'{'";
        case TK_RBRACE: return "'}'";
        case TK_LBRACKET: return "'['";
        case TK_RBRACKET: return "']'";
        case TK_SEMI: return "';'";
        case TK_COMMA: return "','";
        case TK_COLON: return "':'";
        case TK_DOT: return "'.'";
        case TK_QUESTION: return "'?'";
        case TK_QUESTION_QUESTION: return "'\?\?'";
        case TK_QUESTION_QUESTION_ASSIGN: return "'\?\?='";
        case TK_QUESTION_DOT: return "'\?.'";
        case TK_PLUS: return "'+'";
        case TK_MINUS: return "'-'";
        case TK_STAR: return "'*'";
        case TK_SLASH: return "'/'";
        case TK_PERCENT: return "'%'";
        case TK_ASSIGN: return "'='";
        case TK_EQ: return "'=='";
        case TK_NEQ: return "'!='";
        case TK_LT: return "'<'";
        case TK_LE: return "'<='";
        case TK_GT: return "'>'";
        case TK_GE: return "'>='";
        case TK_AND: return "'&&'";
        case TK_OR: return "'||'";
        case TK_NOT: return "'!'";
        case TK_PLUS_ASSIGN: return "'+='";
        case TK_MINUS_ASSIGN: return "'-='";
        case TK_STAR_ASSIGN: return "'*='";
        case TK_SLASH_ASSIGN: return "'/='";
        case TK_PERCENT_ASSIGN: return "'%='";
        case TK_AMP_ASSIGN: return "'&='";
        case TK_PIPE_ASSIGN: return "'|='";
        case TK_CARET_ASSIGN: return "'^='";
        case TK_LSHIFT_ASSIGN: return "'<<='";
        case TK_RSHIFT_ASSIGN: return "'>>='";
        case TK_STAR_STAR_ASSIGN: return "'**='";
        case TK_PLUS_PLUS: return "'++'";
        case TK_MINUS_MINUS: return "'--'";
        case TK_STAR_STAR: return "'**'";
        case TK_DOTDOT: return "'..'";
        case TK_DOTDOT_EQ: return "'..='";
        case TK_ELLIPSIS: return "'...'";
        case TK_PIPE_GT: return "'|>'";
        case TK_ERROR: return "error";
        default: return "?";
    }
}
