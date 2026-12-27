#include "internal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/fs.h>
#include <argon2.h>

#define LUKS_SLOTS 8
#define AF_STRIPES 4000

typedef struct fm_luks {
    int fd;
    uint64_t size;
    uint64_t payload;
    unsigned sector;
    unsigned key_bytes;
    uint8_t master[64];
    char cipher[32];
    char mode[32];
    int xts;
    int essiv;
    int hash_sha1;
} fm_luks;

static int pread_all(int fd, void *buf, size_t n, uint64_t off)
{
    uint8_t *p = buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = pread(fd, p + got, n - got, (off_t)(off + got));
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            return -1;
        got += (size_t)r;
    }
    return 0;
}

static uint64_t dev_size(int fd)
{
    struct stat st;
    uint64_t bytes = 0;
    if (fstat(fd, &st) != 0)
        return 0;
    if (S_ISREG(st.st_mode))
        return (uint64_t)st.st_size;
    if (ioctl(fd, BLKGETSIZE64, &bytes) == 0)
        return bytes;
    return 0;
}

static void xor_buf(uint8_t *dst, const uint8_t *src, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        dst[i] ^= src[i];
}

static int af_merge(const uint8_t *src, unsigned stripes, unsigned key_bytes, uint8_t *out)
{
    uint8_t *buf = calloc(1, key_bytes);
    unsigned i;
    if (!buf)
        return -1;
    for (i = 0; i < stripes - 1; i++) {
        uint8_t hash[32];
        xor_buf(buf, src + (size_t)i * key_bytes, key_bytes);
        fm_sha256(buf, key_bytes, hash);
        memcpy(buf, hash, key_bytes > 32 ? 32 : key_bytes);
        if (key_bytes > 32) {
            fm_sha256(buf, 32, hash);
            memcpy(buf + 32, hash, key_bytes - 32);
        }
    }
    xor_buf(buf, src + (size_t)(stripes - 1) * key_bytes, key_bytes);
    memcpy(out, buf, key_bytes);
    free(buf);
    return 0;
}

static int decrypt_af(fm_luks *lk, const uint8_t *key, const uint8_t *src, size_t n, uint8_t *out)
{
    uint8_t iv[16];
    size_t off;
    memset(iv, 0, 16);
    for (off = 0; off < n; off += 512) {
        size_t chunk = n - off > 512 ? 512 : n - off;
        uint8_t sector[512];
        size_t use = chunk < 512 ? 512 : chunk;
        memset(sector, 0, 512);
        memcpy(sector, src + off, chunk);
        if (lk->xts) {
            uint8_t xiv[16];
            memset(xiv, 0, 16);
            xiv[0] = (uint8_t)(off / 512);
            if (fm_aes_xts(key, lk->key_bytes * 2 > 64 ? 64 : lk->key_bytes * 2, xiv, sector, sector, 512, 0) != 0)
                return -1;
        } else if (fm_aes_cbc(key, lk->key_bytes, iv, sector, sector, 512, 0) != 0) {
            return -1;
        }
        memcpy(out + off, sector, chunk);
        memcpy(iv, src + off + (use >= 16 ? use - 16 : 0), 16);
        (void)use;
    }
    return 0;
}

