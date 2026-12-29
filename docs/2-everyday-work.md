# Everyday work

## What is where

You work only in this folder. A change in `server/` works after you start `start.bat` again, and one in `server/panel/` after you refresh the page. A change in `apps/` needs [building](3-building.md).

## Git: five commands

```
git status                 what has changed
git diff                   exactly which lines
git add -A                 take everything into the next commit
git commit -m "message"    save, with a message in English
git push                   send to GitHub
```

Going back:

```
git restore file           bring a file back to the last commit (deletes your changes in it)
git log --oneline          list of commits
git revert <number>        undo one commit, the history stays
```

Make a bigger change on a separate branch. If it does not work out, you simply leave it:

```
git switch -c sleep-timer
...work and commits...
git switch main
git merge sleep-timer
```

Before every `commit` look at `git status`: from the `data` folder only `data/README.txt` may be there. If you see a game or a movie, stop and check `.gitignore`.

Do not put the build tools (`tools-ps4.tar.xz`) on GitHub. They are other people's GPL and LGPL programs, and their source would have to go with them.

Everything in the repository is written in English: code comments, documentation, commit messages and releases. Screenshots and descriptions show no commercial games.

## A new version of an app

1. Change the code and look at it in the preview: `bash tools/preview.sh store`.
2. Raise the number:
   - Come2Store: `VERSION` in `apps/store/Makefile` and `STORE_VERSION` in `include/update.h`. The build makes sure they match.
   - Come2Watch: `VERSION` in `apps/watch/Makefile` and `WATCH_VERSION` in `src/app.c`.
3. `BUILD.bat`. The packages go to `data/` by themselves.
4. Start Come2Store on the console. It downloads its own new version and shows Come2Watch as an update. You install Come2Store through Package Installer with the source **HDD**.
5. A new text on the screen? Add the translation and check: `python3 tools/check-lang.py`.
6. Write the details in `TECHNICAL-CHANGES.md`, and in `CHANGELOG.md` briefly what changes for people.
7. `git add -A`, `git commit`, `git push`.

## A release for people

1. Install the new version on a PS4 and check that it works.
2. Click `RELEASE.bat`. It checks the version numbers and the description, shows what it will send, and asks. Type `YES`.
3. After 2 to 3 minutes the release is on GitHub, with "what's new". A text for Discord lies in `tools/local/release/discord.txt`.

How it works: `tools/release.py` sends the packages to the `packages` branch and a tag, e.g. `v1.35`. The tag starts `.github/workflows/release.yml`, which runs the tests and makes the zip and the release. See the description alone with `py tools/release.py --desc`. The rest of the description is in `.github/release.md`.

## Server tests

```
py -3 -m unittest discover -s server/tests
```

Run them before every `commit` that changes the server. On GitHub they run by themselves after every `push`.

## Backup

GitHub has the code, but it does **not** have `data/`. Descriptions and covers are `data/details.json` and `data/covers/`: copy them somewhere else from time to time.
