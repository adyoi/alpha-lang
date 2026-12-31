# Compiler/VM/AOT/JIT Roadmap (Alpha)

## Goal
Add an execution pipeline alongside the existing tree-walk interpreter (default remains stable).

## Phase 1 (foundation, incremental)
- Bytecode chunk + constants + disassembler (debug)
- VM loop (stack-based) for core subset:
  - literals, globals, locals, arithmetic, comparisons, print, if/while/block
- `--vm` CLI mode (fallback to interpreter on unsupported nodes)

## Phase 2 (bytecode compiler coverage)
- functions/calls/returns
- arrays/strings/index/assign
- for/for-in/switch/try (or explicit unsupported errors)

Status: **mostly done.** Supported in the VM subset: if/while/do-while/for,
break/continue, switch, compound assignment, `++`/`--`, bitwise ops, print/println,
top-level functions with parameters, locals, recursion, mutual recursion and
return values (`CALL`/`RETURN`/`GET_LOCAL`/`SET_LOCAL`), array literals,
array/string indexing, index assignment, and `len()`/`BUILTIN` calls
(`NEW_ARRAY`/`GET_INDEX`/`SET_INDEX`/`LEN`/`BUILTIN`; see `BUILTINS.md` for the
interpreter's builtin set), and `for-in` at top level and inside functions
(`for (var x in xs)` / `for (var x, i in xs)` over arrays and strings).
Default parameter values, function values, and compound index assignment fall
back to the interpreter. **try/catch/finally: done (v0.1.246)**, 
`PUSH_HANDLER`/`THROW`/`POP_HANDLER`/`POP_HANDLERS`/`FIN_DONE`; runtime
errors and `throw` dispatch to the innermost unfired handler; `return`
inside try-with-finally resumes via `FIN_DONE`; `break`/`continue` pop
handlers opened since the enclosing loop/switch. The VM also propagates the
auto-called `main()` exit code (`EXIT_MAIN`).

## Phase 3 (IR + optimizer)
- IR (basic blocks + SSA-lite or simple CFG)
- passes: const fold, dead code elim, copy prop, jump threading (small)
- emit bytecode from IR

Status: **largely done.** IR module wraps the compiled chunk; implemented passes:
constant folding (fixpoint, jump-target aware, length-preserving via
`BC_OP_NOP`), constant-branch folding, dead-code elimination (reachability from
offset 0, unreachable instructions NOP'd), jump threading (including dropping
jumps to the next instruction), peepholes (`DUP; POP`, discarded constants,
self-assignment, unary folding, equality negation, self-store), basic-block-local
copy propagation, NOP compaction with jump/call relocation (`ir_compact`), and a
stack-depth verifier (`ir_verify`, also exposed as `alpha --verify`). They run on
the `--disasm`, `--vm`, and `--aot-c` paths via `ir_optimize()`. Next: a real
CFG-backed IR instead of chunk-backed rewriting, and superinstruction fusion.

## Phase 4 (AOT to C/native)
- lower IR/bytecode to C source
- compile generated C with system compiler (cc/gcc/clang)
- runtime ABI shim for Value/arena/builtins

Status: **partially done.** `--aot-c` emits self-contained C for the supported
subset (`src/aot.c`), including functions, arrays, builtin dispatch, and, 
since v0.1.246, the try/catch/finally opcodes (handler stack, pending
return, `ATHROW` dispatch at the error sites); the
emitted C compiles with gcc and is smoke-tested against the interpreter. Runtime
ABI shim / native linking remain.

## Phase 5 (JIT)
- optional (platform-specific)
- start with threaded code / function pointers; avoid W+X
- JIT only hot supported subset; fallback to VM/interpreter

Status: **scaffold.** `--jit` reports availability and falls back. Ideation
recorded: copy-and-patch stencils, `VirtualAlloc` executable memory on Windows,
and tail-call dispatch as alternatives to the switch loop.

## Safety/constraints
- Keep interpreter as default until VM parity is tested.
- No hand-rolled crypto; PQC remains via validated FIPS 203/204/205 external bindings only.
- No external deps.

## Positioning: Alpha vs Go vs Rust vs Blood

Alpha is benchmarked against three neighbours. The significant
differences:

| Dimension | Alpha | Go | Rust | Blood |
| --- | --- | --- | --- | --- |
| Memory | arena (no GC, no ownership) | GC | ownership + borrow | ownership, no lifetime, linear |
| Safety | runtime error + bounds check | nil panic + GC | compile-time borrow | compile-time + zero `unsafe` + verify |
| Types | declarative + infer, loose | static + infer | static + traits + ADT | static + refinement + linear |
| Effects | none | none | none (`Result`) | typed `needs`/`fails`/`provide` |
| Concurrency | none | goroutine + CSP | fearless `Send`/`Sync` | structured scope + race |
| Compilation | C11 exe; AOT-C to C; VM | native, fast | LLVM native | LLVM native + WASM |
| Dependencies | none | go toolchain | cargo + LLVM | LLVM |
| Inspectability | 4 engines + disasm + verify | opaque | opaque | incremental check |
| Scale | ~11k lines | large std | large std | 3.6M LOC self-host |
| Maturity | v0.1.249 | mature | mature | pre-alpha 0.0.x |

Where Alpha leads: zero dependencies, full inspectability (four engines
plus `--disasm`/`--verify`/`--check` and readable AOT-C output),
comprehensibility (~11k lines, 284 golden tests), and predictability
(arena memory, explicit errors, bounds checks, immutable strings).

## Direction: one step ahead (2027)

Cherry-pick the best of each neighbour without bloating the core. The
new-year pushes are **WebAssembly** and **post-quantum crypto**:

1. **Compound the moat**: AOT native linking + JIT (Phase 4/5), so
   source to bytecode to C to machine stays observable and fast.
2. **WebAssembly target** (new year): emit Wasm alongside AOT-C so Alpha
   runs in the browser, still zero dependencies. The Blood capability,
   kept dep-free.
3. **Post-quantum crypto** (new year): PQC through validated FIPS
   203/204/205 bindings (ML-KEM, ML-DSA, SLH-DSA), never hand-rolled.
   An optional capability, like the win32 bindings.
4. **Verification**: property-based tests on the golden suite (seeded
   randomness plus shrinking), the cheap part of Blood's story.
5. **Algebraic data types + pattern matching**: enums-with-data and
   `match`, closing the largest "serious language" gap against Rust.
6. **Structured concurrency**: tasks and scopes, the Go edge.
7. **Never add LLVM or cargo**: zero dependencies is the moat no rival has.

**Typed effects shipped in v0.1.251**: the `fails` clause (error kinds a
function raises) with handled-or-propagated enforcement and an
`effects(f)` introspection builtin. **`needs`/`provide`** (service
injection, the other half of Blood's effects) is **v0.1.252**. After
that: WASM target, PQC bindings, ADT + pattern matching, structured
concurrency, property-test verification.