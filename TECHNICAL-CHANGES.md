# Technical changes

Newest on top. Add a line here with every version.

## Come2Store 1.46
- Order in the code, nothing changes for the user. `app.c` is divided into screens (`screen_*.c`, `ui.c`, `list.c`), `server.py` into `server/parts`, and every page into `.html`, `.css` and `.js`.
- One layout everywhere: `.clang-format` for C, `pyproject.toml` (black) for Python, `.prettierrc` for the pages.
- Every file says in its first lines whose it is.

## Come2Store 1.45
- Updates and the list for Come2Start come from https://github.com/Come2Store/Come2Store (`OUR_REPO` in `update.h`, `REPO` in `server.py`, `phone.sh`, `start.json`).

## Come2Store 1.44
- OPTIONS > Credits: whose work is inside (`draw_credits` in `app.c`).

## Come2Store 1.43
- The music is quieter (`LOUD` in `music.c`), and the button that mutes it is always in the bottom right corner (`music_hint` in `app.c`).

## Come2Store 1.42
- Stop works at once (`tasks.c`). Before a download from GitHub the console asks up to four questions, and they did not look at the Stop button, so it could take over a minute and the screen showed nothing. Now the screen changes right away, the questions stop too (`net_get_text_or_stop`, `net_follow`), and the thread ends in the background. The next download waits for it.
- Come2Start: Square stops the selected app while it installs, or tries it again.
- "Connecting" instead of "Downloading 0%" until the file really starts to come.
- Music in the menu (`music.c`): `/data/Come2Store/music.mp3` or `assets/music.mp3` from the package, decoded by minimp3. The touchpad or OPTIONS > Music turns it off. It goes quiet in the PS4 menu. The silence MP3 files have at both ends is left out, so the loop has no gap.
- Every file taken from another project says in its first line whose it is.

## Come2Store 1.41, Come2Watch 0.9, Come2Listen 1.2
- Everything in the repository is in English: files, folders, function names, the words the console and the server send each other, texts in the code. Polish is left only as a translation (`lang.c`, `lang.js`, the `pl` fields in `start.json`).
- The data folder is `data` with `movies`, `covers`, `logs` and `saves` inside. Movies on the PS4 disk go to `/data/movies`.
- The guard is now `/data/payloads/come2rescue.bin`. When the old file `come2ps4-straznik.bin` is there, it gets the same content, so an old AutoRun entry still works.
- The server window, the phone script and Come2Listen speak only English.
- The new Come2Store and the old server do not understand each other, so update the server first. The new server still gives the update to Come2Store 1.40 and older.
- `tools/check-lang.py` now looks for texts without a Polish translation.

## Come2Store 1.40
- Downloads from GitHub without a server: libcurl has `/etc/ssl/certs` built in as a second place for certificates. The PS4 has no such folder, so every connection stopped with error 77. `net.c` now switches that folder off (`CURLOPT_CAPATH`), and our own `cacert.pem` still checks GitHub.
- A failed HTTPS request now leaves its reason in the log.

## Come2Store 1.39, Come2Watch 0.8
- Come2Watch plays movies from a USB drive and from the folders `/data/movies` and `/data/movies` on the PS4, without a computer (`usb.c`). The rules for names, series and subtitles are the same as on the server. A new or unplugged drive shows up after a moment.
- Movies from the USB drive and from the computer are on one list. Progress stays even when the drive is unplugged.
- R3 in a movie: the picture fills the screen, with the edges cut off. Come2Watch remembers the choice.
- Without a computer Come2Start also suggests Come2Watch. It comes from our release on GitHub, so only once the repository is public. A release now has a separate file, `Come2Watch.pkg`.

## Come2Store 1.38
- Works without a computer and without a server (`solo.c`). The list from `server/start.json` is built into the app (`applist.py` makes `applist.h` from it), and packages go from GitHub straight to the PS4. A broken download continues from where it stopped.
- The list shows right away, and we look for the server in the background. When it is found, the ordinary list from the computer comes in.
- When the computer sleeps, its old list stays, and apps from Come2Start can be installed anyway.
- Internet connections check the certificate (`assets/cacert.pem`), so nobody on the way can swap a package.
- Without a computer Come2Store downloads its own new version from GitHub. Works once the repository is public.

## Come2Store 1.37, Come2Watch 0.72
- English is the default everywhere: PS4, pages, server window, phone script. Polish: OPTIONS > Language on the PS4, the PL button on the pages, the variable `COME2STORE_LANG=pl` for the server window.
- Come2Watch without a chosen language takes sound and subtitles in the console's language, not in English.
- Come2Start: an app tested on an older system gets the label "Works on 9.60, newer should too" and is selected right away (`Start.since` in `server.py`).

## Come2Store 1.36, Come2Watch 0.71
- Looking for the computer also checks the most common home networks, not only the console's own. A PS4 behind a second router or a hotspot has an address from another network and did not find the server in 1.35 (`net_find` in `net.c`).
- Covers are saved also while the store is copying Come2Rescue.
- Come2Start sees a newer version by its number, even when the old one was added after the new one came out.

