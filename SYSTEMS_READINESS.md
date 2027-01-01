# Alpha ΓÇö Systems / Firmware Readiness (v0.1.254+)

**Status:** proposal (scope only ΓÇö no implementation yet)
**Target version:** v0.1.254 (first systems release), with follow-ups through v0.1.255
**Precedes:** PQC bindings (FIPS 203/204/205) and algebraic data types
**Follows:** WebAssembly target (v0.1.253)
**Directive:** make Alpha ready for Kernel / Firmware / bare-metal development
("jadikan Alpha untuk ready untuk development Kernel, Firmware, etc")

This document is a design scope, not an implementation. It fixes *what* the
systems profile must provide and *where* it lives in the repo, so that v0.1.254
can be built and gated by tests. It deliberately writes no C; the C is written
during implementation.

---

## 0. Goals / non-goals

**Goals**
1. A **freestanding AOT path** (`--aot-freestanding`) that produces C for
   kernel/firmware targets without libc, linking a tiny runtime we own.
2. **Exact-width integer types** (`u8/u16/u32/u64/i8/i16/i32/i64`) with
   defined semantics (wrapping, shifts, division/modulo, conversions).
3. A **deterministic memory model** for systems: no GC (already true),
   explicit/allocated-from-regions, documented alignment, optional static
   buffers.
4. **Overflow policy**: defined wrapping by default for fixed-width widths,
   plus an opt-in checked arithmetic that fails loudly.
5. **Test structure** for systems: freestanding builds + numeric semantics
   that run in CI without a target toolchain (host shim), optional qemu.
6. **Docs** for all of the above.

**Non-goals (keep the moat)**
- No LLVM, no cargo, no external dependencies (zero-dep rule stands).
- No hand-rolled crypto. PQC stays via validated FIPS 203/204/205 external
  bindings (later milestone), never in Alpha itself.
- No garbage collector. No ownership/borrow checker in v0.1.254 (too big);
  manual/region memory is enough for firmware.
- No concurrency/async in v0.1.254 (single-core, single-threaded).

**Guiding principle (from `ASSUMPTIONS.md`):** Alpha's value is *small,
inspectable, zero-dep, predictable*. The systems profile must stay observable:
emitted C remains readable, the VM remains the engine, and every semantics
change is pinned by a golden test.

---

## 1. Fixed-width integer types

### 1.1 Current state (baseline)
- `int` is **64-bit signed** (`long long`) everywhere (lexer/parser/interp/VM/AOT).
- Overflow on `int` follows the host C compiler; signed overflow is UB in C but
  "wraps in practice" (`docs/LANGUAGE.md` ┬º2/┬º7, `docs/ASSUMPTIONS.md` ┬º3).
- No fixed-width types exist. C-compat aliases (`char`, `short`, `signed`,
  `unsigned`, `long`, `double`) are accepted as **aliases/no-ops**
  (`docs/LANGUAGE.md` ┬º1) ΓÇö they do not give width or semantics.
- Value slots are **32 bytes** with `kind + payload` (`i64/f64/ptr/len`);
  arrays carry a header (`items/len/cap`). `sizeof`/`_Alignof` report host
  sizes (`docs/LANGUAGE.md` ┬º5).
- Literals: decimal, hex `0x`, binary `0b`, octal `0o`, digit separators `_`,
  C11 suffixes `u/l/ll` (v0.1.47). Suffixes currently map to `int`/`long`.

### 1.2 Types to add
`u8, u16, u32, u64, i8, i16, i32, i64`. Sizes in bytes: 1/2/4/8. No padding,
exact width, two's complement for signed (defined, not UB).

### 1.3 Syntax proposal
Primary form is **Alpha-consistent** with the existing `int x = 1;` style (no
new `let` keyword ΓÇö `var` already means "inferred"; adding `let` would touch
the reserved-word list for little gain). A TS-style annotation sugar is offered
for `var`/`const` and desugars to the primary form.

```alpha
// primary (C-consistent, type prefix)
u32  flags   = 0x0000_000F;
u8   baud    = 115200;          // error if the literal does not fit u8
i16  offset  = -32768;
u64  cycles  = 0x0000_0000_FFFF_FFFF;

// annotation sugar (desugars to the above; `:` is a new annotation token
// on var/const bindings only, not a general type-annotation feature)
var  u32  n = 0;        // == u32 n = 0;
const u8  MAX = 255;    // == const u8 MAX = 255;

// typed parameters / returns (extend the existing retType/paramType grammar)
u32 read_reg(u32 addr) { ... }
i64  now_ticks(void) { ... }
```

