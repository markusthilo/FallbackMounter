#include "internal.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

static void trim_copy(char *s)
{
    fm_trim_trailing(s);
}

int fm_is_mounted(const char *path)
{
    FILE *f;
    char line[FM_PATH_MAX * 2];
    char resolved[FM_PATH_MAX];
    const char *needle = path;

    if (!path)
        return 0;
    if (fm_realpath(path, resolved, sizeof resolved) == 0)
        needle = resolved;
    f = fopen("/proc/self/mountinfo", "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *sep = strstr(line, " - ");
        char *p = line;
        int field = 0;
        char *mnt = NULL;
        if (!sep)
            continue;
        *sep = '\0';
        while ((p = strchr(p, ' ')) != NULL) {
            p++;
            field++;
            if (field == 4) {
                mnt = p;
                break;
            }
        }
        if (!mnt)
            continue;
        {
            char *sp = strchr(mnt, ' ');
            char decoded[FM_PATH_MAX];
            size_t di = 0;
            if (sp)
                *sp = '\0';
            for (const char *r = mnt; *r && di + 1 < sizeof decoded; ) {
                if (r[0] == '\\' && r[1] >= '0' && r[1] <= '7' && r[2] >= '0' && r[2] <= '7' &&
                    r[3] >= '0' && r[3] <= '7') {
                    decoded[di++] = (char)(((r[1] - '0') << 6) | ((r[2] - '0') << 3) | (r[3] - '0'));
                    r += 4;
                } else {
                    decoded[di++] = *r++;
                }
            }
            decoded[di] = '\0';
            if (strcmp(decoded, needle) == 0) {
                fclose(f);
                return 1;
            }
        }
    }
    fclose(f);
    return 0;
}

int fm_umount_path(const char *path, int lazy, char *err, size_t errlen)
{
    char *argv[6];
    int n = 0;
    char local[256];

    if (err && errlen)
        err[0] = '\0';
    if (!path || !path[0] || !fm_is_mounted(path))
        return 0;
    argv[n++] = "umount";
    if (lazy)
        argv[n++] = "-l";
    argv[n++] = (char *)path;
    argv[n++] = NULL;
    if (fm_exec_ok(argv, NULL, local, sizeof local) == 0)
        return 0;
    trim_copy(local);
    if (err && errlen)
        snprintf(err, errlen, "%s", local[0] ? local : "umount failed");
    return -1;
}

static int loop_try(const char *file, const char *offset, const char *sizelimit,
                    const char *sector, int with_direct, char *dev, size_t devlen,
                    char *err, size_t errlen)
{
    char *argv[16];
    int n = 0;
    int st = 0;
    char out[128];
    char errout[512];

    argv[n++] = "losetup";
    argv[n++] = "-r";
    argv[n++] = "--find";
    argv[n++] = "--show";
    if (with_direct)
        argv[n++] = "--direct-io=on";
    if (offset) {
        argv[n++] = "--offset";
        argv[n++] = (char *)offset;
    }
    if (sizelimit) {
        argv[n++] = "--sizelimit";
        argv[n++] = (char *)sizelimit;
    }
    if (sector) {
        argv[n++] = "--sector-size";
        argv[n++] = (char *)sector;
    }
    argv[n++] = (char *)file;
    argv[n++] = NULL;
    out[0] = '\0';
    errout[0] = '\0';
    if (fm_exec(argv, NULL, &st, out, sizeof out, errout, sizeof errout) != 0) {
        snprintf(err, errlen, "cannot run losetup");
        return -1;
    }
    trim_copy(out);
    trim_copy(errout);
    {
        char *line = out;
        char *found = NULL;
        while (line && *line) {
            char *nl = strchr(line, '\n');
            if (nl)
                *nl = '\0';
            if (strncmp(line, "/dev/loop", 9) == 0)
                found = line;
            if (!nl)
                break;
            line = nl + 1;
        }
        if (!WIFEXITED(st) || WEXITSTATUS(st) != 0 || !found) {
            snprintf(err, errlen, "%s", errout[0] ? errout : "losetup failed");
            return -1;
        }
        snprintf(dev, devlen, "%s", found);
    }
    return 0;
}

