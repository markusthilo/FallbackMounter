#include "internal.h"

#include <errno.h>
#include <time.h>
#include <ntfs-3g/attrib.h>
#include <ntfs-3g/dir.h>
#include <ntfs-3g/layout.h>
#include <ntfs-3g/ntfstime.h>
#include <ntfs-3g/unistr.h>
#include <ntfs-3g/volume.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct nt_file {
    ntfs_inode *ni;
    ntfs_attr *data;
} nt_file;

typedef struct nt_fs {
    ntfs_volume *vol;
    nt_file *open[64];
    int nopen;
} nt_fs;

static int nt_is_dir(ntfs_inode *ni)
{
    uint32_t flags = le32_to_cpu(ni->flags);
    if (ni->mrec && (le16_to_cpu(ni->mrec->flags) & 0x0002))
        return 1;
    /* 0x10 is the directory attribute. 0x10000000 is the $I30 index bit,
       which is how this volume marks its root directory. */
    if (flags & 0x10000010u)
        return 1;
    return 0;
}

static int nt_mode(ntfs_inode *ni)
{
    uint32_t flags = le32_to_cpu(ni->flags);
    if (flags & 0x400)
        return S_IFLNK | 0777;
    if (nt_is_dir(ni))
        return S_IFDIR | 0555;
    return S_IFREG | 0444;
}

static ntfs_inode *nt_lookup(nt_fs *nfs, const char *path)
{
    char full[4096];
    if (!path || !path[0])
        return ntfs_inode_open(nfs->vol, FILE_root);
    snprintf(full, sizeof full, "/%s", path);
    return ntfs_pathname_to_inode(nfs->vol, NULL, full);
}

static void *nt_open(const char *dev, char *err, size_t errlen)
{
    nt_fs *nfs = calloc(1, sizeof *nfs);
    if (!nfs) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    /* FORENSIC reads a dirty or hibernated volume without replaying the log
       and without removing hiberfil.sys. */
    nfs->vol = ntfs_mount(dev, NTFS_MNT_RDONLY | NTFS_MNT_FORENSIC);
    if (!nfs->vol) {
        snprintf(err, errlen, "NTFS volume cannot be opened%s%s", errno ? ": " : "", errno ? strerror(errno) : "");
        free(nfs);
        return NULL;
    }
    return nfs;
}

static void nt_close(void *priv)
{
    nt_fs *nfs = priv;
    int i;
    if (!nfs)
        return;
    for (i = 0; i < nfs->nopen; i++) {
        if (!nfs->open[i])
            continue;
        if (nfs->open[i]->data)
            ntfs_attr_close(nfs->open[i]->data);
        if (nfs->open[i]->ni)
            ntfs_inode_close(nfs->open[i]->ni);
        free(nfs->open[i]);
    }
    ntfs_umount(nfs->vol, FALSE);
    free(nfs);
}

static int nt_getattr(void *priv, const char *path, struct stat *st)
{
    nt_fs *nfs = priv;
    ntfs_inode *ni = nt_lookup(nfs, path);
    if (!ni)
        return -ENOENT;
    memset(st, 0, sizeof *st);
    st->st_ino = ni->mft_no;
    st->st_mode = nt_mode(ni);
    st->st_nlink = ni->mrec && le16_to_cpu(ni->mrec->link_count) ? le16_to_cpu(ni->mrec->link_count) : 1;
    st->st_size = S_ISDIR(st->st_mode) ? 0 : ni->data_size;
    st->st_blocks = ni->allocated_size > 0 ? (blkcnt_t)(ni->allocated_size / 512) : 0;
    st->st_blksize = ni->vol && ni->vol->cluster_size > 0 ? (blksize_t)ni->vol->cluster_size : 4096;
    st->st_atim = ntfs2timespec(ni->last_access_time);
    st->st_mtim = ntfs2timespec(ni->last_data_change_time);
    st->st_ctim = ntfs2timespec(ni->last_mft_change_time);
    ntfs_inode_close(ni);
    return 0;
}

