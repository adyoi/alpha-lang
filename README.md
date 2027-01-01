# Alpha

> 🎉 Happy New Year 2027 🥳

**Alpha** is a small, C-like programming language with a tree-walking
interpreter written in **C11**. It is a working prototype meant to explore a
tiny, safe, predictable language core: C-familiar syntax with automatic memory,
bounds-checked access, and explicit runtime errors.

See [`ASSUMPTIONS.md`](ASSUMPTIONS.md) for the design goals and explicit
assumptions, and [`LANGUAGE.md`](LANGUAGE.md) for the language reference.

```c
int factorial(int n) {
    if (n <= 1) { return 1; }
    return n * factorial(n - 1);
}

int main() {
    println("5! = " + to_string(factorial(5)));   // 5! = 120
    return 0;
}
```

- **C-like syntax**: `int x = 5;`, `{ }` blocks, `if/else`, `while`, `for`,
  `return`, `&&` `||` `!`, `//` and `/* */` comments, function calls.
- **Safe semantics**: no manual memory management, bounds-checked indexing,
  explicit runtime errors with line numbers, division by zero is an error,
  strings are immutable. Integer overflow follows the host compiler.
- **Types**: `int`, `float`, `bool`, `string`, `array`, `func`, `void`,
  `struct` (record types + receiver methods since v0.1.248).
- **Memory**: automatic; everything is allocated from an arena freed when the
  program ends. You never call `free`.
- **Execution paths**: the tree-walking interpreter is the default. A bytecode
  VM (`--vm`), an AOT C emitter (`--aot-c`), a disassembler (`--disasm`), and a
  JIT scaffold (`--jit`) cover a growing subset.

## Building

You need a **C11 compiler**. Two paths are provided; pick one.

### Option A - CMake (recommended)

```sh
cmake -S . -B build
cmake --build build
# binary: build/alpha  (Windows: build/alpha.exe)
```

### Option B - direct compiler

Windows (MinGW-w64 gcc):

```bat
build.ps1
REM or explicitly:
gcc -std=c11 -O2 -Wall -Wextra -o alpha.exe src\main.c src\lexer.c src\parser.c src\interp.c src\arena.c src\bytecode.c src\vm.c src\compiler_bc.c src\ir.c src\aot.c src\jit.c -lm -luser32 -lshell32
```

Unix-like:

```sh
sh build.sh
# or:
cc -std=c11 -O2 -Wall -Wextra -o alpha src/main.c src/lexer.c src/parser.c src/interp.c src/arena.c src/bytecode.c src/vm.c src/compiler_bc.c src/ir.c src/aot.c src/jit.c -lm
```

### Make

```sh
make            # builds ./alpha
make test       # runs the test suite
```

## Running

```sh
alpha path/to/program.alpha            # run a program (interpreter)
alpha path/to/program.alpha a b c      # extra args -> args() inside Alpha
alpha --vm path/to/program.alpha       # bytecode VM (subset; fallback)
alpha --aot-c path/to/program.alpha out.c
alpha --disasm path/to/program.alpha   # disassemble the VM subset
alpha --verify path/to/program.alpha   # verify bytecode stack balance
alpha --check path/to/program.alpha    # parse only, no execution
alpha -e 'println(2 + 3);'             # evaluate source from the command line
alpha --repl                          # interactive REPL (interpreter)
alpha --jit path/to/program.alpha      # JIT scaffold (falls back)
alpha --version
alpha --help
```

Windows binary name is `alpha.exe`. On PowerShell:
`.\build\alpha.exe examples\hello.alpha`.

Program exit code: `int main()` may `return N;` to set it; otherwise `0`.
Runtime/parse errors print to stderr and exit nonzero.

## Examples

See [`examples/`](examples):

