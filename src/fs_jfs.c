#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define JFS_SUPER 0x8000
#define JFS_AIT16 0xD000
#define JFS_NAME 256

typedef struct jfs_xad {
    uint64_t off;
    uint64_t addr;
    uint32_t len;
} jfs_xad;

typedef struct jfs_file {
    uint32_t ino;
    uint64_t size;
} jfs_file;

typedef struct jfs_fs {
    int fd;
    uint32_t bsize;
    uint8_t map_ino[512];
    int nopen;
    jfs_file *open[32];
} jfs_fs;

static int pread_full(int fd, void *buf, size_t n, off_t off)
{
    uint8_t *p = buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = pread(fd, p + got, n - got, off + (off_t)got);
        if (r == 0)
            break;
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        got += (size_t)r;
    }
    if (got < n)
        memset(p + got, 0, n - got);
    return 0;
}

static uint64_t pxd_addr(const uint8_t *p)
{
    return ((uint64_t)p[3] << 32) | fm_le32(p + 4);
}

static uint32_t pxd_len(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

static int parse_xads(const uint8_t *xt, jfs_xad *out, int max)
{
    uint16_t next = fm_le16(xt + 2);
    int count;
    int i;
    if (next < 2)
        return 0;
    count = next - 2;
    if (count > max)
        count = max;
    for (i = 0; i < count; i++) {
        const uint8_t *x = xt + 16 + (size_t)i * 16;
        out[i].off = ((uint64_t)x[3] << 32) | fm_le32(x + 4);
        out[i].len = (uint32_t)x[8] | ((uint32_t)x[9] << 8) | ((uint32_t)x[10] << 16);
        out[i].addr = ((uint64_t)x[11] << 32) | fm_le32(x + 12);
    }
    return count;
}

static int map_xt(const uint8_t *xt, uint64_t logical, uint64_t *phys)
{
    jfs_xad xad[8];
    int n = parse_xads(xt, xad, 8);
    int i;
    for (i = 0; i < n; i++) {
        if (logical >= xad[i].off && logical < xad[i].off + xad[i].len) {
            *phys = xad[i].addr + (logical - xad[i].off);
            return 0;
        }
    }
    return -1;
}

static int read_inode(const jfs_fs *j, uint32_t ino, uint8_t *buf)
{
    uint32_t iag = ino / 4096u;
    uint32_t ext = (ino % 4096u) / 32u;
    uint32_t idx = ino % 32u;
    uint64_t page = 0;
    uint8_t *iagb;
    const uint8_t *pxd;
    uint64_t addr;
    uint32_t len;
    uint64_t blk;
    if (map_xt(j->map_ino + 240, (uint64_t)iag + 1, &page) != 0)
        return -1;
    iagb = malloc(j->bsize < 4096 ? 4096 : j->bsize);
    if (!iagb)
        return -1;
    if (pread_full(j->fd, iagb, j->bsize < 4096 ? 4096 : j->bsize, (off_t)page * j->bsize) != 0) {
        free(iagb);
        return -1;
    }
    pxd = iagb + 3072 + ext * 8;
    len = pxd_len(pxd);
    addr = pxd_addr(pxd);
    free(iagb);
    if (addr == 0 || len == 0)
        return -1;
    blk = addr + idx / 8u;
    return pread_full(j->fd, buf, 512, (off_t)blk * j->bsize + (off_t)(idx % 8u) * 512);
}

static void utf16_name(const uint8_t *p, unsigned nchars, char *out, size_t outlen)
{
    unsigned i;
    size_t o = 0;
    for (i = 0; i < nchars && o + 1 < outlen; i++) {
        uint16_t ch = fm_le16(p + i * 2);
        if (ch < 0x80)
            out[o++] = (char)ch;
        else
            out[o++] = '?';
    }
    out[o] = '\0';
}

#define JFS_BT_LEAF 0x02u
#define JFS_BT_INTERNAL 0x04u

static int dir_slot_name(const uint8_t *e, char *ent, size_t entlen, uint32_t *child)
{
    unsigned nlen = e[5];
    if (nlen == 0 || nlen > 11)
        return -1;
    utf16_name(e + 6, nlen, ent, entlen);
    if (child)
        *child = fm_le32(e);
    return ent[0] ? 0 : -1;
}

static int dir_walk_page(const jfs_fs *j, const uint8_t *page, uint32_t pagesz, int root, const char *want,
                         uint32_t *child, int (*cb)(void *, const char *), void *user, int depth)
{
    uint8_t flag = page[0];
    unsigned next = page[1];
    unsigned slot;
    unsigned maxslot;
    uint32_t hdr = root ? 16u : 32u;
    if (depth > 16 || pagesz < hdr + 32)
        return want ? -1 : 0;
    maxslot = (pagesz - hdr) / 32u;
    if (next < maxslot)
        maxslot = next;
    if (flag & JFS_BT_INTERNAL) {
        for (slot = 0; slot < maxslot; slot++) {
            const uint8_t *e = page + hdr + slot * 32;
            uint64_t addr = pxd_addr(e);
            uint32_t len = pxd_len(e);
            uint8_t *childpg;
            uint32_t bytes;
            int rc;
            if (addr == 0 || len == 0)
                continue;
            bytes = len * j->bsize;
            if (bytes < 512 || bytes > 65536)
                continue;
            childpg = malloc(bytes);
            if (!childpg)
                return -1;
            if (pread_full(j->fd, childpg, bytes, (off_t)addr * j->bsize) != 0) {
                free(childpg);
                continue;
            }
            rc = dir_walk_page(j, childpg, bytes, 0, want, child, cb, user, depth + 1);
            free(childpg);
            if (want && rc == 0)
                return 0;
            if (!want && rc != 0)
                return rc;
        }
        return want ? -1 : 0;
    }
    for (slot = 0; slot < maxslot; slot++) {
        const uint8_t *e = page + hdr + slot * 32;
        char ent[JFS_NAME];
        uint32_t ino = 0;
        if (dir_slot_name(e, ent, sizeof ent, &ino) != 0)
            continue;
        if (want) {
            if (strcmp(ent, want) == 0) {
                if (child)
                    *child = ino;
                return ino ? 0 : -1;
            }
        } else if (strcmp(ent, ".") != 0 && strcmp(ent, "..") != 0 && cb && cb(user, ent) != 0) {
            return 0;
        }
    }
    return want ? -1 : 0;
}

static int dir_find(const jfs_fs *j, const uint8_t *ino, const char *name, uint32_t *child)
{
    if (!S_ISDIR(fm_le16(ino + 52)))
        return -1;
    return dir_walk_page(j, ino + 240, 256, 1, name, child, NULL, NULL, 0);
}

static int lookup(const jfs_fs *j, const char *path, uint8_t *ino, uint32_t *nr)
{
    uint32_t cur = 2;
    const char *p = path ? path : "";
    if (read_inode(j, cur, ino) != 0)
        return -1;
    while (*p == '/')
        p++;
    while (*p) {
        char name[JFS_NAME];
        size_t n = 0;
        uint32_t child = 0;
        while (p[n] && p[n] != '/' && n + 1 < sizeof name) {
            name[n] = p[n];
            n++;
        }
        name[n] = '\0';
        p += n;
        while (*p == '/')
            p++;
        if (!n)
            continue;
        if (dir_find(j, ino, name, &child) != 0 || read_inode(j, child, ino) != 0)
            return -1;
        cur = child;
    }
    if (nr)
        *nr = cur;
    return 0;
}

static int read_bytes(const jfs_fs *j, const uint8_t *ino, uint64_t pos, void *buf, size_t n, size_t *got)
{
    uint8_t *dst = buf;
    uint64_t size = fm_le64(ino + 24);
    size_t done = 0;
    if (pos >= size) {
        *got = 0;
        return 0;
    }
    if (pos + n > size)
        n = (size_t)(size - pos);
    if (S_ISLNK(fm_le16(ino + 52)) && size < 128 && fm_le64(ino + 32) == 0) {
        memcpy(dst, ino + 256, n);
        *got = n;
        return 0;
    }
    while (done < n) {
        uint64_t here = pos + done;
        uint64_t bno = here / j->bsize;
        uint32_t boff = (uint32_t)(here % j->bsize);
        size_t chunk = j->bsize - boff;
        uint64_t phys = 0;
        if (chunk > n - done)
            chunk = n - done;
        if (map_xt(ino + 240, bno, &phys) != 0)
            return -1;
        if (pread_full(j->fd, dst + done, chunk, (off_t)phys * j->bsize + boff) != 0)
            return -1;
        done += chunk;
    }
    *got = done;
    return 0;
}

static void fill_stat(const jfs_fs *j, const uint8_t *ino, uint32_t nr, struct stat *st)
{
    memset(st, 0, sizeof *st);
    st->st_mode = fm_le16(ino + 52);
    st->st_nlink = fm_le32(ino + 40);
    st->st_uid = fm_le32(ino + 44);
    st->st_gid = fm_le32(ino + 48);
    st->st_size = (off_t)fm_le64(ino + 24);
    st->st_blocks = (blkcnt_t)(fm_le64(ino + 32) * (j->bsize / 512));
    st->st_blksize = (blksize_t)j->bsize;
    st->st_ino = nr;
    st->st_atime = (time_t)fm_le32(ino + 56);
    st->st_atim.tv_nsec = (long)fm_le32(ino + 60);
    st->st_ctime = (time_t)fm_le32(ino + 64);
    st->st_ctim.tv_nsec = (long)fm_le32(ino + 68);
    st->st_mtime = (time_t)fm_le32(ino + 72);
    st->st_mtim.tv_nsec = (long)fm_le32(ino + 76);
    if (!st->st_nlink)
        st->st_nlink = 1;
}

static int jfs_getattr(void *priv, const char *path, struct stat *st)
{
    uint8_t ino[512];
    uint32_t nr = 0;
    if (lookup(priv, path, ino, &nr) != 0)
        return -ENOENT;
    fill_stat(priv, ino, nr, st);
    return 0;
}

static int jfs_readdir(void *priv, const char *path, int (*cb)(void *, const char *), void *user)
{
    uint8_t ino[512];
    if (lookup(priv, path, ino, NULL) != 0)
        return -ENOENT;
    if (!S_ISDIR(fm_le16(ino + 52)))
        return -ENOTDIR;
    return dir_walk_page(priv, ino + 240, 256, 1, NULL, NULL, cb, user, 0);
}

static int jfs_readlink(void *priv, const char *path, char *buf, size_t buflen)
{
    uint8_t ino[512];
    size_t got = 0;
    if (!buflen)
        return -EINVAL;
    if (lookup(priv, path, ino, NULL) != 0)
        return -ENOENT;
    if (!S_ISLNK(fm_le16(ino + 52)))
        return -EINVAL;
    if (read_bytes(priv, ino, 0, buf, buflen - 1, &got) != 0)
        return -EIO;
    buf[got] = '\0';
    return 0;
}

static int jfs_open_file(void *priv, const char *path, uint64_t *fh)
{
    jfs_fs *j = priv;
    uint8_t ino[512];
    uint32_t nr = 0;
    jfs_file *slot;
    int i;
    if (lookup(j, path, ino, &nr) != 0)
        return -ENOENT;
    if (S_ISDIR(fm_le16(ino + 52)))
        return -EISDIR;
    for (i = 0; i < j->nopen; i++) {
        if (!j->open[i])
            break;
    }
    if (i == j->nopen) {
        if (j->nopen >= (int)(sizeof j->open / sizeof j->open[0]))
            return -EMFILE;
        j->nopen++;
    }
    slot = calloc(1, sizeof *slot);
    if (!slot)
        return -ENOMEM;
    slot->ino = nr;
    slot->size = fm_le64(ino + 24);
    j->open[i] = slot;
    *fh = (uint64_t)i + 1;
    return 0;
}

static int jfs_pread(void *priv, uint64_t fh, void *buf, size_t n, off_t off)
{
    jfs_fs *j = priv;
    uint8_t ino[512];
    size_t got = 0;
    if (fh == 0 || fh > (uint64_t)j->nopen || !j->open[fh - 1] || off < 0)
        return -EBADF;
    if (read_inode(j, j->open[fh - 1]->ino, ino) != 0)
        return -EIO;
    if (read_bytes(j, ino, (uint64_t)off, buf, n, &got) != 0)
        return -EIO;
    return (int)got;
}

static void jfs_release(void *priv, uint64_t fh)
{
    jfs_fs *j = priv;
    if (fh == 0 || fh > (uint64_t)j->nopen)
        return;
    free(j->open[fh - 1]);
    j->open[fh - 1] = NULL;
}

static void jfs_meta(void *priv, const char *path, FILE *fp)
{
    uint8_t ino[512];
    if (lookup(priv, path, ino, NULL) != 0)
        return;
    fprintf(fp, ",\"generation\":%u,\"links\":%u", fm_le32(ino + 12), fm_le32(ino + 40));
}

static void *jfs_open(const char *dev, char *err, size_t errlen)
{
    uint8_t sb[64];
    jfs_fs *j;
    int fd = open(dev, O_RDONLY);
    if (fd < 0) {
        snprintf(err, errlen, "cannot open %s", dev);
        return NULL;
    }
    if (pread_full(fd, sb, sizeof sb, JFS_SUPER) != 0 || memcmp(sb, "JFS1", 4) != 0) {
        close(fd);
        snprintf(err, errlen, "jfs superblock was not found");
        return NULL;
    }
    j = calloc(1, sizeof *j);
    if (!j) {
        close(fd);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    j->fd = fd;
    j->bsize = fm_le32(sb + 16);
    if (j->bsize < 512 || j->bsize > 8192 ||
        pread_full(fd, j->map_ino, 512, JFS_AIT16) != 0 || fm_le32(j->map_ino + 8) != 16) {
        close(fd);
        free(j);
        snprintf(err, errlen, "jfs filesystem cannot be read");
        return NULL;
    }
    return j;
}

static void jfs_close(void *priv)
{
    jfs_fs *j = priv;
    int i;
    if (!j)
        return;
    for (i = 0; i < j->nopen; i++)
        free(j->open[i]);
    if (j->fd >= 0)
        close(j->fd);
    free(j);
}

static const char *jfs_names[] = {"jfs", NULL};

const char **fm_jfs_names(void)
{
    return jfs_names;
}
void *fm_jfs_open(const char *dev, char *err, size_t errlen)
{
    return jfs_open(dev, err, errlen);
}
void fm_jfs_close(void *priv)
{
    jfs_close(priv);
}
int fm_jfs_getattr(void *priv, const char *path, struct stat *st)
{
    return jfs_getattr(priv, path, st);
}
int fm_jfs_readdir(void *priv, const char *path, int (*cb)(void *, const char *), void *user)
{
    return jfs_readdir(priv, path, cb, user);
}
int fm_jfs_readlink(void *priv, const char *path, char *buf, size_t buflen)
{
    return jfs_readlink(priv, path, buf, buflen);
}
int fm_jfs_open_file(void *priv, const char *path, uint64_t *fh)
{
    return jfs_open_file(priv, path, fh);
}
int fm_jfs_pread(void *priv, uint64_t fh, void *buf, size_t n, off_t off)
{
    return jfs_pread(priv, fh, buf, n, off);
}
void fm_jfs_release(void *priv, uint64_t fh)
{
    jfs_release(priv, fh);
}
void fm_jfs_meta(void *priv, const char *path, FILE *fp)
{
    jfs_meta(priv, path, fp);
}
