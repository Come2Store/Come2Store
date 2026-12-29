# How it works

```mermaid
flowchart LR
  P[Panel in the browser] -- drops files --> S[server.py on the computer]
  S --> D[(data/)]
  A[Come2Store on the PS4] -- asks for the list every few seconds --> S
  A -- downloads a package in pieces --> S
  A -- hands it over to install --> I[PS4 installer]
  W[Come2Watch on the PS4] -- reads a movie in pieces --> S
  S -- close the hung one --> G[Come2Rescue on the PS4]
```

The most important thing: **the server never starts a conversation with our apps**. The PS4 asks, and the server answers with ordinary HTTP. That is why nothing has to be opened on the console. The background programs work the same way.

## Server (`server`)

No libraries to install. `server.py` answers the browser and the console, and the folder `parts` holds what stands behind the answers:

| File in `server/parts` | Job |
|---|---|
| `common.py` | folders, constants and small helpers |
| `packages.py`, `movies.py` | reading PKG files, movies and subtitles |
| `store.py` | the list of apps and movies, covers, the database for the console |
| `control.py` | the remote and Come2Rescue |
| `start.py` | Come2Start. The list of apps is in `server/start.json`. |
| `files.py`, `retro.py`, `listen.py` | Come2Files, Come2Retro, headphones |
| `github.py`, `qr.py` | downloads from the internet, the QR code |

The pages are in `server/panel`. Each has three files: `control.html` is the structure, `control.css` the look, `control.js` the code. `shared.css` and `shared.js` are common, `lang.js` is the Polish translation.

Four things worth reading first:

| What | Job |
|---|---|
| `read_pkg`, `parse_sfo` | take the title, number and icon out of a PKG file: reading bytes according to a format description |
| `Store` | the whole state: what is in `data/`, covers, descriptions, the console's address |
| `Handler.on_get`, `Handler.on_post` | the list of addresses. Everything you can ask the server is visible here. |
| `Handler.send_disk` | sends a file, also from the middle (`Range`). Resuming and seeking in a movie work thanks to it. |

Addresses the console uses:

| Address | What it returns |
|---|---|
| `/store.db` | the list of apps as an SQLite database (the original PS4-Store wanted it that way) |
| `/pkg/<file>` | a package |
| `/movies.txt` | movies, one per line, fields separated by a tab |
| `/film/<id>`, `/subs/<id>` | a movie, and subtitles converted to UTF-8 |
| `/update.txt`, `/update.pkg` | the newest version of Come2Store |
| `/files`, `/api/files`, `/api/jobs` | Come2Files: the page, the files, jobs in progress |
| `/retro`, `/api/retro` | Come2Retro |
| `/start`, `/api/start` | Come2Start: the page and its data |
| `/start.txt?l=pl` | the same for the PS4 screen, in lines with tabs |
| `/api/start/console` (POST) | the console says what it has and what it has finished; it gets folders to create and things to install |
| `/api/ps4/...` (POST) | the console: description of a task, progress, result, file |
| `/api/ps4/rescue` (POST) | Come2Rescue asks whether there is anything to do, and returns the result |
| `/api/log?n=name` (POST) | the console sends its logs |
| `/api/control/poll?app=watch` (POST) | the console says what it is doing and takes the commands from the phone |

**Do not change** `/update...` or the `X-Come2Store` header, because versions already installed on consoles would stop updating. `/wrzutnia...` are their names up to 1.40, and the server still understands them.

Security is simple: the server answers only the home network, and changes need the `X-Come2Store: 1` header, which a foreign page cannot send. There is no password, so everyone on your Wi-Fi can open the panel. Do not expose port 8787 to the internet.

## Come2Store (`apps/store/src`)

