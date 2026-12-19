#include "internal.h"

#include <errno.h>
#include <ext2fs/ext2fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct ext_file {
    ext2_file_t file;
    ext2_ino_t ino;
} ext_file;

typedef struct ext_fs {
    ext2_filsys fs;
    ext_file *open[64];
    int nopen;
} ext_fs;

static void ext_time(uint32_t base, uint32_t extra, int have, time_t *sec, long *nsec)
{
    uint64_t t = base;
    if (have) {
        t |= (uint64_t)(extra & 3u) << 32;
        *nsec = (long)(extra >> 2);
    } else {
        *nsec = 0;
    }
    *sec = (time_t)t;
}

static void ext_stat(ext2_filsys fs, ext2_ino_t ino, struct ext2_inode_large *inode, struct stat *st)
{
    int extra = inode->i_extra_isize;
    memset(st, 0, sizeof *st);
    st->st_ino = ino;
    st->st_mode = inode->i_mode;
    st->st_nlink = inode->i_links_count;
    st->st_uid = inode->i_uid | ((uint32_t)inode->osd2.linux2.l_i_uid_high << 16);
    st->st_gid = inode->i_gid | ((uint32_t)inode->osd2.linux2.l_i_gid_high << 16);
    st->st_size = inode->i_size;
    if ((inode->i_mode & S_IFMT) == S_IFREG && fs->super->s_feature_ro_compat & EXT4_FEATURE_RO_COMPAT_HUGE_FILE)
        st->st_size |= (off_t)inode->i_size_high << 32;
    st->st_blocks = (blkcnt_t)(inode->i_blocks | ((uint64_t)inode->osd2.linux2.l_i_blocks_hi << 32));
    st->st_blksize = fs->blocksize > 0 ? fs->blocksize : 4096;
    ext_time(inode->i_atime, inode->i_atime_extra, extra >= 16, &st->st_atim.tv_sec, &st->st_atim.tv_nsec);
    ext_time(inode->i_mtime, inode->i_mtime_extra, extra >= 12, &st->st_mtim.tv_sec, &st->st_mtim.tv_nsec);
    ext_time(inode->i_ctime, inode->i_ctime_extra, extra >= 8, &st->st_ctim.tv_sec, &st->st_ctim.tv_nsec);
}

static int ext_ino(ext_fs *efs, const char *path, ext2_ino_t *ino, struct ext2_inode_large *inode, char *err,
                   size_t errlen)
{
    errcode_t rc;
    const char *look = path && path[0] ? path : "/";
    *ino = EXT2_ROOT_INO;
    memset(inode, 0, sizeof *inode);
    if (path && path[0]) {
        rc = ext2fs_namei(efs->fs, EXT2_ROOT_INO, EXT2_ROOT_INO, look, ino);
        if (rc) {
            if (err && errlen)
                snprintf(err, errlen, "%s", error_message(rc));
            return -ENOENT;
        }
    }
    rc = ext2fs_read_inode_full(efs->fs, *ino, (struct ext2_inode *)inode, sizeof *inode);
    if (rc) {
        if (err && errlen)
            snprintf(err, errlen, "%s", error_message(rc));
        return -EIO;
    }
    return 0;
}

static void *ext_open(const char *dev, char *err, size_t errlen)
{
    ext_fs *efs = calloc(1, sizeof *efs);
    errcode_t rc;
    int flags = EXT2_FLAG_SOFTSUPP_FEATURES | EXT2_FLAG_64BITS;
    if (!efs) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    rc = ext2fs_open(dev, flags, 0, 0, unix_io_manager, &efs->fs);
    if (rc) {
        snprintf(err, errlen, "%s", error_message(rc));
        free(efs);
        return NULL;
    }
    return efs;
}

static void ext_close(void *priv)
{
    ext_fs *efs = priv;
    int i;
    if (!efs)
        return;
    for (i = 0; i < efs->nopen; i++) {
        if (efs->open[i]) {
            if (efs->open[i]->file)
                ext2fs_file_close(efs->open[i]->file);
            free(efs->open[i]);
        }
    }
    ext2fs_close(efs->fs);
    free(efs);
}

