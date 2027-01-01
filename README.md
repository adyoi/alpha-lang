<p align="center">
  <img src="logo.svg" alt="Alpha logo" width="120" height="120">
</p>

# Alpha


**A small, dependency-free C-like language in C11.**

Alpha is a small, C-like programming language with a tree-walking interpreter written in C11. The core is intentionally dependency-free and portable: C-familiar syntax, automatic memory, bounds-checked access, and explicit runtime errors.

- Reference: [LANGUAGE.md](LANGUAGE.md) | [BUILTINS.md](BUILTINS.md) | [ASSUMPTIONS.md](ASSUMPTIONS.md) | [CHANGELOG.md](CHANGELOG.md)
- Readiness: [PLATFORM_READINESS.md](PLATFORM_READINESS.md) | [PQC.md](PQC.md) | [SYSTEMS_READINESS.md](SYSTEMS_READINESS.md)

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

## Highlights

- **C-like syntax**: `int x = 5;`, `{ }` blocks, `if/else`, `while`, `for`, `return`, `&& || !`, `//` and `/* */` comments.
- **Safe semantics**: no manual memory management, bounds-checked indexing, explicit runtime errors with line numbers, immutable strings.
- **Types**: `int`, `float`, `bool`, `string`, `array`, `func`, `void`, `struct` (records + receiver methods).
- **Multiple execution paths**: interpreter (default), bytecode VM (`--vm`), AOT C emitter (`--aot-c`), WASM WAT emitter (`--wasm`), disassembler/verify, JIT scaffold.
- **Capability/effects**: typed `effects` declarations + `needs/provide` service injection.
- **Zero-dep foundations**: FIPS 202 SHA3/SHAKE PQC builtins and TCP/UDP/DNS socket builtins (WinSock2/POSIX), implemented in C11 with no external libraries.

## AOT link-runtime

Generated AOT C supports host builtins (sha3/net/ffi/env/clock/sleep) in **link-runtime** mode: compile the generated C together with `src/pqc.c src/net.c src/ffi.c` (and `-lws2_32` on Windows).

## C FFI / Dependencies

- **C FFI (zero external dep, OS loader):** `c_open`, `c_close`, `c_sym`, `c_call_int`, `c_call_double`, `c_call_string`, `c_dlerror`.
- **Import deps fallback:** `import "x.alpha"` also resolves from `./deps/`, `./libs/`, `cwd/deps/`, `cwd/libs/`, then `ALPHA_PATH`.
- Core remains dependency-free (C11 + libc + OS libs only).

## Build

Requires a **C11 compiler**.

### CMake (recommended)

```sh
cmake -S . -B build
cmake --build build
# binary: build/alpha (Windows: build/alpha.exe)
```

### Direct build

Windows (MinGW-w64):

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

Unix-like:

```sh
sh build.sh
```

## Run

```sh
alpha path/to/program.alpha              # interpreter (default)
alpha --vm path/to/program.alpha         # bytecode VM (subset)
alpha --aot-c path/to/program.alpha out.c
alpha --wasm path/to/program.alpha out.wat
alpha --disasm path/to/program.alpha
alpha --verify path/to/program.alpha
alpha --check path/to/program.alpha
alpha -e 'println(2 + 3);'
alpha --repl
alpha --version
```

Program exit code: `int main()` may `return N;`; otherwise `0`. Parse/runtime errors print to stderr and exit nonzero.

## WASM / PQC / Sockets

- **WASM**: `alpha --wasm program.alpha out.wat` emits a self-contained WAT (subset). Demo: `web/index.html`.
- **PQC (FIPS 202, zero-dep)**: `sha3_256(str)`, `sha3_512(str)`, `shake256(str, out_len)`.
- **Sockets (zero-dep)**: `tcp_connect/listen/accept/send/recv/close`, `udp_socket/sendto/recvfrom`, `dns_resolve`.

```alpha
println(sha3_256("abc"));
var fd = udp_socket();
println(fd >= 0);
tcp_close(fd);
```

## Examples

See [`examples/`](examples) (hello, tour, structs, effects, services, args, etc.).

```sh
./build/alpha examples/hello.alpha
./build/alpha examples/tour.alpha
```

## Testing

Golden-output suite in `tests/` (`tests/valid/*.alpha` + `*.expected`, `tests/invalid/*.alpha` + `*.expected_msg`).

```powershell
powershell -ExecutionPolicy Bypass -File tests/run_tests.ps1 -Alpha .\build\alpha.exe
```

```sh
sh tests/run_tests.sh ./build/alpha
```

## Documentation

The `docs/` directory contains the GitHub Pages site (generated). Source markdown lives at the repo root; regenerate with:

```sh
powershell -ExecutionPolicy Bypass -File build_docs.ps1
```

## Project layout

```
src/        C11 core (lexer/parser/interp/vm/aot/wasm/jit/pqc/net)
tests/      golden tests (valid/invalid)
examples/   sample programs
libs/       Alpha libraries
web/        WASM playground demo
docs/       generated GitHub Pages site
tools/      format/lint scripts
```

## License

See [LICENSE](LICENSE).
