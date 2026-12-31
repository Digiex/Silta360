# The updater (design)

Not built yet. This says what the app's updater is to do, so that it can be built and tried in steps.

Today the plugin asks GitHub at its start whether a newer release exists and sends one notification
(`docs/DESIGN.md`, Updates). The player then has to unzip the release over the old files on a PC and restart the
console. The updater does that on the console: one button, then a question about restarting.

## What the player sees

1. **It is offered.** When a newer release exists, the bridge page shows a line under its heading
   ("Version 1.2.0 is available") and the settings page has a row **Update**. With nothing newer the row reads
   the version in use and "up to date"; choosing it checks again.
2. **The update page.** The release's name and its notes as plain text, the size of the download, and three
   buttons: **Update**, **Later**, **Skip this version**. A skipped version is not offered again by itself; the
   settings row still offers it.
3. **Progress.** One bar: the download is its first half, unpacking the second. B does nothing while files are
   being moved into place; before that it cancels and nothing has changed.
4. **The question.** Once the files are in place, a message box of the console:

   > Silta360 1.2.0 is installed. It is used after the console restarts.
   > **Restart now** · **Later**

   *Restart now* restarts the console. *Later* closes the box; the app keeps running as it is, and until the
   restart the settings row reads "Restart the console to finish the update" and asks the same question when
   chosen.
5. **When it fails.** One sentence on the page saying what failed (no connection, the download was not what the
   release says it is, the drive is full), and the files as they were.

The plugin's notification changes to "Silta360: update available. Open Silta360 to install it."

## Two packages, two ways

| Installed as | What Update does |
|---|---|
| The standalone app (`Silta360-VERSION.zip`) | The app downloads and installs the release itself (below) |
| The Silverdash360 plugin (`Silta360-Silverdash-VERSION.zip`) | Opens Silverdash360's own page for the app in its store, which installs and updates plugins |

**In Silverdash360.** The dashboard already has an updater for what it installs: the store's page of an app
shows "Update to VERSION", downloads the release's zip checked against the store's manifest
(`silverdash-app.json`, a release's asset), puts a plugin's files in place at the dashboard's next start and
offers that restart. The Silta360 plugin's **Update** opens that page (`StorePages.OpenApp` with the
dashboard's context, which the plugin already uses to start games), for the store's entry whose plugin is
`silta360`. The call is kept in a method of its own and tried, so a dashboard that does not have it leaves the
plugin working; the package asks for Silverdash360 1.1, which has the store.

The page is opened when the store's list has been read and holds the entry. What the page then shows is the
store's: "Update to VERSION" when it installed the plugin and lists a newer one; for a plugin that was
unzipped by hand the store has no record and counts it as there without one. Where the page cannot be opened,
or the store's newest version is still the old one (its list is refreshed later than the release), the row
says where the update is instead: "Update from Silverdash360's store when it lists VERSION". The plugin does
not replace files in the dashboard's Plugins folder itself: the dashboard keeps its own record of what it
installed there, and two updaters writing one folder would leave that record wrong.

**What stands in the way there, and must be settled first.** At its start the dashboard deletes a plugin's
folder and renames the new one into its place. Silta360's folder holds two things that does not suit:

- `silta360.xex`, which is loaded as a system module whenever the plugin ran since the console started. If
  the system refuses to delete it, the folder is left partly deleted and the update is not put in place.
- `silta360.ini` and `rooms.txt`, the player's settings and saved rooms, which a deleted folder takes along.

So before the store is relied on: (a) try a store update of the plugin on a console (the store's test
commands make an installed app look older) and see what happens to both; (b) most likely, move what must
outlive an update out of the folder: the console plugin and its settings into a folder of Silta360's own
beside the dashboard's Plugins folder, copied there by the managed plugin when its packaged copy is newer, and
loaded from there. Then the store may delete and replace the plugin's folder freely, the loaded file is never
in it, and the settings stay. The first version that does this moves the old settings over once. Whether the
store should rather move a folder aside than delete it is a question for Silverdash360, not decided here.

The dashboard's restart starts the new page's code, but the console plugin (`silta360.xex`) is a system module
and stays loaded from the old file until the console restarts. So the question in step 4 is not tied to the
app's own installer. It is asked whenever **the console plugin that is loaded is older than the one in the
package beside the app**: after the app's own update, and in Silverdash360 the first time the page is opened
after the store updated it. The loaded plugin's version is in the state apps read (`version` in
`src/control.h`); the package's is the build's `SILTA_VERSION`.

