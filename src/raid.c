#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <linux/fs.h>

#define MD_MAGIC 0xa92b4efcu
#define RAID_IO 65536u

struct fm_raid {
    fm_raid_geo geo;
    int fd[FM_RAID_MAX];
    int nmembers;
    uint64_t size;
};

static int pread_full(int fd, void *buf, size_t n, uint64_t off)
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

static uint64_t device_bytes(int fd)
{
    struct stat st;
    uint64_t bytes = 0;

    if (fstat(fd, &st) != 0)
        return 0;
    if (S_ISBLK(st.st_mode)) {
        if (ioctl(fd, BLKGETSIZE64, &bytes) != 0)
            return 0;
        return bytes;
    }
    return st.st_size > 0 ? (uint64_t)st.st_size : 0;
}

static int find_sb(int fd, uint64_t size, uint8_t *sb, size_t sblen, uint64_t *off_out, int *meta_out)
{
    uint8_t mag[8];

    if (sblen < 4096)
        return -1;
    if (size >= 8 && pread_full(fd, mag, 8, 0) == 0 && fm_le32(mag) == MD_MAGIC && fm_le32(mag + 4) == 1) {
        *off_out = 0;
        *meta_out = 11;
        return pread_full(fd, sb, sblen, 0);
    }
    if (size >= 4104 && pread_full(fd, mag, 8, 4096) == 0 && fm_le32(mag) == MD_MAGIC && fm_le32(mag + 4) == 1) {
        *off_out = 4096;
        *meta_out = 12;
        return pread_full(fd, sb, size >= 4096 + sblen ? sblen : (size_t)(size - 4096), 4096);
    }
    if (size >= 16 * 512) {
        uint64_t sectors = size / 512;
        uint64_t off = ((sectors - 16) & ~7ull) * 512ull;
        if (off + 8 <= size && pread_full(fd, mag, 8, off) == 0 && fm_le32(mag) == MD_MAGIC &&
            fm_le32(mag + 4) == 1) {
            size_t n = sblen;
            if (off + n > size)
                n = (size_t)(size - off);
            *off_out = off;
            *meta_out = 10;
            return pread_full(fd, sb, n, off);
        }
    }
    if (size >= 128 * 1024) {
        uint64_t off = (size & ~((uint64_t)65536 - 1)) - 65536;
        if (pread_full(fd, mag, 8, off) == 0 && fm_le32(mag) == MD_MAGIC && fm_le32(mag + 4) == 0) {
            *off_out = off;
            *meta_out = 90;
            return pread_full(fd, sb, 4096, off);
        }
    }
    return -1;
}

