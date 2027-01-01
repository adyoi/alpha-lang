# Full audit, Alpha-Language (v0.1.245)

Audit date: 2026-12-31. Scope: **every file** (docs, build, src, tests,
examples, libs, apps, benchmarks). Findings verified by execution, not just
reading.

---

## 1. Summary

Alpha is a small C-like language with a tree-walking interpreter in
**C11** (~9,700 lines), plus three alternate execution paths: a bytecode VM
(`--vm`), an AOT C emitter (`--aot-c`), and a JIT scaffold (`--jit`, inert).
Active version **0.1.245** (246 releases in CHANGELOG, all on 2026-12-09).
The project was **not a git repo** (`.gitignore` present but aspirational).

Overall health: **healthy**. The CMake build and the full gcc command in the
README succeed; **272/272 tests pass**; 8/8 examples run; every CLI path
(interpreter, VM, AOT+gcc, disasm, verify, check, `-e`, REPL, jit) smoke-tests
OK. The problems found are *stale artifacts* (build scripts, 2 old Alpha
files, document mojibake) and code *debt* (monolith switch, VM/interp
semantic duplication), not functional bugs in the main paths.

---

## 2. Architecture & Pipeline

```
source.alpha
  → lexer.c   (tokenizer, 807 lines; ~70 C-style alias keywords, ${} interpolation,
              raw strings, char literals, hex/bin/oct, digit separators, __COUNTER__ etc.)
  → parser.c  (recursive descent, 1,249 lines; setjmp errors; precedence table;
              backtracking for for-in & destructuring; global typedef registry)
  → ast.h     (tagged-union AST; Expr/Stmt/Program; TYPE_INFER/TYPE_ANY)
  ├── interp.c (4,324 lines), tree-walking: Env linked-list, 182 builtins
  │     (238 names), arena allocator, try/catch via jmp stack, import loader,
  │     hoisting, main() auto-call → exit code
  ├── compiler_bc.c (806) → bytecode.c (191; chunk + const pool + disasm)
  │     → ir.c (650; 8-pass chunk-backed optimizer, length-preserving NOP)
  │     → vm.c (1,552; stack VM, 47 opcodes, 83 native builtins, quickening)
  │     → aot.c (147; emits C containing bytecode + a mini-VM loop, NOT native codegen)
  │     → jit.c (3 lines; stub, jit_available()=0 → --jit ≡ --vm)
  └── main.c (242; CLI: 10 modes, whole-program VM→interp fallback)
```

Value model: tagged struct (`value.h`); strings = arena-immutable `char*`;
arrays = reference-shared; **no map/dict** (objects = arrays of `[key,value]`
pairs); **no closures** (functions see globals + parameters); memory = bump
arena, freed once at exit (leak-by-design).

---

## 3. Inventory & Verification

### 3.1 Execution verification (done during the audit)

| Check | Result |
|---|---|
| `build/alpha.exe` vs latest src | up to date (exe 23:01 > src 23:00), `Alpha 0.1.245` |
| Full README gcc command (11 files + `-lm -luser32 -lshell32`) | **exit 0** |
| `build.bat` / `build.sh` / `Makefile` (5 files only) | **link FAIL** (undefined refs: `bc_compile_program`, `ir_*`, `vm_run_chunk`, `jit_available`, `chunk_free`, …) |
| Test suite (`run_tests.ps1`) | **272/272 pass** (251 valid + 21 invalid; 39 `*_vm` tests `--verify`-checked first) |
| 8 example `.alpha` files | all exit 0, correct output |
| `--aot-c` + gcc → run | correct (factorial 0..10) |
| `--vm`, `--jit`, `--disasm`, `--verify`, `--check`, `-e`, `--repl` | all OK (REPL has history/clear) |
| Benchmark (median 3 runs, this machine) | fib: interp 160 ms / vm 71 / aot 54; loop_sum: 293/135/221; strings: 160/135/160; startup 79 ms |

