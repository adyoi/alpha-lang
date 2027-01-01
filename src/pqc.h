#ifndef ALPHA_PQC_H
#define ALPHA_PQC_H

#include <stddef.h>
#include <stdint.h>

/* FIPS 202 SHA3 / SHAKE (Keccak-f[1600]), pure C, zero deps. */
void alpha_sha3_256(const uint8_t *in, size_t inlen, uint8_t out[32]);
void alpha_sha3_512(const uint8_t *in, size_t inlen, uint8_t out[64]);
void alpha_shake256(const uint8_t *in, size_t inlen, uint8_t *out, size_t outlen);

/* Hex helper: out must have (binlen*2+1) bytes. */
void alpha_bytes_to_hex(const uint8_t *bin, size_t binlen, char *out);

#endif
