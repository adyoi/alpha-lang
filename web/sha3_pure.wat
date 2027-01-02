;; sha3_pure.wat -- self-contained FIPS 202 SHA3/SHAKE for Alpha-Language.
;;
;; No hash function is imported from the host.  The host only sees the
;; module's exported linear memory and the C-ish hex exports below.
;;
;; Memory layout (one 64 KiB page; fixed scratch is the final 768 bytes):
;;   64768..64783 lowercase hex digit table
;;   64832..65031 Keccak state A[5][5], 25 little-endian i64 lanes
;;   65032..65231 temporary B state used by rho/pi and chi
;;   65232..65271 theta column values C[0..4]
;;   65312..65336 rho rotation table, indexed by x + 5*y
;;   65344..65535 24 Keccak-f round constants (i64)
;;
;; Lane index throughout is x + 5*y.  Message bytes are XORed directly into
;; the first rate bytes of the little-endian lane state.

(module
  (memory (export "memory") 1)

  ;; All fixed scratch/tables live in the final 768 bytes of the one page.
  (data (i32.const 64768) "0123456789abcdef")
  ;; Rho offsets r[x,y] in lane order x + 5*y.
  (data (i32.const 65312)
    "\00\01\3e\1c\1b\24\2c\06\37\14\03\0a\2b\19\27\29\2d\0f\15\08\12\02\3d\38\0e")

  (func $lane_addr (param $base i32) (param $index i32) (result i32)
    (i32.add
      (local.get $base)
      (i32.shl (local.get $index) (i32.const 3))))

  (func $lane_get (param $base i32) (param $index i32) (result i64)
    (i64.load
      (call $lane_addr (local.get $base) (local.get $index))))

  (func $lane_set (param $base i32) (param $index i32) (param $value i64)
    (i64.store
      (call $lane_addr (local.get $base) (local.get $index))
      (local.get $value)))

  ;; Rotate a 64-bit value left by $shift bits.  Shift zero is handled
  ;; explicitly; otherwise Wasm's shift counts are already modulo 64.
  (func $rotl64 (param $value i64) (param $shift i32) (result i64)
    (if (result i64)
      (i32.eqz (local.get $shift))
      (then
        (local.get $value))
      (else
        (i64.or
          (i64.shl
            (local.get $value)
            (i64.extend_i32_u (local.get $shift)))
          (i64.shr_u
            (local.get $value)
            (i64.extend_i32_u
              (i32.sub (i32.const 64) (local.get $shift))))))))

  (func $keccakf
    (local $round i32)
    (local $x i32)
    (local $y i32)
    (local $idx i32)
    (local $idx1 i32)
    (local $idx2 i32)
    (local $value i64)

    (local.set $round (i32.const 0))
    (block $round_break
      (loop $round_loop
        (br_if $round_break
          (i32.eq (local.get $round) (i32.const 24)))

        ;; Theta: C[x] = A[x,0] xor ... xor A[x,4].
        (local.set $x (i32.const 0))
        (block $theta_c_break
          (loop $theta_c_loop
            (br_if $theta_c_break
              (i32.eq (local.get $x) (i32.const 5)))

            (call $lane_set
              (i32.const 65232)
              (local.get $x)
              (i64.xor
                (call $lane_get (i32.const 64832) (local.get $x))
                (i64.xor
                  (call $lane_get (i32.const 64832)
                    (i32.add (local.get $x) (i32.const 5)))
                  (i64.xor
                    (call $lane_get (i32.const 64832)
                      (i32.add (local.get $x) (i32.const 10)))
                    (i64.xor
                      (call $lane_get (i32.const 64832)
                        (i32.add (local.get $x) (i32.const 15)))
                      (call $lane_get (i32.const 64832)
                        (i32.add (local.get $x) (i32.const 20))))))))

            (local.set $x (i32.add (local.get $x) (i32.const 1)))
            (br $theta_c_loop)))

        ;; Theta: A[x,y] ^= C[x-1] xor rot(C[x+1], 1).
        (local.set $x (i32.const 0))
        (block $theta_x_break
          (loop $theta_x_loop
            (br_if $theta_x_break
              (i32.eq (local.get $x) (i32.const 5)))

            (local.set $value
              (i64.xor
                (call $lane_get (i32.const 65232)
                  (i32.rem_u (i32.add (local.get $x) (i32.const 4))
                             (i32.const 5)))
                (call $rotl64
                  (call $lane_get (i32.const 65232)
                    (i32.rem_u (i32.add (local.get $x) (i32.const 1))
                               (i32.const 5)))
                  (i32.const 1))))

            (local.set $y (i32.const 0))
            (block $theta_y_break
              (loop $theta_y_loop
                (br_if $theta_y_break
                  (i32.eq (local.get $y) (i32.const 5)))

                (local.set $idx
                  (i32.add
                    (i32.mul (local.get $y) (i32.const 5))
                    (local.get $x)))
                (call $lane_set
                  (i32.const 64832)
                  (local.get $idx)
                  (i64.xor
                    (call $lane_get (i32.const 64832) (local.get $idx))
                    (local.get $value)))

                (local.set $y (i32.add (local.get $y) (i32.const 1)))
                (br $theta_y_loop)))

            (local.set $x (i32.add (local.get $x) (i32.const 1)))
            (br $theta_x_loop)))

        ;; Rho and Pi: B[y, (2x + 3y) mod 5] = rot(A[x,y], r[x,y]).
        (local.set $y (i32.const 0))
        (block $rho_y_break
          (loop $rho_y_loop
            (br_if $rho_y_break
              (i32.eq (local.get $y) (i32.const 5)))

            (local.set $x (i32.const 0))
            (block $rho_x_break
              (loop $rho_x_loop
                (br_if $rho_x_break
                  (i32.eq (local.get $x) (i32.const 5)))

                (local.set $idx
                  (i32.add
                    (i32.mul (local.get $y) (i32.const 5))
                    (local.get $x)))
                (local.set $value
                  (call $rotl64
                    (call $lane_get (i32.const 64832) (local.get $idx))
                    (i32.load8_u
                      (i32.add (i32.const 65312) (local.get $idx)))))

                (local.set $idx1
                  (i32.rem_u
                    (i32.add
                      (i32.mul (local.get $x) (i32.const 2))
                      (i32.mul (local.get $y) (i32.const 3)))
                    (i32.const 5)))
                (local.set $idx1
                  (i32.add
                    (local.get $y)
                    (i32.mul (local.get $idx1) (i32.const 5))))

                (call $lane_set
                  (i32.const 65032)
                  (local.get $idx1)
                  (local.get $value))

                (local.set $x (i32.add (local.get $x) (i32.const 1)))
                (br $rho_x_loop)))

            (local.set $y (i32.add (local.get $y) (i32.const 1)))
            (br $rho_y_loop)))

        ;; Chi: A[x,y] = B[x,y] xor ((not B[x+1,y]) and B[x+2,y]).
        (local.set $y (i32.const 0))
        (block $chi_y_break
          (loop $chi_y_loop
            (br_if $chi_y_break
              (i32.eq (local.get $y) (i32.const 5)))

            (local.set $x (i32.const 0))
            (block $chi_x_break
              (loop $chi_x_loop
                (br_if $chi_x_break
                  (i32.eq (local.get $x) (i32.const 5)))

                (local.set $idx
                  (i32.add
                    (i32.mul (local.get $y) (i32.const 5))
                    (local.get $x)))
                (local.set $idx1
                  (i32.add
                    (i32.mul (local.get $y) (i32.const 5))
                    (i32.rem_u
                      (i32.add (local.get $x) (i32.const 1))
                      (i32.const 5))))
                (local.set $idx2
                  (i32.add
                    (i32.mul (local.get $y) (i32.const 5))
                    (i32.rem_u
                      (i32.add (local.get $x) (i32.const 2))
                      (i32.const 5))))

                (call $lane_set
                  (i32.const 64832)
                  (local.get $idx)
                  (i64.xor
                    (call $lane_get (i32.const 65032) (local.get $idx))
                    (i64.and
                      (i64.xor
                        (call $lane_get (i32.const 65032) (local.get $idx1))
                        (i64.const -1))
                      (call $lane_get (i32.const 65032) (local.get $idx2)))))

                (local.set $x (i32.add (local.get $x) (i32.const 1)))
                (br $chi_x_loop)))

            (local.set $y (i32.add (local.get $y) (i32.const 1)))
            (br $chi_y_loop)))

        ;; Iota: XOR this round's constant into lane A[0,0].
        (call $lane_set
          (i32.const 64832)
          (i32.const 0)
          (i64.xor
            (call $lane_get (i32.const 64832) (i32.const 0))
            (i64.load
              (i32.add
                (i32.const 65344)
                (i32.mul (local.get $round) (i32.const 8))))))

        (local.set $round (i32.add (local.get $round) (i32.const 1)))
        (br $round_loop))))

  ;; Generic Keccak sponge.  $suffix is 0x06 for SHA3 and 0x1f for SHAKE.
  (func $hash
    (param $in i32)
    (param $inlen i32)
    (param $rate i32)
    (param $suffix i32)
    (param $out i32)
    (param $outlen i32)

    (local $offset i32)
    (local $i i32)
    (local $count i32)

    ;; Clear all 25 state lanes.
    (local.set $i (i32.const 0))
    (block $zero_break
      (loop $zero_loop
        (br_if $zero_break
          (i32.eq (local.get $i) (i32.const 200)))
        (i64.store
          (i32.add (i32.const 64832) (local.get $i))
          (i64.const 0))
        (local.set $i (i32.add (local.get $i) (i32.const 8)))
        (br $zero_loop)))

    ;; Absorb all complete rate-byte blocks.
    (local.set $offset (i32.const 0))
    (block $full_break
      (loop $full_loop
        (br_if $full_break
          (i32.lt_u
            (i32.sub (local.get $inlen) (local.get $offset))
            (local.get $rate)))

        (local.set $i (i32.const 0))
        (block $absorb_break
          (loop $absorb_loop
            (br_if $absorb_break
              (i32.eq (local.get $i) (local.get $rate)))

            (i32.store8
              (i32.add (i32.const 64832) (local.get $i))
              (i32.xor
                (i32.load8_u
                  (i32.add (i32.const 64832) (local.get $i)))
                (i32.load8_u
                  (i32.add
                    (local.get $in)
                    (i32.add (local.get $offset) (local.get $i))))))

            (local.set $i (i32.add (local.get $i) (i32.const 1)))
            (br $absorb_loop)))

        (call $keccakf)
        (local.set $offset (i32.add (local.get $offset) (local.get $rate)))
        (br $full_loop)))

    ;; Absorb the final partial block.  After this loop $i is the number of
    ;; remaining message bytes, which is also the domain-suffix position.
    (local.set $i (i32.const 0))
    (block $partial_break
      (loop $partial_loop
        (br_if $partial_break
          (i32.eq
            (local.get $i)
            (i32.sub (local.get $inlen) (local.get $offset))))

        (i32.store8
          (i32.add (i32.const 64832) (local.get $i))
          (i32.xor
            (i32.load8_u
              (i32.add (i32.const 64832) (local.get $i)))
            (i32.load8_u
              (i32.add
                (local.get $in)
                (i32.add (local.get $offset) (local.get $i))))))

        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $partial_loop)))

    ;; FIPS domain suffix and final pad10*1 bit.  If they land on the same
    ;; byte, XOR combines them correctly (0x06 ^ 0x80 or 0x1f ^ 0x80).
    (i32.store8
      (i32.add (i32.const 64832) (local.get $i))
      (i32.xor
        (i32.load8_u (i32.add (i32.const 64832) (local.get $i)))
        (local.get $suffix)))

    (i32.store8
      (i32.add (i32.const 64832) (i32.sub (local.get $rate) (i32.const 1)))
      (i32.xor
        (i32.load8_u
          (i32.add (i32.const 64832) (i32.sub (local.get $rate) (i32.const 1))))
        (i32.const 128)))

    (call $keccakf)

    ;; Squeeze directly to the caller's output buffer.  Extra permutations
    ;; produce subsequent rate-sized blocks for long SHAKE outputs.
    (local.set $offset (i32.const 0))
    (block $squeeze_break
      (loop $squeeze_loop
        (br_if $squeeze_break
          (i32.ge_u (local.get $offset) (local.get $outlen)))

        (local.set $count (local.get $rate))
        (if
          (i32.lt_u
            (i32.sub (local.get $outlen) (local.get $offset))
            (local.get $rate))
          (then
            (local.set $count
              (i32.sub (local.get $outlen) (local.get $offset)))))

        (local.set $i (i32.const 0))
        (block $copy_break
          (loop $copy_loop
            (br_if $copy_break
              (i32.eq (local.get $i) (local.get $count)))

            (i32.store8
              (i32.add
                (local.get $out)
                (i32.add (local.get $offset) (local.get $i)))
              (i32.load8_u
                (i32.add (i32.const 64832) (local.get $i))))

            (local.set $i (i32.add (local.get $i) (i32.const 1)))
            (br $copy_loop)))

        (local.set $offset (i32.add (local.get $offset) (local.get $count)))
        (if
          (i32.lt_u (local.get $offset) (local.get $outlen))
          (then (call $keccakf)))

        (br $squeeze_loop))))

  ;; Convert $len raw bytes at $buffer into 2*$len lowercase hex bytes.
  ;; Processing backwards makes the expansion safe in the same buffer.
  (func $hex_encode (param $buffer i32) (param $len i32)
    (local $i i32)
    (local $byte i32)

    (local.set $i (i32.sub (local.get $len) (i32.const 1)))
    (block $hex_break
      (loop $hex_loop
        (br_if $hex_break
          (i32.lt_s (local.get $i) (i32.const 0)))

        (local.set $byte
          (i32.load8_u
            (i32.add (local.get $buffer) (local.get $i))))

        (i32.store8
          (i32.add
            (local.get $buffer)
            (i32.mul (local.get $i) (i32.const 2)))
          (i32.load8_u
            (i32.add
              (i32.const 64768)
              (i32.shr_u (local.get $byte) (i32.const 4)))))

        (i32.store8
          (i32.add
            (local.get $buffer)
            (i32.add
              (i32.mul (local.get $i) (i32.const 2))
              (i32.const 1)))
          (i32.load8_u
            (i32.add
              (i32.const 64768)
              (i32.and (local.get $byte) (i32.const 15)))))

        (local.set $i (i32.sub (local.get $i) (i32.const 1)))
        (br $hex_loop))))

  (func (export "sha3_256_hex")
    (param $in i32) (param $inlen i32) (param $out i32) (result i32)
    (call $hash
      (local.get $in)
      (local.get $inlen)
      (i32.const 136)
      (i32.const 6)
      (local.get $out)
      (i32.const 32))
    (call $hex_encode (local.get $out) (i32.const 32))
    (i32.const 64))

  (func (export "sha3_512_hex")
    (param $in i32) (param $inlen i32) (param $out i32) (result i32)
    (call $hash
      (local.get $in)
      (local.get $inlen)
      (i32.const 72)
      (i32.const 6)
      (local.get $out)
      (i32.const 64))
    (call $hex_encode (local.get $out) (i32.const 64))
    (i32.const 128))

  (func (export "shake256_hex")
    (param $in i32) (param $inlen i32)
    (param $outbytes i32) (param $out i32) (result i32)
    (call $hash
      (local.get $in)
      (local.get $inlen)
      (i32.const 136)
      (i32.const 31)
      (local.get $out)
      (local.get $outbytes))
    (call $hex_encode (local.get $out) (local.get $outbytes))
    (i32.mul (local.get $outbytes) (i32.const 2)))

  ;; Initialize Keccak-f round constants.  A start function keeps the
  ;; delivered module independent of host-side initialization.
  (func $init
    ;; Rho offsets are initialized by the data segment above.

    (i64.store (i32.const 65344) (i64.const 0x0000000000000001))
    (i64.store (i32.const 65352) (i64.const 0x0000000000008082))
    (i64.store (i32.const 65360) (i64.const 0x800000000000808a))
    (i64.store (i32.const 65368) (i64.const 0x8000000080008000))
    (i64.store (i32.const 65376) (i64.const 0x000000000000808b))
    (i64.store (i32.const 65384) (i64.const 0x0000000080000001))
    (i64.store (i32.const 65392) (i64.const 0x8000000080008081))
    (i64.store (i32.const 65400) (i64.const 0x8000000000008009))
    (i64.store (i32.const 65408) (i64.const 0x000000000000008a))
    (i64.store (i32.const 65416) (i64.const 0x0000000000000088))
    (i64.store (i32.const 65424) (i64.const 0x0000000080008009))
    (i64.store (i32.const 65432) (i64.const 0x000000008000000a))
    (i64.store (i32.const 65440) (i64.const 0x000000008000808b))
    (i64.store (i32.const 65448) (i64.const 0x800000000000008b))
    (i64.store (i32.const 65456) (i64.const 0x8000000000008089))
    (i64.store (i32.const 65464) (i64.const 0x8000000000008003))
    (i64.store (i32.const 65472) (i64.const 0x8000000000008002))
    (i64.store (i32.const 65480) (i64.const 0x8000000000000080))
    (i64.store (i32.const 65488) (i64.const 0x000000000000800a))
    (i64.store (i32.const 65496) (i64.const 0x800000008000000a))
    (i64.store (i32.const 65504) (i64.const 0x8000000080008081))
    (i64.store (i32.const 65512) (i64.const 0x8000000000008080))
    (i64.store (i32.const 65520) (i64.const 0x0000000080000001))
    (i64.store (i32.const 65528) (i64.const 0x8000000080008008)))

  (start $init)
)
