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

## Updates

When the plugin starts it asks GitHub once for the page of the newest release (`.../releases/latest`, headers
only) and reads the tag from where that redirects to. A tag `v` plus up to four numbers that is higher than the
build's own (`SILTA_VERSION` in `src/update.h`) brings the notification "Silta360: Update available. Open
Silta360 to install it."; anything else, or no answer, brings nothing. The versions are also in the state apps read.
The request tells GitHub the console's IP address and nothing else. A release is tagged with the version in
`src/update.h` and a `v` before it.

The app installs an update itself, and the Silverdash360 plugin opens the dashboard's store: [UPDATER.md](UPDATER.md).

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
- **Relays.** TLS websocket connections with certificate checks. The built-in list (`relay_defaults` in
  `src/relay.c`, and the website's own copy in `site/page.js`) is `wss://nos.lol`, `wss://relay.nostr.net`,
  `wss://relay.snort.social`, `wss://relay.ditto.pub` and `wss://nostr.mom`. Three are used at a time, in that order;
  the others are spares. A room needs one relay in common between members, so the list is the same for everyone, and
  its first three stay first: versions up to 1.1.1 know only those.
  A relay that fails twice in a row, or says that it will always refuse, rests for 5 min and the first one that is
  free takes its place. The rest doubles each time, up to an hour. After it the earlier relay is gone back to, but
  only while the other two connections work. When nothing was connected, the network was at fault, and all rests end.
  The website reads all five at once.
  A relay that closes the subscription is asked again after 2 s, then at doubling intervals up to 5 min, unless it
  says that it will always refuse. Until it takes the subscription it is not counted as up, as it delivers nothing.

Relays only ever see the tag and sealed signalling. Game traffic never passes through them.

**Names (this project's own addition).** Once two members are connected, each tells the other what its player is
called: on a console, the gamertag of the first signed-in profile. It goes over the same direct link as the game's
frames, in messages of at most 13 bytes: `S`, `n`, one byte holding a count that goes up when the name changes
(bits 7-4, from 1 to 15), the number of the last part (bits 3-2) and of this part (bits 1-0), then up to 10 bytes of
the name. A gamertag is one or two messages; no text means no name any more. They are sent on connecting, three
more times a second apart, then every 30 s, and from the start again after a change.

- An Ethernet frame is never under 14 bytes, and every member, xenia-edge included, drops anything shorter before
  looking at it, so a member that knows nothing of names is not disturbed. Tried: an older build of this
  project's PC program, and xenia-edge in a game's lobby with a console that sends them.
- Names go only to connected members, never through the relays: a public lobby's key follows from its
  predictable name, so anything in the signalling could be collected by someone who never joins.
- A name is not proof of who it is, as anyone can send any. The room id stays the identity; two members with
  one name are shown as "Name (09BD)". It is a stranger's text: printable ASCII, at most 15 letters, shown and
  nothing else, and never logged.
- The link is not encrypted, so someone on the network path can read the name, as they can see the addresses.

## Lobbies

A **named room** is one the player chose; everyone who gives the same name is in it. The plugin keeps it across
titles and restarts.

**Automatic lobbies** are on unless the player turns them off, but do nothing until the player has closed, once,
a notice of what they share: no lobby is listened in or joined, nothing is listed and no gamertag is sent before
that. The app shows the notice the first time its page is open with the plugin running. A console's launcher
can start the plugin before any app was opened, so the plugin shows a short form of it itself, over the game,
the first time a game hosts or looks for players. The notice tells and does not ask; its second button leads
to turning automatic lobbies off. With them on and no named room, the plugin
takes the room named `Silta360 lobby XXXXXXXX`, with the running game's title ID as eight hexadecimal digits,
and at first only **listens** there: it connects to the relays and reads the room's announcements, but publishes
nothing, so nobody can tell it is there or learn its address. It **joins** when either happens:

- the console sends System Link traffic, which is a game searching for sessions, or
- the game running here is hosting a session and someone else announces themselves in the lobby. A host sends
  nothing until a search reaches it, so without this it would never meet the searchers; the plugin knows the
  game hosts by watching the system calls a host makes (see "Telling a host apart" below).

Joined, it carries the game's frames. After two minutes without System Link traffic of its own it leaves and
listens again. It leaves for good when the game ends. A named room always wins over the automatic one.

**Telling a host apart.** A game that hosts a session makes and registers a session key with the system; a game
that only searches does not. The plugin watches the system calls that do this by placing a jump at the start of
each, so it knows whether the game running now hosts: `XNetCreateKey`, `XNetRegisterKey` and
`XNetUnregisterKey`, which a game calls itself, and the pair the system's own session functions register and
unregister a session's key with (xam exports 0x7C and 0x7D). Most games host through the session functions and
never call the first pair: the system makes the key for them, which the first call still shows, and registers
it with the second pair. A joiner registers a key too, but one its console did not make. With that, a listening console joins the lobby only when it searches itself, or when it is
hosting and someone else announces. A console that is only playing — neither hosting nor searching — stays
listening and is never pulled in, so its address is not shared while it plays alone.

Watching those calls means writing into the system's own code in memory, which needs a modified console and the
plugin to stay loaded (it undoes the change when it unloads cleanly; a plugin loaded into one title and then
replaced could not, which is another reason host-watching belongs to the persistent slot deployment). Where the
plugin cannot place the watch, it falls back to the older behaviour: it joins for anyone who announces, and a
console that joined and then sent nothing ignores others for ten minutes so a single-player session is not pulled
in over and over. The watch does not touch the module's exports or callers' import stubs and leaves other
software's hooks in place, so it coexists with a boot-time plugin such as Proto. It does not require one, either:
the code-writing comes from the base console modification, so the watch installs whether or not such a plugin is
present, and it works on a console that blocks Xbox LIVE (the room transport reaches the relays and STUN, which are
not LIVE servers).

**A host's own lobby.** One shared lobby per game would put every host of that game in the same room, where a
searching game takes whichever answers first. So where the plugin can tell a host apart, a game that starts
hosting gets a lobby of its own:

- The plugin asks the player, with the system's on-screen keyboard over the game, to name the lobby. The
  suggestion is "GAMERTAG's lobby". With a name, the plugin makes a five-letter code, joins the room
  `Silta360 lobby XXXXXXXX CODE` and lists it in the directory with the name. The code is what the player tells
  friends; the whole room name is what a xenia-edge player sets as the room.
- Cancelled (B), the game is not shared at all: no room, no directory entry, and the shared lobby is not joined
  for it either. System Link on the player's own network works as it always does. The question comes again the
  next time the game starts hosting.
- A game that searched first and then hosts is taken out of the lobby its search joined, and its player is
  asked: a session is never shared before that.
- The host stays in its lobby for as long as it hosts, and leaves two minutes after it stops. Hosting again within
  that time keeps the lobby and its code, without a new question. Searching within that time closes the lobby
  at once: the player wants someone else's game.
- A game that searches is put in the lobby its title has when there is one, without a question. With several,
  the plugin shows a system message box over the game with the lobbies, the fullest first, each as "NAME CODE
  (players)". A message box takes three buttons, so more than three lobbies are shown two at a time with "More
  lobbies". B joins nothing for a minute. After the choice the player searches again in the game: the game went
  on searching behind the box and found nothing.
  A console that searched earlier and waits in the shared lobby with nobody connected is moved the same way at
  its game's next search, once a host has opened a lobby.
- With no lobby listed for the title, the game's shared lobby is used as described above. That is also what a
  console that cannot tell hosts apart hosts in. When nobody has announced themselves in the shared lobby
  either, the player is told so in a message box ("Nobody is hosting this game over Silta360 right now…"), once
  each time the game is started: some games search for as long as their list is open, and a box at every search
  would be in the way. It waits until the list has been read for eight seconds.
- A private room is easily forgotten: set some day, it keeps the console out of every public lobby. So when a
  game searches from a private room that nobody else is in, and public lobbies of the game are listed, the
  plugin shows them in a message box with "Stay in ROOM" as the first button. Staying, or B, asks nothing more
  for ten minutes. Choosing a lobby forgets the private room and joins the lobby. With more than two lobbies
  they are shown one at a time, with "More lobbies". This needs automatic lobbies on, and is not done for a
  room joined as a visit from an app.
- The codes use letters only, and none that reads as a digit, so a code is never mistaken for the number of a
  shared lobby (`Silta360 lobby XXXXXXXX 2`).
- The dialogs are the system's own (`src/ask.c`). The system shows one at a time; when it refuses, the plugin
  asks again five seconds later. The plugin does not unload while a question of its is on screen. When a title
  ends with a question up, the system takes the dialog down without answering it, so the plugin gives the
  question up as cancelled.
- While a game runs with automatic lobbies on, the plugin reads the directory all along, so that the list is
  there when the game searches.

Things to know:

- The lobby name is this project's own convention. xenia-edge has no default System Link room, so its users
  meet a console's lobby only by setting that same room name.
- Members of a room connect to each other directly and so see each other's IP addresses, and are sent each
  other's gamertags (which the games show them anyway). The addresses travel in the sealed offers and answers,
  and a public lobby's key follows from its predictable name: anyone who watches the relays for that lobby can
  read the addresses of members that connect there, without joining. Only a room with a name others cannot
  guess keeps them to its members. Sealing each message to its one recipient would end compatibility with
  xenia-edge. The app's notices and the host's naming question say so;
  a searcher who joins a lobby automatically is asked nothing, having been told by the notice.
  With automatic lobbies
  on, that happens whenever this console hosts or searches for players of the game it is running. On a console
  where hosting cannot be told apart (above), it can also happen for up to two minutes whenever someone else
  searches for the game, even if this console is playing alone. The notice says so on such a console.
- While listening, the relays see this console's address and which lobby it reads, as they do for any member.
- To see a game's first frame the plugin holds the network stack's frame callbacks for as long as automatic
  lobbies are on. Only one module can hold them, so another plugin that wants them cannot work at the same
  time. With automatic lobbies off they are held only while in a room.
- The frames that start the lobby are sent before the room is joined; games repeat their searches, so the next
  ones get through.
- A lobby takes twelve members. Listening tells the plugin how many have announced themselves in the last
  minute; a console about to join a full lobby listens in the game's next one instead (`Silta360 lobby XXXXXXXX 2`,
  then `3`, up to `8`) and joins the first that has room. It starts from the first lobby again each time it goes
  back to listening. Members that only listen are not counted, since nobody can see them.

## Configuration (planned)

One .NET library holds the pages and the logic (room list, join, status, settings). Two hosts use it:

- a **Silverdash plugin**, so players configure from the dashboard;
- a **standalone .NET app** for consoles running another dashboard.

Both talk to the console plugin over a local control channel (below). The
plugin keeps its settings itself, in `silta360.ini` beside it, and joins the kept room when it loads, so a room
survives a title change and a restart. The file's lines: `room=NAME`, `auto=1` or `auto=0` for automatic lobbies, `notice=1` once the notice was closed,
`notify=1` or `notify=0` for the pop-up notifications, `xbox=0` to never carry original Xbox games
(they are carried without the line, [ROADMAP.md](ROADMAP.md) item 10), `guide=1` or `guide=0` for the menu on a
double press of the Guide button, `lang=CODE` for a language picked over the console's
([TRANSLATING.md](TRANSLATING.md)),
and a `relay=wss://...` line for each relay to use in place of the built-in ones (up to four, all used at once). Everyone in a
room has to share at least one relay.

Relays are checked against ten built-in root certificates. A relay that chains to another root needs that root,
as PEM, in `roots.pem` beside the plugin (up to 24 KB), which is read when the plugin starts.

## The directory of hosted games

Lobbies cannot be found from the relays without knowing the game, and a host that waits says nothing in its
lobby. So a console that hosts in a game's public lobby also publishes one entry about it, and anyone can read all
entries with one request. This is this project's own addition; xenia-edge neither publishes nor reads it, and
nothing about rooms changes.

- **Who publishes:** only a console with automatic lobbies on, no named room, and a game that the plugin knows
  to be hosting. A room with a name of the players' own is never published. Entries carry no
  address; the publisher is a key made when the plugin loads and used for nothing else. The only text of the
  player's in an entry is the lobby name they typed or accepted, and the suggestion has their gamertag in it.
- **The entry** is a Nostr event of kind 31360, an addressable kind: a relay keeps the latest per publisher and
  title. Its text is a sentence for people ("Hosting NAME on Xbox 360 System Link, 2 players. Join with Silta360:
  lobby XXXXXXXX."), and its tags are for programs: `d` the title id as eight hex digits, `title` the game's name,
  `lobby` the lobby's number, `code` and `name` the code and the typed name of a host's own lobby (left out for
  a shared lobby), `players` how many are in it counting the host, `status` `hosting` or `ended`,
  `expiration` three days on, and `alt` the sentence again for clients that do not know the kind.
- **When:** as hosting starts, every two minutes while it goes on, sooner when the number of players changes, and
  once more with `ended` when it stops. An entry that says `hosting` and is older than five and a half minutes
  counts as history: its host went away without saying so.
- **The name** is read from the running game's own description of itself; a game without one is published by
  its title id alone.
- **Reading:** on the request `b` the plugin asks the relays for the entries of the last three days and keeps
  them for a minute and a half; the page asks again while it is shown. With automatic lobbies on, the plugin also reads them for as long as a
  game runs (see "A host's own lobby"), which is one more set of relay connections under the game.
  Each host's own lobby that is there now is a row of its own, with its code and name; a title's shared lobbies
  and its past are one row. Rows are listed with those hosted now first, then by when they were last hosted. The players of a title are
  the largest count any of its present hosts gives for each lobby, added up: the hosts' own word.
- **Counting:** for the first three titles of the list the reader does not take the hosts' word. It asks the
  relays for the announcements of each title's hosted lobby and counts who announced themselves in the last 75
  seconds, as a console listening in a lobby does; nothing is sent there. A host that waits does not announce
  itself, so a lobby counts at least as many as it has hosts now. xenia-edge players in the lobby are counted
  like anyone else. An entry that claims players who are not there shows as its host alone. Titles F0000000 to F0FFFFFF are kept for tests and not listed.
- **Joining from the list** is a visit (`v ROOM`) to the title's first lobby with a host in it: the room is not
  kept over a restart, and the plugin leaves it when that game, once started, ends.
- **Trust:** anyone can publish an entry. The plugin takes every field as a claim, bounds it, strips what is not
  text from names, and does nothing because of an entry; the page only shows them and joins a lobby when the
  player says so. A relay ends the connection of a client that sends text that is not UTF-8, so names are cleaned
  before publishing too.

`silta.exe --games` lists the directory from a PC, `silta.exe --lobbies TITLE` lists the hosts' own lobbies of one
title, and `silta.exe --host TITLE NAME [PLAYERS] [LOBBY|CODE] [ended|hosting] [LOBBY NAME]` publishes an entry,
for tests.

## Notifications

The plugin tells the player what it did with the system's own pop-up notifications, so it is seen inside a game:
when it joins a game's lobby (or another lobby because the first is full), when it leaves a lobby nobody plays
in, when it joins a named room, when a host's own lobby opens (with its code) or is joined, when hosting in it
ends, starts again or the lobby closes, when a host keeps
its game on its own network, and when a player connects or leaves, by name ("NAME connected to the lobby", or
"a player" for a member that sent none within a few seconds). A member that a direct connection could not be made
with is said once ("couldn't connect to a player in the lobby"), and counted in the app for as long as it stays
in the room unreached; the connection is tried again at each of its announcements. This is known only when
both sides tried: a member that never answers an offer shows the same, one that never sends its offer does not. Listening in a lobby says nothing.
`notify=0` in the settings file, or the page's Notifications row, turns them off. The system draws them only
over a title that is presenting frames, and apart from the picture a screenshot takes. It also shows one only
when a thread of the running title's process asks: the plugin's own thread belongs to the system, so each
notification is asked for by a short thread the plugin starts in the title's process.

## The control channel

Nothing of it crosses the network. The plugin holds one control table in its image: a 16-byte mark, the table's
own address, a version, and two functions (`src/control.h`). An app finds the plugin's module by name
(`silta360.xex`), searches the image for the table and calls through it. `siltaload.dll` does this for apps:

- `silta_request(command)` leaves a one-line command (`j ROOM`, `l`, `a 1`, `a 0`, `r URL`, `r`, `n 1`, `n 0`, `v ROOM`, `b`, `g CODE`, `g`) for the plugin's
  own thread, which takes them one at a time. A second request before the first was taken is answered "busy".
- `silta_state(out, bytes)` copies what the plugin last published about itself: in a room or not, relays up,
  frame counters, its clock, the kept room's name, the relays in use, up to eight rows from the directory of hosted games with the codes and names of hosts' own lobbies, the code
  of the lobby the plugin is in, and up to eight of the room's other members
  with how each is connected (on this network, or across the internet). The plugin republishes about five times
  a second. An app built against an older or newer structure gets the fields both know.
- `silta_slot_state` and `silta_slot_set` (`src/slot.h`) read and change the launcher's settings file, not the
  plugin: see [LOADING.md](LOADING.md).

The functions run on the app's thread and touch only memory of the plugin's; they make no network or room calls.
A system plugin built with xsdk has no export table, which is why the table is found by search.

## Memory and threads on the console

The plugin keeps one range of addresses (2 MB) and takes memory for it from the system's small share in 64 KB
pieces as it is used, giving free pieces at the end back; it frees the range on unload. In a two-player game
it used about 200 KB. Its threads' stacks come from the same share: 64 KB for the threads that run the peer
connection code (the room, its connections, the sender), 32 KB for the others (relays, commands, update check). It runs with its own small C library, without floating point
or vector instructions, and uses the system's sockets.

## Live sessions (research)

xenia-edge also lists Live sessions on the relays (addressable events of kind 35360) and opens a room per
session. Joining that from a console means answering the game's Live calls without Xbox Live, which is a much
larger job than carrying System Link frames. It is not planned in detail yet; the room and relay code here is
the part it would share.

## Known problems

- **First connection can drop.** On a mobile-network path the first connection of a session dropped twice while
  idle and was re-established automatically. Not seen on a LAN.
- **Scale.** Games have been played by two. Three members have been connected in one room, without a game.
- **A changed build after an unload.** Unloading the plugin after it had automatic lobbies on, and then loading
  a different build of it without restarting the console, restarted the console about a dozen seconds later in
  three of five tries. The same file loaded again never did (some twenty tries), nor did a different build when
  automatic lobbies had been off (eight). The cause is now understood: a hardware thread still holding the old
  jump that host-watching wrote over a system function finishes it into the old entry address after the image
  is freed, which on a *different* build at the same base is now the wrong code. The durable fix (a persistent
  dispatch outside the image) needs executable memory that survives an unload, and on the retail kernel the only
  executable memory is a loaded image's code pages — so it is not built for now. **An update of the plugin
  applies on a console restart** (the persistent slot the watch is for restarts to update anyway; restart
  between build swaps while developing). Full analysis and the two shelved fixes: [reload-crash.md](reload-crash.md).
- **Loading.** Loading from a launcher plugin slot and on software-only exploits is not tested
  ([LOADING.md](LOADING.md)).
- **Trust.** A relay whose certificate chains to a root outside the built-in ten needs `roots.pem` (above).
- **Clock.** Members whose clocks differ by more than 60 s ignore each other. The plugin takes the time from an
  SNTP server (`time.cloudflare.com`); where that is blocked, the console's own clock has to be right.
- **Ping limit.** Games refuse System Link hosts that answer too slowly. Launchers have an option that removes
  the limit, and the plugin removes it itself where none has. The place is one instruction inside a system
  module, known per kernel build: the table (`src/ping.c`) has the 27 retail builds DashLaunch's source lists for
  its own option, 9199 to 17559, and development kits 9199, 17150 and 17489. It is written only if the build matches and
  the instructions there are the expected ones; otherwise the launcher's option is still needed, and the log says
  so. The plugin puts the instruction back when it is unloaded, and leaves it alone when a launcher removed it.
  How far this is checked: the expected instructions were read in the system's files for retail 9199, 17150,
  17489 and 17559 and for the three development kit builds; the other retail builds are taken from the launcher's
  list and guarded by the same comparison. On a console: 17559 only, by comparing memory with the launcher's own
  result and by the plugin recognising the launcher's change; not yet tried with a slow host and the launcher's
  option off, nor on a development kit.