Benchmark note: the VM is consistently ~2× faster than the interpreter. "AOT"
only wins on fib, because AOT output is actually **bytecode plus a mini-VM
switch in C** (not real native code), so loop_sum/strings can be slower than
the VM.

### 3.2 File inventory

- **src/**, 11 `.c` (9,044 lines) + 12 `.h` (672 lines). Largest: `interp.c`
  4,324; `vm.c` 1,552; `parser.c` 1,249; `compiler_bc.c` 806; `lexer.c` 807;
  `ir.c` 650; `aot.c` 147; `jit.c` 3.
- **tests/**, 251 valid + 21 invalid golden pairs, 39 of them VM tests,
  `.ps1` + `.sh` runners, the `io.txt` fixture, `modules/` (import & cycle).
- **examples/** 9 files; **libs/** 10 `.alpha` + README (API contract
  scaffolds); **apps/** 1 (`windows_shell.alpha`); **benchmarks/** 3 + runner
  + README.
- **docs/**, README, LANGUAGE (510 lines), BUILTINS, ASSUMPTIONS, LIBRARIES,
  COMPILER_VM_ROADMAP, CHANGELOG (4,491 lines, 246 releases).
- **build/**, CMake/Ninja artifacts (gitignored).

Documentation accuracy: **BUILTINS.md verified exact** (182 distinct builtins /
238 names including aliases, matching the `BUILTINS[]` table in `interp.c`).

---

## 4. Findings

### A. Broken / stale (fix first)

1. **`build.bat`, `build.sh`, `Makefile` broken.** All three compile only 5 of
   the 11 sources (`main, lexer, parser, interp, arena`) → the link fails
   because `main.c` references VM/IR/AOT/JIT symbols. The README documents the
   correct full gcc command; only CMake and the README work. (Verified: 8
   undefined-symbol link errors.)
2. **`apps/windows_shell.alpha` does not parse.** Added in v0.1.175, the app
   assumes syntax that does not exist: untyped parameters
   (`func join_from(arr, start, sep)` → parse error line 23), `__VERSION__`
   (not in the lexer), and `cwd()` (not a builtin; only the internal helper
   `get_cwd_arena`). No test runs it → a bug latent since birth.
3. **`libs/os/process.alpha` potentially broken**: `os_cwd()` calls `cwd()`
   which is not a builtin → runtime error when called. Not covered by tests
   (only `libs/os/fs.alpha` is, via `232_os_fs_lib`).
4. **CHANGELOG.md mojibake**: 219 of 4,491 lines (old entries, from line 260)
   have UTF-8→CP1252 double-encoding (`â€"`, `Â£?` and similar; 2,791 lines
   are fine). New entries (0.1.239+) are clean. **ASSUMPTIONS.md line 102**
   too (`â€"`).
5. **LANGUAGE.md stale header**: says "v0.1.204 prototype" while the project is
   v0.1.245 (the builtin table is mostly current).
6. **ASSUMPTIONS.md stale**: claims "there is no REPL" (line 144), but
   `--repl` exists and works (interp.c:4247).
7. **Test numbering collides**: `219/220/221` each used twice (e.g.
   `219_ir_optimizer_vm` and `219_strings_vm`); invalid jumps 17 → 48.
   Cosmetic, but confusing.

### B. Code & semantic debt (src)

8. **Monolith switch**: `call_builtin` (interp.c:806–2840, ~2,035 lines, 47%
   of the file) and `vm_builtin` (vm.c:181–1303, 1,124 lines, 73% of the
   file). A function-pointer table would cut this drastically.
9. **interp ↔ VM semantic duplication** (divergence risk): the VM has no
   try/catch/throw (any program using them falls back whole-program); the VM
   **drops `main()`'s exit code**; the VM does not coerce typed for-in
   variables; user functions named `print`/`println` are shadowed by opcodes;
   VM `GET_GLOBAL` before `DEFINE_GLOBAL` errors while the interpreter is
   eager.
10. **`rand()`/`shuffle()`/`pick()` not seeded by default**, deterministic per
    process unless `srand()` is called. (BUILTINS.md only says "C PRNG".)
11. **Self-referential array** (`a[0] = a` via `set_index`) → infinite
    recursion in `value_equals`, `json_to_sb`, `value_to_sb`.
12. **Performance**: `sort`/`sort_by` are insertion sort O(n²); Env lookup is
    a linear strcmp per binding (238 builtin names piled at the head of
    globals → a miss scans all of them); `from_base` has a dead assignment
    (interp.c:1089).
13. **Memory**: the arena is never reset (the REPL grows monotonically);
    StrBuf doubling leaves orphan buffers; **the VM mallocs per-op with no GC**
    (unlike the arena interpreter), leaking until process exit; a VM
    stack-overflow calls `exit(1)` directly, bypassing the fallback design.
14. **Silent static compiler limits**: 64 funcs, 256 locals, 64 loops,
    256 break/continue per loop, 64 switch cases × 16 labels, 256 globals,
    u16 jump offsets **clamped** (a long loop → wrong jump, not an error);
    AOT: `code[] = {}` empty array (GNU extension), dead `G.def`, a float
    index on a string GET_INDEX silently reads index 0, CLI args lost.
15. **`main()` called twice** when the program also calls it explicitly
    (auto-call interp.c:4160 without a guard).
16. **REPL always exits 0** (`repl_exec`'s error return ignored,
    interp.c:4302).
17. **`--jit` dead path**: `jit_available()` hard-0; the "JIT unavailable"
    branch in main.c is empty → `--jit` ≡ `--vm` with no warning. *(Fixed
    v0.1.246: now prints a fallback notice.)*
18. **`--disasm` vs `--verify`**: verify failure = warning + exit 0, while
    `--verify` failure = exit 2. (Correction: `--disasm` actually disassembles
    the **optimized** chunk; `ir_optimize` rewrites the shared Chunk in place.)
    **`--aot-c`**: an `fopen` failure → exit 2 with no message. *(Fixed
    v0.1.246: the message is now printed.)*
19. **`token_kind_name` (lexer.c:714)** incomplete, ~11 kinds fall through to
    `"?"` (`AMP_ASSIGN`, `PIPE_GT`, `DOTDOT`, `ELLIPSIS`, etc.) → unhelpful
    "(found ?)" error messages.
20. **`sizeof`/`_Alignof` report the C host type**, not the Alpha type
    (`sizeof(string)` = `sizeof(char*)` = 8).
21. **Shallow `const`**: elements of a const array are still mutable via
    `set_index` (documented as "shallow", but untested).
22. **Static global `typedef` registry** (parser.c:116–118) never reset between
    `parse_program` calls (leaks across REPL/import sessions; names of 64+
    characters silently truncated; cap 256).
23. **`??=`** desugars to `a ?? (a = b)` → the target is evaluated twice
    (inconsistent with the "target evaluated once" principle of
    `++`/compound assign).
24. **Duplicated patterns in interp.c**: spread expansion ×3, TYPE_INFER switch
    ×2, hoisting pre-pass ×3, the "alloc array + copy" idiom ~30×.
25. No TODO/FIXME in src (grep-verified); hidden debt lives in roadmap
    comments, not code markers.

### C. What is already good (leave alone)

- Substantial golden tests (272) plus a stack-balance verifier for VM tests;
  equivalent PS1 and sh runners.
- Clean, well-commented lexer/parser/arena, with `file:line:col` errors.
- The simple, robust whole-program VM→interpreter fallback design.
- The length-preserving (NOP padding) IR optimizer plus `ir_verify`: a good
  idea, tidily implemented.
- Extraordinary CHANGELOG discipline (246 releases, all backward-compatible,
  recording the test count per release).
- BUILTINS.md and LANGUAGE.md accurate against the code (except the version
  header).

---

## 5. Recommendations (priority order)

**P1, fix what is broken:**
1. `build.bat`/`build.sh`/`Makefile`: add the 6 missing sources
   (`bytecode.c vm.c compiler_bc.c ir.c aot.c jit.c` plus `-luser32
   -lshell32` on Windows), matching README/CMake; or drop all three and point
   at CMake.
2. `apps/windows_shell.alpha`: type the parameters, replace `__VERSION__` and
   `cwd()` (or add a `cwd()` builtin and a `__VERSION__` macro), then
   smoke-run. `libs/os/process.alpha`: same for `os_cwd()`. Add tests so it
   does not go stale again.

**P2, docs:**
3. Repair the CHANGELOG mojibake (re-encode 219 old lines) and
   ASSUMPTIONS.md:102.
4. Update the LANGUAGE.md header to v0.1.245; remove the "no REPL" claim in
   ASSUMPTIONS.md; note that "AOT" means bytecode-in-C, not native codegen.

**P3, code (optional, low regression risk once the 272 tests are the net):**
5. Seed `rand` with `time(NULL)` at startup unless `srand` is called.
6. Split `call_builtin`/`vm_builtin` into a dispatch table.
7. Align VM and interp semantics: `main()` exit code, VM try/catch,
   `print`/`println` shadowing.
8. Clean up test numbering (219/220/221 duplicates); `git init` plus a first
   commit (`.gitignore` is ready).

---

## 6. Key numbers

| Metric | Value |
|---|---|
| Version | 0.1.246 (247 releases; audit snapshot v0.1.245) |
| C lines (src) | ~9,900 (11 .c + 13 .h) |
| Tests | 279/279 pass (258 valid incl. 41 VM, 21 invalid) |
| Builtins | 184 distinct / 240 names (interpreter) / 83 (VM) |
| VM opcodes | 53 (47 + 6 try/catch/exit in v0.1.246) |
| Examples / libs / apps | 9 / 16 .alpha / 1 |
| Benchmark (this machine) | VM ~2× interp; AOT wins only on fib (not native) |

---

## 7. Remediation log (v0.1.246, 2026-12-31)

All P1/P2 findings fixed, plus the safe P3 items, in release v0.1.246:

- **Build**: `build.bat` / `build.sh` / `Makefile` now compile 11 sources
  (verified: the full README gcc command exits 0; CMake unchanged).
- **`apps/windows_shell.alpha`**: typed parameters, command-index off-by-one
  fixed, `exit(rc)`, `cwd()`/`__VERSION__`; covered by test 254.
- **`libs/os/process.alpha`**: `os_getenv` nil-safe; `os_cwd()` via the new
  `cwd()` builtin; covered by test 253.
- **New builtins**: `cwd()`, `now()`; the `__VERSION__` macro; `src/version.h`
  as the single source of version (used by `--version`, the lexer, CMake).
- **VM parity (roadmap Phase 2 COMPLETE)**: `try`/`catch`/`finally` in the VM
  and AOT (`PUSH_HANDLER`/`THROW`/`POP_HANDLER`/`POP_HANDLERS`/`FIN_DONE`/
  `EXIT_MAIN`); runtime-error and `throw` dispatch to handlers; pending-return
  resumed at `FIN_DONE`; handler delta for `break`/`continue`; `main()` exit
  code in the VM; `print`/`println` no longer shadow user functions.
  Tests 255/256 plus an AOT smoke (gcc) identical to the interpreter.
- **`rand()`/`rand_int()`/`shuffle()`/`pick()`**: seeded from the clock on
  first use unless `srand()` is called.
- **Misc**: `token_kind_name` completed (11 kinds); the `from_base` dead
  assignment removed; `--jit` reports the fallback; `--aot-c` reports the
  failed write path; usage documents `-h`/`-v`/`--eval`.
- **Docs**: CHANGELOG mojibake (219 lines) and ASSUMPTIONS repaired;
  LANGUAGE.md header/keyword/macro/`cwd`/`now` synced; BUILTINS.md 184/240;
  ROADMAP Phase 2/4 updated; LIBRARIES.md and libs/README structure/status
  updated; the ASSUMPTIONS "no REPL" claim corrected.
- **Tests**: numbering collisions 219/220/221 → 260/261/262; suite = **279**
  (258 valid incl. 41 VM, 21 invalid), all pass.

**Next increment** (not done in v0.1.246): IR CFG-backed plus superinstruction
(Phase 3), AOT native linking / ABI shim (Phase 4), JIT (Phase 5),
closures/structs in the core language, try/catch parity for `vm_builtin`
(builtin errors still fall back, not dispatch).

---

## 8. Increment v0.1.247 (closures + full parity)

- **Closures**: `Func.captured` (`value.h`); anonymous and nested named
  functions capture their defining env; `call_func` runs in a child of the
  captured env; hoisted top-level functions stay globals-only. Test **263**
  (factory closures, captured mutable state, per-iteration capture, recursion,
  nested named functions, captured `filter`).
- **VM builtin-error parity**: ~178 `fprintf`+`return -1` sites →
  `VM_BUILTIN_FAIL` (dispatchable); `BC_OP_BUILTIN` dispatches to the handler.
  Test **264** (VM output equals interpreter output, identical messages).
- **VM/AOT message and negative-index parity**: index/remove/swap/len/
  index-assign messages aligned with the interpreter; `GET_INDEX`/`SET_INDEX`
  in VM and AOT now wrap negative indices (test **265**); AOT `ATHROW`
  variadic plus builtin-error dispatch (limitation: errors in the
  median/var/split/sort helpers still terminate the program).
- Version **0.1.247**; suite **282** tests (261 valid incl. 43 VM, 21
  invalid).

**Next increment** (post-247): IR CFG-backed plus superinstruction (Phase 3),
AOT native linking / ABI shim (Phase 4), JIT (Phase 5), structs/user types,
helper-error dispatch in AOT.

---

## 9. Increment v0.1.248 (structs + documentation site)

- **Structs and methods** (the largest gap vs Go/Rust): `struct Name { ... }`
  with positional/keyed literals, zero-init, field read/write/compound/incdec,
  nesting, structural equality, `Point{x: 1}` rendering, JSON, clone, and
  struct params/returns. **Methods**: Go-style receivers desugar at parse time
  into a first-param function named `"Type.method"`; calling `p.m()` prepends
  the receiver; methods work as values; a func-typed field wins. Reference-
  shared like arrays; `TYPE_STRUCT` loose (documented). VM/AOT fall back for
  literal/field/method (enum `Name.MEMBER` still compiles via a joined
  GET_GLOBAL). Test **266** plus invalid **52** plus `examples/structs.alpha`.
- **`is_struct()` builtin** (185/241); `sizeof`/`_Alignof` TYPE_STRUCT.
- **Documentation site** (`docs/`): a GitBook-style generator
  (`docs/build_docs.ps1`, zero-dep PowerShell) → `docs/site/`, with sidebar,
  anchors, search, and a **dark/light** theme (persist +
  prefers-color-scheme).
- Version **0.1.248**; suite **284** tests (262 valid incl. 43 VM, 22
  invalid).

**Next increment** (post-248): structs in VM/AOT (field opcode), helper-error
dispatch in AOT, IR CFG-backed plus superinstruction (Phase 3), AOT native
linking (Phase 4), JIT (Phase 5).

## 10. Increment v0.1.249 (professionalization + docs restructure)

- **Repo infrastructure**: `LICENSE` (MIT), `CONTRIBUTING.md` (golden-suite gate,
  version+changelog+tag rule, docs regenerate rule), and
  `.github/workflows/ci.yml` (Ubuntu + Windows build/test matrix).
- **`src/interp.c` dedup**: `array_new()`/`array_push()` replace the
  alloc/grow/push triplet inlined across the builtins; `hoist_declares()`,
  `infer_decl_type()`, and `args_push()`/`args_push_spread()` replace repeated
  hoist / type-inference / arg-build blocks. Build 0 error 0 warning.
- **Docs restructure**: the generator emits to the `docs/` root (GitHub Pages
  serves `docs/` directly); semantic HTML (landmarks, grouped `<ul>` nav with
  `aria-current`, skip link, `aria-live` search, focus-visible, 44px targets,
  reduced-motion); AA-verified contrast; the home page restructured (2 primary
  cards plus flat lists, the redundant site map dropped). `docs/site/`
  removed.
- **Positioning**: `COMPILER_VM_ROADMAP.md` and `ASSUMPTIONS.md` gain an
  Alpha-vs-Go/Rust/Blood comparison and the "one step ahead" direction.
  **Typed effects locked as v0.1.251.**
- **Fix**: `array_push` self-recursion from the dedup sweep (the grow-and-push
  body restored).
- Version **0.1.249**; suite **284** tests (262 valid incl. 43 VM, 22
  invalid).

## 11. Increment v0.1.250 (math completion)

- **18 math builtins** completing the C math.h surface in `call_builtin`:
  `isqrt` (integer square root, with float-rounding correction), `cbrt`,
  `hypot`, `fmod`, `exp`, `log`, `log2`, `log10`, `sin`, `cos`, `tan`,
  `asin`, `acos`, `atan`, `atan2`, `sinh`, `cosh`, `tanh`. Builtin count
  185 → 203 distinct (259 names); BUILTINS.md regenerated (alphabetical).
- Test **267_math**; the primes sample, home hero, and Samples docs now use
  `isqrt(n)` directly.
- VM: the new builtins are not native yet; `--vm` falls back to the
  interpreter (verified: correct output). VM-native math is a follow-up.
- **Typed effects** re-locked as **v0.1.251**.
- Version **0.1.250**; suite **285** tests (263 valid incl. 43 VM, 22
  invalid).

## 12. Increment v0.1.251 (typed effects)

- **`fails` clause** (typed effects, Blood-inspired): `func f(...) fails
  E1, E2` declares error kinds; new keyword + parser clause + AST/Func
  fields; works on functions and methods.
- **Enforcement (handled-or-propagated)**: a call to a `fails` function
  must be inside a `try` (`g_err_top > 1`; the base frame is 1) or the
  caller declares the same effects (`fails_subset` over the executing
  function's `fails`, tracked via `g_cur_fails` in call_func); otherwise
  a runtime error names the unhandled effect. Fixed a first-cut bug where
  the base frame made `g_err_top > 0` always true.
- **`effects(f)` builtin** (204 distinct / 260 names): declared kinds as
  an array; `[]` for a function without effects.
- Tests **268_effects** + invalid **53_unhandled_effect**;
  `examples/effects.alpha`. LANGUAGE.md gains a "Typed effects" section.
- `needs`/`provide` (service injection) = **v0.1.252**.
- Version **0.1.251**; suite **287** tests (264 valid incl. 43 VM, 23
  invalid).

## 13. Increment v0.1.252 (needs/provide service injection)

- **`provide Name = expr;`** registers a service in a global registry
  (re-providing rebinds); **`needs A, B` clause** on functions/methods
  declares required services. At call time each is resolved and injected
  into the call scope, or a runtime error names the missing service.
  (`src/lexer.c`, `src/parser.c`, `src/ast.h`, `src/value.h`, `src/interp.c`)
- Completes the Blood-inspired typed-effects direction (`fails` in
  v0.1.251 plus `needs`/`provide` here).
- Tests **269_needs_provide** + invalid **54_needs_unprovided**;
  `examples/services.alpha`. LANGUAGE.md "Typed effects" extended.
- Interpreter-only enforcement (VM/AOT treat the clauses as metadata).
- Version **0.1.252**; suite **289** tests (265 valid incl. 43 VM, 24
  invalid).