| File | Job |
|---|---|
| `main.c` | the loop: 60 times a second it reads the pad, calls `app_frame` and shows the picture |
| `app.c` | the loop of the interface: which screen gets the buttons and what to draw |
| `screen_home.c` | the main screen with the covers |
| `screen_app.c` | the page of one app |
| `screen_settings.c`, `screen_headphones.c` | the drawer under OPTIONS |
| `screen_start.c` | the screens of Come2Start |
| `ui.c`, `ui.h` | buttons, colors, text styles, and what the screens remember (`ui`, `wiz`) |
| `list.c` | tabs, sorting and search |
| `gfx.c` | drawing: rectangles, text, pictures |
| `boot.c`, `catalog.c` | start, settings, downloading and reading the list |
| `solo.c` | no computer: the built-in list and downloads from GitHub |
| `start.c` | Come2Start: the talk with the server. The screens are in `screen_start.c`, and `tasks.c` installs |
| `tasks.c` | downloading, installing, removing |
| `music.c` | the song in the menu: reads the MP3 file and hands the sound to the console piece by piece |
| `ears.c` | headphones: the talk with Come2Listen on the same console |
| `update.c` | self-update, copying Come2Rescue and Come2Listen, creating missing folders |
| `logs.c` | sending logs to the computer |
| `platform_ps4.c` | **everything that touches the console** |
| `platform_sdl.c` | the same for a window on a computer |

This split into `platform_...` is the most important idea in the code: the rest does not know what it runs on. That is why most changes can be seen on a computer, without a console.

The rule for threads: drawing never waits. The network and the disk work in their own threads and leave a result, which the loop picks up in the next frame.

## Come2Watch (`apps/watch/src`)

`app.c` is the list and the movie screen, and `video.c` is the player. `usb.c` looks for movies on USB drives and the PS4 disk, and `remote.c` hands the player pieces of the file: from the network or from the disk, the player sees no difference. Shared code (drawing, network, console) comes from the store.

Several threads work in `video.c`:

1. **reading** downloads the file and splits it into picture and sound packets,
2. **picture** decodes and converts colors to RGBA,
3. **sound** decodes into a half-second buffer,
4. **speaker** takes from that buffer and at the same time **sets the clock**,
5. **drawing** shows a frame when the clock reaches its time.

The sound is the clock, because the ear catches a gap, and the eye does not notice one dropped frame. The function `clock_now` is the heart of the synchronisation.

Seeking: the `serial` counter goes up by one. Everything made under the old number is thrown away, so the threads do not have to be stopped.

## Come2Control, the remote (`server/panel/control.html`, `Control` in the server, `apps/store/src/control.c`)

The phone does not connect to the console. It leaves a command on the server, and the console picks it up:

```mermaid
sequenceDiagram
  participant K as PS4
  participant S as server
  participant T as phone
  K->>S: Anything new? (state: movie, time)
  Note over S: waits up to 1.5 s
  T->>S: pause
  S-->>K: pause
  K->>S: Anything new? (state: paused)
  T->>S: How is it going?
  S-->>T: the movie stands at 12:40
```

The trick is that the server **does not answer right away** but holds the console's question. When you press a button, the answer leaves immediately. This is called *long polling*: it works without delay and without opening ports on the console.

Commands: `next`, `previous`, `shift 5` (subtitles by half a second), `delay 150` (headphones, milliseconds), `size` (of the subtitles), `pause`, `stop`, `seek -10`, `goto 754`, `audio`, `subs`, `volume 40`, `play <id>`, `open <TITLE_ID>`, `k X` (a button). The server lets through only those on the `ALLOWED` list. A new command is added in three places: `ALLOWED` in the server, `remote_command` in `watch/src/app.c` and a button in `control.html`.

The Headphones tab goes another way, through Come2Rescue. It is described below, at Come2Listen.

## Come2Files (`server/panel/files.html`, `Files` in the server, `apps/store/src/files.c`)

The same mailbox as in Come2Control, only with an answer:

1. You click a folder. The server saves the task and leaves its number in the mailbox: `file 3fa9`.
2. The console asks for details (`/api/ps4/task`), does its job and sends the result back (`/api/ps4/result`).
3. The server holds the browser's question all that time and now answers it.

Long things (copying, removing, sending) have the number `job 3fa9`, go in order and say every half a second how much is done (`/api/ps4/progress`). The answer "stop" interrupts the job.

**Security.** Paths are virtual: `/data/...` and `/usb0/...`. The real ones are made in one place, in `place()`. It rejects `..` and links that would lead somewhere else. The server checks the same earlier (`Files.place`), but the console does not take its word for it. That is on purpose: someone could send a task without using the page.

**Come2Retro** has no code of its own on the console. It is the `RETRO` list of folders in the server and the same file sending. A new console is one line in that list.

