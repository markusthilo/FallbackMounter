#!/bin/sh
# Report the compiler used to build FallbackMounter.
# Runtime needs the Linux kernel. The binary carries the readers.
set -eu

echo "Build tools"
if command -v gcc >/dev/null 2>&1; then
    printf '  %-14s found\n' gcc
else
    printf '  %-14s missing\n' gcc
fi
if command -v make >/dev/null 2>&1; then
    printf '  %-14s found\n' make
else
    printf '  %-14s missing\n' make
fi
if printf 'int main(void){return 0;}\n' | gcc -static -x c - -o /dev/null >/dev/null 2>&1; then
    printf '  %-14s found\n' "static libc"
else
    printf '  %-14s missing (the binary is then linked to the local C library)\n' "static libc"
fi

echo "Kernel interfaces used at runtime"
for path in /dev/fuse /sys/block /sys/module; do
    if [ -e "$path" ]; then
        printf '  %-14s present\n' "$path"
    else
        printf '  %-14s created or loaded when mounting\n' "$path"
    fi
done
