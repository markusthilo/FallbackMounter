#include "fm.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int g_argc;
static char **g_argv;

static int require_ewf(const char *path);

static int need_root(void)
{
    if (fm_is_root())
        return 0;
    return fm_ensure_root(g_argc, g_argv);
}

static void usage(FILE *fp)
{
    fprintf(fp,
            "fallbackmounter %s\n"
            "Mount one or more EWF/E01 images read-only and expose their partitions.\n"
            "\n"
            "Usage:\n"
            "  fallbackmounter                         interactive session\n"
            "  fallbackmounter mount [options] IMAGE... DIR\n"
            "  fallbackmounter export [options] IMAGE... TARGETDIR\n"
            "  fallbackmounter umount [--lazy] DIR\n"
            "  fallbackmounter probe [-j|--json] [--passphrase TEXT] [--pass-list FILE] IMAGE...\n"
            "  fallbackmounter carve [--passphrase TEXT] [--pass-list FILE] DIRECTORY IMAGE...\n"
            "  fallbackmounter sessions\n"
            "  fallbackmounter doctor\n"
            "  fallbackmounter --self-test\n"
            "  fallbackmounter --help\n"
            "\n"
            "mount options:\n"
            "  --part N            mount this partition number (repeatable)\n"
            "  -t, --type TYPE     use this filesystem type instead of the detected one\n"
            "  -o, --offset OFF    mount the bytes at OFF (OFF, OFF:LENGTH, or OFF+LENGTH)\n"
            "                      a number is bytes; 0x is hex; b4 is block 4 (512 bytes);\n"
            "                      p2 is the start of detected partition 2\n"
            "  --no-lvm            do not activate LVM logical volumes\n"
            "  --no-raid           do not assemble Linux RAID with mdadm\n"
            "  --no-ldm            do not assemble Windows dynamic disks with ldmtool\n"
            "  --no-luks           do not open LUKS volumes\n"
            "  --no-bitlocker      do not open BitLocker volumes\n"
            "  --key-file FILE     try this LUKS key file on each LUKS volume (repeatable)\n"
            "  --passphrase TEXT   try TEXT on each LUKS volume, BitLocker volume, and\n"
            "                      encrypted archive (repeatable)\n"
            "  --pass-list FILE    try each line of FILE on those volumes and archives\n"
            "  --maxhashsize SIZE  export: hash files up to SIZE (default 1 GiB; 0, 1M, 1MiB, 1G, 1GiB)\n"
            "  --depth N           export: open archives and virtual disks nested N levels deep\n"
            "                      (default 16; 0 does not open them)\n"
            "  --jobs N            export: use N threads (default: one per core, leaving one free)\n"
            "\n"
            "Only EWF/E01 images are accepted (E01, S01, and Ex01). Several images\n"
            "are one session: RAID, LVM, and dynamic disks are assembled across them.\n"
            "DIR is the mount. Each image is one immutable file named MD5.raw,\n"
            "plus one directory per volume: MD5_p1, MD5_p2, ...\n"
            "The MD5 is the one stored in the EWF metadata.\n"
            "NTFS volume shadow copies are rebuilt beside that filesystem\n"
            "as MD5_p1s1, MD5_p1s2, ... with s1 the oldest copy.\n"
            "Linux RAID members are assembled read-only as MD5_md0, MD5_md1, ...\n"
            "Windows dynamic disks are assembled read-only as MD5_ldm0, MD5_ldm1, ...\n"
            "A volume that spans images is named span_md0 or span_ldm0.\n"
            "probe prints the structure the program assumes. -j writes it as JSON.\n"
            "-t and -o mount that image with a chosen type and byte offset instead.\n"
            "Each image publishes DIR/MD5_info.txt and DIR/MD5_info.json in that\n"
            "mount, including the EWF header metadata. umount leaves DIR empty.\n",
            FM_VERSION);
    fprintf(fp,
            "export IMAGE... TARGETDIR copies every readable volume into\n"
            "TARGETDIR/MD5_content_p1, MD5_content_p2, ... and writes JSON metadata into\n"
            "TARGETDIR/MD5_meta_p1, MD5_meta_p2, .... The MD5 is taken from the EWF\n"
            "metadata. A volume that spans images is span_content_md0. Each file's JSON has its original path,\n"
            "type, filesystem fields, and MD5 and SHA1. Files larger than 1 GiB are\n"
            "copied without a hash unless --maxhashsize sets another limit.\n"
            "Carved files go into TARGETDIR/MD5_content_carved, with JSON metadata in\n"
            "TARGETDIR/MD5_meta_carved (offset, length, PRONOM name, MD5, and SHA1).\n"
            "TARGETDIR/MD5_info.txt and TARGETDIR/MD5_info.json describe each image\n"
            "and include its EWF metadata.\n"
            "An archive or virtual disk copied from a volume is also opened. Its\n"
            "contents are written beside that file in a directory named\n"
            "ARCHIVENAME.content (ARCHIVENAME.content1 if that name is taken).\n"
            "A virtual disk is analyzed like the source image. --depth sets how\n"
            "many nested archives are opened. The default is 16. --jobs sets\n"
            "how many threads do that work.\n"
            "Files under the content and meta directories are owned by the user who started the\n"
            "program. That user can read and write them, and no file is executable.\n"
            "The JSON keeps the original owner, mode, and timestamps.\n"
            "The destination is a normal directory. Nothing stays mounted.\n"
            "Mount, export, and unmount use sudo when this program is not root.\n"
            "A sudo password is requested only when sudo requires one.\n"
            "carve DIRECTORY IMAGE... extracts files by PRONOM start and end signatures.\n"
            "The signature file is share/pronom-binary-signature.xml.\n"
            "--signatures FILE selects another copy. A terminal shows one progress\n"
            "line on standard output, updated once a second.\n");
}

