#include "internal.h"

#include <stdlib.h>
#include <string.h>

static uint32_t rotr32(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32 - n));
}

static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

void fm_sha256_init(fm_sha256_ctx *s)
{
    s->h[0] = 0x6a09e667u;
    s->h[1] = 0xbb67ae85u;
    s->h[2] = 0x3c6ef372u;
    s->h[3] = 0xa54ff53au;
    s->h[4] = 0x510e527fu;
    s->h[5] = 0x9b05688cu;
    s->h[6] = 0x1f83d9abu;
    s->h[7] = 0x5be0cd19u;
    s->n = 0;
    s->bits = 0;
}

static void sha256_block(fm_sha256_ctx *s, const uint8_t *p)
{
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;
    int i;

    for (i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) |
               (uint32_t)p[i * 4 + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0];
    b = s->h[1];
    c = s->h[2];
    d = s->h[3];
    e = s->h[4];
    f = s->h[5];
    g = s->h[6];
    h = s->h[7];
    for (i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + sha256_k[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    s->h[0] += a;
    s->h[1] += b;
    s->h[2] += c;
    s->h[3] += d;
    s->h[4] += e;
    s->h[5] += f;
    s->h[6] += g;
    s->h[7] += h;
}

void fm_sha256_update(fm_sha256_ctx *s, const void *data, size_t n)
{
    const uint8_t *p = data;
    s->bits += (uint64_t)n * 8u;
    while (n) {
        size_t take = 64 - s->n;
        if (take > n)
            take = n;
        memcpy(s->block + s->n, p, take);
        s->n += take;
        p += take;
        n -= take;
        if (s->n == 64) {
            sha256_block(s, s->block);
            s->n = 0;
        }
    }
}

void fm_sha256(const void *data, size_t n, uint8_t out[32])
{
    fm_sha256_ctx s;
    uint8_t block[64];
    uint64_t bits = (uint64_t)n * 8u;
    size_t i;

    fm_sha256_init(&s);
    fm_sha256_update(&s, data, n);
    block[0] = 0x80;
    memset(block + 1, 0, 63);
    if (s.n < 56) {
        memcpy(s.block + s.n, block, 56 - s.n);
        s.n = 56;
    } else {
        memcpy(s.block + s.n, block, 64 - s.n);
        sha256_block(&s, s.block);
        memset(s.block, 0, 56);
        s.n = 56;
    }
    for (i = 0; i < 8; i++)
        s.block[56 + i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_block(&s, s.block);
    for (i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(s.h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(s.h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(s.h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)s.h[i];
    }
}

void fm_hmac_sha256(const uint8_t *key, size_t keylen, const uint8_t *data, size_t n, uint8_t out[32])
{
    uint8_t k[64];
    uint8_t ipad[64];
    uint8_t opad[64];
    uint8_t inner[32];
    size_t i;

    memset(k, 0, sizeof k);
    if (keylen > 64)
        fm_sha256(key, keylen, k);
    else if (keylen)
        memcpy(k, key, keylen);
    for (i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(k[i] ^ 0x36);
        opad[i] = (uint8_t)(k[i] ^ 0x5c);
    }
    {
        uint8_t *buf = malloc(64 + n);
        if (!buf) {
            memset(out, 0, 32);
            return;
        }
        memcpy(buf, ipad, 64);
        if (n)
            memcpy(buf + 64, data, n);
        fm_sha256(buf, 64 + n, inner);
        memcpy(buf, opad, 64);
        memcpy(buf + 64, inner, 32);
        fm_sha256(buf, 96, out);
        free(buf);
    }
}

int fm_pbkdf2_sha256(const uint8_t *pass, size_t passlen, const uint8_t *salt, size_t saltlen, unsigned iter,
                     uint8_t *out, size_t outlen)
{
    uint8_t block[32];
    uint8_t u[32];
    uint8_t *msg;
    unsigned i, b;
    size_t produced = 0;
    uint32_t counter = 1;

    if (!pass || !salt || !out || iter == 0)
        return -1;
    msg = malloc(saltlen + 4);
    if (!msg)
        return -1;
    memcpy(msg, salt, saltlen);
    while (produced < outlen) {
        size_t take;
        msg[saltlen] = (uint8_t)(counter >> 24);
        msg[saltlen + 1] = (uint8_t)(counter >> 16);
        msg[saltlen + 2] = (uint8_t)(counter >> 8);
        msg[saltlen + 3] = (uint8_t)counter;
        fm_hmac_sha256(pass, passlen, msg, saltlen + 4, u);
        memcpy(block, u, 32);
        for (i = 1; i < iter; i++) {
            fm_hmac_sha256(pass, passlen, u, 32, u);
            for (b = 0; b < 32; b++)
                block[b] ^= u[b];
        }
        take = outlen - produced;
        if (take > 32)
            take = 32;
        memcpy(out + produced, block, take);
        produced += take;
        counter++;
    }
    free(msg);
    return 0;
}

void fm_hmac_sha1(const uint8_t *key, size_t keylen, const uint8_t *data, size_t n, uint8_t out[20])
{
    uint8_t k[64];
    uint8_t ipad[64];
    uint8_t opad[64];
    uint8_t inner[20];
    size_t i;
    uint8_t *buf;

    memset(k, 0, sizeof k);
    if (keylen > 64)
        fm_sha1(key, keylen, k);
    else if (keylen)
        memcpy(k, key, keylen);
    for (i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(k[i] ^ 0x36);
        opad[i] = (uint8_t)(k[i] ^ 0x5c);
    }
    buf = malloc(64 + n);
    if (!buf) {
        memset(out, 0, 20);
        return;
    }
    memcpy(buf, ipad, 64);
    if (n)
        memcpy(buf + 64, data, n);
    fm_sha1(buf, 64 + n, inner);
    memcpy(buf, opad, 64);
    memcpy(buf + 64, inner, 20);
    fm_sha1(buf, 84, out);
    free(buf);
}

int fm_pbkdf2_sha1(const uint8_t *pass, size_t passlen, const uint8_t *salt, size_t saltlen, unsigned iter,
                   uint8_t *out, size_t outlen)
{
    uint8_t block[20];
    uint8_t u[20];
    uint8_t *msg;
    unsigned i, b;
    size_t produced = 0;
    uint32_t counter = 1;

    if (!pass || !salt || !out || iter == 0)
        return -1;
    msg = malloc(saltlen + 4);
    if (!msg)
        return -1;
    memcpy(msg, salt, saltlen);
    while (produced < outlen) {
        size_t take;
        msg[saltlen] = (uint8_t)(counter >> 24);
        msg[saltlen + 1] = (uint8_t)(counter >> 16);
        msg[saltlen + 2] = (uint8_t)(counter >> 8);
        msg[saltlen + 3] = (uint8_t)counter;
        fm_hmac_sha1(pass, passlen, msg, saltlen + 4, u);
        memcpy(block, u, 20);
        for (i = 1; i < iter; i++) {
            fm_hmac_sha1(pass, passlen, u, 20, u);
            for (b = 0; b < 20; b++)
                block[b] ^= u[b];
        }
        take = outlen - produced;
        if (take > 20)
            take = 20;
        memcpy(out + produced, block, take);
        produced += take;
        counter++;
    }
    free(msg);
    return 0;
}

/* AES-128/256. Compact table implementation. */
static const uint8_t aes_sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82,
    0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26,
    0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96,
    0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0,
    0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb,
    0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f,
    0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff,
    0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32,
    0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d,
    0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08, 0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6,
    0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e,
    0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e,
    0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf, 0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f,
    0xb0, 0x54, 0xbb, 0x16
};

static uint8_t aes_inv_sbox[256];
static int aes_inv_ready;

static void aes_init_inv(void)
{
    int i;
    if (aes_inv_ready)
        return;
    for (i = 0; i < 256; i++)
        aes_inv_sbox[aes_sbox[i]] = (uint8_t)i;
    aes_inv_ready = 1;
}

static uint8_t xtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0));
}

static uint8_t aes_mul(uint8_t a, uint8_t b)
{
    uint8_t r = 0;
    while (b) {
        if (b & 1)
            r ^= a;
        a = xtime(a);
        b >>= 1;
    }
    return r;
}

static void aes_expand(const uint8_t *key, unsigned key_len, uint8_t *rk, unsigned *rounds)
{
    unsigned nk = key_len / 4;
    unsigned nr = nk + 6;
    unsigned i;
    uint8_t rcon = 1;
    memcpy(rk, key, key_len);
    *rounds = nr;
    for (i = nk; i < 4 * (nr + 1); i++) {
        uint8_t t[4];
        memcpy(t, rk + (i - 1) * 4, 4);
        if (i % nk == 0) {
            uint8_t tmp = t[0];
            t[0] = (uint8_t)(aes_sbox[t[1]] ^ rcon);
            t[1] = aes_sbox[t[2]];
            t[2] = aes_sbox[t[3]];
            t[3] = aes_sbox[tmp];
            rcon = xtime(rcon);
        } else if (nk > 6 && i % nk == 4) {
            t[0] = aes_sbox[t[0]];
            t[1] = aes_sbox[t[1]];
            t[2] = aes_sbox[t[2]];
            t[3] = aes_sbox[t[3]];
        }
        rk[i * 4] = (uint8_t)(rk[(i - nk) * 4] ^ t[0]);
        rk[i * 4 + 1] = (uint8_t)(rk[(i - nk) * 4 + 1] ^ t[1]);
        rk[i * 4 + 2] = (uint8_t)(rk[(i - nk) * 4 + 2] ^ t[2]);
        rk[i * 4 + 3] = (uint8_t)(rk[(i - nk) * 4 + 3] ^ t[3]);
    }
}

static void aes_add_round(uint8_t s[16], const uint8_t *rk)
{
    int i;
    for (i = 0; i < 16; i++)
        s[i] ^= rk[i];
}

static void aes_encrypt_block(const uint8_t *rk, unsigned rounds, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16], t[16];
    unsigned r;
    int i;
    memcpy(s, in, 16);
    aes_add_round(s, rk);
    for (r = 1; r <= rounds; r++) {
        for (i = 0; i < 16; i++)
            t[i] = aes_sbox[s[i]];
        s[0] = t[0];
        s[1] = t[5];
        s[2] = t[10];
        s[3] = t[15];
        s[4] = t[4];
        s[5] = t[9];
        s[6] = t[14];
        s[7] = t[3];
        s[8] = t[8];
        s[9] = t[13];
        s[10] = t[2];
        s[11] = t[7];
        s[12] = t[12];
        s[13] = t[1];
        s[14] = t[6];
        s[15] = t[11];
        if (r != rounds) {
            for (i = 0; i < 4; i++) {
                uint8_t *c = s + i * 4;
                uint8_t a0 = c[0], a1 = c[1], a2 = c[2], a3 = c[3];
                c[0] = (uint8_t)(xtime(a0) ^ xtime(a1) ^ a1 ^ a2 ^ a3);
                c[1] = (uint8_t)(a0 ^ xtime(a1) ^ xtime(a2) ^ a2 ^ a3);
                c[2] = (uint8_t)(a0 ^ a1 ^ xtime(a2) ^ xtime(a3) ^ a3);
                c[3] = (uint8_t)(xtime(a0) ^ a0 ^ a1 ^ a2 ^ xtime(a3));
            }
        }
        aes_add_round(s, rk + r * 16);
    }
    memcpy(out, s, 16);
}

