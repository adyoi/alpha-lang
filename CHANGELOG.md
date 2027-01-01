# Changelog

## [0.1.253] - 2027-01-01

- WASM: ported `--wasm` WAT emitter (`src/wasm.c/h`) + `alpha --wasm <file> <out.wat>` (bytecode/IR verified before emit).
- PQC foundation: pure-C FIPS 202 SHA3/SHAKE (`src/pqc.c/h`) + interp builtins `sha3_256`, `sha3_512`, `shake256` (zero deps).
- Net/socket foundation: cross-platform TCP/UDP/DNS primitives (`src/net.c/h`) + interp builtins `tcp_*`, `udp_*`, `dns_resolve` (WinSock2/POSIX).
- Tooling: `.clang-format`, `tools/format`, `tools/lint`.
- Docs/site: GitHub Pages redesigned (HTML5/CSS3/JS + Prism.js), generator at root; added Systems/PQC/Platform readiness pages; `web/` WASM playground demo.
- Tests: 290_pqc_sha3, 291_net_socket; golden suite green.


All notable changes to the Alpha language and its interpreter are documented
here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/)
and the project uses [Semantic Versioning](https://semver.org/).

---

## [0.1.252] - 2027-01-01

Typed effects, part 2: `needs`/`provide` service injection. **Backward compatible.**
Completes the Blood-inspired effects direction.

### Added

- **`provide Name = expr;`** registers a service (a function or value) in a
  global registry; re-providing rebinds it. (`src/parser.c`, `src/interp.c`)
- **`needs A, B` clause** on functions and methods declares required
  services; at call time each is resolved from the registry and injected
  into the call scope, or a runtime error names the missing service.
- Test **269_needs_provide** + invalid **54_needs_unprovided**;
  `examples/services.alpha`. LANGUAGE.md "Typed effects" extended.

### Notes

- Enforcement is interpreter-only (the VM/AOT treat `needs`/`provide` as
  metadata and fall back as usual).
- Next: **WASM target** (v0.1.253), then PQC bindings.

---

## [0.1.251] - 2027-01-01

Typed effects release on top of v0.1.250. **Backward compatible.**
The first piece of the Blood-inspired direction.

### Added

- **`fails` clause** (typed effects): `int f(int n) fails ParseError,
  IoError { ... }` declares the error kinds a function can raise. Works
  on plain functions and methods. (`src/lexer.c`, `src/lexer.h`,
  `src/parser.c`, `src/ast.h`, `src/value.h`, `src/interp.c`)
- **Handled-or-propagated enforcement**: a call to a `fails` function must
  be inside a `try` (handled) or made by a caller declaring the same
  effects (propagated); otherwise a runtime error names the unhandled
  effect. (`src/interp.c`: EXPR_CALL check + effect tracking in call_func)
- **`effects(f)` builtin**: a function's declared effect kinds as an
  array (`effects(read_config)` → `["ConfigError", "IoError"]`). Builtin
  count 203 → **204** distinct (260 names).
- Tests **268_effects** + invalid **53_unhandled_effect**;
  `examples/effects.alpha`.

### Changed

- Enforcement is interpreter-only for now; the VM/AOT compile `fails`
  functions (the clause is metadata they ignore) and a `--vm` program
  using them falls back as usual.
- **`needs`/`provide`** (service injection) is **v0.1.252**.

---

## [0.1.250] - 2026-12-31

Math completion release on top of v0.1.249. **Backward compatible.**

### Added

- **18 math builtins**, completing the C math.h surface: `isqrt` (integer
  square root, with float-rounding correction), `cbrt`, `hypot`, `fmod`,
  `exp`, `log`, `log2`, `log10`, `sin`, `cos`, `tan`, `asin`, `acos`,
  `atan`, `atan2`, `sinh`, `cosh`, `tanh`. Builtin count 185 → **203**
  distinct (259 names). (`src/interp.c`, `BUILTINS.md`)
- Test **267_math** (deterministic goldens for the new set); the primes
  sample, home hero, and Samples docs now use `isqrt(n)` directly.

### Changed

- The VM does not carry the new builtins natively yet; `--vm` programs
  using them fall back to the interpreter (verified: correct output).
- **Typed effects** moves to **v0.1.251** (the math set took v0.1.250).

---

## [0.1.249] - 2026-12-31

Professionalization release on top of v0.1.248. **Backward compatible.**
No language or engine behaviour changed: repository hygiene, internal
dedup, and the docs site restructure for GitHub Pages.

### Added

- `LICENSE` (MIT), `CONTRIBUTING.md` (ground rules and release
  checklist), and `.github/workflows/ci.yml` (build and test matrix on
  Ubuntu and Windows).
- `array_new()` and `array_push()` in `src/interp.c`: the alloc / grow /
  push triplet inlined across the builtins is now one implementation.
- `docs/404.html` (GitHub Pages convention), plus a Positioning section
  in `COMPILER_VM_ROADMAP.md` and `ASSUMPTIONS.md` (Alpha against Go,
  Rust, and Blood; typed effects locked as the v0.1.250 direction).

### Changed

- The docs site now emits to the `docs/` root (`index.html`, page HTML,
  `style.css`, `app.js`, `search.js`) instead of `docs/site/`, so GitHub
  Pages serves `docs/` directly. The generator was rewritten: semantic
  landmarks, grouped `<ul>` navigation with `aria-current`, a skip link,
  `aria-live` search, focus-visible rings, 44px tap targets,
  `prefers-reduced-motion`, and AA-verified contrast.
- The home page was restructured into two primary entry cards plus flat
  reference lists; the redundant site map is gone (the sidebar is the
  navigation).
- Em dashes removed from project prose and UI copy.

### Fixed

- `array_push()` was self-recursive after the dedup sweep (the rewrite
  matched inside its own body); the grow-and-push body is restored.

---

## [0.1.248] - 2026-12-31

Incremental improvement release on top of v0.1.247. **Backward compatible.**
Feature release: structs + methods (the biggest gap vs Go/Rust) and a
GitBook-style documentation site.

### Added

- **Structs**: `struct Name { type field; ... }`, ordered, typed record
  types. Positional (`Point{1, 2}`) and keyed (`Point{x: 1}`) literals
  (mixable; unset fields get their type's zero value), zero-valued
  declarations (`Point p;`), field read/write/compound/increment,
  nested structs, structural equality, `Point{x: 1, y: 2}` rendering,
  JSON objects via `to_json`, deep `clone`, structs in arrays/for-in,
  and struct parameters/returns. Reference-shared like arrays.
  (`src/ast.h`, `src/value.h`, `src/parser.c`, `src/interp.c`,
  `src/compiler_bc.c`)
- **Methods**: Go-style receivers, `func (p Point) sum() int { ... }`
  desugars at parse time to a plain function whose first parameter is
  the receiver, registered as `"Point.sum"`. Call as `p.sum()` (receiver
  prepended) or as a value (`var m = p.sum; m(p)`). A func-typed field
  of the same name wins. Receivers pass by value.
- **`is_struct(x)` builtin**, now 185 distinct builtins / 241 names.
- **`TYPE_STRUCT`** type kind; `sizeof`/`_Alignof` on a struct type
  report the host `StructValue` size.
- **Docs site** (`docs/`): GitBook-style static generator
  (`docs/build_docs.ps1`, zero-dependency PowerShell) rendering every
  project doc into `docs/site/` with sidebar navigation, in-page
  anchors, client-side search, and a **dark/light theme toggle**
  (persisted; honours `prefers-color-scheme`). Handcrafted pages:
  Home, CLI Reference, Testing. Regenerate with
  `powershell -ExecutionPolicy Bypass -File docs\build_docs.ps1`.
- **Tests/examples**: `266_structs`, invalid `52_struct_unknown_field`,
  `examples/structs.alpha`, suite now **284 tests** (262 valid incl.
  43 VM, 22 invalid).

### Changed

- VM/AOT: struct literals/fields/method calls fall back to the
  interpreter (documented in LANGUAGE.md); enum `Name.MEMBER` access
  still compiles in the VM (joined-name `GET_GLOBAL`).
- **Version bumped** to `0.1.248`.

---

## [0.1.247] - 2026-12-31

Incremental improvement release on top of v0.1.246. **Backward compatible.**
Feature + parity release: closures (the headline language gap) and full
VM/AOT message & semantics parity with the interpreter.

### Added

- **Closures**: function values now capture their defining environment.
  Anonymous function expressions (`func(...) {...}`) and runtime-defined
  (nested) named functions close over the scope where they were created;
  a call runs in a child of the captured env, so enclosing locals/params
  are visible. Hoisted top-level functions keep the globals-only model
  (`Func.captured` in `value.h`; `call_func` in `interp.c`). Loop bodies
  get a fresh env per iteration, so closure-per-iteration works.
- **Builtin error parity in the VM**: ~178 `vm_builtin` failure sites
  (pop/sqrt/first/last/median/remove/swap/assert/...) became dispatchable
  via `VM_BUILTIN_FAIL`, `try { pop([]); } catch (e) { ... }` now works
  natively in the VM instead of falling back to the interpreter.
- **Tests**: `263_closures` (factory closures, captured mutable state,
  per-iteration capture, recursion, nested named functions, captured
  `filter`), `264_builtin_err_vm`, `265_negative_index_vm`, suite now
  **282 tests** (261 valid incl. 43 VM, 21 invalid).

### Changed

- **VM ↔ interpreter parity**: index bounds messages ("array index N out of
  bounds (length M)"), `remove:`/`swap:` messages, `len() expects array or
  string`, "cannot index-assign into X", int-index type checks, and
  **negative index wrapping** in VM/AOT `GET_INDEX`/`SET_INDEX` (the VM
  previously rejected `a[-1]` where the interpreter wrapped it).
- **AOT**: `ATHROW` is format-aware; builtin errors in the emitted C
  dispatch to handlers (pop/shift/first/last/assert/remove/swap/sqrt/
  index/len). Known limitation: errors inside helper-backed builtins
  (median/variance/average/split/sort/...) still terminate the program.
- **Version bumped** to `0.1.247`.

---

## [0.1.246] - 2026-12-31

Incremental improvement release on top of v0.1.245. **Backward compatible.**
Audit-driven release: fixes every P1/P2 finding in `AUDIT.md`, then advances
the roadmap (VM parity for try/catch/finally, the last Phase-2 gap).

### Added

- **`try`/`catch`/`finally` in the bytecode VM** (roadmap Phase 2 complete):
  new opcodes `PUSH_HANDLER`, `THROW`, `POP_HANDLER`, `POP_HANDLERS`,
  `FIN_DONE`. Runtime errors and `throw` dispatch to the innermost unfired
  handler; `return` inside try-with-finally is captured as a pending return
  resumed by `FIN_DONE`; `break`/`continue` pop handlers opened since the
  enclosing loop/switch. The AOT emitter mirrors all of it, and `ir.c`
  learns the new instruction shapes (reachability, verification edges,
  operand relocation). (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`,
  `src/ir.c`, `src/aot.c`, `src/bytecode.c`)
- **`main()` exit code in the VM**: the auto-called `main()` result now sets
  the process exit code (`BC_OP_EXIT_MAIN` + `vm_exit_code()`), matching the
  interpreter.
- **`cwd()` builtin**, current working directory (`getcwd`/`_getcwd`).
- **`now()` builtin**, epoch seconds (`int`).
- **`__VERSION__` macro**, string literal of the current version; new
  `src/version.h` is the single source of truth (used by `--version`, the
  lexer macro, and CMake).
- **Library completion** (pure Alpha, no bindings needed):
  `common/log` (levelled logging), `common/strings` (+`str_count`,
  `str_is_palindrome`, `str_truncate`, `str_pad_center`, `str_squish`,
  `str_snake_to_camel`, `str_camel_to_snake`), `common/result`
  (+`ok_str`, `ok_bool`, `unwrap_or_str`, `unwrap_or_bool`), `os/path`
  (`path_is_absolute/dirname/basename/ext/stem/join/normalize`), `os/env`,
  `os/time`, `web/middleware` (pipeline contract), `web/form` (query
  parse/get/set + encode), `network/dns`, `desktop/events`,
  `router/interfaces`.
- **Tests**: `253_os_process_lib`, `254_windows_shell_app`,
  `255_try_catch_vm`, `256_try_finally_vm`, `257_libs_common_more`,
  `258_libs_web_more`, `259_libs_os_more`, suite now **279 tests**
  (258 valid incl. 41 VM, 21 invalid).

### Fixed

- **Build scripts**: `build.bat` / `build.sh` / `Makefile` compiled only 5
  of 11 sources (undefined references at link). They now match CMake/README.
- **`apps/windows_shell.alpha`**: untyped parameters (a parse error since
  v0.1.175, the app had never run), command-index off-by-one, dead `rc`
  handling (now `exit(rc)`), and `cwd()`/`__VERSION__` wiring.
- **`libs/os/process.alpha`**: `os_getenv` is nil-safe; `os_cwd()` works
  via the new `cwd()` builtin.
- **VM/interpreter consistency**: a user function/local named `print` or
  `println` is no longer silently shadowed by the VM's print opcodes;
  `rand()`/`rand_int()`/`shuffle()`/`pick()` seed from the clock on first
  use unless `srand()` was called.
- **`from_base`**: dead assignment removed.
- **`token_kind_name`**: 11 token kinds (`&=` `|=` `^=` `<<=` `>>=` `**=`
  `**` `..` `..=` `...` `|>`) reported `"?"`; now named.
- **CLI honesty**: `--jit` prints that JIT is unavailable when the VM runs;
  `--aot-c` prints an error when the output path is unwritable; usage text
  documents the `-h`/`-v`/`--eval` aliases.
- **Docs**: CHANGELOG.md mojibake repaired (219 double-encoded lines from
  older entries; `–`/`, `/`→` restored), ASSUMPTIONS.md likewise; LANGUAGE.md
  header resynced; ASSUMPTIONS "no REPL" claim corrected; test-number
  collisions resolved (`219/220/221` duplicates renamed to `260/261/262`).

### Changed

- **Version bumped** to `0.1.246` (`src/version.h`, CMake, `--version`).

---

## [0.1.245] - 2026-12-09

Incremental improvement release on top of v0.1.244. **Backward compatible.**

### Added

- **`examples/tour.alpha`:** a guided tour of the language (variables, control
  flow, switch, recursion, arrays, for-in with index, strings, pipe,
  interpolation, range/enumerate/flatten/chunk, `??`, ternary, `main()` return).
  Runs on the interpreter; the VM/AOT cover a subset.

### Changed

- **Version bumped** to `0.1.245`. (PQC unchanged.)

---

## [0.1.244] - 2026-12-09

Incremental improvement release on top of v0.1.243. **Backward compatible.**

### Added

- **Verifier in the test runner:** every `*_vm` test is now checked with
  `alpha --verify` before execution, so stack-imbalance compiler bugs fail the
  suite directly. All 39 `*_vm` tests verify cleanly. (`tests/run_tests.ps1`)

### Changed

- **Version bumped** to `0.1.244`. (PQC unchanged.)

---

## [0.1.243] - 2026-12-09

Incremental documentation release on top of v0.1.242. **Backward compatible.**

### Changed

- **README CLI sync:** the Running section now documents `--verify`, `--check`,
  `-e <code>` and `--repl` (previously only in `--help`).
- **Version bumped** to `0.1.243`. (PQC unchanged.)

---

## [0.1.242] - 2026-12-09

Incremental improvement release on top of v0.1.241. **Backward compatible.**

### Added

- **More builtins in the VM:** `replace` (all occurrences, or array element
  replacement), `replace_once`, and `split_once` (`[before, after]` or `[s]`),
  matching the interpreter, dispatched through `BC_OP_BUILTIN`.
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/252_builtins10_vm.alpha`.

### Fixed

- **AOT helper ordering:** the new string helpers are emitted after the `SB`
  string-builder definitions so the generated C compiles.

### Changed

- **Version bumped** to `0.1.242`. (PQC unchanged.)

---

## [0.1.241] - 2026-12-09

Incremental improvement release on top of v0.1.240. **Backward compatible.**

### Changed

- **Deeper VM recursion:** value stack and frame limits raised from 1024/64 to
  4096/512 in the VM and in the AOT-generated C, so recursive programs (e.g.
  depth 300) run instead of hitting "call stack overflow". (`src/vm.c`, `src/aot.c`)
- **New test:** `tests/valid/251_deep_recursion_vm.alpha`.
- **Version bumped** to `0.1.241`. (PQC unchanged.)

---

## [0.1.240] - 2026-12-09

Incremental improvement release on top of v0.1.239. **Backward compatible.**

### Added

- **`words` and `lines` builtins in the VM:** split on whitespace runs / on
  newlines (tolerating `\r\n`, no trailing empty element), matching the
  interpreter, dispatched through `BC_OP_BUILTIN`. (`src/bytecode.h`,
  `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/250_words_lines_vm.alpha`.

### Fixed

- **AOT string constants:** `\r` was emitted raw into the generated C string
  literal, breaking compilation for strings containing carriage returns. It is
  now escaped as `\r`. (`src/aot.c`)

### Changed

- **Version bumped** to `0.1.240`. (PQC unchanged.)

---

## [0.1.239] - 2026-12-09

Incremental maintenance release on top of v0.1.238. **Backward compatible.**

### Verified

- `--verify` sweep over `tests/valid`: **142 programs verified, 0 failures**
  (106 programs are outside the VM subset).
- Full suite green at v0.1.238 (269/269).

### Changed

- **Roadmap consolidated:** `COMPILER_VM_ROADMAP.md` now reflects the real state
  of Phase 2 (VM coverage), Phase 3 (IR passes + verifier), Phase 4 (AOT), and
  Phase 5 (JIT scaffold + ideation).
- **Version bumped** to `0.1.239`. (PQC unchanged.)

---

## [0.1.238] - 2026-12-09

Incremental improvement release on top of v0.1.237. **Backward compatible.**

### Changed

- **Benchmark runner methodology:** `run_benchmarks.ps1` now reports the median
  of `-Runs` runs (default 5, warm-up excluded) instead of a single sample, and
  prints the interpreter startup baseline so short benchmarks can be read in
  context. `benchmarks/README.md` updated.

### Changed

- **Version bumped** to `0.1.238`. (PQC unchanged.)

---

## [0.1.237] - 2026-12-09

Incremental improvement release on top of v0.1.236. **Backward compatible.**

### Added

- **Global lookup quickening in the AOT path:** the emitted C now rewrites
  `GET_GLOBAL`/`SET_GLOBAL` to direct slot opcodes (`63`/`64`) on first hit, the
  same scheme as the VM. Fixes the benchmark regression where AOT was slower
  than the VM on global-heavy loops. (`src/aot.c`)

### Verified

- `benchmarks/run_benchmarks.ps1`: `loop_sum` AOT is now faster than the VM
  (reference run on a loaded machine: AOT 349 ms vs VM 680 ms).

### Changed

- **Version bumped** to `0.1.237`. (PQC unchanged.)

---

## [0.1.236] - 2026-12-09

Incremental improvement release on top of v0.1.235. **Backward compatible.**

### Added

- **Benchmark suite:** `benchmarks/` with `fib.alpha`, `loop_sum.alpha`,
  `strings.alpha`, and `run_benchmarks.ps1`, which times the interpreter,
  the bytecode VM, and the AOT-C path (when `gcc` is available) side by side.
  Documented in `benchmarks/README.md` and the README project layout.

### Verified

- Reference run at v0.1.235: `fib` 262/168/155 ms, `loop_sum` 397/214/439 ms,
  `strings` 567/178/170 ms (interpreter/VM/AOT).

### Changed

- **Version bumped** to `0.1.236`. (PQC unchanged.)

---

## [0.1.235] - 2026-12-09

Incremental improvement release on top of v0.1.234. **Backward compatible.**

### Added

- **More builtins in the VM:** `assert` (with optional message), `is_empty`,
  `coalesce` (variadic first non-nil), and `compact` (drop nil elements),
  matching the interpreter. (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/249_builtins9_vm.alpha`.

### Changed

- **Version bumped** to `0.1.235`. (PQC unchanged.)

---

## [0.1.234] - 2026-12-09

Incremental improvement release on top of v0.1.233. **Backward compatible.**

### Added

- **Array mutation builtins in the VM:** `insert` (negative index from end,
  clamped), `remove`/`remove_at` (returns the removed element), and `swap`
  (negative indices, bounds-checked), matching the interpreter.
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/248_array_mut_vm.alpha`.

### Changed

- **Version bumped** to `0.1.234`. (PQC unchanged.)

---

## [0.1.233] - 2026-12-09

Incremental improvement release on top of v0.1.232. **Backward compatible.**

### Added

- **Statistics builtins in the VM:** `median` (always float), `variance`,
  `stdev` (population), and `mode` (first occurrence on ties), matching the
  interpreter's empty/non-number errors. (`src/bytecode.h`,
  `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/247_stats_vm.alpha`.

### Changed

- **Version bumped** to `0.1.233`. (PQC unchanged.)

---

## [0.1.232] - 2026-12-09

Incremental improvement release on top of v0.1.231. **Backward compatible.**

### Added

- **More builtins in the VM:** `zip` (pairs up to the shorter array),
  `take`/`drop` (clamped counts, negative → 0), and `chunk` (size > 0, last
  chunk may be smaller), dispatched through `BC_OP_BUILTIN`.
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/246_builtins8_vm.alpha`.

### Changed

- **Version bumped** to `0.1.232`. (PQC unchanged.)

---

## [0.1.231] - 2026-12-09

Incremental improvement release on top of v0.1.230. **Backward compatible.**

### Added

- **Global lookup quickening in the VM:** the first successful `GET_GLOBAL` /
  `SET_GLOBAL` rewrites the instruction in place to `GET_GLOBAL_SLOT` /
  `SET_GLOBAL_SLOT` with a direct slot index, so later executions skip the
  name scan. Slots stay valid because global redefinition reuses the existing
  slot. (`src/bytecode.h`, `src/vm.c`)
- **Disassembler and IR support** for the two new opcodes.
  (`src/bytecode.c`, `src/ir.c`)
- **New test:** `tests/valid/245_quickening_vm.alpha`.

### Changed

- **Version bumped** to `0.1.231`. (PQC unchanged.)

---

## [0.1.230] - 2026-12-09

Incremental improvement release on top of v0.1.229. **Backward compatible.**

### Changed

- **Constant pool deduplication:** `chunk_add_const` reuses an existing equal
  constant instead of appending a duplicate (same kind and payload; int `1` and
  float `1.0` stay distinct). Smaller pools and more headroom under the 255-index
  operand limit. (`src/bytecode.c`)
- **New test:** `tests/valid/244_const_pool_vm.alpha`.
- **Version bumped** to `0.1.230`. (PQC unchanged.)

---

## [0.1.229] - 2026-12-09

Incremental improvement release on top of v0.1.228. **Backward compatible.**

### Added

- **`-e <code>` / `--eval <code>`:** evaluate Alpha source passed on the command
  line (no file needed). (`src/main.c`)
- **`--check <file>`:** parse only, no execution; prints `ok: <file>` or the parse
  error (exit 2). (`src/main.c`)

### Verified

- `alpha -e 'println(2 + 3);'` prints `5`; `--check` accepts valid files and
  rejects syntax errors with exit code 2.

### Changed

- **Version bumped** to `0.1.229`. (PQC unchanged.)

---

## [0.1.228] - 2026-12-09

Incremental improvement release on top of v0.1.227. **Backward compatible.**

### Added

- **More builtins in the VM:** `pad_left`, `pad_right`, and `last_index_of`
  (array or string form, interpreter alias `rfind`), dispatched through
  `BC_OP_BUILTIN`. (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/243_builtins7_vm.alpha`.

### Fixed

- **VM `pad_*` when no padding is needed:** the extra arguments were left on
  the stack; the original string is now returned correctly.

### Changed

- **Version bumped** to `0.1.228`. (PQC unchanged.)

---

## [0.1.227] - 2026-12-09

Incremental improvement release on top of v0.1.226. **Backward compatible.**

### Added

- **`BUILTINS.md`:** complete builtin reference (182 distinct builtins, 238
  names with aliases, arity) generated from the builtin table in
  `src/interp.c`, plus a note on Windows-only builtins. Linked from `README.md`.

### Changed

- **Version bumped** to `0.1.227`. (PQC unchanged.)

---

## [0.1.226] - 2026-12-09

Incremental improvement release on top of v0.1.225. **Backward compatible.**

### Added

- **More IR peepholes:** `EQ; NOT` → `NE` and `NE; NOT` → `EQ` (exact
  negation of equality), and `GET_LOCAL s; SET_LOCAL s` self-store removal.
  Jump-target aware and length preserving. (`src/ir.c`)
- **New test:** `tests/valid/242_peephole_vm.alpha`.

### Changed

- **Version bumped** to `0.1.226`. (PQC unchanged.)

---

## [0.1.225] - 2026-12-09

Incremental improvement release on top of v0.1.224. **Backward compatible.**

### Added

- **Top-level `for-in` in the VM:** loop state now uses script-frame stack slots, so `for (var x in xs)` and `for (var x, i in xs)` work at top level too (arrays and strings, `break`/`continue`, nesting, blocks). (`src/compiler_bc.c`)
- **New test:** `tests/valid/241_forin_top_vm.alpha` (runs on the VM through the `_vm` test convention).

### Changed

- **Version bumped** to `0.1.225`. (PQC unchanged.)

---

## [0.1.224] - 2026-12-09

Incremental improvement release on top of v0.1.223. **Backward compatible.**

### Added

- **VM runtime errors report source line numbers:** the dispatch loop tracks the
  current instruction and `vmerr()` prefixes diagnostics with
  `VM error at line N:`, matching the interpreter's line numbers.
  (`src/vm.c`)

### Changed

- **Version bumped** to `0.1.224`. (PQC unchanged.)

---

## [0.1.223] - 2026-12-09

Incremental improvement release on top of v0.1.222. **Backward compatible.**

### Added

- **Bytecode stack-depth verifier:** `ir_verify()` performs worklist abstract
  interpretation over the chunk CFG, checking stack underflow, join-point depth
  agreement, `RETURN` with a result, and an empty stack at `HALT`. Call entries
  are analyzed as fresh frames. (`src/ir.c`, `src/ir.h`)
- **`--verify <file>` CLI mode:** prints `verified: <file>` or fails with a
  diagnostic (exit 2). (`src/main.c`)
- **Wiring:** `--vm` verifies before running and falls back to the interpreter on
  failure; `--aot-c` refuses to emit unverified bytecode; `--disasm` warns.

### Fixed

- **IR reachability:** `LOOP` is an unconditional backward jump with no
  fallthrough; dead-code elimination no longer treats the following instruction
  as reachable (the verifier exposed this).

### Verified

- `--verify` sweep over `tests/valid`: 122 compilable programs verified, 0
  failures (117 outside the VM subset).

### Changed

- **Version bumped** to `0.1.223`. (PQC unchanged.)

---

## [0.1.222] - 2026-12-09

Incremental improvement release on top of v0.1.221. **Backward compatible.**

### Added

- **More builtins in the VM:** `to_string`, `ord`, `chr`, `is_even`, `is_odd`,
  `is_positive`, `is_negative`, `is_zero`, matching the interpreter (including
  `to_string` of nested arrays via the VM string builder).
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/240_builtins6_vm.alpha`.

### Fixed

- **AOT `is_even`/`is_odd`:** the emitted C contained a raw `%` that the
  `fprintf` format string consumed; now escaped as `%%`.

### Changed

- **Version bumped** to `0.1.222`. (PQC unchanged.)

---

## [0.1.221] - 2026-12-09

Incremental improvement release on top of v0.1.220. **Backward compatible.**

### Added

- **More builtins in the VM:** `nth` (negative indices, out-of-range → nil),
  `count` (array element count or substring occurrences), `product`, and
  `average` (with the interpreter's empty/non-number errors), dispatched
  through `BC_OP_BUILTIN`. (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/239_builtins5_vm.alpha`.

### Changed

- **Version bumped** to `0.1.221`. (PQC unchanged.)

---

## [0.1.220] - 2026-12-09

Incremental improvement release on top of v0.1.219. **Backward compatible.**

### Added

- **`enumerate`, `flatten`, `flatten_deep` builtins in the VM:** matching the
  interpreter (`enumerate` yields `[index, item]` pairs, `flatten` is one level,
  `flatten_deep` is recursive), dispatched through `BC_OP_BUILTIN`.
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/238_flatten_enum_vm.alpha`.

### Changed

- **Version bumped** to `0.1.220`. (PQC unchanged.)

---

## [0.1.219] - 2026-12-09

Incremental improvement release on top of v0.1.218. **Backward compatible.**

### Added

- **`range` builtin in the VM:** `range(n)`, `range(start, end)`, and
  `range(start, end, step)` with the interpreter's counting rules (including
  negative steps and empty ranges), dispatched through `BC_OP_BUILTIN`.
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin id. (`src/aot.c`)
- **New test:** `tests/valid/237_range_vm.alpha`.

### Changed

- **Version bumped** to `0.1.219`. (PQC unchanged.)

---

## [0.1.218] - 2026-12-09

Incremental improvement release on top of v0.1.217. **Backward compatible.**

### Added

- **`sort` builtin in the VM:** returns a new sorted array (numbers numeric,
  strings lexicographic, mixed non-empty arrays are a runtime error), matching
  the interpreter's insertion-sort semantics without mutating the input.
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin id. (`src/aot.c`)
- **New test:** `tests/valid/236_sort_vm.alpha`.

### Changed

- **Version bumped** to `0.1.218`. (PQC unchanged.)

---

## [0.1.217] - 2026-12-09

Incremental improvement release on top of v0.1.216. **Backward compatible.**

### Added

- **`join` and `includes` builtins in the VM:** `join(array, sep)` stringifies
  elements exactly like the interpreter (nested arrays with quoted inner
  strings) via a VM string builder; `includes(array, value)` uses deep equality.
  (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for both builtin ids, including the generated-C string
  builder. (`src/aot.c`)
- **New test:** `tests/valid/235_join_includes_vm.alpha`.

### Changed

- **Version bumped** to `0.1.217`. (PQC unchanged.)

---

## [0.1.216] - 2026-12-09

Incremental improvement release on top of v0.1.215. **Backward compatible.**

### Added

- **`slice` builtin in the VM:** string and array slicing with negative
  indices-from-end and interpreter-matching clamping, dispatched through
  `BC_OP_BUILTIN`. (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin id. (`src/aot.c`)
- **New test:** `tests/valid/234_slice_vm.alpha`.

### Changed

- **Version bumped** to `0.1.216`. (PQC unchanged.)

---

## [0.1.215] - 2026-12-09

Incremental improvement release on top of v0.1.214. **Backward compatible.**

### Added

- **REPL history:** the last 100 executed inputs are kept in-session; the
  `history` command lists them and `clear` resets them. (`src/interp.c`)

### Notes

- Arrow-key navigation is provided by the console line editor itself; no
  readline dependency is used.

### Changed

- **Version bumped** to `0.1.215`. (PQC unchanged.)

---

## [0.1.214] - 2026-12-09

Incremental improvement release on top of v0.1.213. **Backward compatible.**

### Added

- **Multi-line REPL input:** the REPL now buffers lines and shows a `.. `
  continuation prompt while brackets are unbalanced or a string/comment is
  unterminated, then parses and executes the whole input. (`src/interp.c`)

### Notes

- Verified manually: multi-line `int fact(int n) { ... }` followed by
  `fact(5);` prints `120`; multi-line `if` blocks and multi-line strings work.

### Changed

- **Version bumped** to `0.1.214`. (PQC unchanged.)

---

## [0.1.213] - 2026-12-09

Incremental improvement release on top of v0.1.212. **Backward compatible.**

### Added

- **Interactive REPL:** `alpha --repl` starts a read-eval-print loop on the
  interpreter with a persistent global environment. Expression statements echo
  their value, function declarations are hoisted per input, and runtime errors
  are caught per line so the session continues. (`src/interp.c`, `src/interp.h`,
  `src/main.c`)

### Notes

- Verified manually (the golden test runner has no stdin support):
  `('var x = 41;','x + 1;','println(zzz);','println("after error");','exit') | alpha --repl`
  prints `42`, reports the caught error, then prints `after error` and exits 0.
- Single-line input per statement (multi-line constructs are not spliced yet).

### Changed

- **Version bumped** to `0.1.213`. (PQC unchanged.)

---

## [0.1.212] - 2026-12-09

Incremental improvement release on top of v0.1.211. **Backward compatible.**

### Added

- **More builtins in the VM:** `split`, `reverse` (string or array, new array),
  and `unique` (deep equality), with interpreter aliases (`reversed`, `uniq`),
  dispatched through `BC_OP_BUILTIN`. (`src/bytecode.h`, `src/compiler_bc.c`,
  `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/233_builtins4_vm.alpha`.

### Changed

- **Version bumped** to `0.1.212`. (PQC unchanged.)

---

## [0.1.211] - 2026-12-09

Incremental improvement release on top of v0.1.210. **Backward compatible:** all
v0.1.0–v0.1.210 programs and tests still pass (252/252 tests).

### Fixed

- **VM/AOT top-level block scoping:** top-level block declarations now compile as
  frame locals of a script frame (fresh slot per block, popped at scope exit)
  instead of leaking into the global namespace. (`src/compiler_bc.c`)
- **Type defaults for uninitialized declarations:** `int x;`, `float x;`,
  `bool x;`, `string x;`, `array x;` now produce the interpreter's defaults
  (`0`, `0.0`, `false`, `""`, `[]`) instead of always `nil`.
  (`src/compiler_bc.c`)
- **Balanced `??`:** removed the unnecessary `DUP` before `JUMP_IF_NIL`
  (the opcode only peeks), fixing a stack leak on every null-coalescing use.
  (`src/compiler_bc.c`)

### Changed

- **Version bumped** to `0.1.211`. (PQC unchanged.)

---

## [0.1.210] - 2026-12-09

Incremental improvement release on top of v0.1.209. **Backward compatible.**

### Fixed

- **Library scaffolds are now valid Alpha:** every file under `libs/` parsed
  with errors before (untyped `func` parameters, `for (x in xs)` without `var`).
  They now use typed parameters and correct loop syntax, and each file parses
  and runs cleanly. (`libs/common`, `libs/web`, `libs/desktop`, `libs/network`,
  `libs/os`, `libs/router`)
- **`libs/web/app.alpha`** now imports its router/HTTP modules so it works
  end-to-end (routing, handler dispatch, 200/404 responses).

### Added

- **New tests:** `tests/valid/230_common_libs.alpha` (common string/result
  helpers) and `tests/valid/231_web_libs.alpha` (web app routing).

### Changed

- **Version bumped** to `0.1.210`. (PQC unchanged.)

---

## [0.1.209] - 2026-12-09

Incremental improvement release on top of v0.1.208. **Backward compatible:** all
v0.1.0-v0.1.208 programs and tests still pass.

### Added

- **`main()` auto-call in the VM/AOT:** after top-level code, a top-level
  `main` function is called exactly like the interpreter does, instead of being
  ignored. (`src/compiler_bc.c`)
- **New test:** `tests/valid/224_main_autocall_vm.alpha`.

### Changed

- **Version bumped** to `0.1.209`. (PQC unchanged.)

---

## [0.1.208] - 2026-12-09

Incremental improvement release on top of v0.1.207. **Backward compatible:** all
v0.1.0-v0.1.207 programs and tests still pass.

### Changed

- **Test runners now require exit code 0 for valid programs** (both
  `tests/run_tests.ps1` and `tests/run_tests.sh`), so a program that crashes
  after printing its expected output is no longer counted as passing.
- **Version bumped** to `0.1.208`. (PQC unchanged.)

### Fixed

- `tests/valid/184_spread.alpha` declared `func show(...)` (a function-value
  return type) without returning; it now declares `void show(...)`, matching its
  intent and exiting successfully.

---

## [0.1.207] - 2026-12-09

Incremental improvement release on top of v0.1.206. **Backward compatible:** all
v0.1.0-v0.1.206 programs and tests still pass.

### Added

- **C23 `_static_assert` spelling:** the lowercase alternative spelling is now
  accepted alongside `_Static_assert` and `static_assert`. (`src/lexer.c`)
- **New test:** `tests/valid/223_static_assert_alias.alpha`.

### Fixed

- `tests/valid/104_stdc.alpha` and `tests/valid/95_alpha_macro.alpha` no longer
  abort with "undefined variable '_static_assert'" after printing their
  expected output.

### Changed

- **Version bumped** to `0.1.207`. (PQC unchanged.)

---

## [0.1.206] - 2026-12-09

Incremental improvement release on top of v0.1.205. **Backward compatible:** all
v0.1.0-v0.1.205 programs and tests still pass.

### Added

- **Enum declarations in the VM/AOT:** `enum` members are now emitted as const
  globals (both `Member` and `Namespace.Member`), matching the interpreter
  instead of being silently skipped. (`src/compiler_bc.c`)
- **New test:** `tests/valid/222_enum_vm.alpha`.

### Changed

- **Version bumped** to `0.1.206`. (PQC unchanged.)

---

## [0.1.205] - 2026-12-09

Incremental improvement release on top of v0.1.204. **Backward compatible:** all
v0.1.0-v0.1.204 programs and tests still pass.

### Fixed

- **Integer division/modulo in the VM and AOT:** `int / int` and `int % int` now
  keep integer semantics (C truncation) like the interpreter instead of turning
  into a float when the division is not exact; float `%` uses `fmod` instead of
  truncating operands to integers. The IR constant folder follows the same
  rules. (`src/vm.c`, `src/aot.c`, `src/ir.c`)
- **Global redefinition in the VM and AOT:** `DEFINE_GLOBAL` now reuses the
  existing slot for an already-defined name instead of appending a duplicate,
  which left the stale slot shadowing the new value (e.g. reusing a loop
  variable name in several loops read the previous loop's final value).
  (`src/vm.c`, `src/aot.c`)

### Added

- **New tests:** `tests/valid/220_divmod_vm.alpha`,
  `tests/valid/221_global_redefine_vm.alpha`.

### Changed

- **Version bumped** to `0.1.205`. (PQC unchanged.)

---

## [0.1.204] - 2026-12-09

Incremental improvement release on top of v0.1.203. **Backward compatible:** all
v0.1.0–v0.1.203 programs and tests still pass.

### Added

- **More builtins in the VM:** `substring`, `chars`, `sum`, `first`/`head`, and
  `last`, matching interpreter semantics (clamping, int/float sum, empty-array
  errors), dispatched through `BC_OP_BUILTIN`. (`src/bytecode.h`,
  `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/221_builtins3_vm.alpha`.

### Changed

- **Version bumped** to `0.1.204`. (PQC unchanged.)

---

## [0.1.203] - 2026-12-09

Incremental improvement release on top of v0.1.202. **Backward compatible:** all
v0.1.0–v0.1.202 programs and tests still pass (242/242 tests).

### Fixed

- **CTest working directory:** `add_test` now runs the test runner from the
  project root (`WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}`), so tests that open
  repo-relative fixtures (e.g. `58_file_io`) pass under `ctest --test-dir build`.
  (`CMakeLists.txt`)
- **Test count:** the two parallel v0.1.202 change sets each added a test, so the
  merged total was `241/241`, not `240/240`; corrected here and in `README.md`
  (`242/242` after the v0.1.203 string-builtins test).

### Added

- **More string builtins in the VM:** `starts_with`, `ends_with`, `index_of`
  (array or string form), and `repeat` (string or array), with interpreter
  aliases (`startswith`, `endswith`, `index`), dispatched through
  `BC_OP_BUILTIN`. (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids. (`src/aot.c`)
- **New test:** `tests/valid/220_strings2_vm.alpha`.

### Changed

- **Version bumped** to `0.1.203`. (PQC unchanged.)

---

## [0.1.202] - 2026-12-09

Incremental improvement release on top of v0.1.201. **Backward compatible:** all
v0.1.0–v0.1.201 programs and tests still pass (241/241 tests).

### Added

- **IR constant-branch folding:** a constant condition feeding
  `JUMP_IF_FALSE`/`JUMP_IF_NIL` is resolved at compile time (the jump is kept as
  an unconditional jump, or dropped). (`src/ir.c`)
- **IR copy propagation:** `GET_GLOBAL s; SET_GLOBAL g` aliases are propagated
  to later reads of `g` inside the same basic block, invalidated by writes to
  either name and by calls. (`src/ir.c`)
- **More IR peepholes:** `DUP; POP`, jumps to the next instruction, unary
  `NEG`/`NOT` constant folding, and global self-assignment detection now
  compares identifier names instead of constant-pool indices. (`src/ir.c`)
- **String builtins in the VM:** `upper`, `lower`, `trim`, `trim_left`,
  `trim_right`, and `contains` (array or string form), with interpreter aliases
  (`uppercase`, `to_upper`, `strip`, `ltrim`, `has`, …), dispatched through
  `BC_OP_BUILTIN`. (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new builtin ids (generated C includes `<ctype.h>` and
  string helpers). (`src/aot.c`)
- **VM test coverage:** tests named `*_vm` now actually run on the bytecode VM
  (`--vm`) in both test runners. (`tests/run_tests.ps1`, `tests/run_tests.sh`)
- **New tests:** `tests/valid/219_ir_optimizer_vm.alpha`,
  `tests/valid/219_strings_vm.alpha`.

### Fixed

- **VM logical operators:** `&&` and `||` now yield `bool` like the interpreter
  and the language reference, instead of the raw operand value.
  (`src/compiler_bc.c`)

### Changed

- **Version bumped** to `0.1.202`. (PQC unchanged.)

---

## [0.1.201] - 2026-12-09

Incremental improvement release on top of v0.1.200. **Backward compatible:** all
v0.1.0–v0.1.200 programs and tests still pass (239/239 tests).

### Added

- **More VM builtins:** type predicates (`is_null`, `is_int`, `is_float`,
  `is_number`, `is_bool`, `is_string`, `is_array`) and math functions (`sqrt`,
  `pow`, `floor`, `ceil`, `trunc`, `clamp`, `lerp`, `round` with optional digits),
  dispatched through `BC_OP_BUILTIN`. (`src/bytecode.h`, `src/compiler_bc.c`,
  `src/vm.c`)
- **AOT support** for the new builtin ids (generated C now includes `<math.h>`).
  (`src/aot.c`)
- **New test:** `tests/valid/218_builtins2_vm.alpha`.

### Changed

- **Version bumped** to `0.1.201`. (PQC unchanged.)

---

## [0.1.200] - 2026-12-09

Incremental improvement release on top of v0.1.199. **Backward compatible:** all
v0.1.0–v0.1.199 programs and tests still pass (238/238 tests).

### Added

- **VM/compiler builtin calls:** new `BC_OP_BUILTIN <id> <argc>` opcode with a
  dispatch table for `push`, `pop`, `shift`, `unshift`, `abs`, `min`, `max`
  (matching interpreter semantics, including variadic forms and single-array
  `min`/`max`). (`src/bytecode.h`, `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the builtin opcode. (`src/aot.c`)
- **Disassembler support** with builtin names. (`src/bytecode.c`)
- **New test:** `tests/valid/217_builtins_vm.alpha`.

### Changed

- **Version bumped** to `0.1.200`. (PQC unchanged.)

---

## [0.1.199] - 2026-12-09

Incremental improvement release on top of v0.1.198. **Backward compatible:** all
v0.1.0–v0.1.198 programs and tests still pass (237/237 tests).

### Added

- **VM/compiler `for-in`:** inside functions, `for (var x in xs)` and
  `for (var x, i in xs)` iterate arrays and strings using stack slots for the
  hidden iterable/index state. Supports `continue`, `break`, and nesting.
  (`src/compiler_bc.c`)
- **New test:** `tests/valid/216_forin_vm.alpha`.

### Notes

- Top-level `for-in` still falls back to the interpreter (no frame/slots at the
  script level).

### Changed

- **Version bumped** to `0.1.199`. (PQC unchanged.)

---

## [0.1.198] - 2026-12-09

Incremental improvement release on top of v0.1.197. **Backward compatible:** all
v0.1.0–v0.1.197 programs and tests still pass (236/236 tests).

### Added

- **VM/compiler arrays and indexing:** array literals (`BC_OP_NEW_ARRAY`),
  indexing for arrays and strings (`BC_OP_GET_INDEX`), index assignment
  (`BC_OP_SET_INDEX`), and `len()` (`BC_OP_LEN`). (`src/bytecode.h`,
  `src/compiler_bc.c`, `src/vm.c`)
- **AOT support** for the new opcodes, including array values, printing, and
  deep equality in the generated C. (`src/aot.c`)
- **Disassembler support** for the new opcodes. (`src/bytecode.c`)
- **New test:** `tests/valid/215_arrays_vm.alpha`.

### Notes

- VM arrays are heap-allocated and never freed (VM subset has no GC); the
  interpreter remains the default path.
- Compound index assignment (`a[i] += 1`) falls back to the interpreter.

### Changed

- **Version bumped** to `0.1.198`. (PQC unchanged.)

---

## [0.1.197] - 2026-12-09

Incremental improvement release on top of v0.1.196. **Backward compatible:** all
v0.1.0–v0.1.196 programs and tests still pass (235/235 tests).

### Added

- **VM/compiler function calls and locals:** top-level functions are compiled after the main body; calls use `BC_OP_CALL` (absolute entry + argc) with proper call frames, parameters/locals live in stack slots (`BC_OP_GET_LOCAL`/`BC_OP_SET_LOCAL`), and `return`/implicit return use `BC_OP_RETURN`. Supports recursion and mutual recursion. (`src/compiler_bc.c`, `src/vm.c`, `src/bytecode.h`)
- **AOT emitter support** for `CALL`, `RETURN`, `GET_LOCAL`, `SET_LOCAL` with frames in the generated C. (`src/aot.c`)
- **Disassembler support** for the new opcodes. (`src/bytecode.c`)
- **IR support:** instruction lengths, reachability (call entries are roots), and compaction relocation for `CALL`. (`src/ir.c`)
- **New test:** `tests/valid/214_functions_vm.alpha`.

### Notes

- Default parameter values and function values still fall back to the interpreter.

### Changed

- **Version bumped** to `0.1.197`. (PQC unchanged.)

---

## [0.1.196] - 2026-12-09

Incremental improvement release on top of v0.1.195. **Backward compatible:** all
v0.1.0–v0.1.195 programs and tests still pass (234/234 tests).

### Added

- **IR peephole pass:** `ir_opt_peephole` removes discarded literal pushes
  (`CONST/TRUE/FALSE/NIL; POP`) and self-assignments (`GET_GLOBAL x; SET_GLOBAL x`).
  Jump-target aware and length preserving. (`src/ir.c`, `src/ir.h`)
- **New test:** `tests/valid/213_ir_peephole.alpha`.

### Changed

- **`ir_optimize()` pipeline:** const fold → DCE → jump threading → peephole →
  const fold → compaction.
- **Version bumped** to `0.1.196`. (PQC unchanged.)

---

## [0.1.195] - 2026-12-09

Incremental improvement release on top of v0.1.194. **Backward compatible:** all
v0.1.0–v0.1.194 programs and tests still pass (233/233 tests).

### Added

- **VM/compiler `switch` statement:** dispatch evaluates the condition once,
  compares each case expression (array/range membership cases remain
  interpreter-only), jumps to the matching body, and preserves C-style
  fallthrough. `break` exits the switch; `continue` skips switch contexts and
  targets the enclosing loop. (`src/compiler_bc.c`)
- **New test:** `tests/valid/212_switch_vm.alpha`.

### Changed

- **Version bumped** to `0.1.195`. (PQC unchanged.)

---

## [0.1.194] - 2026-12-09

Incremental improvement release on top of v0.1.193. **Backward compatible:** all
v0.1.0–v0.1.193 programs and tests still pass (232/232 tests).

### Added

- **IR compaction:** after the optimization passes, `ir_compact` drops the
  `BC_OP_NOP` padding and rebuilds the chunk with relocated jump/loop offsets.
  Aborts safely (leaves the chunk untouched) if any jump target would be lost or
  an offset cannot be re-encoded. (`src/ir.c`, `src/ir.h`)
- **`ir_optimize()` pipeline:** const fold → DCE → jump threading → const fold →
  compaction, used by `--disasm`, `--vm`, and `--aot-c`.

### Verified

- `--vm` output unchanged for optimized programs; `--disasm` now shows compact
  code without NOP padding; AOT C still compiles and runs.

### Changed

- **Version bumped** to `0.1.194`. (PQC unchanged.)

---

## [0.1.193] - 2026-12-09

Incremental improvement release on top of v0.1.192. **Backward compatible:** all
v0.1.0–v0.1.192 programs and tests still pass (232/232 tests).

### Added

- **IR dead-code elimination:** reachability analysis from offset 0; unreachable
  instructions are replaced by `BC_OP_NOP` (length preserving, jump offsets stay
  valid). Handles `JUMP`, conditional jumps, `LOOP`, and `HALT` terminators. (`src/ir.c`)
- **IR jump threading:** conditional/unconditional jumps that land on another
  unconditional `JUMP` are retargeted to the final destination (bounded chain
  walk, forward-only). (`src/ir.c`)
- **`ir_optimize()` pipeline:** const fold → DCE → jump threading → const fold,
  used by `--disasm`, `--vm`, and `--aot-c`. (`src/ir.h`, `src/main.c`)
- **New test:** `tests/valid/211_ir_dead_code.alpha`.

### Changed

- **Version bumped** to `0.1.193`. (PQC unchanged.)

---

## [0.1.192] - 2026-12-09

Incremental improvement release on top of v0.1.191. **Backward compatible:** all
v0.1.0–v0.1.191 programs and tests still pass (231/231 tests).

### Added

- **Real IR constant folding:** `ir_opt_const_fold` now actually optimizes the bytecode chunk. It folds constant arithmetic and comparisons (`+ - * / % < <= > >=`) with the same semantics as the VM, runs to a fixpoint (nested expressions fold fully), is jump-target aware, and preserves instruction byte length using `BC_OP_NOP` so jump offsets never need relocation. (`src/ir.c`)
- **`BC_OP_NOP` opcode:** no-op instruction supported by VM, disassembler, and AOT emitter. (`src/bytecode.h`, `src/bytecode.c`, `src/vm.c`, `src/aot.c`)
- **New test:** `tests/valid/210_ir_const_fold.alpha`.

### Changed

- **Disasm path runs the optimizer:** `--disasm` now shows the folded bytecode (same IR pipeline as `--vm`/`--aot-c`).
- **Version bumped** to `0.1.192`. (PQC unchanged.)

---

## [0.1.191] - 2026-12-09

Incremental improvement release on top of v0.1.190. **Backward compatible:** all
v0.1.0–v0.1.190 programs and tests still pass (230/230 tests).

### Added

- **VM/compiler bitwise operators:** bytecode VM/compiler/disasm/AOT now support bitwise & | ^ ~ << >> for the subset compiler path. (src/bytecode.h, src/bytecode.c, src/vm.c, src/compiler_bc.c, src/aot.c)
- **New test:** 	ests/valid/209_bitwise_vm.alpha.

### Fixed

- **AOT opcode sync:** updated AOT hardcoded opcode mapping after adding bitwise opcodes (kept HALT mapping correct).

### Changed

- **Version bumped** to  .1.191. (PQC unchanged.)

---

## [0.1.190] - 2026-12-09

Incremental improvement release on top of v0.1.189. **Backward compatible:** all
v0.1.0–v0.1.189 programs and tests still pass (229/229 tests).

### Added

- **VM/compiler increment/decrement:** bytecode compiler/VM subset now supports prefix/postfix ++ and -- on variable targets. (src/compiler_bc.c)
- **New test:** 	ests/valid/208_incdec_vm.alpha.

### Changed

- **Version bumped** to  .1.190. (PQC unchanged.)

---

## [0.1.189] - 2026-12-09

Incremental improvement release on top of v0.1.188. **Backward compatible:** all
v0.1.0–v0.1.188 programs and tests still pass (228/228 tests).

### Added

- **VM/compiler compound assignment:** bytecode compiler/VM subset now supports +=, -=, *=, /=, %= for variable targets. (src/compiler_bc.c)
- **New test:** 	ests/valid/207_compound_assign_vm.alpha.

### Changed

- **Version bumped** to  .1.189. (PQC unchanged.)

---

## [0.1.188] - 2026-12-09

Incremental improvement release on top of v0.1.187. **Backward compatible:** all
v0.1.0–v0.1.187 programs and tests still pass (227/227 tests).

### Added

- **VM/compiler reak/continue:** bytecode compiler/VM subset now supports reak and continue inside while, or, and do-while loops (interpreter already supported them). (src/compiler_bc.c)
- **New test:** 	ests/valid/206_break_continue.alpha.

### Changed

- **Version bumped** to  .1.188. (PQC unchanged.)

---

## [0.1.187] - 2026-12-09

Incremental improvement release on top of v0.1.186. **Backward compatible:** all
v0.1.0–v0.1.186 programs and tests still pass (226/226 tests expected).

### Changed

- **Disassembler improved:** `--disasm` prints constant values (not just `<const>`).
- **Audit fixes:** VM stack/alloc guards, bytecode realloc NULL checks.
- **Version bumped** to `0.1.187`. (PQC unchanged.)

---

## [0.1.186] - 2026-12-09

Incremental improvement release on top of v0.1.185. **Backward compatible:** all
v0.1.0–v0.1.185 programs and tests still pass (226/226 tests expected).

### Added

- **VM/bytecode compiler:** multi-variable declarations (`STMT_VAR_DECLS`) support.
- New test `205_multi_decl_vm`.

### Changed

- **Version bumped** to `0.1.186`. (PQC unchanged.)

---

## [0.1.185] - 2026-12-09

Incremental improvement release on top of v0.1.184. **Backward compatible:** all
v0.1.0–v0.1.184 programs and tests still pass (225/225 tests expected).

### Added

- **VM/bytecode/AOT:** null-coalescing `??` support (new opcodes `DUP`, `JUMP_IF_NIL`; AOT emitter synced).
- New test `204_null_coalesce`.

### Changed

- **Version bumped** to `0.1.185`. (PQC unchanged.)

---

## [0.1.184] - 2026-12-09

Incremental improvement release on top of v0.1.183. **Backward compatible:** all
v0.1.0–v0.1.183 programs and tests still pass (224/224 tests expected).

### Added

- **VM/bytecode compiler:** `do { } while (cond);` support.
- New test `203_dowhile`.

### Changed

- **Version bumped** to `0.1.184`. (PQC unchanged.)

---

## [0.1.183] - 2026-12-09

Incremental improvement release on top of v0.1.182. **Backward compatible:** all
v0.1.0–v0.1.182 programs and tests still pass (223/223 tests expected).

### Added

- **VM/bytecode compiler:** accepts `typedef`/`enum`/`import`/empty decl statements as no-ops (improves subset coverage).
- New test `202_typedef_enum`.

### Changed

- **Version bumped** to `0.1.183`. (PQC unchanged.)

---

## [0.1.182] - 2026-12-09

Incremental improvement release on top of v0.1.181. **Backward compatible:** all
v0.1.0–v0.1.181 programs and tests still pass (222/222 tests expected).

### Added

- **VM/bytecode compiler:** empty statement support.
- New test `201_empty_stmt`.

### Changed

- **Version bumped** to `0.1.182`. (PQC unchanged.)

---

## [0.1.181] - 2026-12-09

Incremental improvement release on top of v0.1.180. **Backward compatible:** all
v0.1.0–v0.1.180 programs and tests still pass (221/221 tests expected).

### Added

- **VM/bytecode compiler:** ternary expression support (`cond ? a : b`).
- New test `200_ternary`.

### Changed

- **Version bumped** to `0.1.181`. (PQC unchanged.)

---

## [0.1.180] - 2026-12-09

Incremental improvement release on top of v0.1.179. **Backward compatible:** all
v0.1.0–v0.1.179 programs and tests still pass (220/220 tests expected).

### Added

- **VM/bytecode compiler:** short-circuit `&&` / `||` support.
- New test `199_and_or`.

### Changed

- **Version bumped** to `0.1.180`. (PQC unchanged.)

---

## [0.1.179] - 2026-12-09

Incremental improvement release on top of v0.1.178. **Backward compatible:** all
v0.1.0–v0.1.178 programs and tests still pass (219/219 tests expected).

### Added

- **VM/bytecode compiler:** `print`/`println` support multiple args (and no-arg `println()`).
- New test `198_print_multi`.

### Changed

- **Version bumped** to `0.1.179`. (PQC unchanged.)

---

## [0.1.178] - 2026-12-09

Incremental improvement release on top of v0.1.177. **Backward compatible:** all
v0.1.0–v0.1.177 programs and tests still pass (218/218 tests expected).

### Added

- **`--disasm` CLI** for bytecode subset.
- **VM/bytecode compiler:** added `for` loop support (subset).

### Changed

- **Version bumped** to `0.1.178`. (PQC unchanged.)

---

## [0.1.177] - 2026-12-09

Incremental improvement release on top of v0.1.176. **Backward compatible:** all
v0.1.0–v0.1.176 programs and tests still pass (218/218 tests expected).

### Changed / Added

- **AOT C emitter improved (big improvement):** `--aot-c` now emits a self-contained C program embedding bytecode+constants+VM loop for the supported subset (can be compiled with gcc/clang).
- **Version bumped** to `0.1.177`. Docs/changelog updated. (PQC unchanged.)

---

## [0.1.176] - 2026-12-09

Incremental improvement release on top of v0.1.175. **Backward compatible:** all
v0.1.0–v0.1.175 programs and tests still pass (218/218 tests expected).

### Added

- **Bytecode + VM foundation (big improvement):** `--vm` runs a stack-VM bytecode subset (literals, globals, arithmetic/comparisons, if/while, print/println). Unsupported programs fall back to interpreter.
- **Compiler/IR/AOT/JIT scaffolding:** `src/compiler_bc.*`, `src/bytecode.*`, `src/vm.*`, `src/ir.*` (IR+const-fold stub), `src/aot.*` (`--aot-c` emits C scaffold), `src/jit.*` (fallback stub).
- `COMPILER_VM_ROADMAP.md`.

### Changed

- **Version bumped** to `0.1.176`. Docs/changelog updated. (PQC unchanged.)

---

## [0.1.175] - 2026-12-09

Incremental improvement release on top of v0.1.174. **Backward compatible:** all
v0.1.0–v0.1.174 programs and tests still pass (218/218 tests).

### Added

- **Win32 binding scaffold (Windows-only):** `win32_msgbox(title, text)` and `win32_shell_open(path)` builtins (guarded by `_WIN32`).
- CMake links `user32` and `shell32` on Windows.
- `apps/windows_shell.alpha` demo console shell app (Alpha script).

### Changed

- **Version bumped** to `0.1.175`. Docs/changelog updated. (PQC unchanged.)

---

## [0.1.174] - 2026-12-09

Incremental improvement release on top of v0.1.173. **Backward compatible:** all
v0.1.0–v0.1.173 programs and tests still pass (218/218 tests).

### Added

- **`shift` / `unshift` array builtins (big improvement):** `shift(arr)` removes/returns first element; `unshift(arr, ...vals)` prepends values.
- New test `197_shift_unshift`.

### Changed

- **Version bumped** to `0.1.174`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.173] - 2026-12-09

Incremental improvement release on top of v0.1.172. **Backward compatible:** all
v0.1.0–v0.1.172 programs and tests still pass (217/217 tests).

### Added

- **Variadic `push`/`append` (improvement):** `push(arr, a, b, c)` appends multiple values.
- New test `196_push_variadic`.

### Changed

- **Version bumped** to `0.1.173`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.172] - 2026-12-09

Incremental improvement release on top of v0.1.171. **Backward compatible:** all
v0.1.0–v0.1.171 programs and tests still pass (216/216 tests).

### Added

- **`min`/`max` accept a single array argument (improvement):** `min([3,1,2])` / `max([3,1,2])` work (variadic form unchanged).
- New test `195_minmax_array`.

### Changed

- **Version bumped** to `0.1.172`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.171] - 2026-12-09

Incremental improvement release on top of v0.1.170. **Backward compatible:** all
v0.1.0–v0.1.170 programs and tests still pass (215/215 tests).

### Added

- **`repeat` builtin supports arrays (improvement):** `repeat([1,2], 3)` returns a repeated array (string behavior unchanged).
- New test `194_repeat_array`.

### Changed

- **Version bumped** to `0.1.171`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.170] - 2026-12-09

Incremental improvement release on top of v0.1.169. **Backward compatible:** all
v0.1.0–v0.1.169 programs and tests still pass (214/214 tests).

### Fixed

- **Docs bug:** LANGUAGE.md incorrectly stated trailing commas were not allowed in array literals; runtime/parser already supports trailing commas in arrays/calls/params/destructuring.

### Added

- New test `193_trailing_commas` (arrays/calls/params/destructuring).

### Changed

- **Version bumped** to `0.1.170`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.169] - 2026-12-09

Incremental improvement release on top of v0.1.168. **Backward compatible:** all
v0.1.0–v0.1.168 programs and tests still pass (213/213 tests).

### Added

- **Array destructuring assignment (big improvement):** `[a, b] = expr;` and
  `[first, ...rest] = expr;` assign to existing variables (supports swap patterns).
- New test `192_destructure_assign`.

### Changed

- **Version bumped** to `0.1.169`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.168] - 2026-12-08

Incremental improvement release on top of v0.1.167. **Backward compatible:** all
v0.1.0–v0.1.167 programs and tests still pass (212/212 tests).

### Added

- **Rest element in array destructuring (big improvement):** `var [a, ...rest] = [1,2,3];`
  binds remaining elements as an array. Rest may be last; empty rest is allowed.
- New test `191_destructure_rest`.

### Changed

- **Version bumped** to `0.1.168`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.167] - 2026-12-08

Incremental improvement release on top of v0.1.166. **Backward compatible:** all
v0.1.0–v0.1.166 programs and tests still pass (211/211 tests).

### Added

- **`lerp(a,b,t)` math builtin (improvement):** linear interpolation `a + (b-a)*t`.
- New test `190_lerp`.

### Changed

- **Version bumped** to `0.1.167`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.166] - 2026-12-08

Incremental improvement release on top of v0.1.165. **Backward compatible:** all
v0.1.0–v0.1.165 programs and tests still pass (210/210 tests).

### Added

- **Unicode escapes in strings/chars (big improvement):** `\uXXXX` and `\UXXXXXXXX`
  escapes in string and char literals (UTF-8 encoded in strings; codepoint value for char literals).
- New test `189_unicode_escapes`.

### Changed

- **Version bumped** to `0.1.166`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.165] - 2026-12-08

Incremental improvement release on top of v0.1.164. **Backward compatible:** all
v0.1.0–v0.1.164 programs and tests still pass (209/209 tests).

### Added

- **Anonymous function expressions (big improvement):** `func(int x) { return x * 2; }`
  can be used as an expression (assign to vars, pass as args, return). Same no-closure
  semantics as named functions.
- New test `188_func_expr`.

### Changed

- **Version bumped** to `0.1.165`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.164] - 2026-12-08

Incremental improvement release on top of v0.1.163. **Backward compatible:** all
v0.1.0–v0.1.163 programs and tests still pass (208/208 tests).

### Added

- **Array destructuring declarations (big improvement):** `var [a, b] = expr;` /
  `int [x, y] = expr;` binds array elements to names (positional; requires enough elements).
  Works with `const` and in `for` init.
- New test `187_destructure_array`.

### Changed

- **Version bumped** to `0.1.164`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.163] - 2026-12-08

Incremental improvement release on top of v0.1.162. **Backward compatible:** all
v0.1.0–v0.1.162 programs and tests still pass (207/207 tests).

### Added

- **Switch case membership/range matching (big improvement):** a `case` can match when
  the switch value is contained in a case array/range (e.g. `case 1..=5:` / `case [a,b]:`),
  while preserving existing equality matching.
- New test `186_switch_range_case`.

### Changed

- **Version bumped** to `0.1.163`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.162] - 2026-12-08

Incremental improvement release on top of v0.1.161. **Backward compatible:** all
v0.1.0–v0.1.161 programs and tests still pass (206/206 tests).

### Added

- **C-style multi-variable declarations (big improvement):** `int a = 1, b = 2, c;`
  and `for (int i = 0, j = 3; i < j; i = i + 1) { ... }`. Works with `const`/`var`.
- New test `185_multi_decl`.

### Changed

- **Version bumped** to `0.1.162`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.161] - 2026-12-08

Incremental improvement release on top of v0.1.160. **Backward compatible:** all
v0.1.0–v0.1.160 programs and tests still pass (205/205 tests).

### Added

- **Spread `...` in array literals and function calls (big improvement):**
  - `[1, ...arr, 2]` expands array elements inline.
  - `f(...arr, x)` expands array elements as call arguments.
- New test `184_spread`.

### Changed

- **Version bumped** to `0.1.161`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.160] - 2026-12-08

Incremental improvement release on top of v0.1.159. **Backward compatible:** all
v0.1.0–v0.1.159 programs and tests still pass (204/204 tests).

### Added

- **Pipe operator `|>` (big improvement):** `x |> f` calls `f(x)`; `x |> f(a,b)` calls
  `f(x,a,b)`. Left-associative and chainable (`x |> f |> g(1)`).
- New test `183_pipe_operator`.

### Fixed

- Interpolation expression scanner now handles backtick strings inside `${...}`.

### Changed

- **Version bumped** to `0.1.160`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.159] - 2026-12-08

Incremental improvement release on top of v0.1.158. **Backward compatible:** all
v0.1.0–v0.1.158 programs and tests still pass (203/203 tests).

### Added

- **String interpolation (big improvement):** `"hello ${name}, ${a+b}"` embeds
  expressions inside double-quoted strings. Interpolated values are converted to
  strings (same as `to_string`/print formatting, no quotes for strings).
  A plain `$` not followed by `{` remains a normal character.
- New test `182_string_interp`.

### Changed

- **Version bumped** to `0.1.159`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.158] - 2026-12-08

Incremental improvement release on top of v0.1.157. **Backward compatible for
normal programs; semantics tightened for consistency:** all v0.1.0–v0.1.157
tests still pass (202/202 tests, with 2 expectations updated to match the new
negative-index semantics).

### Added / Fixed

- **Negative indexing/slicing consistency (big improvement):**
  - Builtins now support negative indices (from end): `set`, `update`, `swap`,
    `insert`, `remove`, `nth`, `get` (and core indexing already did).
  - `slice()` builtin and slice syntax (`a[i:j]` / `a[i:j:k]`) now treat negative
    start/end as from-end (Python-like) instead of clamping negative to 0.
- New test `181_negative_indexing_consistency`.
- Updated expectations: `23_slice_string`, `50_flatten_deep_clone_nth_get` (to
  reflect consistent negative-index semantics).

### Changed

- **Version bumped** to `0.1.158`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.157] - 2026-12-08

Incremental improvement release on top of v0.1.156. **Backward compatible:** all
v0.1.0–v0.1.156 programs and tests still pass (201/201 tests).

### Added

- **Inclusive range operator `..=`:** `1..=5` produces `[1,2,3,4,5]` (inclusive end).
- New test `180_range_inclusive`.

### Changed

- **Version bumped** to `0.1.157`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.156] - 2026-12-08

Incremental improvement release on top of v0.1.155. **Backward compatible:** all
v0.1.0–v0.1.155 programs and tests still pass (200/200 tests).

### Added

- **Negative indexing for arrays/strings:** `a[-1]` / `s[-1]` indexes from end (`-len .. -1`).
  Out-of-range negative indices still error. Works for reads and array element assignment.
- New test `179_negative_index`.

### Changed

- **Version bumped** to `0.1.156`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.155] - 2026-12-08

Incremental improvement release on top of v0.1.154. **Backward compatible:** all
v0.1.0–v0.1.154 programs and tests still pass (199/199 tests).

### Added

- **Raw backtick string literals:** `` `...` `` (no escape processing; useful for Windows paths / literal backslashes).
- New test `178_raw_string`.

### Changed

- **Version bumped** to `0.1.155`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.154] - 2026-12-08

Incremental improvement release on top of v0.1.153. **Backward compatible:** all
v0.1.0–v0.1.153 programs and tests still pass (198/198 tests).

### Added

- **C-style character literals:** `'a'`, `'\n'`, `'\0'`, `'\x41'` etc. evaluate to `int`
  (ASCII/byte value), matching Alpha's `char`-as-int model.
- New test `177_char_literal`.

### Changed

- **Version bumped** to `0.1.154`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.153] - 2026-12-08

Incremental improvement release on top of v0.1.152. **Backward compatible:** all
v0.1.0–v0.1.152 programs and tests still pass (197/197 tests).

### Added

- **Multi-value `case` labels in `switch`:** `case 1, 2, 3:` matches any listed value.
- New test `176_switch_multi_case`.

### Changed

- **Version bumped** to `0.1.153`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.152] - 2026-12-08

Incremental improvement release on top of v0.1.151. **Backward compatible:** all
v0.1.0–v0.1.151 programs and tests still pass (196/196 tests).

### Added

- **String/array repetition with `*`:** `"ab" * 3`, `3 * "ha"`, `[1,2] * 2`, `2 * [7]`.
  Non-positive counts yield empty string/array. Works with `*=` too.
- New test `175_repeat_ops`.

### Changed

- **Version bumped** to `0.1.152`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.151] - 2026-12-08

Incremental improvement release on top of v0.1.150. **Backward compatible:** all
v0.1.0–v0.1.150 programs and tests still pass (195/195 tests).

### Added

- **Array concatenation with `+` / `+=`:** `[1,2] + [3,4]` yields a new concatenated array.
  Works with compound assignment (`a += [x]`).
- New test `174_array_concat`.

### Changed

- **Version bumped** to `0.1.151`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.150] - 2026-12-08

Incremental improvement release on top of v0.1.149. **Backward compatible:** all
v0.1.0–v0.1.149 programs and tests still pass (194/194 tests).

### Added

- **Range operator `..`:** `start..end` produces an int array (exclusive end, empty when
  `end <= start`). Useful with `for (i in 0..n) { ... }`.
- New test `173_range_operator`.

### Changed

- **Version bumped** to `0.1.150`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.149] - 2026-12-08

Incremental improvement release on top of v0.1.148. **Backward compatible:** all
v0.1.0–v0.1.148 programs and tests still pass (193/193 tests).

### Added

- **`in` membership operator:** `value in array` and `substring in string` return bool.
  (Does not affect `for (x in arr)` syntax.)
- New test `172_in_operator`.

### Changed

- **Version bumped** to `0.1.149`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.148] - 2026-12-08

Incremental improvement release on top of v0.1.147. **Backward compatible:** all
v0.1.0–v0.1.147 programs and tests still pass (192/192 tests).

### Added

- **Slice step syntax:** `a[start:end:step]` (including `a[::step]`, `a[::-1]`).
  Works for arrays and strings. `step` must be non-zero int; negative step reverses
  traversal (Python-like basics).
- New test `171_slice_step`.

### Changed

- **Version bumped** to `0.1.148`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.147] - 2026-12-08

Incremental improvement release on top of v0.1.146. **Backward compatible:** all
v0.1.0–v0.1.146 programs and tests still pass (191/191 tests).

### Added

- **Exponentiation operator `**` and `**=`:** `2 ** 3` (right-associative, higher
  precedence than `* / %`). Integer exponent yields int for non-negative int exponents;
  otherwise yields float.
- New test `170_pow`.

### Changed

- **Version bumped** to `0.1.147`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.146] - 2026-12-08

Incremental improvement release on top of v0.1.145. **Backward compatible:** all
v0.1.0–v0.1.145 programs and tests still pass (190/190 tests).

### Added

- **Bitwise compound assignments:** `&= |= ^= <<= >>=` (work on variables and indexed targets).
- New test `169_bitwise_assign`.

### Changed

- **Version bumped** to `0.1.146`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.145] - 2026-12-08

Incremental improvement release on top of v0.1.144. **Backward compatible:** all
v0.1.0–v0.1.144 programs and tests still pass (189/189 tests).

### Added

- **Multiline string literals:** string literals may span newlines (no longer rejected as unterminated at newline).
- New test `168_multiline_string`.

### Changed

- **Version bumped** to `0.1.145`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.144] - 2026-12-08

Incremental improvement release on top of v0.1.143. **Backward compatible:** all
v0.1.0–v0.1.143 programs and tests still pass (188/188 tests).

### Added

- **Slice syntax for arrays/strings:** `a[start:end]`, `a[:end]`, `a[start:]`, `a[:]`
  (end-exclusive; bounds clamped). Works for arrays and strings.
- New test `167_slice_syntax`.

### Changed

- **Version bumped** to `0.1.144`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.143] - 2026-12-08

Incremental improvement release on top of v0.1.142. **Backward compatible:** all
v0.1.0–v0.1.142 programs and tests still pass (187/187 tests).

### Added

- **`var` type inference for declarations:** `var x = expr;` infers the binding type from
  the initializer (int/float/bool/string/array/func; nil infers as any). Requires an
  initializer. Works with `const` and in `for`/`for-in` declarations.
- New tests: `tests/valid/166_var_infer.alpha`, `tests/invalid/51_var_no_init.alpha`.

### Changed

- **Version bumped** to `0.1.143`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.142] - 2026-12-08

Incremental improvement release on top of v0.1.141. **Backward compatible:** all
v0.1.0–v0.1.141 programs and tests still pass (185/185 tests).

### Added

- **`for-in` over strings:** `for (c in "hello") { ... }` iterates characters (1-char strings),
  including the two-variable index+value form `for (i, c in s) { ... }`.
- New test `165_for_in_string`.

### Changed

- **Version bumped** to `0.1.142`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.141] - 2026-12-08

Incremental improvement release on top of v0.1.140. **Backward compatible:** all
v0.1.0–v0.1.140 programs and tests still pass (184/184 tests).

### Added

- **Default parameter values for functions:** `int f(int a, int b = 10) { ... }`.
  - Missing trailing arguments use defaults; defaults are evaluated at call time (can reference earlier params / globals).
  - A required parameter cannot follow a default parameter (parse error).
- New tests: `tests/valid/164_default_params.alpha`, `tests/invalid/50_default_param_order.alpha`.

### Changed

- **Version bumped** to `0.1.141`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.140] - 2026-12-08

Incremental improvement release on top of v0.1.139. **Backward compatible:** all
v0.1.0–v0.1.139 programs and tests still pass (182/182 tests).

### Added

- **Bitwise integer operators:** `& | ^ ~ << >>` (C-like precedence/semantics, int-only).
- New test `163_bitwise_ops`.

### Changed

- **Version bumped** to `0.1.140`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.139] - 2026-12-08

Incremental improvement release on top of v0.1.138. **Backward compatible:** all
v0.1.0–v0.1.138 programs and tests still pass (181/181 tests).

### Added

- **Two-variable `for-in` loop (index + value):** `for (i, v in arr) { ... }` and
  typed form `for (int i, string v in arr) { ... }`. The first binding receives
  the zero-based index (int), the second receives the element value. Existing
  single-variable `for-in` remains unchanged.
- New test `162_for_in_index`.

### Changed

- **Version bumped** to `0.1.139`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.138] - 2026-12-07

Incremental improvement release on top of v0.1.137. **Backward compatible:** all
v0.1.0–v0.1.137 programs and tests still pass (180/180 tests).

### Added

- **`func` as a first-class type name** for variables, parameters, and return types
  (e.g. `func f = add1; int apply(func g, int x) { return g(x); }`). Func-typed
  values accept function/builtin values or `nil` (default).
- **Higher-order builtin conveniences:** `some` (alias of `any`), `every` (alias of `all`),
  `none(array, fn)`, `count_if(array, fn)`, `for_each(array, fn)` (side-effect iteration, returns `nil`).
- New test `161_higher_order_more`.

### Changed

- **Version bumped** to `0.1.138`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.137] - 2026-12-07

Incremental improvement release on top of v0.1.136. **Backward compatible:** all
v0.1.0–v0.1.136 programs and tests still pass (179/179 tests incl. new import tests).

### Added

- **Minimal module loader: `import "path.alpha";`** (top-level or statement).
  - Resolves relative imports against the importing file's directory (absolute paths supported).
  - Normalizes paths and caches loaded modules (a module executes once).
  - Detects import cycles and missing files with clear runtime errors.
  - Executes imported top-level declarations/statements in the current global environment (simple shared-global module model; no namespaces/exports).
  - New tests: `tests/valid/160_import.alpha` (+ helper modules under `tests/valid/modules/`), `tests/invalid/48_import_missing.alpha`, `tests/invalid/49_import_cycle.alpha`.

### Changed

- **Version bumped** to `0.1.137`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.136] - 2026-12-07

Incremental improvement release on top of v0.1.135. **Backward compatible:** all
v0.1.0–v0.1.135 programs and tests still pass (176/176 tests).

### Added

- **`rfind` builtin alias.** maps to `last_index_of`. New test `159_rfind_alias`.

### Changed

- **Version bumped** to `0.1.136`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.135] - 2026-12-07

Incremental improvement release on top of v0.1.134. **Backward compatible:** all
v0.1.0–v0.1.134 programs and tests still pass (175/175 tests).

### Added

- **`stringify` builtin alias.** maps to `to_string`. New test `158_stringify_alias`.

### Changed

- **Version bumped** to `0.1.135`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.134] - 2026-12-07

Incremental improvement release on top of v0.1.133. **Backward compatible:** all
v0.1.0–v0.1.133 programs and tests still pass (174/174 tests).

### Added

- **`parse_bool` builtin alias.** maps to `to_bool`. New test `157_parse_bool_alias`.

### Changed

- **Version bumped** to `0.1.134`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.133] - 2026-12-07

Incremental improvement release on top of v0.1.132. **Backward compatible:** all
v0.1.0–v0.1.132 programs and tests still pass (173/173 tests).

### Added

- **`parse_int`/`parse_float` builtin aliases.** map to `to_int`/`to_float`. New test `156_parse_aliases`.

### Changed

- **Version bumped** to `0.1.133`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.132] - 2026-12-07

Incremental improvement release on top of v0.1.131. **Backward compatible:** all
v0.1.0–v0.1.131 programs and tests still pass (172/172 tests).

### Added

- **`to_str` builtin alias.** maps to `to_string`. New test `155_to_str_alias`.

### Changed

- **Version bumped** to `0.1.132`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.131] - 2026-12-07

Incremental improvement release on top of v0.1.130. **Backward compatible:** all
v0.1.0–v0.1.130 programs and tests still pass (171/171 tests).

### Added

- **`to_upper`/`to_lower` builtin aliases.** map to `upper`/`lower`. New test `154_to_upper_lower_alias`.

### Changed

- **Version bumped** to `0.1.131`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.130] - 2026-12-07

Incremental improvement release on top of v0.1.129. **Backward compatible:** all
v0.1.0–v0.1.129 programs and tests still pass (170/170 tests).

### Added

- **`startswith`/`endswith` builtin aliases.** map to `starts_with`/`ends_with`. New test `153_startswith_alias`.

### Changed

- **Version bumped** to `0.1.130`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.129] - 2026-12-07

Incremental improvement release on top of v0.1.128. **Backward compatible:** all
v0.1.0–v0.1.128 programs and tests still pass (169/169 tests).

### Added

- **`substr` builtin alias.** maps to `substring`. New test `152_substr_alias`.

### Changed

- **Version bumped** to `0.1.129`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.128] - 2026-12-07

Incremental improvement release on top of v0.1.127. **Backward compatible:** all
v0.1.0–v0.1.127 programs and tests still pass (168/168 tests).

### Added

- **`remove_at` builtin alias.** maps to `remove`. New test `151_remove_at_alias`.

### Changed

- **Version bumped** to `0.1.128`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.127] - 2026-12-07

Incremental improvement release on top of v0.1.126. **Backward compatible:** all
v0.1.0–v0.1.126 programs and tests still pass (167/167 tests).

### Added

- **`strlen` builtin alias.** maps to `len`. New test `150_strlen_alias`.

### Changed

- **Version bumped** to `0.1.127`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.126] - 2026-12-07

Incremental improvement release on top of v0.1.125. **Backward compatible:** all
v0.1.0–v0.1.125 programs and tests still pass (166/166 tests).

### Added

- **`uniq` builtin alias.** maps to `unique`. New test `149_uniq_alias`.

### Changed

- **Version bumped** to `0.1.126`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.125] - 2026-12-07

Incremental improvement release on top of v0.1.124. **Backward compatible:** all
v0.1.0–v0.1.124 programs and tests still pass (165/165 tests).

### Added

- **`reversed` builtin alias.** maps to `reverse` (non-mutating). New test `148_reversed_alias`.

### Changed

- **Version bumped** to `0.1.125`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.124] - 2026-12-07

Incremental improvement release on top of v0.1.123. **Backward compatible:** all
v0.1.0–v0.1.123 programs and tests still pass (164/164 tests).

### Added

- **`sorted` builtin alias.** maps to `sort` (returns new sorted array). New test `147_sorted_alias`.

### Changed

- **Version bumped** to `0.1.124`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.123] - 2026-12-07

Incremental improvement release on top of v0.1.122. **Backward compatible:** all
v0.1.0–v0.1.122 programs and tests still pass (163/163 tests).

### Added

- **`is_none` builtin alias.** maps to `is_null`. New test `146_is_none_alias`.

### Changed

- **Version bumped** to `0.1.123`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.122] - 2026-12-07

Incremental improvement release on top of v0.1.121. **Backward compatible:** all
v0.1.0–v0.1.121 programs and tests still pass (162/162 tests).

### Added

- **`has` builtin alias.** maps to `contains` (strings/arrays). New test `145_has_alias`.

### Changed

- **Version bumped** to `0.1.122`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.121] - 2026-12-07

Incremental improvement release on top of v0.1.120. **Backward compatible:** all
v0.1.0–v0.1.120 programs and tests still pass (161/161 tests).

### Added

- **`index` builtin alias.** maps to `index_of` (strings/arrays). New test `144_index_alias`.

### Changed

- **Version bumped** to `0.1.121`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.120] - 2026-12-07

Incremental improvement release on top of v0.1.119. **Backward compatible:** all
v0.1.0–v0.1.119 programs and tests still pass (160/160 tests).

### Added

- **`get_env` builtin alias.** maps to `getenv`. New test `143_get_env_alias`.

### Changed

- **Version bumped** to `0.1.120`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.119] - 2026-12-07

Incremental improvement release on top of v0.1.118. **Backward compatible:** all
v0.1.0–v0.1.118 programs and tests still pass (159/159 tests).

### Added

- **`randint` builtin alias.** maps to `rand_int`. New test `142_randint_alias`.

### Changed

- **Version bumped** to `0.1.119`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.118] - 2026-12-07

Incremental improvement release on top of v0.1.117. **Backward compatible:** all
v0.1.0–v0.1.117 programs and tests still pass (158/158 tests).

### Added

- **`typeof(x)` builtin alias.** maps to `type`. New test `141_typeof_alias`.

### Changed

- **Version bumped** to `0.1.118`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.117] - 2026-12-07

Incremental improvement release on top of v0.1.116. **Backward compatible:** all
v0.1.0–v0.1.116 programs and tests still pass (157/157 tests).

### Added

- **`avg` builtin alias.** maps to `average`. New test `140_avg_alias`.

### Changed

- **Version bumped** to `0.1.117`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.116] - 2026-12-07

Incremental improvement release on top of v0.1.115. **Backward compatible:** all
v0.1.0–v0.1.115 programs and tests still pass (156/156 tests).

### Added

- **`is_num(x)` builtin alias.** maps to `is_number`. New test `139_is_num_alias`.

### Changed

- **Version bumped** to `0.1.116`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.115] - 2026-12-07

Incremental improvement release on top of v0.1.114. **Backward compatible:** all
v0.1.0–v0.1.114 programs and tests still pass (155/155 tests).

### Added

- **`lowercase`/`uppercase` builtin aliases.** map to `lower`/`upper`. New test `138_case_aliases`.

### Changed

- **Version bumped** to `0.1.115`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.114] - 2026-12-07

Incremental improvement release on top of v0.1.113. **Backward compatible:** all
v0.1.0–v0.1.113 programs and tests still pass (154/154 tests).

### Added

- **`is_str(x)` builtin alias.** maps to `is_string`. New test `137_is_str_alias`.

### Changed

- **Version bumped** to `0.1.114`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.113] - 2026-12-07

Incremental improvement release on top of v0.1.112. **Backward compatible:** all
v0.1.0–v0.1.112 programs and tests still pass (153/153 tests).

### Added

- **`is_integer(x)` builtin alias.** maps to `is_int`. New test `136_is_integer_alias`.

### Changed

- **Version bumped** to `0.1.113`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.112] - 2026-12-07

Incremental improvement release on top of v0.1.111. **Backward compatible:** all
v0.1.0–v0.1.111 programs and tests still pass (152/152 tests).

### Added

- **`lstrip`/`rstrip` builtin aliases.** map to `trim_left`/`trim_right` (Python-style). New test `135_lstrip_rstrip`.

### Changed

- **Version bumped** to `0.1.112`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.111] - 2026-12-07

Incremental improvement release on top of v0.1.110. **Backward compatible:** all
v0.1.0–v0.1.110 programs and tests still pass (151/151 tests).

### Added

- **`strip` builtin alias.** maps to `trim`. New test `134_strip_alias`.

### Changed

- **Version bumped** to `0.1.111`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.110] - 2026-12-07

Incremental improvement release on top of v0.1.109. **Backward compatible:** all
v0.1.0–v0.1.109 programs and tests still pass (150/150 tests).

### Added

- **`is_function(x)` builtin alias.** maps to `is_func`. New test `133_is_function_alias`.

### Changed

- **Version bumped** to `0.1.110`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.109] - 2026-12-07

Incremental improvement release on top of v0.1.108. **Backward compatible:** all
v0.1.0–v0.1.108 programs and tests still pass (149/149 tests).

### Added

- **`is_list(x)` builtin alias.** maps to `is_array`. New test `132_is_list_alias`.

### Changed

- **Version bumped** to `0.1.109`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.108] - 2026-12-07

Incremental improvement release on top of v0.1.107. **Backward compatible:** all
v0.1.0–v0.1.107 programs and tests still pass (148/148 tests).

### Added

- **`is_boolean(x)` builtin alias.** maps to `is_bool`. New test `131_is_boolean`.

### Changed

- **Version bumped** to `0.1.108`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.107] - 2026-12-07

Incremental improvement release on top of v0.1.106. **Backward compatible:** all
v0.1.0–v0.1.106 programs and tests still pass (147/147 tests).

### Added

- **`is_number(x)`.** true for int or float. New test `130_is_number`.

### Changed

- **Version bumped** to `0.1.107`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.106] - 2026-12-07

Incremental improvement release on top of v0.1.105. **Backward compatible:** all
v0.1.0–v0.1.105 programs and tests still pass (146/146 tests).

### Added

- **`is_nil` builtin alias.** maps to `is_null`. New test `129_is_nil_alias`.

### Changed

- **Version bumped** to `0.1.106`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.105] - 2026-12-07

Incremental improvement release on top of v0.1.104. **Backward compatible:** all
v0.1.0–v0.1.104 programs and tests still pass (145/145 tests).

### Added

- **`append` builtin alias.** maps to `push`. New test `128_append_alias`.

### Changed

- **Version bumped** to `0.1.105`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.104] - 2026-12-07

Incremental improvement release on top of v0.1.103. **Backward compatible:** all
v0.1.0–v0.1.103 programs and tests still pass (144/144 tests).

### Added

- **`boolean`/`integer`/`number` builtin aliases.** map to `to_bool`/`to_int`/`to_float`.
  New test `127_type_aliases`.

### Changed

- **Version bumped** to `0.1.104`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.103] - 2026-12-07

Incremental improvement release on top of v0.1.102. **Backward compatible:** all
v0.1.0–v0.1.102 programs and tests still pass (143/143 tests).

### Added

- **`echo` builtin alias.** maps to `println`. (`warn` alias for `eprintln` also added.)
  New test `126_echo_alias`.

### Changed

- **Version bumped** to `0.1.103`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.102] - 2026-12-07

Incremental improvement release on top of v0.1.101. **Backward compatible:** all
v0.1.0–v0.1.101 programs and tests still pass (142/142 tests).

### Added

- **`panic(msg)` builtin.** raises a catchable runtime error. New test `125_panic`.

### Changed

- **Version bumped** to `0.1.102`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.101] - 2026-12-07

Incremental improvement release on top of v0.1.100. **Backward compatible:** all
v0.1.0–v0.1.100 programs and tests still pass (141/141 tests).

### Added

- **`contains_key` builtin alias.** maps to `has_key`. New test `124_contains_key`.

### Changed

- **Version bumped** to `0.1.101`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.100] - 2026-12-07

Incremental improvement release on top of v0.1.99. **Backward compatible:** all
v0.1.0–v0.1.99 programs and tests still pass (140/140 tests).

### Added

- **`is_positive`/`is_negative`/`is_zero` builtins.** for int/float. New test `123_num_sign`.

### Changed

- **Version bumped** to `0.1.100`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.99] - 2026-12-07

Incremental improvement release on top of v0.1.98. **Backward compatible:** all
v0.1.0–v0.1.98 programs and tests still pass (139/139 tests).

### Added

- **`puts` builtin alias.** maps to `println`. New test `122_puts_alias`.

### Changed

- **Version bumped** to `0.1.99`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.98] - 2026-12-07

Incremental improvement release on top of v0.1.97. **Backward compatible:** all
v0.1.0–v0.1.97 programs and tests still pass (138/138 tests).

### Added

- **`size(x)` builtin alias.** maps to `len`. New test `121_size_alias`.

### Changed

- **Version bumped** to `0.1.98`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.97] - 2026-12-07

Incremental improvement release on top of v0.1.96. **Backward compatible:** all
v0.1.0–v0.1.96 programs and tests still pass (137/137 tests).

### Added

- **`head(x)` builtin alias.** maps to `first`. New test `120_head_alias`.

### Changed

- **Version bumped** to `0.1.97`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.96] - 2026-12-07

Incremental improvement release on top of v0.1.95. **Backward compatible:** all
v0.1.0–v0.1.95 programs and tests still pass (136/136 tests).

### Added

- **`empty(x)` builtin alias.** maps to `is_empty`. New test `119_empty_alias`.

### Changed

- **Version bumped** to `0.1.96`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.95] - 2026-12-07

Incremental improvement release on top of v0.1.94. **Backward compatible:** all
v0.1.0–v0.1.94 programs and tests still pass (135/135 tests).

### Added

- **`swapcase(s)`.** swaps letter case. New test `118_swapcase`.

### Changed

- **Version bumped** to `0.1.95`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.94] - 2026-12-07

Incremental improvement release on top of v0.1.93. **Backward compatible:** all
v0.1.0–v0.1.93 programs and tests still pass (134/134 tests).

### Added

- **`last_index_of`.** for strings and arrays; returns last index or -1.
  New test `117_last_index_of`.

### Changed

- **Version bumped** to `0.1.94`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.93] - 2026-12-07

Incremental improvement release on top of v0.1.92. **Backward compatible:** all
v0.1.0–v0.1.92 programs and tests still pass (133/133 tests).

### Added

- **`ascii(s)` builtin alias.** maps to `ord`. New test `116_ascii_alias`.

### Changed

- **Version bumped** to `0.1.93`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.92] - 2026-12-07

Incremental improvement release on top of v0.1.91. **Backward compatible:** all
v0.1.0–v0.1.91 programs and tests still pass (132/132 tests).

### Added

- **`is_numeric(s)`.** true if string is non-empty and all digits. New test `115_is_numeric`.

### Changed

- **Version bumped** to `0.1.92`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.91] - 2026-12-07

Incremental improvement release on top of v0.1.90. **Backward compatible:** all
v0.1.0–v0.1.90 programs and tests still pass (131/131 tests).

### Added

- **`str(x)` builtin alias.** maps to `to_string`. New test `114_str_alias`.

### Changed

- **Version bumped** to `0.1.91`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.90] - 2026-12-07

Incremental improvement release on top of v0.1.89. **Backward compatible:** all
v0.1.0–v0.1.89 programs and tests still pass (130/130 tests).

### Added

- **`contains` for arrays.** `contains([1,2,3],2)` works like string contains;
  array `index_of` was already supported. New test `113_contains_array`.

### Changed

- **Version bumped** to `0.1.90`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.89] - 2026-12-07

Incremental improvement release on top of v0.1.88. **Backward compatible:** all
v0.1.0–v0.1.88 programs and tests still pass (129/129 tests).

### Added

- **`ltrim`/`rtrim` builtin aliases.** map to `trim_left`/`trim_right`.
  New test `112_trim_aliases`.

### Changed

- **Version bumped** to `0.1.89`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.88] - 2026-12-07

Incremental improvement release on top of v0.1.87. **Backward compatible:** all
v0.1.0–v0.1.87 programs and tests still pass (128/128 tests).

### Added

- **`count` for strings.** `count(haystack, needle)` counts non-overlapping
  substring occurrences; array behavior unchanged. New test `111_count_string`.

### Changed

- **Version bumped** to `0.1.88`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.87] - 2026-12-07

Incremental improvement release on top of v0.1.86. **Backward compatible:** all
v0.1.0–v0.1.86 programs and tests still pass (127/127 tests).

### Added

- **`chars(s)`.** splits a string into an array of 1-char strings. New test `110_chars`.

### Changed

- **Version bumped** to `0.1.87`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.86] - 2026-12-07

Incremental improvement release on top of v0.1.85. **Backward compatible:** all
v0.1.0–v0.1.85 programs and tests still pass (126/126 tests).

### Added

- **`is_upper`/`is_lower` builtins.** string case checks (all letters must be
  upper/lower; must contain at least one letter; empty -> false). New test `109_case_class`.

### Changed

- **Version bumped** to `0.1.86`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.85] - 2026-12-07

Incremental improvement release on top of v0.1.84. **Backward compatible:** all
v0.1.0–v0.1.84 programs and tests still pass (125/125 tests).

### Added

- **`is_alpha`/`is_digit`/`is_space`/`is_alnum` builtins.** string char-class
  checks (all chars must match; empty string -> false). New test `108_char_class`.

### Changed

- **Version bumped** to `0.1.85`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.84] - 2026-12-07

Incremental improvement release on top of v0.1.83. **Backward compatible:** all
v0.1.0–v0.1.83 programs and tests still pass (124/124 tests).

### Added

- **`hex`/`bin`/`oct`/`unhex` builtin aliases.** map to `to_hex`/`to_bin`/`to_oct`/`from_hex`.
  New test `107_hex_aliases`.

### Changed

- **Version bumped** to `0.1.84`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.83] - 2026-12-07

Incremental improvement release on top of v0.1.82. **Backward compatible:** all
v0.1.0–v0.1.82 programs and tests still pass (123/123 tests).

### Added

- **`getenv(name)`.** returns env var as string, or `nil` if missing. New test `106_getenv`.

### Changed

- **Version bumped** to `0.1.83`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.82] - 2026-12-07

Incremental improvement release on top of v0.1.81. **Backward compatible:** all
v0.1.0–v0.1.81 programs and tests still pass (122/122 tests).

### Added

- **Shebang `#!` line.** `#!...` at file start is ignored as a comment line.
  New test `105_shebang`.

### Changed

- **Version bumped** to `0.1.82`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.81] - 2026-12-07

Incremental improvement release on top of v0.1.80. **Backward compatible:** all
v0.1.0–v0.1.80 programs and tests still pass (121/121 tests).

### Added

- **`__STDC__`.** predefined integer constant `1` (lexer). New test `104_stdc`.

### Changed

- **Version bumped** to `0.1.81`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.80] - 2026-12-07

Incremental improvement release on top of v0.1.79. **Backward compatible:** all
v0.1.0–v0.1.79 programs and tests still pass (120/120 tests).

### Added

- **Unary plus `+expr`.** C-like no-op unary plus. New test `103_unary_plus`.

### Changed

- **Version bumped** to `0.1.80`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.79] - 2026-12-07

Incremental improvement release on top of v0.1.78. **Backward compatible:** all
v0.1.0–v0.1.78 programs and tests still pass (119/119 tests).

### Added

- **Digit separator `_` in numeric literals.** `1_000`, `0xFF_FF`, `0b1010_1010`,
  `0o7_7`, `3.14_15` (between digits). New test `102_digit_sep`.

### Changed

- **Version bumped** to `0.1.79`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.78] - 2026-12-07

Incremental improvement release on top of v0.1.77. **Backward compatible:** all
v0.1.0–v0.1.77 programs and tests still pass (118/118 tests).

### Added

- **`__COUNTER__`.** predefined integer constant expanding to 0,1,2,... per use
  (resets per parse). New test `101_counter`.

### Changed

- **Version bumped** to `0.1.78`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.77] - 2026-12-07

Incremental improvement release on top of v0.1.76. **Backward compatible:** all
v0.1.0–v0.1.76 programs and tests still pass (117/117 tests).

### Added

- **Trailing comma in enum members.** `enum C { A, B, }` now accepted.
  New test `100_trailing_comma_enum`.

### Changed

- **Version bumped** to `0.1.77`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.76] - 2026-12-07

Incremental improvement release on top of v0.1.75. **Backward compatible:** all
v0.1.0–v0.1.75 programs and tests still pass (116/116 tests).

### Added

- **Trailing comma in function params and call args.** `f(int a, int b,)` and
  `f(1,2,)` now accepted. New test `99_trailing_comma_call`.

### Changed

- **Version bumped** to `0.1.76`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.75] - 2026-12-07

Incremental improvement release on top of v0.1.74. **Backward compatible:** all
v0.1.0–v0.1.74 programs and tests still pass (115/115 tests).

### Added

- **Trailing comma in array literals.** `[1, 2, 3,]` now accepted.
  New test `98_trailing_comma`.

### Changed

- **Version bumped** to `0.1.75`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.74] - 2026-12-07

Incremental improvement release on top of v0.1.73. **Backward compatible:** all
v0.1.0–v0.1.73 programs and tests still pass (114/114 tests).

### Added

- **C iso646 `not_eq`.** maps to `!=`. New test `97_not_eq`.

### Changed

- **Version bumped** to `0.1.74`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.73] - 2026-12-07

Incremental improvement release on top of v0.1.72. **Backward compatible:** all
v0.1.0–v0.1.72 programs and tests still pass (113/113 tests).

### Added

- **C iso646 keyword aliases `and`/`or`/`not`.** map to `&&`/`||`/`!`.
  New test `96_iso646`.

### Changed

- **Version bumped** to `0.1.73`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.72] - 2026-12-07

Incremental improvement release on top of v0.1.71. **Backward compatible:** all
v0.1.0–v0.1.71 programs and tests still pass (112/112 tests).

### Added

- **`__ALPHA__`.** predefined integer constant `1` (lexer). New test `95_alpha_macro`.

### Changed

- **Version bumped** to `0.1.72`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.71] - 2026-12-07

Incremental improvement release on top of v0.1.70. **Backward compatible:** all
v0.1.0–v0.1.70 programs and tests still pass (111/111 tests).

### Added

- **`__FUNCTION__` / `__PRETTY_FUNCTION__`.** GCC-compat aliases for `__func__`
  (function-scope const string). New test `94_func_aliases`.

### Changed

- **Version bumped** to `0.1.71`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.70] - 2026-12-07

Incremental improvement release on top of v0.1.69. **Backward compatible:** all
v0.1.0–v0.1.69 programs and tests still pass (110/110 tests).

### Added

- **C `__FILE__`.** predefined string constant expanding to source filename
  (lexer; filename plumbed through parser). New test `93_file`.

### Changed

- **Version bumped** to `0.1.70`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.69] - 2026-12-07