static pthread_mutex_t cli_mu = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    struct timespec start;
    struct timespec drawn;
    int shown;
    int spin;
} cli_view;

static cli_view g_view;

static void cli_reset_view(void)
{
    pthread_mutex_lock(&cli_mu);
    memset(&g_view, 0, sizeof g_view);
    clock_gettime(CLOCK_MONOTONIC, &g_view.start);
    pthread_mutex_unlock(&cli_mu);
}

static void cli_end_progress_locked(void)
{
    if (!g_view.shown)
        return;
    fputs("\r\033[K", stdout);
    fflush(stdout);
    g_view.shown = 0;
}

static int cli_problem(const char *line)
{
    if (!line)
        return 0;
    if (strncmp(line, "cannot ", 7) == 0 || strncmp(line, "skipped ", 8) == 0)
        return 1;
    if (strstr(line, "failed") || strstr(line, "error"))
        return 1;
    return 0;
}

static void cli_info(const char *line, void *ctx)
{
    (void)ctx;
    if (!line || !line[0])
        return;
    pthread_mutex_lock(&cli_mu);
    cli_end_progress_locked();
    if (cli_problem(line)) {
        fprintf(stderr, "%s\n", line);
        fflush(stderr);
    } else {
        printf("  %s\n", line);
        fflush(stdout);
    }
    pthread_mutex_unlock(&cli_mu);
}

static int cli_secret(const char *prompt, char *buf, size_t len, void *ctx)
{
    struct termios old;
    struct termios now;
    int have_term = 0;
    size_t n = 0;
    (void)ctx;

    if (!isatty(STDIN_FILENO))
        return 1;
    pthread_mutex_lock(&cli_mu);
    cli_end_progress_locked();
    pthread_mutex_unlock(&cli_mu);
    fprintf(stderr, "%s: ", prompt);
    fflush(stderr);
    if (tcgetattr(STDIN_FILENO, &old) == 0) {
        now = old;
        now.c_lflag &= ~(ECHO);
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &now);
        have_term = 1;
    }
    if (!fgets(buf, (int)len, stdin))
        buf[0] = '\0';
    if (have_term)
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &old);
    fputc('\n', stderr);
    buf[strcspn(buf, "\r\n")] = '\0';
    n = strlen(buf);
    return n ? 0 : 1;
}

#define FM_PASS_MAX 256
#define FM_PASS_LEN 512

static int add_password(char *store, const char **passes, int *npasses, const char *text);
static int load_passlist(const char *path, char *store, const char **passes, int *npasses);
static int take_pass_opt(int argc, char **argv, int *index, char *store, const char **passes, int *npasses);
static void wipe_passwords(char *store);

