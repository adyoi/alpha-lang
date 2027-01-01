/* main.c - Alpha interpreter command-line driver. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "ast.h"
#include "interp.h"
#include "parser.h"
#include "compiler_bc.h"
#include "vm.h"
#include "aot.h"
#include "jit.h"
#include "ir.h"
#include "wasm.h"
#include "version.h"

static void print_usage(FILE *out) {
    fprintf(out,
        "Alpha " ALPHA_VERSION " - a small C-like language\n"
        "\n"
        "Usage:\n"
        "  alpha <file.alpha> [args...]          Run an Alpha source file (interpreter)\n"
        "  alpha --vm <file.alpha> [args...]     Run via bytecode VM (subset; fallback)\n"
        "  alpha --jit <file.alpha> [args...]    JIT mode (fallback to VM/interpreter; scaffold)\n"
        "  alpha --aot-c <file.alpha> <out.c>    Emit AOT C (self-contained subset)\n"
        "  alpha --wasm <file.alpha> <out.wat>   Emit WAT (self-contained subset)\n"
        "  alpha --disasm <file.alpha>           Disassemble bytecode subset\n"
        "  alpha --verify <file.alpha>           Verify bytecode stack balance\n"
        "  alpha --check <file.alpha>            Parse only (no execution)\n"
        "  alpha -e (--eval) <code>              Evaluate Alpha source from the command line\n"
        "  alpha --repl                          Interactive REPL (interpreter)\n"
        "  alpha --version (-v)              Print version\n"
        "  alpha --help (-h)                 Show this help\n"
        "\n"
        "Arguments after the file are exposed to the program via args().\n");
}

static char *read_file(const char *path) {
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

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(stderr);
        return 2;
    }

    const char *arg1 = argv[1];
    if (strcmp(arg1, "--help") == 0 || strcmp(arg1, "-h") == 0) {
        print_usage(stdout);
        return 0;
    }
    if (strcmp(arg1, "--version") == 0 || strcmp(arg1, "-v") == 0) {
        printf("Alpha %s\n", ALPHA_VERSION);
        return 0;
    }
    if (strcmp(arg1, "--repl") == 0) {
        Arena arena;
        arena_init(&arena);
        int rc = interp_repl(&arena);
        arena_free_all(&arena);
        return rc;
    }

    int use_vm = 0;
    int use_jit = 0;
    int use_aot = 0;
    int use_wasm = 0;
    int use_disasm = 0;
    int use_verify = 0;
    int use_check = 0;
    int use_eval = 0;
    const char *aot_out = NULL;
    const char *wasm_out = NULL;
    const char *path = arg1;
    int arg_offset = 2;
    if (strcmp(arg1, "--vm") == 0) {
        if (argc < 3) { print_usage(stderr); return 2; }
        use_vm = 1;
        path = argv[2];
        arg_offset = 3;
    } else if (strcmp(arg1, "--jit") == 0) {
        if (argc < 3) { print_usage(stderr); return 2; }
        use_jit = 1;
        path = argv[2];
        arg_offset = 3;
    } else if (strcmp(arg1, "--aot-c") == 0) {
        if (argc < 4) { print_usage(stderr); return 2; }
        use_aot = 1;
        path = argv[2];
        aot_out = argv[3];
        arg_offset = 4;
    } else if (strcmp(arg1, "--wasm") == 0) {
        if (argc < 4) { print_usage(stderr); return 2; }
        use_wasm = 1;
        path = argv[2];
        wasm_out = argv[3];
        arg_offset = 4;
    } else if (strcmp(arg1, "--disasm") == 0) {
        if (argc < 3) { print_usage(stderr); return 2; }
        use_disasm = 1;
        path = argv[2];
        arg_offset = 3;
    } else if (strcmp(arg1, "--verify") == 0) {
        if (argc < 3) { print_usage(stderr); return 2; }
        use_verify = 1;
        path = argv[2];
        arg_offset = 3;
    } else if (strcmp(arg1, "--check") == 0) {
        if (argc < 3) { print_usage(stderr); return 2; }
        use_check = 1;
        path = argv[2];
        arg_offset = 3;
    } else if (strcmp(arg1, "-e") == 0 || strcmp(arg1, "--eval") == 0) {
        if (argc < 3) { print_usage(stderr); return 2; }
        use_eval = 1;
        path = "<eval>";
        arg_offset = 3;
    }

    char *source = NULL;
    int source_owned = 0;
    if (use_eval) {
        source = argv[2];
    } else {
        source = read_file(path);
        source_owned = 1;
    }
    if (!source) {
        fprintf(stderr, "alpha: cannot open '%s'\n", path);
        return 2;
    }

    Arena arena;
    arena_init(&arena);

    Program prog;
    memset(&prog, 0, sizeof(prog));
    char err[512];
    err[0] = '\0';
    int err_line = 0, err_col = 0;

    if (!parse_program(source, path, &arena, &prog, err, sizeof(err), &err_line, &err_col)) {
        fprintf(stderr, "alpha: %s:%d:%d: parse error: %s\n", path, err_line, err_col, err);
        arena_free_all(&arena);
        if (source_owned) free(source);
        return 2;
    }
    if (use_check) {
        printf("ok: %s\n", path);
        arena_free_all(&arena);
        if (source_owned) free(source);
        return 0;
    }

    /* user args: everything after the file */
    int user_argc = argc - arg_offset;
    char **user_argv = argv + arg_offset;

    int rc = 0;
    if (use_verify) {
        Chunk chunk;
        if (bc_compile_program(&prog, &chunk) == 0) {
            IRModule *irm = ir_from_bc(&chunk);
            int ok = irm ? ir_verify(irm) : -1;
            if (irm) ir_free(irm);
            if (ok == 0) printf("verified: %s\n", path);
            else fprintf(stderr, "alpha: bytecode verification failed for '%s'\n", path);
            chunk_free(&chunk);
            rc = ok == 0 ? 0 : 2;
        } else {
            fprintf(stderr, "alpha: verify compile failed (unsupported subset)\n");
            rc = 2;
        }
    } else if (use_disasm) {
        Chunk chunk;
        if (bc_compile_program(&prog, &chunk) == 0) {
            IRModule *irm = ir_from_bc(&chunk);
            if (irm) {
                ir_optimize(irm);
                if (ir_verify(irm) != 0) fprintf(stderr, "alpha: warning: bytecode verification failed for '%s'\n", path);
                ir_free(irm);
            }
            chunk_disasm(&chunk, path);
            chunk_free(&chunk);
            rc = 0;
        } else {
            fprintf(stderr, "alpha: disasm compile failed (unsupported subset)\n");
            rc = 2;
        }
    } else if (use_aot) {
        Chunk chunk;
        if (bc_compile_program(&prog, &chunk) == 0) {
            IRModule *irm = ir_from_bc(&chunk);
            int vok = -1;
            if (irm) { ir_optimize(irm); vok = ir_verify(irm); ir_free(irm); }
            if (vok != 0) {
                fprintf(stderr, "alpha: AOT aborted: bytecode verification failed\n");
                rc = 2;
            } else {
                rc = (aot_emit_c(&chunk, aot_out) == 0) ? 0 : 2;
                if (rc == 0) printf("AOT C emitted: %s\n", aot_out);
                else fprintf(stderr, "alpha: cannot write '%s'\n", aot_out);
            }
            chunk_free(&chunk);
        } else {
            fprintf(stderr, "alpha: AOT compile failed (unsupported subset)\n");
            rc = 2;
        }
    } else if (use_wasm) {
        Chunk chunk;
        if (bc_compile_program(&prog, &chunk) == 0) {
            IRModule *irm = ir_from_bc(&chunk);
            int vok = -1;
            if (irm) { ir_optimize(irm); vok = ir_verify(irm); ir_free(irm); }
            if (vok != 0) {
                fprintf(stderr, "alpha: WASM aborted: bytecode verification failed\n");
                rc = 2;
            } else {
                rc = (wasm_emit_wat(&chunk, wasm_out) == 0) ? 0 : 2;
                if (rc == 0) printf("WAT emitted: %s\n", wasm_out);
                else fprintf(stderr, "alpha: cannot write '%s'\n", wasm_out);
            }
            chunk_free(&chunk);
        } else {
            fprintf(stderr, "alpha: WASM compile failed (unsupported subset)\n");
            rc = 2;
        }
    } else if (use_vm || use_jit) {
        Chunk chunk;
        if (bc_compile_program(&prog, &chunk) == 0) {
            IRModule *irm = ir_from_bc(&chunk);
            int vok = -1;
            if (irm) { ir_optimize(irm); vok = ir_verify(irm); ir_free(irm); }
            if (vok != 0) {
                fprintf(stderr, "alpha: bytecode verification failed, falling back to interpreter\n");
                rc = interp_run(&prog, user_argc, user_argv, &arena, path);
            } else if (use_jit && jit_available()) {
                if (jit_run(&chunk) != 0) {
                    VMResult vr = vm_run_chunk(&chunk);
                    if (vr != VM_OK) { fprintf(stderr, "alpha: VM execution failed, falling back to interpreter\n"); rc = interp_run(&prog, user_argc, user_argv, &arena, path); }
                    else { rc = vm_exit_code(); }
                }
            } else {
                VMResult vr = vm_run_chunk(&chunk);
                if (vr != VM_OK) { fprintf(stderr, "alpha: VM execution failed, falling back to interpreter\n"); rc = interp_run(&prog, user_argc, user_argv, &arena, path); }
                else { rc = vm_exit_code(); if (use_jit) fprintf(stderr, "alpha: JIT unavailable (scaffold); VM ran\n"); }
            }
            chunk_free(&chunk);
        } else {
            rc = interp_run(&prog, user_argc, user_argv, &arena, path);
        }
    } else {
        rc = interp_run(&prog, user_argc, user_argv, &arena, path);
    }

    arena_free_all(&arena);
    if (source_owned) free(source);
    return rc;
}
