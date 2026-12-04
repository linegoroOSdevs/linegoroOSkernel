#!/bin/sh
set -eu

if [ "$#" -gt 3 ]; then
    printf 'Usage: %s [project-root [bash-archive [version]]]\n' "$0" >&2
    exit 2
fi

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
project_root=${1:-$(CDPATH= cd -- "$script_dir/.." && pwd)}
version=${3:-5.3}
archive=${2:-"$project_root/build/bash-$version.tar.gz"}
output="$project_root/build/user/bash.elf"

for tool in bison curl make musl-gcc strip tar; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        printf 'Missing required tool: %s\n' "$tool" >&2
        exit 1
    fi
done

if [ ! -f "$project_root/kernel/user/linker.ld" ]; then
    printf 'Missing linker script: %s/kernel/user/linker.ld\n' "$project_root" >&2
    exit 1
fi

if [ ! -f "$archive" ]; then
    if [ "$#" -ge 2 ]; then
        printf 'Bash source archive not found: %s\n' "$archive" >&2
        exit 1
    fi
    mkdir -p "$(dirname "$archive")"
    printf 'Downloading Bash %s source to %s\n' "$version" "$archive"
    if ! curl -fL --retry 3 \
        "https://ftp.gnu.org/gnu/bash/bash-$version.tar.gz" \
        -o "$archive.tmp"; then
        rm -f -- "$archive.tmp"
        exit 1
    fi
    mv "$archive.tmp" "$archive"
fi

build_dir=$(mktemp -d "/tmp/linegoro-bash.XXXXXX")
trap 'rm -rf -- "$build_dir"' EXIT

tar -xzf "$archive" -C "$build_dir"
source_dir="$build_dir/bash-$version"
cp "$project_root/kernel/user/linker.ld" "$build_dir/user-linker.ld"

cd "$source_dir"
./configure \
    --host=x86_64-linux-musl \
    --prefix=/usr \
    --enable-static-link \
    --disable-readline \
    --disable-nls \
    --disable-threads \
    --without-bash-malloc \
    LDFLAGS="-Wl,-T,$build_dir/user-linker.ld"
make -j2 CFLAGS='-g -O2 -fcommon'
strip --strip-unneeded bash

mkdir -p "$(dirname "$output")"
cp bash "$output"
