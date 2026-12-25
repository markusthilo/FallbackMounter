#!/bin/bash
# Build a .deb for Debian and Ubuntu (apt install ./dist/*.deb).
#
#   ./make-bin.sh --deb
#   ./packaging/debian/make-deb.sh
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUTDIR="${OUTDIR:-$ROOT/dist}"
SKIP_BUILD=0

usage() {
	cat <<EOF
Build a Debian package for FallbackMounter.

  $0
  $0 --skip-build   reuse the existing ./fallbackmounter binary

The package depends on the libraries the binary links (libfuse 3, zlib,
and libzstd when that library was present at compile time) and on the
external programs it runs: dmsetup, mount, losetup, blkid,
modprobe, sudo, qemu-nbd, affuse, cryptsetup, dislocker, lvm, mdadm,
ldmtool, bsdtar, bzip2, xz, zstd, and lz4. 7zip is recommended.
Filesystem contents are read by the program.

Environment:
  OUTDIR   default: $ROOT/dist
EOF
}

for arg in "$@"; do
	case "$arg" in
	-h|--help)
		usage
		exit 0
		;;
	--skip-build)
		SKIP_BUILD=1
		;;
	*)
		echo "Unknown argument: $arg" >&2
		usage >&2
		exit 1
		;;
	esac
done

if ! command -v dpkg-deb >/dev/null; then
	echo "dpkg-deb not found (install dpkg)" >&2
	exit 1
fi

cd "$ROOT"

if [ "$SKIP_BUILD" -eq 0 ]; then
	./make-bin.sh
fi
if [ ! -x ./fallbackmounter ]; then
	echo "Missing ./fallbackmounter — run ./make-bin.sh first" >&2
	exit 1
fi
if [ ! -f share/pronom-binary-signature.xml ]; then
	echo "Missing share/pronom-binary-signature.xml — run ./make-bin.sh --pronom" >&2
	exit 1
fi

upstream=$(sed -n 's/^#define FM_VERSION "\([^"]*\)".*/\1/p' src/fm.h | head -n1)
if [ -z "$upstream" ]; then
	echo "Could not read FM_VERSION from src/fm.h" >&2
	exit 1
fi
if [[ "$upstream" == *_* ]]; then
	rest=${upstream#*_}
	rest=${rest//-/.}
	DEBVER="${upstream%%_*}+${rest}-1"
else
	DEBVER="${upstream}-1"
fi
ARCH=$(dpkg --print-architecture 2>/dev/null || echo amd64)
PKGNAME=fallbackmounter
DEBFILE="$OUTDIR/${PKGNAME}_${DEBVER}_${ARCH}.deb"

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
DEST="$STAGE/root"
mkdir -p "$DEST"

DESTDIR="$DEST" PREFIX=/usr ./install-linux.sh >/dev/null

if command -v strip >/dev/null; then
	strip --strip-unneeded "$DEST/usr/bin/fallbackmounter" 2>/dev/null || true
fi

doc="$DEST/usr/share/doc/$PKGNAME"
mkdir -p "$doc"
install -m 644 LICENSE "$doc/copyright"
install -m 644 DISCLAIMER "$doc/DISCLAIMER"
cat > "$doc/changelog.Debian" <<EOF
$PKGNAME ($DEBVER) stable; urgency=low

  * Local package built with packaging/debian/make-deb.sh.

 -- Markus Thilo <markus.thilo@proton.me>  $(date -u -R)
EOF
gzip -9n "$doc/changelog.Debian"

SIZE=$(du -sk "$DEST" | awk '{print $1}')

mkdir -p "$DEST/DEBIAN"
cat > "$DEST/DEBIAN/control" <<EOF
Package: $PKGNAME
Version: $DEBVER
Section: utils
Priority: optional
Architecture: $ARCH
Maintainer: Markus Thilo <markus.thilo@proton.me>
Homepage: https://github.com/markusthilo/FallbackMounter
Installed-Size: $SIZE
Depends: fuse3, libfuse3-4, zlib1g, libzstd1, dmsetup, util-linux, kmod, sudo, qemu-utils, cryptsetup, lvm2, mdadm, ldmtool, dislocker, afflib-tools, libarchive-tools, bzip2, xz-utils, zstd, lz4
Recommends: 7zip | p7zip-full
Suggests: unrar, pigz, lbzip2, pbzip2, unzip
Description: Read-only mounter for raw disks, block devices, and forensic images
 FallbackMounter mounts each volume on its own path. The raw image and
 the info files sit beside those mounts.
 ext2, ext3, ext4, NTFS, APFS, FAT, exFAT, ISO 9660, XFS, F2FS, JFS,
 SquashFS, Minix, btrfs, and ZFS are read by the program. Kernel
 filesystem drivers are not used.
 qemu-utils provides qemu-nbd. afflib-tools provides affuse.
 libarchive-tools provides bsdtar for zip, tar, rar and 7z archives.
 libfuse3-4 and libzstd1 are the shared libraries the binary links.
 bzip2, xz-utils, zstd, and lz4 decompress those single-file images.
 kmod provides modprobe for the nbd kernel module. sudo is used when
 mount, export, or umount is started by a user who is not root.
 7zip, recommended, provides 7z. On Debian 12 and Ubuntu 22.04 the same
 recommendation is satisfied by p7zip-full. unrar is suggested and is
 not in Debian main. pigz, lbzip2, and pbzip2 speed gzip and bzip2
 decompression when they are installed. unzip is a zip fallback.
 cryptsetup opens LUKS, dislocker opens BitLocker, lvm2 activates logical
 volumes, mdadm assembles Linux RAID, and ldmtool assembles dynamic disks.
EOF
chmod 644 "$DEST/DEBIAN/control"

mkdir -p "$OUTDIR"
dpkg-deb --root-owner-group --build "$DEST" "$DEBFILE"
echo "Built $DEBFILE"
echo "Install with: sudo apt install $DEBFILE"
