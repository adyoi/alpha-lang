# The Alpha Language Reference (v0.1.253)

Alpha is a **C-like** language. Programs are sequences of statements; functions
are declared with C-style signatures. This document describes the implemented
**subset** precisely. Anything not listed here is not implemented (see
*Limitations* in `ASSUMPTIONS.md`).

---

## 1. Lexical structure

- **Source encoding**: UTF-8 text; keywords/identifiers are ASCII; a leading
  UTF-8 BOM is skipped.
- **Identifiers**: `[A-Za-z_][A-Za-z0-9_]*`.
- **Keywords**: `int float bool string void array func var if else while do for
  return break continue true false const switch case default null in try catch
  throw finally enum import`.
- **C-compatibility aliases** (accepted, mapped to the core or no-ops):
  `_Bool`, `NULL`, `nil`, `char`/`double`/`long`/`short`/`signed`/`unsigned`,
  `static`/`extern`/`volatile`/`auto`/`register`/`inline`/`restrict`/
  `_Thread_local`/`_Atomic`/`_Noreturn`, `_Static_assert`/`static_assert`,
  `sizeof`/`_Alignof`/`typedef`, iso646 `and`/`or`/`not`/`not_eq`.
- **Compile-time macros**: `__LINE__`, `__FILE__`, `__ALPHA__`, `__COUNTER__`,
  `__STDC__`, `__VERSION__` (the version string, e.g. `"0.1.246"`).
- **Comments**: `// line` and `/* block */`. Block comments do not nest.
- **Integers**: `[0-9]+`. 64-bit signed (`long long`); overflow wraps (C
  behavior in practice).
- **Floats**: `1.5`, `1.`, `1e3`, `2.5e-2`. IEEE-754 double.
- **Booleans**: `true`, `false`.
- **Strings**: double-quoted, immutable. Escapes: `\n \t \r \0 \\ \" \' \a \b
  \f \v \xHH \uXXXX \UXXXXXXXX`. Raw backtick strings and `"${expr}"` interpolation are supported (see below).
- **Arrays**: `[expr, expr, ...]`. Trailing comma allowed.
- **Whitespace** between tokens is insignificant.

---

## 2. Types

| Type      | Meaning                                   | Default value |
|-----------|-------------------------------------------|---------------|
| `int`     | 64-bit signed integer                     | `0`           |
| `float`   | IEEE-754 double                           | `0.0`         |
| `bool`    | `true` / `false`                          | `false`       |
| `string`  | immutable UTF-8 string                    | `""`          |
| `array`   | ordered list of values, reference-shared  | `[]`          |
| `struct`  | ordered record of typed fields (v0.1.248) | zero-valued   |
| `func`    | function/builtin value (first-class)      | `nil`         |
| `void`    | function return only                      | -             |

- Array element type is **not** statically tracked; elements may be mixed.
- Array type may be written `array`, `int[]`, `string[]`, etc.; element type is
  accepted syntactically but only array-ness is checked.
- **`null`** (`nil`) is a first-class literal (v0.1.3): `null == null` is
  `true`, `type(null)` is `"nil"`, `is_null(x)`, `to_bool(null)` is `false`,
  `to_string(null)` is `"nil"`, `null` may be an array element or `switch`
  value. **Not** assignable to `int/float/bool/string/array`.
- **Char literals** (v0.1.154): `'a'`, `'\n'`, `'\x41'` etc. produce an `int` (ASCII/byte value).
- **Raw strings** (v0.1.155): backtick `` `...` `` literals preserve content literally (no escapes).
- **String interpolation** (v0.1.159): `"hi ${name}, ${1+2}"` evaluates embedded expressions and converts results to strings.
- **Spread** (v0.1.161): `[1, ...arr]` and `f(...arr, x)` expand arrays into array literals/call args.
- **Anonymous function expressions** (v0.1.165): `var f = func(int x) { return x * 2; };`, **closures since v0.1.247**: they capture their defining environment.

### Type checking (shallow, at runtime)

- `int` requires an `int`; assigning a `float` to an `int` is an **error**.
- `float` requires a `float`, but an `int` is **widened** to `float`.
- `bool` requires `bool`; `string` requires `string`; `array` requires `array`.
- Variables are checked on declaration, assignment, and (for parameters /
  returns) at call boundaries. There is **no separate static type-checking
  pass**.

---

## 3. Expressions

### Literals
integer, float, `true`/`false`, `null`, string, array literal `[a, b, c]`, identifier.

### Operators (C-like precedence, low -> high)