Incremental improvement release on top of v0.1.68. **Backward compatible:** all
v0.1.0–v0.1.68 programs and tests still pass (109/109 tests).

### Added

- **C99 `restrict`.** accepted no-op qualifier/specifier; `restrict int x=...;`.
  `TK_KW_RESTRICT`. New test `92_restrict`.

### Changed

- **Version bumped** to `0.1.69`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.68] - 2026-12-07

Incremental improvement release on top of v0.1.67. **Backward compatible:** all
v0.1.0–v0.1.67 programs and tests still pass (108/108 tests).

### Added

- **C `short` / `signed` / `unsigned` type keywords.** single-word aliases to
  `int` (Alpha has one int type; no `unsigned int` two-word form).
  New test `91_int_aliases`.

### Changed

- **Version bumped** to `0.1.68`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.67] - 2026-12-07

Incremental improvement release on top of v0.1.66. **Backward compatible:** all
v0.1.0–v0.1.66 programs and tests still pass (107/107 tests).

### Added

- **C `double` / `long` type keywords.** `double` aliases to `float` (Alpha
  float is C double); `long` aliases to `int` (Alpha int is long long).
  Single-word aliases. New test `90_double_long`.

### Changed

- **Version bumped** to `0.1.67`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.66] - 2026-12-07