static int cmd_probe(int argc, char **argv)
{
    fm_probe_info probe;
    fm_mount_opts opt;
    const char *sources[8];
    int nsources = 0;
    char *pass_store = NULL;
    const char *passes[FM_PASS_MAX];
    int npasses = 0;
    char err[FM_ERR_MAX];
    int json = 0;
    int i;

    pass_store = calloc((size_t)FM_PASS_MAX, FM_PASS_LEN);
    if (!pass_store) {
        fprintf(stderr, "out of memory\n");
        return 2;
    }
    memset(&opt, 0, sizeof opt);
    opt.ask_secret = cli_secret;
    for (i = 0; i < argc; i++) {
        int taken = take_pass_opt(argc, argv, &i, pass_store, passes, &npasses);
        if (taken < 0) {
            wipe_passwords(pass_store);
            return 2;
        }
        if (taken == 0)
            continue;
        if (strcmp(argv[i], "-j") == 0 || strcmp(argv[i], "--json") == 0) {
            json = 1;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            wipe_passwords(pass_store);
            return 2;
        } else if (nsources < 8) {
            sources[nsources++] = argv[i];
        } else {
            fprintf(stderr, "at most 8 images can be given\n");
            wipe_passwords(pass_store);
            return 2;
        }
    }
    if (nsources == 0) {
        wipe_passwords(pass_store);
        usage(stderr);
        return 2;
    }
    for (i = 0; i < nsources; i++) {
        if (access(sources[i], R_OK) != 0 && need_root() != 0) {
            wipe_passwords(pass_store);
            return 1;
        }
    }
    for (i = 0; i < nsources; i++) {
        if (require_ewf(sources[i]) != 0) {
            wipe_passwords(pass_store);
            return 2;
        }
    }
    opt.passphrases = npasses ? passes : NULL;
    opt.npassphrases = npasses;
    for (i = 0; i < nsources; i++) {
        err[0] = '\0';
        if (fm_probe(sources[i], &opt, &probe, err, sizeof err) != 0) {
            fprintf(stderr, "probe: %s\n", err[0] ? err : "failed");
            if (probe.format[0])
                fprintf(stderr, "format: %s\n", probe.format);
            wipe_passwords(pass_store);
            return 1;
        }
        if (i > 0 && !json)
            fputc('\n', stdout);
        if (json)
            fm_write_info_json(stdout, &probe, NULL, NULL, NULL);
        else
            fm_print_probe(&probe, stdout);
    }
    wipe_passwords(pass_store);
    return 0;
}

static int cmd_sessions(void)
{
    fm_session_info info[64];
    int n;
    if (!fm_is_root() && access("/run/fallbackmounter", R_OK | X_OK) != 0 && need_root() != 0)
        return 1;
    n = fm_sessions(info, 64);
    int i;
    if (n == 0) {
        printf("no active sessions\n");
        return 0;
    }
    for (i = 0; i < n; i++)
        printf("%s  %s  %s  %s\n", info[i].id, info[i].format, info[i].mountpoint, info[i].source);
    return 0;
}

static int add_password(char *store, const char **passes, int *npasses, const char *text)
{
    size_t n;

    if (!text || !text[0])
        return 0;
    n = strlen(text);
    if (n >= FM_PASS_LEN) {
        fprintf(stderr, "a password is longer than %d bytes\n", FM_PASS_LEN - 1);
        return -1;
    }
    if (*npasses >= FM_PASS_MAX) {
        fprintf(stderr, "at most %d passwords can be tried\n", FM_PASS_MAX);
        return -1;
    }
    memcpy(store + (size_t)(*npasses) * FM_PASS_LEN, text, n + 1);
    passes[*npasses] = store + (size_t)(*npasses) * FM_PASS_LEN;
    (*npasses)++;
    return 0;
}

static int load_passlist(const char *path, char *store, const char **passes, int *npasses)
{
    FILE *fp;
    char *line = NULL;
    size_t cap = 0;
    long lineno = 0;
    int rc = 0;

    fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "cannot read password list %s\n", path);
        return -1;
    }
    for (;;) {
        ssize_t got = getline(&line, &cap, fp);
        size_t len;
        if (got < 0)
            break;
        lineno++;
        len = (size_t)got;
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (lineno == 1 && len >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
            (unsigned char)line[2] == 0xBF) {
            memmove(line, line + 3, len - 2);
            len -= 3;
        }
        if (len == 0)
            continue;
        if (len >= FM_PASS_LEN) {
            fprintf(stderr, "password list %s: line %ld is longer than %d bytes\n", path, lineno, FM_PASS_LEN - 1);
            rc = -1;
            break;
        }
        if (*npasses >= FM_PASS_MAX) {
            fprintf(stderr, "password list %s: more than %d passwords\n", path, FM_PASS_MAX);
            rc = -1;
            break;
        }
        if (add_password(store, passes, npasses, line) != 0) {
            rc = -1;
            break;
        }
    }
    if (rc == 0 && ferror(fp)) {
        fprintf(stderr, "cannot read password list %s\n", path);
        rc = -1;
    }
    if (line && cap > 0)
        explicit_bzero(line, cap);
    free(line);
    fclose(fp);
    return rc;
}

