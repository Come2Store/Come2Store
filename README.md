<p align="center"><img src="docs/images/banner.png" alt="Come2Store: the crew sitting on a TV with the store, next to a phone remote" width="100%"></p>

<p align="center"><a href="https://github.com/Come2Store/Come2Store/releases/latest"><b>Download</b></a> &nbsp;·&nbsp; <a href="#install"><b>Install</b></a> &nbsp;·&nbsp; <a href="#no-pc-use-an-android-phone"><b>No PC? Use a phone</b></a> &nbsp;·&nbsp; <a href="#good-to-know"><b>Good to know</b></a> &nbsp;·&nbsp; <a href="#where-this-comes-from"><b>Where this comes from</b></a></p>

<p align="center">Drop a file on your PC and it shows up on your jailbroken PS4.<br>No USB stick, no FTP client, no account, no cloud.</p>

## Meet the crew

<table>
<tr><td width="96"><img src="docs/images/crew-store.png" alt="" width="72"></td><td><b>Come2Store</b><br>A store on the PS4 with your own packages: covers, search, download queue, resume after a restart, updates.</td></tr>
<tr><td width="96"><img src="docs/images/crew-start.png" alt="" width="72"></td><td><b>Come2Start</b><br>Say what you want to do. It finds the apps, gets them from their authors, creates the folders and installs them.</td></tr>
<tr><td width="96"><img src="docs/images/crew-watch.png" alt="" width="72"></td><td><b>Come2Watch</b><br>Plays movies from a USB drive or straight from your PC: MKV, MP4, AVI, subtitles, several audio tracks, series with next episode.</td></tr>
<tr><td width="96"><img src="docs/images/crew-control.png" alt="" width="72"></td><td><b>Come2Control</b><br>A remote on your phone: movies, buttons, headphones, opening apps.</td></tr>
<tr><td width="96"><img src="docs/images/crew-files.png" alt="" width="72"></td><td><b>Come2Files</b><br>A file manager for the PS4 and its USB drives, in any browser.</td></tr>
<tr><td width="96"><img src="docs/images/crew-listen.png" alt="" width="72"></td><td><b>Come2Listen</b><br>PS4 sound on your Bluetooth headphones.</td></tr>
<tr><td width="96"><img src="docs/images/crew-retro.png" alt="" width="72"></td><td><b>Come2Retro</b><br>Sends copies of your own old games to Dolphin and RetroArch, and backs up saves.</td></tr>
<tr><td width="96"><img src="docs/images/crew-rescue.png" alt="" width="72"></td><td><b>Come2Rescue</b><br>Closes a frozen app from your phone, so you don't have to hold the power button.</td></tr>
</table>

Only the first two are installed on the PS4. The phone parts are web pages, so there is nothing to install on the phone. Everything is in English, with a Polish translation. Switch to Polish on the PS4 under OPTIONS > Language, and on the pages with the PL button.

### A store that is yours

Your packages, your covers, your descriptions. Pick one with the controller and it installs over Wi-Fi.

<p align="center"><img src="docs/images/store.png" alt="The store on the PS4 and the page of one game" width="100%"></p>

### Movie night from the couch

The movie stays on your PC and plays on the TV. Your phone is the remote, so nobody has to look for the controller.

<p align="center"><img src="docs/images/movies.png" alt="A movie with subtitles on the TV and the remote on a phone" width="100%"></p>

### Not sure where to begin?

Come2Start asks what you want to do and sets it up. It says honestly which apps someone has checked on your firmware.

<p align="center"><img src="docs/images/start.png" alt="Come2Start on the TV: goals and suggested apps" width="100%"></p>

### The rest fits on your phone

Movies, files, headphones and old consoles. Scan the QR code on the PS4 and you're in.

<p align="center"><img src="docs/images/phone.png" alt="Four phone pages: movies, files, headphones, old consoles" width="100%"></p>

<sub>The games and movies in the pictures are made up.</sub>

## What you need