static int try_slot(fm_luks *lk, const uint8_t *hdr, int slot, const uint8_t *pass, size_t passlen)
{
    const uint8_t *ks = hdr + 208 + slot * 48;
    uint32_t active = fm_be32(ks);
    uint32_t iter = fm_be32(ks + 4);
    uint32_t stripes = fm_be32(ks + 44);
    uint32_t mat_off = fm_be32(ks + 40);
    uint8_t salt[32];
    uint8_t derived[64];
    uint8_t *af;
    uint8_t *plain;
    uint8_t master[64];
    uint8_t mk_digest[20];
    uint8_t mk_salt[32];
    uint32_t mk_iter;
    size_t af_len;
    uint8_t check[32];

    if (active != 0x00ac71f3u || iter == 0 || stripes == 0)
        return -1;
    memcpy(salt, ks + 8, 32);
    if (lk->hash_sha1) {
        if (fm_pbkdf2_sha1(pass, passlen, salt, 32, iter, derived, lk->key_bytes) != 0)
            return -1;
    } else if (fm_pbkdf2_sha256(pass, passlen, salt, 32, iter, derived, lk->key_bytes) != 0) {
        return -1;
    }
    af_len = (size_t)stripes * lk->key_bytes;
    af = malloc(af_len);
    plain = malloc(af_len);
    if (!af || !plain) {
        free(af);
        free(plain);
        return -1;
    }
    if (pread_all(lk->fd, af, af_len, (uint64_t)mat_off * 512ull) != 0 ||
        decrypt_af(lk, derived, af, af_len, plain) != 0 || af_merge(plain, stripes, lk->key_bytes, master) != 0) {
        free(af);
        free(plain);
        return -1;
    }
    free(af);
    free(plain);
    memcpy(mk_salt, hdr + 208 - 32, 32); /* wrong place; LUKS1 digest is at 208? */
    /* LUKS1: mk-digest at offset 208? Header layout:
       0 magic, 8 version, 10 cipher, 42 mode, 74 hash, 104 payload, 108 keybytes,
       112 mk-digest 20, 132 mk-digest-salt 32, 164 mk-digest-iter, 168 uuid, 208 keyslots */
    memcpy(mk_digest, hdr + 112, 20);
    memcpy(mk_salt, hdr + 132, 32);
    mk_iter = fm_be32(hdr + 164);
    if (lk->hash_sha1) {
        if (fm_pbkdf2_sha1(master, lk->key_bytes, mk_salt, 32, mk_iter, check, 20) != 0)
            return -1;
    } else if (fm_pbkdf2_sha256(master, lk->key_bytes, mk_salt, 32, mk_iter, check, 20) != 0) {
        return -1;
    }
    if (memcmp(check, mk_digest, 20) != 0)
        return -1;
    memcpy(lk->master, master, lk->key_bytes);
    return 0;
}

static int b64_decode(const char *in, uint8_t *out, size_t outlen, size_t *got)
{
    static const char *tab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = 0;
    unsigned val = 0;
    int bits = 0;
    if (!in)
        return -1;
    while (*in && *in != '"') {
        const char *p;
        if (*in == '=' || *in == '\n' || *in == '\r') {
            in++;
            continue;
        }
        p = strchr(tab, *in++);
        if (!p)
            return -1;
        val = (val << 6) | (unsigned)(p - tab);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= outlen)
                return -1;
            out[n++] = (uint8_t)((val >> bits) & 0xff);
        }
    }
    if (got)
        *got = n;
    return 0;
}

static const char *json_after(const char *json, const char *key)
{
    char pat[80];
    const char *p;
    snprintf(pat, sizeof pat, "\"%s\"", key);
    p = strstr(json, pat);
    if (!p)
        return NULL;
    p = strchr(p + strlen(pat), ':');
    if (!p)
        return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n')
        p++;
    return p;
}

static int json_str(const char *json, const char *key, char *out, size_t outlen)
{
    const char *p = json_after(json, key);
    size_t n = 0;
    if (!p || *p != '"')
        return -1;
    p++;
    while (*p && *p != '"' && n + 1 < outlen)
        out[n++] = *p++;
    out[n] = '\0';
    return n ? 0 : -1;
}

static int json_u64(const char *json, const char *key, uint64_t *out)
{
    const char *p = json_after(json, key);
    if (!p)
        return -1;
    if (*p == '"')
        p++;
    *out = strtoull(p, NULL, 10);
    return 0;
}