static int take_pass_opt(int argc, char **argv, int *index, char *store, const char **passes, int *npasses)
{
    const char *arg = argv[*index];
    const char *value = NULL;

    if (strcmp(arg, "--passphrase") == 0) {
        if (*index + 1 >= argc) {
            fprintf(stderr, "--passphrase needs a password\n");
            return -1;
        }
        return add_password(store, passes, npasses, argv[++*index]) == 0 ? 0 : -1;
    }
    if (strcmp(arg, "--pass-list") != 0 && strcmp(arg, "--passlist") != 0 && strncmp(arg, "--pass-list=", 12) != 0)
        return 1;
    value = strncmp(arg, "--pass-list=", 12) == 0 ? arg + 12 : NULL;
    if (!value) {
        if (*index + 1 >= argc) {
            fprintf(stderr, "--pass-list needs a file\n");
            return -1;
        }
        value = argv[++*index];
    }
    return load_passlist(value, store, passes, npasses) == 0 ? 0 : -1;
}

static void wipe_passwords(char *store)
{
    if (!store)
        return;
    explicit_bzero(store, (size_t)FM_PASS_MAX * FM_PASS_LEN);
    free(store);
}

static int add_key_file(const char **keys, int *nkeys, const char *path)
{
    int i;
    if (!path || !path[0]) {
        fprintf(stderr, "--key-file needs a file\n");
        return -1;
    }
    if (access(path, R_OK) != 0) {
        fprintf(stderr, "cannot read key file %s\n", path);
        return -1;
    }
    if (*nkeys >= FM_PASS_MAX) {
        fprintf(stderr, "at most %d key files can be tried\n", FM_PASS_MAX);
        return -1;
    }
    for (i = 0; i < *nkeys; i++) {
        if (strcmp(keys[i], path) == 0)
            return 0;
    }
    keys[(*nkeys)++] = path;
    return 0;
}

