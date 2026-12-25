# Design

## Parts

```
 game ── System Link frames ── console network stack
                                   │  (Ethernet intercept callbacks)
                             Silta360 plugin
                 ┌─────────────────┼──────────────────┐
           Nostr relays       STUN server        other members
        (find each other)   (learn own address)   (direct UDP, ICE)
```

- **Frame bridge.** The plugin registers the system's Ethernet intercept callbacks. System Link frames are IPv4
  with source address 0.0.0.1. Frames the game sends go to the room; frames from the room are handed to the
  network stack as received. Only one module can hold these callbacks at a time.
- **Room.** A set of peers that share a secret. The portable code in `src/room.c` does discovery and signalling.
- **Connections.** One ICE agent per peer (libjuice), all on one UDP port. Every datagram is one whole Ethernet
  frame. Broadcast frames go to every peer; other frames go to the peer that last sent from that MAC address.

## Room protocol

This is the test-room protocol of xenia-edge, implemented independently so that both can share a room.

- **Keys.** From the room secret, HKDF-SHA256 derives a public *tag* (info `xenia room tag`) and a 32-byte *key*
  (info `xenia room key`). For a named room the secret is the bytes of the name.
- **Events.** Members publish ephemeral Nostr events of kind 23360 with tag `["x", <tag>]`. Each member signs
  with a fresh key pair made when it joins.
- **Content.** base64 of a 12-byte nonce, the AES-256-GCM ciphertext and the 16-byte tag; the additional data is
  the kind as text. Inside is JSON: `{"t": "hello" | "offer" | "answer" | "bye", "from", "to", "sdp", "nat"}`.
- **Flow.** A member says hello on joining and every 30 s. Of two members, the one with the larger id sends the
  offer. Events older than 60 s are ignored, so clocks must be roughly right. A connection attempt gives up
  after 30 s and is retried on the next hello.
- **Relays.** TLS websocket connections with certificate checks. The built-in list is `wss://nos.lol`,
  `wss://relay.nostr.net` and `wss://relay.snort.social`; a room needs one relay in common between members.

Relays only ever see the tag and sealed signalling. Game traffic never passes through them.

## Lobbies (planned)

- **Named rooms.** Players agree on a name and type it once. Private by obscurity of the name; the UI should
  generate long random names and offer them as something easy to share.
- **Automatic per-game lobbies.** When the plugin sees a game broadcast for System Link hosts, or host one, it
  joins a room derived from the title (and probably the title version, since players on different versions
  usually cannot join each other). Open questions:
  - A room is a full mesh. It needs a member cap and overflow lobbies.
  - Everyone in a lobby learns the others' public IP addresses. Public lobbies must be opt-in with a clear notice.
  - xenia-edge does not join such rooms by itself; its users can set the same room name by hand.
- **A named room overrides the automatic lobby** while it is set.

## Configuration (planned)

One .NET library holds the pages and the logic (room list, join, status, settings). Two hosts use it:

- a **Silverdash plugin**, so players configure from the dashboard;
- a **standalone .NET app** for consoles running another dashboard.

Both talk to the console plugin over a local control channel (below). The
plugin keeps its settings itself, in `silta360.ini` beside it (`room=NAME`), and joins that room when it loads, so
a room survives a title change and a restart.

## The control channel

Nothing of it crosses the network. The plugin holds one control table in its image: a 16-byte mark, the table's
own address, a version, and two functions (`src/control.h`). An app finds the plugin's module by name
(`silta360.xex`), searches the image for the table and calls through it. `siltaload.dll` does this for apps:

- `silta_request(command)` leaves a one-line command (`j ROOM`, `l`) for the plugin's own thread, which takes
  them one at a time. A second request before the first was taken is answered "busy".
- `silta_state(out, bytes)` copies what the plugin last published about itself: in a room or not, relays up,
  peers, frame counters, its clock, the kept room's name. The plugin republishes about five times a second.

The functions run on the app's thread and touch only memory of the plugin's; they make no network or room calls.
A system plugin built with xsdk has no export table, which is why the table is found by search.

## Memory and threads on the console

The plugin allocates one arena from the system's share of memory (2 MB, falling back to 1 MB) and frees it on
unload. In a two-player game it used about 200 KB. It runs with its own small C library, without floating point
or vector instructions, and uses the system's sockets.

## Live sessions (research)

xenia-edge also lists Live sessions on the relays (addressable events of kind 35360) and opens a room per
session. Joining that from a console means answering the game's Live calls without Xbox Live, which is a much
larger job than carrying System Link frames. It is not planned in detail yet; the room and relay code here is
the part it would share.

## Known problems

- **Starting under a dialog.** While a system dialog waits for the player, hardware thread 2 gets no time. The
  plugin keeps its own work off that thread, but its first thread starts there, so a plugin loaded while a dialog
  is up starts only when the dialog closes.
- **First connection can drop.** On a mobile-network path the first connection of a session dropped twice while
  idle and was re-established automatically. Not seen on a LAN.
- **Scale.** Only two-player rooms have been tested.
- **Loading.** Loading from a launcher plugin slot and on software-only exploits is not tested
  ([LOADING.md](LOADING.md)).
- **Trust.** The built-in root certificates cover only the three default relays.
- **Clock.** Members whose clocks differ by more than 60 s ignore each other. The plugin takes the time from an
  SNTP server (`time.cloudflare.com`); where that is blocked, the console's own clock has to be right.
- **Ping limit.** Games refuse System Link hosts that answer too slowly unless the console's launcher removes
  that limit.
