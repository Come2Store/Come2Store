#!/bin/sh
# Builds ../../server/listen.bin (Linux, clang and lld)
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
F="--target=x86_64-pc-freebsd12-elf -O2 -fPIE -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone -fno-asynchronous-unwind-tables -Wall -Wextra -Werror"
${CLANG:-clang} $F -c start.c -o "$T"/start.o
${CLANG:-clang} $F -c listen.c -o "$T"/listen.o
# the part that briefly runs in the kernel must not use SSE registers
${CLANG:-clang} $F -mgeneral-regs-only -D_start=bta_apply_patch -c kernel/bt_accept_patch.c -o "$T"/bt_accept_patch.o
for n in kresolve bt_devices; do ${CLANG:-clang} $F -mgeneral-regs-only -c kernel/$n.c -o "$T"/$n.o; done
${LLD:-ld.lld-15} --oformat=binary -T listen.ld "$T"/start.o "$T"/listen.o "$T"/bt_accept_patch.o "$T"/kresolve.o "$T"/bt_devices.o -o ../../server/listen.bin