## Come2Store 1.35
- Come2Start: "what do you want to do", suggestions, installing one after another. On the PS4: OPTIONS > Come2Start (`start.c`, screens in `app.c`), on the phone: `/start` (`start.html`). For new people it opens by itself, once.
- The list of apps is `server/start.json`. The server looks for a newer one on GitHub, so fixing the list needs no release. We write "Works on 9.60" only about what someone has checked.
- Folders in `/data` come from this list. They used to be fixed in `update.c`; they stay there only for the case when the computer sleeps.
- Newer versions of other people's apps: the server asks GitHub at most once every 6 hours (`Start.look` in `server.py`).
- A checkup of the console on the Come2Start page: Come2Rescue, folders, free space.
- Panel: Come2Start replaced "Ideas to start with".

## Come2Store 1.34, Come2Watch 0.7, Come2Listen 1.1
- Everything in Polish and in English: PS4 apps, pages, server window. Dictionaries: `lang.c` and `lang.js`; `tools/check-lang.py` shows what is missing.
- Come2Store and Come2Watch find the computer on the network by themselves, so nothing has to be typed after its address changes (`net_find` in `net.c`).
- Come2Watch picks sound and subtitles in the app's language.
- The server also runs on an Android phone, in Termux. The panel shows the line to paste, section "Without a computer" (`server/phone.sh`).
- `start.bat` says when Python is missing. README in English and Polish, a release with one click: `RELEASE.bat` (`tools/release.py`), with "what's new" from `CHANGELOG.md`.

## Come2Store 1.33
- Headphones straight from the PS4: OPTIONS > Headphones. Switching on, connecting, volume, sound on the TV too, looking for new ones. Works from the pad and without a computer (`ears.c`).
- Come2Rescue accepts the command "start Come2Listen" also from an app on the same console.

## Come2Store 1.32, Come2Listen 1.0
- Come2Store looks for a new version every 2 minutes and after coming back from the PS4 menu, not only at start.
- Come2Listen: our own program for Bluetooth headphones, made from BTAudio4. It sends nothing to the internet and listens only to commands from this console.
- Headphones in Come2Control finally work on a console that refuses connections: commands go through Come2Rescue. New: disconnecting after silence.
- Come2Rescue starts Come2Listen from the disk. No BinLoader and no second AutoRun entry needed.

## Come2Store 1.31
- Come2Control: a new view with a round dial, in portrait and in landscape. In landscape the buttons lie like on a pad. "Rotate" turns the screen on Android.
- Come2Rescue connects to the computer by itself, so it also works on a console that lets no connections in from outside. The new version starts after the PS4 is restarted with GoldHEN.
- Come2Files: on every refusal it tries again with system permissions, checks whether the file is really gone, and says when a USB drive is read-only. When a job waits because the PS4 menu is open, the page says so. Log: `data/logs/Come2Files.log`.

## Come2Store 1.30
- Come2Files sees files on a real PS4. In 1.28 folders looked empty.
- When the PS4 does not allow writing in the app's folder, the data goes to `/data/Come2Store`.
- Logs and the new version no longer wait for the list to load.

## Come2Store 1.29
- When there is no network at start, the store keeps looking for a new version and downloads it by itself once the network is back.

## Come2Store 1.28, Come2Watch 0.6
- Come2Store: an interrupted download continues from where it stopped, also after the console was switched off. It says right away when a game will not fit. Free space and a QR code for the remote in OPTIONS. R3 changes the order.
- Come2Watch: series, the next episode after 12 seconds, "Still watching?" after three, a "watched" mark, shifting and sizing subtitles, headphone delay, volume up to 200%.
- Come2Control: "Continue watching", series, episodes, subtitle and headphone settings, closing a hung app.
- Come2Files: selecting many, moving, preview, search, order, free space, whole folders both ways (ZIP).
- Come2Retro: a copy of saves from Dolphin and RetroArch.

## Come2Store 1.27, Come2Watch 0.5
- Come2Files (`/files`): files on the PS4 and USB drives from a phone or a computer.
- Come2Retro (`/retro`): games from `data/retro` go to Dolphin and RetroArch.
- The PS4 does not fall asleep while Come2Store downloads or copies something, or while a movie plays. The computer does not fall asleep while sending.
- Shared look of the pages in `shared.css` and `shared.js`.

## Come2Store 1.26
- A new name: Come2PS4 is now Come2Store. It is the same app and installs over the old one.
- The settings show whether Come2Rescue is running in the background. The logs include GoldHEN settings: AutoRun and the servers.

## Come2PS4 1.25, Come2Watch 0.4
- Shared names: the remote is Come2Control, the guard is Come2Rescue.
- Come2Control, the remote on the phone: `/control`. Movies, buttons, headphones through BTAudio4, launching apps.
- Movie volume.

## Repository
- One permanent folder. Code and data apart, building with one command, server tests.

## Come2PS4 1.24
- Creates the folder for OrbisWeb. `AUTOSTART.bat`.

## Come2PS4 1.23, Come2Watch 0.3 (27 December 2026)
- The guard goes to LaunchPad. Folders for Playtube and Dolphin.
- Movies through FFmpeg instead of the system player: MKV, AVI, H.265, subtitles, sound tracks.

## Come2PS4 1.22, Come2Watch 0.2
- New names (before: Wrzutnia and Kino).