static void aes_decrypt_block(const uint8_t *rk, unsigned rounds, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16], t[16];
    unsigned r;
    int i;
    aes_init_inv();
    memcpy(s, in, 16);
    aes_add_round(s, rk + rounds * 16);
    for (r = rounds; r-- > 0;) {
        t[0] = s[0];
        t[1] = s[13];
        t[2] = s[10];
        t[3] = s[7];
        t[4] = s[4];
        t[5] = s[1];
        t[6] = s[14];
        t[7] = s[11];
        t[8] = s[8];
        t[9] = s[5];
        t[10] = s[2];
        t[11] = s[15];
        t[12] = s[12];
        t[13] = s[9];
        t[14] = s[6];
        t[15] = s[3];
        for (i = 0; i < 16; i++)
            s[i] = aes_inv_sbox[t[i]];
        aes_add_round(s, rk + r * 16);
        if (r != 0) {
            for (i = 0; i < 4; i++) {
                uint8_t *c = s + i * 4;
                uint8_t a0 = c[0], a1 = c[1], a2 = c[2], a3 = c[3];
                c[0] = (uint8_t)(aes_mul(a0, 14) ^ aes_mul(a1, 11) ^ aes_mul(a2, 13) ^ aes_mul(a3, 9));
                c[1] = (uint8_t)(aes_mul(a0, 9) ^ aes_mul(a1, 14) ^ aes_mul(a2, 11) ^ aes_mul(a3, 13));
                c[2] = (uint8_t)(aes_mul(a0, 13) ^ aes_mul(a1, 9) ^ aes_mul(a2, 14) ^ aes_mul(a3, 11));
                c[3] = (uint8_t)(aes_mul(a0, 11) ^ aes_mul(a1, 13) ^ aes_mul(a2, 9) ^ aes_mul(a3, 14));
            }
        }
    }
    memcpy(out, s, 16);
}

