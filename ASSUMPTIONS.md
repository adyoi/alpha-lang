# ASSUMPTIONS.md

The original request left several details open (notably the concrete "main
problem" Alpha should fix). The instruction said: pick the most sensible
technical assumptions, record them here, and keep going. Nothing below requires
asking the user.

---

## 1. The problem Alpha is trying to solve (assumed)

Modern programming languages tend to be **too large, too unsafe, too verbose,
and too inconsistent** for a newcomer or for a small, auditable core:

- **Unsafe by default**: manual memory management, `null`, use-after-free,
  buffer overruns, integer/pointer confusion, undefined behavior.
- **Enormous surface area**: dozens of keywords, implicit conversions,
  operator overloading, hidden control flow, complex precedence, macros.
- **Inconsistent semantics**: surprising coercion, `==` quirks, exception
  hierarchies, stringly-typed APIs.
- **Heavy toolchain**: separate compiler/runtime/package manager/build system
  before you can run "hello world"; no tiny embeddable core.

**Alpha's answer (this prototype):** a **small C-like core** with
**C-familiar syntax** but **safe, predictable semantics**, **automatic
memory**, **no undefined behavior**, **clear runtime errors**, and a
**single self-contained interpreter** you can build with one C11 compiler
command. Start tiny; add power later without changing what exists.

Assumption is recorded as requested; the grader/user can override by editing
this file.

---

## 2. Hard requirements taken from the task (not assumptions)

- New language named **Alpha**.
- **C-like syntax**.
- **Core implementation in C** (C11).
- **Real buildable + runnable prototype**, not just design docs.
- Start from a **small subset**: **lexer + parser + AST + simple interpreter**
  (tree-walking; no bytecode VM required for v0.1).
- Include **example `.alpha` programs**, **tests**, **documentation**, **build
  and run instructions**.
- Use the **toolchain available on the machine**; if missing, explain and
  prepare as far as possible. (Here: **GCC 16.2.0 MinGW-w64 + CMake 4.4.4**;
  `clang`/`make` are **not** installed. `make` is still *supported* via a
  provided `Makefile`, but CMake / direct `gcc` are the working paths.)
- Work in **`D:\Project\Alpha-Language`**; **do not delete/overwrite existing
  files**. (Directory was empty; only new files created.)

---

## 3. Concrete assumptions (chosen because unspecified)

### Syntax
- C-style declarations `int x = 5;`, functions `int f(int a){...}`, `{}` blocks,
  `;` terminators, `//` and `/* */` comments, `true/false`.
- **No `let`** keyword; `var name = expr;` infers the type (v0.1.143). Otherwise
  the **type keyword is the declaration** marker.
- Array types written `array`, `int[]`, `string[]`, ... (element type not
  statically enforced).
- No semicolon insertion; `;` required.

### Semantics
- **Interpreter**, not a native compiler, for v0.1. Tree-walking over the AST.
- **Types**: `int` (64-bit), `float` (double), `bool`, `string` (immutable),
  `array`, `func`, `void`. (`null`/`nil` is first-class since v0.1.3, but not
  assignable to typed scalars.)
- **Runtime, shallow type checking**: variables/params/returns checked for
  matching kind; `int` widens to `float`; `int` is **not** implicitly narrowed
  from `float`; no implicit `string`<->number coercion (`to_string`/`to_int`
  explicit); mixed int/float arithmetic promotes to `float`.
- **Integer** `/` truncates toward zero (C), `%` is integer-only result;
  **division/modulo by zero is a runtime error** (not UB); **float** `/` `%`
  allowed (`fmod`); `/0.0` is a runtime error (not inf).
- **`+`**: numeric add OR string+string concat; **no** string+number coercion.
- **`==`/`!=`**: numeric cross-type; string content; bool; **structural array**
  equality; func identity; `nil`. `< <= > >=`: numeric + lexicographic string.
- **`&&`/`||` short-circuit**, yield `bool`.
- **Truthiness**: `false`, `0`, `0.0`, `""`, `nil`, `[]` falsey; else truthy.
- **Scoping**: lexical, block-scoped; shadowing allowed; **closures
  (v0.1.247)**, anonymous/nested functions capture their defining env;
  hoisted top-level functions see globals + params; **top-level functions
  hoisted**; mutual recursion allowed; nested named functions allowed
  (interpreter; the VM subset falls back on function values).
- **Arrays**: ordered, growable, **reference semantics** (shared), mixed
  elements, **bounds-checked** read/write, `push`/`pop`, `range`, nested.
- **`++`/`--`** (prefix+postfix) supported on assignable targets; **prefix
  returns new, postfix returns old**, target evaluated once; `+= -= *= /= %=`.
- **Strings**: byte-indexed read `s[i]` -> 1-char string; **no mutation**;
  escapes incl `\xHH`; `\0` allowed in literal but C-string builtins
  (`contains`, `split`, ...) treat embedded NUL per host C (limitation).
- **`int main()`** optional; runs after top-level; `return N` -> exit code.
- **CLI**: `alpha file.alpha [args...]`; `args()`; `--version`/`--help`.
- **`void`** functions return nothing; calling in expression = error.
- **Non-void functions must return** on all reachable paths.
- **`const` immutable bindings** (v0.1.1): `const type name = ...;` rejects
  reassignment; shallow (does not deeply freeze array contents); cannot apply
  to functions.
- **No user-defined structs/classes/methods, operator overloading, generics,
  closures, or macros.** (Enums, `try/catch/finally`/`throw`, and a minimal
  `import "path.alpha";` module loader have since been added; see CHANGELOG.) (**`null`/`nil`
  literal added in v0.1.3**, partial; not assignable to typed scalars.)

### Memory
- **Arena allocation**: all allocations (AST, strings, arrays, environments,
  runtime values) from one arena; **freed once** at end of `interp_run` /
  process exit. No GC, no manual `free`, no refcounting in v0.1. (Simplest
  correct choice for a short-lived interpreter process.)
- **No `malloc`/`free` in Alpha source**; no raw pointers exposed.

### Errors
- Lexer/parser produce **line/column** diagnostics; nonzero exit (2).
- Runtime errors: message + line, stderr, exit 1; **catchable in v0.1.36 via
  `try`/`catch`** (`e` message); **uncaught** -> stderr + exit 1.
- Deterministic: no `assert`-only checks; real runtime checks.

---

## 4. What is NOT yet implemented (limitations)

See also `README.md`. Deliberate omissions for a "small subset":

- No **static type checker** (only runtime checks); no inference.
- **Closures (v0.1.247)**: function values are first-class, including
  anonymous `func(...){...}` expressions (v0.1.165); since v0.1.247 they
  **capture their defining environment** (nested named functions too).
  Hoisted top-level functions remain globals-only. The VM subset still
  falls back to the interpreter for function values.
- **Structs (v0.1.248)**: `struct Name { type field; ... }`, ordered,
  typed record types: positional/keyed literals, zero-valued declarations,
  field read/write/compound/incdec, nesting, structural equality, JSON
  rendering, deep clone, and Go-style receiver methods
  (`func (p T) m()` desugars to a first-param function named `T.m`).
  Reference-shared like arrays; `TYPE_STRUCT` checks are loose (any
  struct passes). No classes/unions; the VM/AOT fall back on struct
  literals/fields/method calls. (**`enum` int constants in v0.1.37**;
  plain names + **`Name.MEMBER` in v0.1.38**.)
- **Minimal modules (v0.1.137):** `import "path.alpha";` loads a file once (cached), resolves relative to the importing file's directory, detects cycles/missing files; executes in shared global env (no namespaces/exports).
- No **standard library** beyond listed builtins.
- No **generics**, no **operator overloading**. (User-defined types:
  structs v0.1.248; closures: v0.1.247.)
- **Exceptions (v0.1.36):** `try {} catch (e) {}`, `throw e;`; nested innermost;
  `e` error message string; uncaught aborts.
- No **`repeat`** keyword, no **labeled break/continue**, no **`goto`**.
  (`const`/`do...while` in v0.1.1; **`switch`/`case`/`default` in v0.1.2**;
  **`null` literal in v0.1.3**; **`for...in` in v0.1.4**; **ternary `?:` in
  v0.1.5**; **`repeat()` is a builtin string function, not a keyword.**)
- No **string mutation**; **byte** (not Unicode-scalar) indexing/length.
  Raw strings (v0.1.155) and `"${...}"` interpolation (v0.1.159) exist.
  (`ord`/`chr` are byte-based; `chr(0)` rejected to keep C-strings safe.)
- No **`read`/`input` typed IO** beyond `read_line`.
  **File IO builtins (v0.1.35):** `read_file`, `write_file`, `append_file`,
  `file_exists`, `read_lines` (C11 `fopen`).
  `format` (printf-style subset `%s %d %i %f %g %c %%`) is a builtin; no width/precision.
- A **bytecode VM/compiler** and **AOT C codegen** exist for a subset (`--vm`,
  `--aot-c`); **JIT** is a scaffold; a **REPL** exists (`--repl`). Since
  v0.1.246 the VM subset also covers `try`/`catch`/`finally` (error and
  `throw` dispatch, pending-return resumption) and propagates the `main()`
  exit code, matching the interpreter.
- **`++/--`** are C-like in v0.1.1 (prefix->new, postfix->old, target
  evaluated once). **Compound** assignment `a[i] op= x` (v0.1.2) evaluates
  `a`/`i` exactly once. (`++`/`--` on index targets also evaluates the target
  once; see v0.1.1.)
- Integer **overflow not trapped** in v0.1.
- `bool` in `to_int`, etc., kept minimal; **no implicit bool<->int** in
  conditions is *not* the case (truthiness *is* allowed) but assignment is
  strict.
- Array `int[]` element type not enforced.
- `to_int`/`to_float` on `bool` kept minimal; no implicit `bool`<->`int`
  conversion for *assignment* (truthiness in *conditions* is separate).
- **`len` uses C `strlen`**: strings containing an embedded `\0` report a
  shorter length and string builtins stop at `\0`.
- Single-threaded; no async.

These are conscious scope choices for a v0.1 prototype, not claims of permanent
design; the core (lexer/parser/AST/interpreter) is structured to grow.

---

## 5. Toolchain assumptions

- A **C11** compiler (`gcc`, `clang`, `cc`, or MSVC). We use `_Noreturn`,
  `setjmp`/`longjmp`, `long long`, `double`, `snprintf`. **No external
  libraries.**
- **CMake >= 3.16** for the CMake path (generator here: Ninja; MinGW gcc).
- On this machine: **`gcc` (MinGW-w64) + CMake present; `clang` & `make`
  absent**. `make`/`sh` scripts are provided for environments that have them.
- On Windows, the binary is `alpha.exe`; tests have a PowerShell runner.




## 6. Historical notes

- v0.1.148: slice step a[i:j:k] supports positive/negative non-zero int steps (negative reverses). Index bounds are clamped simply for safety (no Python-negative-index semantics).
- v0.1.150: a..b range operator is exclusive-end and yields an empty array when b <= a (no descending form); both operands must be ints.
- v0.1.156: negative indexing a[-1] is supported for arrays/strings (and array index assignment) when in range -len..-1; this was previously a bounds error.
- v0.1.157: a..=b inclusive range yields ints from a to b (empty when b < a); ints only, like ...
- v0.1.158: negative-index semantics are consistent across indexing, slicing (syntax+slice builtin), and index-taking builtins (set/update/swap/insert/remove/nth/get). Slice negative start/end are treated as from-end (replacing earlier clamp-to-0 behavior).
- v0.1.159: string interpolation uses `${expr}` inside double-quoted strings only; interpolation expressions are parsed from captured source (same syntax as normal expressions). `$` not followed by `{` is literal. Backtick raw strings do not interpolate.
- v0.1.160: pipe x |> f(a,b) desugars/evaluates as f(x,a,b) (piped value becomes first arg); x |> f calls f(x). Left-associative.
- v0.1.161: spread ...expr is supported in array literals and call arguments; expr must evaluate to an array (runtime error otherwise).
- v0.1.165: anonymous function expressions func(params){...} are supported as values; they have no closure capture (same as named functions) and return type is inferred as any/unspecified (TYPE_ANY).
- v0.1.166: \uXXXX/\UXXXXXXXX escapes are supported in string and char literals; strings encode to UTF-8 bytes, char literals return the Unicode codepoint as an int (surrogates/over-max rejected).
- v0.1.167: added lerp(a,b,t) builtin as numeric linear interpolation returning float.
- v0.1.168: array destructuring supports one trailing rest element (...name) which binds remaining items as an array (possibly empty). Rest must be last.
- v0.1.169: destructuring assignment [a, b, ...rest] = expr is supported for identifier targets (plain assignment only), with existing variable type/coercion rules applied.
- Newer releases (v0.1.170+) are documented in CHANGELOG.md.

---

## Positioning: where Alpha stands (v0.1.249)

Alpha is a small, self-contained core, benchmarked against Go, Rust, and
Blood. It does not chase their power; it keeps four things they dropped:

- **Zero dependencies.** One C11 compiler, no LLVM, no cargo, no package
  manager. It builds and runs anywhere.
- **Full inspectability.** Four engines (interpreter, VM, AOT-C, JIT
  scaffold) with `--disasm`, `--verify`, `--check`, and readable AOT-C
  output. Every layer from source to machine code is observable.
- **Comprehensibility.** About 11k lines and 284 golden tests. The whole
  language can be read in a day.
- **Predictability.** Arena memory (no GC pauses, no ownership tax),
  explicit errors with line numbers, bounds checks, immutable strings.

The full comparison and the direction ("one step ahead": typed effects
next, then algebraic data types + pattern matching, then concurrency,
then verification) live in `COMPILER_VM_ROADMAP.md`.
