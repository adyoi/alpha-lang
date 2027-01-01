#ifndef ALPHA_BYTECODE_H
#define ALPHA_BYTECODE_H

#include <stddef.h>
#include <stdint.h>
#include "value.h"

typedef enum {
    BC_OP_CONST,
    BC_OP_NIL,
    BC_OP_TRUE,
    BC_OP_FALSE,
    BC_OP_POP,
    BC_OP_GET_GLOBAL,
    BC_OP_SET_GLOBAL,
    BC_OP_DEFINE_GLOBAL,
    BC_OP_ADD,
    BC_OP_SUB,
    BC_OP_MUL,
    BC_OP_DIV,
    BC_OP_MOD,
    BC_OP_NEG,
    BC_OP_NOT,
    BC_OP_EQ,
    BC_OP_NE,
    BC_OP_LT,
    BC_OP_LE,
    BC_OP_GT,
    BC_OP_GE,
    BC_OP_JUMP,
    BC_OP_JUMP_IF_FALSE,
    BC_OP_LOOP,
    BC_OP_PRINT,
    BC_OP_PRINTLN,
    BC_OP_DUP,
    BC_OP_JUMP_IF_NIL,
    BC_OP_BIT_AND,
    BC_OP_BIT_OR,
    BC_OP_BIT_XOR,
    BC_OP_BIT_NOT,
    BC_OP_SHL,
    BC_OP_SHR,
    BC_OP_HALT,
    BC_OP_NOP,
    BC_OP_CALL,
    BC_OP_RETURN,
    BC_OP_GET_LOCAL,
    BC_OP_SET_LOCAL,
    BC_OP_NEW_ARRAY,
    BC_OP_GET_INDEX,
    BC_OP_SET_INDEX,
    BC_OP_LEN,
    BC_OP_BUILTIN,
    BC_OP_GET_GLOBAL_SLOT,
    BC_OP_SET_GLOBAL_SLOT,
    BC_OP_PUSH_HANDLER, /* u16 BE catch offset, u8 e_slot (255=none), u16 BE fin offset (0xFFFF=none) */
    BC_OP_THROW,        /* pops the thrown value, stringifies it, dispatches to a handler */
    BC_OP_POP_HANDLER,  /* pops one handler (end of a try region) */
    BC_OP_POP_HANDLERS, /* u8 delta: pops delta handlers (break/continue leaving try regions) */
    BC_OP_FIN_DONE,     /* resumes a pending RETURN after a finally body ran */
    BC_OP_EXIT_MAIN     /* pops the auto-called main() result -> process exit code */
} OpCode;

/* Builtin ids carried by BC_OP_BUILTIN <id> <argc>. */
typedef enum {
    BC_B_PUSH,
    BC_B_POP,
    BC_B_SHIFT,
    BC_B_UNSHIFT,
    BC_B_ABS,
    BC_B_MIN,
    BC_B_MAX,
    BC_B_IS_NULL,
    BC_B_IS_INT,
    BC_B_IS_FLOAT,
    BC_B_IS_NUMBER,
    BC_B_IS_BOOL,
    BC_B_IS_STRING,
    BC_B_IS_ARRAY,
    BC_B_SQRT,
    BC_B_POW,
    BC_B_FLOOR,
    BC_B_CEIL,
    BC_B_TRUNC,
    BC_B_CLAMP,
    BC_B_LERP,
    BC_B_ROUND,
    BC_B_UPPER,
    BC_B_LOWER,
    BC_B_TRIM,
    BC_B_TRIM_LEFT,
    BC_B_TRIM_RIGHT,
    BC_B_CONTAINS,
    BC_B_STARTS_WITH,
    BC_B_ENDS_WITH,
    BC_B_INDEX_OF,
    BC_B_REPEAT,
    BC_B_SUBSTRING,
    BC_B_CHARS,
    BC_B_SUM,
    BC_B_FIRST,
    BC_B_LAST,
    BC_B_SPLIT,
    BC_B_REVERSE,
    BC_B_UNIQUE,
    BC_B_SLICE,
    BC_B_JOIN,
    BC_B_INCLUDES,
    BC_B_SORT,
    BC_B_RANGE,
    BC_B_ENUMERATE,
    BC_B_FLATTEN,
    BC_B_FLATTEN_DEEP,
    BC_B_NTH,
    BC_B_COUNT,
    BC_B_PRODUCT,
    BC_B_AVERAGE,
    BC_B_TO_STRING,
    BC_B_ORD,
    BC_B_CHR,
    BC_B_IS_EVEN,
    BC_B_IS_ODD,
    BC_B_IS_POSITIVE,
    BC_B_IS_NEGATIVE,
    BC_B_IS_ZERO,
    BC_B_PAD_LEFT,
    BC_B_PAD_RIGHT,
    BC_B_LAST_INDEX_OF,
    BC_B_ZIP,
    BC_B_TAKE,
    BC_B_DROP,
    BC_B_CHUNK,
    BC_B_MEDIAN,
    BC_B_VARIANCE,
    BC_B_STDEV,
    BC_B_MODE,
    BC_B_INSERT,
    BC_B_REMOVE,
    BC_B_SWAP,
    BC_B_ASSERT,
    BC_B_IS_EMPTY,
    BC_B_COALESCE,
    BC_B_COMPACT,
    BC_B_WORDS,
    BC_B_LINES,
    BC_B_REPLACE,
    BC_B_REPLACE_ONCE,
    BC_B_SPLIT_ONCE,
    BC_B_SHA3_256,
    BC_B_SHA3_512,
    BC_B_SHAKE256,
    BC_B_TCP_CONNECT,
    BC_B_TCP_LISTEN,
    BC_B_TCP_ACCEPT,
    BC_B_TCP_SEND,
    BC_B_TCP_RECV,
    BC_B_TCP_CLOSE,
    BC_B_UDP_SOCKET,
    BC_B_UDP_BIND,
    BC_B_UDP_SENDTO,
    BC_B_UDP_RECVFROM,
    BC_B_DNS_RESOLVE,
    BC_B_SLEEP_MS,
    BC_B_CLOCK_MS,
    BC_B_C_OPEN,
    BC_B_C_CLOSE,
    BC_B_C_SYM,
    BC_B_C_CALL_INT,
    BC_B_C_CALL_DOUBLE,
    BC_B_C_CALL_STRING,
    BC_B_C_DLERROR,
    BC_B_ENV,
    BC_B_PROC_RUN,
    BC_B_PROC_SPAWN,
    BC_B_PROC_WAIT
} BcBuiltin;

typedef struct {
    uint8_t *code;
    int *lines;
    size_t count;
    size_t cap;
    Value *consts;
    size_t const_count;
    size_t const_cap;
} Chunk;

void chunk_init(Chunk *c);
void chunk_free(Chunk *c);
void chunk_write(Chunk *c, uint8_t byte, int line);
int chunk_add_const(Chunk *c, Value v);
void chunk_disasm(const Chunk *c, const char *name);

#endif
