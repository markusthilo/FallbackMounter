#!/bin/sh
# Compile fallbackmounter.
#   ./make-bin.sh
#   ./make-bin.sh --deps     install the compiler, then compile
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
  $0 --deps     install the compiler, then compile
  $0 --pronom   download the PRONOM signature file, then compile
  $0 --test     compile, then run ./fallbackmounter --self-test
  $0 --deb      compile, then build a Debian package into dist/ (needs dpkg-deb)

--deps uses pacman, apt, dnf, zypper, or apk. It installs a C compiler, make,
Linux kernel headers, and a static C library when the distribution ships one.
The compiled binary carries zlib, crypto, compression, archive, SQLite, and
volume readers. Runtime needs the Linux kernel: FUSE, NBD, device-mapper, and
bind mounts. Build on the machine that will run the program, or on a machine
with the same CPU architecture and a compatible C library.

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

compiler() {
    if command -v gcc >/dev/null 2>&1; then
        echo gcc
    elif command -v cc >/dev/null 2>&1; then
        echo cc
    else
        return 1
    fi
}

missing_deps() {
    missing=0
    cc_bin=$(compiler) || {
        echo "missing: gcc" >&2
        missing=1
        cc_bin=""
    }
    if ! command -v make >/dev/null 2>&1; then
        echo "missing: make" >&2
        missing=1
    fi
    if [ -n "$cc_bin" ] && ! printf '%s\n' '#include <linux/fuse.h>' '#include <linux/nbd.h>' \
        '#include <linux/dm-ioctl.h>' 'int main(void){return 0;}' \
        | "$cc_bin" -x c -fsyntax-only - >/dev/null 2>&1; then
        echo "missing: Linux kernel headers" >&2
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
    if printf '%s' "$family" | grep -Eq ' arch | cachyos | manjaro | endeavouros ' ||
        { command -v pacman >/dev/null 2>&1 && ! command -v apt-get >/dev/null 2>&1 &&
          ! command -v dnf >/dev/null 2>&1; }; then
        run_root pacman -S --needed --noconfirm base-devel
        optional_pacman gzip
    elif printf '%s' "$family" | grep -Eq ' debian | ubuntu | mint | pop ' ||
        { command -v apt-get >/dev/null 2>&1 && ! command -v dnf >/dev/null 2>&1 &&
          ! command -v pacman >/dev/null 2>&1; }; then
        run_root apt-get update
        run_root apt-get install -y build-essential linux-libc-dev
        optional_apt gzip
    elif printf '%s' "$family" | grep -Eq ' fedora | rhel | centos | rocky | alma | nobara ' ||
        { command -v dnf >/dev/null 2>&1; }; then
        run_root dnf install -y gcc make glibc-static kernel-headers
        optional_dnf gzip
    elif printf '%s' "$family" | grep -Eq ' suse | sles ' ||
        { command -v zypper >/dev/null 2>&1; }; then
        run_root zypper --non-interactive install --no-recommends gcc make glibc-devel-static linux-glibc-devel
        optional_zypper gzip
    elif printf '%s' "$family" | grep -Eq ' alpine ' ||
        { command -v apk >/dev/null 2>&1; }; then
        run_root apk add build-base linux-headers
        optional_apk gzip
    else
        echo "Do not know how to install packages on this system." >&2
        echo "Need a C compiler, make, and Linux kernel headers." >&2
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
elif command -v getconf >/dev/null 2>&1; then
    jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)
fi

cc_bin=$(compiler)
make -j"$jobs" CC="$cc_bin"

echo "Built ./fallbackmounter with $cc_bin"
if command -v file >/dev/null 2>&1; then
    file ./fallbackmounter
fi
echo "Rebuild on the target machine when the CPU architecture or C library differs."

if [ "$RUN_TEST" -eq 1 ]; then
    ./fallbackmounter --self-test
fi

if [ "$BUILD_DEB" -eq 1 ]; then
    ./packaging/debian/make-deb.sh --skip-build
fi