int fm_loop_attach(const char *file, uint64_t offset, uint64_t sizelimit, int sector_size,
                   char *dev, size_t devlen, char *err, size_t errlen)
{
    char off[32];
    char lim[32];
    char sec[16];
    const char *sec_arg = NULL;
    int pass;

    snprintf(off, sizeof off, "%llu", (unsigned long long)offset);
    snprintf(lim, sizeof lim, "%llu", (unsigned long long)sizelimit);
    if (sector_size == 512 || sector_size == 4096) {
        snprintf(sec, sizeof sec, "%d", sector_size);
        sec_arg = sec;
    }
    for (pass = 0; pass < 2; pass++) {
        if (loop_try(file, off, sizelimit ? lim : NULL, pass == 0 ? sec_arg : NULL, 1, dev, devlen,
                     err, errlen) == 0)
            return 0;
        if (loop_try(file, off, sizelimit ? lim : NULL, pass == 0 ? sec_arg : NULL, 0, dev, devlen,
                     err, errlen) == 0)
            return 0;
    }
    return -1;
}

int fm_loop_detach(const char *dev)
{
    char *argv[] = {"losetup", "-d", (char *)dev, NULL};
    if (!dev || strncmp(dev, "/dev/loop", 9) != 0)
        return 0;
    return fm_exec_ok(argv, NULL, NULL, 0);
}

int fm_loop_is_ro(const char *dev)
{
    char path[128];
    FILE *f;
    int c;
    const char *name;

    if (!dev || strncmp(dev, "/dev/", 5) != 0)
        return 0;
    name = strrchr(dev, '/');
    if (!name)
        return 0;
    snprintf(path, sizeof path, "/sys/block/%s/ro", name + 1);
    f = fopen(path, "r");
    if (!f)
        return 0;
    c = fgetc(f);
    fclose(f);
    return c == '1';
}

static void add_opt(char *dst, size_t dstlen, const char *opt)
{
    size_t n = strlen(dst);
    if (n && n + 1 < dstlen) {
        dst[n++] = ',';
        dst[n] = '\0';
    }
    strncat(dst, opt, dstlen - strlen(dst) - 1);
}

static int do_mount(const char *type, const char *opts, const char *dev, const char *target, char *err, size_t errlen)
{
    char *argv[] = {"mount", "-t", (char *)type, "-o", (char *)opts, (char *)dev, (char *)target, NULL};
    return fm_exec_ok(argv, NULL, err, errlen);
}

