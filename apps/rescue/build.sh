#!/bin/sh
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
# Builds ../../server/rescue.bin (Linux, clang and lld)
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
${CLANG:-clang} --target=x86_64-pc-freebsd9 -std=c11 -Os -Wall -Werror -ffreestanding -fno-builtin -fno-stack-protector -fPIE -mno-red-zone -mno-sse3 -mno-avx -fno-jump-tables -c rescue.c -o "$T"/rescue.o
${LLD:-ld.lld-15} -static -nostdlib -T rescue.ld "$T"/rescue.o -o "$T"/rescue.elf
llvm-objcopy -O binary "$T"/rescue.elf ../../server/rescue.bin 2>/dev/null || objcopy -O binary "$T"/rescue.elf ../../server/rescue.bin