Notes:
- `let` is **not** introduced in v0.1.254; if the user's `let x: u32 = 1;`
  preference must be honored exactly, add `let` as a pure alias for `var`
  with an optional `: Type` annotation ΓÇö decide in review, default = no `let`.
- Bare `u8 x;` (no initializer) is allowed (zero-valued), matching
  `int x;` semantics.
- C-compat aliases are *not* promoted to widths: `unsigned x` stays `int`
  unless the user writes `u32`. (Avoids silent width changes.)

### 1.4 Semantics
- **Default value:** `0` (all integer widths). No float.
- **Assignment / passing / returning:** same-width assignment is exact and
  lossless. Widening (`i8 -> i32`) is implicit and value-preserving.
  **Narrowing is never implicit** (`i32 -> u8` is an error) ΓÇö require an
  explicit conversion (see 1.5). This prevents the classic firmware bugs.
- **Integer literal range:** a literal that does not fit the declared width is
  a compile/parse-time error where the width is known at the declaration
  (`u8 baud = 115200;` -> error). Out-of-range negative into unsigned is an
  error unless wrapped explicitly.
- **Truthiness:** fixed-width ints use the same truthiness as `int` (0 falsey).
- **Equality/comparison:** same width compares numerically; mixed signed/unsigned
  comparisons are **errors** (no silent sign-extension surprises) unless the
  user inserts an explicit conversion. Cross-width comparisons promote to the
  wider width with sign handled by a defined rule (signed vs unsigned of the
  same rank: compare as unsigned after a documented conversion).