int fm_mount_fs(const char *dev, const char *target, const char *fstype, uid_t uid, gid_t gid,
                int allow_exec, char *err, size_t errlen)
{
    char opts[512];
    char idbuf[64];
    const char *type = fstype;

    opts[0] = '\0';
    add_opt(opts, sizeof opts, "ro");
    add_opt(opts, sizeof opts, "nosuid");
    add_opt(opts, sizeof opts, "nodev");
    add_opt(opts, sizeof opts, "noexec");
    (void)allow_exec;
    snprintf(idbuf, sizeof idbuf, "uid=%u,gid=%u,umask=022", (unsigned)uid, (unsigned)gid);

    if (strcmp(fstype, "ext2") == 0 || strcmp(fstype, "ext3") == 0 || strcmp(fstype, "ext4") == 0) {
        add_opt(opts, sizeof opts, "noload");
    } else if (strcmp(fstype, "xfs") == 0) {
        add_opt(opts, sizeof opts, "norecovery");
        add_opt(opts, sizeof opts, "nouuid");
    } else if (strcmp(fstype, "btrfs") == 0 || strcmp(fstype, "f2fs") == 0 ||
               strcmp(fstype, "nilfs2") == 0) {
        add_opt(opts, sizeof opts, "norecovery");
    } else if (strcmp(fstype, "jfs") == 0) {
        add_opt(opts, sizeof opts, "nointegrity");
    } else if (strcmp(fstype, "reiserfs") == 0) {
        add_opt(opts, sizeof opts, "nolog");
    } else if (strcmp(fstype, "vfat") == 0) {
        add_opt(opts, sizeof opts, "utf8");
        add_opt(opts, sizeof opts, "shortname=mixed");
        add_opt(opts, sizeof opts, "errors=continue");
        add_opt(opts, sizeof opts, idbuf);
    } else if (strcmp(fstype, "exfat") == 0) {
        add_opt(opts, sizeof opts, "errors=continue");
        add_opt(opts, sizeof opts, idbuf);
    } else if (strcmp(fstype, "iso9660") == 0 || strcmp(fstype, "udf") == 0) {
        add_opt(opts, sizeof opts, idbuf);
    } else if (strcmp(fstype, "ufs") == 0) {
        add_opt(opts, sizeof opts, "ufstype=ufs2");
    }

    if (strcmp(fstype, "ntfs") == 0 || strcmp(fstype, "ntfs3") == 0) {
        char plain[512];
        char ntfs3[512];
        char ntfs3_force[512];
        char fuse[512];
        char fuse_sys[512];
        snprintf(plain, sizeof plain, "ro,nosuid,nodev,noexec");
        snprintf(ntfs3, sizeof ntfs3, "%s,%s,iocharset=utf8,showmeta", plain, idbuf);
        snprintf(ntfs3_force, sizeof ntfs3_force, "%s,force", ntfs3);
        snprintf(fuse, sizeof fuse, "%s,%s", plain, idbuf);
        snprintf(fuse_sys, sizeof fuse_sys, "%s,show_sys_files", fuse);
        /* force mounts a dirty volume. The device is read-only, so the dirty flag is not cleared. */
        if (do_mount("ntfs3", ntfs3_force, dev, target, err, errlen) == 0)
            return 0;
        if (do_mount("ntfs3", ntfs3, dev, target, err, errlen) == 0)
            return 0;
        if (do_mount("ntfs-3g", fuse_sys, dev, target, err, errlen) == 0)
            return 0;
        if (do_mount("ntfs-3g", fuse, dev, target, err, errlen) == 0)
            return 0;
        if (fm_have_cmd("ntfs-3g")) {
            char *ntfs[] = {"ntfs-3g", "-o", fuse, (char *)dev, (char *)target, NULL};
            if (fm_exec_ok(ntfs, NULL, err, errlen) == 0)
                return 0;
        }
        return -1;
    }

    if (do_mount(type, opts, dev, target, err, errlen) == 0)
        return 0;
    if (strcmp(fstype, "btrfs") == 0) {
        char degraded[576];
        snprintf(degraded, sizeof degraded, "%s,degraded", opts);
        if (do_mount(type, degraded, dev, target, err, errlen) == 0)
            return 0;
    }
    if (strcmp(fstype, "ufs") == 0) {
        char *comma = strstr(opts, "ufstype=ufs2");
        if (comma)
            snprintf(comma, sizeof opts - (size_t)(comma - opts), "ufstype=44bsd");
        if (do_mount(type, opts, dev, target, err, errlen) == 0)
            return 0;
    }
    /* A filesystem-specific option the kernel does not know is not a reason to skip the volume.
       The device stays read-only, so a replay cannot write the image. */
    {
        char plain[128];
        snprintf(plain, sizeof plain, "ro,nosuid,nodev,noexec");
        if (strcmp(opts, plain) != 0 && do_mount(type, plain, dev, target, err, errlen) == 0)
            return 0;
    }
    return -1;
}

int fm_blkid_type(const char *dev, char *type, size_t typelen, char *label, size_t labellen)
{
    char *argv[] = {"blkid", "-p", "-c", "/dev/null", "-o", "export", (char *)dev, NULL};
    char out[2048];
    char err[256];
    int st = 0;
    char *line;
    char *save = NULL;

    if (type && typelen)
        type[0] = '\0';
    if (label && labellen)
        label[0] = '\0';
    out[0] = '\0';
    if (fm_exec(argv, NULL, &st, out, sizeof out, err, sizeof err) != 0)
        return -1;
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0)
        return -1;
    for (line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (strncmp(line, "TYPE=", 5) == 0 && type && typelen)
            snprintf(type, typelen, "%s", line + 5);
        else if (strncmp(line, "LABEL=", 6) == 0 && label && labellen)
            snprintf(label, labellen, "%s", line + 6);
    }
    return type && type[0] ? 0 : -1;
}