int fm_raid_read_member(const char *dev, fm_raid_geo *geo, char *err, size_t errlen)
{
    int fd;
    uint8_t sb[4096];
    uint64_t size;
    uint64_t off = 0;
    int meta = 0;

    memset(geo, 0, sizeof *geo);
    geo->role = -1;
    memset(sb, 0, sizeof sb);
    fd = open(dev, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        snprintf(err, errlen, "cannot read RAID member %s: %s", dev, strerror(errno));
        return -1;
    }
    size = device_bytes(fd);
    if (find_sb(fd, size, sb, sizeof sb, &off, &meta) != 0) {
        close(fd);
        snprintf(err, errlen, "no md superblock on %s", dev);
        return -1;
    }
    close(fd);
    if (meta == 90) {
        geo->level = (int)(int32_t)fm_le32(sb + 28);
        geo->data_size = (uint64_t)fm_le32(sb + 32) * 1024ull;
        geo->raid_disks = (int)fm_le32(sb + 40);
        geo->layout = (int)fm_le32(sb + 256);
        geo->chunk = fm_le32(sb + 260);
        geo->data_offset = 0;
        geo->role = (int)fm_le32(sb + 3660);
        snprintf(geo->uuid, sizeof geo->uuid, "%08x:%08x:%08x:%08x", fm_le32(sb + 20), fm_le32(sb + 52),
                 fm_le32(sb + 56), fm_le32(sb + 60));
    } else {
        uint32_t desc = fm_le32(sb + 160);
        geo->level = (int)(int32_t)fm_le32(sb + 72);
        geo->layout = (int)fm_le32(sb + 76);
        geo->data_size = fm_le64(sb + 80) * 512ull;
        geo->chunk = fm_le32(sb + 88) * 512u;
        geo->raid_disks = (int)fm_le32(sb + 92);
        geo->data_offset = fm_le64(sb + 128) * 512ull;
        if (desc < 1920 && 256 + desc * 2 + 2 <= sizeof sb)
            geo->role = (int)fm_le16(sb + 256 + desc * 2);
        else
            geo->role = -1;
        if (geo->role == 0xffff)
            geo->role = -1;
        snprintf(geo->uuid, sizeof geo->uuid, "%02x%02x%02x%02x:%02x%02x%02x%02x:%02x%02x%02x%02x:%02x%02x%02x%02x",
                 sb[16], sb[17], sb[18], sb[19], sb[20], sb[21], sb[22], sb[23], sb[24], sb[25], sb[26], sb[27],
                 sb[28], sb[29], sb[30], sb[31]);
        if (fm_le64(sb + 136))
            geo->data_size = fm_le64(sb + 136) * 512ull;
    }
    if (geo->raid_disks < 1 || geo->raid_disks > FM_RAID_MAX) {
        snprintf(err, errlen, "RAID member count on %s is not usable", dev);
        return -1;
    }
    if (geo->chunk == 0)
        geo->chunk = 65536;
    return 0;
}

int fm_raid_write_spec(const char *path, const fm_raid_geo *geo, const char **members, int nmembers, char *err,
                       size_t errlen)
{
    FILE *f;
    int i;

    f = fopen(path, "w");
    if (!f) {
        snprintf(err, errlen, "cannot write %s: %s", path, strerror(errno));
        return -1;
    }
    fprintf(f, "level=%d\nlayout=%d\nchunk=%u\ndisks=%d\ndata_offset=%llu\ndata_size=%llu\n", geo->level, geo->layout,
            geo->chunk, geo->raid_disks, (unsigned long long)geo->data_offset, (unsigned long long)geo->data_size);
    for (i = 0; i < nmembers; i++)
        fprintf(f, "member=%s\n", members[i] && members[i][0] ? members[i] : "missing");
    if (fclose(f) != 0) {
        snprintf(err, errlen, "cannot write %s", path);
        return -1;
    }
    return 0;
}