Incremental improvement release on top of v0.1.65. **Backward compatible:** all
v0.1.0–v0.1.65 programs and tests still pass (106/106 tests).

### Added

- **C `char` type keyword.** alias to `int` in Alpha (no distinct char type;
  `sizeof(char)` follows int). `TK_KW_CHAR`. New test `89_char`.

### Changed

- **Version bumped** to `0.1.66`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.65] - 2026-12-07

Incremental improvement release on top of v0.1.64. **Backward compatible:** all
v0.1.0–v0.1.64 programs and tests still pass (105/105 tests).

### Added

- **C11 `_Static_assert` / `static_assert`.** `_Static_assert(cond, "msg");`
  (runtime-checked in this interpreter); optional message. `TK_KW_STATIC_ASSERT`,
  `STMT_STATIC_ASSERT`. New test `88_static_assert`.

### Changed

- **Version bumped** to `0.1.65`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.64] - 2026-12-07

Incremental improvement release on top of v0.1.63. **Backward compatible:** all
v0.1.0–v0.1.63 programs and tests still pass (104/104 tests).

### Added

- **Octal integer literals `0o`/`0O`.** e.g. `0o77`→63, `0O10`→8; supports
  `u`/`l`/`ll` suffixes; previously a lex error. New test `87_octal_literal`.

