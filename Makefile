CC ?= gcc
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
MANDIR ?= $(PREFIX)/share/man/man1
SHAREDIR ?= $(PREFIX)/share/fallbackmounter

PKG_CONFIG ?= pkg-config

HAVE_FUSE := $(shell $(PKG_CONFIG) --exists fuse3 && echo yes)
HAVE_ZLIB := $(shell $(PKG_CONFIG) --exists zlib && echo yes)
HAVE_ZSTD := $(shell $(PKG_CONFIG) --exists libzstd && echo yes)

ifneq ($(HAVE_FUSE),yes)
$(error libfuse3 not found. Debian: apt install libfuse3-dev. Arch: pacman -S fuse3 pkgconf)
endif
ifneq ($(HAVE_ZLIB),yes)
$(error zlib not found. Debian: apt install zlib1g-dev. Arch: pacman -S zlib)
endif

CPPFLAGS += -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64
CPPFLAGS += $(shell $(PKG_CONFIG) --cflags fuse3 zlib)
ifeq ($(HAVE_ZSTD),yes)
CPPFLAGS += -DHAVE_ZSTD $(shell $(PKG_CONFIG) --cflags libzstd)
endif
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Wno-format-truncation
LDFLAGS += -pthread
LDLIBS += $(shell $(PKG_CONFIG) --libs fuse3 zlib)
ifeq ($(HAVE_ZSTD),yes)
LDLIBS += $(shell $(PKG_CONFIG) --libs libzstd)
endif

SRCS := src/main.c src/util.c src/part.c src/image.c src/archive.c src/ewf.c src/vss.c src/raid.c src/nbd_srv.c src/fuse_ops.c \
        src/fsmount.c src/engine.c src/carve.c src/export.c src/hash.c src/tui.c src/selftest.c \
        src/volfs.c src/fs_ext.c src/fs_ntfs.c src/fs_apfs.c src/fs_dos.c src/fs_iso.c src/fs_zfs.c src/fs_btrfs.c src/fs_xfs.c src/fs_f2fs.c src/fs_minix.c src/fs_jfs.c src/fs_squash.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean install self-test

all: fallbackmounter

fallbackmounter: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

src/%.o: src/%.c src/fm.h src/internal.h src/volfs.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

self-test: fallbackmounter
	./fallbackmounter --self-test

install: fallbackmounter
	@test -f share/pronom-binary-signature.xml || { echo "Missing share/pronom-binary-signature.xml — run ./make-bin.sh --pronom" >&2; exit 1; }
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(MANDIR) $(DESTDIR)$(SHAREDIR)
	install -m 0755 fallbackmounter $(DESTDIR)$(BINDIR)/fallbackmounter
	install -m 0644 man/fallbackmounter.1 $(DESTDIR)$(MANDIR)/fallbackmounter.1
	gzip -9nf $(DESTDIR)$(MANDIR)/fallbackmounter.1
	install -m 0644 share/pronom-binary-signature.xml $(DESTDIR)$(SHAREDIR)/pronom-binary-signature.xml
	install -m 0644 share/PRONOM-NOTICE $(DESTDIR)$(SHAREDIR)/PRONOM-NOTICE
	install -m 0644 LICENSE $(DESTDIR)$(SHAREDIR)/LICENSE
	install -m 0644 DISCLAIMER $(DESTDIR)$(SHAREDIR)/DISCLAIMER

clean:
	rm -f $(OBJS) fallbackmounter