int fm_raid_open_spec(const char *path, fm_raid **out, char *err, size_t errlen)
{
    FILE *f;
    char line[FM_PATH_MAX];
    fm_raid *raid;
    int i;

    raid = calloc(1, sizeof *raid);
    if (!raid) {
        snprintf(err, errlen, "out of memory");
        return -1;
    }
    for (i = 0; i < FM_RAID_MAX; i++)
        raid->fd[i] = -1;
    f = fopen(path, "r");
    if (!f) {
        snprintf(err, errlen, "cannot read %s: %s", path, strerror(errno));
        free(raid);
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        fm_trim_trailing(line);
        if (strncmp(line, "level=", 6) == 0)
            raid->geo.level = atoi(line + 6);
        else if (strncmp(line, "layout=", 7) == 0)
            raid->geo.layout = atoi(line + 7);
        else if (strncmp(line, "chunk=", 6) == 0)
            raid->geo.chunk = (uint32_t)strtoul(line + 6, NULL, 10);
        else if (strncmp(line, "disks=", 6) == 0)
            raid->geo.raid_disks = atoi(line + 6);
        else if (strncmp(line, "data_offset=", 12) == 0)
            raid->geo.data_offset = strtoull(line + 12, NULL, 10);
        else if (strncmp(line, "data_size=", 10) == 0)
            raid->geo.data_size = strtoull(line + 10, NULL, 10);
        else if (strncmp(line, "member=", 7) == 0 && raid->nmembers < FM_RAID_MAX) {
            const char *dev = line + 7;
            if (strcmp(dev, "missing") == 0 || !dev[0]) {
                raid->fd[raid->nmembers++] = -1;
            } else {
                int fd = open(dev, O_RDONLY | O_CLOEXEC);
                if (fd < 0) {
                    snprintf(err, errlen, "cannot open RAID member %s: %s", dev, strerror(errno));
                    fclose(f);
                    fm_raid_close(raid);
                    return -1;
                }
                raid->fd[raid->nmembers++] = fd;
            }
        }
    }
    fclose(f);
    if (raid->geo.raid_disks <= 0)
        raid->geo.raid_disks = raid->nmembers;
    if (raid->geo.chunk == 0)
        raid->geo.chunk = 65536;
    if (raid->geo.data_size == 0) {
        uint64_t min = 0;
        for (i = 0; i < raid->nmembers; i++) {
            uint64_t bytes;
            if (raid->fd[i] < 0)
                continue;
            bytes = device_bytes(raid->fd[i]);
            if (bytes > raid->geo.data_offset)
                bytes -= raid->geo.data_offset;
            if (!min || bytes < min)
                min = bytes;
        }
        if (raid->geo.level == 0)
            raid->geo.data_size = min * (uint64_t)raid->geo.raid_disks;
        else if (raid->geo.level == 1)
            raid->geo.data_size = min;
        else if (raid->geo.level == 5 || raid->geo.level == 4)
            raid->geo.data_size = min * (uint64_t)(raid->geo.raid_disks - 1);
        else if (raid->geo.level == 6)
            raid->geo.data_size = min * (uint64_t)(raid->geo.raid_disks - 2);
        else if (raid->geo.level == 10)
            raid->geo.data_size = min * (uint64_t)(raid->geo.raid_disks / 2);
        else
            raid->geo.data_size = min;
    }
    raid->size = raid->geo.data_size;
    *out = raid;
    return 0;
}

uint64_t fm_raid_size(const fm_raid *raid)
{
    return raid ? raid->size : 0;
}

void fm_raid_close(fm_raid *raid)
{
    int i;
    if (!raid)
        return;
    for (i = 0; i < raid->nmembers; i++) {
        if (raid->fd[i] >= 0)
            close(raid->fd[i]);
    }
    free(raid);
}

static int member_read(const fm_raid *raid, int slot, void *buf, size_t n, uint64_t off)
{
    if (slot < 0 || slot >= raid->nmembers || raid->fd[slot] < 0)
        return -1;
    return pread_full(raid->fd[slot], buf, n, raid->geo.data_offset + off);
}

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    uint8_t p = 0;
    while (b) {
        if (b & 1)
            p ^= a;
        a = (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1d : 0));
        b >>= 1;
    }
    return p;
}

static uint8_t gf_pow2(int n)
{
    uint8_t v = 1;
    while (n-- > 0)
        v = gf_mul(v, 2);
    return v;
}

static int xor_recover(const fm_raid *raid, int skip, int skip2, void *buf, size_t n, uint64_t off, int disks)
{
    uint8_t *dst = buf;
    uint8_t tmp[RAID_IO];
    size_t done = 0;
    int i;
    int got = 0;

    memset(dst, 0, n);
    while (done < n) {
        size_t take = n - done > sizeof tmp ? sizeof tmp : n - done;
        memset(dst + done, 0, take);
        got = 0;
        for (i = 0; i < disks; i++) {
            if (i == skip || i == skip2)
                continue;
            if (i >= raid->nmembers || raid->fd[i] < 0)
                continue;
            if (member_read(raid, i, tmp, take, off + done) != 0)
                return -1;
            for (size_t k = 0; k < take; k++)
                dst[done + k] ^= tmp[k];
            got++;
        }
        if (got == 0)
            return -1;
        done += take;
    }
    return 0;
}

