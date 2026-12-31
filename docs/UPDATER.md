# The updater

The app updates itself from the project's newest release on GitHub: one row in the settings, then a question
about restarting. Before it, a release had to be unzipped over the old files on a PC. In Silverdash360 the
plugin is updated by the dashboard's store, and the row opens the store's page.

The files' part is the Xbox 360 ADK's updater (`AppUpdater` and `ReleaseDownloader`, from kit 1.5.1; the kit's
own documentation describes them). Silta360's code is the Update part of `app/Shared/SiltaView.axaml.cs` (what
the player sees), `app/Shared/Updater.cs` (versions, the notes, the skipped version),
`app/Silta360.App/ConsoleLauncher.cs` (the console app's use of the kit's updater) and `tests/updater` (tests
of the page's part on a PC).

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
   the release says it is, no room on the drive, a file that could not be replaced). Up to the last step, the
   files' moves, nothing of the installed version has been touched.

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

The kit's `ReleaseDownloader` asks `https://api.github.com/repos/Digiex/Silta360/releases/latest` and reads it
as JSON: the tag is the version (`v1.2.0`), `body` the notes, and of the assets the one named
`Silta360-VERSION.zip` is taken (not `Silta360-Silverdash-VERSION.zip`), with its address, `size` and `digest`
(`sha256:...`). A pre-release, a tag that is no version, a version that is not newer and a release without
that asset are not offered; one without a size or a SHA-256 is refused.

For trying an update without publishing one, a file `update.txt` beside the app holds an address to ask in
place of `https://api.github.com`; the rest of the path is the same. `tools/package.py` refuses to package one.

## Installing (the standalone app)

Everything happens in the app's folder, on its drive.

1. **Download** into `_update.zip`, written as it arrives with the SHA-256 computed on the way. A download
   that is shorter, longer or has another SHA-256 than the release says is deleted.
2. **Unpack** into `_update`. Refused as a whole, before anything is written: a zip with a path outside its
   folder or a name the console's drive cannot hold. Then a zip without `default.xex`, `silta360.xex` and
   `files.txt` is refused (the other package's zip lacks the first).
3. **The job.** The kit plans the moves from the two versions' `files.txt`: `bak` is emptied; files the old
   version lists and the new one does not go into `bak`; each file of the new version takes its place, the one
   there before going into `bak`; `default.xex` is swapped last; `_update` is removed. The job is written to
   the `updater` folder before its first step and its steps are counted there as they are done.
4. **Who does it.** The app does as many steps as it can while it runs. A step that fails there, a file the
   running app cannot move, is left to `updater\updater.xex`, the kit's small native program: the app ends,
   that program does the rest while nothing of the app is in use, and starts the app again.
5. **Kept as they are.** Files that neither version lists stay where they are: `silta360.ini`, `rooms.txt`,
   `update.txt`, `update-skip.txt`, and the folders `covers`, `shaders` and `tmp`. `tools/package.py` lets no
   package carry them, and writes the zip's `files.txt` to list exactly what the zip has.
6. **Done.** `bak` keeps the replaced version until the next update. With "Later" the app starts again as the
   new version; that start is told that an update finished and does not ask again. With "Restart now" the
   console restarts: straight away when the app did every step itself, else after the start that follows
   `updater.xex`.

**A job cut short** (the power, the Guide) is found at the app's next start and gone on with from the step it
stopped at. **A job that failed** is tried once more from that step and then given up; some files may then be
the new version's and some the old one's, the log says at which step, and copying the release's files over the
folder by hand puts it right.

**A version that arrived by other means** than this updater (copied by hand over an older one, say) settles in
at its first start: the kit writes down which version and which files the folder now has, for the next update
to go by.

**The restart answer across the app's own restart.** When *Restart now* is answered while `updater.xex` still
has steps to do, a file `update-restart.txt` beside the app carries the answer: the new version's start finds
it, deletes it and restarts the console at once. When every step was done in the app, the console is restarted
straight away.

## The restart

The console plugin is a system module and stays loaded from the old file until the console restarts, so only
a restart of the console makes the new plugin the one that runs. The app restarts the console with the
kernel's own call, three seconds after the answer so that what was written last is on the drive.

## What it tells whom

The check and the download are requests to GitHub from the console's address, as the plugin's own check at
its start already is. Nothing about the console or the player is sent; the user agent names the app and the
updater's version only. `docs/GUIDE.md` says so.

## Tests

`bash tests/updater.sh` runs the page's part on a PC: versions, the notes cut to fit a message box, the
skipped version. The downloading and the files' moves are the kit's, and have the kit's own tests.

Tried with Silta360's own updater, which this one replaces, on a retail-mode console (2026-12-31): the
question and both answers, the row's states, the lookup of the project's real release, and in Silverdash360
1.1.0 the row opening the store's page. Those parts of the page did not change.

Tried with the kit's updater (1.5.1) on a retail-mode console (2026-12-31), from a test version to a newer
one served from a PC through `update.txt`:

- The app did all 160 steps itself, the loaded `silta360.xex` and `siltaload.dll` and its own `default.xex`
  among them, so nothing was left to `updater.xex`.
- "Later": the app started again as the new version, did not ask again, and `updater\version` named it.
- "Restart now": the console restarted, and the app's next start loaded the new plugin and asked nothing.
- `silta360.ini` and `update.txt` stayed, `bak` held the replaced version, `_update` was gone.
- The older version copied back over the folder by hand started and settled in without a question.

Not tried: a job that `updater.xex` has to finish, a power cut during the moves, a full drive.
