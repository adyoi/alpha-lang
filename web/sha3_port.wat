(module
  ;; Alpha SHA3 port (WAT) - imports hash impl from host, exports clean ABI.
  (import "host" "sha3_256_hex" (func $sha3_256_hex (param i32 i32 i32)))
  (import "host" "sha3_512_hex" (func $sha3_512_hex (param i32 i32 i32)))
  (import "host" "shake256_hex"  (func $shake256_hex  (param i32 i32 i32 i32)))
  (memory (export "memory") 1)

  ;; write input bytes at offset 0, output hex at offset 1024
  (func (export "sha3_256") (param $ptr i32) (param $len i32) (result i32)
    local.get $ptr
    local.get $len
    i32.const 1024
    call $sha3_256_hex
    i32.const 1024)
  (func (export "sha3_512") (param $ptr i32) (param $len i32) (result i32)
    local.get $ptr
    local.get $len
    i32.const 1024
    call $sha3_512_hex
    i32.const 1024)
  (func (export "shake256") (param $ptr i32) (param $len i32) (param $outlen i32) (result i32)
    local.get $ptr
    local.get $len
    local.get $outlen
    i32.const 1024
    call $shake256_hex
    i32.const 1024)
)