## Finding the release

- The plugin's check stays as it is: one request for headers, no API limit, and its answer is in the state
  (`update`). The app asks nothing by itself while that is empty.
- When it is not empty, or the player chooses the row, the app asks GitHub's API once:
  `https://api.github.com/repos/Digiex/Silta360/releases/latest`. That is the newest release that is not a
  pre-release or a draft. The API allows 60 requests an hour from one address without an account, which one
  request a start stays far under.
- The app's other requests today go to GitHub's file hosts; `api.github.com` from the app is untried. The plugin's
  own check reaches `github.com` with its own TLS code, which says nothing about the app's.
- From the answer: the tag (`v` and up to four numbers, compared as numbers as `update_newer` does), the name,
  the notes, and the asset named exactly `Silta360-` + the tag's version + `.zip`, with its size, its
  API address (`url`, which answers with the file when asked for `application/octet-stream`; Silverdash360
  downloads that way because the release page's own link did not answer its console) and its
  `digest` (`sha256:` and 64 hex digits). A release without that asset, or with a version that is not higher
  than the build's, is not offered. Nothing older is ever installed.
- The repository is one constant beside `SILTA_UPDATE_URL`; a fork changes both.

## Installing (the standalone app)

Everything happens in the app's own folder, on the drive it runs from, so every file is put in place by a
rename and none is held in memory.

1. **Room.** The download (about 25 MB today) and what it unpacks to (about 35 MB; the zip's list tells)
   must both fit on the drive, with as much to spare; else it stops here.
2. **Download** into `_update\release.zip`, written as it arrives, with the SHA-256 computed on the way. The
   size and the hash must be the release's. A release whose asset has no digest is not installed.
3. **Unpack** into `_update\files`. Refused as a whole: a name with `..`, a drive or a leading slash; more
   than 400 files or 96 MB unpacked; a zip without `default.xex`, `silta360.xex` and `files.txt` (it is
   another package's); a file whose CRC is wrong.
4. **The journal.** `updating.txt` is written in the app's folder: every path to be placed, a line each, then
   an end line. From here until it is deleted no file of either version is deleted, only moved.
5. **The swap.** For each path of the new `files.txt`: the file in place, if any, is moved to `bak\`, the new
   one moved into its place. The system lets a file in use be renamed, which is how the running app's own
   files and the loaded `silta360.xex` are replaced. Files the old `files.txt` names and the new one does not
   go to `bak\` too. `default.xex` and `silta360.xex` are placed last, so a swap cut short before them still
   starts as the old version.
6. **Kept as they are**, never in a package and never touched: `silta360.ini`, the saved rooms, the picked
   language, `covers\`, and a launcher's `launch.ini` with its backup. The plugin keeps its path, so a
   launcher's plugin slot that names it needs no change.
7. **Done.** The journal is deleted, then `_update`. `bak\` keeps the replaced version until the next update
   replaces it.

**A failure part way** moves back what was moved, from the journal, and says so. **A swap cut short** (power,
the Guide's way out) leaves the journal: the app's next start finds it before anything else and either finishes
the swap, when every new file is still in `_update\files` or already in place, or undoes it from `bak\`.

**Where the loaded plugin is not this folder's** (a launcher's slot names a copy somewhere else), the app
updates its own folder as above and says that the plugin loaded at the console's start is another file, with
its path, which it does not touch.

## The restart

`silta360.xex` cannot be let go of and loaded again while the console runs (`docs/reload-crash.md`), so the new
plugin needs a console restart, not an app restart.

- **Restart now** asks the plugin to end its room (peers see the player leave at once and not after a timeout),
  waits for the settings file to be written, and restarts the console with the system's own restart call, which
  Silverdash360 also makes from its settings. The call goes into `siltaload.dll`
  (`silta_restart`), beside the functions that load the plugin, so both packages share it.
- **Later** changes nothing that runs. The standalone app that is still open is the old version's code from
  memory. Started again before the restart, it is the new app with the old plugin loaded: an app already
  handles a plugin older than itself (a setting the plugin does not have is not shown), and it shows the
  restart row.
- A game is never running at that moment in the standalone app, which is itself the title. In Silverdash360
  the question is only asked on the plugin's page, so not over a game either. The Guide button's menu does not
  offer updates.

## What it tells whom

One request to `api.github.com` and the download from GitHub's file storage: GitHub sees the console's IP
address, as with the check there is today. No version, id or gamertag is sent. The user guide's privacy section
says so.

The certificate of both servers is checked by the app's HTTPS client (to confirm: against which roots). Unlike a dashboard, Silta360
does not offer a way past a certificate that cannot be checked (a console with a wrong clock): the update is
refused with a sentence that says to set the clock, and the manual way still works.

## Where the code goes

| Part | Where | Notes |
|---|---|---|
| Release lookup, download, unpack, journal, swap, recovery | `app/Shared/Updater.cs` | No UI. Runs on a PC too, against a folder, so its tests need no console |
| The page, the row, the question | `app/Shared/SiltaView` | A fourth screen beside Bridge, Settings and Guide |
| What Update does | The `Launcher` each package already gives the view | The app's installs; Silverdash360's opens the store page or says where the update is |
| `silta_restart` | `siltaload.dll` (`src/`) | Also ends the room first |
| New texts | `app/Strings`, `strings/` (the notification) | About 20, in every language |
| `tools/package.py` | | Fails a release whose zip has no `files.txt`, or whose asset name is not the one the updater looks for |

Zip unpacking and SHA-256 are to come from the runtime the app is built with, with no new library. The
runtime's zip reader has not been used in this app yet (Silverdash360 unpacks with a library of its own), so
that is the first thing to try.

## Trying it

- **On a PC:** the updater against a folder and a local server: a good release, a wrong hash, a wrong size, a
  zip with a path outside the folder, a zip of the other package, a full drive (a size limit), a swap stopped
  after every single rename and then recovered. These go in `tests/`.
- **On a console:** a build that names another address for the release (as the development plugin names its
  log's) pointed at a test release, never at the newest one: an update from the last public version; the same
  with the plugin loaded from a launcher's slot; power cut during the swap; **Later**, then the app started
  again; **Restart now** with a room open, seen from a second player.
- **In Silverdash360:** the store page opened from the plugin; after the store's update and the dashboard's
  restart, the question on the plugin's page.

## To find out before building

1. The store's update of the plugin on a console, as above: the loaded `silta360.xex` and the settings in a
   folder the dashboard deletes. This decides where the console plugin and its settings live.
2. Whether the loaded `silta360.xex` can be renamed while it is loaded, as a running title's files can. If not,
   the new file is placed under another name and the loader and the launcher's slot are pointed at it.
3. Whether the runtime's zip reader and HTTPS client manage a 25 MB download on the console without holding
   it in memory, and whether `api.github.com` answers the app.
4. That nothing the plugin holds open is lost by the restart call, and that it may be made from the app's
   thread on a retail-mode console.
5. What the store's page offers for a plugin it has no record of, and how the plugin reads which version the
   store lists.
6. Whether a release should also carry a small `update.json` (version, file, size, hash) as an asset, so the
   console needs one small file and not the API's whole answer.