static int luks2_kdf(const char *slot, const uint8_t *pass, size_t passlen, uint8_t *out, size_t outlen)
{
    char type[32];
    char saltb64[128];
    char hash[32];
    uint8_t salt[64];
    size_t saltlen = 0;
    uint64_t time = 0, memory = 0, cpus = 0, iter = 0;

    if (json_str(slot, "type", type, sizeof type) != 0)
        return -1;
    if (json_str(slot, "salt", saltb64, sizeof saltb64) != 0 || b64_decode(saltb64, salt, sizeof salt, &saltlen) != 0)
        return -1;
    if (strcmp(type, "pbkdf2") == 0) {
        json_u64(slot, "iterations", &iter);
        json_str(slot, "hash", hash, sizeof hash);
        if (iter == 0)
            return -1;
        if (strncmp(hash, "sha1", 4) == 0)
            return fm_pbkdf2_sha1(pass, passlen, salt, saltlen, (unsigned)iter, out, outlen);
        return fm_pbkdf2_sha256(pass, passlen, salt, saltlen, (unsigned)iter, out, outlen);
    }
    json_u64(slot, "time", &time);
    json_u64(slot, "memory", &memory);
    json_u64(slot, "cpus", &cpus);
    if (time == 0 || memory == 0)
        return -1;
    if (cpus == 0)
        cpus = 1;
    if (strcmp(type, "argon2i") == 0)
        return argon2i_hash_raw((uint32_t)time, (uint32_t)memory, (uint32_t)cpus, pass, passlen, salt, saltlen, out,
                                outlen) == ARGON2_OK
                   ? 0
                   : -1;
    return argon2id_hash_raw((uint32_t)time, (uint32_t)memory, (uint32_t)cpus, pass, passlen, salt, saltlen, out,
                             outlen) == ARGON2_OK
               ? 0
               : -1;
}

static int parse_luks2(fm_luks *lk, const uint8_t *pass, size_t passlen, char *err, size_t errlen)
{
    uint8_t binhdr[4096];
    uint64_t hdr_size = 0;
    char *json;
    const char *slots;
    const char *seg;
    int slot;
    uint8_t master[64];
    int opened = 0;

    if (pread_all(lk->fd, binhdr, 4096, 0) != 0) {
        snprintf(err, errlen, "cannot read LUKS2 header");
        return -1;
    }
    hdr_size = fm_be64(binhdr + 8);
    if (hdr_size < 4096 || hdr_size > 16 * 1024 * 1024)
        hdr_size = 16384;
    json = malloc((size_t)hdr_size);
    if (!json) {
        snprintf(err, errlen, "out of memory");
        return -1;
    }
    if (pread_all(lk->fd, json, (size_t)hdr_size - 4096, 4096) != 0) {
        free(json);
        snprintf(err, errlen, "cannot read LUKS2 metadata");
        return -1;
    }
    json[hdr_size - 4096 - 1] = '\0';
    slots = strstr(json, "\"keyslots\"");
    seg = strstr(json, "\"segments\"");
    if (!slots || !seg) {
        free(json);
        snprintf(err, errlen, "LUKS2 metadata has no keyslots");
        return -1;
    }
    json_u64(seg, "offset", &lk->payload);
    json_u64(seg, "sector_size", &hdr_size);
    lk->sector = hdr_size >= 512 && hdr_size <= 4096 ? (unsigned)hdr_size : 512;
    {
        char enc[64];
        if (json_str(seg, "encryption", enc, sizeof enc) == 0) {
            snprintf(lk->mode, sizeof lk->mode, "%s", enc);
            lk->xts = strstr(enc, "xts") != NULL;
            lk->essiv = strstr(enc, "essiv") != NULL;
        } else {
            lk->xts = 1;
        }
    }
    json_u64(slots, "key_size", &hdr_size);
    lk->key_bytes = hdr_size >= 16 && hdr_size <= 64 ? (unsigned)hdr_size : 64;
    for (slot = 0; slot < 32 && !opened; slot++) {
        char key[8];
        char needle[16];
        const char *sp;
        char kdfjson[1024];
        char areajson[512];
        uint8_t derived[64];
        uint8_t *af = NULL, *plain = NULL;
        uint64_t area_off = 0, area_size = 0, stripes = 4000, kdf_key = 0;
        snprintf(key, sizeof key, "%d", slot);
        snprintf(needle, sizeof needle, "\"%d\"", slot);
        sp = strstr(slots, needle);
        if (!sp)
            continue;
        snprintf(kdfjson, sizeof kdfjson, "%s", sp);
        {
            const char *kdf = strstr(kdfjson, "\"kdf\"");
            const char *area = strstr(kdfjson, "\"area\"");
            if (!kdf || !area)
                continue;
            snprintf(kdfjson, sizeof kdfjson, "%s", kdf);
            snprintf(areajson, sizeof areajson, "%s", area);
        }
        json_u64(areajson, "offset", &area_off);
        json_u64(areajson, "size", &area_size);
        json_u64(kdfjson, "key_size", &kdf_key);
        if (kdf_key >= 16 && kdf_key <= 64)
            lk->key_bytes = (unsigned)kdf_key;
        {
            const char *afp = strstr(sp, "\"af\"");
            if (afp)
                json_u64(afp, "stripes", &stripes);
        }
        if (stripes == 0)
            stripes = 4000;
        if (luks2_kdf(kdfjson, pass, passlen, derived, lk->key_bytes) != 0)
            continue;
        if (area_size == 0)
            area_size = stripes * lk->key_bytes;
        af = malloc((size_t)area_size);
        plain = malloc((size_t)area_size);
        if (!af || !plain) {
            free(af);
            free(plain);
            continue;
        }
        if (pread_all(lk->fd, af, (size_t)area_size, area_off) == 0 &&
            decrypt_af(lk, derived, af, (size_t)area_size, plain) == 0 &&
            af_merge(plain, (unsigned)stripes, lk->key_bytes, master) == 0) {
            const char *dig = strstr(json, "\"digests\"");
            int ok = 1;
            if (dig) {
                char db64[128], sb64[128], hash[32];
                uint8_t digest[64], salt[64], check[64];
                size_t dlen = 0, slen = 0;
                uint64_t iter = 1000;
                json_str(dig, "digest", db64, sizeof db64);
                json_str(dig, "salt", sb64, sizeof sb64);
                json_str(dig, "hash", hash, sizeof hash);
                json_u64(dig, "iterations", &iter);
                if (b64_decode(db64, digest, sizeof digest, &dlen) == 0 &&
                    b64_decode(sb64, salt, sizeof salt, &slen) == 0 && dlen && slen && iter) {
                    if (strncmp(hash, "sha1", 4) == 0)
                        fm_pbkdf2_sha1(master, lk->key_bytes, salt, slen, (unsigned)iter, check, dlen);
                    else
                        fm_pbkdf2_sha256(master, lk->key_bytes, salt, slen, (unsigned)iter, check, dlen);
                    ok = memcmp(check, digest, dlen) == 0;
                }
            }
            if (ok) {
                memcpy(lk->master, master, lk->key_bytes);
                opened = 1;
            }
        }
        free(af);
        free(plain);
    }
    free(json);
    if (!opened) {
        snprintf(err, errlen, "LUKS passphrase did not open this volume");
        return -1;
    }
    if (lk->size > lk->payload)
        lk->size -= lk->payload;
    else
        lk->size = 0;
    return 0;
}