static int parse_job(int argc, char **argv, fm_mount_opts *opt, fm_region *regions, int *nregions, int *parts,
                     int *nparts, char *pass_store, const char **passes, int *npasses, const char **key_files,
                     int *nkey_files, const char **pos, int *npos, int poscap, const char **signatures,
                     char *saved_type, int hash_opt)
{
    int i;

    saved_type[0] = '\0';
    *npos = 0;
    for (i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--lvm") == 0) {
            opt->try_lvm = 1;
        } else if (strcmp(argv[i], "--no-lvm") == 0) {
            opt->try_lvm = 0;
        } else if (strcmp(argv[i], "--no-raid") == 0) {
            opt->try_raid = 0;
        } else if (strcmp(argv[i], "--no-ldm") == 0) {
            opt->try_ldm = 0;
        } else if (strcmp(argv[i], "--no-luks") == 0) {
            opt->try_luks = 0;
        } else if (strcmp(argv[i], "--no-bitlocker") == 0) {
            opt->try_bitlocker = 0;
        } else if (strcmp(argv[i], "--key-file") == 0 || strncmp(argv[i], "--key-file=", 11) == 0) {
            const char *value = strncmp(argv[i], "--key-file=", 11) == 0 ? argv[i] + 11 : NULL;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "--key-file needs a file\n");
                    return 2;
                }
                value = argv[++i];
            }
            if (add_key_file(key_files, nkey_files, value) != 0)
                return 2;
        } else if (strncmp(argv[i], "--pass", 6) == 0) {
            int taken = take_pass_opt(argc, argv, &i, pass_store, passes, npasses);
            if (taken < 0)
                return 2;
            if (taken > 0) {
                fprintf(stderr, "unknown option %s\n", argv[i]);
                return 2;
            }
        } else if (hash_opt && (strcmp(argv[i], "--depth") == 0 || strncmp(argv[i], "--depth=", 8) == 0)) {
            const char *value = strncmp(argv[i], "--depth=", 8) == 0 ? argv[i] + 8 : NULL;
            char *end = NULL;
            long n;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "--depth needs a number\n");
                    return 2;
                }
                value = argv[++i];
            }
            n = strtol(value, &end, 10);
            if (!value[0] || !end || *end || n < 0 || n > 1000000) {
                fprintf(stderr, "cannot parse depth %s\n", value);
                return 2;
            }
            opt->nest_depth = (int)n;
            opt->nest_depth_set = 1;
        } else if (hash_opt && (strcmp(argv[i], "--jobs") == 0 || strncmp(argv[i], "--jobs=", 7) == 0)) {
            const char *value = strncmp(argv[i], "--jobs=", 7) == 0 ? argv[i] + 7 : NULL;
            char *end = NULL;
            long n;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "--jobs needs a number\n");
                    return 2;
                }
                value = argv[++i];
            }
            n = strtol(value, &end, 10);
            if (!value[0] || !end || *end || n < 1 || n > 256) {
                fprintf(stderr, "cannot parse thread count %s\n", value);
                return 2;
            }
            opt->jobs = (int)n;
            opt->jobs_set = 1;
        } else if (hash_opt && (strcmp(argv[i], "--maxhashsize") == 0 || strncmp(argv[i], "--maxhashsize=", 14) == 0)) {
            const char *value = strncmp(argv[i], "--maxhashsize=", 14) == 0 ? argv[i] + 14 : NULL;
            uint64_t limit = 0;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "--maxhashsize needs a size\n");
                    return 2;
                }
                value = argv[++i];
            }
            if (fm_parse_hash_size(value, &limit) != 0) {
                fprintf(stderr, "cannot parse hash size %s\n", value);
                return 2;
            }
            opt->max_hash = limit;
            opt->max_hash_set = 1;
        } else if (signatures && (strcmp(argv[i], "--signatures") == 0 || strncmp(argv[i], "--signatures=", 13) == 0)) {
            const char *value = strncmp(argv[i], "--signatures=", 13) == 0 ? argv[i] + 13 : NULL;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "--signatures needs a file\n");
                    return 2;
                }
                value = argv[++i];
            }
            *signatures = value;
        } else if (strcmp(argv[i], "--part") == 0 && i + 1 < argc) {
            if (*nparts < FM_PART_MAX)
                parts[(*nparts)++] = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "--type") == 0 ||
                   strncmp(argv[i], "--type=", 7) == 0) {
            const char *value = strncmp(argv[i], "--type=", 7) == 0 ? argv[i] + 7 : NULL;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s needs a filesystem type\n", argv[i]);
                    return 2;
                }
                value = argv[++i];
            }
            if (!value[0] || strlen(value) >= sizeof regions[0].type) {
                fprintf(stderr, "type %s is not usable\n", value);
                return 2;
            }
            if (*nregions > 0 && regions[*nregions - 1].type[0] == '\0')
                snprintf(regions[*nregions - 1].type, sizeof regions[0].type, "%s", value);
            else
                snprintf(saved_type, 32, "%s", value);
        } else if (strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--offset") == 0 ||
                   strncmp(argv[i], "--offset=", 9) == 0) {
            const char *value = strncmp(argv[i], "--offset=", 9) == 0 ? argv[i] + 9 : NULL;
            uint64_t off = 0;
            uint64_t len = 0;
            int partno = 0;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s needs an offset\n", argv[i]);
                    return 2;
                }
                value = argv[++i];
            }
            if (*nregions >= FM_PART_MAX || fm_parse_region(value, &off, &len, &partno) != 0) {
                fprintf(stderr, "cannot parse offset %s\n", value);
                return 2;
            }
            memset(&regions[*nregions], 0, sizeof regions[0]);
            regions[*nregions].offset = off;
            regions[*nregions].length = len;
            regions[*nregions].partno = partno;
            (*nregions)++;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        } else if (*npos < poscap) {
            pos[(*npos)++] = argv[i];
        } else {
            fprintf(stderr, "at most %d images can be given\n", poscap - 1);
            return 2;
        }
    }
    if (*npos < 2) {
        usage(stderr);
        return 2;
    }
    for (i = 0; i < *nregions; i++) {
        if (regions[i].type[0] == '\0' && saved_type[0])
            snprintf(regions[i].type, sizeof regions[i].type, "%s", saved_type);
    }
    opt->key_files = *nkey_files ? key_files : NULL;
    opt->nkey_files = *nkey_files;
    opt->passphrases = *npasses ? passes : NULL;
    opt->npassphrases = *npasses;
    opt->force_type = *nregions == 0 && saved_type[0] ? saved_type : NULL;
    opt->regions = *nregions ? regions : NULL;
    opt->nregions = *nregions;
    opt->only_parts = *nparts ? parts : NULL;
    opt->only_count = *nparts;
    opt->ask_secret = cli_secret;
    opt->on_info = cli_info;
    return 0;
}

static int require_ewf(const char *path)
{
    char format[16];
    char err[FM_ERR_MAX];
    if (fm_detect_format(path, format, sizeof format, NULL, err, sizeof err) != 0 || strcmp(format, "ewf") != 0) {
        fprintf(stderr, "%s is not an EWF/E01 image\n", path);
        return -1;
    }
    return 0;
}