static int ext_getattr(void *priv, const char *path, struct stat *st)
{
    ext_fs *efs = priv;
    ext2_ino_t ino;
    struct ext2_inode_large inode;
    if (ext_ino(efs, path, &ino, &inode, NULL, 0) != 0)
        return -ENOENT;
    ext_stat(efs->fs, ino, &inode, st);
    return 0;
}

struct ext_dir_ctx {
    int (*cb)(void *, const char *);
    void *user;
};

static int ext_dir_cb(struct ext2_dir_entry *dirent, int offset, int blocksize, char *buf, void *priv)
{
    struct ext_dir_ctx *ctx = priv;
    char name[256];
    unsigned len = dirent->name_len;
    (void)offset;
    (void)blocksize;
    (void)buf;
    if (len >= sizeof name)
        len = sizeof name - 1;
    memcpy(name, dirent->name, len);
    name[len] = '\0';
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    if (ctx->cb(ctx->user, name) != 0)
        return DIRENT_ABORT;
    return 0;
}

static int ext_readdir(void *priv, const char *path, int (*cb)(void *, const char *), void *user)
{
    ext_fs *efs = priv;
    ext2_ino_t ino;
    struct ext2_inode_large inode;
    struct ext_dir_ctx ctx;
    errcode_t rc;
    if (ext_ino(efs, path, &ino, &inode, NULL, 0) != 0)
        return -ENOENT;
    if (!S_ISDIR(inode.i_mode))
        return -ENOTDIR;
    ctx.cb = cb;
    ctx.user = user;
    rc = ext2fs_dir_iterate(efs->fs, ino, 0, NULL, ext_dir_cb, &ctx);
    if (rc && rc != EXT2_ET_DIR_NO_SPACE)
        return -EIO;
    return 0;
}

static int ext_readlink(void *priv, const char *path, char *buf, size_t buflen)
{
    ext_fs *efs = priv;
    ext2_ino_t ino;
    struct ext2_inode_large inode;
    unsigned len;
    if (buflen == 0)
        return -EINVAL;
    if (ext_ino(efs, path, &ino, &inode, NULL, 0) != 0)
        return -ENOENT;
    if (!S_ISLNK(inode.i_mode))
        return -EINVAL;
    len = inode.i_size;
    if (len >= buflen)
        len = (unsigned)buflen - 1;
    if (ext2fs_is_fast_symlink((struct ext2_inode *)&inode)) {
        memcpy(buf, (char *)inode.i_block, len);
    } else {
        ext2_file_t file;
        unsigned got = 0;
        errcode_t rc = ext2fs_file_open(efs->fs, ino, 0, &file);
        if (rc)
            return -EIO;
        rc = ext2fs_file_read(file, buf, len, &got);
        ext2fs_file_close(file);
        if (rc)
            return -EIO;
        len = got;
    }
    buf[len] = '\0';
    return 0;
}

static int ext_open_file(void *priv, const char *path, uint64_t *fh)
{
    ext_fs *efs = priv;
    ext2_ino_t ino;
    struct ext2_inode_large inode;
    ext_file *slot;
    errcode_t rc;
    int i;
    if (ext_ino(efs, path, &ino, &inode, NULL, 0) != 0)
        return -ENOENT;
    if (S_ISDIR(inode.i_mode))
        return -EISDIR;
    if (!S_ISREG(inode.i_mode))
        return -EPERM;
    for (i = 0; i < efs->nopen; i++) {
        if (!efs->open[i])
            break;
    }
    if (i == efs->nopen) {
        if (efs->nopen >= (int)(sizeof efs->open / sizeof efs->open[0]))
            return -EMFILE;
        efs->nopen++;
    }
    slot = calloc(1, sizeof *slot);
    if (!slot)
        return -ENOMEM;
    rc = ext2fs_file_open(efs->fs, ino, 0, &slot->file);
    if (rc) {
        free(slot);
        return -EIO;
    }
    slot->ino = ino;
    efs->open[i] = slot;
    *fh = (uint64_t)i + 1;
    return 0;
}

