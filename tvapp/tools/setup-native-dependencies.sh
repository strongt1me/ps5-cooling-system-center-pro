#!/usr/bin/env bash
# ps5-native-app-boilerplate - Linux/WSL native dependency bootstrapper.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Fetches the public PS5 payload SDK and static zlib into the ignored cache.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cache="$root/.deps/native"
sdk="$cache/ps5-payload-sdk"
zlib_directory="$cache/zlib"
zlib_root="$zlib_directory/root"
zlib_version="1.4"
zlib_source="$zlib_directory/zlib-$zlib_version"
zlib_archive="$zlib_directory/zlib-$zlib_version.tar.gz"
zlib_stamp="$zlib_root/.source-version"
# ps5cc: v0.52 like the rest of the project (EchoStretch's fork: v0.50 plus firmware 14.23 and 14.40); was v0.42 in the kit (8cfbc7cd...), v0.45 until 20.11.2026, v0.50 until 23.12.2026.
sdk_url="https://github.com/EchoStretch/sdk/releases/download/v0.52/ps5-payload-sdk.zip"
sdk_hash="a34ae58be4eba89114845d43d833dc03357615b9aeeb7453b9c82d99b77f0873"
sdk_stamp="$sdk/.pinned-sha256"
zlib_urls=(
    "https://github.com/madler/zlib/releases/download/v$zlib_version/zlib-$zlib_version.tar.gz"
    "https://zlib.net/fossils/zlib-$zlib_version.tar.gz"
)
zlib_hash="02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584"
skip_sdk=false

if [[ ${1:-} == "--skip-sdk" ]]; then
    skip_sdk=true
elif [[ $# -ne 0 ]]; then
    echo "usage: tools/setup-native-dependencies.sh [--skip-sdk]" >&2
    exit 2
fi

for command in wget unzip sha256sum tar make; do
    command -v "$command" >/dev/null || {
        echo "missing required command: $command" >&2
        exit 2
    }
done
compiler=$(command -v clang-18 || command -v clang || true)
archiver=$(command -v llvm-ar-18 || command -v llvm-ar || command -v ar || true)
ranlib=$(command -v llvm-ranlib-18 || command -v llvm-ranlib || command -v ranlib || true)
[[ -n $compiler && -n $archiver && -n $ranlib ]] || {
    echo "clang, an archive tool, and ranlib are required to build zlib" >&2
    exit 2
}

mkdir -p "$cache"
# ps5cc: a cached SDK of another pinned version is replaced, not reused.
if ! $skip_sdk && [[ ! -x "$sdk/bin/prospero-lld" || ! -f $sdk_stamp || $(<"$sdk_stamp") != "$sdk_hash" ]]; then
    archive="$cache/ps5-payload-sdk.zip"
    temporary="$archive.download"
    wget -q "$sdk_url" -O "$temporary"
    printf '%s  %s\n' "$sdk_hash" "$temporary" | sha256sum --check --strict
    mv "$temporary" "$archive"
    rm -rf -- "$sdk"
    unzip -q -o "$archive" -d "$cache"
    printf '%s\n' "$sdk_hash" >"$sdk_stamp"
fi
if ! $skip_sdk && [[ ! -x "$sdk/bin/prospero-lld" || ! -d "$sdk/target/include" ]]; then
    echo "the pinned PS5 payload SDK is incomplete" >&2
    exit 2
fi

zlib_library=$(find "$zlib_root" -type f -name libz.a -print -quit 2>/dev/null || true)
if [[ -z $zlib_library || ! -f $zlib_root/usr/include/zlib.h ||
    ! -f $zlib_stamp || $(<"$zlib_stamp") != "$zlib_version" ]]; then
    echo "==> [deps] Building pinned zlib $zlib_version from source" >&2
    mkdir -p "$zlib_directory"
    if [[ -f $zlib_archive ]] &&
        ! printf '%s  %s\n' "$zlib_hash" "$zlib_archive" |
            sha256sum --check --strict >/dev/null 2>&1; then
        rm -f -- "$zlib_archive"
    fi
    # Two official sources of the same archive: a mirror that answers with
    # something else (a block page, a truncated file) is skipped, not trusted.
    for url in "${zlib_urls[@]}"; do
        [[ ! -f $zlib_archive ]] || break
        if wget -q "$url" -O "$zlib_archive.download" &&
            printf '%s  %s\n' "$zlib_hash" "$zlib_archive.download" |
            sha256sum --check --strict >/dev/null 2>&1; then
            mv "$zlib_archive.download" "$zlib_archive"
        else
            echo "==> [deps] $url did not deliver the pinned archive" >&2
            rm -f -- "$zlib_archive.download"
        fi
    done
    [[ -f $zlib_archive ]] || {
        echo "zlib $zlib_version could not be downloaded" >&2
        exit 2
    }
    printf '%s  %s\n' "$zlib_hash" "$zlib_archive" | sha256sum --check --strict >/dev/null
    rm -rf -- "$zlib_source" "$zlib_root"
    # ps5cc: zlib's configure and Makefile break on a path with spaces (DESTDIR is used unquoted),
    # so it is built and installed in a temporary folder without any and copied into the cache.
    work=$(mktemp -d)
    trap 'rm -rf -- "$work"' EXIT
    tar -xzf "$zlib_archive" -C "$work"
    mkdir -p "$zlib_root"
    jobs=${BUILD_JOBS:-$(nproc 2>/dev/null || printf '2')}
    (
        cd "$work/zlib-$zlib_version"
        CC="$compiler" AR="$archiver" RANLIB="$ranlib" ./configure --static --prefix=/usr
        make -j "$jobs" CC="$compiler" AR="$archiver" RANLIB="$ranlib"
        make DESTDIR="$work/root" install
    ) >"$zlib_directory/build.log"
    cp -a "$work/root/." "$zlib_root/"
    mv "$work/zlib-$zlib_version" "$zlib_source"
    printf '%s\n' "$zlib_version" >"$zlib_stamp"
    zlib_library=$(find "$zlib_root" -type f -name libz.a -print -quit 2>/dev/null || true)
fi
if [[ -z $zlib_library ]]; then
    echo "the pinned native zlib archive was not found after compilation" >&2
    exit 2
fi

printf 'SDK_ROOT=%s\nZLIB_INCLUDE=%s\nZLIB_ARCHIVE=%s\n' \
    "$sdk" "$zlib_root/usr/include" "$zlib_library"