static int cmd_mount(int argc, char **argv)
{
    fm_mount_opts opt;
    fm_mount_report rep;
    fm_region regions[FM_PART_MAX];
    int parts[FM_PART_MAX];
    int nparts = 0;
    int nregions = 0;
    char *pass_store = NULL;
    const char *passes[FM_PASS_MAX];
    int npasses = 0;
    const char *key_files[FM_PASS_MAX];
    int nkey_files = 0;
    const char *pos[9];
    int npos = 0;
    char saved_type[32];
    char err[FM_ERR_MAX];
    int status;
    int i;

    if (need_root() != 0)
        return 1;
    pass_store = calloc((size_t)FM_PASS_MAX, FM_PASS_LEN);
    if (!pass_store) {
        fprintf(stderr, "out of memory\n");
        return 2;
    }
    memset(&opt, 0, sizeof opt);
    opt.try_lvm = 1;
    opt.try_luks = 1;
    opt.try_bitlocker = 1;
    opt.try_raid = 1;
    opt.try_ldm = 1;
    status = parse_job(argc, argv, &opt, regions, &nregions, parts, &nparts, pass_store, passes, &npasses, key_files,
                       &nkey_files, pos, &npos, 9, NULL, saved_type, 0);
    if (status != 0) {
        wipe_passwords(pass_store);
        return status;
    }
    for (i = 0; i < npos - 1; i++) {
        if (require_ewf(pos[i]) != 0) {
            wipe_passwords(pass_store);
            return 2;
        }
    }
    err[0] = '\0';
    {
        const char *dir = pos[npos - 1];
        printf("mounting");
        for (i = 0; i < npos - 1; i++)
            printf(" %s", pos[i]);
        printf(" on %s\n", dir);
        if (fm_mount_images(pos, npos - 1, dir, &opt, &rep, err, sizeof err) != 0) {
            fprintf(stderr, "mount: %s\n", err[0] ? err : "failed");
            wipe_passwords(pass_store);
            return 1;
        }
        printf("format: %s\n", rep.format);
        for (i = 0; i < npos - 1; i++) {
            char md5[33];
            char md5err[128];
            if (fm_ewf_media_md5(pos[i], md5, md5err, sizeof md5err) != 0)
                continue;
            printf("raw:    %s/%s.raw\n", dir, md5);
            printf("info:   %s/%s_info.txt\n", dir, md5);
            printf("info:   %s/%s_info.json\n", dir, md5);
        }
    }
    for (i = 0; i < rep.nitems; i++) {
        printf("%s  %-12s  %s  %s\n", rep.items[i].mounted ? "mounted" : "skipped ",
               rep.items[i].name[0] ? rep.items[i].name : "-", rep.items[i].fs, rep.items[i].detail);
    }
    printf("leave this in place until: fallbackmounter umount %s\n", pos[npos - 1]);
    wipe_passwords(pass_store);
    return 0;
}

static int term_cols(void)
{
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 1)
        return (int)ws.ws_col;
    return 80;
}

static void cli_finish_progress(void)
{
    pthread_mutex_lock(&cli_mu);
    if (g_view.shown) {
        fputc('\n', stdout);
        fflush(stdout);
        g_view.shown = 0;
    }
    pthread_mutex_unlock(&cli_mu);
}

static void cli_on_progress(const fm_carve_progress *st, void *ctx)
{
    struct timespec now;
    char line[128];
    char shown[160];
    double elapsed;
    double since;
    int finished;
    int cols;
    int n;
    char mark;
    (void)ctx;
    clock_gettime(CLOCK_MONOTONIC, &now);
    pthread_mutex_lock(&cli_mu);
    finished = st && st->total > 0 && st->done >= st->total;
    if (st && st->done == 0)
        g_view.start = now;
    if (g_view.drawn.tv_sec != 0 || g_view.drawn.tv_nsec != 0) {
        since = (double)(now.tv_sec - g_view.drawn.tv_sec) +
                (double)(now.tv_nsec - g_view.drawn.tv_nsec) / 1000000000.0;
        if (!finished && since < 1.0) {
            pthread_mutex_unlock(&cli_mu);
            return;
        }
    }
    elapsed = (double)(now.tv_sec - g_view.start.tv_sec) +
              (double)(now.tv_nsec - g_view.start.tv_nsec) / 1000000000.0;
    fm_carve_status(line, sizeof line, st, elapsed);
    mark = "|/-\\"[g_view.spin & 3];
    g_view.spin++;
    n = snprintf(shown, sizeof shown, "%s %c", line, mark);
    if (isatty(STDOUT_FILENO)) {
        cols = term_cols();
        if (n >= cols && cols > 1) {
            shown[cols - 1] = '\0';
            shown[cols - 2] = mark;
        }
        fprintf(stdout, "\r\033[K%s", shown);
        g_view.shown = 1;
    } else {
        fprintf(stdout, "%s\n", shown);
        g_view.shown = 0;
    }
    fflush(stdout);
    g_view.drawn = now;
    pthread_mutex_unlock(&cli_mu);
}