## Three things worth a look in the code

**Resuming a download** (`get_file` in `net.c`). The server gives every file an `ETag` mark made of its size and date. The console saves it next to the unfinished file. After a restart it asks: "give me the rest from byte X, but only if it is still the same file" (`Range` and `If-Range`). The same file: code 206 and the rest. Another one: code 200 and everything from the beginning. The last 16 MB are downloaded again, because after a sudden power cut the end of the file may not have been saved.

**Headphone delay** (`clock_now` in `video.c`). The sound is the movie's clock. Bluetooth adds a delay the console does not know about, so we subtract from the clock as much as you set. The picture and the subtitles follow it by themselves.

**QR code** (`qr_code` in the server). Eighty lines with no library: data, error correction, patterns, mask. The console gets only zeros and ones and draws squares.

## Come2Rescue, the guard (`apps/rescue`)

A few kilobytes of code with no libraries. GoldHEN loads it into memory. On command it looks for the running app and closes it (`kill`). It leaves system processes alone.

The guard calls the computer, not the other way round, because a PS4 can refuse connections from outside:

1. It sends `POST /api/ps4/rescue`. The server holds this question for up to 20 seconds (`Rescue.poll`).
2. You click "Close hung app". The server answers the waiting question right away with one letter: `L` (what is running) or `K` (close it).
3. The guard does its job and adds the result to the next question.

How does it know the computer's address? The file has an empty place after the characters `C2R-ADR=`. Come2Store writes the address there when it copies the file to `payloads` (`guard_fill` in `update.c`). Port 8798 still works; the store itself uses it to check whether the guard is alive.

## Come2Listen (`apps/listen`)

It takes the sound the PS4 is playing, encodes it and sends it through the console's Bluetooth to ordinary headphones. It was made from BTAudio4. `apps/listen/CHANGES-FROM-BTAUDIO4.md` says exactly what we changed.

The way of one "Connect" click:

1. The phone sends `{"what": "connect"}` to `/api/listen` (`Listen.order` in the server).
2. The server gives the guard the command `H` and an ordinary HTTP request: `POST /api/connect`.
3. The guard sends it to `127.0.0.1:8097`, that is to Come2Listen on the same console (`bridge` in `rescue.c`). Nobody can get there from the network.
4. The answer comes back the same way.

"Start Come2Listen" is the command `S`: the guard reads `/data/payloads/come2listen.bin` into memory and jumps to its start, the way BinLoader would (`start_listen`). That is why it does not have to be added to AutoRun.

Come2Store on the PS4 (OPTIONS > Headphones) does the same a shorter way: it connects to `127.0.0.1:8097` by itself, without the computer (`ears.c`).

## Come2Start, step by step

1. You choose what you want to do. The phone or the PS4 sends the server the short names of the apps (`key` in `start.json`).
2. The server downloads the packages from GitHub, one after another (`Start.work`), and saves in `data/start.json` what the PS4 has to install.
3. Come2Store sees that the list in the store has changed, loads it and asks `/api/start/console` what to do.
4. First it creates folders (`folders_make`), then it installs with the ordinary queue. After every thing it reports "finished" or "error".

Why does the to-do list lie on the server? Because it survives switching the PS4 off halfway. After switching it on, Come2Store asks again and finishes.

## Without a computer

`boot.c` asks the server at the saved address. When there is silence, it takes the list built into the app right away (`solo_catalog`) and looks for the server in the background. Such an app has the address `github:author/project`. Only when installing does `solo_find` ask GitHub for the newest package.

Why two ways of asking? GitHub's API allows 60 questions an hour from one address, and in a mobile network many people have the same address at once. When the API refuses, `solo_find` reads the ordinary release page.

The address of a file on GitHub works only for a while, so after a broken network `from_github` in `tasks.c` asks for a new one and goes on from the same place.

Every connection checks the certificate against `assets/cacert.pem`. The console has no list of its own, and libcurl must be told not to look for one (`CURLOPT_CAPATH` in `net.c`), otherwise everything stops with error 77.

**A new app on the list:** add it to `start.json` and raise `version` (version). In `works` (works) put only firmware on which someone has really run it. The test `test_start_rejects_bad_list` makes sure the list cannot point to a folder outside `/data`.