- `hello.alpha`, `main.alpha`, `fizzbuzz.alpha`, `factorial.alpha`
- `arrays.alpha`, `strings.alpha`, `loops.alpha`, `args.alpha`
- `structs.alpha` - structs, methods, nesting, JSON (v0.1.248)
- `tour.alpha` - a guided tour of the language (variables, control flow,
  functions, arrays, strings, pipe, interpolation, range/chunk helpers)

```sh
build/alpha examples/hello.alpha
build/alpha examples/fizzbuzz.alpha
build/alpha examples/factorial.alpha
build/alpha examples/args.alpha foo bar
```

## Testing

A golden-output test suite lives in `tests/` (`tests/valid/*.alpha` +
`*.expected`, and `tests/invalid/*.alpha` + `*.expected_msg`).

```sh
# PowerShell (Windows):
powershell -ExecutionPolicy Bypass -File tests/run_tests.ps1 -Alpha build/alpha.exe

# POSIX sh (needs sh + grep + sed):
sh tests/run_tests.sh ./alpha

# or via CTest after building with CMake:
ctest --test-dir build
```

Current status: see the latest entry in [`CHANGELOG.md`](CHANGELOG.md) for the
current version and test count.

## Libraries (scaffold)

See `LIBRARIES.md` and `libs/` for application-library scaffolding
(web/desktop/network/OS/router). These are API contracts/pure-Alpha helpers;
OS/network/GUI/crypto capabilities require future runtime bindings.

Security: no hand-rolled crypto; PQC must use validated FIPS 203/204/205
implementations (ML-KEM, ML-DSA, SLH-DSA).


## WASM / PQC / Platform

- **WASM emit**: `alpha --wasm program.alpha out.wat` (self-contained WAT subset). Demo: `web/index.html`.
- **PQC foundation (zero-dep, C11)**: SHA3-256/512 + SHAKE256 builtins (`sha3_256`, `sha3_512`, `shake256`) backed by FIPS 202 Keccak (`src/pqc.c`).
- **Socket foundation (zero-dep)**: TCP/UDP/DNS builtins (`tcp_*`, `udp_*`, `dns_resolve`) via `src/net.c` (WinSock2/POSIX).
- **Readiness docs**: `SYSTEMS_READINESS.md`, `PQC.md`, `PLATFORM_READINESS.md`.

## Documentation

`docs/` holds a **GitBook-style documentation site** (generated HTML/CSS/JS),
served by GitHub Pages directly from `docs/`:

```sh
powershell -ExecutionPolicy Bypass -File build_docs.ps1
# output: docs/  (index.html + pages + assets/)
```

Pages: Home, Getting Started, CLI Reference, Language Reference,
Builtins, Libraries, Roadmap, Testing, Assumptions, Audit, Changelog, 
with sidebar navigation, in-page anchors, client-side search, and a
**dark/light theme toggle** (persisted; honours `prefers-color-scheme`).

## Project layout

```
Alpha-Language/
  README.md         this file (GitHub front page)
  CONTRIBUTING.md   ground rules + release checklist
  LICENSE           MIT
  CMakeLists.txt    plus build.ps1 / build.sh / Makefile
  .github/          CI workflow (Ubuntu + Windows build and test)
  src/              lexer, parser, AST, interpreter, bytecode compiler, VM, IR, AOT, JIT
  tests/            valid/ + invalid/ golden tests + runners (.ps1 / .sh) + fixtures
  examples/         sample Alpha programs (tour, structs, effects, primes, ...)
  libs/             pure-Alpha library helpers + scaffolds
  apps/             example applications
  benchmarks/       interpreter vs VM vs AOT benchmark programs + runner
  *.md              reference docs at repo root (LANGUAGE, BUILTINS, AUDIT, ...)
  build_docs.ps1    static-site generator (embeds handcrafted pages)
  docs/             documentation site (GitHub Pages serves it):
                      *.html           generated site pages
                      assets/          generated css/js (style, app, search)
  build/            CMake build output (gitignored)
```

Full reference: [`LANGUAGE.md`](LANGUAGE.md). Builtin functions: [`BUILTINS.md`](BUILTINS.md).
