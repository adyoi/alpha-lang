# Alpha benchmarks

Small programs used to compare the three execution paths:

- `fib.alpha` - recursive calls
- `loop_sum.alpha` - tight numeric loop
- `strings.alpha` - array/string building

Run them with:

```powershell
powershell -ExecutionPolicy Bypass -File benchmarks/run_benchmarks.ps1
# options: -Alpha build\alpha.exe  -Runs 5
```

The runner reports the **median** of `-Runs` runs (default 5, one warm-up run
excluded) for the interpreter, the bytecode VM (`--vm`), and the AOT-C path
(when `gcc` is available), plus the interpreter startup baseline so short
benchmarks can be read in context. Example on a loaded reference machine:

```
alpha benchmarks  (Alpha 0.1.237, median of 3 runs)
program       interp ms        vm ms     aot-C ms
--------------------------------------------------
fib                 573          300          252
loop_sum            805          375          619
strings             410          312          423
--------------------------------------------------
interpreter startup baseline: 244 ms (included in the interp/vm numbers)
```

Numbers vary a lot with machine load; use them for relative comparison only,
and prefer more runs on a quiet machine.
