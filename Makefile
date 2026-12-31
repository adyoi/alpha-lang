CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra
LDLIBS ?= -lm

SRC = src/main.c src/lexer.c src/parser.c src/interp.c src/arena.c src/bytecode.c src/vm.c src/compiler_bc.c src/ir.c src/aot.c src/jit.c
TARGET = alpha

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDLIBS)

test: $(TARGET)
	sh tests/run_tests.sh ./$(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: all test clean
