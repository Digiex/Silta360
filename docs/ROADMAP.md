# Roadmap

Ordered so that each step removes the biggest remaining risk to "install and play". The state of each piece is in
the README's table.

## 1. A plugin that can be trusted on the console

- [x] **Load from a running app, on any kernel.** `silta_load` (`src/load.h`) loads the plugin from a title through
  a thread of the system process; `siltaload.dll` gives the same call to .NET apps. The plugin then stays until the
  console restarts. Tested on a retail-mode console from the loader title.
- [ ] **Stalls around title changes.** The plugin (and other plugins with sockets) can stop answering when a game
  starts. Seen again right after the load test above. Everything else rests on this.
- [ ] **Load from a launcher's plugin slot** (`launch.ini`), for consoles that have one. Not tested.
- [ ] **Softmod consoles** (see [LOADING.md](LOADING.md)): test the app-loaded path there.
- [ ] **Stay in the room** across titles, and rejoin after a restart.
- [ ] **Clock.** Set the time from the network when the console's clock is more than a minute off.
- [ ] **Certificates.** Roots for more relays than the three defaults.

## 2. Settings and a control channel

- [ ] Settings file on the console: room, relays, automatic lobbies on or off.
- [ ] A local control channel for apps on the same console (join, leave, state, peers), replacing the
  development UDP commands.
- [ ] State a UI can show: relays up, peers, kind of connection, counters.

## 3. Configuration UI

- [ ] One .NET library with the pages and logic, which also loads the plugin when it isn't loaded.
- [ ] A Silverdash plugin and a standalone app for other dashboards, both made from that library.
- [ ] Install step: the app puts the plugin in place, and adds a plugin slot where the console has them.

## 4. Automatic per-game lobbies

- [ ] Join a room derived from the title when a game searches or hosts; leave when idle.
- [ ] Member cap and overflow lobbies.
- [ ] Opt-in, with a notice that members see each other's IP address.
- [ ] A named room overrides the automatic one.

## 5. xenia-edge compatibility, proven

- [ ] xenia-edge's own room code across two networks against a console.
- [ ] More than two players, consoles and emulators mixed.
- [ ] A compatibility test to rerun when the room protocol changes.

## 6. Release

- [ ] One download with the licence texts; a store listing.
- [ ] A short user guide and a list of tested games.

## 7. Live-style matchmaking (research)

- [ ] Find out whether a console's network stack will exchange keys under an online-type session key with no
  Xbox Live behind it. The answer decides whether this is feasible.