### Changed

- **Version bumped** to `0.1.64`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.63] - 2026-12-07

Incremental improvement release on top of v0.1.62. **Backward compatible:** all
v0.1.0–v0.1.62 programs and tests still pass (103/103 tests).

### Added

- **C `__LINE__`.** predefined integer constant expanding to current source line
  number (lexer token). New test `86_line`.

### Changed

- **Version bumped** to `0.1.63`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.62] - 2026-12-07

Incremental improvement release on top of v0.1.61. **Backward compatible:** all
v0.1.0–v0.1.61 programs and tests still pass (102/102 tests).

### Added

- **C99 `__func__`.** predefined `const string` in function scope holding the
  current function name; `int foo(){ println(__func__); }` prints `foo`.
  New test `85_func`.

### Changed

- **Version bumped** to `0.1.62`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.61] - 2026-12-07

Incremental improvement release on top of v0.1.60. **Backward compatible:** all
v0.1.0–v0.1.60 programs and tests still pass (101/101 tests).

### Added

- **C `auto`.** accepted no-op storage-class annotation; `auto int x=...;`.
  `TK_KW_AUTO`. (C storage-class meaning, not type inference.) New test `84_auto`.

### Changed

- **Version bumped** to `0.1.61`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.60] - 2026-12-07

Incremental improvement release on top of v0.1.59. **Backward compatible:** all
v0.1.0–v0.1.59 programs and tests still pass (100/100 tests).

