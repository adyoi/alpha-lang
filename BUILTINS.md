# Alpha Builtins

Reference generated from the builtin table in `src/interp.c` (204 distinct builtins, 260 names including aliases).

Arity is the number of arguments; **variadic** means the builtin accepts a variable count.

| Builtin | Aliases | Arity |
|---|---|---|
| `abs` |  | 1 |
| `acos` |  | 1 |
| `all` | every | 2 |
| `any` | some | 2 |
| `append_file` |  | 2 |
| `apply` |  | 2 |
| `args` |  | 0 |
| `asin` |  | 1 |
| `assert` |  | variadic |
| `assert_eq` |  | 2 |
| `atan` |  | 1 |
| `atan2` |  | 2 |
| `average` | avg | 1 |
| `capitalize` |  | 1 |
| `cartesian` |  | 2 |
| `cbrt` |  | 1 |
| `ceil` |  | 1 |
| `chars` |  | 1 |
| `chr` |  | 1 |
| `chunk` |  | 2 |
| `clamp` |  | 3 |
| `clone` |  | 1 |
| `coalesce` |  | variadic |
| `compact` |  | 1 |
| `concat` |  | 2 |
| `contains` | has | 2 |
| `cos` |  | 1 |
| `cosh` |  | 1 |
| `count` |  | 2 |
| `count_by` |  | 2 |
| `count_if` |  | 2 |
| `cwd` |  | 0 |
| `drop` |  | 2 |
| `drop_while` |  | 2 |
| `effects` |  | 1 |
| `ends_with` | endswith | 2 |
| `enumerate` |  | 1 |
| `eprint` |  | variadic |
| `eprintln` | warn | variadic |
| `exit` |  | 1 |
| `exp` |  | 1 |
| `file_exists` |  | 1 |
| `filter` |  | 2 |
| `find` |  | 2 |
| `find_index` |  | 2 |
| `first` | head | 1 |
| `flat_map` |  | 2 |
| `flatten` |  | 1 |
| `flatten_deep` |  | 1 |
| `floor` |  | 1 |
| `fmod` |  | 2 |
| `for_each` |  | 2 |
| `format` |  | variadic |
| `frequencies` |  | 1 |
| `from_base` |  | 2 |
| `from_hex` | unhex | 1 |
| `from_json` |  | 1 |
| `gcd` |  | 2 |
| `get` |  | 3 |
| `getenv` | get_env | 1 |
| `group_by` |  | 2 |
| `has_key` | contains_key | 2 |
| `hypot` |  | 2 |
| `identity` |  | 1 |
| `includes` |  | 2 |
| `index_of` | index | 2 |
| `insert` |  | 3 |
| `interleave` |  | 2 |
| `iqr` |  | 1 |
| `is_alnum` |  | 1 |
| `is_alpha` |  | 1 |
| `is_array` | is_list | 1 |
| `is_blank` |  | 1 |
| `is_bool` | is_boolean | 1 |
| `is_digit` |  | 1 |
| `is_empty` | empty | 1 |
| `is_even` |  | 1 |
| `is_float` |  | 1 |
| `is_func` | is_function | 1 |
| `is_int` | is_integer | 1 |
| `is_lower` |  | 1 |
| `is_negative` |  | 1 |
| `is_null` | is_nil, is_none | 1 |
| `is_number` | is_num | 1 |
| `is_numeric` |  | 1 |
| `is_odd` |  | 1 |
| `is_positive` |  | 1 |
| `is_space` |  | 1 |
| `is_string` | is_str | 1 |
| `is_struct` |  | 1 |
| `is_upper` |  | 1 |
| `is_zero` |  | 1 |
| `isqrt` |  | 1 |
| `join` |  | 2 |
| `keys` |  | 1 |
| `last` |  | 1 |
| `last_index_of` | rfind | 2 |
| `lcm` |  | 2 |
| `len` | size, strlen | 1 |
| `lerp` |  | 3 |
| `lines` |  | 1 |
| `log` |  | 1 |
| `log10` |  | 1 |
| `log2` |  | 1 |
| `lookup` |  | 2 |
| `lower` | lowercase, to_lower | 1 |
| `map` |  | 2 |
| `max` |  | variadic |
| `max_by` |  | 2 |
| `median` |  | 1 |
| `min` |  | variadic |
| `min_by` |  | 2 |
| `mode` |  | 1 |
| `none` |  | 2 |
| `normalize` |  | 1 |
| `now` |  | 0 |
| `nth` |  | 2 |
| `ord` | ascii | 1 |
| `pad_left` |  | 3 |
| `pad_right` |  | 3 |
| `pairwise` |  | 1 |
| `panic` |  | 1 |
| `partition` |  | 2 |
| `percentile` |  | 2 |
| `pick` |  | 1 |
| `pop` |  | 1 |
| `pow` |  | 2 |
| `print` |  | variadic |
| `println` | puts, echo | variadic |
| `product` |  | 1 |
| `push` | append | variadic |
| `rand` |  | 0 |
| `rand_int` | randint | 2 |
| `range` |  | variadic |
| `read_file` |  | 1 |
| `read_line` |  | 0 |
| `read_lines` |  | 1 |
| `reduce` |  | 3 |
| `reject` |  | 2 |
| `remove` | remove_at | 2 |
| `remove_value` |  | 2 |
| `repeat` |  | 2 |
| `replace` |  | 3 |
| `replace_once` |  | 3 |
| `reverse` | reversed | 1 |
| `rotate` |  | 2 |
| `round` |  | variadic |
| `sample_stdev` |  | 1 |
| `sample_variance` |  | 1 |
| `scan` |  | 3 |
| `set` |  | 3 |
| `shift` |  | 1 |
| `shuffle` |  | 1 |
| `sign` |  | 1 |
| `sin` |  | 1 |
| `sinh` |  | 1 |
| `slice` |  | 3 |
| `sort` | sorted | 1 |
| `sort_by` |  | 2 |
| `split` |  | 2 |
| `split_once` |  | 2 |
| `sqrt` |  | 1 |
| `srand` |  | 1 |
| `starts_with` | startswith | 2 |
| `stdev` |  | 1 |
| `substring` | substr | 3 |
| `sum` |  | 1 |
| `swap` |  | 3 |
| `swapcase` |  | 1 |
| `take` |  | 2 |
| `take_while` |  | 2 |
| `tan` |  | 1 |
| `tanh` |  | 1 |
| `title` |  | 1 |
| `to_base` |  | 2 |
| `to_bin` | bin | 1 |
| `to_bool` | boolean, parse_bool | 1 |
| `to_fixed` |  | 2 |
| `to_float` | number, parse_float | 1 |
| `to_hex` | hex | 1 |
| `to_int` | integer, parse_int | 1 |
| `to_json` |  | 1 |
| `to_json_object` |  | 1 |
| `to_oct` | oct | 1 |
| `to_string` | str, to_str, stringify | 1 |
| `transpose` |  | 1 |
| `trim` | strip | 1 |
| `trim_left` | ltrim, lstrip | 1 |
| `trim_right` | rtrim, rstrip | 1 |
| `trunc` |  | 1 |
| `type` | typeof | 1 |
| `unique` | uniq | 1 |
| `unshift` |  | variadic |
| `update` |  | 3 |
| `upper` | uppercase, to_upper | 1 |
| `values` |  | 1 |
| `variance` |  | 1 |
| `win32_msgbox` |  | 2 |
| `win32_shell_open` |  | 1 |
| `window` |  | 2 |
| `words` |  | 1 |
| `write_file` |  | 2 |
| `zip` |  | 2 |
| `zscore` |  | 1 |