struct nt_dir_ctx {
    int (*cb)(void *, const char *);
    void *user;
    int stop;
};

static int nt_fill(void *dirent, const ntfschar *name, const int name_len, const int name_type, const s64 pos,
                   const MFT_REF mref, const unsigned dt_type)
{
    struct nt_dir_ctx *ctx = dirent;
    char *utf = NULL;
    int n;
    (void)pos;
    (void)mref;
    (void)dt_type;
    if (ctx->stop)
        return 0;
    if (name_type == FILE_NAME_DOS)
        return 0;
    n = ntfs_ucstombs(name, name_len, &utf, 0);
    if (n < 0 || !utf)
        return 0;
    if (strcmp(utf, ".") != 0 && strcmp(utf, "..") != 0) {
        if (ctx->cb(ctx->user, utf) != 0)
            ctx->stop = 1;
    }
    free(utf);
    return 0;
}

static int nt_readdir(void *priv, const char *path, int (*cb)(void *, const char *), void *user)
{
    nt_fs *nfs = priv;
    ntfs_inode *ni = nt_lookup(nfs, path);
    struct nt_dir_ctx ctx;
    s64 pos = 0;
    if (!ni)
        return -ENOENT;
    if (!nt_is_dir(ni)) {
        ntfs_inode_close(ni);
        return -ENOTDIR;
    }
    ctx.cb = cb;
    ctx.user = user;
    ctx.stop = 0;
    ntfs_readdir(ni, &pos, &ctx, nt_fill);
    ntfs_inode_close(ni);
    return 0;
}

static int nt_readlink(void *priv, const char *path, char *buf, size_t buflen)
{
    nt_fs *nfs = priv;
    ntfs_inode *ni = nt_lookup(nfs, path);
    ntfs_attr *attr;
    uint8_t raw[1024];
    s64 n;
    uint16_t off;
    uint16_t len;
    const uint8_t *names;
    size_t i;
    size_t out = 0;
    if (!ni)
        return -ENOENT;
    if (!(le32_to_cpu(ni->flags) & 0x400) || buflen == 0) {
        ntfs_inode_close(ni);
        return -EINVAL;
    }
    attr = ntfs_attr_open(ni, AT_REPARSE_POINT, AT_UNNAMED, 0);
    if (!attr) {
        ntfs_inode_close(ni);
        return -EIO;
    }
    n = ntfs_attr_pread(attr, 0, sizeof raw, raw);
    ntfs_attr_close(attr);
    ntfs_inode_close(ni);
    if (n < 20)
        return -EIO;
    off = (uint16_t)(raw[16] | (raw[17] << 8));
    len = (uint16_t)(raw[18] | (raw[19] << 8));
    names = raw + 20;
    if ((size_t)off + len > (size_t)n)
        return -EIO;
    for (i = 0; i + 1 < len && out + 1 < buflen; i += 2) {
        unsigned c = names[off + i] | (names[off + i + 1] << 8);
        if (c < 128)
            buf[out++] = (char)c;
        else if (c < 0x800 && out + 2 < buflen) {
            buf[out++] = (char)(0xC0 | (c >> 6));
            buf[out++] = (char)(0x80 | (c & 0x3F));
        }
    }
    buf[out] = '\0';
    return 0;
}

