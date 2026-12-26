# Roadmap

Ordered so that each step removes the biggest remaining risk to "install and play". The state of each piece is in
the README's table.

## 1. A plugin that can be trusted on the console

- [x] **Load from a running app, on any kernel.** `silta_load` (`src/load.h`) loads the plugin from a title through
  a thread of the system process; `siltaload.dll` gives the same call to .NET apps. The plugin then stays until the
  console restarts. Tested on a retail-mode console from the loader title.
- [x] **Stalls around title changes.** Cause found: while a system dialog waits for the player, hardware thread 2
  gets no time, and the plugin's command loop ran there. It now runs on a thread of its own. Tested with a dialog
  on screen.
- [x] **Starting while a dialog is up.** The plugin has its own entry point, which starts the work on a thread
  that a waiting dialog does not hold up. Tested with the `dialogtest` title: the plugin answered 0.4 s after
  being loaded with a system message box on screen.
- [x] **Load from a launcher's plugin slot** (`launch.ini`). The plugin keeps trying until the network is up, takes
  the time and joins its kept room with no app involved. The first build tried this way hung the console's start
  once; the cause was not found, and later builds started every time (see [LOADING.md](LOADING.md)). Its clock and timers run on the processor's time base, because the
  console's clock is not set yet that early.
- [ ] **Softmod consoles** (see [LOADING.md](LOADING.md)): test the app-loaded path there.
- [x] **Stay in the room** across titles, and be in it again after a restart: the room is kept in `silta360.ini`
  beside the plugin and joined when the plugin loads.
- [x] **Clock.** The plugin asks an SNTP server for the time when it starts and keeps the difference to itself;
  the console's clock is not changed.
- [x] **Certificates.** Ten built-in roots (`tools/make_roots.py`), and more from a `roots.pem` beside the
  plugin. The file was read on the console; no relay that needs one of the added roots has been tried.

## 2. Settings and a control channel

- [x] Settings file on the console: room, relays, automatic lobbies on or off.
- [x] A local control channel for apps on the same console (join, leave, state), see
  [DESIGN.md](DESIGN.md). The UDP commands are now a development build option.
- [x] State a UI can show: relays up, peers, counters, clock.
- [x] Pop-up notifications when the plugin joins or leaves a lobby or room and when a player connects or leaves,
  with a setting to turn them off. On the console the system took them; nobody has looked at them on a screen yet.
- [x] Per-peer state: who is connected and over what kind of path. Shown in the page.

## 3. Configuration UI

- [x] Shared .NET code with the page and the logic (`app/Shared`), which also loads the plugin when it isn't
  loaded. Compiled into each host rather than shipped as a library of its own.
- [x] A standalone app (`app/Silta360.App`), which ships with the plugin and starts it. Tested on a retail-mode
  console: state, new room, leave, automatic lobbies with their notice, the room-name keyboard opening.
- [x] A Silverdash plugin made from the same code (`app/Silta360.Plugin`): an entry in Apps and in Settings, and
  it starts Silta360 when the dashboard starts. Tested on a retail-mode console.
- [x] Install step: the page's "Start with the console" puts the plugin, from where the app has it, in a free
  plugin slot of the launcher, and takes it out again. Tested on a retail-mode console, with cold boots.

## 4. Automatic per-game lobbies

- [x] Join a room derived from the title when it sends System Link traffic; leave when idle or when the game
  ends. Tested with the `linktest` title and a PC in the same lobby; not yet with a game.
- [x] **Hosts.** A console that hosts sends nothing until it is asked. The plugin therefore listens in the lobby
  without joining and joins when someone else announces themselves. Tested with the silent phase of `linktest`
  and a PC joining the lobby; not yet with a game.
- [x] **Know a host for what it is.** The plugin watches `XNetCreateKey` / `XNetRegisterKey` /
  `XNetUnregisterKey` (a jump at each function's start, in `src/hook.c` / `src/host_xenon.c`), so a listening
  console joins for another member only when the game here is hosting, and a console playing alone is never
  pulled in. Tested on a retail-mode console; coexists with Proto. Needs the plugin to persist (the slot).
- [x] Member cap and overflow lobbies: twelve members, then the game's next lobby. Tested with a build that takes
  one member per lobby.
- [x] Off by default (`a 1` turns it on).
- [x] The notice in the configuration UI that members see each other's IP address.
- [x] A named room overrides the automatic one.
- [x] **A public directory of hosted games.** A host in a public lobby publishes a readable entry (title, name,
  lobby, players); the page lists the titles, those hosted now first, and joins a title's lobby. Tested with the
  test title hosting on a console and the PC program reading, and the other way round. The players of the first three titles are
  counted in their lobbies. Not tested: a real game hosting (only its name was read), and more than a handful
  of entries.
- [x] **A lobby of the host's own, and a choice for the searcher.** A game that starts hosting asks its player
  to name a lobby (system keyboard over the game); named, it gets a room of its own with a code to tell friends
  and a directory entry; cancelled, the game stays on the player's own network. A game that searches joins its
  title's one lobby, or its player picks from a system message box. Several games of one title can so be hosted
  at once. Tested on a retail-mode console over a real game, with hosting and searching simulated by
  development commands and lobbies published from a PC: the dialogs, the cancel, the directory entry, a PC
  joining by the room name, the choice with "More lobbies". Not tested: a real game's own hosting and search
  driving it, two consoles, and the page's new rows on a console. The test title's real session key did bring
  up the naming question, a search followed by hosting leaves the joined lobby and asks, and a title change
  with a question up is survived.
- [ ] **A real game is not yet seen as hosting.** With a real game in its hosted System Link lobby the plugin
  saw the session key made but never registered, so `host_hosting()` stayed 0 and the naming question did not
  come by itself: that game registers its key some other way than the watched call. Told by hand that the game
  hosts, the rest worked with the real game: the question over the game's lobby screen, the lobby opened, and
  xenia-edge, given the room name, joined the console's match (its player appeared in the console's lobby).
  Host detection needs to cover how such games register.

## 5. xenia-edge compatibility, proven

- [ ] xenia-edge's own room code across two networks against a console.
- [ ] More than two players, consoles and emulators mixed. A console, xenia-edge and the PC program were in one
  room, all connected to each other, on one network; no game was played among three.
- [x] Tests to rerun when the room protocol changes: `tests/check_upstream.py` looks for the protocol's constants
  in a xenia-edge checkout, `tests/loopback.sh` connects three members of this project's own code.

## 6. Release

- [ ] One download with the licence texts; a store listing.
- [ ] A short user guide and a list of tested games.

## 7. Live-style matchmaking (research)

- [ ] Find out whether a console's network stack will exchange keys under an online-type session key with no
  Xbox Live behind it. The answer decides whether this is feasible.
