# Alpha PQC (Post-Quantum Cryptography) Readiness

Status: **foundation (v0.1.253)**, zero external dependencies, pure C11.

## What ships now

- `src/pqc.c` / `src/pqc.h`: FIPS 202 Keccak-f[1600] (pure C, no deps).
- Builtins (interpreter path, reference):
  - `sha3_256(string) -> string` (hex)
  - `sha3_512(string) -> string` (hex)
  - `shake256(string, out_len) -> string` (hex, `out_len` 0..4096)

SHA3/SHAKE are the hash/XOF primitives used by NIST PQC standards (ML-KEM / FIPS 203, ML-DSA / FIPS 204, SLH-DSA / FIPS 205).

## Example

```alpha
println(sha3_256("abc"));
println(sha3_512("abc"));
println(shake256("abc", 32));
```

## Roadmap (zero-dep, C11)

1. SHA3/SHAKE builtins (done, interp). Wire to VM/AOT/WASM builtin dispatch.
2. ML-KEM-768 (FIPS 203) keygen/encaps/decaps - pure C, constant-time where feasible.
3. ML-DSA (FIPS 204) sign/verify.
4. SLH-DSA (FIPS 205) sign/verify (stateless hash-based).
5. Hybrid TLS-style KEM combiner (X25519 + ML-KEM) for migration.

## Constraints

- Core remains zero external dependencies (C11).
- Constant-time discipline required before claiming production PQC.
- Every PQC builtin must behave consistently across interp/VM/AOT/WASM (or fail explicitly).