static int raid5_map(int disks, int layout, uint64_t stripe, int data_idx, int *disk, int *parity, int *qdisk)
{
    int data_disks = disks - 1;
    int pd;
    int dd;

    if (disks < 2 || data_idx < 0 || data_idx >= data_disks)
        return -1;
    switch (layout) {
    case 0: /* left asymmetric: rotating parity N, data restart */
        pd = data_disks - (int)(stripe % (uint64_t)disks);
        dd = data_idx;
        if (dd >= pd)
            dd++;
        break;
    case 1: /* right asymmetric: rotating parity 0, data restart */
        pd = (int)(stripe % (uint64_t)disks);
        dd = data_idx;
        if (dd >= pd)
            dd++;
        break;
    case 3: /* right symmetric: rotating parity 0, data continue */
        pd = (int)(stripe % (uint64_t)disks);
        dd = (pd + 1 + data_idx) % disks;
        break;
    case 2: /* left symmetric: rotating parity N, data continue */
    default:
        pd = data_disks - (int)(stripe % (uint64_t)disks);
        dd = (pd + 1 + data_idx) % disks;
        break;
    }
    *parity = pd;
    *disk = dd;
    (void)qdisk;
    return 0;
}

static int raid6_map(int disks, int layout, uint64_t stripe, int data_idx, int *disk, int *pdisk, int *qdisk)
{
    int data_disks = disks - 2;
    int pd;
    int qd;
    int dd;

    if (disks < 3 || data_idx < 0 || data_idx >= data_disks)
        return -1;
    switch (layout) {
    case 0: /* left asymmetric */
        pd = disks - 1 - (int)(stripe % (uint64_t)disks);
        qd = pd + 1;
        if (pd == disks - 1) {
            qd = 0;
            dd = data_idx + 1;
        } else {
            dd = data_idx;
            if (dd >= pd)
                dd += 2;
        }
        break;
    case 1: /* right asymmetric */
        pd = (int)(stripe % (uint64_t)disks);
        qd = pd + 1;
        if (pd == disks - 1) {
            qd = 0;
            dd = data_idx + 1;
        } else {
            dd = data_idx;
            if (dd >= pd)
                dd += 2;
        }
        break;
    case 3: /* right symmetric */
        pd = (int)(stripe % (uint64_t)disks);
        qd = (pd + 1) % disks;
        dd = (pd + 2 + data_idx) % disks;
        break;
    case 2: /* left symmetric, Linux default */
    default:
        pd = disks - 1 - (int)(stripe % (uint64_t)disks);
        qd = (pd + 1) % disks;
        dd = (pd + 2 + data_idx) % disks;
        break;
    }
    *pdisk = pd;
    *qdisk = qd;
    *disk = dd;
    return 0;
}

static uint8_t gf_div(uint8_t a, uint8_t b)
{
    uint8_t x;
    if (b == 0)
        return 0;
    if (a == 0)
        return 0;
    for (x = 1; x; x++) {
        if (gf_mul(x, b) == a)
            return x;
    }
    return 0;
}