### Added

- **C `extern`.** accepted no-op storage-class annotation; `extern int x;`/`extern int y=2;`.
  `TK_KW_EXTERN`. New test `83_extern`.

### Changed

- **Version bumped** to `0.1.60`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.59] - 2026-12-07

Incremental improvement release on top of v0.1.58. **Backward compatible:** all
v0.1.0–v0.1.58 programs and tests still pass (99/99 tests).

### Added

- **C `volatile`.** accepted no-op qualifier/storage annotation; `volatile int x=...;`.
  `TK_KW_VOLATILE`. New test `82_volatile`.

### Changed

- **Version bumped** to `0.1.59`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.58] - 2026-12-07

Incremental improvement release on top of v0.1.57. **Backward compatible:** all
v0.1.0–v0.1.57 programs and tests still pass (98/98 tests).

### Added

- **Binary integer literals `0b`/`0B`.** C23/GCC-style; e.g. `0b101`→5,
  `0B1111`→15, supports `u`/`l`/`ll` suffixes; previously a lex error.
  New test `81_binary_literal`.

### Changed

- **Version bumped** to `0.1.58`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.57] - 2026-12-07

Incremental improvement release on top of v0.1.56. **Backward compatible:** all
v0.1.0–v0.1.56 programs and tests still pass (97/97 tests).