int fm_aes_ecb(const uint8_t *key, unsigned key_len, const uint8_t in[16], uint8_t out[16], int enc)
{
    uint8_t rk[240];
    unsigned rounds;
    if (key_len != 16 && key_len != 32)
        return -1;
    aes_expand(key, key_len, rk, &rounds);
    if (enc)
        aes_encrypt_block(rk, rounds, in, out);
    else
        aes_decrypt_block(rk, rounds, in, out);
    return 0;
}

int fm_aes_cbc(const uint8_t *key, unsigned key_len, const uint8_t iv[16], const uint8_t *in, uint8_t *out, size_t n,
               int enc)
{
    uint8_t rk[240];
    uint8_t prev[16], tmp[16];
    unsigned rounds;
    size_t off;
    if ((key_len != 16 && key_len != 32) || (n % 16) != 0)
        return -1;
    aes_expand(key, key_len, rk, &rounds);
    memcpy(prev, iv, 16);
    for (off = 0; off < n; off += 16) {
        if (enc) {
            int i;
            for (i = 0; i < 16; i++)
                tmp[i] = (uint8_t)(in[off + i] ^ prev[i]);
            aes_encrypt_block(rk, rounds, tmp, out + off);
            memcpy(prev, out + off, 16);
        } else {
            aes_decrypt_block(rk, rounds, in + off, tmp);
            {
                int i;
                for (i = 0; i < 16; i++)
                    out[off + i] = (uint8_t)(tmp[i] ^ prev[i]);
            }
            memcpy(prev, in + off, 16);
        }
    }
    return 0;
}

