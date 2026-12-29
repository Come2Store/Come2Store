# Plan: a PS4 next to a projector

The goal: you are lying down and your phone runs everything. Games, movies, retro and music on headphones, in one style.

## The rule

We do not write again what already works. We write **one place to control it all**, and our own apps where ready ones are missing or awkward.

## Stages

### 1. Come2Control: the remote on the phone. Works

`http://COMPUTER-ADDRESS:8787/control`

- **Movie:** choosing, pause, seeking, tracks, subtitles, volume
- **Buttons:** arrows and pad buttons in Come2Store and Come2Watch
- **Headphones:** connecting, volume, bass. Come2Listen, our version of BTAudio4, works underneath.
- **Apps:** launching from the phone while Come2Store or Come2Watch is open on the PS4

### 2. Come2Files: a file manager. Works

`http://COMPUTER-ADDRESS:8787/files`

Browsing `/data` and USB drives, uploading, downloading, copying, a new folder, renaming and removing.

- Come2Rescue was meant to do this at first. Come2Store does it, because it already has the network and the permissions.
- The price: Come2Store must be open. The gain: no BinLoader and no FTP.
- Only `/data` and `/mnt/usb*`. The folders `GoldHEN` and `payloads` cannot be removed.

### 3. Come2Retro: old consoles. The first version is ready

`http://COMPUTER-ADDRESS:8787/retro`

You drop **copies of your own games** into `data/retro/<console>`, and the page sends them to the folder of the right emulator.

- NES, SNES, Nintendo 64, Game Boy, Mega Drive, PS1: RetroArch.
- GameCube and Wii: Dolphin.
- To do: PS2, through PS4SX2 (PCSX2 on the PS4) and with the BIOS from your own console. It is a very early version, and on an ordinary PS4 games ran at about half speed.

One button copies game saves from the emulators to the computer. To restore them, unpack the ZIP and upload the folder through Come2Files.

### 4. Come2Listen: headphones are ready, music while playing comes later

Music from the computer goes to the headphones together with the sound of the game, controlled from Come2Control.

- BackSound shows that it can be done on 10.50: the app starts a small sound service that plays on after the app is closed.
- Not tested on 9.60. First a try with a ready program, and only then our own version.

### 5. Come2Control as a pad for everything

The phone as a real pad, also in the PS4 menu and in games.

- Control4Free (GPLv3) already does it through Sony's virtual pad. Tested on 10.01, not on 9.60.
- If it works for us, Come2Control will talk to it the way it now talks to Come2Listen.

### Movies from websites

That is what OrbisWeb is for. Our own browser would be months of work. Come2Store creates its missing folder since version 1.24.

## How we know

| Program | What we take from it | Tested on |
|---|---|---|
| [BTAudio4](https://github.com/alexutzusoft/btaudio4) | Come2Listen was made from it | 9.00, 11.00 to 14.02; works on our 9.60 |
| [OrbisKit](https://github.com/hiya1985/OrbisKit) | a model of a file manager | the author gives no list |
| [Control4Free](https://github.com/MoHadiShibli/Control4Free) | virtual pad | 10.01 |
| [BackSound](https://github.com/Mikadolebg/BackSound) | music in the background | 10.50 |
| [PS4SX2](https://github.com/iHaiDeeZ/PS4SX2) | PS2 | the author does not say; ordinary PS4 only |

Checked on 27 December 2026. Before you install anything, see whether the list has changed.
