# The updater

The app updates itself from the project's newest release on GitHub: one row in the settings, then a question
about restarting. Before it, a release had to be unzipped over the old files on a PC. In Silverdash360 the
plugin is updated by the dashboard's store, and the row opens the store's page.

The code is `app/Shared/Updater.cs` (the lookup, the download, the swap), the Update part of
`app/Shared/SiltaView.axaml.cs` (what the player sees), `app/Silta360.App/ConsoleLauncher.cs` (the console
app's part), `src/move.c` and `src/finish.c` (two small native pieces), and `tests/updater` (tests on a PC).

## What the player sees

1. **It is offered.** When the plugin's check at its start found a newer release, the bridge page says so under
   its heading ("Version 1.2.0 is available: update in the settings.") and the plugin sends one notification.
   The settings have a row **Update**: it reads the version in use, or the newer one there is.
2. **The row is chosen.** The app asks GitHub. With nothing newer it says so. Otherwise a message box of the
   console shows the version, the size of the download and the start of the release's notes (in English, as
   they are written), with **Update**, **Later** and **Skip this version**. A skipped version is not announced
   on the bridge page again; the row still offers it.
3. **Progress** is in the page's heading: "Downloading version 1.2.0: 40 %", then "Installing".
4. **The question.** Once the files are in place, a message box:

   > Silta360 1.2.0 is installed. It is used after the console restarts.
   > **Restart now** · **Later**

   *Restart now* restarts the console. With *Later* the app starts again as the new version and the console
   plugin goes on as the old one until the console is next started; the row then reads "Restart the console to
   finish" and asks the same question when chosen.
5. **When it fails**, the heading says what failed in one sentence (GitHub not reached, the download not what
   the release says it is, no room on the drive, a file that could not be replaced), and the files are as they
   were.

The question is also asked, once, whenever the console plugin that is loaded is older than the package beside
the app: the loaded plugin's version is in the state apps read (`version` in `src/control.h`), the package's is
the app's own. That covers an update by Silverdash360's store too.

## Two packages, two ways

| Installed as | What Update does |
|---|---|
| The standalone app (`Silta360-VERSION.zip`) | The app downloads and installs the release itself (below) |
| The Silverdash360 plugin (`Silta360-Silverdash-VERSION.zip`) | Opens the page of `Digiex/Silta360` in Silverdash360's store, which installs and updates plugins |

**In Silverdash360** the plugin does not look for a release or replace files itself: the dashboard keeps its
own record of what it installed in its Plugins folder, and two updaters writing one folder would leave that
record wrong. The row calls the dashboard's `StorePages.OpenApp`, in a method of its own that is tried, so a
dashboard without it leaves the plugin working and the row says "Update Silta360 from the Silverdash360
store." A dashboard that has only just started and has not read the store's list yet shows the page as "no
longer in the store" until it has.

