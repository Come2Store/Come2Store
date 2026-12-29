# Come2Store

A store and a movie player for jailbroken PS4 consoles plus a server in Python. Description: README.md, docs/1-how-it-works.md.

## Rules for AI

- **One folder.** Change files here. Do not make "replacement" packages or new folders with versions.
- **Everything in the repository is in English**: comments, logs, documentation, commit messages, releases. Polish is only a translation that people can switch on.
- Talk to the owner in Polish, briefly, in concrete steps.
- The owner wants to understand and maintain this himself: with every change say in which file it is and why it is done this way.
- Do not solve the exercises from `docs/5-exercises.md` until he asks directly. Help step by step: a question, pointing to a function, a skeleton, and only then the solution.
- No `commit` or `push` without being asked. `data/` holds his games and movies: delete nothing there.
- Before recommending someone else's PS4 app, check which firmware it was tested on. His console: PS4 Pro 9.60. When 9.60 is not on the list, say so.
- Call things that were not tested on the console untested.

## Names

Parts the user sees are called Come2 + an English word. List: `docs/7-names.md`. Do not introduce a new name without adding it there. Files and folders are named after them (`store`, `watch`, `control`, `rescue`, `listen`).

## Commands

- server tests: `python3 -m unittest discover -s server/tests`
- building: `bash tools/build.sh [store|watch|background]`, preview: `bash tools/preview.sh store|watch`
- translations: `python3 tools/check-lang.py`, release files: `python3 tools/release.py --package`, description: `--desc`. The owner releases with `RELEASE.bat`.
- New version: `TECHNICAL-CHANGES.md` (details) and `CHANGELOG.md` (for people). Without them the release fails.

- layout of the code: `clang-format -i <file.c>`, `black server tools`, `prettier --write server/panel/<file>` (not `lang.js`; not files taken from other projects)

## Two languages

The user sees English by default and can switch to Polish. The code is written in English, and the Polish translation is in `apps/store/src/lang.c` (PS4) or `server/panel/lang.js` (pages and server messages). `gfx_text` translates by itself, but patterns for `snprintf` must go through `tr("...")`. Names of files, games and movies on the pages get `translate:false`.

## Traps

- The OpenOrbis C library has stubs that always return error 78: `lstat`, `readlink`, `fstatat`, `fchown`. The preview on a computer does not show it. Use `plat_lstat`, and check new functions in `store.elf` (objdump).
- libcurl on the console has `/etc/ssl/certs` built in, and the PS4 has no such folder. Every HTTPS connection needs `CURLOPT_CAPATH` set to NULL (`net.c`), otherwise error 77.
- Only `files.c` touches files on the console, through `place()`. Do not add places other than `/data` and USB drives, or a way around `place()`.
- Link only with `ld.lld-15`. A newer one gives CE-41839-5.
- `TITLE_ID`, `CONTENT_ID`, `X-Come2Store`, `/update.txt`, `/update.pkg`, `come2rescue.bin` stay: installed versions depend on them.
- The Come2Store version is in two places: the Makefile and `include/update.h`.
- There is no shader compiler on the console. Do not connect to port 9090 just to try.
- The server must work on Python 3.8 and without libraries from pip.