### Added

- **C `register`.** accepted no-op storage-class annotation; `register int x=...;`.
  `TK_KW_REGISTER`. New test `80_register`.

### Changed

- **Version bumped** to `0.1.57`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.56] - 2026-12-06

Incremental improvement release on top of v0.1.55. **Backward compatible:** all
v0.1.0–v0.1.55 programs and tests still pass (96/96 tests).

### Added

- **C `static`.** accepted no-op storage-class annotation on vars/functions;
  `static int x=...;`, `static int f(){...}`. `TK_KW_STATIC`. New test `79_static`.

### Changed

- **Version bumped** to `0.1.56`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.55] - 2026-12-06

Incremental improvement release on top of v0.1.54. **Backward compatible:** all
v0.1.0–v0.1.54 programs and tests still pass (95/95 tests).

### Added

- **C11 `_Atomic`.** accepted no-op storage annotation; `_Atomic int x=...;`.
  `TK_KW_ATOMIC`. Single-threaded interpreter. New test `78_atomic`.

### Changed

- **Version bumped** to `0.1.55`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.54] - 2026-12-06

Incremental improvement release on top of v0.1.53. **Backward compatible:** all
v0.1.0–v0.1.53 programs and tests still pass (94/94 tests).

### Added

- **C11 `_Thread_local`.** accepted no-op storage annotation; `_Thread_local int x=...;`.
  `TK_KW_THREAD_LOCAL`. Single-threaded interpreter. New test `77_thread_local`.

### Changed

- **Version bumped** to `0.1.54`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.53] - 2026-12-06

Incremental improvement release on top of v0.1.52. **Backward compatible:** all
v0.1.0–v0.1.52 programs and tests still pass (93/93 tests).

### Added

- **`inline`.** accepted no-op annotation on functions; `inline int f(){...}`.
  `TK_KW_INLINE`. Not enforced. New test `76_inline`.

### Changed

- **Version bumped** to `0.1.53`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.52] - 2026-12-06

Incremental improvement release on top of v0.1.51. **Backward compatible:** all
v0.1.0–v0.1.51 programs and tests still pass (92/92 tests).

### Added

- **`nil`.** alias for `null` keyword (`TK_KW_NULL`); `push(a,nil)`, `x ?? nil`, etc.
  `nil` was previously a plain identifier. New test `75_nil`.

### Changed

- **Version bumped** to `0.1.52`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.51] - 2026-12-06

Incremental improvement release on top of v0.1.50. **Backward compatible:** all
v0.1.0–v0.1.50 programs and tests still pass (91/91 tests).

### Added

- **C11 `_Noreturn`.** accepted no-op annotation on functions; `_Noreturn void f(){...}`.
  `TK_KW_NORETURN`. Not enforced. New test `74_noreturn`.

