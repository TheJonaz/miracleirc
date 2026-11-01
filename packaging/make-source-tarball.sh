#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Packs the committed tree at HEAD into a source tarball, for the systems
# that build MiracleIRC themselves rather than take the .deb — FreeBSD's
# packaging/freebsd/install.sh fetches it from the CDN.
#
#   packaging/make-source-tarball.sh [outdir]
#
# Writes miracleirc-<version>.tar.gz and miracleirc.latest (file name and
# SHA-256, one line) to outdir, build-release/ by default. A tarball has no
# .git to read the version from, so the build id and date go in as
# source-stamp.cmake.

set -euo pipefail

SRC=$(cd "$(dirname "$0")/.." && pwd)
OUT=$(mkdir -p "${1:-$SRC/build-release}" && cd "${1:-$SRC/build-release}" && pwd)
cd "$SRC"

if ! git diff --quiet HEAD -- . ':!web/screenshot-*'; then
    echo "uncommitted changes: the tarball would not be what was built" >&2
    exit 1
fi

VERSION=$(sed -n 's/^ *VERSION \([0-9.]*\)$/\1/p' CMakeLists.txt | head -1)
PRERELEASE=$(sed -n 's/^set(MIRACLE_VERSION_PRERELEASE "\(.*\)"$/\1/p' CMakeLists.txt)
BUILD_ID=$(git describe --always --tags --abbrev=8)
BUILD_DATE=$(TZ=UTC git show -s --format=%cd --date=format-local:%Y%m%d%H%M%S HEAD)
FULL=$VERSION${PRERELEASE:+-$PRERELEASE.$BUILD_DATE}
NAME=miracleirc-$FULL

STAMP=$(mktemp -d)
trap 'rm -rf "$STAMP"' EXIT
cat >"$STAMP/source-stamp.cmake" <<EOF
# Written by packaging/make-source-tarball.sh: the values CMake reads from
# git, which a tarball does not have.
set(MIRACLE_BUILD_ID "$BUILD_ID")
set(MIRACLE_BUILD_DATE "$BUILD_DATE")
EOF

# The phone app and the homepage are not built from here; leave them out.
git archive --format=tar.gz --prefix="$NAME/" \
    --add-file="$STAMP/source-stamp.cmake" \
    -o "$OUT/$NAME.tar.gz" HEAD -- . ':!apps/miracle-mobile' ':!web'

SUM=$(sha256sum "$OUT/$NAME.tar.gz" | cut -d' ' -f1)
echo "$NAME.tar.gz $SUM" >"$OUT/miracleirc.latest"
echo "$OUT/$NAME.tar.gz"