static void xts_mul(uint8_t t[16])
{
    int i;
    uint8_t cin = 0;
    uint8_t cout;
    for (i = 0; i < 16; i++) {
        cout = (uint8_t)(t[i] >> 7);
        t[i] = (uint8_t)((t[i] << 1) | cin);
        cin = cout;
    }
    if (cin)
        t[0] ^= 0x87;
}

int fm_aes_xts(const uint8_t *key, unsigned key_len, const uint8_t iv[16], const uint8_t *in, uint8_t *out, size_t n,
               int enc)
{
    uint8_t rk1[240], rk2[240];
    uint8_t tweak[16], block[16], tmp[16];
    unsigned rounds1, rounds2;
    size_t off;
    unsigned half;
    if ((key_len != 32 && key_len != 64) || n < 16)
        return -1;
    half = key_len / 2;
    aes_expand(key, half, rk1, &rounds1);
    aes_expand(key + half, half, rk2, &rounds2);
    aes_encrypt_block(rk2, rounds2, iv, tweak);
    for (off = 0; off + 16 <= n; off += 16) {
        int i;
        for (i = 0; i < 16; i++)
            block[i] = (uint8_t)(in[off + i] ^ tweak[i]);
        if (enc)
            aes_encrypt_block(rk1, rounds1, block, tmp);
        else
            aes_decrypt_block(rk1, rounds1, block, tmp);
        for (i = 0; i < 16; i++)
            out[off + i] = (uint8_t)(tmp[i] ^ tweak[i]);
        xts_mul(tweak);
    }
    if (off != n)
        return -1;
    return 0;
}
