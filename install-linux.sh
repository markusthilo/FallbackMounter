#!/bin/sh
# Install FallbackMounter on a Linux host.
# The binary goes in $PREFIX/bin, the man page in $PREFIX/share/man,
# and the PRONOM signature file in $PREFIX/share/fallbackmounter.
set -eu

cd "$(dirname "$0")"

PREFIX="${PREFIX:-/usr}"
DESTDIR="${DESTDIR:-}"
ROOT="${DESTDIR}${PREFIX}"
BIN="$ROOT/bin"
MAN1="$ROOT/share/man/man1"
SHARE="$ROOT/share/fallbackmounter"

if [ ! -x ./fallbackmounter ]; then
	echo "Missing ./fallbackmounter — run ./make-bin.sh first" >&2
	exit 1
fi
if [ ! -f share/pronom-binary-signature.xml ]; then
	echo "Missing share/pronom-binary-signature.xml — run ./make-bin.sh --pronom" >&2
	exit 1
fi
for need in man/fallbackmounter.1 share/PRONOM-NOTICE LICENSE DISCLAIMER; do
	if [ ! -f "$need" ]; then
		echo "Missing ./$need" >&2
		exit 1
	fi
done

install -d "$BIN" "$MAN1" "$SHARE"
install -m 755 fallbackmounter "$BIN/fallbackmounter"
install -m 644 man/fallbackmounter.1 "$MAN1/fallbackmounter.1"
if command -v gzip >/dev/null 2>&1; then
	gzip -9nf "$MAN1/fallbackmounter.1" || gzip -9f "$MAN1/fallbackmounter.1"
else
	echo "gzip not found; installed uncompressed man page"
fi
install -m 644 share/pronom-binary-signature.xml "$SHARE/pronom-binary-signature.xml"
install -m 644 share/PRONOM-NOTICE "$SHARE/PRONOM-NOTICE"
install -m 644 LICENSE "$SHARE/LICENSE"
install -m 644 DISCLAIMER "$SHARE/DISCLAIMER"

echo "Installed FallbackMounter to ${PREFIX}"
echo "  command: fallbackmounter"
echo "  man:     man fallbackmounter"
echo "  share:   ${PREFIX}/share/fallbackmounter"
