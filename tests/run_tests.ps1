# Golden-output test runner for Alpha (PowerShell).
# Usage: powershell -ExecutionPolicy Bypass -File tests/run_tests.ps1 [-Alpha path\to\alpha.exe]
param(
    [string]$Alpha
)

$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Alpha) {
    $candidate = Join-Path $root '..\build\alpha.exe'
    if (Test-Path $candidate) { $Alpha = (Resolve-Path $candidate).Path }
    else { $Alpha = (Resolve-Path (Join-Path $root '..\alpha.exe')).Path }
}

function Normalize([string]$s) {
    if ($null -eq $s) { return '' }
    $s = $s -replace "`r`n", "`n"
    $s = $s -replace "`r", "`n"
    return $s.TrimEnd("`n")
}

# Run a native exe capturing raw stdout/stderr into temp files. Returns @{Code; Out; Err}.
function Invoke-Alpha([string]$File, [string]$OutFile, [string]$ErrFile, [string]$Mode) {
    $argStr = if ($Mode) { $Mode + ' "' + $File + '"' } else { '"' + $File + '"' }
    $p = Start-Process -FilePath $Alpha -ArgumentList $argStr `
            -RedirectStandardOutput $OutFile -RedirectStandardError $ErrFile `
            -NoNewWindow -PassThru -Wait
    $out = if (Test-Path $OutFile) { Get-Content -Raw $OutFile } else { '' }
    $err = if (Test-Path $ErrFile) { Get-Content -Raw $ErrFile } else { '' }
    return @{ Code = $p.ExitCode; Out = $out; Err = $err }
}

$pass = 0
$fail = 0
$tmp = [System.IO.Path]::GetTempPath()

# ---- valid programs ----
Get-ChildItem -Path (Join-Path $root 'valid') -Filter '*.alpha' | ForEach-Object {
    $name = $_.BaseName
    $want = Normalize (Get-Content -Raw (Join-Path $root "valid\$name.expected"))
    $o = Join-Path $tmp ([System.IO.Path]::GetRandomFileName())
    $e = Join-Path $tmp ([System.IO.Path]::GetRandomFileName())
    # Tests named *_vm run on the bytecode VM instead of the interpreter.
    $mode = if ($name -like '*_vm') { '--vm' } else { '' }
    if ($mode) {
        # Stack-balance check first: catches compiler bugs before execution.
        $vo = Join-Path $tmp ([System.IO.Path]::GetRandomFileName())
        $ve = Join-Path $tmp ([System.IO.Path]::GetRandomFileName())
        $v = Invoke-Alpha $_.FullName $vo $ve '--verify'
        Remove-Item $vo, $ve -Force -ErrorAction SilentlyContinue
        if ($v.Code -ne 0) {
            $script:fail++
            Write-Host "FAIL (verify) $name"
            Write-Host "  stderr: $($v.Err)"
            return
        }
    }
    $r = Invoke-Alpha $_.FullName $o $e $mode
    $got = Normalize $r.Out
    Remove-Item $o, $e -Force -ErrorAction SilentlyContinue
    if ($got -eq $want -and $r.Code -eq 0) { $script:pass++ }
    else {
        $script:fail++
        Write-Host "FAIL (valid) $name (exit=$($r.Code))"
        Write-Host "  --- expected ---`n$want"
        Write-Host "  --- got ---`n$got"
    }
}

# ---- invalid programs ----
Get-ChildItem -Path (Join-Path $root 'invalid') -Filter '*.alpha' | ForEach-Object {
    $name = $_.BaseName
    $wantMsg = (Get-Content -Raw (Join-Path $root "invalid\$name.expected_msg")).Trim()
    $o = Join-Path $tmp ([System.IO.Path]::GetRandomFileName())
    $e = Join-Path $tmp ([System.IO.Path]::GetRandomFileName())
    $r = Invoke-Alpha $_.FullName $o $e
    Remove-Item $o, $e -Force -ErrorAction SilentlyContinue
    if ($r.Code -ne 0 -and $r.Err.Contains($wantMsg)) { $script:pass++ }
    else {
        $script:fail++
        Write-Host "FAIL (invalid) $name (exit=$($r.Code), wanted msg '$wantMsg')"
        Write-Host "  stderr: $($r.Err)"
    }
}

Write-Host "----------------------------------------"
Write-Host ("tests: {0}  passed: {1}  failed: {2}" -f ($pass + $fail), $pass, $fail)
if ($fail -ne 0) { exit 1 } else { exit 0 }
