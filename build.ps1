param([string]$CC = "gcc")
$ErrorActionPreference = "Stop"
if ($args.Count -gt 0 -and $args[0]) { $CC = $args[0] }
$src = @(
  "src\main.c","src\lexer.c","src\parser.c","src\interp.c","src\arena.c",
  "src\bytecode.c","src\vm.c","src\compiler_bc.c","src\ir.c","src\aot.c","src\jit.c","src\wasm.c","src\pqc.c","src\net.c","src\ffi.c","src\proc.c"
)
& $CC -std=c11 -O2 -Wall -Wextra -o alpha.exe @src -lm -lws2_32 -luser32 -lshell32
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "Built alpha.exe"
