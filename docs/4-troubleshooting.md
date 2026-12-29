# When something does not work

## Start with the log

The apps send their logs to the computer, to `data/logs/`. They are also in the panel, in the "Console" section.

| File | What is in it |
|---|---|
| `Come2Store-store.log` | the last run of the store |
| `Come2Store-store.prev.log` | the one before |
| `Come2Store-crash.txt` | appears when the app crashes |
| `Come2Watch-now.log`, `Come2Watch-previous.log` | the same for movies (now, previous) |

If an app hung, start Come2Store afterwards: it sends the logs then.

Read from the bottom. The question is always: **what was the last line, and what should have come after it?** Find that text in the code and see what is next.

A healthy movie looks like this: 25 frames per second, none late, "gaps 0".

```
[film] 9.3 s, frames 233 (25.0/s), late 0, colors 3.2 ms, upload 2.1 ms, queued 48+3, sound 500 ms, gaps 0, network 13 MB 4 MB/s
```

- a short queue and few MB/s: the network is too slow,
- a full queue and many late frames: the processor cannot keep up with decoding,
- gaps in the sound: the buffer runs empty, look higher for what slowed down.

## Common problems

| Symptom | What to check |
|---|---|
| "Can't see the computer" | Is the server window open? Is the address the same? Does the firewall let Python through? |
| The computer's address has changed | Type the new one in Come2Store (OPTIONS). For good: reserve the address in the router. |
| "Port 8787 is in use" | A second server window is running, e.g. from autostart. |
| "PS4 can't connect to GitHub (77)" | Install Come2Store 1.40 or newer. Older ones could not read the list of certificates. |
| Nothing in the background answers after rest mode | Come2Rescue, Come2Listen and FTP can all die together. Start them again or restart the console. |
| FTP or BinLoader "off" although it is ticked | A known GoldHEN problem: untick, tick, and if that does not help, restart the console. |
| Come2Control: "The PS4 is not listening" | Come2Store 1.25 or Come2Watch 0.4, or newer, must be open on the console. |
| Episodes do not form a series | Name them `Name S01E02`, or put them in the series folder with the number first: `02 Title`. |
| Lips do not match the sound in headphones | Come2Control, movie, "Subtitles and headphones": raise the delay by 50 ms at a time. |
| No new version of the store in Package Installer | The file appears only when there is a newer version and the PS4 sees the computer. Check the network on the PS4. Without a network: copy `data/Come2Store.pkg` to a USB drive (exFAT) and install from it. |
| Come2Files: "The PS4 is not listening" | Open Come2Store 1.27 or newer and leave it on the screen. Copying waits while you are in the PS4 menu. |
| Headphones: "Come2Rescue is not running" | Restart the PS4 together with GoldHEN. Come2Listen talks to the computer through Come2Rescue. |
| The PS4 switches off when going from OrbisWeb to another app | A known bug of OrbisWeb 1.10 (issue 28 on its GitHub). Close it with OPTIONS > Leave OrbisWeb (twice), and only then start something else. |
| Headphones cut out or disconnect | Move the phone hotspot away or switch it to 5 GHz: 2.4 GHz Wi-Fi shares the band with Bluetooth. The log lies on the console in `/data/bta_audio/worker.log`. Come2Store sends it at start to `data/logs/bta_audio-worker.log`. |
| `git push`: "does not support this repository's hash algorithm" | The repository on GitHub uses SHA-256 and the local one SHA-1. Create the empty repository again with SHA-1. |
| One app hung | Panel > Console > Close hung app. |
| The whole console hung | The power button for about 7 seconds, until the second beep. |

## What we have already learned

Each of these cost an evening, so look here before you start searching from zero.

- **Playtube and Dolphin hung on a black screen**, because they could not create their folder in `/data`. Come2Store now creates them by itself: the `HOMES` list in `update.c`. A new app with this symptom? Check in its description where it keeps files and add the folder.
- **Come2Rescue (the guard) could not be copied**, although the app runs as root. The folder `/data/payloads` belongs to user 1, and the console refused anyway. Saving the file as that user helped (`plat_as_user`).
- **The player built into the PS4 (sceAvPlayer) stopped after a second** without an explanation. FFmpeg on the processor copes with 1080p.
- **GoldHEN takes only one program through BinLoader.** Do not connect to port 9090 just to try, because that can block it.
- **Downloads from GitHub worked in the preview and failed on the console.** The console's libcurl also reads `/etc/ssl/certs`, which exists on Linux and not on the PS4. A preview on a computer does not show such differences.

## When you do not know what broke

`git log --oneline` and `git switch --detach <number>` take the whole code back to an older version. Build it and check. If it works, the bug is somewhere in between: pick the middle and check again. Git can do this for you: `git bisect`.

## Cannot delete from or write to a USB drive

First go back to Come2Store on the console. While the PS4 menu is open, writing stops on purpose, and the next jobs (removing too) wait behind it in the queue.

The reason is shown on the Come2Files page and in `data/logs/Come2Files.log`. "Read-only" means the PS4 found an error on the drive. Plug it into a computer, right-click the drive, Properties, Tools, Check. A `FOUND.000` folder is a trace of such a repair.

## BinLoader: best not to need it

BinLoader (in newer GoldHEN: **PayLoader Server**, port 9090) takes a program over the network. It can take only one after GoldHEN starts, so GoldHEN starts Come2Rescue from the disk, and Come2Rescue itself starts Come2Listen later.

1. Come2Store copies both files, `come2rescue.bin` and `come2listen.bin`, to `/data/payloads`. Only the first one goes to AutoRun.
2. **Settings > GoldHEN > Utilities > Payloader LaunchPad**: press square on the file to put it in AutoRun. X starts it right away.
3. **Settings > GoldHEN > PayLoader > Enable AutoRun** must be ticked. Without it the list is there, but nothing starts.
4. Restart the console and start GoldHEN. In Come2Store press OPTIONS: the bottom should say that Come2Rescue is running in the background. The Apps tab in Come2Control should say the same.

Menu names can differ a little between GoldHEN versions. The AutoRun list is an ordinary file, `/data/GoldHEN/payloads.ini`, and its copy is in `data/logs/GoldHEN-payloads.ini.txt`:

```
[AutoRun]
/data/payloads/come2rescue.bin = 1
```
