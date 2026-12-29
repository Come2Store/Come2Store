# Come2Listen and BTAudio4

Based on [BTAudio4](https://github.com/alexutzusoft/btaudio4) 3.1.0, commit `06a8c2c`, MIT licence. Authors: Alexutzu and XB-01. The `LICENSE` file must stay in this folder.

## Files

| Here | In BTAudio4 |
|---|---|
| `start.c` | `src/payload/launcher.c` |
| `listen.c` | `src/payload/worker.c` |
| `audio_dsp.h`, `protocol.h`, `runtime.h` | `src/common`, `src/payload` |
| `kernel/` | `src/payload/kernel`, unchanged except for one path |

## Removed

- sending logs to the author's server (`diag.c`)
- checking for new versions on GitHub and announcements (`update.c`)
- the separate PS4 app, its sound test and the web page, because Come2Control is in charge
- the PIN and access modes: the program listens only on `127.0.0.1`

## Added

- the mark `C2L-END=` at the end of the file, by which Come2Rescue knows that the file is complete

## Left on purpose

- Sound, Bluetooth and `kernel/`. They work, and a bug in `kernel/` hangs the whole console. Do not change them without a reason.
- The folder `/data/bta_audio`, so that saved headphones and volume carry over from BTAudio4.
- The pad shortcut: hold L1 and R1, and the up and down arrows change the volume.

When BTAudio4 gets a sound fix, compare its `worker.c` with our `listen.c` and bring over only that fix.
