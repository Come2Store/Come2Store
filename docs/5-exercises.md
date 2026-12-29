# Exercises

From the easiest. Each one has a goal, a pattern to look at, a hint and a way to check it. Do each on a separate branch and finish with a commit.

## 1. Change a text in the panel (10 minutes)

- **GOAL:** go the whole way from a change to GitHub.
- **PATTERN:** any text in `server/panel/index.html`
- **HINT:** refresh the page, the server does not need a restart
- **CHECK:** `git diff` shows one line, and after `git push` you see it on GitHub

## 2. Add a test (30 minutes)

- **GOAL:** check that MicroDVD subtitles (`{24}{48}Text`) from a `.txt` file work too, and that an ordinary `.txt` file that is not subtitles gives 404
- **PATTERN:** `test_movie_and_subtitles_in_windows_encoding` in `server/tests/test_server.py`
- **HINT:** the function `subtitles` in `server/parts/movies.py`
- **CHECK:** `py -3 -m unittest discover -s server/tests`, then break `subtitles` for a moment and see whether the test catches it

## 3. A new address in the server (1 hour)

- **GOAL:** `/api/state` returns JSON with the number of apps, the number of movies and the free space
- **PATTERN:** `/api/list` in `Handler.on_get` and the method `Store.listing`
- **HINT:** `Store.films`, `shutil.disk_usage`
- **CHECK:** open the address in a browser and add a test

## 4. A new button in Come2Watch (1 to 2 hours)

- **GOAL:** L2 and R2 jump by 30 seconds
- **PATTERN:** L1 and R1 in `player_input`, file `apps/watch/src/app.c`
- **HINT:** button names are in `apps/store/include/plat.h`, and `hint` draws the tips at the bottom of the screen
- **CHECK:** `bash tools/preview.sh watch`, keys 1 and 3, then `BUILD.bat` and the console

## 5. Sleep timer (a weekend)

- **GOAL:** after the set time the movie stops and remembers its place. A minute before the end there is a warning, and any button adds time.
- **PATTERN:** `note` and `note_until` (a text that disappears by itself) and `stop` (remembers the place)
- **HINT:** one variable with the moment of switching off is enough, compared with `now` in every frame. First decide what happens to the timer during a pause.
- **EXTRA:** a command `sleep 30` from Come2Control. The pattern is `volume 40`: follow its way from the button in `control.html` to the console.
- **CHECK:** set 10 seconds for a try and see in the preview whether the movie later returns to the same place

## Questions for a job interview

Can you answer them in your own words while looking at the code?

1. Why does the console ask the server and not the other way round?
2. What happens when a download breaks halfway? (`Range`, code 206)
3. Why is the sound the movie's clock?
4. What would happen if drawing waited for the network?
5. What does the `X-Come2Store` header protect from, and what not?
6. What is `platform_sdl.c` for, if the app runs on the PS4?