| Prec | Operators                         | Notes                                   |
|------|-----------------------------------|-----------------------------------------|
| 1    | `\|\|` `??` `\|>`                 | `\|\|` short-circuit bool; `??` null-coalesce; `\|>` pipe (v0.1.160) |
| 2    | `&&`                              | short-circuit; yields `bool`            |
| 3    | `\|`                              | bitwise OR (int) (v0.1.140)             |
| 4    | `^`                               | bitwise XOR (int) (v0.1.140)            |
| 5    | `&`                               | bitwise AND (int) (v0.1.140)            |
| 6    | `==` `!=`                         | numeric cross-type; structural arrays; `string`; `bool` |
| 7    | `<` `<=` `>` `>=` `in`            | numeric/string compare; `in` membership (array/string) (v0.1.149) |
| 8    | `<<` `>>` `..` `..=`              | bitwise shift (int); `..`/`..=` range (exclusive/inclusive, int array) (v0.1.150/157) |
| 9    | `+` `-`                           | numeric; `+` strings concat; `+` arrays concat (v0.1.151) |
| 10   | `*` `/` `%`                       | numeric mul/div/mod; string/array repetition with `*` int (v0.1.152); int `/` truncates |
| 11   | `**`                              | exponentiation (right-assoc) (v0.1.147) |
| 12   | unary `!` `-` `~` `+`             | `!` truthiness; `-` negation; `~` bitwise not (int) (v0.1.140) |
| 13   | call `f(...)`, index `a[i]` (neg from end), slice `a[i:j[:k]]` (neg from end), grouping `(...)` | left-assoc postfix |

### Ternary (v0.1.5)

`cond ? a : b` sits **just below `||` and above `=`** (`||` < `?:` < `=`).
Short-circuit: only the chosen branch is evaluated. Right-associative
(`a ? b : c ? d : e` == `a ? b : (c ? d : e)`).

### Null-coalescing (v0.1.39)

`a ?? b` returns `a` unless `a` is `null`/`nil`, else evaluates `b`.
Short-circuit (`b` skipped when `a` non-null); `false`,`0`,`""`,`[]` do NOT
trigger; precedence same as `||`. (`coalesce(...)` builtin also.)
**`a ??= b`** null-coalescing assignment (RHS only if `a` null; `a ?? (a=b)`).
**`a?.[i]`** optional index (`a` null -> `nil`; short-circuit; `?.`, v0.1.41).

### Assignment (lowest precedence, right-associative)

`=`, `+=`, `-=`, `*=`, `/=`, `%=`, `++`, `--`.
Targets: an identifier or an index expression `a[i]`.

**`++` / `--` (v0.1.1):** C-like semantics. Prefix `++x`/`--x` returns the
**new** value; postfix `x++`/`x--` returns the **old** value; the assignable
target (incl. an `a[i]` index expression) is **evaluated exactly once**; works
on `int` and `float`; rejected on `const` and on non-assignable expressions.

Compound assignment `a op= b` (`+= -= *= /= %= &= |= ^= <<= >>= **=`) reads `a`, applies `op`, writes back; `a[i] op= b`
evaluates `a` and `i` **once** (unlike some C compilers; matches `++`/`--`).

Compound `a[i] += x` reads `a[i]`, applies op, writes back. Strings are not
mutable: `s[i] = ...` is an error.

### Truthiness

Conditions accept any value: `false`, `0`, `0.0`, `""`, `nil`, empty array are
falsey; everything else is truthy. (`if`/`while`/`for` conditions.)

### Equality

- numeric: `1 == 1.0` is `true`.
- `string` by content; `bool` by value; `array` **structural** (recursive),
  also `true` for the same array reference; `func` by identity; `nil == nil`.

---

## 4. Statements

```
;                                  empty statement (no-op)
expr;                              expression statement
type name;                         declaration with default
type name = expr;                  declaration with initializer
const type name = expr;            immutable binding (rejects reassignment; shallow)
var name = expr;                   inferred type (v0.1.143); requires initializer
const var name = expr;             const inferred binding (v0.1.143)
type a = 1, b = 2, c;              multi-declarator (v0.1.162)
var [a, b] = expr;                 array destructuring decl (v0.1.164)
var [a, ...rest] = expr;           destructuring rest (v0.1.168)
[a, b] = expr;                     destructuring assignment (v0.1.169)
{ stmt... }                        block (new scope)
if (cond) stmt [else stmt]         else binds to nearest if; `else if` chains
while (cond) stmt
do stmt while (cond) ;             body runs at least once; break/continue ok
switch (expr) { ... }              C-style switch (see below)
for (init; cond; post) stmt        init may be `[const] type name = e;` or expr; cond/post optional
for (name in array) stmt           for-in: iterate array elements (v0.1.4)
for (type name in array) stmt      for-in with element type check
for (i, v in array) stmt           for-in with index (i=int) + value (v0.1.139)
for (type i, type v in array) stmt for-in index+value with type checks
for (c in string) stmt             for-in over string chars (1-char strings) (v0.1.142)
for (i, c in string) stmt          for-in over string with index+char (v0.1.142)
return [expr];                     inside functions
break;                             innermost loop (or end current `switch` case chain)
continue;                          innermost loop (runs `post` in `for`; inside `switch`, targets enclosing loop)
import "path.alpha";               load another Alpha source file (v0.1.137)
```

### `switch` (v0.1.2)

