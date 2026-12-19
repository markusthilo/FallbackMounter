#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ZFS_LABEL (256 * 1024)
#define ZFS_UB_OFF (128 * 1024)
#define ZFS_UB_SIZE 1024
#define ZFS_UB_COUNT 128
#define ZFS_MAGIC 0x00bab10cULL
#define ZFS_COMPRESS_OFF 2
#define ZFS_COMPRESS_EMPTY 4
#define ZFS_COMPRESS_LZ4 15
#define ZFS_OT_ZNODE 17
#define ZFS_OT_SA 44
#define ZFS_ZBT_MICRO ((1ULL << 63) + 3)

typedef struct zfile {
    uint8_t dnode[512];
    uint64_t size;
} zfile;

typedef struct zfs_fs {
    int fd;
    uint8_t meta[512];
    uint64_t root_obj;
    zfile *open[64];
    int nopen;
} zfs_fs;

static int pread_full(int fd, void *buf, size_t n, off_t off)
{
    uint8_t *p = buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = pread(fd, p + got, n - got, off + (off_t)got);
        if (r <= 0)
            return -1;
        got += (size_t)r;
    }
    return 0;
}

static int lz4_block(const uint8_t *src, size_t slen, uint8_t *dst, size_t dlen)
{
    size_t si = 0;
    size_t di = 0;
    while (di < dlen) {
        uint8_t token;
        size_t lit;
        size_t match;
        uint16_t offset;
        uint8_t s;
        size_t i;
        if (si >= slen)
            return -1;
        token = src[si++];
        lit = token >> 4;
        if (lit == 15) {
            do {
                if (si >= slen)
                    return -1;
                s = src[si++];
                lit += s;
            } while (s == 255);
        }
        if (si + lit > slen || di + lit > dlen)
            return -1;
        memcpy(dst + di, src + si, lit);
        si += lit;
        di += lit;
        if (di == dlen)
            return 0;
        if (si + 2 > slen)
            return -1;
        offset = (uint16_t)(src[si] | (src[si + 1] << 8));
        si += 2;
        if (offset == 0 || offset > di)
            return -1;
        match = (size_t)(token & 15) + 4;
        if ((token & 15) == 15) {
            do {
                if (si >= slen)
                    return -1;
                s = src[si++];
                match += s;
            } while (s == 255);
        }
        if (di + match > dlen)
            return -1;
        for (i = 0; i < match; i++)
            dst[di + i] = dst[di - offset + i];
        di += match;
    }
    return 0;
}

static uint64_t bp_lsize(const uint8_t *bp)
{
    uint64_t prop = fm_le64(bp + 48);
    return ((prop & 0xffff) + 1) << 9;
}

static uint64_t bp_psize(const uint8_t *bp)
{
    uint64_t prop = fm_le64(bp + 48);
    return (((prop >> 16) & 0xffff) + 1) << 9;
}

static int bp_compress(const uint8_t *bp)
{
    uint64_t prop = fm_le64(bp + 48);
    return (int)((prop >> 32) & 0x7f);
}

static int bp_level(const uint8_t *bp)
{
    uint64_t prop = fm_le64(bp + 48);
    return (int)((prop >> 56) & 0x1f);
}

static int bp_empty(const uint8_t *bp)
{
    uint64_t birth = fm_le64(bp + 80);
    return birth == 0;
}

static int read_bp(zfs_fs *z, const uint8_t *bp, uint8_t **out, size_t *outlen, int depth);