static int recover_raid6_two(const fm_raid *raid, int want, int miss_a, int miss_b, void *buf, size_t n, uint64_t off,
                             int disks, int pdisk, int qdisk)
{
    uint8_t *dst = buf;
    uint8_t pbuf[RAID_IO];
    uint8_t qbuf[RAID_IO];
    uint8_t tmp[RAID_IO];
    size_t done = 0;

    while (done < n) {
        size_t take = n - done > sizeof tmp ? sizeof tmp : n - done;
        uint8_t p_syn[RAID_IO];
        uint8_t q_syn[RAID_IO];
        int i;
        int p_ok = miss_a != pdisk && miss_b != pdisk && member_read(raid, pdisk, pbuf, take, off + done) == 0;
        int q_ok = miss_a != qdisk && miss_b != qdisk && member_read(raid, qdisk, qbuf, take, off + done) == 0;
        if (!p_ok)
            memset(pbuf, 0, take);
        if (!q_ok)
            memset(qbuf, 0, take);
        memcpy(p_syn, pbuf, take);
        memcpy(q_syn, qbuf, take);
        for (i = 0; i < disks; i++) {
            uint8_t coeff;
            if (i == pdisk || i == qdisk || i == miss_a || i == miss_b)
                continue;
            if (member_read(raid, i, tmp, take, off + done) != 0)
                return -1;
            coeff = gf_pow2(i);
            for (size_t k = 0; k < take; k++) {
                p_syn[k] ^= tmp[k];
                q_syn[k] ^= gf_mul(coeff, tmp[k]);
            }
        }
        if (want == pdisk) {
            memcpy(dst + done, p_syn, take);
        } else if (want == qdisk) {
            for (size_t k = 0; k < take; k++)
                dst[done + k] = q_syn[k];
        } else if ((miss_a == pdisk || miss_b == pdisk) && (miss_a == qdisk || miss_b == qdisk)) {
            return -1;
        } else if (miss_a == pdisk || miss_b == pdisk) {
            uint8_t mul = gf_pow2(want);
            for (size_t k = 0; k < take; k++)
                dst[done + k] = gf_div(q_syn[k], mul);
        } else if (miss_a == qdisk || miss_b == qdisk) {
            memcpy(dst + done, p_syn, take);
        } else {
            int other = want == miss_a ? miss_b : miss_a;
            uint8_t cw = gf_pow2(want);
            uint8_t co = gf_pow2(other);
            uint8_t denom = cw ^ co;
            if (denom == 0)
                return -1;
            for (size_t k = 0; k < take; k++) {
                uint8_t qb = q_syn[k] ^ gf_mul(co, p_syn[k]);
                dst[done + k] = gf_div(qb, denom);
            }
        }
        done += take;
    }
    return 0;
}

static int read_parity_array(const fm_raid *raid, void *buf, size_t n, uint64_t off, int raid6)
{
    uint8_t *dst = buf;
    size_t done = 0;
    int disks = raid->geo.raid_disks;
    int data_disks = raid6 ? disks - 2 : disks - 1;
    uint32_t chunk = raid->geo.chunk;

    if (data_disks < 1 || chunk == 0)
        return -1;
    while (done < n) {
        uint64_t here = off + done;
        uint64_t chunk_idx = here / chunk;
        uint32_t in_chunk = (uint32_t)(here % chunk);
        uint64_t stripe = chunk_idx / (uint64_t)data_disks;
        int data_idx = (int)(chunk_idx % (uint64_t)data_disks);
        uint64_t member_off = stripe * chunk + in_chunk;
        size_t take = chunk - in_chunk;
        int disk = 0;
        int pdisk = 0;
        int qdisk = -1;
        int missing = 0;
        int i;
        if (take > n - done)
            take = n - done;
        if (raid6) {
            if (raid6_map(disks, raid->geo.layout, stripe, data_idx, &disk, &pdisk, &qdisk) != 0)
                return -1;
        } else if (raid5_map(disks, raid->geo.level == 4 ? 0 : raid->geo.layout, stripe, data_idx, &disk, &pdisk,
                             &qdisk) != 0) {
            return -1;
        }
        if (raid->geo.level == 4)
            pdisk = disks - 1;
        for (i = 0; i < disks; i++) {
            if (i < raid->nmembers && raid->fd[i] < 0)
                missing++;
            else if (i >= raid->nmembers)
                missing++;
        }
        if (disk < raid->nmembers && raid->fd[disk] >= 0 && member_read(raid, disk, dst + done, take, member_off) == 0) {
            done += take;
            continue;
        }
        if (!raid6) {
            if (xor_recover(raid, disk, -1, dst + done, take, member_off, disks) != 0)
                return -1;
        } else if (missing <= 1) {
            if (xor_recover(raid, disk, qdisk, dst + done, take, member_off, disks) != 0)
                return -1;
        } else {
            int miss[2] = {-1, -1};
            int nm = 0;
            for (i = 0; i < disks && nm < 2; i++) {
                if (i >= raid->nmembers || raid->fd[i] < 0)
                    miss[nm++] = i;
            }
            if (nm < 2)
                miss[1] = miss[0];
            if (recover_raid6_two(raid, disk, miss[0], miss[1], dst + done, take, member_off, disks, pdisk, qdisk) !=
                0)
                return -1;
        }
        done += take;
    }
    return 0;
}