- a PS4 with [GoldHEN](https://github.com/GoldHEN/GoldHEN) running
- for apps and movies from a USB drive, nothing more: the PS4 gets the apps from the internet
- for streaming movies, the remote and your own packages: a PC on the same network, with [Python](https://www.python.org/downloads/) 3.8 or newer, **or** [an Android phone](#no-pc-use-an-android-phone). It has to be on while you download or watch.
- a USB stick, once, for the first install

## Install

1. Download `Come2Store.zip` from **Releases** and unpack it anywhere.
2. Run `start.bat` (on Linux: `python3 server/server.py`). When Windows Firewall asks, allow **private networks** only. A page opens in your browser.
3. Copy `Come2Store.pkg` to the main folder of a USB stick (exFAT or FAT32) and install it on the PS4: Settings > GoldHEN > Package Installer.
4. Open Come2Store. It finds your PC by itself. If it doesn't, press OPTIONS and type the address shown in the server window.
5. Come2Start opens by itself. Pick what you want to do, press Square twice, and it installs the apps for you. Later you'll find it under OPTIONS.

To use your phone, press OPTIONS on the PS4 and scan the QR code.

**Headphones and closing frozen apps** need Come2Rescue running in the background. Come2Store puts it on the console. Start it once: GoldHEN > Utilities > Payloader LaunchPad > `come2rescue.bin`. Press Square to add it to AutoRun, so it starts with GoldHEN.

`AUTOSTART.bat` starts the server together with Windows. Run it again to undo that.

## No PC? Use an Android phone

### Apps and movies: you only need the PS4

Come2Store can work with no server at all. It gets the apps straight from their authors on GitHub. Your PS4 only needs internet, and a phone hotspot is fine.

1. On any phone, download [Come2Store.pkg](https://github.com/Come2Store/Come2Store/releases/latest/download/Come2Store.pkg).
2. Copy it to a USB stick (exFAT or FAT32), not in any folder. A USB adapter connects the stick to your phone.
3. Install it on the PS4: Settings > GoldHEN > Package Installer.
4. Open Come2Store. Come2Start asks what you want to do and installs it.

5. For movies, install Come2Watch, copy your movies to a USB drive (exFAT, FAT32 won't take files over 4 GB) and plug it into the PS4. Folders are fine, and so are `.srt` subtitles next to a movie.

Streaming without a USB drive, the phone remote and your own packages need the server. An Android phone can run it:

### Streaming and the remote too: the server on your phone

The same server runs on a phone or tablet. An old one from a drawer will do. The PS4 can be on the same Wi-Fi or on that phone's hotspot. Here we go.

<p align="center"><img src="docs/images/tutorial.png" alt="From one line in Termux to the store on your TV" width="100%"></p>

### 1. Install Termux

Termux is a black window where you paste commands.

- On the phone, go to [f-droid.org/packages/com.termux](https://f-droid.org/packages/com.termux/).
- Scroll down and tap **Download APK** under the newest version that isn't marked "beta".
- Open the file. Android will grumble about an unknown source. Allow it and install.
- Don't take it from Google Play. That is a separate build and may not see your files.

### 2. Paste one line

- Open Termux and wait for the `$` sign.
- Hold your finger on the screen, tap **Paste**, paste this and press Enter:

```
curl -sL https://github.com/Come2Store/Come2Store/releases/latest/download/phone.sh | bash
```

- When the phone asks for access to files, tap **Allow**.
- A lot of strange text will fly by. That's normal, give it a few minutes.
- You're done when you see **COME2STORE is running**.

### 3. Don't let the phone fall asleep

- Settings > Apps > Termux > Battery > **Unrestricted**. Some phones call it something slightly different.
- Don't close Termux, just go to the home screen.
- Plug in the charger for long movies.

### 4. Put the store on your PS4 (only once)

- In your Files app, find the **Come2Store** folder and the file `Come2Store.pkg` inside it.
- Copy it to a USB stick (exFAT or FAT32), not in any folder. A USB adapter connects the stick to your phone.
- Plug the stick into the PS4 and install it: Settings > GoldHEN > Package Installer.
- Open Come2Store and wait up to a minute. It finds the phone by itself. If it doesn't, press OPTIONS, choose **PC address** and type the address shown in Termux.

Already have Come2Store 1.34 or newer on the PS4? Skip this step.

### 5. Add a movie

- In the **Come2Store** folder, open **data**, then **movies**, and copy a movie there. You can put `.srt` subtitles next to it.
- Install Come2Watch from the store on the PS4 and open it. Your movie is on the list.

### Every day

Open Termux, type `come2store` and press Enter. To stop the server, tap **CTRL** above the keyboard and then **C**. To update, paste the same line as the first time. Your movies and games stay.

### If something doesn't work

| What you see | What to do |
|---|---|
| Nothing happens after pasting, or it can't download | Check the internet on the phone and paste the line again |
| `come2store: command not found` | The install didn't finish. Paste the line again |
| The PS4 finds nothing | The phone and the PS4 must be on the same Wi-Fi, or the PS4 on that phone's hotspot. Turn off any VPN on the phone |
| It stops when the screen goes off | Go back to step 3 |

**Already have the server on a PC?** Its web page, under "Without a PC", shows a line with your own address, and the phone gets everything straight from there. When the PC goes silent, the PS4 looks for the server on the phone by itself.

**iPhones and iPads** can be a remote, but not the server: iOS stops programs in the background.

## Where your files go

The folder is called `data` and stays on your PC.

| Folder | For |
|---|---|
| `data\pkg` | packages for the store. You can also drop them on the web page. |
| `data\movies` | movies, with `.srt` subtitles next to them |
| `data\retro` | copies of your own old games |
| `data\from-ps4` | files you downloaded from the console |
| `data\saves` | save backups |

**Music in the menu:** press the touchpad to turn it on or off. Want your own song? Put it on the PS4 as `/data/Come2Store/music.mp3` (Come2Files can send it) and open Come2Store again.

## Good to know

- **The Android server is new.** It was tested in Termux, but not yet on many phones.
- **Tested on one console:** PS4 Pro, firmware 9.60, GoldHEN 2.4b18. Newer firmware with GoldHEN should work too, but nobody has checked yet. Older firmware may not. If you try it, please open an issue and say which firmware you have, also when it works.
- **There is no password.** Anyone on your home network can open the page. Don't forward port 8787 to the internet.
- **Video:** up to 1920x1080. No AV1.
- **No games included.** This is for homebrew and copies of games you own. Please don't ask for or share commercial games here.
- You use it at your own risk, like everything on a jailbroken console.

## Build it yourself

The server is plain Python with no dependencies. The PS4 apps are written in C with the OpenOrbis toolchain. Guides: [how it works](docs/1-how-it-works.md), [building](docs/3-building.md), [when something breaks](docs/4-troubleshooting.md). Issues and pull requests are welcome.

To add or fix a translation, edit `apps/store/src/lang.c` (PS4) or `server/panel/lang.js` (web pages) and run `python3 tools/check-lang.py`.

<p align="center"><a href="https://come2play.pl"><img src="docs/images/come2play.png" alt="Don't know what to play? Come2play finds a game for your whole squad" width="100%"></a></p>

## Where this comes from

I also made [come2play.pl](https://come2play.pl). I build Come2Store with the help of Claude (AI): I decide what it does and how it looks, go through the code as it grows, and try it out on my own PS4.

It also stands on other people's work:

- **[PS4-Store](https://github.com/LightningMods/PS4-Store)** by LightningMods: the base of the store app
- **[BTAudio4](https://github.com/alexutzusoft/btaudio4)** by Alexutzu and XB-01: the base of the headphones part
- **[OrbisMozi](https://github.com/goph-R/OrbisMozi)** by goph-R: how the movie player is built
- **[Itemzflow](https://github.com/LightningMods/Itemzflow)** by LightningMods and **FPKGi+** by [jw-notes](https://github.com/jw-notes): opening other apps
- **[libjbc](https://github.com/sleirsgoevy/ps4-libjbc)** by sleirsgoevy, **[GoldHEN SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK)**, **[OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain)**, [bucanero's libraries](https://github.com/bucanero/oosdk_libraries), **[FFmpeg](https://ffmpeg.org)**, [minimp3](https://github.com/lieff/minimp3) by lieff
- **[Elevator Music 2](https://opengameart.org/content/elevator-music-2)** by Alex McCulloch: the music in the menu
- **[ezRemote](https://github.com/cy33hc/ps4-ezremote-client)** by cy33hc: inspiration for the file manager, no code used

Huge thanks to all of them. If I missed someone or got something wrong, tell me and I'll fix it. You can also see them on the PS4 under OPTIONS > Credits. Every borrowed file says at the top where it comes from. The full list is in [NOTICE.txt](NOTICE.txt), the licence texts in [THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

License: GNU GPL v3 ([LICENSE](LICENSE)). I drew the characters and own the rights to them. You can share and change them together with the program, under the same license and with credit. The Come2play and Come2 names and branding are not included.

Not affiliated with Sony. PS4 and PlayStation are trademarks of Sony Interactive Entertainment.

<p align="center"><img src="docs/images/crew.png" alt="The Come2 crew" width="100%"></p>
