#!/usr/bin/env bash
# The kernel of the small PC with its init in it: build.sh OUT. Needs a Linux with gcc-riscv64-linux-gnu, make, flex, bison, bc and rsync. OUT gets `kernel`
# and, for the release, sources/ with all that the kernel is made of (GPL-2.0). WORK=folder keeps what was unpacked and built.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); mkdir -p "$1"; out=$(cd "$1" && pwd); work=${WORK:-$(mktemp -d)}; mkdir -p "$work"; work=$(cd "$work" && pwd)
version=6.18.36 sum=fbab86c9f471c81075b280cca30bd85d790c060063a1245859b6344b07c9c44e
export ARCH=riscv CROSS_COMPILE=riscv64-linux-gnu- KBUILD_BUILD_TIMESTAMP='Thu Jan  1 00:00:00 UTC 2026' KBUILD_BUILD_USER=modelkaizo KBUILD_BUILD_HOST=modelkaizo SOURCE_DATE_EPOCH=1767225600
tar=$work/linux-$version.tar.xz; echo "$sum  $tar" | sha256sum -c --status 2> /dev/null || curl -fsSL --retry 5 -o "$tar" "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-$version.tar.xz"
echo "$sum  $tar" | sha256sum -c --quiet; [ -d "$work/linux-$version" ] || tar -xf "$tar" -C "$work"
cd "$work/linux-$version"
# The init uses the small C library that comes with the kernel (LGPL-2.1 or MIT), not that of the system
make -s headers_install INSTALL_HDR_PATH="$work/headers" > /dev/null
${CROSS_COMPILE}gcc -Os -static -nostdlib -nostdinc -isystem "$(${CROSS_COMPILE}gcc -print-file-name=include)" -ffreestanding -fno-stack-protector -fno-asynchronous-unwind-tables -Wall -Wextra -include tools/include/nolibc/nolibc.h -I"$work/headers/include" "$here/guest.c" -o "$work/init" -lgcc
${CROSS_COMPILE}strip "$work/init"
printf 'dir /dev 755 0 0\nnod /dev/console 600 0 0 c 5 1\nfile /init %s 755 0 0\n' "$work/init" > "$work/initramfs"
make -s tinyconfig; { cat "$here/kernel.config"; echo "CONFIG_INITRAMFS_SOURCE=\"$work/initramfs\""; } > "$work/more.config"
scripts/kconfig/merge_config.sh -m .config "$work/more.config" > /dev/null; make -s olddefconfig
while read -r line; do case $line in *=y) grep -qx "$line" .config;; "# CONFIG_"*) ! grep -q "^${line:2:-11}=" .config;; esac || { echo "the kernel does not take: $line" >&2; exit 1; }; done < "$here/kernel.config"
make -s -j"$(nproc)" Image; cp arch/riscv/boot/Image "$out/kernel"
mkdir -p "$out/sources"; cp "$tar" "$here/kernel.config" "$here/build.sh" "$here/guest.c" .config "$out/sources/"; mv "$out/sources/.config" "$out/sources/config"
