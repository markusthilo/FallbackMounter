#!/bin/sh
# Compile fallbackmounter.
#   ./make-bin.sh
#   ./make-bin.sh --deps     install build libraries and packaged external tools, then compile
#   ./make-bin.sh --pronom   download the PRONOM signature file, then compile
#   ./make-bin.sh --test     compile, then run --self-test
#   ./make-bin.sh --deb      compile, then build dist/*.deb (needs dpkg-deb)
set -eu

cd "$(dirname "$0")"

INSTALL_DEPS=0
DOWNLOAD_PRONOM=0
RUN_TEST=0
BUILD_DEB=0
PRONOM_URL="https://pronom.nationalarchives.gov.uk/binary-signature.xml"

usage() {
    cat <<EOF
Compile fallbackmounter.

  $0
  $0 --deps     install build libraries and packaged external tools, then compile
  $0 --pronom   download the PRONOM signature file, then compile
  $0 --test     compile, then run ./fallbackmounter --self-test
  $0 --deb      compile, then build a Debian package into dist/

--deps uses pacman, apt, dnf, zypper, or apk. It installs libfuse 3, zlib,
libext2fs, and libntfs-3g, plus dmsetup, bsdtar, bzip2, xz, zstd, lz4,
and the packaged readers (qemu-nbd, affuse, cryptsetup, dislocker, lvm,
mdadm, ldmtool, 7z). apfs-fuse is not shipped by these distributions.
Build it from https://github.com/sgan81/apfs-fuse and put the binary on PATH.
A distribution that does not ship one of the optional tools is reported,
and the compile continues. gzip is part of the base system.

--pronom saves the file published at
  $PRONOM_URL
as share/pronom-binary-signature.xml. The bytes are not modified.
EOF
}

for arg in "$@"; do
    case "$arg" in
    -h|--help)
        usage
        exit 0
        ;;
    --deps)
        INSTALL_DEPS=1
        ;;
    --pronom)
        DOWNLOAD_PRONOM=1
        ;;
    --test)
        RUN_TEST=1
        ;;
    --deb|--package)
        BUILD_DEB=1
        ;;
    *)
        echo "Unknown argument: $arg" >&2
        usage >&2
        exit 1
        ;;
    esac
done

pkg_config() {
    if command -v pkg-config >/dev/null 2>&1; then
        pkg-config "$@"
    elif command -v pkgconf >/dev/null 2>&1; then
        pkgconf "$@"
    else
        return 127
    fi
}

missing_deps() {
    missing=0
    if ! command -v gcc >/dev/null 2>&1; then
        echo "missing: gcc" >&2
        missing=1
    fi
    if ! command -v make >/dev/null 2>&1; then
        echo "missing: make" >&2
        missing=1
    fi
    if ! command -v pkg-config >/dev/null 2>&1 && ! command -v pkgconf >/dev/null 2>&1; then
        echo "missing: pkg-config" >&2
        missing=1
    fi
    if ! pkg_config --exists fuse3 2>/dev/null; then
        echo "missing: libfuse3 (Debian: libfuse3-dev, Arch: fuse3, Fedora: fuse3-devel)" >&2
        missing=1
    fi
    if ! pkg_config --exists zlib 2>/dev/null; then
        echo "missing: zlib (Debian: zlib1g-dev, Arch: zlib, Fedora: zlib-devel)" >&2
        missing=1
    fi
    if ! pkg_config --exists ext2fs 2>/dev/null; then
        echo "missing: libext2fs (Debian: libext2fs-dev, Arch: e2fsprogs, Fedora: e2fsprogs-devel)" >&2
        missing=1
    fi
    if ! pkg_config --exists libntfs-3g 2>/dev/null; then
        echo "missing: libntfs-3g (Debian: libntfs-3g-dev, Arch: ntfs-3g, Fedora: ntfs-3g-devel)" >&2
        missing=1
    fi
    return "$missing"
}