static int ext_pread(void *priv, uint64_t fh, void *buf, size_t n, off_t off)
{
    ext_fs *efs = priv;
    ext_file *slot;
    unsigned got = 0;
    errcode_t rc;
    if (fh == 0 || fh > (uint64_t)efs->nopen || !efs->open[fh - 1])
        return -EBADF;
    slot = efs->open[fh - 1];
    rc = ext2fs_file_llseek(slot->file, (uint64_t)off, EXT2_SEEK_SET, NULL);
    if (rc)
        return -EIO;
    rc = ext2fs_file_read(slot->file, buf, (unsigned)n, &got);
    if (rc)
        return -EIO;
    return (int)got;
}

static void ext_release(void *priv, uint64_t fh)
{
    ext_fs *efs = priv;
    ext_file *slot;
    if (fh == 0 || fh > (uint64_t)efs->nopen)
        return;
    slot = efs->open[fh - 1];
    if (!slot)
        return;
    ext2fs_file_close(slot->file);
    free(slot);
    efs->open[fh - 1] = NULL;
}

static const char *ext_names[] = {"ext2", "ext3", "ext4", NULL};

const char **fm_ext_names(void)
{
    return ext_names;
}
void *fm_ext_open(const char *dev, char *err, size_t errlen)
{
    return ext_open(dev, err, errlen);
}
void fm_ext_close(void *priv)
{
    ext_close(priv);
}
int fm_ext_getattr(void *priv, const char *path, struct stat *st)
{
    return ext_getattr(priv, path, st);
}
int fm_ext_readdir(void *priv, const char *path, int (*cb)(void *, const char *), void *user)
{
    return ext_readdir(priv, path, cb, user);
}
int fm_ext_readlink(void *priv, const char *path, char *buf, size_t buflen)
{
    return ext_readlink(priv, path, buf, buflen);
}
int fm_ext_open_file(void *priv, const char *path, uint64_t *fh)
{
    return ext_open_file(priv, path, fh);
}
int fm_ext_pread(void *priv, uint64_t fh, void *buf, size_t n, off_t off)
{
    return ext_pread(priv, fh, buf, n, off);
}
void fm_ext_release(void *priv, uint64_t fh)
{
    ext_release(priv, fh);
}
void fm_ext_meta(void *priv, const char *path, FILE *fp)
{
    ext_fs *efs = priv;
    ext2_ino_t ino;
    struct ext2_inode_large inode;
    time_t sec;
    long nsec;
    uint64_t blocks;
    if (ext_ino(efs, path, &ino, &inode, NULL, 0) != 0)
        return;
    blocks = inode.i_blocks | ((uint64_t)inode.osd2.linux2.l_i_blocks_hi << 32);
    fprintf(fp,
            ",\"flags\":\"0x%x\",\"generation\":%u,\"links\":%u,\"blocks\":%llu,\"block_size\":%d,\"dtime\":%u,"
            "\"file_acl\":%u",
            inode.i_flags, inode.i_generation, inode.i_links_count, (unsigned long long)blocks,
            efs->fs->blocksize > 0 ? efs->fs->blocksize : 0, inode.i_dtime,
            inode.i_file_acl | ((uint32_t)inode.osd2.linux2.l_i_file_acl_high << 16));
    if (inode.i_extra_isize >= 24) {
        ext_time(inode.i_crtime, inode.i_crtime_extra, inode.i_extra_isize >= 24, &sec, &nsec);
        fprintf(fp, ",\"crtime\":%lld,\"crtime_nsec\":%ld", (long long)sec, nsec);
    }
    if (inode.i_extra_isize >= 32)
        fprintf(fp, ",\"projid\":%u", inode.i_projid);
}