static int materialise(zfs_fs *z, const uint8_t *bp, uint8_t **out, size_t *outlen)
{
    uint64_t word0 = fm_le64(bp);
    uint64_t word1 = fm_le64(bp + 8);
    uint64_t vdev = word0 >> 32;
    uint64_t asize = (word0 & 0xffffff) << 9;
    uint64_t offset = (word1 & ((1ULL << 63) - 1)) << 9;
    int gang = (word1 >> 63) & 1;
    uint64_t lsize = bp_lsize(bp);
    uint64_t psize = bp_psize(bp);
    int comp = bp_compress(bp);
    uint8_t *phys;
    uint8_t *logical;
    if (gang)
        return -1;
    if (vdev != 0 || asize == 0 || psize == 0 || lsize == 0 || lsize > 16 * 1024 * 1024)
        return -1;
    phys = malloc((size_t)psize);
    logical = malloc((size_t)lsize);
    if (!phys || !logical) {
        free(phys);
        free(logical);
        return -1;
    }
    if (pread_full(z->fd, phys, (size_t)psize, (off_t)offset) != 0) {
        free(phys);
        free(logical);
        return -1;
    }
    if (comp == ZFS_COMPRESS_OFF || comp == 0) {
        memcpy(logical, phys, lsize < psize ? (size_t)lsize : (size_t)psize);
        if (lsize > psize)
            memset(logical + psize, 0, (size_t)(lsize - psize));
    } else if (comp == ZFS_COMPRESS_EMPTY) {
        memset(logical, 0, (size_t)lsize);
    } else if (comp == ZFS_COMPRESS_LZ4) {
        if (lz4_block(phys, (size_t)psize, logical, (size_t)lsize) != 0) {
            free(phys);
            free(logical);
            return -1;
        }
    } else {
        free(phys);
        free(logical);
        return -1;
    }
    free(phys);
    *out = logical;
    *outlen = (size_t)lsize;
    return 0;
}

static int read_bp(zfs_fs *z, const uint8_t *bp, uint8_t **out, size_t *outlen, int depth)
{
    int level;
    uint8_t *block = NULL;
    size_t len = 0;
    if (depth > 6)
        return -1;
    if (bp_empty(bp)) {
        size_t lsize = (size_t)bp_lsize(bp);
        if (lsize == 512)
            lsize = 0;
        *out = calloc(1, lsize ? lsize : 1);
        if (!*out)
            return -1;
        *outlen = lsize;
        return 0;
    }
    level = bp_level(bp);
    if (materialise(z, bp, &block, &len) != 0)
        return -1;
    if (level == 0) {
        *out = block;
        *outlen = len;
        return 0;
    }
    {
        size_t count = len / 128;
        size_t i;
        size_t total = 0;
        uint8_t *joined = NULL;
        for (i = 0; i < count; i++) {
            uint8_t *part = NULL;
            size_t plen = 0;
            uint8_t *grown;
            if (bp_empty(block + i * 128) && bp_lsize(block + i * 128) <= 512)
                continue;
            if (read_bp(z, block + i * 128, &part, &plen, depth + 1) != 0) {
                free(block);
                free(joined);
                return -1;
            }
            grown = realloc(joined, total + plen);
            if (!grown) {
                free(part);
                free(block);
                free(joined);
                return -1;
            }
            joined = grown;
            memcpy(joined + total, part, plen);
            total += plen;
            free(part);
        }
        free(block);
        *out = joined ? joined : calloc(1, 1);
        *outlen = total;
        return *out ? 0 : -1;
    }
}

static const uint8_t *dnode_bonus(const uint8_t *dn, uint16_t *bonuslen)
{
    uint8_t nblkptr = dn[3];
    *bonuslen = fm_le16(dn + 10);
    return dn + 64 + (size_t)nblkptr * 128;
}

static int dnode_block(const uint8_t *dn, uint64_t blkid, uint8_t *bp_out)
{
    uint8_t nlevels = dn[2];
    uint8_t nblkptr = dn[3];
    uint8_t shift = dn[1];
    if (nlevels <= 1) {
        if (blkid >= nblkptr)
            return -1;
        memcpy(bp_out, dn + 64 + (size_t)blkid * 128, 128);
        return 0;
    }
    if (nlevels == 2 && shift >= 7 && nblkptr > 0) {
        uint32_t per = (1u << shift) / 128;
        uint32_t which = per ? (uint32_t)(blkid / per) : 0;
        uint32_t idx = per ? (uint32_t)(blkid % per) : 0;
        uint8_t *indirect = NULL;
        size_t len = 0;
        if (which >= nblkptr)
            return -1;
        /* The indirect block is addressed by the dnode blkptr. A zfs_fs is
           required to read it, so callers with nlevels > 1 use dnode_read. */
        (void)indirect;
        (void)len;
        (void)idx;
        return -1;
    }
    return -1;
}

