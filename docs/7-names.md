# Names

The rule: **Come2 + one simple English word** that says what you do there. Like come2play: "come to play".

| Name | What it is | Where it runs | In the code | State |
|---|---|---|---|---|
| **Come2Store** | the store and the name of the whole project, Come2PS4 up to 1.25 | PS4, panel on the computer | `apps/store`, `server` | works |
| **Come2Start** | picks and installs apps for what you want to do | PS4 (OPTIONS) and the page `/start` | `server/start.json`, `Start` in the server, `start.c` | to be tested on the console |
| **Come2Watch** | movies | PS4 | `apps/watch` | works |
| **Come2Control** | the remote | page on the phone, `/control` | `server/panel/control.html`, `control.c` | works |
| **Come2Rescue** | closes a hung app | in the background on the PS4 | `apps/rescue` | works |
| **Come2Files** | file manager | page `/files` | `server/panel/files.html`, `files.c` | works |
| **Come2Retro** | old consoles | page `/retro` | `server/panel/retro.html`, `Retro` in the server | to be tested on the console |
| **Come2Listen** | Bluetooth headphones, later music from the PC too | in the background on the PS4, controlled from Come2Control | `apps/listen` | works |

## A separate name is not always a separate app

On the PS4 you install only Come2Store and Come2Watch. The rest are pages and tabs.

**Why not one big app?** The PS4 lets one run at a time. Come2Watch carries FFmpeg and keeps a lot of picture in memory. When it crashes on a strange movie, the store still works and can bring a fix.

**Why not one for everything?** Every app is a separate installation, a separate update and a separate place for bugs. Switching closes the previous one, so files would not be copied in the background of the store. And choosing files on a phone is more comfortable than with a pad anyway.

**When to make a new PS4 app?** When it needs the whole screen and its own engine. If not, make a page and a piece of code in Come2Store.

## What not to change

Nobody sees these names, and installed versions depend on them:

- `TITLE_ID` and `CONTENT_ID`: for the PS4 another identifier is a completely new app next to the old one
- `/data/payloads/come2rescue.bin`: this file is written in AutoRun
- the addresses `/api/...`, `/update.txt`, `/update.pkg` and the `X-Come2Store` header

The old address `/control` works too.
