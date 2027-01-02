# Alpha FFI / C Dependencies (minimal spec)

Status: **draft / minimal implemented** (loader + call helpers). Core stays zero-dep (C11 + OS loader).

## Runtime (implemented)

Builtins:
- `c_open(path) -> int` handle (0 on failure)
- `c_sym(handle, name) -> int` symbol handle (0 on failure)
- `c_call_int(sym, ...args) -> int` (up to 6 int/pointer-ish args)
- `c_call_double(sym, ...args) -> float` (up to 4 numeric args)
- `c_call_string(sym, string) -> string`
- `c_close(handle) -> int`
- `c_dlerror() -> string`

`c_open` resolution:
1. exact path
2. `alpha.deps` manifest in cwd (`name = path`)
3. if bare filename (no extension): also try `.dll` (Windows) / `.so`, `lib*.so`, `.dylib`, `lib*.dylib` (POSIX)
4. search `ALPHA_LIB_PATH` entries (`;` on Windows, `:` on POSIX)

## Manifest (planned, simple)

`alpha.deps` (planned):

```
[c]
sqlite3 = "sqlite3"
mylib = "./deps/libmylib.dll"
```

Planned declaration form (future):

```
extern c int sqlite3_open(string, ptr);
```

## FFI Struct Layout (planned)

`c_struct_def(name, fields[])` - Register a struct layout for FFI calls. Fields are (name, type) pairs; types: `i8`, `i16`, `i32`, `i64`, `f32`, `f64`, `str`, `ptr`.

`c_struct_offset(handle, field_name)` - Get byte offset of a field. Returns -1 if not found.

Example:
```
c_struct_def("Point", [("x", "i32"), ("y", "i32")]);
c_struct_offset(Point, "x");  // 0
c_struct_offset(Point, "y");  // 4
```

## Safety notes

- FFI calls are unsafe by nature (native ABI). Wrong signatures can crash.
- Keep core dependency-free; C deps are opt-in per project.