static int dnode_read(zfs_fs *z, const uint8_t *dn, void *dst, size_t n, uint64_t off)
{
    uint16_t sectors = fm_le16(dn + 8);
    uint32_t blksz = sectors ? ((uint32_t)sectors << 9) : 512;
    uint8_t *out = dst;
    size_t done = 0;
    if (dn[2] > 2)
        return -1;
    while (done < n) {
        uint64_t blkid = (off + done) / blksz;
        uint32_t skip = (uint32_t)((off + done) % blksz);
        uint8_t bp[128];
        uint8_t *block = NULL;
        size_t len = 0;
        size_t take;
        if (dn[2] == 2) {
            uint8_t shift = dn[1];
            uint32_t per = (1u << shift) / 128;
            uint32_t which = per ? (uint32_t)(blkid / per) : 0;
            uint32_t idx = per ? (uint32_t)(blkid % per) : 0;
            uint8_t ibp[128];
            uint8_t *indirect = NULL;
            size_t ilen = 0;
            if (which >= dn[3] || dnode_block(dn, which, ibp) != 0)
                return -1;
            /* dnode_block only returns direct pointers. The level-1 pointer
               sits in the dnode; read it, then index it. */
            memcpy(ibp, dn + 64 + (size_t)which * 128, 128);
            if (read_bp(z, ibp, &indirect, &ilen, 0) != 0)
                return -1;
            if ((size_t)(idx + 1) * 128 > ilen) {
                free(indirect);
                return -1;
            }
            memcpy(bp, indirect + (size_t)idx * 128, 128);
            free(indirect);
        } else if (dnode_block(dn, blkid, bp) != 0) {
            return -1;
        }
        if (read_bp(z, bp, &block, &len, 0) != 0)
            return -1;
        if (skip >= len) {
            free(block);
            return -1;
        }
        take = len - skip;
        if (take > n - done)
            take = n - done;
        memcpy(out + done, block + skip, take);
        free(block);
        done += take;
    }
    return 0;
}

static int zap_lookup(zfs_fs *z, const uint8_t *dn, const char *key, uint64_t *value)
{
    uint16_t sectors = fm_le16(dn + 8);
    uint32_t blksz = sectors ? ((uint32_t)sectors << 9) : 512;
    uint8_t *block = malloc(blksz);
    size_t i;
    if (!block)
        return -1;
    if (dnode_read(z, dn, block, blksz, 0) != 0) {
        free(block);
        return -1;
    }
    if (fm_le64(block) != ZFS_ZBT_MICRO) {
        free(block);
        return -1;
    }
    for (i = 40; i + 64 <= blksz; i += 64) {
        const char *name = (const char *)(block + i + 14);
        if (name[0] && strcmp(name, key) == 0) {
            *value = fm_le64(block + i);
            free(block);
            return 0;
        }
    }
    free(block);
    return -1;
}

static int load_object(zfs_fs *z, uint64_t obj, uint8_t dn[512])
{
    return dnode_read(z, z->meta, dn, 512, obj * 512);
}

static int zap_u64(const uint8_t *bonus, size_t bonuslen, size_t index, uint64_t *out)
{
    if ((index + 1) * 8 > bonuslen)
        return -1;
    *out = fm_le64(bonus + index * 8);
    return 0;
}