- `sizeof`/`_Alignof` on fixed-width types return the exact size/alignment
  (1/2/4/8 and 1/2/4/8 respectively, with the target's natural alignment).

### 1.5 Conversions
Two explicit forms; both are first-class and appear in the builtin table and
the AOT/VM backends:

```alpha
// conversion function form (works on values, runtime)
u8  a = u8(300);            // wraps mod 256 -> 44  (see 1.6 default)
u32 b = u32(i_val);         // value-preserving widening/truncation by width
i64 c = i64(1.9);           // float -> signed: truncate toward zero

// `as` operator form (bit-preserving reinterpret for same width, value
// conversion otherwise) -- proposed, not shipped in 0.1.253
u8  d = 300 as u8;          // 44
i32 e = u32(-1) as i32;     // -1 (bit-preserving reinterpretation)
```

Conversion rules (proposed, documented in `LANGUAGE.md` ┬º2):
- `int` (64-bit signed) <-> fixed width: value conversion; narrowing truncates
  modulo the width; widening sign/zero-extends by signedness of the source.
  This is explicit-only (no implicit narrowing).
- float -> integer: truncate toward zero (C cast semantics); if the value is
  NaN/out of range for the target, it is a **runtime error** in checked mode and
  wraps/ saturates per the profile (default: error for float->int out of range,
  because silent corruption is the enemy here ΓÇö see 5).
- integer -> float: exact if representable, else rounded (same as current int
  -> float widening).
- bool -> integer: `true` = 1, `false` = 0 (explicit conversion only).
- Reinterpretation (`as` same width, different signedness) is bit-preserving
  and never invokes runtime logic.

New predicates/helpers (candidates; add to `BUILTINS.md` + `src/interp.c` +
VM builtin table if supported there):
- `to_u8/to_u16/to_u32/to_u64/i8/i16/i32/i64` (conversion wrappers),
- `is_u8/is_u16/...` width predicates (optional; `type()` can report the
  concrete width instead of a single `"int"`).

---

## 2. Freestanding AOT

### 2.1 Current state (baseline)
- `--aot-c` (`src/aot.c`, `aot_emit_c`) emits **self-contained C that embeds
  the bytecode and runs it in a small VM** (opcodes 0ΓÇô64, `V` 32-byte value,
  `Arr` header, fixed `st[4096]`/`g[256]`/`HC[64]` arrays, frame arrays).
  It currently includes `<stdio.h> <string.h> <stdlib.h> <math.h> <ctype.h>`
  and uses libc `malloc/realloc/free/printf/fprintf/snprintf/exit/strlen/
  memcpy/memset/sqrt/pow/fmod/toupper/tolower/isspace`.
- The VM subset (not a direct native codegen) is the engine; this is a
  *feature* for inspectability and portability, not a limitation to remove for
  v0.1.254.
- The WASM target (v0.1.253, `src/wasm.c`) also emits a bytecode-embedded VM
  but with **host imports** for I/O and math (`prim_int/prim_float/prim_str/
  prim_nl/prim_err`, `fmt_float`, `f64_pow/f64_round/f64_rem` in
  `tests/wasm/run.js`). Freestanding AOT must let those imports become
  inlined/stubbed or memory accesses, depending on target.

### 2.2 What can be stripped vs. what must remain

| Component | Current AOT-C (`src/aot.c`) | Freestanding treatment (v0.1.254) |
|---|---|---|
| libc headers | `stdio/string/stdlib/math/ctype` | Remove includes; provide `runtime/freestanding_runtime.[ch]` |
| `malloc/realloc/free` | used by builtins & string alloc | Replace with owned allocator (bump/pool) per ┬º3; no libc heap |
| `printf/fprintf/snprintf` | output + error formatting | Replace with tiny formatter or direct `alpha_putc`/`alpha_write`; errors go to a panic sink, not stderr |
| `exit` | error/unwind exit | Replace with `alpha_panic`/`alpha_exit` hook (never returns or longjmps to a fault handler) |
| `ctype` (`isspace`/`toupper`/`tolower`) | string builtins | Implement via explicit lookup/arithmetic (or a tiny table) |
| `math.h` (`sqrt/pow/fmod`) | float builtins | Keep only if the target has float math; otherwise provide soft-float stubs or gate float builtins behind a target flag. Do **not** pull in full libc math. |
| `memcpy/memset` | many builtins | Provide small implementations (compiler builtins or runtime), aligned per ┬º3 |
| Fixed arrays `st/g/HC/fret/fbase/hbase` | compile-time constants | Make **configurable** (macro/CLI) and place in a defined region; for kernel, static arrays or linker-script sections |
| `main(void)` / exit code | `int main`, `EXIT_MAIN` | Provide `alpha_kernel_entry()` (returns int or void) and a startup stub; exit-code semantics change for firmware (no process exit; reset/halt instead) |
| VM stack overflow | fixed `st[4096]` | Keep fixed but configurable; optional bounds check -> panic (already error-prone; make it a panic, not silent wrap) |

**Must remain (the runtime contract):**
1. **Allocator** (owned; ┬º3) + optional `alpha_alloc_free`/`alpha_reset`.
2. **Panic / abort path** with a message sink (`alpha_panic`) that the target
   maps to a trap/bailout ΓÇö no libc `exit`.
3. **Minimal I/O**: `alpha_putc`/`alpha_write` to the target's console/UART/
   semihosting; optional formatted output built on top. These are the *only*
   host touches (like the WASM `prim_*` imports, but inlined/stubbed).
4. **`memcpy/memset`** (or rely on compiler builtins).
5. The **VM/engine + Value/Arr runtime** unchanged in spirit (bytecode-embedded,
   inspectable) ΓÇö v0.1.254 keeps the VM and swaps its *runtime leaves*.

### 2.3 Design decision to lock in
- **VM-mode freestanding (default for v0.1.254).** Reuse the existing
  bytecode-embedded VM; replace only the libc leaves (allocator, I/O, panic,
  math). Rationale: zero new codegen risk, keeps the four-engine inspectability
  story, and the VM is already portable. A **direct-native AOT** (no VM) is a
  later optimization (v0.1.255+), not a prerequisite.
- CLI: add `--aot-freestanding <in.alpha> <out.c>` (emits C **without**
  libc includes and with `#include "freestanding_runtime.h"`), plus a matching
  build/link recipe in docs (e.g. `cc -ffreestanding -nostdlib ...`). The
  normal `--aot-c` stays libc-backed for host/testing.

### 2.4 Entry point & startup
- Define a firmware entry that the target startup calls:
  `int alpha_kernel_entry(void)` (or `void` with a `halt` on return).
- Top-level Alpha statements run before it (or the entry is the only thing
  that runs) ΓÇö pick one in the scope doc's open questions; default: same as
  host (top-level then entry), with a freestanding `main` shim that calls the
  entry and then halts/returns.
- `exit(code)` in freestanding maps to `alpha_exit` (halt/reset) or is an
  error; document the mapping.

---

## 3. Memory model

### 3.1 Current state (baseline)
- **Interpreter:** arena (`src/arena.c`) ΓÇö 8192-byte blocks, 16-byte alignment,
  freed once at exit (`arena_free_all`). No GC, no manual `free` in Alpha source.
- **AOT-C / VM:** libc `malloc/realloc/free` per builtin/string (not an arena);
  arrays are `Arr{items, len, cap}` (24-byte header) of 32-byte `V` slots;
  strings are `malloc`'d C strings.
- No raw pointers, no null deref in Alpha source; `null` is not dereferenceable.
- Alignment: arena 16; `V` needs 8 (i64/double/ptr); `Arr` 8.

### 3.2 Target model (v0.1.254)
- **No GC** (already true). **No ownership/borrowing** in v0.1.254.
- **Manual / region memory**, chosen per target:
  - `alpha_alloc(size)` ΓÇö bump allocator from a static region or a pool; returns
    aligned pointer; **no free** (or free = no-op) by default for firmware.
  - `alpha_alloc_free(p)` ΓÇö no-op for bump; real free only if a pool is used
    (opt-in).
  - `alpha_reset()` ΓÇö reset the bump pointer for periodic/task scopes (bounded,
    documented as "free everything since last reset").
  - Optional **static buffers**: Alpha `static`/global arrays live in `.bss`/
    `.data` via the C emitter; no heap needed for them.
- **Address spaces / memory map** (documented, not enforced by the language in
  v0.1.254): flash/ROM (read-only), RAM data+bss, stack, heap/region. The
  emitter places globals/static data in the appropriate section; the link script
  (target-supplied) defines the regions. Alpha does not invent a linker script.
- **Pointers/offsets:** Alpha source has no pointers; the AOT/VM use internal
  pointers/indices. For memory-mapped I/O, v0.1.254 exposes *drivers* as
  host-side builtins/stubs (target-supplied), not raw pointer arithmetic in
  Alpha. (A future `ptr`/`volatile` low-level layer is out of scope here.)
- **Alignment requirements (documented):**
  - `u8/i8`: 1; `u16/i16`: 2; `u32/i32`: 4; `u64/i64`: 8 (natural).
  - `V` slots: 8 (must hold i64/double/ptr); arrays of `V` aligned to 8.
  - `Arr` header: 8; `alpha_alloc` returns 8-aligned (or 16 for the arena path).
  - Struct fields: C-style natural alignment (`docs/LANGUAGE.md` ┬º5 already
    reports host `StructValue` size/align).
  - Mismatched/under-aligned accesses are a runtime error (or a compile error
    when statically known) ΓÇö never silent corruption.
- **No GC, no hidden allocation** in expressions where avoidable: builtins that
  allocate (e.g. `push` growth, string concat, `range`) are documented as
  allocating; firmware targets should prefer fixed-size/static patterns and the
  docs will flag allocating builtins.

### 3.3 Runtime surface to add (`runtime/freestanding_runtime.[ch]`)
Propose (no C yet): `alpha_alloc`, `alpha_alloc_free`, `alpha_reset`,
`alpha_putc`, `alpha_write`, `alpha_panic`, `alpha_exit`, `alpha_memcpy`,
`alpha_memset`, `alpha_now`/`alpha_ticks` (timing stub, target-supplied),
`alpha_*_ioctl`/driver hooks (target-supplied). These are the only host boundary
in freestanding mode; everything else is in Alpha/the emitted VM.

---

## 4. Unsigned semantics

Currently `int` is signed 64-bit; `/` truncates toward zero, `%` is integer
(C sign-of-dividend), division/modulo by zero is a runtime error
(`docs/ASSUMPTIONS.md` ┬º3). For fixed-width unsigned, define explicitly:

- **`/`, `%` (unsigned):** unsigned division/modulo; result in `[0, b-1]` for
  `%`; no sign handling. Division/modulo by zero is a **runtime error** (same
  as signed; never UB).
- **Shifts `<<`, `>>`:**
  - Unsigned `<<`: shift left, low bits zero; `>>`: **logical** (zero-fill).
  - Signed `>>`: **arithmetic** (sign-fill) ΓÇö define explicitly (C leaves it
    implementation-defined; Alpha picks arithmetic for determinism).
  - Signed `<<`: defined as modular/wrapping for fixed-width (no UB), matching
    the unsigned shift modulo 2^N.
  - **Shift count >= width:** currently C UB; Alpha must define. Proposal:
    **runtime error** by default (safe), with a `--shift-mask` profile option
    to mask to `width-1` (x86-style) for targets that need it. Document both;
    default = error.
- **Comparisons:** `u32 a < u32 b` is unsigned. Mixed signed/unsigned
  comparisons are errors (┬º1.4) to avoid implicit conversions; use explicit
  `as`/conversion.
- **Constants:** expose width limits, e.g. `U8_MAX`, `U16_MAX`, ..., `I8_MIN`,
  ... (or `limits.u8.max` style), plus `sizeof`/`_Alignof`. Add to
  `BUILTINS.md`/docs.
- **Division/modulo edge:** `INT64_MIN / -1` and `INT64_MIN % -1` overflow
  (UB in C). For fixed-width, define as wrapping (`u64` fine; `i64` wraps to
  `INT64_MIN` / `0`) in wrap mode, and panics in checked mode. Document.

Examples (expected, to be pinned by tests):

```alpha
u32 a = 0xFFFFFFFF;      // 4294967295
u32 b = a + 1;           // wraps to 0 (wrap default)
i32 c = -2147483648;
i32 d = c / -1;          // wraps to c (or panic in checked mode)
u8  e = 200 << 3;        // wraps mod 256 -> 144 (default)
u8  f = 1 >> 1;          // 0
```

---

## 5. Overflow / wrapping

- **Current:** `int` overflow follows host C; signed overflow is UB in C but
  "wraps in practice" (`docs/LANGUAGE.md`, `docs/ASSUMPTIONS.md`). Not trapped.
- **Proposed policy:**
  - **Fixed-width unsigned:** wraps mod 2^N (well-defined, always).
  - **Fixed-width signed:** **wraps mod 2^N by default** (define two's
    complement; the emitted C must avoid UB ΓÇö use unsigned intermediates or
    `-fwrapv`/manual ops). This removes the "wraps in practice" ambiguity.
  - **Legacy `int` (64-bit signed):** keep current behavior (host C) for
    backwards compatibility, but document that it is *not* guaranteed and
    recommend fixed-width in firmware. (Do not silently change existing tests.)
  - **Checked arithmetic (opt-in):**
    - Operators or builtins: `+?`, `-?`, `*?` (or a `checked` context) that
      **panic/abort** (via `alpha_panic`) on overflow instead of wrapping.
    - A compile-time/pragma switch, e.g. `--checked` or a pragma, applied to a
      translation unit/function; per-site opt-in preferred so existing code
      compiles unchanged.
    - Checked division/modulo: also catch `INT_MIN / -1`, divide by zero, and
      float->int out-of-range/NaN (see 1.5).
  - **Float overflow/Inf/NaN:** keep current (runtime errors for `/0.0` per
    ASSUMPTIONS; float overflow to inf is host-dependent ΓÇö document and optionally
    gate in checked mode).
- **Configuration:** a "profile" concept ΓÇö `host` (current), `firmware-wrap`
  (default for fixed-width: wrap), `firmware-checked` (checked arithmetic),
  selectable via CLI/build flag and recorded in emitted C comments/metadata so
  the build is reproducible. Do not change defaults for existing `int` code.

---

## 6. New test structure

Current harness (`tests/run_tests.sh` / `run_tests.ps1`, wired into CTest via
`CMakeLists.txt`): `tests/valid/NNN_*.alpha` + `.expected` (stdout golden;
`*_vm` runs under `--vm`), `tests/invalid/NNN_*.alpha` + `.expected_msg`
(stderr substring). WASM: `tests/wasm/run.js` (Node). CONTRIBUTING gates on the
suite + version bump + CHANGELOG + docs rebuild.

Proposed addition ΓÇö a `tests/systems/` suite (runner `tests/systems/run.sh`
/ `.ps1`, plus a CTest registration):

- `tests/systems/valid/NNN_*.alpha` + `.expected`:
  - fixed-width literals/defaults/round-trips (`u8/u16/u32/u64/i8/i16/i32/i64`);
  - **wrap semantics** (`u32` wrap, `i8` wrap, shift wrap, `INT_MIN/-1`);
  - **unsigned division/modulo** and **shifts** (logical/arithmetic, shift-count
    error case in `invalid/`);
  - **conversions** (`u8(300)`, `as` reinterpretation, float->int truncation
    and out-of-range error);
  - **sizeof/_Alignof** for fixed-width and `Arr`/`V`-adjacent expectations;
  - freestanding-build smoke: program compiled via the freestanding path and
    run on the host through a **test shim** that provides `alpha_putc`/
    `alpha_write`/`alpha_panic`/`alpha_exit` and captures output (so CI needs
    no target toolchain). The shim maps output to stdout and panic to a
    non-zero exit + message.
- `tests/systems/invalid/NNN_*.alpha` + `.expected_msg`:
  - out-of-range literal into narrow width (e.g. `u8 x = 300;`);
  - implicit narrowing (`i32 -> u8` assignment) if it is an error per ┬º1.4;
  - shift count >= width (default error mode);
  - unchecked narrowing/float->int out-of-range in checked mode;
  - division/modulo by zero on fixed width (already covered generally; add
    fixed-width twins).
- `tests/systems/aot/` (build-level):
  - emit freestanding C (`--aot-freestanding`), compile with
    `-ffreestanding -nostdlib` (or the documented recipe) and link the runtime
    + shim; assert it builds and runs;
  - assert the emitted C **does not** include `<stdio.h>/<stdlib.h>/...` and
    does not call libc `malloc/printf/exit` (grep the emitted C) ΓÇö a cheap
    "no libc" regression test;
  - optional: run on `qemu-system-<target>` if available (not required for
    CI; guard with `which qemu-system-*`).
- **What tests must verify (acceptance):**
  1. Numeric semantics match ┬º1.4/┬º4/┬º5 exactly (wrap/shift/unsigned divmod/
     conversions) on the **interpreter, VM (`--vm`), and AOT-C** where
     supported ΓÇö parity, per CONTRIBUTING rule 3 (message parity).
  2. Freestanding build succeeds and is libc-free (grep/inspection) and runs
     via the shim with correct output/exit code.
  3. Deterministic output (no ASLR/time dependence); `alpha_now`/`alpha_ticks`
     not asserted to specific values.
  4. Panic/abort path produces the expected message and non-zero exit.
  5. Alignment: `sizeof`/`_Alignof` of fixed-width == expected; a misaligned
     access (if expressible in tests) errors rather than corrupts.
- Runner notes: add `tests/systems/run.sh` (POSIX) and `run_tests.ps1` twin;
  register in CMake (a second `add_test`) and in the docs/testing page. Keep
  the main suite unchanged so the 288/289 count and existing goldens stay green.

---

## 7. Documentation

New/updated files (all under `docs/` unless noted):

- **`docs/SYSTEMS_READINESS.md`** ΓÇö this scope doc; on implementation, promote
  to the reference ("Systems profile: freestanding AOT, fixed-width integers,
  memory model, overflow policy, testing").
- **`docs/LANGUAGE.md`** (bump header to v0.1.254):
  - ┬º2 Types: add fixed-width table (size/align/default), conversion rules,
    narrowing-is-error, `as`/conversion functions.
  - ┬º3 Expressions: unsigned shifts/division/modulo semantics, shift-count rule,
    overflow/wrapping operators and checked mode; `INT_MIN/-1`.
  - ┬º7 Memory & safety: systems memory model (┬º3.2), allocating builtins,
    freestanding entry/exit mapping.
  - ┬º9/CLI: `--aot-freestanding`, firmware entry, profiles (`host`/
    `firmware-wrap`/`firmware-checked`).
  - ┬º10 Grammar: fixed-width types, conversion syntax, annotation sugar.
  - ┬º8 Errors: new messages (narrowing, shift count, checked overflow,
    freestanding panic).
  - Add a short "Freestanding / firmware" subsection cross-linking this doc.
- **`docs/BUILTINS.md`**: add conversion helpers (`to_u8/...`, `as` notes),
  width predicates (if adopted), limits constants (`U8_MAX`, ...),
  `alpha_*` runtime contract (freestanding), and note which are freestanding-safe.
- **`docs/ASSUMPTIONS.md`**: new ┬º"Systems profile assumptions": freestanding
  (no libc), VM-mode default, fixed-width wrap default + checked opt-in,
  shift-count error default, no GC/no ownership in v0.1.254, test shim approach.
- **`docs/COMPILER_VM_ROADMAP.md`**: add a "Systems / Freestanding AOT (v0.1.254)"
  phase before PQC; note WASM host-import vs freestanding-inlined contrast;
  keep "no LLVM/cargo" and "no hand-rolled crypto".
- **`README.md`**: mention systems readiness, the new CLI flag, `tests/systems/`,
  and that firmware targets link an owned runtime (zero deps).
- **`docs/CHANGELOG.md`**: add `## [0.1.254]` entry (Keep-a-Changelog) when
  implemented (CONTRIBUTING rule 4); bump `src/version.h` and `CMakeLists.txt`.
- **Docs site**: `docs/build_docs.ps1` picks up new/edited md; update
  `docs/pages/` fragments (testing/cli) to describe `tests/systems/` and the
  freestanding flag (CONTRIBUTING rule 5: regenerate with
  `powershell -ExecutionPolicy Bypass -File docs\build_docs.ps1`).
- **`CONTRIBUTING.md`**: add a release-checklist item for the systems suite
  (`tests/systems/run.sh` green + freestanding "no libc" grep) and note the
  profile flag/version bump.
- Optional: `docs/LIBRARIES.md` ΓÇö note that pure-Alpa helpers remain valid, but
  OS/network/crypto need target bindings; firmware drivers are host stubs.

---

## 8. Sequencing / milestones

| Milestone | Version | Content | Gate |
|---|---|---|---|
| M0 ΓÇö scope & skeleton | v0.1.254 (this doc) | Freeze types/semantics/profiles; add `tests/systems/` scaffolding + runner; no language change yet | Doc reviewed; runner runs empty suite |
| M1 ΓÇö fixed-width types | v0.1.254 | `u8..u64/i8..i64`, conversions, literal range, narrowing-error; interpreter + VM parity; goldens | `tests/systems/valid`+`invalid` green; `--vm` parity |
| M2 ΓÇö freestanding AOT | v0.1.254/255 | `--aot-freestanding`, owned runtime (allocator/IO/panic/mem), libc-free build; host shim; "no libc" grep | Freestanding build+run green; grep passes |
| M3 ΓÇö overflow profiles & unsigned polish | v0.1.255 | Wrap default (fixed-width), checked operators/flag, shift-count policy, limits constants | M1/M2 still green; checked-mode tests green |
| M4 ΓÇö docs & site | with M1ΓÇôM3 | Promote scope to reference; regenerate site; CHANGELOG/version | Site builds; CONTRIBUTING checklist |

(PQC and ADT/pattern-matching remain later, per `COMPILER_VM_ROADMAP.md`.)

---

## 9. Open questions (decide during M0)

1. `let` keyword: add `let` as `var` alias + `: Type` annotation, or stay
   Alpha-native (`u32 x = 1;`)? (Default: no `let`; honor the user's example
   only if requested.)
2. Freestanding entry: top-statements-then-entry (like host) or entry-only?
3. Shift-count >= width: runtime error (default) vs mask (`--shift-mask`)?
4. Checked arithmetic: operators (`+?` etc.) vs build/profile flag vs both?
5. `int` (legacy 64-bit signed) overflow: keep host behavior (documented) or
   migrate to defined wrap in a later major? (Default: keep.)
6. Memory: bump-only vs opt-in pool for `alpha_alloc_free` in v0.1.254?
   (Default: bump + no-op free; pool later.)
7. Float math in freestanding: require target soft-float, stub it, or gate
   float builtins behind a target flag? (Default: gate/soft-float stub, no
   libc math.)

---

## 10. Acceptance criteria for v0.1.254 (summary)

- Fixed-width types parse, typecheck (shallow, as existing), and run on
  interpreter + VM with matching goldens; narrowing/out-of-range are errors.
- `--aot-freestanding` emits libc-free C that builds with `-ffreestanding
  -nostdlib` against the owned runtime and runs via the host shim with correct
  output/exit code; the "no libc" grep passes.
- Wrap default and checked-mode semantics pinned by tests; unsigned divmod/
  shifts per ┬º4; `INT_MIN/-1` defined.
- `tests/systems/` integrated with `run_tests.sh`/`run_tests.ps1`/CTest and
  CONTRIBUTING checklist; docs updated; CHANGELOG/version bumped; site rebuilt.
- Zero dependencies preserved; no LLVM/crypto changes.