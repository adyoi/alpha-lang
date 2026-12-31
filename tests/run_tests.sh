#!/bin/sh
# Golden-output test runner for Alpha.
# Usage: sh tests/run_tests.sh [path-to-alpha]
set -u

ALPHA="${1:-./alpha}"
DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

pass=0
fail=0

normalize() { sed -e 's/\r$//' -e '${/^$/d}'; }

# ---- valid programs: stdout must match .expected ----
for src in "$DIR"/valid/*.alpha; do
    [ -e "$src" ] || continue
    name=$(basename "$src" .alpha)
    exp="$DIR/valid/$name.expected"
    # Tests named *_vm run on the bytecode VM instead of the interpreter.
    mode=""
    case "$name" in *_vm) mode="--vm" ;; esac
    out=$("$ALPHA" $mode "$src" 2>/dev/null)
    code=$?
    got=$(printf '%s\n' "$out" | normalize)
    want=$(normalize < "$exp")
    if [ "$got" = "$want" ] && [ "$code" -eq 0 ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL (valid) $name (exit=$code)"
        echo "  --- expected ---"; printf '%s\n' "$want" | sed 's/^/  /'
        echo "  --- got ---";      printf '%s\n' "$got"  | sed 's/^/  /'
    fi
done

# ---- invalid programs: nonzero exit + message match ----
for src in "$DIR"/invalid/*.alpha; do
    [ -e "$src" ] || continue
    name=$(basename "$src" .alpha)
    msgfile="$DIR/invalid/$name.expected_msg"
    want_msg=$(cat "$msgfile" 2>/dev/null)
    err=$("$ALPHA" "$src" 2>&1 >/dev/null)
    code=$?
    if [ "$code" -ne 0 ] && printf '%s' "$err" | grep -qF "$want_msg"; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL (invalid) $name (exit=$code, wanted msg '$want_msg')"
        echo "  stderr: $err"
    fi
done

echo "----------------------------------------"
echo "tests: $((pass + fail))  passed: $pass  failed: $fail"
[ "$fail" -eq 0 ]
