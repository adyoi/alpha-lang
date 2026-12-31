# Alpha benchmark runner (PowerShell).
# Usage: powershell -ExecutionPolicy Bypass -File benchmarks/run_benchmarks.ps1 [-Alpha path\to\alpha.exe] [-Runs 5]

param(
    [string]$Alpha,
    [int]$Runs = 5
)

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Alpha) { $Alpha = Join-Path $root '..\build\alpha.exe' }
$Alpha = (Resolve-Path $Alpha).Path
$Gcc = Get-Command gcc -ErrorAction SilentlyContinue

# Median wall-clock of several runs; one warm-up run is excluded.
function Measure-Median([scriptblock]$Block) {
    $null = & $Block
    $times = @()
    for ($i = 0; $i -lt $Runs; $i++) { $times += (Measure-Command $Block).TotalMilliseconds }
    $sorted = $times | Sort-Object
    return $sorted[[int][Math]::Floor($sorted.Count / 2)]
}

$startup = Measure-Median { $null = & $Alpha -e '0;' }

Write-Host ("alpha benchmarks  ({0}, median of {1} runs)" -f (& $Alpha --version), $Runs)
Write-Host ("{0,-10} {1,12} {2,12} {3,12}" -f 'program', 'interp ms', 'vm ms', 'aot-C ms')
Write-Host ('-' * 50)

Get-ChildItem -Path $root -Filter '*.alpha' | Sort-Object Name | ForEach-Object {
    $file = $_.FullName
    $ti = Measure-Median { $null = & $Alpha $file }
    $tv = Measure-Median { $null = & $Alpha --vm $file }
    $ta = $null
    if ($Gcc) {
        $c = Join-Path $env:TEMP ("alpha_bench_" + $_.BaseName + '.c')
        $exe = Join-Path $env:TEMP ("alpha_bench_" + $_.BaseName + '.exe')
        & $Alpha --aot-c $file $c | Out-Null
        & gcc -O1 -o $exe $c 2>$null
        if (Test-Path $exe) { $ta = Measure-Median { $null = & $exe } }
    }
    $aotText = if ($null -ne $ta) { '{0,12:N0}' -f $ta } else { '{0,12}' -f 'n/a' }
    Write-Host ("{0,-10} {1,12:N0} {2,12:N0} {3}" -f $_.BaseName, $ti, $tv, $aotText)
}

Write-Host ('-' * 50)
Write-Host ("interpreter startup baseline: {0:N0} ms (included in the interp/vm numbers)" -f $startup)
