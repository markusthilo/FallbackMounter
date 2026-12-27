#include "internal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LVM_MAX_PV 32
#define LVM_MAX_LV 32
#define LVM_MAX_SEG 32

typedef struct lvm_pv {
    char name[64];
    char id[40];
    char path[FM_PATH_MAX];
    int fd;
    uint64_t pe_start;
    uint64_t pe_count;
} lvm_pv;

typedef struct lvm_seg {
    uint64_t start_extent;
    uint64_t extent_count;
    char pv[64];
    uint64_t pv_extent;
} lvm_seg;

typedef struct lvm_lv {
    char name[64];
    uint64_t size;
    lvm_seg segs[LVM_MAX_SEG];
    int nsegs;
} lvm_lv;

struct fm_lvm {
    uint32_t extent;
    lvm_pv pvs[LVM_MAX_PV];
    int npvs;
    lvm_lv lvs[LVM_MAX_LV];
    int nlvs;
    char vg[64];
};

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

static const char *skip_ws(const char *p)
{
    while (*p && isspace((unsigned char)*p))
        p++;
    return p;
}

static int read_meta(int fd, char **text_out, uint64_t *pe_start)
{
    uint8_t label[512];
    uint8_t mda[512];
    uint64_t mda_off = 0, mda_size = 0, meta_off = 0, meta_size = 0;
    char *text;

    if (pread_all(fd, label, 512, 512) != 0 || memcmp(label, "LABELONE", 8) != 0)
        return -1;
    /* MDA starts after label; typical offset at 0x1b8 or scan. */
    {
        uint64_t off;
        for (off = 1024; off < 1024 * 1024; off += 512) {
            if (pread_all(fd, mda, 512, off) != 0)
                break;
            if (memcmp(mda + 4, " LVM2 x[5A%r0N*>", 16) == 0) {
                mda_off = off;
                break;
            }
        }
    }
    if (!mda_off)
        return -1;
    mda_size = fm_le64(mda + 24); /* may vary; use a safe read */
    (void)mda_size;
    /* raw location descriptors at offset 40 */
    meta_off = fm_le64(mda + 40);
    meta_size = fm_le64(mda + 48);
    if (meta_size == 0 || meta_size > 1024 * 1024)
        meta_size = 256 * 1024;
    text = calloc(1, (size_t)meta_size + 1);
    if (!text)
        return -1;
    if (pread_all(fd, text, (size_t)meta_size, mda_off + meta_off) != 0) {
        /* some layouts store metadata immediately after MDA header */
        if (pread_all(fd, text, (size_t)meta_size, mda_off + 512) != 0) {
            free(text);
            return -1;
        }
    }
    *text_out = text;
    if (pe_start)
        *pe_start = 2048 * 512ull;
    return 0;
}

static void parse_vg(struct fm_lvm *lv, const char *text)
{
    const char *p = text;
    lv->extent = 8192; /* 4 MiB in 512-byte sectors, default extent_size 8192 sectors */
    p = strstr(text, "extent_size");
    if (p) {
        p = strchr(p, '=');
        if (p)
            lv->extent = (uint32_t)strtoul(p + 1, NULL, 10);
    }
    p = skip_ws(text);
    while (*p && *p != '{')
        p++;
    /* vg name is the first identifier */
    p = text;
    while (*p && isspace((unsigned char)*p))
        p++;
    {
        size_t n = 0;
        while (p[n] && !isspace((unsigned char)p[n]) && p[n] != '{')
            n++;
        if (n >= sizeof lv->vg)
            n = sizeof lv->vg - 1;
        memcpy(lv->vg, p, n);
        lv->vg[n] = '\0';
    }
}