Platform builtins: `win32_msgbox` and `win32_shell_open` are available on Windows builds only. `cwd()` and `now()` work on all platforms (`getcwd`/`_getcwd`, `time`). `rand()` is seeded from the clock on first use unless `srand()` was called.

## Crypto / PQC (FIPS 202, zero-dep)

| Name | Aliases | Arity |
|---|---|---:|
| `sha3_256` |  | 1 |
| `sha3_512` |  | 1 |
| `shake256` |  | 2 |

## Networking (zero-dep, WinSock2/POSIX)

| Name | Aliases | Arity |
|---|---|---:|
| `tcp_connect` |  | 2 |
| `tcp_listen` |  | 2 |
| `tcp_accept` |  | 1 |
| `tcp_send` |  | 2 |
| `tcp_recv` |  | 2 |
| `tcp_close` |  | 1 |
| `udp_socket` |  | 0 |
| `udp_bind` |  | 3 |
| `udp_sendto` |  | 4 |
| `udp_recvfrom` |  | 2 |
| `dns_resolve` |  | 1 |

## System / Config

| Name | Aliases | Arity |
|---|---|---:|
| `env` |  | 1 |

## Time / Concurrency helpers

| Name | Aliases | Arity |
|---|---|---:|
| `clock_ms` |  | 0 |
| `sleep_ms` |  | 1 |

## Process concurrency (OS processes)

| Name | Aliases | Arity |
|---|---|---:|
| `proc_run` |  | 1 |
| `proc_spawn` |  | 1 |
| `proc_wait` |  | 1 |
| `proc_poll` |  | 1 |

## C interop (FFI, OS loader)

| Name | Aliases | Arity |
|---|---|---:|
| `c_open` |  | 1 |
| `c_close` |  | 1 |
| `c_sym` |  | 2 |
| `c_call_int` |  | variadic |
| `c_call_double` |  | variadic |
| `c_call_string` |  | 2 |
| `c_dlerror` |  | 0 |
| `c_call(sig, sym, ...)` |  | variadic |

Notes:
- C FFI uses the OS dynamic loader only (`LoadLibrary`/GetProcAddress on Windows, `dlopen`/dlsym on POSIX). No external dependency is added to core.
- `c_open(path)` resolution order: exact path → `alpha.deps` (cwd) → ext probing (`.dll`/`.so`/`lib*.so`/`.dylib`/`.lib`) → `ALPHA_LIB_PATH`. Import fallback scans `./deps, ./libs, cwd/deps, cwd/libs, ALPHA_PATH`.
- `c_call_int(sym, ...)` passes up to 6 integer/pointer-ish args; `c_call_double` passes up to 4 numeric args.
- `c_call(sig, sym, ...)`: generic ABI where `sig` is a string like `"is"` (return `i`, first arg `s`) or `"diii"` (return double, three ints). Supported type chars: `i`=int64, `d`=double, `s`=string/pointer, `v`=void. Arg limit: up to 6 integer args and 4 double args. `ret='v'` returns nil.
- Networking builtins are available on platforms with WinSock2/POSIX sockets.

## WASM host import (sandbox)

| Name | Aliases | Arity |
|---|---|---|
| `sha3_256` |  | 1 |
| `sha3_512` |  | 1 |
| `shake256` |  | 2 |
| `clock_ms` |  | 0 |
| `sleep_ms` |  | 1 |
| `env` |  | 1 |

Alpha WASM module (`alpha --wasm`) imports SHA3 primitives from the host sandbox (`host.sha3_256_hex`, `host.sha3_512_hex`, `host.shake256_hex`). A standalone WASM port lives in `web/sha3_port.wat` with JS glue `web/sha3_host.js` for browser/Node runtimes. Socket/FFI/proc host builtins are unavailable inside sandboxed WASM; pure-WAT SHA3 emulation is available via `web/sha3_port.wat`.
