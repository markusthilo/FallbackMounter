#!/bin/sh
# Report libraries and programs FallbackMounter can use.
# Safe to run before the binary exists.
set -eu

hint_for() {
    case "$1" in
    losetup|blkid|mount|umount) printf '%s' "util-linux" ;;
    fusermount3) printf '%s' "fuse3" ;;
    dmsetup) printf '%s' "device-mapper (Debian: dmsetup)" ;;
    qemu-nbd) printf '%s' "Arch/Fedora: qemu-img, Debian: qemu-utils, openSUSE: qemu-tools" ;;
    affuse) printf '%s' "Arch: afflib, Debian: afflib-tools, Fedora: afftools" ;;
    cryptsetup) printf '%s' "cryptsetup" ;;
    lvm) printf '%s' "lvm2" ;;
    mdadm) printf '%s' "mdadm" ;;
    ldmtool) printf '%s' "Arch/Fedora: libldm, Debian: ldmtool" ;;
    dislocker) printf '%s' "dislocker" ;;
    apfs-fuse) printf '%s' "not used" ;;
    bsdtar) printf '%s' "Arch: libarchive, Debian/Alpine: libarchive-tools, Fedora/openSUSE: bsdtar" ;;
    7z) printf '%s' "Arch/Fedora/openSUSE/Alpine: 7zip, Debian/Ubuntu: 7zip or p7zip-full" ;;
    unrar) printf '%s' "Arch: unrar, Debian: unrar (non-free)" ;;
    bzip2) printf '%s' "bzip2" ;;
    xz) printf '%s' "xz (Debian: xz-utils)" ;;
    zstd) printf '%s' "zstd" ;;
    lz4) printf '%s' "lz4" ;;
    modprobe) printf '%s' "kmod" ;;
    sudo) printf '%s' "sudo" ;;
    pigz) printf '%s' "pigz" ;;
    lbzip2) printf '%s' "lbzip2" ;;
    pbzip2) printf '%s' "pbzip2" ;;
    unzip) printf '%s' "unzip" ;;
    tar) printf '%s' "tar" ;;
    *) printf '%s' "" ;;
    esac
}

need() {
    hint=$(hint_for "$1")
    if command -v "$1" >/dev/null 2>&1; then
        printf '  %-14s found\n' "$1"
    elif [ -n "$hint" ]; then
        printf '  %-14s missing (%s)\n' "$1" "$hint"
    else
        printf '  %-14s missing\n' "$1"
    fi
}

lib() {
    name=$1
    pc=$2
    hint=$3
    found=1
    if command -v pkg-config >/dev/null 2>&1; then
        pkg-config --exists "$pc" 2>/dev/null && found=0
    elif command -v pkgconf >/dev/null 2>&1; then
        pkgconf --exists "$pc" 2>/dev/null && found=0
    fi
    if [ "$found" -eq 0 ]; then
        printf '  %-14s found\n' "$name"
    else
        printf '  %-14s missing (%s)\n' "$name" "$hint"
    fi
}

echo "Build libraries"
lib libfuse3 fuse3 "Debian: libfuse3-dev, Arch: fuse3, Fedora/openSUSE: fuse3-devel"
lib zlib zlib "Debian: zlib1g-dev, Arch: zlib, Fedora/openSUSE: zlib-devel"
lib libzstd libzstd "Debian: libzstd-dev, Arch: zstd, Fedora/openSUSE: libzstd-devel"

echo "Mount tools"
need losetup
need blkid
need mount
need umount
need fusermount3
need dmsetup
need modprobe
need sudo

echo "External readers and volume tools"
need qemu-nbd
need affuse
need cryptsetup
need lvm
need mdadm
need ldmtool
need dislocker
need bsdtar
need 7z
need unrar
need bzip2
need xz
need zstd
need lz4
need pigz
need lbzip2
need pbzip2
need unzip
need tar
