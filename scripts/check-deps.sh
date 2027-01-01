#!/bin/sh
# Report the compiler, make, and Linux headers used to build FallbackMounter.
# Runtime needs the Linux kernel. The binary carries the readers.
set -eu

echo "Build tools"
cc_bin=""
if command -v gcc >/dev/null 2>&1; then
    cc_bin=gcc
    printf '  %-14s found\n' gcc
elif command -v cc >/dev/null 2>&1; then
    cc_bin=cc
    printf '  %-14s found\n' cc
else
    printf '  %-14s missing\n' gcc
fi
if command -v make >/dev/null 2>&1; then
    printf '  %-14s found\n' make
else
    printf '  %-14s missing\n' make
fi
if [ -n "$cc_bin" ] && printf '%s\n' '#include <linux/fuse.h>' '#include <linux/nbd.h>' \
    '#include <linux/dm-ioctl.h>' 'int main(void){return 0;}' \
    | "$cc_bin" -x c -fsyntax-only - >/dev/null 2>&1; then
    printf '  %-14s found\n' "linux headers"
else
    printf '  %-14s missing\n' "linux headers"
fi
if [ -n "$cc_bin" ]; then
    tmp=$(mktemp)
    if printf 'int main(void){return 0;}\n' | "$cc_bin" -static -x c - -o "$tmp" >/dev/null 2>&1; then
        printf '  %-14s found\n' "static libc"
    else
        printf '  %-14s missing (the binary is then linked to the local C library)\n' "static libc"
    fi
    rm -f "$tmp"
fi
if command -v gzip >/dev/null 2>&1; then
    printf '  %-14s found\n' gzip
else
    printf '  %-14s missing (the man page is installed uncompressed)\n' gzip
fi

echo "Kernel interfaces used at runtime"
for path in /dev/fuse /sys/block /sys/module; do
    if [ -e "$path" ]; then
        printf '  %-14s present\n' "$path"
    else
        printf '  %-14s created or loaded when mounting\n' "$path"
    fi
done