int fm_raid_pread(fm_raid *raid, void *buf, size_t n, uint64_t off)
{
    uint8_t *dst = buf;
    size_t done = 0;
    int level;
    int disks;
    uint32_t chunk;

    if (!raid || off > raid->size)
        return -1;
    if (n > raid->size - off)
        n = (size_t)(raid->size - off);
    if (n == 0)
        return 0;
    level = raid->geo.level;
    disks = raid->geo.raid_disks;
    chunk = raid->geo.chunk ? raid->geo.chunk : 65536;

    if (level == 1) {
        int i;
        for (i = 0; i < raid->nmembers; i++) {
            if (raid->fd[i] >= 0 && member_read(raid, i, buf, n, off) == 0)
                return 0;
        }
        return -1;
    }
    if (level == 0 || level == -1) {
        while (done < n) {
            uint64_t here = off + done;
            uint64_t chunk_idx = level == -1 ? 0 : here / chunk;
            uint32_t in_chunk = level == -1 ? (uint32_t)here : (uint32_t)(here % chunk);
            int disk = level == -1 ? 0 : (int)(chunk_idx % (uint64_t)disks);
            uint64_t member_off = level == -1 ? here : (chunk_idx / (uint64_t)disks) * chunk + in_chunk;
            size_t take = level == -1 ? n - done : chunk - in_chunk;
            if (take > n - done)
                take = n - done;
            if (member_read(raid, disk, dst + done, take, member_off) != 0)
                return -1;
            done += take;
        }
        return 0;
    }
    if (level == 10) {
        int near = raid->geo.layout & 0xff;
        int far = (raid->geo.layout >> 8) & 0xff;
        int copies;
        int data_disks;
        if (near < 1)
            near = 2;
        if (far < 1)
            far = 1;
        copies = near * far;
        if (copies < 1 || disks < copies)
            return -1;
        data_disks = disks / near;
        if (data_disks < 1)
            data_disks = 1;
        while (done < n) {
            uint64_t here = off + done;
            uint64_t chunk_idx = here / chunk;
            uint32_t in_chunk = (uint32_t)(here % chunk);
            int stripe = (int)(chunk_idx / (uint64_t)data_disks);
            int disk = (int)((chunk_idx % (uint64_t)data_disks) * (uint64_t)near);
            uint64_t member_off = (uint64_t)stripe * chunk + in_chunk;
            size_t take = chunk - in_chunk;
            int c;
            int ok = 0;
            if (take > n - done)
                take = n - done;
            for (c = 0; c < copies; c++) {
                int slot = (disk + c) % disks;
                uint64_t this_off = member_off;
                if (far > 1)
                    this_off = ((uint64_t)stripe * (uint64_t)far + (uint64_t)(c / near)) * chunk + in_chunk;
                if (member_read(raid, slot, dst + done, take, this_off) == 0) {
                    ok = 1;
                    break;
                }
            }
            if (!ok)
                return -1;
            done += take;
        }
        return 0;
    }
    if (level == 4 || level == 5)
        return read_parity_array(raid, buf, n, off, 0);
    if (level == 6)
        return read_parity_array(raid, buf, n, off, 1);
    return -1;
}
