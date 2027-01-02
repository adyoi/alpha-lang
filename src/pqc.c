#include "pqc.h"
#include <string.h>

/* Compact FIPS 202 Keccak-f[1600] implementation (public-domain style). */

static const uint64_t RC[24] = {
    0x0000000000000001ULL,0x0000000000008082ULL,0x800000000000808aULL,0x8000000080008000ULL,
    0x000000000000808bULL,0x0000000080000001ULL,0x8000000080008081ULL,0x8000000000008009ULL,
    0x000000000000008aULL,0x0000000000000088ULL,0x0000000080008009ULL,0x000000008000000aULL,
    0x000000008000808bULL,0x800000000000008bULL,0x8000000000008089ULL,0x8000000000008003ULL,
    0x8000000000008002ULL,0x8000000000000080ULL,0x000000000000800aULL,0x800000008000000aULL,
    0x8000000080008081ULL,0x8000000000008080ULL,0x0000000080000001ULL,0x8000000080008008ULL
};

static uint64_t rotl64(uint64_t x, int n) {
    if (n == 0) return x; /* avoid shift by 64 (undefined behavior) */
    return (x << n) | (x >> (64 - n));
}

static void keccakf(uint64_t st[25]) {
    for (int round = 0; round < 24; round++) {
        uint64_t C[5], D[5];
        for (int x = 0; x < 5; x++) C[x] = st[x] ^ st[x+5] ^ st[x+10] ^ st[x+15] ^ st[x+20];
        for (int x = 0; x < 5; x++) D[x] = C[(x+4)%5] ^ rotl64(C[(x+1)%5], 1);
        for (int x = 0; x < 5; x++) for (int y = 0; y < 5; y++) st[x+5*y] ^= D[x];
        uint64_t cur = st[1]; int px = 1, py = 0;
        for (int t = 0; t < 24; t++) {
            int nx = py;
            int ny = (2*px + 3*py) % 5;
            uint64_t tmp = st[nx+5*ny];
            st[nx+5*ny] = rotl64(cur, ((t+1)*(t+2)/2) % 64);
            cur = tmp;
            px = nx; py = ny;
        }
        for (int y = 0; y < 5; y++) {
            uint64_t B0=st[0+5*y],B1=st[1+5*y],B2=st[2+5*y],B3=st[3+5*y],B4=st[4+5*y];
            st[0+5*y] = B0 ^ ((~B1) & B2);
            st[1+5*y] = B1 ^ ((~B2) & B3);
            st[2+5*y] = B2 ^ ((~B3) & B4);
            st[3+5*y] = B3 ^ ((~B4) & B0);
            st[4+5*y] = B4 ^ ((~B0) & B1);
        }
        st[0] ^= RC[round];
    }
}

static void keccak_absorb_squeeze(uint64_t st[25], unsigned rate, const uint8_t *in, size_t inlen,
                                  uint8_t suffix, uint8_t *out, size_t outlen) {
    memset(st, 0, sizeof(uint64_t)*25);
    size_t off = 0;
    /* absorb */
    while (inlen >= rate) {
        for (size_t i = 0; i < rate/8; i++) {
            uint64_t lane = 0;
            for (int b = 0; b < 8; b++) lane |= ((uint64_t)in[i*8+b]) << (8*b);
            st[i] ^= lane;
        }
        keccakf(st);
        in += rate; inlen -= rate;
    }
    uint8_t block[200];
    memset(block, 0, rate);
    if (inlen > 0) memcpy(block, in, inlen);
    block[inlen] ^= suffix;
    block[rate-1] ^= 0x80;
    for (size_t i = 0; i < rate/8; i++) {
        uint64_t lane = 0;
        for (int b = 0; b < 8; b++) lane |= ((uint64_t)block[i*8+b]) << (8*b);
        st[i] ^= lane;
    }
    keccakf(st);
    /* squeeze */
    while (outlen > 0) {
        size_t chunk = outlen < rate ? outlen : rate;
        for (size_t i = 0; i < chunk; i++) {
            size_t lane = i / 8;
            int b = (int)(i % 8);
            out[off + i] = (uint8_t)((st[lane] >> (8*b)) & 0xff);
        }
        off += chunk;
        outlen -= chunk;
        if (outlen > 0) keccakf(st);
    }
}

void alpha_sha3_256(const uint8_t *in, size_t inlen, uint8_t out[32]) {
    uint64_t st[25];
    keccak_absorb_squeeze(st, 136, in, inlen, 0x06, out, 32);
}

void alpha_sha3_512(const uint8_t *in, size_t inlen, uint8_t out[64]) {
    uint64_t st[25];
    keccak_absorb_squeeze(st, 72, in, inlen, 0x06, out, 64);
}

void alpha_shake256(const uint8_t *in, size_t inlen, uint8_t *out, size_t outlen) {
    uint64_t st[25];
    keccak_absorb_squeeze(st, 136, in, inlen, 0x1f, out, outlen);
}

void alpha_bytes_to_hex(const uint8_t *bin, size_t binlen, char *out) {
    static const char *hex = "0123456789abcdef";
    for (size_t i = 0; i < binlen; i++) {
        out[i*2] = hex[(bin[i] >> 4) & 0xf];
        out[i*2+1] = hex[bin[i] & 0xf];
    }
    out[binlen*2] = '\0';
}