run_root() {
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    else
        sudo "$@"
    fi
}

# Optional packages are tried one at a time so a name this distribution
# does not ship does not cancel the ones it does.
optional_pacman() {
    for pkg in "$@"; do
        if ! run_root pacman -S --needed --noconfirm "$pkg"; then
            echo "optional, not installed: $pkg (Arch package)" >&2
        fi
    done
}

optional_apt() {
    for pkg in "$@"; do
        if ! run_root apt-get install -y "$pkg"; then
            echo "optional, not installed: $pkg (Debian package)" >&2
        fi
    done
}

optional_dnf() {
    for pkg in "$@"; do
        if ! run_root dnf install -y "$pkg"; then
            echo "optional, not installed: $pkg (Fedora package)" >&2
        fi
    done
}

optional_zypper() {
    for pkg in "$@"; do
        if ! run_root zypper --non-interactive install --no-recommends "$pkg"; then
            echo "optional, not installed: $pkg (openSUSE package)" >&2
        fi
    done
}

optional_apk() {
    for pkg in "$@"; do
        if ! run_root apk add "$pkg"; then
            echo "optional, not installed: $pkg (Alpine package)" >&2
        fi
    done
}

install_deps() {
    if [ -r /etc/os-release ]; then
        # shellcheck disable=SC1091
        . /etc/os-release
    fi
    id="${ID:-}"
    like="${ID_LIKE:-}"
    family=" $id $like "
    echo "apfs-fuse is not installed by this script. Build it from" >&2
    echo "https://github.com/sgan81/apfs-fuse and put the binary on PATH." >&2
    if printf '%s' "$family" | grep -Eq ' arch | cachyos | manjaro | endeavouros ' ||
        { command -v pacman >/dev/null 2>&1 && ! command -v apt-get >/dev/null 2>&1 &&
          ! command -v dnf >/dev/null 2>&1; }; then
        run_root pacman -S --needed --noconfirm \
            base-devel pkgconf fuse3 zlib e2fsprogs ntfs-3g device-mapper \
            libarchive bzip2 xz zstd lz4
        optional_pacman qemu-img cryptsetup lvm2 mdadm libldm dislocker afflib 7zip unrar
    elif printf '%s' "$family" | grep -Eq ' debian | ubuntu | mint | pop ' ||
        { command -v apt-get >/dev/null 2>&1 && ! command -v dnf >/dev/null 2>&1 &&
          ! command -v pacman >/dev/null 2>&1; }; then
        run_root apt-get update
        run_root apt-get install -y \
            build-essential pkgconf libfuse3-dev zlib1g-dev libext2fs-dev libntfs-3g-dev \
            fuse3 dmsetup util-linux e2fsprogs ntfs-3g libarchive-tools \
            bzip2 xz-utils zstd lz4
        optional_apt qemu-utils cryptsetup lvm2 mdadm ldmtool dislocker afflib-tools 7zip p7zip-full
    elif printf '%s' "$family" | grep -Eq ' fedora | rhel | centos | rocky | alma | nobara ' ||
        { command -v dnf >/dev/null 2>&1; }; then
        run_root dnf install -y \
            gcc make pkgconf-pkg-config fuse3-devel zlib-devel e2fsprogs-devel ntfs-3g-devel \
            fuse3 device-mapper util-linux e2fsprogs ntfs-3g \
            bsdtar bzip2 xz zstd lz4
        optional_dnf qemu-img cryptsetup lvm2 mdadm libldm dislocker afftools 7zip
    elif printf '%s' "$family" | grep -Eq ' suse | sles ' ||
        { command -v zypper >/dev/null 2>&1; }; then
        run_root zypper --non-interactive install --no-recommends \
            gcc make pkgconf-pkg-config fuse3-devel zlib-devel libext2fs-devel \
            fuse3 device-mapper util-linux
        if ! run_root zypper --non-interactive install --no-recommends libntfs-3g-devel ntfs-3g; then
            run_root zypper --non-interactive install --no-recommends ntfs-3g-devel ntfs-3g
        fi
        optional_zypper qemu-tools cryptsetup lvm2 mdadm ldmtool dislocker afflib \
            bsdtar libarchive bzip2 xz zstd lz4 7zip p7zip
    elif printf '%s' "$family" | grep -Eq ' alpine ' ||
        { command -v apk >/dev/null 2>&1; }; then
        run_root apk add \
            build-base pkgconf fuse3-dev zlib-dev e2fsprogs-dev ntfs-3g-dev \
            fuse3 device-mapper ntfs-3g libarchive-tools bzip2 xz zstd lz4
        optional_apk qemu-img cryptsetup lvm2 mdadm dislocker afflib 7zip
    else
        echo "Do not know how to install packages on this system." >&2
        echo "Need gcc, make, pkg-config, libfuse 3, zlib, libext2fs, and libntfs-3g." >&2
        echo "Mounting also needs dmsetup, mount, losetup, and blkid." >&2
        echo "Optional programs: qemu-nbd, affuse, cryptsetup, dislocker, lvm, mdadm, ldmtool, apfs-fuse, bsdtar, 7z, bzip2, xz, zstd, lz4." >&2
        exit 1
    fi
}