fm_luks *fm_luks_open(const char *path, const char *secret, const char *key_file, char *err, size_t errlen)
{
    fm_luks *lk = calloc(1, sizeof *lk);
    uint8_t hdr[592];
    uint8_t pass[512];
    size_t passlen = 0;
    int slot;
    uint16_t ver;

    if (!lk) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    lk->fd = open(path, O_RDONLY | O_CLOEXEC);
    if (lk->fd < 0) {
        snprintf(err, errlen, "open %s: %s", path, strerror(errno));
        free(lk);
        return NULL;
    }
    lk->size = dev_size(lk->fd);
    lk->sector = 512;
    if (pread_all(lk->fd, hdr, sizeof hdr, 0) != 0 || memcmp(hdr, "LUKS\xba\xbe", 6) != 0) {
        snprintf(err, errlen, "not a LUKS volume");
        fm_luks_close(lk);
        return NULL;
    }
    ver = fm_be16(hdr + 6);
    if (key_file && key_file[0]) {
        int kfd = open(key_file, O_RDONLY | O_CLOEXEC);
        ssize_t n;
        if (kfd < 0) {
            snprintf(err, errlen, "cannot read key file");
            fm_luks_close(lk);
            return NULL;
        }
        n = read(kfd, pass, sizeof pass);
        close(kfd);
        if (n < 0)
            n = 0;
        passlen = (size_t)n;
        while (passlen && (pass[passlen - 1] == '\n' || pass[passlen - 1] == '\r'))
            passlen--;
    } else if (secret) {
        passlen = strlen(secret);
        if (passlen > sizeof pass)
            passlen = sizeof pass;
        memcpy(pass, secret, passlen);
    }
    if (ver == 2) {
        if (parse_luks2(lk, pass, passlen, err, errlen) != 0) {
            fm_luks_close(lk);
            return NULL;
        }
        return lk;
    }
    memcpy(lk->cipher, hdr + 8, 32);
    memcpy(lk->mode, hdr + 40, 32);
    lk->cipher[31] = '\0';
    lk->mode[31] = '\0';
    lk->payload = (uint64_t)fm_be32(hdr + 104) * 512ull;
    lk->key_bytes = fm_be32(hdr + 108);
    lk->xts = strstr(lk->mode, "xts") != NULL;
    lk->essiv = strstr(lk->mode, "essiv") != NULL;
    {
        char hash[32];
        memcpy(hash, hdr + 72, 32);
        hash[31] = '\0';
        lk->hash_sha1 = strncmp(hash, "sha1", 4) == 0;
    }
    if (lk->key_bytes == 0 || lk->key_bytes > 64) {
        snprintf(err, errlen, "LUKS key size is not usable");
        fm_luks_close(lk);
        return NULL;
    }
    for (slot = 0; slot < LUKS_SLOTS; slot++) {
        if (try_slot(lk, hdr, slot, pass, passlen) == 0) {
            if (lk->size > lk->payload)
                lk->size -= lk->payload;
            else
                lk->size = 0;
            return lk;
        }
    }
    snprintf(err, errlen, "LUKS passphrase did not open this volume");
    fm_luks_close(lk);
    return NULL;
}