static void *zfs_open(const char *dev, char *err, size_t errlen)
{
    zfs_fs *z = calloc(1, sizeof *z);
    off_t size;
    off_t labels[4];
    int best_set = 0;
    uint64_t best_txg = 0;
    uint8_t rootbp[128];
    uint8_t *mos = NULL;
    size_t moslen = 0;
    uint8_t dir[512];
    uint8_t ds[512];
    uint8_t master[512];
    uint16_t bonuslen = 0;
    const uint8_t *bonus;
    uint64_t root_dataset = 0;
    uint64_t head = 0;
    uint64_t root_obj = 0;
    int l;
    int u;
    if (!z) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    z->fd = open(dev, O_RDONLY | O_CLOEXEC);
    if (z->fd < 0) {
        snprintf(err, errlen, "cannot open ZFS vdev");
        free(z);
        return NULL;
    }
    size = lseek(z->fd, 0, SEEK_END);
    if (size < (off_t)ZFS_LABEL * 4) {
        snprintf(err, errlen, "ZFS vdev is too small");
        close(z->fd);
        free(z);
        return NULL;
    }
    labels[0] = 0;
    labels[1] = ZFS_LABEL;
    labels[2] = size - 2 * ZFS_LABEL;
    labels[3] = size - ZFS_LABEL;
    memset(rootbp, 0, sizeof rootbp);
    for (l = 0; l < 4; l++) {
        for (u = 0; u < ZFS_UB_COUNT; u++) {
            uint8_t ub[168];
            uint64_t txg;
            if (pread_full(z->fd, ub, sizeof ub, labels[l] + ZFS_UB_OFF + (off_t)u * ZFS_UB_SIZE) != 0)
                continue;
            if (fm_le64(ub) != ZFS_MAGIC)
                continue;
            txg = fm_le64(ub + 16);
            if (!best_set || txg >= best_txg) {
                best_set = 1;
                best_txg = txg;
                memcpy(rootbp, ub + 40, 128);
            }
        }
    }
    if (!best_set) {
        snprintf(err, errlen, "ZFS uberblock was not found");
        close(z->fd);
        free(z);
        return NULL;
    }
    if (read_bp(z, rootbp, &mos, &moslen, 0) != 0 || moslen < 1024) {
        snprintf(err, errlen, "ZFS pool object set cannot be read");
        free(mos);
        close(z->fd);
        free(z);
        return NULL;
    }
    memcpy(z->meta, mos, 512);
    free(mos);
    if (load_object(z, 1, dir) != 0 || zap_lookup(z, dir, "root_dataset", &root_dataset) != 0) {
        snprintf(err, errlen, "ZFS pool directory cannot be read");
        close(z->fd);
        free(z);
        return NULL;
    }
    if (load_object(z, root_dataset, dir) != 0) {
        snprintf(err, errlen, "ZFS dataset directory cannot be read");
        close(z->fd);
        free(z);
        return NULL;
    }
    bonus = dnode_bonus(dir, &bonuslen);
    if (zap_u64(bonus, bonuslen, 1, &head) != 0 || load_object(z, head, ds) != 0) {
        snprintf(err, errlen, "ZFS dataset cannot be read");
        close(z->fd);
        free(z);
        return NULL;
    }
    bonus = dnode_bonus(ds, &bonuslen);
    if (bonuslen < 128 + 128) {
        snprintf(err, errlen, "ZFS dataset bonus is too small");
        close(z->fd);
        free(z);
        return NULL;
    }
    if (read_bp(z, bonus + 128, &mos, &moslen, 0) != 0 || moslen < 512) {
        snprintf(err, errlen, "ZFS filesystem object set cannot be read");
        free(mos);
        close(z->fd);
        free(z);
        return NULL;
    }
    memcpy(z->meta, mos, 512);
    free(mos);
    if (load_object(z, 1, master) != 0 || zap_lookup(z, master, "ROOT", &root_obj) != 0 || root_obj == 0) {
        snprintf(err, errlen, "ZFS master node cannot be read");
        close(z->fd);
        free(z);
        return NULL;
    }
    z->root_obj = root_obj;
    return z;
}

static void zfs_close(void *priv)
{
    zfs_fs *z = priv;
    int i;
    if (!z)
        return;
    for (i = 0; i < z->nopen; i++)
        free(z->open[i]);
    if (z->fd >= 0)
        close(z->fd);
    free(z);
}