download_pronom() {
    dest="share/pronom-binary-signature.xml"
    tmp=$(mktemp "./share/.pronom.XXXXXX")
    if command -v curl >/dev/null 2>&1; then
        curl -fL --retry 3 --retry-delay 2 -A "FallbackMounter pronom-download" -o "$tmp" "$PRONOM_URL" || {
            rm -f "$tmp"
            echo "Could not download $PRONOM_URL" >&2
            exit 1
        }
    elif command -v wget >/dev/null 2>&1; then
        wget --user-agent="FallbackMounter pronom-download" -O "$tmp" "$PRONOM_URL" || {
            rm -f "$tmp"
            echo "Could not download $PRONOM_URL" >&2
            exit 1
        }
    else
        rm -f "$tmp"
        echo "Need curl or wget to download the PRONOM signature file." >&2
        exit 1
    fi
    bytes=$(wc -c < "$tmp" | tr -d ' ')
    head_txt=$(head -n 5 "$tmp")
    ver=$(printf '%s\n' "$head_txt" | sed -n 's/.*Version="\([^"]*\)".*/\1/p' | head -n 1)
    case "$bytes" in
    ''|*[!0-9]*) bytes=0 ;;
    esac
    if [ "$bytes" -lt 100000 ] || ! printf '%s\n' "$head_txt" | grep -q 'FFSignatureFile' ||
        ! printf '%s\n' "$head_txt" | grep -q 'http://www.nationalarchives.gov.uk/pronom/SignatureFile' ||
        [ -z "$ver" ]; then
        rm -f "$tmp"
        echo "Downloaded file is not a PRONOM binary signature file." >&2
        exit 1
    fi
    mv -f "$tmp" "$dest"
    echo "PRONOM signature file version $ver ($bytes bytes) -> $dest"
}

if [ "$DOWNLOAD_PRONOM" -eq 1 ]; then
    download_pronom
fi

if ! missing_deps; then
    if [ "$INSTALL_DEPS" -eq 1 ]; then
        install_deps
        missing_deps || exit 1
    else
        echo "Build packages are missing. Re-run with --deps to install them." >&2
        exit 1
    fi
fi

jobs=1
if command -v nproc >/dev/null 2>&1; then
    jobs=$(nproc)
fi

make -j"$jobs"

if [ "$RUN_TEST" -eq 1 ]; then
    ./fallbackmounter --self-test
fi

if [ "$BUILD_DEB" -eq 1 ]; then
    ./packaging/debian/make-deb.sh --skip-build
fi