int fm_luks_pread(fm_luks *lk, void *buf, size_t n, uint64_t off)
{
    uint8_t *out = buf;
    size_t done = 0;
    if (!lk)
        return -1;
    if (off >= lk->size)
        return 0;
    if (off + n > lk->size)
        n = (size_t)(lk->size - off);
    while (done < n) {
        uint64_t pos = off + done;
        uint64_t sec = pos / 512;
        uint32_t in_sec = (uint32_t)(pos % 512);
        size_t chunk = 512 - in_sec;
        uint8_t cipher[512], plain[512], iv[16];
        if (chunk > n - done)
            chunk = n - done;
        if (pread_all(lk->fd, cipher, 512, lk->payload + sec * 512ull) != 0)
            return -1;
        memset(iv, 0, 16);
        if (lk->xts) {
            iv[0] = (uint8_t)sec;
            iv[1] = (uint8_t)(sec >> 8);
            iv[2] = (uint8_t)(sec >> 16);
            iv[3] = (uint8_t)(sec >> 24);
            if (fm_aes_xts(lk->master, lk->key_bytes, iv, cipher, plain, 512, 0) != 0)
                return -1;
        } else {
            if (lk->essiv) {
                uint8_t salt[32], essiv_key[32];
                uint8_t secbuf[16];
                fm_sha256(lk->master, lk->key_bytes, salt);
                memcpy(essiv_key, salt, lk->key_bytes > 32 ? 32 : lk->key_bytes);
                memset(secbuf, 0, 16);
                secbuf[0] = (uint8_t)sec;
                secbuf[1] = (uint8_t)(sec >> 8);
                secbuf[2] = (uint8_t)(sec >> 16);
                secbuf[3] = (uint8_t)(sec >> 24);
                fm_aes_ecb(essiv_key, lk->key_bytes >= 32 ? 32 : 16, secbuf, iv, 1);
            } else {
                iv[0] = (uint8_t)sec;
                iv[1] = (uint8_t)(sec >> 8);
                iv[2] = (uint8_t)(sec >> 16);
                iv[3] = (uint8_t)(sec >> 24);
            }
            if (fm_aes_cbc(lk->master, lk->key_bytes, iv, cipher, plain, 512, 0) != 0)
                return -1;
        }
        memcpy(out + done, plain + in_sec, chunk);
        done += chunk;
    }
    return (int)n;
}

uint64_t fm_luks_size(const fm_luks *lk)
{
    return lk ? lk->size : 0;
}

void fm_luks_close(fm_luks *lk)
{
    if (!lk)
        return;
    if (lk->fd >= 0)
        close(lk->fd);
    free(lk);
}