### Changed

- **Version bumped** to `0.1.51`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.50] - 2026-12-06

Incremental improvement release on top of v0.1.49. **Backward compatible:** all
v0.1.0–v0.1.49 programs and tests still pass (90/90 tests).

### Added

- **C-style `NULL`.** alias for `null` keyword (`TK_KW_NULL`); `array a=[1]; push(a,NULL);`,
  `x ?? NULL`, etc. C11 `NULL` is a macro; Alpha has no preprocessor so it's a
  keyword alias. New test `73_c_null`.

### Changed

- **Version bumped** to `0.1.50`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.49] - 2026-12-06

Incremental improvement release on top of v0.1.48. **Backward compatible:** all
v0.1.0–v0.1.48 programs and tests still pass (89/89 tests).

### Added

- **C11 `_Bool`.** alias for `bool` keyword (same `TK_KW_BOOL`); `_Bool x=true;`,
  `_Bool f(_Bool x){...}`, `sizeof(_Bool)`. New test `72_c11_bool`.

### Changed

- **Version bumped** to `0.1.49`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.48] - 2026-12-06

Incremental improvement release on top of v0.1.47. **Backward compatible:** all
v0.1.0–v0.1.47 programs and tests still pass (88/88 tests).

### Added

- **C11 `_Alignof(type)`.** alignment query; `_Alignof(int)`→8,`float`→8,
  `bool`→1,`string`→8,`array`→8,`void`→1. `TK_KW_ALIGNOF`. `EXPR_ALIGNOF`.
  New test `71_alignof`.

### Changed

- **Version bumped** to `0.1.48`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.47] - 2026-12-06

Incremental improvement release on top of v0.1.46. **Backward compatible:** all
v0.1.0–v0.1.46 programs and tests still pass (87/87 tests).

### Added

- **C11 integer suffixes `u`/`U`, `l`/`L`, `ll`/`LL`.** e.g. `1u`,`2L`,`3ll`,
  `4ULL`,`5Lu`,`0x1FUL`; value unchanged; previously a lex error; decimal+hex.
  New test `70_int_suffix`.

### Changed

- **Version bumped** to `0.1.47`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.46] - 2026-12-06

Incremental improvement release on top of v0.1.45. **Backward compatible:** all
v0.1.0–v0.1.45 programs and tests still pass (86/86 tests).

### Added

- **C-style hexadecimal integer literals `0x`/`0X`.** e.g. `0x1F`, `0Xff`,
  `0xDEADBEEF`; TK_INT; previously a lex error. New test `69_hex_literal`.

### Changed

- **Version bumped** to `0.1.46`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.45] - 2026-12-06

Incremental improvement release on top of v0.1.44. **Backward compatible:** all
v0.1.0–v0.1.44 programs and tests still pass (85/85 tests).

### Added

- **Empty statement `;`.** C-like no-op statement; lone `;`, `;;`, `; stmt`,
  `if(c){;}`, `for(...){;}`. `STMT_EMPTY`. New test `68_empty_statement`.

### Changed

- **Version bumped** to `0.1.45`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.44] - 2026-12-06

Incremental improvement release on top of v0.1.43. **Backward compatible:** all
v0.1.0–v0.1.43 programs and tests still pass (84/84 tests).

### Added

- **`sizeof`.** `sizeof(int)`,`sizeof(float)`,`sizeof(bool)`,`sizeof(string)`,
  `sizeof(array)`,`sizeof(void)`, `sizeof(typedef-name)`. `int` C11 sizes.
  `sizeof`. `EXPR_SIZEOF`. New test `67_sizeof`.

### Changed

- **Version bumped** to `0.1.44`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.43] - 2026-12-06

Incremental improvement release on top of v0.1.42. **Backward compatible:** all
v0.1.0–v0.1.42 programs and tests still pass (83/83 tests).

### Added

- **`typedef type name;`.** type alias; `name` usable as type keyword (also in
  params/returns); C-like. `typedef`. `STMT_TYPEDEF`. New test `66_typedef`.

### Changed

- **Version bumped** to `0.1.43`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.42] - 2026-12-06

Incremental improvement release on top of v0.1.41. **Backward compatible:** all
v0.1.0–v0.1.41 programs and tests still pass (82/82 tests).

### Added

- **`finally`.** optional `try {} catch(e){} finally {}`; `finally` block always
  runs (success, caught, after `catch`, `return`,`break`,`continue`); then
  original signal propagated. keyword `finally`. New test `65_try_finally`.

### Changed

- **Version bumped** to `0.1.42`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.41] - 2026-12-06

Incremental improvement release on top of v0.1.40. **Backward compatible:** all
v0.1.0–v0.1.40 programs and tests still pass (81/81 tests).

### Added

- **`a?.[i].`** optional index; `a` `null` -> `nil`; short-circuit (index not
  evaluated); token `?.`; `EXPR_OPT_INDEX`. (`a?.b` member not added; `.` is
  combined-name for `enum`, not struct field.)
- New test `64_optional_index`.

### Changed

- **Version bumped** to `0.1.41`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.40] - 2026-12-06

Incremental improvement release on top of v0.1.39. **Backward compatible:** all
v0.1.0–v0.1.39 programs and tests still pass (80/80 tests).

### Added

- **`a ??= b`.** null-coalescing assignment; token `??=`; **desugar**
  `a ?? (a = b)` -> RHS evaluated only if `a` is `null`; target assignable.
  (Note: typed scalars can't hold `null`; mainly `array[i] ??= ...`.)
- New test `63_null_coalesce_assign`.

### Changed

- **Version bumped** to `0.1.40`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.39] - 2026-12-06

Incremental improvement release on top of v0.1.38. **Backward compatible:** all
v0.1.0–v0.1.38 programs and tests still pass (79/79 tests).

### Added

- **`a ?? b`.** null-coalescing; short-circuit; only `null`/`nil` triggers
  (`false`,`0`,`""`,`[]` do NOT); token `??`; `OP_NULL_COALESCE`; prec `||`.
  (`coalesce` builtin remains.)
- New test `62_null_coalesce`.
- Silenced `-Wtrigraphs` for `??` token name.

### Changed

- **Version bumped** to `0.1.39`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.38] - 2026-12-06

Incremental improvement release on top of v0.1.37. **Backward compatible:** all
v0.1.0–v0.1.37 programs and tests still pass (78/78 tests).

### Added

- **`Name.MEMBER`.** `.` token (`TK_DOT`); member access `a.b`; `enum` also
  defines namespaced `Name.MEMBER`. (`Color.RED`, `Color.GREEN`; no struct fields.)
- New test `61_enum_namespaced`.

### Changed

- **Version bumped** to `0.1.38`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.37] - 2026-12-06

Incremental improvement release on top of v0.1.36. **Backward compatible:** all
v0.1.0–v0.1.36 programs and tests still pass (77/77 tests).

### Added

- **`enum`.** `enum Name { A, B, C }` defines `const int` members; **auto-
  increment**; **optional `= value`** (incl. negative); C-like `RED`, `ERR`, ...
  keyword `enum`; `STMT_ENUM`. (Note: plain member names, not `Name.MEMBER`.)
- New test `60_enum`.

### Changed

- **Version bumped** to `0.1.37`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.36] - 2026-12-06

Incremental improvement release on top of v0.1.35. **Backward compatible:** all
v0.1.0–v0.1.35 programs and tests still pass (76/76 tests).

### Added

- **Exceptions.** `try { ... } catch (e) { ... }`, `throw expr;`. Nested;
  innermost `catch`; `e` = error message `string`. `catch` name optional.
  `try/catch/throw`. New `STMT_TRY`/`STMT_THROW`. New tests `59_try_catch_throw`,
  `17_uncaught_throw`.
- **`rt_error` refactor.** No longer prints directly; stores message + line and
  `longjmp`s to **innermost** handler on a **`jmp_buf` stack**; **uncaught**
  printed + nonzero at `interp_run`. Backward compatible (all 74 prior tests pass).

### Changed

- **Version bumped** to `0.1.36`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.35] - 2026-12-06

Incremental improvement release on top of v0.1.34. **Backward compatible:** all
v0.1.0–v0.1.34 programs and tests still pass (74/74 tests).

### Added

- **File I/O builtins** (C11 `fopen`, no external lib):
  - **`read_file(path).`** -> `string`, error if cannot open.
  - **`write_file(path, content).`** create/truncate -> `bool`.
  - **`append_file(path, content).`** -> `bool`.
  - **`file_exists(path).`** -> `bool`.
  - **`read_lines(path).`** -> `array` of lines (`\n`, tolerate `\r\n`, no trailing empty).
- New test `58_file_io` + `tests/fixtures/io.txt`.

### Changed

- **Version bumped** to `0.1.35`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.34] - 2026-12-06

Incremental improvement release on top of v0.1.33. **Backward compatible:** all
v0.1.0–v0.1.33 programs and tests still pass (73/73 tests).

### Added

- **`iqr(a).`** interquartile range `Q3 - Q1` (percentile 75/25).
- **`zscore(a).`** array standardized `(x-mean)/stdev` (population); `stdev=0`->zeros.
- **`normalize(a).`** array min-max scaled `(x-min)/(max-min)`; `max==min`->zeros.
- New test `57_iqr_zscore_normalize`.

### Changed

- **Version bumped** to `0.1.34`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.33] - 2026-12-06

Incremental improvement release on top of v0.1.32. **Backward compatible:** all
v0.1.0–v0.1.32 programs and tests still pass (72/72 tests).

### Added

- **`sample_variance(a).`** sample variance (`n-1`, Bessel), `len>=2`.
- **`sample_stdev(a).`** sample standard deviation `sqrt`.
- **`percentile(a, p).`** `p` `0..100`, linear interpolation on sorted data;
  `p=50` ~ `median`.
- New test `56_sample_percentile`.

### Changed

- **Version bumped** to `0.1.33`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.32] - 2026-12-06

Incremental improvement release on top of v0.1.31. **Backward compatible:** all
v0.1.0–v0.1.31 programs and tests still pass (71/71 tests).

### Added

- **`mode(a).`** most frequent element (`==`); ties -> first-occurrence; empty->error.
- New test `55_mode`.

### Changed

- **Version bumped** to `0.1.32`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.31] - 2026-12-06

Incremental improvement release on top of v0.1.30. **Backward compatible:** all
v0.1.0–v0.1.30 programs and tests still pass (70/70 tests).

### Added

- **`variance(a).`** population variance -> `float`, empty->error.
- **`stdev(a).`** population standard deviation `sqrt(variance)`, empty->error.
- New test `54_variance_stdev`.

### Changed

- **Version bumped** to `0.1.31`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.30] - 2026-12-06

Incremental improvement release on top of v0.1.29. **Backward compatible:** all
v0.1.0–v0.1.29 programs and tests still pass (69/69 tests).

### Added

- **`round(x, n).`** `round(x)` plus `round(x, digits)`.
- **`to_fixed(x, n).`** string with `n` decimals (`n>=0`).
- New test `53_round_digits_to_fixed`.

### Changed

- **Version bumped** to `0.1.30`. Docs + changelog updated. (PQC unchanged.)

---

## [0.1.29] - 2026-12-06

Incremental improvement release on top of v0.1.28. **Backward compatible:** all
v0.1.0–v0.1.28 programs and tests still pass (68/68 tests).

### Added

- **`average(a).`** numeric mean -> `float`, empty->error.
- **`median(a).`** sorted middle; even->avg of two middle -> `float`, empty->error.
- New test `52_average_median`.

### Changed

- **Version bumped** to `0.1.29` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.28] - 2026-12-06

Incremental improvement release on top of v0.1.27. **Backward compatible:** all
v0.1.0–v0.1.27 programs and tests still pass (67/67 tests).

### Added

- **`coalesce(...).`** variadic first non-`null`, else `null`.
- **`is_empty(x).`** `""`/`[]`/`null`.
- **`is_blank(s).`** string empty or whitespace-only.
- New test `51_coalesce_is_empty_is_blank`.

### Changed

- **Version bumped** to `0.1.28` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.27] - 2026-12-06

Incremental improvement release on top of v0.1.26. **Backward compatible:** all
v0.1.0–v0.1.26 programs and tests still pass (66/66 tests).

### Added

- **`flatten_deep(a).`** recursive flatten.
- **`clone(a).`** deep copy; arrays recursive; strings immutable; funcs shared.
- **`nth(a, i).`** element or `null`.
- **`get(a, i, default).`** element or `default`.
- New test `50_flatten_deep_clone_nth_get`.

### Changed

- **Version bumped** to `0.1.27` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.26] - 2026-12-06

Incremental improvement release on top of v0.1.25. **Backward compatible:** all
v0.1.0–v0.1.25 programs and tests still pass (65/65 tests).

### Added

- **`to_json_object(pairs).`** `[[key,value],...]`->JSON object string; key
  string/int/bool.
- **`lookup(a, key).`** value from `[key,value]`, else `null`.
- **`has_key(a, key).`**
- **`keys(a)`, `values(a).`** for `[key,value]` arrays.
- New test `49_object_helpers`.

### Changed

- **Version bumped** to `0.1.26` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.25] - 2026-12-06

Incremental improvement release on top of v0.1.24. **Backward compatible:** all
v0.1.0–v0.1.24 programs and tests still pass (64/64 tests).

### Added

- **`from_json` JSON object.** `{"k":v,...}` -> `[[key, value], ...]` (no map
  type); nesting; order; `{}`->`[]`. New test `48_from_json_object`.

### Changed

- **Version bumped** to `0.1.25` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.24] - 2026-12-06

Incremental improvement release on top of v0.1.23. **Backward compatible:** all
v0.1.0–v0.1.23 programs and tests still pass (63/63 tests).

### Added

- **`from_json(s).`** JSON parser (C11, no external lib): `null`,`bool`,`int`,
  `float`, `string` (escapes incl `\uXXXX`->UTF-8), `array`; whitespace;
  invalid->error; objects not supported; `from_json(to_json(x))` round-trips.
- New tests `47_from_json`, `16_json_invalid`.

### Changed

- **Version bumped** to `0.1.24` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.23] - 2026-12-06

Incremental improvement release on top of v0.1.22. **Backward compatible:** all
v0.1.0–v0.1.22 programs and tests still pass (61/61 tests).

### Added

- **`to_base(n, base).`** base `2..36`, `0-9a-z`, `-`. 
- **`from_base(s, base).`** base `2..36`, optional `+/-`, invalid rejected.
- **`to_json(v).`** JSON: `null`,`bool`,`int`,`float`, escaped `string`,
  `array`; `func`->`null`; no `inf`/`nan`.
- New test `46_to_base_to_json`.

### Changed

- **Version bumped** to `0.1.23` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.22] - 2026-12-06

Incremental improvement release on top of v0.1.21. **Backward compatible:** all
v0.1.0–v0.1.21 programs and tests still pass (60/60 tests).

### Added

- **`title(s).`** capitalize each word, lower rest; `at_start` after whitespace.
- **`to_hex(n)`, `to_bin(n)`, `to_oct(n).`** int->string; lowercase; no `0x`;
  `-` for negatives.
- **`from_hex(s).`** hex->int; optional `+/-`, optional `0x`, invalid rejected.
- New test `45_title_bases`.

### Changed

- **Version bumped** to `0.1.22` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated. (PQC direction unchanged.)

---

## [0.1.21] - 2026-12-06

Incremental improvement release on top of v0.1.20. **Backward compatible:** all
v0.1.0–v0.1.20 programs and tests still pass (59/59 tests).

### Added

- **`lines(s).`** split `\n`, tolerate `\r\n`, no trailing empty; empty->`[]`.
- **`words(s).`** split on runs of whitespace; empty->`[]`.
- **`split_once(s, sep).`** `[before, after]` at first `sep`, else `[s]`.
- **`replace_once(s, from, to).`** replace first only; `from` non-empty.
- New test `44_lines_words_split_replace_once`.

### Changed

- **Version bumped** to `0.1.21` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

### Fixed

- Silenced `-Wstringop-overflow` in `replace_once`; corrected `lines` trailing
  empty-line handling. (PQC direction unchanged.)

---

## [0.1.20] - 2026-12-06

Incremental improvement release on top of v0.1.19. **Backward compatible:** all
v0.1.0–v0.1.19 programs and tests still pass (58/58 tests).

### Added

- **`replace` on arrays.** `replace(a, old, new)` replaces **all** `==`
  occurrences; new array; `replace(string,...)` unchanged.
- **`set(a, i, v).`** mutating `a[i]=v`; bounds-checked.
- **`remove_value(a, v).`** remove first `==`; returns `bool`.
- New test `43_replace_set_remove_value`.
- (PQC direction unchanged; no crypto added.)

### Changed

- **Version bumped** to `0.1.20` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.19] - 2026-12-06

Incremental improvement release on top of v0.1.18. **Backward compatible:** all
v0.1.0–v0.1.18 programs and tests still pass (57/57 tests).

### Added

- **`compact(a).`** drop `null`/`nil`.
- **`cartesian(a, b).`** all `[x, y]` pairs; new arrays.
- **`transpose(a).`** transpose array-of-arrays; *ragged* padded with `null`.
- **`update(a, i, f).`** mutating `a[i] = f(a[i])`; bounds-checked.
- New test `42_compact_cartesian_transpose_update`.

### Changed

- **Version bumped** to `0.1.19` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.
- **Security note (user requirement):** no encryption in this subset; **if
  security/encryption is added, use Post-Quantum Cryptography (PQC)**:
  **FIPS 203 ML-KEM** (key encapsulation; replaces ECDH/RSA KEM), **FIPS 204
  ML-DSA** (digital signatures; replaces ECDSA/EdDSA), **FIPS 205 SLH-DSA**
  (hash-based signatures). Recorded in `ASSUMPTIONS.md`.

---

## [0.1.18] - 2026-12-06

Incremental improvement release on top of v0.1.17. **Backward compatible:** all
v0.1.0–v0.1.17 programs and tests still pass (56/56 tests).

### Added