static int cmd_export(int argc, char **argv)
{
    fm_mount_opts opt;
    fm_export_report rep;
    fm_region regions[FM_PART_MAX];
    int parts[FM_PART_MAX];
    int nparts = 0;
    int nregions = 0;
    char *pass_store = NULL;
    const char *passes[FM_PASS_MAX];
    int npasses = 0;
    const char *key_files[FM_PASS_MAX];
    int nkey_files = 0;
    const char *pos[9];
    int npos = 0;
    const char *sig = NULL;
    char saved_type[32];
    char err[FM_ERR_MAX];
    int status;
    int i;

    if (need_root() != 0)
        return 1;
    pass_store = calloc((size_t)FM_PASS_MAX, FM_PASS_LEN);
    if (!pass_store) {
        fprintf(stderr, "out of memory\n");
        return 2;
    }
    memset(&opt, 0, sizeof opt);
    opt.try_lvm = 1;
    opt.try_luks = 1;
    opt.try_bitlocker = 1;
    opt.try_raid = 1;
    opt.try_ldm = 1;
    status = parse_job(argc, argv, &opt, regions, &nregions, parts, &nparts, pass_store, passes, &npasses, key_files,
                       &nkey_files, pos, &npos, 9, &sig, saved_type, 1);
    if (status != 0) {
        wipe_passwords(pass_store);
        return status;
    }
    for (i = 0; i < npos - 1; i++) {
        if (require_ewf(pos[i]) != 0) {
            wipe_passwords(pass_store);
            return 2;
        }
    }
    memset(&rep, 0, sizeof rep);
    cli_reset_view();
    err[0] = '\0';
    printf("exporting");
    for (i = 0; i < npos - 1; i++)
        printf(" %s", pos[i]);
    printf(" into %s\n", pos[npos - 1]);
    fflush(stdout);
    status = fm_export_images(pos, npos - 1, pos[npos - 1], &opt, sig, cli_on_progress, NULL, &rep, err, sizeof err);
    cli_finish_progress();
    if (status != 0)
        fprintf(stderr, "export: %s\n", err[0] ? err : "failed");
    if (status == 0 || rep.volumes || rep.files || rep.directories || rep.carved_files) {
        printf("copied %d file%s, %d director%s, %d link%s\n", rep.files, rep.files == 1 ? "" : "s", rep.directories,
               rep.directories == 1 ? "y" : "ies", rep.links, rep.links == 1 ? "" : "s");
        if (rep.skipped)
            printf("skipped %d entr%s\n", rep.skipped, rep.skipped == 1 ? "y" : "ies");
        printf("carved %d file%s into %s\n", rep.carved_files, rep.carved_files == 1 ? "" : "s", pos[npos - 1]);
        if (rep.containers)
            printf("opened %d archive or disk image%s\n", rep.containers, rep.containers == 1 ? "" : "s");
        fflush(stdout);
    }
    wipe_passwords(pass_store);
    return status != 0 ? 1 : 0;
}