**Settings across a store update.** At its start the dashboard deletes a plugin's folder and renames the new
one into its place. Tried on a retail-mode console (2026-12-31, Silverdash360 1.1.0, the plugin installed and
then updated by its store): the loaded `silta360.xex` was replaced without an error and went on running, and
`silta360.ini` beside it was deleted with the folder
([Silverdash360 issue 4](https://github.com/Digiex/Silverdash360/issues/4)). So the Silverdash360 plugin keeps
a copy of the settings in `Data\Plugins\silta360` beside the dashboard's Plugins folder, which the store leaves
alone, and puts it back at the dashboard's start when the folder came back without them; where the console
plugin is already loaded it is asked to write its settings again, which are newer than any copy. The saved
rooms (`rooms.txt`) are kept only there. A plugin of 1.0.1 has no such copy, so the first store update from it
loses its settings once.

## Finding the release

`https://api.github.com/repos/Digiex/Silta360/releases/latest`, read as JSON: the tag is the version
(`v1.2.0`), `body` the notes, and of the assets the one named `Silta360-VERSION.zip` is taken, with its `url`,
`size` and `digest` (`sha256:...`). A draft, a pre-release, a tag that is no version, a version that is not
newer, a release without that asset or without its SHA-256 are not offered. The asset is fetched from its API
address with `Accept: application/octet-stream`.

For trying an update without publishing one, a file `update.txt` beside the app holds another address for
that JSON. `tools/package.py` refuses to package one.

## Installing (the standalone app)

Everything happens in the app's folder, on its drive, so every file is put in place by a rename.

1. **Download** into `_update\release.zip`, written as it arrives with the SHA-256 computed on the way. A
   download that is shorter, longer or has another SHA-256 than the release says is deleted.
2. **Unpack** into `_update\files`. Refused as a whole: a path with `..`, a drive or a leading slash or a
   backslash; a name over 42 characters (the drive's limit); more than 400 files or 96 MB; a zip without
   `default.xex`, `silta360.xex` and `files.txt` (the other package's zip lacks the first); a zip that
   carries one of the files in step 5 or writes into the updater's own folders.
3. **The journal.** `updating.txt` is written in the app's folder: every path to be placed (`+ path`), every
   file of the old version the new one does not have (`- path`, from the old `files.txt`), then `#end`. It is
   there from before the first rename until after the last.
4. **The swap.** For each path: the file in place is moved into `bak\`, the new one into its place.
   `silta360.xex` and `default.xex` go last. Each step looks at what is there, so the swap can be taken up
   again from any point it was cut at.
5. **Kept as they are**, never in a package and never touched: `silta360.ini`, `rooms.txt`, `update.txt`,
   `update-skip.txt`, the journal and `installed.txt`; the folders `covers`, `shaders` and `tmp`.
6. **Done.** The new version's list of files becomes `installed.txt`, the journal and `_update` are deleted.
   `bak\` keeps the replaced version until the next update.

**A failure part way** moves back what was moved and says so. **A swap cut short** (the power, the Guide) is
finished at the app's next start, before anything else reads the folder (`Updater.Recover`); a journal without
its `#end` means nothing was moved yet, and is dropped with the download.

### Files in use, and the app's own program

Two things on the console shaped this, both found by trying it on a retail-mode console (2026-12-31):

- **The runtime's rename refuses a file in use.** The loaded `silta360.xex` and `siltaload.dll` can be renamed,
  as the console allows for a file in use, but only by a rename that shares the file with whoever holds it.
  The app therefore renames through `siltaload.dll` (`silta_move`, `src/move.c`).
- **The app cannot rename its own `default.xex` while it runs.** The app is built as one file, with its code
  in `default.xex`, and its runtime holds that file open. So `default.xex` is left for last, staged, with the
  journal kept. The app then starts `update.xex` (`src/finish.c`), a small program in the package: with the app
  ended, it moves the old `default.xex` into `bak\`, the new one into its place, and starts it. That start
  finishes the update as after any swap cut short. A file `restart` or `later` in `_update` carries the
  player's answer across: with `restart` the new app restarts the console at once, with `later` it does not
  ask again.

  If the app ends another way before `update.xex` ran, its next start sees the swap waiting and starts
  `update.xex` itself. If `update.xex` cannot move the file it returns to the dashboard and the old app keeps
  working. For the moment between its two renames there is no `default.xex`; cut there, the new one is in
  `_update\files` and the old one in `bak`, and starting `update.xex` by hand puts it right.

## The restart

The console plugin is a system module and stays loaded from the old file until the console restarts, so only
a restart of the console makes the new plugin the one that runs. The app restarts the console with the
kernel's own call, three seconds after the answer so that what was written last is on the drive.

## What it tells whom

The check and the download are requests to GitHub from the console's address, as the plugin's own check at
its start already is. Nothing about the console or the player is sent; the user agent names the app and the
updater's version only. `docs/GUIDE.md` says so.

## Tests

`bash tests/updater.sh` runs the updater on a PC against a small server of its own: what is and is not
offered, each refusal with the folder unchanged, the swap, a file that cannot be moved, the power going after
each rename, and the program file left for another program to move.

Tried on a retail-mode console (2026-12-31), from a folder of its own with `update.txt` naming a release
served from a PC: the lookup, the 25 MB download, the swap, *Later* (the app came back as the new version and
the row asked for the restart), *Restart now* from that row and straight after an install, and the new version
reported as the newest afterwards, with the settings and the saved rooms kept. The lookup of the project's
real release was tried without installing it. In Silverdash360 1.1.0 the row opened the store's page.

Not tried: a power cut during a swap on the console (on a PC only), and a drive without room.