static int dev_is_ro(const char *dev)
{
    struct stat st;
    char path[64];
    FILE *f;
    int c;

    if (stat(dev, &st) != 0 || !S_ISBLK(st.st_mode))
        return 0;
    snprintf(path, sizeof path, "/sys/dev/block/%u:%u/ro", major(st.st_rdev), minor(st.st_rdev));
    f = fopen(path, "r");
    if (!f)
        return 0;
    c = fgetc(f);
    fclose(f);
    return c == '1';
}

int fm_dm_remove(const char *name)
{
    char *info[] = {"dmsetup", "info", "--noheadings", "-c", "-o", "name", (char *)name, NULL};
    char *rm[] = {"dmsetup", "remove", "--noudevsync", "--force", (char *)name, NULL};
    char out[128];
    int st = 0;

    if (!name || !name[0])
        return 0;
    out[0] = '\0';
    if (fm_exec(info, NULL, &st, out, sizeof out, NULL, 0) != 0)
        return 0;
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0)
        return 0;
    return fm_exec_ok(rm, NULL, NULL, 0);
}

int fm_boot_kind(const uint8_t *boot, size_t n)
{
    unsigned bps;
    unsigned spc;

    if (!boot || n < 512 || boot[510] != 0x55 || boot[511] != 0xaa)
        return 0;
    if (memcmp(boot + 3, "NTFS    ", 8) == 0) {
        bps = (unsigned)boot[11] | ((unsigned)boot[12] << 8);
        spc = boot[13];
        if ((bps == 512 || bps == 1024 || bps == 2048 || bps == 4096) && spc != 0 && (spc & (spc - 1)) == 0)
            return 1;
        return 0;
    }
    if (memcmp(boot + 3, "EXFAT   ", 8) == 0)
        return 3;
    if (memcmp(boot + 82, "FAT32   ", 8) == 0)
        return 2;
    return 0;
}

int fm_dm_table(const char *name, const char *table, char *dev, size_t devlen, char *err, size_t errlen)
{
    char node[96];
    char errout[512];
    char *create[] = {"dmsetup", "create", "--readonly", "--noudevsync", "--addnodeoncreate", (char *)name,
                      NULL};
    char *plain[] = {"dmsetup", "create", "--readonly", "--noudevsync", (char *)name, NULL};
    int i;

    if (!fm_have_cmd("dmsetup")) {
        snprintf(err, errlen, "dmsetup is required (Arch: device-mapper, Debian: dmsetup)");
        return -1;
    }
    if (!name || !name[0] || !table || !table[0]) {
        snprintf(err, errlen, "internal error: missing device-mapper target");
        return -1;
    }
    snprintf(node, sizeof node, "/dev/mapper/%s", name);
    errout[0] = '\0';
    if (fm_exec_ok(create, table, errout, sizeof errout) != 0) {
        if (access(node, F_OK) == 0 || strstr(errout, "already exists"))
            fm_dm_remove(name);
        errout[0] = '\0';
        if (fm_exec_ok(plain, table, errout, sizeof errout) != 0) {
            fm_trim_trailing(errout);
            snprintf(err, errlen, "dmsetup create %s failed%s%s", name, errout[0] ? ": " : "", errout);
            fm_dm_remove(name);
            return -1;
        }
    }
    for (i = 0; i < 20 && access(node, F_OK) != 0; i++)
        usleep(50000);
    if (access(node, F_OK) != 0 || !dev_is_ro(node)) {
        fm_dm_remove(name);
        snprintf(err, errlen, access(node, F_OK) != 0 ? "dmsetup did not create %s" : "%s is not read-only", node);
        return -1;
    }
    snprintf(dev, devlen, "%s", node);
    return 0;
}

int fm_dm_linear(const char *name, const char *blockdev, uint64_t offset, uint64_t length, char *dev,
                 size_t devlen, char *err, size_t errlen)
{
    char table[320];

    if (!blockdev || !blockdev[0]) {
        snprintf(err, errlen, "internal error: missing device-mapper target");
        return -1;
    }
    if (length == 0 || ((offset | length) & 511ull) != 0) {
        snprintf(err, errlen, "partition offset or size is not a multiple of 512 bytes");
        return -1;
    }
    snprintf(table, sizeof table, "0 %llu linear %s %llu\n", (unsigned long long)(length / 512), blockdev,
             (unsigned long long)(offset / 512));
    return fm_dm_table(name, table, dev, devlen, err, errlen);
}