static int cmd_carve(int argc, char **argv)
{
    const char *dest = NULL;
    const char *images[8];
    int nimages = 0;
    const char *sig = NULL;
    fm_carve_report rep;
    fm_mount_opts opt;
    char *pass_store = NULL;
    const char *passes[FM_PASS_MAX];
    int npasses = 0;
    char err[FM_ERR_MAX];
    int i;
    int rc;

    pass_store = calloc((size_t)FM_PASS_MAX, FM_PASS_LEN);
    if (!pass_store) {
        fprintf(stderr, "out of memory\n");
        return 2;
    }
    memset(&opt, 0, sizeof opt);
    opt.ask_secret = cli_secret;
    for (i = 0; i < argc; i++) {
        int taken = take_pass_opt(argc, argv, &i, pass_store, passes, &npasses);
        if (taken < 0) {
            wipe_passwords(pass_store);
            return 2;
        }
        if (taken == 0)
            continue;
        if (strcmp(argv[i], "--signatures") == 0 || strncmp(argv[i], "--signatures=", 13) == 0) {
            const char *value = strncmp(argv[i], "--signatures=", 13) == 0 ? argv[i] + 13 : NULL;
            if (!value) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "--signatures needs a file\n");
                    wipe_passwords(pass_store);
                    return 2;
                }
                value = argv[++i];
            }
            sig = value;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            wipe_passwords(pass_store);
            return 2;
        } else if (!dest) {
            dest = argv[i];
        } else if (nimages < 8) {
            images[nimages++] = argv[i];
        } else {
            fprintf(stderr, "at most 8 images can be given\n");
            wipe_passwords(pass_store);
            return 2;
        }
    }
    if (!dest || nimages == 0) {
        wipe_passwords(pass_store);
        usage(stderr);
        return 2;
    }
    for (i = 0; i < nimages; i++) {
        if (access(images[i], R_OK) != 0 && need_root() != 0) {
            wipe_passwords(pass_store);
            return 1;
        }
    }
    for (i = 0; i < nimages; i++) {
        if (require_ewf(images[i]) != 0) {
            wipe_passwords(pass_store);
            return 2;
        }
    }
    opt.passphrases = npasses ? passes : NULL;
    opt.npassphrases = npasses;
    opt.on_info = cli_info;
    {
        int files = 0;
        int patterns = 0;
        char version[16];
        int truncated = 0;
        version[0] = '\0';
        for (i = 0; i < nimages; i++) {
            char sub[FM_PATH_MAX];
            const char *out = dest;
            char md5[33];
            if (nimages > 1) {
                if (fm_ewf_media_md5(images[i], md5, err, sizeof err) != 0) {
                    fprintf(stderr, "carve: %s\n", err[0] ? err : "has no MD5 in its EWF metadata");
                    wipe_passwords(pass_store);
                    return 1;
                }
                if (snprintf(sub, sizeof sub, "%s/%s", dest, md5) >= (int)sizeof sub) {
                    fprintf(stderr, "carve: destination path is too long\n");
                    wipe_passwords(pass_store);
                    return 1;
                }
                out = sub;
            }
            err[0] = '\0';
            cli_reset_view();
            printf("carving %s into %s\n", images[i], out);
            fflush(stdout);
            rc = fm_carve(images[i], out, sig, NULL, cli_on_progress, NULL, &rep, &opt, err, sizeof err);
            cli_finish_progress();
            if (rc != 0) {
                fprintf(stderr, "carve: %s\n", err[0] ? err : "failed");
                wipe_passwords(pass_store);
                return 1;
            }
            files += rep.files;
            patterns = rep.patterns;
            if (rep.version[0])
                snprintf(version, sizeof version, "%s", rep.version);
            truncated += rep.truncated;
            printf("carved %d file%s into %s\n", rep.files, rep.files == 1 ? "" : "s", out);
            printf("manifest: %s/manifest.tsv\n", out);
        }
        printf("signatures: PRONOM %s, %d patterns\n", version[0] ? version : "?", patterns);
        if (nimages > 1)
            printf("carved %d file%s from %d images\n", files, files == 1 ? "" : "s", nimages);
        if (truncated)
            fprintf(stderr, "carve stopped after %d matches\n", 200000);
    }
    wipe_passwords(pass_store);
    return 0;
}

static int cmd_umount(int argc, char **argv)
{
    int lazy = 0;
    const char *dir = NULL;
    char err[FM_ERR_MAX];
    int i;
    for (i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--lazy") == 0)
            lazy = 1;
        else if (argv[i][0] == '-') {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        } else {
            dir = argv[i];
        }
    }
    if (!dir) {
        usage(stderr);
        return 2;
    }
    if (need_root() != 0)
        return 1;
    if (fm_umount(dir, lazy, err, sizeof err) != 0) {
        fprintf(stderr, "umount: %s\n", err[0] ? err : "failed");
        return 1;
    }
    printf("unmounted %s\n", dir);
    return 0;
}

int main(int argc, char **argv)
{
    g_argc = argc;
    g_argv = argv;
    if (argc >= 2 && strcmp(argv[1], "--fuse-worker") == 0) {
        if (argc < 3) {
            fprintf(stderr, "missing session directory\n");
            return 2;
        }
        return fm_fuse_worker(argv[2]);
    }
    if (argc < 2) {
        if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO))
            return fm_tui_main();
        usage(stdout);
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "help") == 0) {
        usage(stdout);
        return 0;
    }
    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0) {
        printf("fallbackmounter %s\n", FM_VERSION);
        return 0;
    }
    if (strcmp(argv[1], "--self-test") == 0)
        return fm_selftest();
    if (strcmp(argv[1], "doctor") == 0)
        return fm_doctor();
    if (strcmp(argv[1], "probe") == 0)
        return cmd_probe(argc - 2, argv + 2);
    if (strcmp(argv[1], "sessions") == 0)
        return cmd_sessions();
    if (strcmp(argv[1], "carve") == 0)
        return cmd_carve(argc - 2, argv + 2);
    if (strcmp(argv[1], "export") == 0)
        return cmd_export(argc - 2, argv + 2);
    if (strcmp(argv[1], "mount") == 0)
        return cmd_mount(argc - 2, argv + 2);
    if (strcmp(argv[1], "umount") == 0 || strcmp(argv[1], "unmount") == 0)
        return cmd_umount(argc - 2, argv + 2);
    fprintf(stderr, "unknown command %s\n", argv[1]);
    usage(stderr);
    return 2;
}