```
switch (expr) {
    case expr: stmt...            ; break optional; C-style fallthrough otherwise
    case expr1, expr2, ...: ...   ; multi-value case (v0.1.153)
    default: stmt...              ; at most one; may appear anywhere
}
```
- `expr` evaluated once; `case` expressions evaluated in order; equality uses
  `==`. No match + no `default` => nothing.
- **C-style fallthrough**: after a case body, control continues to the next
  case unless `break`. Consecutive `case` labels share a body.
- `break` ends the switch; `continue` propagates to an enclosing loop; `return`
  works. Cases share one block scope.

### Scoping

Lexical, block-scoped. Inner blocks may **shadow** outer names.
Hoisted **top-level** functions see **globals** plus their parameters.
Anonymous function expressions and nested (runtime-defined) named
functions **capture their defining environment** (closures, v0.1.247):
calls run in a child of the captured env, so enclosing locals and
parameters are visible; loop bodies get a fresh env per iteration.
Top-level function declarations are **hoisted**: a
function may call another declared later, and recursion/mutual recursion work.

---

### `import` (v0.1.137)

```alpha
import "lib.alpha";
import "utils/math.alpha";
```

- Loads and executes another `.alpha` source file.
- Path is a string literal; relative paths resolve against the importing file's directory (absolute paths are supported).
- A module is loaded once per run (cached by normalized path). Re-importing is a no-op.
- Import cycles are detected and reported as runtime errors.
- Missing/unreadable files and parse errors in imported files are reported as runtime errors.
- Imported top-level declarations/statements execute in the current global environment (simple shared-global model; no namespaces/exports).
- `import` is a statement (typically top-level); it may appear where statements are allowed.

## 5. Functions

- Parameters may have **default values** (v0.1.141): `int f(int a, int b = 10) { ... }`.
  Missing trailing arguments use defaults (evaluated at call time). Required parameters
  cannot follow default parameters.

```
retType name(paramType p1, paramType p2, ...) { body }
```

- `retType`: `int float bool string array func void`.
- Parameters are passed by value; **arrays are reference-shared** (mutations to
  an array argument are visible to the caller).
- `void` functions return nothing; calling one in an expression is an error.
- Non-void functions must `return` a value on every reachable path; otherwise a
  runtime error.
- Arity is checked; argument/return types are checked (shallow).
- `int main() { ... }` optional; called after top-level statements; its `int`
  return becomes the **process exit code**; it takes no arguments.

---

## Structs and methods (v0.1.248)

User-defined record types with ordered, typed fields.

```
struct Point { int x; int y; }
```

- **Fields**: C-style declarations (`type name;` one per line). Field
  types may be any Alpha type, including other structs (nesting).
- **Literals**: `Point{1, 2}` (positional, declaration order) and
  `Point{x: 1, y: 2}` (keyed). Positional and keyed may be mixed, 
  positional values fill the remaining fields in order. Unset fields get
  their type's zero value (`0`, `0.0`, `false`, `""`, `[]`, `nil`).
- **Declarations**: `Point p;` (zero-valued), `Point p = Point{...};`,
  `var p = Point{...};` infers `struct`. Structs are **reference-shared**
  like arrays (assignment/parameters pass the reference; `clone` deep-copies).
- **Fields**: read `p.x`, write `p.x = 5` (coerced to the field type),
  compound `p.x += 1`, `p.x++`/`p.x--`. Nested: `l.b.y`.
- **Equality**: structural (field-by-field, recursive) like arrays.
- **Rendering**: `println(p)` → `Point{x: 1, y: 2}`; `to_json(p)` →
  `{"x":1,"y":2}`; `type(p)` → `"struct"`; `is_struct(p)` → `true`;
  `sizeof`/`_Alignof` report the host `StructValue` size.