static int znode_info(const uint8_t *dn, int *mode, uint64_t *size)
{
    uint16_t bonuslen = 0;
    const uint8_t *bonus = dnode_bonus(dn, &bonuslen);
    if (dn[4] == ZFS_OT_SA)
        return -1;
    if (bonuslen >= 88) {
        *mode = (int)fm_le64(bonus + 72);
        *size = fm_le64(bonus + 80);
        return 0;
    }
    *mode = (dn[0] == 20 || dn[0] == 21) ? S_IFDIR | 0555 : S_IFREG | 0444;
    *size = 0;
    return 0;
}

static int walk(zfs_fs *z, const char *path, uint8_t dn[512], int *root)
{
    char copy[4096];
    char *save = NULL;
    char *part;
    uint64_t obj = z->root_obj;
    *root = 1;
    if (load_object(z, obj, dn) != 0)
        return -1;
    if (!path || !path[0])
        return 0;
    snprintf(copy, sizeof copy, "%s", path);
    for (part = strtok_r(copy, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        uint64_t child = 0;
        *root = 0;
        if (zap_lookup(z, dn, part, &child) != 0 || child == 0)
            return -1;
        obj = child;
        if (load_object(z, obj, dn) != 0)
            return -1;
    }
    return 0;
}

static int zfs_getattr(void *priv, const char *path, struct stat *st)
{
    zfs_fs *z = priv;
    uint8_t dn[512];
    int root = 0;
    int mode = 0;
    uint64_t size = 0;
    if (walk(z, path, dn, &root) != 0)
        return -ENOENT;
    if (znode_info(dn, &mode, &size) != 0)
        return -EIO;
    memset(st, 0, sizeof *st);
    st->st_mode = mode ? mode : (S_IFREG | 0444);
    if (root || dn[0] == 20)
        st->st_mode = (st->st_mode & ~S_IFMT) | S_IFDIR;
    st->st_nlink = 1;
    st->st_size = S_ISDIR(st->st_mode) ? 0 : (off_t)size;
    st->st_ino = 1;
    {
        uint16_t bonuslen = 0;
        const uint8_t *bonus = dnode_bonus(dn, &bonuslen);
        if (bonus && bonuslen >= 88) {
            st->st_atim.tv_sec = (time_t)fm_le64(bonus);
            st->st_atim.tv_nsec = (long)fm_le64(bonus + 8);
            st->st_mtim.tv_sec = (time_t)fm_le64(bonus + 16);
            st->st_mtim.tv_nsec = (long)fm_le64(bonus + 24);
            st->st_ctim.tv_sec = (time_t)fm_le64(bonus + 32);
            st->st_ctim.tv_nsec = (long)fm_le64(bonus + 40);
        }
    }
    return 0;
}

struct zlist {
    char **names;
    int n;
    int cap;
};

static int zfs_readdir(void *priv, const char *path, int (*cb)(void *, const char *), void *user)
{
    zfs_fs *z = priv;
    uint8_t dn[512];
    int root = 0;
    uint16_t sectors;
    uint32_t blksz;
    uint8_t *block;
    size_t i;
    if (walk(z, path, dn, &root) != 0)
        return -ENOENT;
    if (!root && dn[0] != 20 && dn[0] != 21)
        return -ENOTDIR;
    sectors = fm_le16(dn + 8);
    blksz = sectors ? ((uint32_t)sectors << 9) : 512;
    block = malloc(blksz);
    if (!block)
        return -ENOMEM;
    if (dnode_read(z, dn, block, blksz, 0) != 0 || fm_le64(block) != ZFS_ZBT_MICRO) {
        free(block);
        return -EIO;
    }
    for (i = 40; i + 64 <= blksz; i += 64) {
        const char *name = (const char *)(block + i + 14);
        if (name[0] && strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            if (cb(user, name) != 0)
                break;
        }
    }
    free(block);
    return 0;
}

static int zfs_readlink(void *priv, const char *path, char *buf, size_t buflen)
{
    zfs_fs *z = priv;
    uint8_t dn[512];
    int root = 0;
    int mode = 0;
    uint64_t size = 0;
    size_t n;
    if (buflen == 0)
        return -EINVAL;
    if (walk(z, path, dn, &root) != 0)
        return -ENOENT;
    if (znode_info(dn, &mode, &size) != 0 || !S_ISLNK(mode))
        return -EINVAL;
    n = size < buflen - 1 ? (size_t)size : buflen - 1;
    if (n && dnode_read(z, dn, buf, n, 0) != 0)
        return -EIO;
    buf[n] = '\0';
    return 0;
}

static int zfs_open_file(void *priv, const char *path, uint64_t *fh)
{
    zfs_fs *z = priv;
    uint8_t dn[512];
    int root = 0;
    int mode = 0;
    uint64_t size = 0;
    zfile *slot;
    int i;
    if (walk(z, path, dn, &root) != 0)
        return -ENOENT;
    if (znode_info(dn, &mode, &size) != 0)
        return -EIO;
    if (S_ISDIR(mode) || root || dn[0] == 20)
        return -EISDIR;
    if (S_ISLNK(mode) || !S_ISREG(mode))
        return -EPERM;
    for (i = 0; i < z->nopen; i++) {
        if (!z->open[i])
            break;
    }
    if (i == z->nopen) {
        if (z->nopen >= (int)(sizeof z->open / sizeof z->open[0]))
            return -EMFILE;
        z->nopen++;
    }
    slot = calloc(1, sizeof *slot);
    if (!slot)
        return -ENOMEM;
    memcpy(slot->dnode, dn, 512);
    slot->size = size;
    z->open[i] = slot;
    *fh = (uint64_t)i + 1;
    return 0;
}

static int zfs_pread(void *priv, uint64_t fh, void *buf, size_t n, off_t off)
{
    zfs_fs *z = priv;
    zfile *slot;
    if (fh == 0 || fh > (uint64_t)z->nopen || !z->open[fh - 1])
        return -EBADF;
    slot = z->open[fh - 1];
    if (off < 0 || (uint64_t)off >= slot->size)
        return 0;
    if ((uint64_t)off + n > slot->size)
        n = (size_t)(slot->size - (uint64_t)off);
    if (dnode_read(z, slot->dnode, buf, n, (uint64_t)off) != 0)
        return -EIO;
    return (int)n;
}

static void zfs_release(void *priv, uint64_t fh)
{
    zfs_fs *z = priv;
    if (fh == 0 || fh > (uint64_t)z->nopen)
        return;
    free(z->open[fh - 1]);
    z->open[fh - 1] = NULL;
}

static const char *zfs_names[] = {"zfs", "zfs_member", NULL};

const char **fm_zfs_names(void)
{
    return zfs_names;
}
void *fm_zfs_open(const char *dev, char *err, size_t errlen)
{
    return zfs_open(dev, err, errlen);
}
void fm_zfs_close(void *p)
{
    zfs_close(p);
}
int fm_zfs_getattr(void *p, const char *path, struct stat *st)
{
    return zfs_getattr(p, path, st);
}
int fm_zfs_readdir(void *p, const char *path, int (*cb)(void *, const char *), void *u)
{
    return zfs_readdir(p, path, cb, u);
}
int fm_zfs_readlink(void *p, const char *path, char *b, size_t n)
{
    return zfs_readlink(p, path, b, n);
}
int fm_zfs_open_file(void *p, const char *path, uint64_t *fh)
{
    return zfs_open_file(p, path, fh);
}
int fm_zfs_pread(void *p, uint64_t fh, void *b, size_t n, off_t off)
{
    return zfs_pread(p, fh, b, n, off);
}
void fm_zfs_release(void *p, uint64_t fh)
{
    zfs_release(p, fh);
}
void fm_zfs_meta(void *priv, const char *path, FILE *fp)
{
    zfs_fs *z = priv;
    uint8_t dn[512];
    int root = 0;
    uint16_t bonuslen = 0;
    const uint8_t *bonus;
    if (walk(z, path, dn, &root) != 0)
        return;
    bonus = dnode_bonus(dn, &bonuslen);
    if (!bonus || bonuslen < 88)
        return;
    fprintf(fp, ",\"crtime\":%llu,\"crtime_nsec\":%llu", (unsigned long long)fm_le64(bonus + 48),
            (unsigned long long)fm_le64(bonus + 56));
}