static int nt_open_file(void *priv, const char *path, uint64_t *fh)
{
    nt_fs *nfs = priv;
    ntfs_inode *ni = nt_lookup(nfs, path);
    nt_file *slot;
    int i;
    if (!ni)
        return -ENOENT;
    if (nt_is_dir(ni)) {
        ntfs_inode_close(ni);
        return -EISDIR;
    }
    for (i = 0; i < nfs->nopen; i++) {
        if (!nfs->open[i])
            break;
    }
    if (i == nfs->nopen) {
        if (nfs->nopen >= (int)(sizeof nfs->open / sizeof nfs->open[0])) {
            ntfs_inode_close(ni);
            return -EMFILE;
        }
        nfs->nopen++;
    }
    slot = calloc(1, sizeof *slot);
    if (!slot) {
        ntfs_inode_close(ni);
        return -ENOMEM;
    }
    slot->ni = ni;
    slot->data = ntfs_attr_open(ni, AT_DATA, AT_UNNAMED, 0);
    if (!slot->data) {
        ntfs_inode_close(ni);
        free(slot);
        return -EIO;
    }
    nfs->open[i] = slot;
    *fh = (uint64_t)i + 1;
    return 0;
}

static int nt_pread(void *priv, uint64_t fh, void *buf, size_t n, off_t off)
{
    nt_fs *nfs = priv;
    nt_file *slot;
    s64 got;
    if (fh == 0 || fh > (uint64_t)nfs->nopen || !nfs->open[fh - 1])
        return -EBADF;
    slot = nfs->open[fh - 1];
    got = ntfs_attr_pread(slot->data, off, (s64)n, buf);
    if (got < 0)
        return -EIO;
    return (int)got;
}

static void nt_release(void *priv, uint64_t fh)
{
    nt_fs *nfs = priv;
    nt_file *slot;
    if (fh == 0 || fh > (uint64_t)nfs->nopen)
        return;
    slot = nfs->open[fh - 1];
    if (!slot)
        return;
    ntfs_attr_close(slot->data);
    ntfs_inode_close(slot->ni);
    free(slot);
    nfs->open[fh - 1] = NULL;
}

static const char *nt_names[] = {"ntfs", "ntfs3", NULL};

const char **fm_nt_names(void)
{
    return nt_names;
}
void *fm_nt_open(const char *dev, char *err, size_t errlen)
{
    return nt_open(dev, err, errlen);
}
void fm_nt_close(void *priv)
{
    nt_close(priv);
}
int fm_nt_getattr(void *priv, const char *path, struct stat *st)
{
    return nt_getattr(priv, path, st);
}
int fm_nt_readdir(void *priv, const char *path, int (*cb)(void *, const char *), void *user)
{
    return nt_readdir(priv, path, cb, user);
}
int fm_nt_readlink(void *priv, const char *path, char *buf, size_t buflen)
{
    return nt_readlink(priv, path, buf, buflen);
}
int fm_nt_open_file(void *priv, const char *path, uint64_t *fh)
{
    return nt_open_file(priv, path, fh);
}
int fm_nt_pread(void *priv, uint64_t fh, void *buf, size_t n, off_t off)
{
    return nt_pread(priv, fh, buf, n, off);
}
void fm_nt_release(void *priv, uint64_t fh)
{
    nt_release(priv, fh);
}
void fm_nt_meta(void *priv, const char *path, FILE *fp)
{
    nt_fs *nfs = priv;
    ntfs_inode *ni = nt_lookup(nfs, path);
    struct timespec created;
    if (!ni)
        return;
    created = ntfs2timespec(ni->creation_time);
    fprintf(fp, ",\"flags\":\"0x%x\",\"data_size\":%lld,\"allocated_size\":%lld,\"creation_time\":%lld,\"creation_time_nsec\":%ld",
            (unsigned)le32_to_cpu(ni->flags), (long long)ni->data_size, (long long)ni->allocated_size,
            (long long)created.tv_sec, created.tv_nsec);
    if (test_nino_flag(ni, v3_Extensions))
        fprintf(fp, ",\"owner_id\":%u,\"security_id\":%u,\"quota_charged\":%llu,\"usn\":%llu", le32_to_cpu(ni->owner_id),
                le32_to_cpu(ni->security_id), (unsigned long long)le64_to_cpu(ni->quota_charged),
                (unsigned long long)le64_to_cpu(ni->usn));
    ntfs_inode_close(ni);
}
