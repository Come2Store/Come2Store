#!/bin/sh
# Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3.
# FFmpeg 7.1.1 (LGPL) for the PS4 and for the preview on a computer. Settings after OrbisMozi (goph-R, MIT).
#   build-ffmpeg.sh <ffmpeg source> <PS4Toolchain> <where> [ps4|pc]
set -eu
SRC=$1 TC=$2 OUT=$3 CO=${4:-ps4}
C="--disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect
--disable-avdevice --disable-avfilter --disable-postproc --disable-debug --disable-iconv
--enable-static --disable-shared --enable-pthreads
--enable-demuxer=matroska,mov,avi,mpegts,mpegps,flv,asf,ogg,m4v,h264,hevc,mpegvideo,srt
--enable-decoder=h264,hevc,mpeg4,mpeg2video,mpeg1video,msmpeg4v2,msmpeg4v3,vp8,vp9,vc1,wmv3,mjpeg
--enable-decoder=aac,aac_latm,ac3,eac3,mp3,mp2,dca,truehd,flac,vorbis,opus,wmav2,pcm_s16le,pcm_s24le
--enable-decoder=subrip,srt,ass,ssa,mov_text,webvtt,text
--enable-parser=h264,hevc,mpeg4video,mpegvideo,aac,aac_latm,ac3,mpegaudio,vp8,vp9,dca,flac,opus,vorbis,vc1,mjpeg"
mkdir -p "$OUT/$CO-build"; cd "$OUT/$CO-build"
if [ "$CO" = ps4 ]; then
  CF="--target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -march=btver2 -isysroot $TC -isystem $TC/include"
  LF="--target=x86_64-pc-freebsd12-elf -nostdlib --ld-path=$(command -v ld.lld-15) -pie -Wl,-m,elf_x86_64 -Wl,--script,$TC/link.x -Wl,--eh-frame-hdr -L$TC/lib $TC/lib/crt1.o"
  "$SRC/configure" --prefix="$OUT/ps4" --enable-cross-compile --arch=x86_64 --target-os=freebsd --cc=clang --cxx=clang++ \
    --ar=llvm-ar --ranlib=true --nm=nm --strip=true --x86asmexe=nasm --pkg-config=false \
    --extra-cflags="$CF" --extra-ldflags="$LF" --extra-libs="-lc -lkernel" $C
  sed -i 's/^#define HAVE_SYSCTL 1/#define HAVE_SYSCTL 0/' config.h
else
  "$SRC/configure" --prefix="$OUT/pc" --cc=clang --x86asmexe=nasm --pkg-config=false $C
fi
make -j"$(nproc)" >make.log 2>&1 || { tail -30 make.log; exit 1; }
make install >/dev/null
