#ifndef FM_INTERNAL_H
#define FM_INTERNAL_H

#include "fm.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

int fm_have_cmd(const char *name);
int fm_mkdir_p(const char *path, mode_t mode);
int fm_realpath(const char *path, char *out, size_t outlen);
int fm_resolve_create(const char *path, char *out, size_t outlen);
int fm_dir_empty(const char *path);
int fm_fs_listed(const char *name);
int fm_exec(char *const argv[], const char *stdin_data, int *status,
            char *out, size_t outlen, char *err, size_t errlen);
int fm_exec_ok(char *const argv[], const char *stdin_data, char *err, size_t errlen);
void fm_trim_trailing(char *s);
int fm_rm_tree(const char *path);
int fm_write_text(const char *path, const char *text, mode_t mode);
int fm_append_text(const char *path, const char *text);

uint64_t fm_le64(const uint8_t *p);
uint32_t fm_le32(const uint8_t *p);
uint16_t fm_le16(const uint8_t *p);
uint64_t fm_be64(const uint8_t *p);
uint32_t fm_be32(const uint8_t *p);
uint16_t fm_be16(const uint8_t *p);
void fm_sanitize_name(const char *in, char *out, size_t outlen);
void fm_image_stem(const char *path, char *out, size_t outlen);

typedef int (*fm_read_fn)(void *ctx, void *buf, size_t n, uint64_t off);

int fm_part_scan(fm_read_fn rd, void *ctx, uint64_t size, fm_part_table *out);
int fm_part_scan_opt(fm_read_fn rd, void *ctx, uint64_t size, fm_part_table *out, uint64_t scan_step);

typedef struct fm_image fm_image;
typedef struct fm_ewf fm_ewf;

fm_ewf *fm_ewf_open(const char *path, uint64_t *size, char *err, size_t errlen);
int fm_ewf_pread(fm_ewf *ewf, void *buf, size_t n, uint64_t off);
int fm_ewf_md5(const fm_ewf *ewf, char out[33]);
int fm_ewf_meta(const fm_ewf *ewf, char *out, size_t outlen);
void fm_ewf_close(fm_ewf *ewf);

fm_image *fm_image_open(const char *path, const char *format_force, char *err, size_t errlen);
void fm_image_close(fm_image *img);
int fm_image_pread(fm_image *img, void *buf, size_t n, uint64_t off);
uint64_t fm_image_size(const fm_image *img);
const char *fm_image_format(const fm_image *img);
int fm_image_ewf_md5(const fm_image *img, char out[33]);
int fm_image_ewf_meta(const fm_image *img, char *out, size_t outlen);
int fm_image_read_fn(void *ctx, void *buf, size_t n, uint64_t off);

int fm_detect_format(const char *path, char *format, size_t formatlen,
                     uint64_t *size_out, char *err, size_t errlen);
const char *fm_qemu_name(const char *format);
int fm_format_wrapped(const char *format);
int fm_container_kind(const char *path);
int fm_unknown_container(const char *path);
int fm_extract_layer(const char *src, const char *destdir, const fm_mount_opts *opt, char *err, size_t errlen);
int fm_unwrap(const char *source, const char *workdir, const fm_mount_opts *opt, char *out, size_t outlen,
              int *is_tree, char *format, size_t formatlen, char *note, size_t notelen, char *err, size_t errlen);

int fm_nbd_connect(const char *image, const char *qemu_format, char *dev, size_t devlen,
                   pid_t *pid_out, char *err, size_t errlen);
int fm_nbd_serve(const char *backend, const char *format, const char *logfile, char *dev, size_t devlen,
                 pid_t *pid_out, char *err, size_t errlen);
int fm_nbd_serve_vss(const char *device, int store, const char *logfile, char *dev, size_t devlen,
                     pid_t *pid_out, char *err, size_t errlen);
int fm_nbd_serve_raid(const char *specfile, const char *logfile, char *dev, size_t devlen, pid_t *pid_out,
                      char *err, size_t errlen);

#define FM_RAID_MAX 32
typedef struct fm_raid_geo {
    int level;
    int layout;
    uint32_t chunk;
    int raid_disks;
    uint64_t data_offset;
    uint64_t data_size;
    int role;
    char uuid[64];
} fm_raid_geo;

typedef struct fm_raid fm_raid;
int fm_raid_read_member(const char *dev, fm_raid_geo *geo, char *err, size_t errlen);
int fm_raid_write_spec(const char *path, const fm_raid_geo *geo, const char **members, int nmembers, char *err,
                       size_t errlen);
int fm_raid_open_spec(const char *path, fm_raid **out, char *err, size_t errlen);
int fm_raid_pread(fm_raid *raid, void *buf, size_t n, uint64_t off);
uint64_t fm_raid_size(const fm_raid *raid);
void fm_raid_close(fm_raid *raid);
int fm_block_force_ro(const char *path, char *err, size_t errlen);
void fm_block_restore_rw(void);
int fm_source_md5(const char *path, char out[33], char *err, size_t errlen);

typedef struct fm_vss fm_vss;
int fm_vss_open(const char *path, fm_vss **out, char *err, size_t errlen);
int fm_vss_count(const fm_vss *vss);
uint64_t fm_vss_size(const fm_vss *vss);
int fm_vss_created(const fm_vss *vss, int index, char *buf, size_t len);
int fm_vss_pread(fm_vss *vss, int index, void *buf, size_t n, uint64_t off);
void fm_vss_close(fm_vss *vss);
int fm_nbd_find_free(char *dev, size_t devlen, char *err, size_t errlen);
int fm_nbd_wait_connected(const char *dev, pid_t pid, char *err, size_t errlen);
void fm_nbd_claim_done(void);
int fm_nbd_disconnect(const char *dev);

int fm_dm_linear(const char *name, const char *blockdev, uint64_t offset, uint64_t length, char *dev,
                 size_t devlen, char *err, size_t errlen);
int fm_dm_table(const char *name, const char *table, char *dev, size_t devlen, char *err, size_t errlen);
int fm_dm_remove(const char *name);
int fm_boot_kind(const uint8_t *boot, size_t n);
int fm_recovery_password(const char *text);

typedef struct fm_hash {
    uint32_t md5[4];
    uint32_t sha1[5];
    uint64_t nbytes;
    uint8_t block[64];
    unsigned nblock;
} fm_hash;

void fm_hash_init(fm_hash *h);
void fm_hash_update(fm_hash *h, const void *data, size_t n);
void fm_hash_hex(const fm_hash *h, char md5[33], char sha1[41]);

int fm_loop_attach(const char *file, uint64_t offset, uint64_t sizelimit, int sector_size,
                   char *dev, size_t devlen, char *err, size_t errlen);
int fm_loop_detach(const char *dev);

int fm_loop_is_ro(const char *dev);
int fm_blkid_type(const char *dev, char *type, size_t typelen, char *label, size_t labellen);

int fm_is_mounted(const char *path);
int fm_mount_fs(const char *dev, const char *target, const char *fstype,
                uid_t uid, gid_t gid, int allow_exec, char *err, size_t errlen);
int fm_umount_path(const char *path, int lazy, char *err, size_t errlen);

const char *fm_state_root(void);

#include "volfs.h"

#endif