- **`rotate(a, n).`** rotate left `n mod len`; new array.
- **`swap(a, i, j).`** mutating swap; bounds-checked.
- **`interleave(a, b).`** alternate then append remainder; new array.
- **`window(a, size).`** sliding window; `size>0`; new arrays.
- New test `41_rotate_swap_interleave_window`.

### Changed

- **Version bumped** to `0.1.18` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.17] - 2026-12-06

Incremental improvement release on top of v0.1.16. **Backward compatible:** all
v0.1.0–v0.1.16 programs and tests still pass (55/55 tests).

### Added

- **`group_by(a, keyfunc).`** `[[key, [elems...]], ...]`, first-occurrence
  order; key numeric or string.
- **`count_by(a, keyfunc).`** `[[key, count], ...]`.
- **`pairwise(a).`** `[[a0,a1],[a1,a2],...]`.
- **`scan(a, f, init).`** running reduce; output `[init, acc1, ...]`.
- New test `40_group_by_count_by_pairwise_scan`.

### Changed

- **Version bumped** to `0.1.17` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.16] - 2026-12-06

Incremental improvement release on top of v0.1.15. **Backward compatible:** all
v0.1.0–v0.1.15 programs and tests still pass (54/54 tests).

### Added

- **`take_while(a, pred).`** take elements while `pred` true; stop at first false.
- **`drop_while(a, pred).`** drop while `pred` true; rest after first false.
- **`min_by(a, keyfunc).`** element with min numeric `keyfunc`; error if empty.
- **`max_by(a, keyfunc).`** element with max numeric `keyfunc`; error if empty.
- New test `39_take_drop_while_min_max_by`.

### Changed

- **Version bumped** to `0.1.16` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

### Fixed

- Removed unused temporaries in `min_by`/`max_by`.

---

## [0.1.15] - 2026-12-06

Incremental improvement release on top of v0.1.14. **Backward compatible:** all
v0.1.0–v0.1.14 programs and tests still pass (53/53 tests).

### Added

- **`reject(a, pred).`** inverse of `filter`.
- **`partition(a, pred).`** `[matching, non_matching]`.
- **`flat_map(a, f).`** `map` then one-level `flatten`; `f` may return scalar
  or array.
- **`sort_by(a, keyfunc).`** order by `keyfunc(elem)`; keys all numbers or all
  strings; **stable**; new array.
- New test `38_reject_partition_flatmap_sortby`.

### Changed

- **Version bumped** to `0.1.15` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.14] - 2026-12-06

Incremental improvement release on top of v0.1.13. **Backward compatible:** all
v0.1.0–v0.1.13 programs and tests still pass (52/52 tests).

### Added

- **`find(a, pred).`** first element `pred(elem)->true`, else `null`.
- **`find_index(a, pred).`** first matching index, else `-1`.
- **`any(a, pred).`** any (empty -> `false`).
- **`all(a, pred).`** all (empty -> `true`).
- **`identity(x).`**
- New test `37_predicate_helpers`.

### Changed

- **Version bumped** to `0.1.14` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.13] - 2026-12-06

Incremental improvement release on top of v0.1.12. **Backward compatible:** all
v0.1.0–v0.1.12 programs and tests still pass (51/51 tests).

### Added

- **Higher-order functions** (functions are first-class values; no closures
  needed to pass named funcs/builtins):
  - **`map(a, f).`** `f(elem) -> v`, new array.
  - **`filter(a, pred).`** `pred(elem) -> bool`, new array.
  - **`reduce(a, f, init).`** `acc = f(acc, elem)`.
  - **`apply(f, args_array).`** call `f` with args from array.
- New test `36_higher_order`.

### Changed

- **Version bumped** to `0.1.13` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.12] - 2026-12-06

Incremental improvement release on top of v0.1.11. **Backward compatible:** all
v0.1.0–v0.1.11 programs and tests still pass (50/50 tests).

### Added

- **`zip(a, b).`** array `[a[i], b[i]]`, `min(len)`; new arrays.
- **`enumerate(a).`** array `[index, value]`.
- **`frequencies(a).`** array `[value, count]`, first-occurrence order, `==`.
- New test `35_zip_enumerate_frequencies`.

### Changed

- **Version bumped** to `0.1.12` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.11] - 2026-12-06

Incremental improvement release on top of v0.1.10. **Backward compatible:** all
v0.1.0–v0.1.10 programs and tests still pass (49/49 tests).

### Added

- **`take(a, n)`.** first `n` (clamped `[0,len]`); new array.
- **`drop(a, n)`.** skip `n`; new array.
- **`shuffle(a)`.** shuffled **copy** (Fisher–Yates + `rand`); original
  unchanged; deterministic after `srand`.
- **`pick(a)`.** random element; error if empty.
- **`chunk(a, size)`.** split into sub-arrays of `size` (`size>0`, last smaller);
  new arrays; empty -> `[]`.
- New tests `33_take_drop_chunk`, `34_shuffle_pick`.

### Changed

- **Version bumped** to `0.1.11` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.10] - 2026-12-06

Incremental improvement release on top of v0.1.9. **Backward compatible:** all
v0.1.0–v0.1.9 programs and tests still pass (47/47 tests).

### Added

- **`min` / `max` variadic.** accept `n >= 1` numeric args (2-arg still works);
  `int` if all `int`, else `float`.
- **`rand()`.** `float` in `[0, 1)`.
- **`rand_int(lo, hi)`.** `int` in `[lo, hi)`; error if `lo >= hi`.
- **`srand(seed)`.** seed the C PRNG (`int`); deterministic reset
  (`srand(k); x=rand(); srand(k); y=rand(); x==y`).
- New test `32_minmax_rand`.

### Changed

- **Version bumped** to `0.1.10` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.9] - 2026-12-06

Incremental improvement release on top of v0.1.8. **Backward compatible:** all
v0.1.0–v0.1.8 programs and tests still pass (46/46 tests).

### Added

- **`format(fmt, ...)`.** `printf`-style subset: `%s`, `%d`, `%i`, `%f`, `%g`,
  `%c`, `%%`. No width/precision. `%d` truncates floats; `%s` uses rendering;
  `%c` takes int or non-empty string first byte. Too few args = error; unknown
  conversion = error.
- **`is_even(n)`, `is_odd(n)`.** `int`.
- **`trunc(x)`.** drop fractional part -> `float`.
- New tests `30_format`, `31_even_odd_trunc`.

### Changed

- **Version bumped** to `0.1.9` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.8] - 2026-12-06

Incremental improvement release on top of v0.1.7. **Backward compatible:** all
v0.1.0–v0.1.7 programs and tests still pass (44/44 tests).

### Added

- **`range` overloads.** `range(n)`, `range(start, end)`,
  `range(start, end, step)`. `step != 0`; `step` sign picks direction; empty if
  range can't advance; `int`. `range(n)` still `[0..n-1]`.
- **`sign(x)`.** `-1` / `0` / `1`.
- **`gcd(a, b)`, `lcm(a, b)`.** `int`, non-negative result, `gcd(0,0)=0`,
  `lcm(0,x)=0`.
- **`capitalize(s)`.** first char upper + rest lower.
- New tests `28_range`, `29_sign_gcd_capitalize`.

### Changed

- **Version bumped** to `0.1.8` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

### Fixed

- Silenced a `-Wmisleading-indentation` warning in `gcd`.

---

## [0.1.7] - 2026-12-06

Incremental improvement release on top of v0.1.6. **Backward compatible:** all
v0.1.0–v0.1.6 programs and tests still pass (42/42 tests).

### Added

- **`trim_left`, `trim_right`.** strip leading / trailing whitespace.
- **Type predicates**: `is_int`, `is_float`, `is_bool`, `is_string`,
  `is_array`, `is_func`. (`is_null` exists since v0.1.3.)
- **`count(a, v)`.** number of array elements equal to `v`.
- **`unique(a)`.** new array, first-occurrence order, `==` equality.
- **`product(a)`.** numeric product; `int` if all `int`, `float` if any `float`,
  `1` for empty, runtime error on non-number.
- New tests `26_trim_types`, `27_count_unique_product`.
- Internal builtin id `B_COUNT_ELEM` (avoids clash with the `B_COUNT` sentinel).

### Changed

- **Version bumped** to `0.1.7` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.6] - 2026-12-06

Incremental improvement release on top of v0.1.5. **Backward compatible:** all
v0.1.0–v0.1.5 programs and tests still pass (40/40 tests).

### Added

- **`slice` on strings.** `slice(s, start, end)` byte-wise `[start, end)`,
  clamped; `slice(string|array, ...)`. (`substring(s, start, len)` unchanged.)
- **`ord(s)`** -> byte value of first character (error if empty).
- **`chr(n)`** -> 1-char string for byte `n` in `1..255` (`0` rejected to keep
  C-strings safe).
- **`pad_left(s, width, pad)`, `pad_right(s, width, pad)`.** pad string tiled
  to reach `width`; no-op if `width <= len(s)`; `pad` non-empty.
- **`flatten(a)`.** one-level flatten of nested arrays into a new array.
- New tests `23_slice_string`, `24_ord_chr_pad`, `25_flatten`.

### Changed

- **Version bumped** to `0.1.6` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.5] - 2026-12-06

Incremental improvement release on top of v0.1.4. **Backward compatible:** all
v0.1.0–v0.1.4 programs and tests still pass (37/37 tests).

### Added

- **Ternary `cond ? a : b`.** Short-circuit; precedence just below `||`,
  above `=`; right-associative; `EXPR_TERNARY`; new token `?`. Works with any
  value types and assignment contexts.
- **`first(a)`** / **`last(a)`.** First/last element of an array (runtime error
  if empty).
- **`insert(a, i, v)`.** Insert `v` at index `i`, shifting right; **mutating**;
  `i` clamped to `[0, len]` (`len` appends); grows the array.
- **`remove(a, i)`.** Remove and return element `i`, shifting left; **mutating**;
  bounds-checked.
- New tests `21_ternary`, `22_array_helpers` (valid), `15_first_empty` (invalid).

### Changed

- **Version bumped** to `0.1.5` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.4] - 2026-12-06

Incremental improvement release on top of v0.1.3. **Backward compatible:** all
v0.1.0–v0.1.3 programs and tests still pass (34/34 tests).

### Added

- **`for`-in over arrays.** `for (name in array) { ... }` or
  `for (type name in array) { ... }`. `name` is a fresh per-iteration binding
  (type checked if a type is given); the iterable expression is evaluated
  **once**; `break`/`continue` work; new keyword `in`. Classic `for` unchanged.
  New `STMT_FOR_IN`. Implemented with parser **backtracking** (lexer+token
  snapshot/restore) to disambiguate from classic `for`.
- **`reverse` on strings.** `reverse("abc")` -> `"cba"` (byte-wise); `reverse`
  on arrays unchanged.
- **`eprint`, `eprintln`.** like `print`/`println` but to **stderr**.
- New tests `19_for_in`, `20_reverse_string`.

### Changed

- **Version bumped** to `0.1.4` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.3] - 2026-12-06

Incremental improvement release on top of v0.1.2. **Backward compatible:** all
v0.1.0–v0.1.2 programs and tests still pass (32/32 tests).

### Added

- **`null` literal.** `null` produces `nil`. `null == null` is `true`;
  `null != x` for non-nil; `type(null)` -> `"nil"`; `to_bool(null)` -> `false`;
  `to_string(null)` -> `"nil"`; `println(null)`; `null` may appear inside arrays
  and in `switch`/`case`. `null` is **not** assignable to `int`, `float`,
  `bool`, `string`, or `array`, and `len(null)` is an error. New keyword `null`.
- **`is_null(x)`** builtin.
- **`concat(a, b)`**, concatenate two arrays into a **new** array (inputs
  unchanged).
- **`sum(a)`**, numeric sum; `int` if all `int`, `float` if any `float`, `0`
  for empty; runtime error on non-number.
- New tests `17_null`, `18_concat_sum` (valid), `14_null_to_int` (invalid).

### Changed

- **Version bumped** to `0.1.3` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

---

## [0.1.2] - 2026-12-06

Incremental improvement release on top of v0.1.1. **Backward compatible:** all
v0.1.0 + v0.1.1 programs and tests still pass (29/29 tests).

### Added

- **`switch` / `case` / `default`.** C-style `switch (expr) { case e: ...;
  default: ...; }`. `case` expressions are evaluated and compared with `==`
  (numeric cross-type, string, bool, structural array). **C-style fallthrough**
  unless `break`. `break` ends only the switch; `continue` targets an enclosing
  loop; `return` works inside. Consecutive `case` labels share a body. At most
  one `default`. New keywords `switch`, `case`, `default`. New token `:`.
- **`index_of` on arrays.** `index_of(array, value)` returns the element index
  or `-1` (existing `index_of(string, sub)` unchanged).
- New tests `15_switch`, `16_compound_once` (valid) and `13_switch_no_case`
  (invalid).

### Changed

- **Compound assignment single evaluation (v0.1.2).** `a[i] op= x` now evaluates
  `a` and `i` **exactly once** (previously read + written, evaluating `a`/`i`
  twice). Removes the v0.1.1 documented edge case.
- **Version bumped** to `0.1.2` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`). Docs + changelog updated.

### Fixed

- Removed leftover dead assignment in switch parsing; no `-Wall` warnings.

---

## [0.1.1] - 2026-12-06

Incremental improvement release on top of v0.1.0. **Backward compatible:** all
v0.1.0 programs and tests still pass (26/26 tests).

### Added

- **`const`** immutable bindings: `const int x = 5;`, `const string s = "a";`,
  `const array a = [1,2];`. Rejects reassignment (`x = ...`, `x += ...`,
  `x++`, `--x`) with a clear runtime error. `const` applies to the binding;
  it is shallow (it does not deeply freeze array *contents*). Inner scopes may
  shadow a `const` name. `const` cannot apply to functions.
- **`do { ... } while (cond);`** loop. Body runs at least once; supports
  `break` and `continue` (condition is still checked after `continue`).
- **New math builtins**: `abs`, `min`, `max`, `clamp`, `sqrt`, `pow`, `floor`,
  `ceil`, `round`.
- **New string builtins**: `starts_with`, `ends_with`, `index_of`, `repeat`.
- **New array builtins**: `reverse`, `slice(a, start, end)`, `includes`,
  `sort` (numbers numeric / strings lexicographic; returns a new array).
- New tests: `11_const`, `12_do_while`, `13_incdec`, `14_builtins_v011`
  (valid) and `11_const_reassign`, `12_const_incdec` (invalid).

### Changed

- **Correct `++` / `--` semantics.** Previously `++`/`--` were desugared to
  `(x = x + 1)`, always yielding the *updated* value and (for index targets)
  potentially evaluating the target expression twice. Now:
  - **prefix** `++x` / `--x` returns the **new** value;
  - **postfix** `x++` / `x--` returns the **old** value;
  - the assignable target (variable or `a[i]`, incl. its index expression) is
    **evaluated exactly once**;
  - works on `int` and `float`; rejected on `const`.
- **Version bumped** to `0.1.1` (`alpha --version`, `CMakeLists.txt`,
  `ALPHA_VERSION`).
- Documentation updated: `LANGUAGE.md`, `README.md`, `ASSUMPTIONS.md`.

### Fixed

- Silenced a `-Wmisleading-indentation` warning in `slice`.
- Removed the previously documented limitation that `++`/`--` produce the
  updated value and that compound/index targets may be evaluated more than once
  (for `++`/`--`; see `ASSUMPTIONS.md` for remaining compound-assignment note).

---

## [0.1.0] - 2026-12-06

Initial working prototype.

### Added

- **C-like syntax**; core implementation in **C11**.
- **Lexer**: keywords, identifiers, `int`/`float` integer & float literals
  (incl. exponent), immutable strings with escapes (`\n \t \r \0 \\ \" \' \a \b
  \f \v \xHH`), `//` and `/* */` comments, punctuation, operator tokens;
  precise line/column error reporting.
- **AST**: full expression/statement node set for the implemented subset.
- **Recursive-descent parser** with precedence climbing.
- **Tree-walking interpreter**:
  - types `int`, `float`, `bool`, `string`, `array`, `void` (`nil` internal);
  - C-style declarations `int x = 5;`, `float`, `bool`, `string`, `array`;
  - shallow **runtime type checking** (incl. `int`->`float` widening);
  - operators `+ - * / %`, `== != < <= > >=`, `&& || !` (short-circuit),
    `= += -= *= /= %=`, `++ --`, unary `-`, string `+` concat;
  - `if/else`, `while`, `for`, `break`, `continue`;
  - functions `int f(int a){...}`, recursion, mutual recursion, **hoisting**,
    globals + params scoping, no closures, `void`;
  - **block-scoped environments** with shadowing;
  - **arrays**: literal, indexing read/write, nesting, mixed elements,
    `push`/`pop`, reference semantics, bounds checking, structural equality;
  - **safe semantics**: no manual memory, no `null`, no undefined behavior;
    runtime errors (division by zero, OOB, type mismatch, undefined name,
    wrong arity, missing return, `break`/`continue` outside loop, `return`
    outside function) with line numbers, stderr, nonzero exit;
  - **memory**: single **arena** allocator, freed once at end; no `free`;
  - `int main()` optional; `return N` -> process exit code; top-level code.
- **Built-ins**: `print`, `println`, `len`, `type`, `to_string`, `to_int`,
  `to_float`, `to_bool`, `push`, `pop`, `range`, `substring`, `contains`,
  `split`, `join`, `trim`, `upper`, `lower`, `replace`, `assert`, `assert_eq`,
  `read_line`, `args`, `exit`.
- **CLI**: `alpha file.alpha [args...]`, `--version`, `--help`.
- **Build**: `CMakeLists.txt` (+ CTest), classic `Makefile`, `build.bat`,
  `build.sh`; no external dependencies; C11.
- **Tests**: golden-output suite `tests/valid` + `tests/invalid`, runners
  `tests/run_tests.ps1` and `tests/run_tests.sh`. **20/20 passing.**
- **Docs**: `README.md`, `LANGUAGE.md`, `ASSUMPTIONS.md`.
- **Examples**: `hello`, `main`, `fizzbuzz`, `factorial`, `arrays`, `strings`,
  `loops`, `args`.
