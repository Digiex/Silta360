# Silta360

*Working name. "Silta" is Finnish for bridge.*

Silta360 lets Xbox 360 consoles play System Link games with each other over the internet, with no account and no
server of its own. It runs as a small plugin on a modified console and is compatible with the rooms of the
[xenia-edge](https://github.com/has207/xenia-edge) emulator, so consoles and emulator players can meet in the same
game.

**Status: early development.** The pieces below work in tests, but there is nothing to install yet.

## Goals

- **Easy to use.** Install it and play. No registration, no port forwarding, no PC left running.
- **Open.** The source is public and free to use, change and share for noncommercial purposes. Anyone can adopt
  it: any dashboard, any emulator, any front end.
- **Lightweight.** It fits in the little memory a console leaves to plugins and stays out of the game's way.
- **System Link now, maybe a Live replacement later.** The design keeps room for session matchmaking.
- **Decentralised.** Players find each other through public Nostr relays and then talk directly. Nobody runs "the
  Silta360 server", so nobody can switch it off.
- **xenia-edge compatible.** It speaks the same room protocol, so a console and xenia-edge can share a lobby.
- **Configuration from the couch.** A Silverdash plugin and a standalone .NET app, built from the same pages and code.

## How it works

1. A game sends its System Link frames as usual. The plugin picks them up from the console's network stack.
2. Players who want to play together join the same *room*, named by a shared secret.
3. The plugin finds the room's other members through Nostr relays (signalling only, sealed with the room's key).
4. It opens a direct, NAT-traversing UDP connection (ICE) to each member.
5. Frames travel over those connections. Each side hands them to its game as if they came from the LAN.

Details are in [docs/DESIGN.md](docs/DESIGN.md).

## What works today

| Piece | State |
|---|---|
| Room protocol (relays, sealing, signalling) in portable C | Working |
| Direct connections through NAT (libjuice) | Working |
| Console plugin carrying System Link frames | Working in tests on a retail-mode console |
| Room kept across titles and restarts, time from the network | Working |
| Console ↔ xenia-edge in one room, one LAN | Raced a full game lobby and race; three members (console, xenia-edge, PC program) connected to each other |
| Console ↔ xenia-edge across two networks | Worked through the PC program in this repo in front of xenia; xenia's own room code on that path is not tested yet |
| PC development program (`silta.exe`) | Working |
| Automatic per-game lobbies (off by default) | Working with a test title: joins on its own search, and (when the game hosts) when another member announces. Hosting is detected by watching the session-key calls. No real game tried yet |
| Configuration app for the console (.NET, Xbox 360 ADK) | Working on a retail-mode console |
| Silverdash plugin with the same page | Working on a retail-mode console |
| Control channel for apps on the console | Working |
| Loading the plugin from an app (`silta_load`, `siltaload.dll`) | Working, from a native title and from the .NET app |
| Loading from a launcher's plugin slot | Working, and the page can set the slot; see [docs/LOADING.md](docs/LOADING.md) |
| Lobbies that fill up, own relays, more root certificates, per-player state | Working in tests |
| Public directory of hosted games, listed in the page | Working with a test title; no real game has hosted yet |
| A named lobby of the host's own with a code to share, and a choice of lobbies for the searcher | Dialogs and logic working over a real game on a retail-mode console, with hosting and searching simulated; seven real games on a retail-mode console bring the naming question by themselves when they host, and with one of them xenia-edge joined the console's match through such a lobby; the searcher's choice is not yet driven by a real search |
| Pop-up notifications for lobbies, rooms and players | Sent on the console; not yet seen on a screen |
| Consoles started by a software-only exploit | Not tested |
| Live-style session matchmaking | Research only |

Known problems are listed in [docs/DESIGN.md](docs/DESIGN.md#known-problems).

## Layout

| Path | What |
|---|---|
| `src/room.c`, `relay.c`, `ws.c`, `nostr.c`, `util.c` | The room protocol, portable |
| `src/directory.c` | The public directory of hosted games, portable |
| `src/ice_juice.c`, `ice_none.c` | Direct connections (libjuice), or a stub |
| `src/main_xenon.c`, `plat_xenon.c`, `juice_shim.c`, `libc_min.c` | The console plugin |
| `src/load.c`, `control_client.c`, `slot.c`, `load_dll.c` | For apps: loading the plugin, talking to it and setting a launcher slot, and the DLL that gives these to .NET apps |
| `src/loader.c`, `linktest.c`, `dialogtest.c` | Development titles: a loader, a sender of System Link broadcasts, and a load under a system dialog |
| `tests/`, `tools/` | Tests for the PC, and the generator of the built-in root list |
| `app/Shared`, `app/Silta360.App`, `app/Silta360.Plugin` | The configuration page and logic in C#, the standalone app, and the Silverdash plugin |
| `src/main_pc.c`, `plat_win.c` | The PC development program |
| `cfg/`, `shim/` | Build configuration for Mbed TLS and libjuice on the console |
| `docs/` | Design, loading, build notes and the [roadmap](docs/ROADMAP.md) |

## Building

See [docs/BUILDING.md](docs/BUILDING.md).

## Licence

Silta360 is licensed under the PolyForm Noncommercial License 1.0.0, with an additional condition: projects made
with it must reference this repository. See [LICENSE.md](LICENSE.md). In short: use it, change it and share it
freely, but not for money, and keep the notice.

The room protocol is not covered by the licence. Anyone may implement it; Silta360 itself follows the one
xenia-edge uses.

The libraries a build links in keep their own licences; see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