static void parse_pvs(struct fm_lvm *lv, const char *text)
{
    const char *p = strstr(text, "physical_volumes");
    if (!p)
        return;
    while ((p = strstr(p, "pv")) != NULL && lv->npvs < LVM_MAX_PV) {
        const char *id, *pe;
        lvm_pv *pv = &lv->pvs[lv->npvs];
        if (!isspace((unsigned char)p[2]) && p[2] != '{') {
            p += 2;
            continue;
        }
        memset(pv, 0, sizeof *pv);
        pv->fd = -1;
        {
            size_t n = 0;
            const char *name = p;
            while (name[n] && !isspace((unsigned char)name[n]) && name[n] != '{')
                n++;
            if (n >= sizeof pv->name)
                n = sizeof pv->name - 1;
            memcpy(pv->name, name, n);
        }
        id = strstr(p, "id");
        if (id) {
            id = strchr(id, '"');
            if (id) {
                size_t n = 0;
                id++;
                while (id[n] && id[n] != '"' && n + 1 < sizeof pv->id) {
                    pv->id[n] = id[n];
                    n++;
                }
            }
        }
        pe = strstr(p, "pe_start");
        if (pe) {
            pe = strchr(pe, '=');
            if (pe)
                pv->pe_start = strtoull(pe + 1, NULL, 10) * 512ull;
        }
        lv->npvs++;
        p += 2;
    }
}

static void parse_lvs(struct fm_lvm *lv, const char *text)
{
    const char *p = strstr(text, "logical_volumes");
    if (!p)
        return;
    p = strchr(p, '{');
    if (!p)
        return;
    p++;
    while (*p && lv->nlvs < LVM_MAX_LV) {
        lvm_lv *vol;
        const char *brace;
        p = skip_ws(p);
        if (*p == '}')
            break;
        vol = &lv->lvs[lv->nlvs];
        memset(vol, 0, sizeof *vol);
        {
            size_t n = 0;
            while (p[n] && !isspace((unsigned char)p[n]) && p[n] != '{')
                n++;
            if (n >= sizeof vol->name)
                n = sizeof vol->name - 1;
            memcpy(vol->name, p, n);
            p += n;
        }
        brace = strchr(p, '{');
        if (!brace)
            break;
        {
            const char *seg = strstr(brace, "segment1");
            const char *end = strchr(brace + 1, '}');
            if (seg && (!end || seg < end + 400)) {
                const char *sc = strstr(seg, "start_extent");
                const char *ec = strstr(seg, "extent_count");
                const char *st = strstr(seg, "stripe");
                vol->segs[0].start_extent = sc ? strtoull(strchr(sc, '=') + 1, NULL, 10) : 0;
                vol->segs[0].extent_count = ec ? strtoull(strchr(ec, '=') + 1, NULL, 10) : 0;
                if (st) {
                    const char *q = strchr(st, '"');
                    if (q) {
                        size_t n = 0;
                        q++;
                        while (q[n] && q[n] != '"' && n + 1 < sizeof vol->segs[0].pv) {
                            vol->segs[0].pv[n] = q[n];
                            n++;
                        }
                    }
                    q = strchr(st, ',');
                    if (q)
                        vol->segs[0].pv_extent = strtoull(q + 1, NULL, 10);
                }
                vol->nsegs = 1;
                vol->size = vol->segs[0].extent_count * (uint64_t)lv->extent * 512ull;
            }
        }
        if (vol->name[0] && vol->nsegs)
            lv->nlvs++;
        p = strchr(brace, '}');
        if (!p)
            break;
        p++;
        /* skip nested closing braces roughly */
        p = skip_ws(p);
        if (*p == '}')
            p++;
    }
}

