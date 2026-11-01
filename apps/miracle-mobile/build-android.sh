#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds the Android package and signs it, ready to install.
#
#   apps/miracle-mobile/build-android.sh
#
# Expects Qt for Android (with the matching desktop Qt as host), the SDK, the
# NDK and a JDK 17 where the defaults below say, each overridable from the
# environment. The signing key's location and password are read from a
# properties file (storeFile=, alias=, password=) so the password is never on
# a command line.

set -euo pipefail

QT=${QT_ROOT:-$HOME/Qt/6.11.3}
SDK=${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}
NDK=${ANDROID_NDK_ROOT:-$SDK/ndk/27.2.12479018}
JDK=${JAVA_HOME_17:-$(ls -d "$HOME"/Android/jdk/jdk-17* 2>/dev/null | head -1)}
KEYS=${MIRACLE_ANDROID_KEYS:-$HOME/Android/miracleirc-release.properties}
ABIS=${MIRACLE_ANDROID_ABIS:-arm64-v8a}

SRC=$(cd "$(dirname "$0")/../.." && pwd)
BUILD=${BUILD_DIR:-$SRC/build-android}
export JAVA_HOME=$JDK

"$QT/android_arm64_v8a/bin/qt-cmake" -S "$SRC" -B "$BUILD" -G "Unix Makefiles" \
    -DCMAKE_BUILD_TYPE=Release \
    -DANDROID_SDK_ROOT="$SDK" -DANDROID_NDK_ROOT="$NDK" \
    -DQT_HOST_PATH="$QT/gcc_64" \
    -DQT_ANDROID_ABIS="$ABIS"
cmake --build "$BUILD" -j"$(nproc)" --target apk

UNSIGNED=$(find "$BUILD/apps/miracle-mobile/android-build/build/outputs/apk/release" \
               -name '*-unsigned.apk' | head -1)
VERSION=$(sed -n 's/.*kVersion = "\(.*\)";/\1/p' "$BUILD/libmiracle/include/miracle/version.h")
OUT="$BUILD/miracleirc-$VERSION.apk"
TOOLS=$(ls -d "$SDK"/build-tools/* | sort -V | tail -1)

"$TOOLS/zipalign" -f -p 4 "$UNSIGNED" "$OUT.aligned"

prop() { sed -n "s/^$1=//p" "$KEYS"; }
MIRACLE_KS_PASS=$(prop password) "$TOOLS/apksigner" sign \
    --ks "$(prop storeFile)" --ks-key-alias "$(prop alias)" \
    --ks-pass env:MIRACLE_KS_PASS --key-pass env:MIRACLE_KS_PASS \
    --out "$OUT" "$OUT.aligned"
rm -f "$OUT.aligned"
"$TOOLS/apksigner" verify "$OUT"
echo "$OUT"
