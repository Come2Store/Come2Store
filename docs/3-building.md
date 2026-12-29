# Building the PS4 apps

The compiler for the PS4 runs on Linux. On Windows, WSL is enough: Linux inside Windows.

## Once

1. PowerShell as administrator: `wsl --install -d Ubuntu-24.04`, then restart and create an account.
2. In the Ubuntu window:

```
sudo apt update && sudo apt install -y clang lld-15 llvm make python3 binutils xz-utils
```

3. Check that the file `tools/local/tools-ps4.tar.xz` is there. It is not on GitHub, so keep a copy. The end of this page says what it is made of.

## Every time

Click `BUILD.bat`, or in Ubuntu:

```
bash tools/build.sh             both apps
bash tools/build.sh watch        only Come2Watch
bash tools/build.sh background         Come2Rescue and Come2Listen, then Come2Store, because it carries them inside
SERVER=http://192.168.0.5:8787 bash tools/build.sh     another address of the computer
```

Finished packages land in `data/`, where the server takes them from.

## Preview without a console

```
bash tools/preview.sh store
bash tools/preview.sh watch http://192.168.1.20:8787
```

A window opens with the same app. Keys: arrows, Enter = X, Esc = circle, S = square, T = triangle, Q and E = L1 and R1, Tab = OPTIONS, F12 = screenshot. The preview cannot install or launch games.

## What happens inside

```mermaid
flowchart LR
  C[.c files] -- clang --> O[.o files] -- ld.lld-15 --> E[store.elf] -- create-fself --> B[eboot.bin] -- PkgTool --> K[.pkg package]
```

- `clang` turns C into processor code, only with the setting "target: the PS4 system" (`--target`).
- `create-fself` wraps the program the way the console wants it. The PS4 checks the signature, and GoldHEN skips that check.
- `PkgTool` makes a package with the program, the icon and `param.sfo` (name, number, version).

## What not to change

- **`ld.lld-15`, not a newer one.** With version 18 the package builds, but the console shows error CE-41839-5. The Makefile checks this after every build.
- **`TITLE_ID` and `CONTENT_ID`.** By these the PS4 knows it is a new version of the same app. After a change it would see two different ones.
- **Compiling shaders on the console.** The PS4 has no compiler. Use the ready ones from `apps/store/include/shaders`.

## Where the tools come from

`tools-ps4.tar.xz` is the OpenOrbis PS4 Toolchain in the LightningMods v0.50001 release (GPLv3), with the zlib, PolarSSL and curl libraries from [oosdk_libraries](https://github.com/bucanero/oosdk_libraries), and FFmpeg 7.1.1 (LGPL), built with `tools/build-ffmpeg.sh`.