fm_lvm *fm_lvm_open(const char **devs, int ndevs, char *err, size_t errlen)
{
    fm_lvm *lv = calloc(1, sizeof *lv);
    char *text = NULL;
    int i;

    if (!lv || ndevs <= 0) {
        snprintf(err, errlen, "no LVM physical volume");
        free(lv);
        return NULL;
    }
    for (i = 0; i < ndevs && lv->npvs < LVM_MAX_PV; i++) {
        int fd = open(devs[i], O_RDONLY | O_CLOEXEC);
        uint64_t pe = 0;
        if (fd < 0)
            continue;
        if (!text && read_meta(fd, &text, &pe) == 0) {
            parse_vg(lv, text);
            parse_pvs(lv, text);
            parse_lvs(lv, text);
        }
        /* attach fd to matching pv or first free slot */
        if (lv->npvs == 0) {
            snprintf(lv->pvs[0].path, sizeof lv->pvs[0].path, "%s", devs[i]);
            lv->pvs[0].fd = fd;
            lv->pvs[0].pe_start = pe ? pe : 2048 * 512ull;
            lv->npvs = 1;
        } else {
            int attached = 0;
            int p;
            for (p = 0; p < lv->npvs; p++) {
                if (lv->pvs[p].fd < 0) {
                    snprintf(lv->pvs[p].path, sizeof lv->pvs[p].path, "%s", devs[i]);
                    lv->pvs[p].fd = fd;
                    if (!lv->pvs[p].pe_start)
                        lv->pvs[p].pe_start = 2048 * 512ull;
                    attached = 1;
                    break;
                }
            }
            if (!attached)
                close(fd);
        }
    }
    free(text);
    if (lv->nlvs == 0) {
        snprintf(err, errlen, "LVM metadata has no logical volume");
        fm_lvm_close(lv);
        return NULL;
    }
    return lv;
}

int fm_lvm_count(const fm_lvm *lv)
{
    return lv ? lv->nlvs : 0;
}

const char *fm_lvm_name(const fm_lvm *lv, int index)
{
    if (!lv || index < 0 || index >= lv->nlvs)
        return "";
    return lv->lvs[index].name;
}

uint64_t fm_lvm_size(const fm_lvm *lv, int index)
{
    if (!lv || index < 0 || index >= lv->nlvs)
        return 0;
    return lv->lvs[index].size;
}

int fm_lvm_pread(fm_lvm *lv, int index, void *buf, size_t n, uint64_t off)
{
    lvm_lv *vol;
    uint8_t *out = buf;
    size_t done = 0;
    if (!lv || index < 0 || index >= lv->nlvs)
        return -1;
    vol = &lv->lvs[index];
    if (off >= vol->size)
        return 0;
    if (off + n > vol->size)
        n = (size_t)(vol->size - off);
    memset(buf, 0, n);
    while (done < n) {
        uint64_t pos = off + done;
        uint64_t extent = pos / ((uint64_t)lv->extent * 512ull);
        uint64_t in_ext = pos % ((uint64_t)lv->extent * 512ull);
        size_t chunk = (size_t)((uint64_t)lv->extent * 512ull - in_ext);
        int s, p;
        if (chunk > n - done)
            chunk = n - done;
        for (s = 0; s < vol->nsegs; s++) {
            if (extent >= vol->segs[s].start_extent &&
                extent < vol->segs[s].start_extent + vol->segs[s].extent_count) {
                uint64_t pv_ext = vol->segs[s].pv_extent + (extent - vol->segs[s].start_extent);
                for (p = 0; p < lv->npvs; p++) {
                    if (lv->pvs[p].fd >= 0 &&
                        (strcmp(lv->pvs[p].name, vol->segs[s].pv) == 0 || lv->npvs == 1)) {
                        uint64_t phys = lv->pvs[p].pe_start + pv_ext * (uint64_t)lv->extent * 512ull + in_ext;
                        if (pread_all(lv->pvs[p].fd, out + done, chunk, phys) != 0)
                            return -1;
                        break;
                    }
                }
                break;
            }
        }
        done += chunk;
    }
    return (int)n;
}

void fm_lvm_close(fm_lvm *lv)
{
    int i;
    if (!lv)
        return;
    for (i = 0; i < lv->npvs; i++) {
        if (lv->pvs[i].fd >= 0)
            close(lv->pvs[i].fd);
    }
    free(lv);
}