- **Methods**: Go-style receiver syntax, 
  `func (p Point) sum() int { return p.x + p.y; }`, desugars at parse
  time to a plain function whose **first parameter is the receiver**,
  registered under the joined name `"Point.sum"`. Call it `p.sum()`
  (receiver prepended) or as a value (`var m = p.sum; m(p)`). A
  func-typed field of the same name wins over the method. Receivers are
  **passed by value** (mutations inside a method do not stick; mutate
  through fields on the caller's variable).
- **Limits (v0.1.248)**: `TYPE_STRUCT` checks accept any struct (field
  types are checked, the struct identity is not); the bytecode VM/AOT
  fall back to the interpreter for struct literals, field access, and
  method calls (enum `Name.MEMBER` access still compiles); no
  pointers/receivers-by-reference; recursive struct fields are allowed
  but zero-initialize to `nil` (no cycles).

## Typed effects (v0.1.251)

A function can declare the error kinds it raises with a `fails` clause:

```alpha
int read_config(string path) fails ConfigError, IoError {
    if (!starts_with(path, "cfg:")) { throw "ConfigError: bad path"; }
    return 42;
}
```

The clause is documentation the runtime enforces. A call to a `fails`
function must be **handled** or **propagated**:

- **Handled**: the call is inside a `try` (the `try/catch` catches it).
- **Propagated**: the calling function declares the same effects, passing
  them up:

```alpha
int load(string path) fails ConfigError, IoError {
    return read_config(path);   // covered: load declares the same effects
}
```

An uncovered call is a runtime error naming the effect:

```text
alpha: runtime error at line N: unhandled effect: read_config may fail
with ConfigError, IoError (call it inside try, or declare the same fails
on the caller)
```

`effects(f)` returns a function's declared kinds as an array:
`effects(read_config)` prints `["ConfigError", "IoError"]`; a function
with no `fails` clause returns `[]`.

**Service injection (`needs`/`provide`, v0.1.252).** A function declares
the services it uses with a `needs` clause; `provide` binds an
implementation:

```alpha
provide greeter = func(string name) { return "Hello, " + name + "!"; };

string report(string name) needs greeter {
    return greeter(name);
}

println(report("Alpha"));   // Hello, Alpha!

provide greeter = func(string name) { return "[test] " + name; };
println(report("Alpha"));   // [test] Alpha
```

At call time each needed service is resolved from the registry and injected
into the call scope; a missing service is a runtime error (`service 'x' is
not provided`). Re-providing rebinds it.

**Limits (v0.1.252)**: enforcement is interpreter-only (the VM/AOT treat
`fails`/`needs`/`provide` as metadata and fall back as usual); error kinds
and service names are bare identifiers (no declared types yet).

## 6. Built-in functions

Variadic where noted. (All are predefined; cannot be shadowed usefully.)

| Builtin | Signature | Description |
|---------|-----------|-------------|
| `print(...)` | any -> void | print args (space-separated), no newline |
| `println(...)` | any -> void | like `print` + `\n`; `println()` empty line |
| `eprint(...)` | any -> void | like `print` to **stderr** (v0.1.4) |
| `eprintln(...)` | any -> void | like `println` to **stderr** (v0.1.4) |
| `format(fmt, ...)` | string, any... -> string | `printf`-style `%s %d %i %f %g %c %%`; no width/precision (v0.1.9) |
| `len(x)` | string/array -> int | length (bytes / element count) |
| `type(x)` | any -> string | `"int" "float" "bool" "string" "array" "func" "nil"` |
| `to_string(x)` | any -> string | render (arrays render like `[1, "a", true]`) |
| `to_int(x)` | int/float/bool/string -> int | truncate float; parse string (error if invalid) |
| `to_float(x)` | int/float/bool/string -> float | widen; parse string |
| `to_bool(x)` | any -> bool | truthiness |
| `to_hex(n)` / `to_bin(n)` / `to_oct(n)` | int -> string | lowercase, no prefix, `-` neg (v0.1.22) |
| `from_hex(s)` | string -> int | optional `+/-`, `0x`, invalid rejected (v0.1.22) |
| `to_base(n, base)` / `from_base(s, base)` | ... -> ... | base `2..36`, `0-9a-z` (v0.1.23) |
| `to_json(v)` | any -> string | JSON render; escaped strings; `func`->`null`; no inf/nan (v0.1.23) |
| `from_json(s)` | string -> any | JSON parse; `null`/`bool`/`int`/`float`/`string`/`array`; invalid->error; **object -> `[[key,value],...]`** (v0.1.24, v0.1.25) |
| `to_json_object(pairs)` | array -> string | `[[key,value],...]`->JSON object (v0.1.26) |
| `lookup(a, key)` / `has_key(a, key)` | array, any -> ... | `[key,value]` lookup (v0.1.26) |
| `keys(a)` / `values(a)` | array -> array | for `[key,value]` arrays (v0.1.26) |
| `push(a, v)` | array, any -> void | append in place |
| `pop(a)` | array -> any | remove & return last (error if empty) |
| `shift(a)` | array -> any | remove & return first (error if empty) (v0.1.174) |
| `unshift(a, ...v)` | array, any... -> void | prepend values (v0.1.174) |
| `range(n)` | int -> array | `[0, 1, ..., n-1]` |
| `range(start, end)` | int, int -> array | `[start, end)` step `1` (v0.1.8) |
| `range(start, end, step)` | int, int, int -> array | `step != 0`; `step` sign picks direction; empty if can't advance (v0.1.8) |
| `substring(s, start, len)` | string, int, int -> string | bounds-clamped |
| `contains(s, sub)` | string, string -> bool | substring test |
| `split(s, sep)` | string, string -> array | `sep` non-empty |
| `join(a, sep)` | array, string -> string | elements rendered |
| `trim(s)` | string -> string | strip leading/trailing whitespace |
| `trim_left(s)` / `trim_right(s)` | string -> string | strip leading / trailing whitespace (v0.1.7) |
| `capitalize(s)` | string -> string | first char upper + rest lower (v0.1.8) |
| `title(s)` | string -> string | capitalize each word, lower rest (v0.1.22) |
| `is_even(n)` / `is_odd(n)` | int -> bool | (v0.1.9) |
| `upper(s)` / `lower(s)` | string -> string | ASCII case |
| `replace(s, from, to)` | string, string, string -> string | `from` non-empty |
| `replace(a, old, new)` | array, any, any -> array | replace **all** `==`; new array (v0.1.20) |
| `replace_once(s, from, to)` | string, string, string -> string | replace **first**; `from` non-empty (v0.1.21) |
| `split_once(s, sep)` | string, string -> array | `[before, after]` at first `sep`, else `[s]`; `sep` non-empty (v0.1.21) |
| `lines(s)` | string -> array | split `\n`, tolerate `\r\n`, no trailing empty (v0.1.21) |
| `words(s)` | string -> array | split on runs of whitespace (v0.1.21) |
| `starts_with(s, prefix)` | string, string -> bool | |
| `ends_with(s, suffix)` | string, string -> bool | |
| `index_of(s, sub)` | string, string -> int | byte index or `-1` |
| `index_of(a, v)` | array, any -> int | element index or `-1` (v0.1.2) |
| `repeat(x, n)` | string/array, int -> same type | string or array repeated (array form v0.1.171) |
| `reverse(a)` | array -> array \| string -> string | new reversed array, or byte-reversed string (v0.1.4) |
| `slice(a, start, end)` | array, int, int -> array | new sub-array `[start, end)`, clamped |
| `slice(s, start, end)` | string, int, int -> string | byte-wise `[start, end)`, clamped (v0.1.6) |
| `ord(s)` | string -> int | byte value of first char; error if empty (v0.1.6) |
| `chr(n)` | int -> string | 1-char string for byte `n` in `1..255` (v0.1.6) |
| `pad_left(s, width, pad)` / `pad_right(s, width, pad)` | string, int, string -> string | tile `pad` to `width`; no-op if `width<=len` (v0.1.6) |
| `flatten(a)` | array -> array | one-level flatten of nested arrays into new array (v0.1.6) |
| `flatten_deep(a)` | array -> array | recursive flatten (v0.1.27) |
| `clone(a)` | any -> any | deep copy; arrays recursive; strings immutable; funcs shared (v0.1.27) |
| `nth(a, i)` / `get(a, i, default)` | array, int, ... -> any | element or `null` / `default` (v0.1.27) |
| `coalesce(...)` | any... -> any | first non-`null`, else `null` (v0.1.28) |
| `is_empty(x)` | any -> bool | `""`/`[]`/`null` (v0.1.28) |
| `is_blank(s)` | string -> bool | empty or whitespace-only (v0.1.28) |
| `take(a, n)` / `drop(a, n)` | array, int -> array | first `n` / skip `n`; new array (v0.1.11) |
| `shuffle(a)` | array -> array | shuffled copy (Fisher-Yates + `rand`); deterministic after `srand` (v0.1.11) |
| `pick(a)` | array -> any | random element; error if empty (v0.1.11) |
| `chunk(a, size)` | array, int -> array | split into sub-arrays of `size`; `size>0`; new arrays (v0.1.11) |
| `zip(a, b)` | array, array -> array | `[a[i], b[i]]`, `min(len)`; new arrays (v0.1.12) |
| `enumerate(a)` | array -> array | `[index, value]` (v0.1.12) |
| `frequencies(a)` | array -> array | `[value, count]`, first-occurrence order, `==` (v0.1.12) |
| `map(a, f)` | array, func -> array | `f(elem)->v`, new array (v0.1.13) |
| `filter(a, pred)` | array, func -> array | `pred(elem)->bool`, new array (v0.1.13) |
| `reduce(a, f, init)` | array, func, any -> any | `acc=f(acc,elem)` (v0.1.13) |
| `apply(f, args)` | func, array -> any | call `f` with args from array (v0.1.13) |
| `find(a, pred)` | array, func -> any | first matching element, else `null` (v0.1.14) |
| `find_index(a, pred)` | array, func -> int | first matching index, else `-1` (v0.1.14) |
| `any(a, pred)` / `some(a, pred)` | array, func -> bool | any (empty -> `false`) (v0.1.14; `some` v0.1.38) |
| `all(a, pred)` / `every(a, pred)` | array, func -> bool | all (empty -> `true`) (v0.1.14; `every` v0.1.38) |
| `none(a, pred)` | array, func -> bool | true when no element matches (v0.1.38) |
| `count_if(a, pred)` | array, func -> int | number of elements where `pred` is truthy (v0.1.38) |
| `for_each(a, f)` | array, func -> nil | calls `f(elem)` for side effects (v0.1.38) |
| `identity(x)` | any -> any | (v0.1.14) |
| `reject(a, pred)` | array, func -> array | inverse of `filter` (v0.1.15) |
| `partition(a, pred)` | array, func -> array | `[matching, non_matching]` (v0.1.15) |
| `flat_map(a, f)` | array, func -> array | `map` then one-level `flatten` (v0.1.15) |
| `sort_by(a, keyfunc)` | array, func -> array | order by keyfunc; keys all num or all string; stable (v0.1.15) |
| `take_while(a, pred)` / `drop_while(a, pred)` | array, func -> array | take/drop while `pred` true (v0.1.16) |
| `min_by(a, keyfunc)` / `max_by(a, keyfunc)` | array, func -> any | element with min/max numeric key; error if empty (v0.1.16) |
| `group_by(a, keyfunc)` | array, func -> array | `[[key, [elems...]], ...]`, first-occurrence (v0.1.17) |
| `count_by(a, keyfunc)` | array, func -> array | `[[key, count], ...]` (v0.1.17) |
| `pairwise(a)` | array -> array | `[[a0,a1],[a1,a2],...]` (v0.1.17) |
| `scan(a, f, init)` | array, func, any -> array | running reduce `[init, acc1, ...]` (v0.1.17) |
| `rotate(a, n)` | array, int -> array | rotate left `n mod len` (v0.1.18) |
| `swap(a, i, j)` | array, int, int -> void | mutating swap; bounds-checked (v0.1.18) |
| `interleave(a, b)` | array, array -> array | alternate then append rest (v0.1.18) |
| `window(a, size)` | array, int -> array | sliding window; `size>0` (v0.1.18) |
| `compact(a)` | array -> array | drop `null`/`nil` (v0.1.19) |
| `cartesian(a, b)` | array, array -> array | all `[x, y]` pairs (v0.1.19) |
| `transpose(a)` | array -> array | transpose array-of-arrays; ragged padded `null` (v0.1.19) |
| `update(a, i, f)` | array, int, func -> void | mutating `a[i]=f(a[i])`; bounds-checked (v0.1.19) |
| `set(a, i, v)` | array, int, any -> void | mutating `a[i]=v`; bounds-checked (v0.1.20) |
| `remove_value(a, v)` | array, any -> bool | remove first `==`; (v0.1.20) |
| `includes(a, v)` | array, any -> bool | elementwise equality |
| `sort(a)` | array -> array | new sorted array; numbers numeric or strings lexicographic |
| `concat(a, b)` | array, array -> array | new concatenated array (v0.1.3) |
| `sum(a)` | array -> number | numeric sum; `int` if all `int`, `float` if any `float`, `0` empty (v0.1.3) |
| `product(a)` | array -> number | numeric product; `int` if all `int`, `float` if any `float`, `1` empty (v0.1.7) |
| `average(a)` | array -> float | numeric mean; empty->error (v0.1.29) |
| `median(a)` | array -> float | sorted middle; even->avg two middle; empty->error (v0.1.29) |
| `variance(a)` | array -> float | population variance; empty->error (v0.1.31) |
| `stdev(a)` | array -> float | population standard deviation; empty->error (v0.1.31) |
| `mode(a)` | array -> any | most frequent `==`; ties first-occurrence; empty->error (v0.1.32) |
| `sample_variance(a)` / `sample_stdev(a)` | array -> float | sample (n-1); `len>=2` (v0.1.33) |
| `percentile(a, p)` | array, number -> float | `p` `0..100`, linear interp; empty->error (v0.1.33) |
| `iqr(a)` | array -> float | Q3-Q1 (v0.1.34) |
| `zscore(a)` | array -> array | `(x-mean)/stdev` population; `stdev=0`->zeros (v0.1.34) |
| `normalize(a)` | array -> array | min-max `(x-min)/(max-min)`; `max==min`->zeros (v0.1.34) |
| `count(a, v)` | array, any -> int | number of elements `== v` (v0.1.7) |
| `unique(a)` | array -> array | new array, first-occurrence order, `==` (v0.1.7) |
| `is_null(x)` | any -> bool | `x` is `null`/`nil` (v0.1.3) |
| `is_int(x)` / `is_float(x)` / `is_bool(x)` / `is_string(x)` / `is_array(x)` / `is_func(x)` / `is_struct(x)` | any -> bool | type predicate (v0.1.7; `is_struct` v0.1.248) |
| `first(a)` / `last(a)` | array -> any | first/last element; error if empty (v0.1.5) |
| `insert(a, i, v)` | array, int, any -> void | insert `v` at `i`, shift right; mutating; `i` clamped `[0,len]` (v0.1.5) |
| `remove(a, i)` | array, int -> any | remove & return element `i`, shift left; mutating; bounds-checked (v0.1.5) |
| `abs(x)` | number -> number | |
| `min(...)` / `max(...)` | number... (n>=1) -> number | variadic (v0.1.10); `int` if all `int`, `float` otherwise |
| `clamp(x, lo, hi)` | number, number, number -> number | |
| `lerp(a, b, t)` | number, number, number -> float | linear interpolation `a + (b-a)*t` (v0.1.167) |
| `sqrt(x)` | number -> float | error if `x < 0` |
| `pow(a, b)` | number, number -> float | |
| `floor(x)` / `ceil(x)` / `round(x)` | number -> float | |
| `round(x, n)` | number, int -> float | `round(x)` + `round(x, digits)` (v0.1.30) |
| `to_fixed(x, n)` | number, int -> string | `n` decimals, `n>=0` (v0.1.30) |
| `trunc(x)` | number -> float | drop fractional part (v0.1.9) |
| `rand()` | -> float | `[0, 1)` (v0.1.10) |
| `rand_int(lo, hi)` | int, int -> int | `[lo, hi)`; error `lo >= hi` (v0.1.10) |
| `srand(seed)` | int -> void | seed C PRNG; deterministic reset (v0.1.10) |
| `sign(x)` | number -> int | `-1` / `0` / `1` (v0.1.8) |
| `gcd(a, b)` / `lcm(a, b)` | int, int -> int | non-negative; `gcd(0,0)=0`, `lcm(0,x)=0` (v0.1.8) |
| `assert(cond[, msg])` | bool[, string] -> void | runtime error if falsey |
| `assert_eq(a, b)` | any, any -> void | runtime error if not equal |
| `read_line()` | -> string | read one line from stdin (no `\n`) |
| `read_file(path)` | string -> string | file contents; error if cannot open (v0.1.35) |
| `write_file(path, content)` | string, string -> bool | create/truncate; `bool` (v0.1.35) |
| `append_file(path, content)` | string, string -> bool | append; `bool` (v0.1.35) |
| `file_exists(path)` | string -> bool | (v0.1.35) |
| `read_lines(path)` | string -> array | file lines; error if cannot open (v0.1.35) |
| `args()` | -> array | CLI args after the file (strings) |
| `cwd()` | -> string | current working directory |
| `now()` | -> int | epoch seconds (`time(NULL)`) |
| `exit(code)` | int -> ! | exit process immediately |
| `win32_msgbox(title, text)` | string, string -> void | Windows message box; error elsewhere (v0.1.175) |
| `win32_shell_open(path)` | string -> void | open path via Windows shell; error elsewhere (v0.1.175) |

---

## 7. Memory & safety

- **No manual memory management.** No `malloc`/`free`, no pointers, no null
  deref. Everything lives in an arena freed once when the program ends.
- **No undefined behavior** in safe Alpha code. Integer division/modulo by zero,
  array/string index out of bounds, type mismatch, calling a non-function,
  wrong arity, use of undeclared/unassigned names, `return` outside a function,
  `break`/`continue` outside a loop, missing return, all are **runtime errors**
  (not silent corruption). Integer overflow follows the host C compiler (not
  trapped in this subset).
- **Immutable strings**; **bounds-checked** indexing; strings/arrays copied
  where it matters.

---

## 8. Errors

- **Lexical errors**: `file:line:col: parse error: ...`.
- **Parse errors**: `file:line:col: parse error: ...`.
- **Runtime errors**: `alpha: runtime error at line N: ...` (stderr, exit 1).
- **Exceptions (v0.1.36)**: `try { } catch (e) { }`, `throw e;`. Nested innermost;
  `e` = message `string`. **Uncaught** -> stderr + exit 1.
  **`finally`** (v0.1.42): optional `try {} catch{} finally {}`, always runs.
  try/catch/throw/finally; `enum` (v0.1.37, v0.1.42); `typedef` (v0.1.43); `sizeof` (v0.1.44); empty statement `;` (v0.1.45); C-style hex literals `0x`/`0X` (v0.1.46); C11 integer suffixes `u`/`l`/`ll` (v0.1.47); C11 `_Alignof` (v0.1.48); C11 `_Bool` (v0.1.49); C-style `NULL` alias (v0.1.50); C11 `_Noreturn` (v0.1.51); `nil` alias (v0.1.52); `inline` (v0.1.53); C11 `_Thread_local` (v0.1.54); C11 `_Atomic` (v0.1.55); C `static` (v0.1.56); C `register` (v0.1.57); binary literals `0b`/`0B` (v0.1.58); C `volatile` (v0.1.59); C `extern` (v0.1.60); C `auto` (v0.1.61); C99 `__func__` (v0.1.62); C `__LINE__` (v0.1.63); octal literals `0o`/`0O` (v0.1.64); `_Static_assert` (v0.1.65); `char` alias (v0.1.66); `double`/`long` aliases (v0.1.67); `short`/`signed`/`unsigned` (v0.1.68); C99 `restrict` (v0.1.69); C `__FILE__` (v0.1.70); `__FUNCTION__`/`__PRETTY_FUNCTION__` (v0.1.71); `__ALPHA__` (v0.1.72); iso646 `and`/`or`/`not` (v0.1.73), `not_eq` (v0.1.74); `__COUNTER__` (v0.1.78); digit separators `_` (v0.1.79); unary plus (v0.1.80); `__STDC__` (v0.1.81); shebang `#!` (v0.1.82); `getenv` (v0.1.83); `hex`/`bin`/`oct`/`unhex` aliases (v0.1.84); `is_alpha`/`is_digit`/`is_space`/`is_alnum` (v0.1.85); `is_upper`/`is_lower` (v0.1.86); `chars` (v0.1.87); `count` on strings (v0.1.88); `ltrim`/`rtrim` (v0.1.89); `contains` on arrays (v0.1.90); `str` alias (v0.1.91); `is_numeric` (v0.1.92); `ascii` alias (v0.1.93); `last_index_of` (v0.1.94); `swapcase` (v0.1.95); `empty` alias (v0.1.96); `head` alias (v0.1.97); `size` alias (v0.1.98); `puts` alias (v0.1.99); `is_positive`/`is_negative`/`is_zero` (v0.1.100); `contains_key` alias (v0.1.101); `panic` (v0.1.102); `echo`/`warn` aliases (v0.1.103); `boolean`/`integer`/`number` (v0.1.104); `append` alias (v0.1.105); `is_nil` alias (v0.1.106); `is_number` (v0.1.107); `is_boolean` alias (v0.1.108); `is_list` alias (v0.1.109); `is_function` alias (v0.1.110); `strip` alias (v0.1.111); `lstrip`/`rstrip` aliases (v0.1.112); `is_integer` alias (v0.1.113); `is_str` alias (v0.1.114); `lowercase`/`uppercase` aliases (v0.1.115); `is_num` alias (v0.1.116); `avg` alias (v0.1.117); `typeof` alias (v0.1.118); `randint` alias (v0.1.119); `get_env` alias (v0.1.120); `index` alias (v0.1.121); `has` alias (v0.1.122); `is_none` alias (v0.1.123); `sorted` alias (v0.1.124); `reversed` alias (v0.1.125); `uniq` alias (v0.1.126); `strlen` alias (v0.1.127); `remove_at` alias (v0.1.128); `substr` alias (v0.1.129); `startswith`/`endswith` aliases (v0.1.130); `to_upper`/`to_lower` aliases (v0.1.131); `to_str` alias (v0.1.132); `parse_int`/`parse_float` aliases (v0.1.133); `parse_bool` alias (v0.1.134); `stringify` alias (v0.1.135); `rfind` alias (v0.1.136); trailing comma in array literals (v0.1.75); trailing comma in params/calls (v0.1.76); trailing comma in enums (v0.1.77)
- A program that can't be opened: `alpha: cannot open '...'` (exit 2).
- Usage error (no file): prints usage (exit 2).

---

## 9. Entry point & CLI

```
alpha <file.alpha> [args...]
```
Top-level statements run first (in order), then `int main()` if defined.
`args()` returns the `args...`. `main`'s `int` return sets exit code.

---

## 10. Grammar (EBNF sketch)

```
program      = { stmt } ;
stmt         = block | if | while | doWhile | for | switch | return | break | continue
             | funcDecl | varDecl | exprStmt ;
block        = "{" { stmt } "}" ;
switch       = "switch" "(" expr ")" "{" { caseClause } "}" ;
caseClause   = ( "case" expr ":" | "default" ":" ) { stmt } ;
funcDecl     = type IDENT "(" [ param { "," param } ] ")" block ;
param        = type IDENT ;
varDecl      = [ "const" ] type IDENT [ "=" expr ] ";" ;
type         = ("int"|"float"|"bool"|"string"|"array"|"func"|"void") [ "[]" ]
             | ("int"|"float"|"bool"|"string") "[" "]" ;   (* array spellings *)
if           = "if" "(" expr ")" stmt [ "else" stmt ] ;
while        = "while" "(" expr ")" stmt ;
doWhile      = "do" stmt "while" "(" expr ")" ";" ;
for          = "for" "(" [forInit] ";" [expr] ";" [expr] ")" stmt ;
forInit      = varDeclNoSemi | expr ;
forIn        = "for" "(" [type] IDENT "in" expr ")" stmt ;   (* disambiguated from `for` by backtracking *)
return       = "return" [ expr ] ";" ;
exprStmt     = expr ";" ;

expr         = assign ;
assign       = or [ ("="|"+="|"-="|"*="|"/="|"%="|"&="|"|="|"^="|"<<="|">>="|"**="|"??=") assign ]
             | or ("++"|"--") | ("++"|"--") unary ;   (* prefix handled in unary *)
or           = and { "||" and } ;
and          = equality { "&&" equality } ;
equality     = relational { ("=="|"!=") relational } ;
relational   = additive { ("<"|"<="|">"|">=") additive } ;
additive     = multiplicative { ("+"|"-") multiplicative } ;
multiplicative = unary { ("*"|"/"|"%") unary } ;
unary        = ("!"|"-") unary | ("++"|"--") unary | postfix ;
postfix      = primary { call | index } ;
call         = "(" [ expr { "," expr } ] ")" ;
index        = "[" expr "]" ;
primary      = INT | FLOAT | STRING | "true" | "false" | IDENT
             | "(" expr ")" | "[" [ expr { "," expr } ] "]" ;
```



















































