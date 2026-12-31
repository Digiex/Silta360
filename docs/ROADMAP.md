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

- [x] **Languages.** The plugin's texts come from `strings/Plugin.resx`, and a translation is a file beside the
  plugin ([TRANSLATING.md](TRANSLATING.md)). Translations are checked against the characters the console's own
  fonts have. On a console the plugin took Finnish from the console's settings by itself, and each of
  its questions was looked at over a running game, in Finnish, Japanese, Russian, Korean, German, Greek and
  both kinds of Chinese, and a notification in Traditional Chinese.
  The plugin, the app and the website are in 30 languages beside English, machine translated: a native speaker has
  yet to read them. The app's settings have the language; picking one there was tried on a
  retail-mode console (Japanese, Korean, English and back to the console's own), and it is kept over a restart. The
  settings were looked at there in every language: Chinese in the app with the console set to it, the others in the
  Silverdash plugin.

## 2. Settings and a control channel

- [x] Settings file on the console: room, relays, automatic lobbies on or off.
- [x] A local control channel for apps on the same console (join, leave, state), see
  [DESIGN.md](DESIGN.md). The UDP commands are now a development build option.
- [x] State a UI can show: relays up, peers, counters, clock.
- [x] Pop-up notifications when the plugin joins or leaves a lobby or room and when a player connects or leaves,
  with a setting to turn them off. Seen on a screen over real games. At first none were shown: the system shows
  a notification only when a thread of the running title asks for it.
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
- [x] On by default, behind a notice shown once: nothing is shared before the player has closed it (in the app,
  or the plugin's own over a game). `a 0` turns automatic lobbies off.
- [x] The notice in the configuration UI that members see each other's IP address.
- [x] Gamertags: connected members tell each other their names (DESIGN.md, "Names"). The pop-ups name the player
  who connected or left, the app lists players by name, and the notices say the gamertag is sent. Seen on a
  console: both pop-ups for a named PC member, "a player" for xenia-edge, which still joined the console's game.
  Not tried: two consoles, a sign-out while connected, the app's list on a console.
- [x] A search from a private room with nobody in it offers the public lobbies, the room first; a search when
  nobody hosts says so once per game start.
- [x] A check for a newer release when the plugin starts, with a notification. Tried on the console against the
  real page (nothing newer, there is no release yet) and with a made-up newer tag. Not yet: showing it in the app.
- [x] A connection that cannot be made is said: a pop-up once per player, and a row and a count in the app.
  Tried between PC programs, one of them made unreachable (`SILTA_TEST_UNREACHABLE`); not yet on a console.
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
- [x] **Real games are seen as hosting.** A game that hosts through the system's session functions never
  registers its session key itself: the system makes the key and registers it with a second pair of calls,
  which the plugin now counts too. Tested on a retail-mode console with seven real games that have System Link:
  in each, choosing to host brought the naming question by itself. In six, Back kept the game on its own
  network and leaving the game's lobby was seen as the end of hosting; in the seventh a lobby was named and
  opened. With one of them xenia-edge, given the room name, joined the console's match. In one of them a host then stopped and searched: it heard that hosting
  ended, its own lobby closed at the search, and the search joined the game's shared lobby without being taken
  for a host. With a second of them the console and xenia-edge played
  a match both ways round: xenia-edge joining the console's named lobby, and the console's search joining the
  game's shared lobby where xenia-edge hosted. Not tested: a search in the other games, the choice between several lobbies with a real search,
  and two consoles.
- [x] **The plugin loads clear of the system's modules.** At its first address it covered the place the storage
  device picker loads at, and a game that asked where to save got an error box. See BUILDING.md.

## 5. xenia-edge compatibility, proven

- [x] xenia-edge's own room code across two networks against a console. Tried 2026-12-27 with xenia-edge
  20261227.2 on a Mac on a phone's hotspot and the console at home, plugin `2107c2a`, one private room: both ends
  reported a direct connection between public addresses. xenia-edge hosted a race and the console joined, then
  the console hosted; nothing between them but the relays' introductions. No frames dropped.
- [x] More than two players, consoles and emulators mixed. Same day: the console hosted a race for xenia-edge on
  the Mac (the other network) and xenia-edge on a Windows PC (the console's network), three players for over
  three minutes, each connected to the other two. Not tried: two consoles, more than three players, a race to
  its end, hours of play.
- [x] Tests to rerun when the room protocol changes: `tests/check_upstream.py` looks for the protocol's constants
  in a xenia-edge checkout, `tests/loopback.sh` connects three members of this project's own code.

## 6. Release

- [x] The two packages, each with the plugin, the guide and the licence texts: the standalone app
  (`Silta360-VERSION.zip`, which names the plugin for a launcher's slot) and the Silverdash360 plugin
  (`Silta360-Silverdash-VERSION.zip`). `tools/package.py` makes them and their store manifests, and stops when
  something is wrong with either; see BUILDING.md. Both pass the Silverdash360 store's own checks.
  Tried on a console from the zips of 2026-12-27 (before the rebuild of 2026-12-29 below), the first run of a plugin built without the development options:
  the app started and loaded the plugin; the plugin showed its notice, asked a hosting test title for a lobby
  name, and when a game searched it joined the game's lobby and connected to a PC there; Silverdash360 ran the
  plugin package and showed its page. Not tried from the packages: **Start with the console**, a named lobby
  seen listed, an update over an installed copy (by hand, and by the store, which may replace the folder the
  settings are in), and the plugin package in Silverdash360 1.0.
- [x] A user guide: [GUIDE.md](GUIDE.md), also in both packages.
- [ ] A list of tested games.
- [x] The first release: 1.0.0, 2026-12-29.
- [ ] The store listing. The store lists the Silverdash plugin, for Silverdash's users;
  the standalone app is a download for everyone else.
- [x] The app compiled ahead of time and made one file, on the kit's NuGet packages (1.5.0), from a profile
  recorded on xenia-edge, with the console parts rebuilt against xsdk's `adk` branch of 2026-12-28. On xenia-edge
  (2026-12-29) the app started, loaded `siltaload.dll` and the plugin, and the plugin read its settings. On a
  console the same day, from the zips: the app started and showed the plugin's state, the plugin joined a
  searching game's lobby and connected to a PC there, and Silverdash360 ran the plugin package and showed its
  page. The profile has no controller use in it.
- [ ] A release workflow that builds the packages on GitHub.

- [x] **Updating from the app** ([UPDATER.md](UPDATER.md)): the standalone app installs the newest release
  itself, the Silverdash360 plugin opens the dashboard's store page, and the app asks whether to restart the
  console now or later. Tried on a retail-mode console with a release served from a PC (2026-12-31). The first
  release that has it cannot be reached by it: 1.0.1 and older are updated by hand once more.

## 7. Title updates

Players may need the same title update of a game: whether a host with another version is refused or not shown
is up to the game. Nothing in Silta360 looks at the version yet, so two players in one lobby can fail to see each other
with no word of why.

- [ ] Read the running game's version, and say so when players in a lobby have different ones.
- [ ] Decide whether lobbies are separated by version. For: players only meet those they can play with.
  Against: the shared lobby's name is what a xenia-edge player types, and a version in it is one more thing to
  get right; a game whose update did not change its network code would be split for nothing.

What xenia-edge does (read in its source at 078e75d89): the game's LAN key, from the executable's header, is what
separates games; broadcasts made with another key do not decode. The title ID and the version are sent in the
clear beside each broadcast, and are compared only for a broadcast that fails to decode, to tell the game "older"
or "newer" when it asks. The version is in its public session listings too, but nothing filters by it and no
peer is refused over it. An update that changed the LAN key would split players by itself; whether any does was
not checked.

## 8. A PC program as the bridge for consoles that cannot run the plugin

An Xbox One or Series console plays many Xbox 360 games, System Link included, but runs no plugin. A program on
a PC on the same network could stand in for one: it joins the lobby as the plugin does, hands the console's
System Link traffic to the room and puts the room's traffic on the local network for the console. The same would
serve an unmodified Xbox 360.

- [ ] Find out what such a console's System Link traffic looks like on the wire next to an Xbox 360's, and
  whether the two play each other on one network at all.
- [ ] Capture the console's frames and inject the room's on the PC's network card. `silta.exe` has the room side
  and already bridges an emulator on the same PC (`SILTA_TUNNEL`); the capture side is new and needs a packet
  capture driver on Windows.
- [ ] Original Xbox games (item 10): their traffic has the same outer form, most name themselves in their
  frames, and a host is found by playing a search to it, so the program needs nothing the plugin alone knows.
- [ ] Lobbies without the plugin's view of the game: the program cannot see which game runs or whether it
  hosts, so the title comes from the traffic if it can be read there, or from the player.
- [ ] The ping limit: the plugin removes it on the console it runs on, and a console without the plugin keeps
  it, so matches may be limited to players near enough.

## 9. Live-style matchmaking (research)

- [ ] Find out whether a console's network stack will exchange keys under an online-type session key with no
  Xbox Live behind it. The answer decides whether this is feasible.

## 10. Original Xbox games

The console runs an original Xbox game in an emulator that gives the game a network card of its own. The
emulator takes the same frame callbacks the plugin uses, and only one module can hold them. While it holds
them, the console's own network stack sends nothing, and that stack is what the plugin's connections run on.

- [x] Stand aside: the plugin gives the callbacks up while the emulator's title runs, stock or modified builds
  alike, and treats it as no game for the lobbies. Before this, a console with automatic lobbies on left such a
  game without incoming network traffic. Tried on a console (2026-12-30) with the plugin loaded and automatic
  lobbies on: the game's search broadcasts reached the network, and as a host it answered searches sent to it.
### The plan for carrying these games

The aim: as easy as an Xbox 360 game. The player starts the game and opens its System Link menu; the plugin
does the rest with automatic lobbies on, and nothing is set up per game. Every rule below is written so that a
program on a PC could follow it from the network traffic alone (item 8), for other emulators and for consoles
that run no plugin.

**Precondition.** The emulator's network must work. A boot-time plugin can switch it off: Proto's log says it
disables the emulator's frame calls, and on such a console an original Xbox game has no network with or without
Silta360.

Three trials came first (2026-12-30, on a development console, the stand-in switched on with the development
command `E 1`; releases leave it off).

- [x] **Trial A: stand in for the emulator.** The plugin keeps the frame callbacks for itself and watches the
  two system calls the emulator makes, the one that asks for the callbacks and the one that sends a frame
  (`src/main_xenon.c`, "emulator"). When the emulator asks, the plugin notes its receive function and answers
  that it worked. From then on System Link frames from the network go to the game, address lookups and address
  assignment go to both, and the rest goes to the console's own stack, which the plugin's connections run on.
  Seen with a game running:
  - the plugin kept logging and answering commands, connected to its three relays and joined a lobby;
  - the game's searches reached the network, and the plugin saw each of them;
  - a hosting game answered a search played to it from a PC, through the plugin;
  - starting another game over the running one: the new game's emulator asked again and was served;
  - a game that changes to a second executable for multiplayer: the emulator kept what it had, nothing to do;
  - the same game started over itself: served again;
  - three games on three builds of the emulator.

  Not tried: a console in retail mode; frames from the room handed to the game, which needs a second player.
- [x] **Trial B: the running game's id, from the plugin.** The game's executable can be read at
  `\??\D:\default.xbe` while the game runs, and its header gave the same id and version as the frames (the
  development command `F`). Tried for a game started from a folder; not from a disc or a package.
- [x] **Trial C: the system's pop-ups over the emulator.** The notice shown before the first lobby came up over
  the game, with its buttons working. The notification that follows was handed to the system without error;
  whether it was drawn was not looked at.

What the trials turned up, to settle before the stand-in is on in a release:

- [ ] **The game's own internet traffic.** While the plugin stands in, only System Link, address lookups and
  address assignment reach the game. A game that goes online through the emulator (a replacement service for
  the original one) would get no answers. The two stacks share one hardware address and most likely one IP
  address, so the split has to learn which connections are the plugin's.
- [x] **The plugin used up the system's memory on a development console.** Found from the system's code and
  from its counters, read on the console:
  - The system has a small memory pool of its own, apart from the game's. Every system thread's stack comes
    from it, the plugin's threads and memory too, since the plugin is a system module.
  - A development console's dashboard leaves 2.3 MB of it free. The plugin took 1.9 MB when loaded and the rest
    when a room was joined: 24 KB were left and 25 requests had been refused within a second.
  - From then on nobody could start a system thread. The system starts one for many of its own jobs, ending a
    title among them; a development console's system stops on a debug check when that fails, which is what was
    seen. The build from before the stand-in did the same: this was not about original Xbox games.

  Changed: working memory is taken as it is used and given back (it was 2 MB, or 1 MB, at load), and threads
  have 32 or 64 KB of stack instead of 128 KB. The deepest stack use seen, with a file log on: 9 KB on the 32 KB
  threads, and with another member connected 25 KB on the 64 KB threads that run the peer connection code. Free
  in the system's pool,
  before and after the change, with three relays connected and nobody else in the room:

  | Console | Dashboard | Plugin loaded, before / after | In a room, before / after |
  |---|---|---|---|
  | Development | 2.3 MB | 0.44 / 1.5 MB | 0.02 / 1.16 MB |
  | Retail (with other plugins loaded) | 5.4 MB | 2.6 / 4.7 MB | 1.9 / 4.3 MB |

  A title start and exit with a room joined no longer stops the development console, and no request is
  refused; with one more member connected and a match being carried 1.0 MB stays free there, and the deepest
  stack use was 27 KB of 64. A retail console never ran out. Not measured: a room with many players.
- [ ] **The end of a game, exactly.** The plugin stops calling the emulator's receive function when that
  function is no longer what it was. The system's "the title is ending" answer was meant to stop it earlier
  and never said yes in the trials; games were started over running ones four times without trouble, but the
  moment between is not proven safe.
- [x] **Watching system calls on a development console.** Code there cannot be written in place; the write
  goes through the console's debug monitor where one is loaded (`src/hook.c`). The usual start of a function
  (the return address kept, then a call that saves registers) is now moved correctly, which the functions on
  that console needed, when the new stack frame is made among the moved instructions. Telling hosts apart
  works there as well since. Other consoles are written as before; that path was not run again after the
  change.

Then the build, in this order:

- [x] **Frames into and out of the room.** The room carries whole frames unchanged, hardware addresses
  included: these games check that a connecting console's frames come from the hardware address it names, and
  take only frames addressed to themselves or to everyone. Outgoing frames come from the watch on the transmit
  function; incoming ones are handed to the emulator's receive function. Both directions carried a match (see
  "Two players"). Still by hand: the stand-in is turned on with a development command and the room is joined
  by name.
- [x] **The lobby: the player is asked as the game starts.** A game starts its network within seconds of
  starting, long before its System Link menu is opened, and that is the first thing the plugin sees of it: the
  emulator asks for the frame callbacks. The plugin then reads the game's id, version and name from its
  executable (trial B), waits for the list of hosted lobbies, and asks over the game: "Would you like to join
  or create a System Link lobby for this game?"
  - **Join (N lobbies available)**, shown when lobbies of the game are hosted: one is joined at once, several
    are picked from the list Xbox 360 games use.
  - **Create a lobby**: the lobby's name is asked for as from an Xbox 360 host, and the lobby is opened and
    listed under the game's own name. It stays for as long as the game runs: such a game makes none of the
    calls a host is told by, so the player's choice stands for them.
  - **Play offline**, or Back: the game stays on the player's own network.

  Asked once for a game. A game that changes to another of its executables, or is started over itself, keeps
  what was chosen; the question comes again for another game or once the emulator was left. These games get no
  shared lobby and none by themselves. Nothing is asked with automatic lobbies off or a private room set; a
  private room carries the game as it is. The notice of what lobbies share is shown first where it was never
  closed.

  Tried on a development console (2026-12-31) with one game: the question with no lobby hosted and with two;
  a lobby created, listed and still listed after the two minutes at which an idle lobby is left; a lobby
  joined from the list; Play offline; the same game started over itself (not asked again, lobby kept); and
  with no profile signed in, where the game starts as usual and the lobby gets the name used without a
  gamertag. Not tried: a game with two executables.

  On a retail console with no boot-time plugin that switches the emulator's network off (2026-12-31): the
  question came over the game, a lobby was created and listed, a PC joined it by its code with xemu behind
  `silta.exe`, and a match hosted on the console was listed in xemu, joined and played; no frame was dropped.
  Ten starts and exits of the game, with about a hundred made-up broadcast frames a second arriving from a
  room all the while, each came back to the dashboard.

  Carrying these games is on. `xbox=0` in the settings turns it off. With automatic lobbies off and no private
  room, the emulator's request for the callbacks is passed to the system and the emulator holds them itself,
  as without the plugin. Nothing is carried then, and the console's own network hears nothing while the game
  runs, the plugin's connections included; the Guide button menu still works. When a private room is entered
  or automatic lobbies are turned on during the game, the plugin gives the emulator's registration back for
  it, takes the callbacks and stands in from there. Seen on a development console: a game started that way,
  a room entered from the menu, a PC in the room got the game's searches, and the game was left cleanly.

  The build with the menu, the repeat and the step-in, on a development console (2026-12-31): a game started
  with automatic lobbies off; they were turned on from the menu, the question came, a lobby was created; the
  console hosted a match, xemu behind `silta.exe` listed and joined it and both played, over a thousand frames
  each way with none dropped; the menu during the match told the lobby and one player connected. Then four
  starts and exits of the game with a hundred made-up broadcasts a second arriving from a private room: each
  came back to the dashboard. With `xbox=0` the callbacks were left to the emulator, and with `guide=0` two
  presses opened only the Guide.
- [x] **Searchers.** A game's last broadcast is kept and sent into the lobby or room again every two seconds
  while the game sends none itself, for ten seconds or until the game talks to one console. For the game that
  searches once per refresh, whose search would otherwise leave before the lobby's members are connected. Only
  the game's own frame is repeated; the plugin makes none up. The host of a lobby of its own is left alone; a
  host in a private room is not known to be one, so its last answer is repeated too and a match just closed
  can stay listed elsewhere for those ten seconds. Seen on a development console with a game that searches
  every two seconds or so by itself: the gaps were filled and a PC in the room got the frames. Not tried: a
  game that searches once.
- [x] **The menu on the Guide button.** Two presses of the Guide button within 0.7 seconds: the Guide opens
  and closes as ever, and the plugin's menu follows, over Xbox 360 games, original Xbox games and the
  dashboard. It tells the lobby or room and the players connected, and offers to leave, to join a hosted lobby
  (for an original Xbox game: the question again), to enter a private room, and to turn automatic lobbies off
  or on. A lobby left this way is not joined again while the same title runs. The setting `guide=0`, or
  **Guide button menu** in the app, turns it off; the button is then not looked at.

  The system tells whether its interface is up and whether the Guide button brought it up; the second press is
  read from the pads through the input driver, on a thread that does nothing else, since a press lasts a tenth
  of a second. Measured on a development console: presses 0.1 to 0.45 seconds apart open the menu, about two
  seconds after the first, when the Guide has closed itself; presses 0.8 seconds apart and a single press do
  not. Tried with a wired pad only; a wireless one is read through the same call but was not tried. After two presses 0.05 seconds apart the Guide stayed open, and the menu comes only if the player closes
  it within five seconds.

  On a retail console with a boot-time plugin loaded, over an Xbox 360 game (2026-12-31, development build):
  the menu at the dashboard and over the game; the game hosted, its lobby was named and opened, a PC joined
  it and the menu told one player connected; hosting stopped in the game ("hosting ended") and started again
  ("open again"); Leave the lobby closed it with one notification, and the game's next search did not join
  anything; with a lobby listed for the game the menu offered Join (1 lobby available) and joined it.

  The release build, from the app's package on the same console set to Finnish (2026-12-31): the app's
  settings showed the menu's switch in Finnish; turned off, two presses of the Guide button opened nothing;
  turned on again, they opened the menu with its texts in Finnish and the settings file said `guide=1`. The
  menu's button for automatic lobbies turned them on and saved that. A private room made in the app connected
  to all three relays. Not tried with the release build: a game running, and a first start without a
  settings file.
- [ ] **Hosts without the question.** For a PC program, which cannot ask over the game: hand a member's search
  to the game and see whether it answers (the same test from the wire).
- [x] **Two players.** One game, hosted in the emulator on a development console with the plugin standing in,
  joined from the original Xbox emulator xemu on a PC:
  - First with no Silta360 at all, xemu bridged to the network: the match was listed and joined. After the join
    the two talk in directed frames of 76 to 106 bytes, some of 1106 bytes while joining; searches (84 bytes)
    and answers (203 bytes) stay broadcasts.
  - Then through a private room: xemu in its UDP network mode sends whole frames to `silta.exe`
    (`SILTA_RAW`, see [BUILDING.md](BUILDING.md)), which carries its System Link frames into the room. The
    console's match was listed in xemu, joined, both chose teams and played on the map; over a thousand frames
    went each way with none dropped, and the plugin read the game's id from the frames.
  - Both were on one network, connected host to host. Not tried: across the internet, a second console, more
    than two players, another game, a retail console.
- [ ] **Delay.** At least one of the games runs in lockstep, every console waiting for the host's update of
  each tick, so delay is felt directly. Measure what is playable per game and say it in the list of tested
  games.
- [x] **A console where it cannot work.** When the emulator has run for 90 seconds without ever asking for
  the callbacks, the plugin says once that the game has no network: blocked by another plugin, or a game
  without any. Seen on a retail console with the plugin Proto loaded (2026-12-31): the emulator ran, never
  asked, and the notification was handed to the system; whether it was drawn was not looked at. Proto's log
  names what it does as the emulator loads: it disables the call that tells the emulator whether a network
  cable is connected, so the game's network card never comes up. Its settings file has no switch for that.
  Silta360 does not undo another plugin's changes; on such a console these games have no network with or
  without it. With that plugin not loaded, the same console carried the game (above). Seen again with the
  finished build: the notification came 90 seconds after the game started, and not again when the game was
  left and started a second time.

  The notification is sent once while the plugin is loaded, and only for a game whose executable is linked
  against the original Xbox network library: a game without System Link says nothing.
- [ ] Guide, list of tested games, release.

What this adds to item 8 (the PC program): the frame test, the id from the frame, the kept search and the
host test go into the shared C code that `silta.exe` is built from, so the PC program gets them with its
capture side. A PC program cannot do trial B; for a game that does not name itself in its frames, the player
picks the game.

What such games do on the wire, seen in captures of nine games on a console (2026-12-30), from the first year
of the original Xbox to its last:

- Searching, a game broadcasts System Link frames in the same outer form as an Xbox 360 game (IPv4 from
  0.0.0.1, UDP port 3074). The plugin's test for a System Link frame fits unchanged. How often differs: every
  0.2 s, 0.5 s, 1.5 s or 2 s while the search screen is open, and in one game a single frame each time the player
  refreshes the list. The frame's size differs per game (33 to 60 bytes of payload).
- Hosting, every one of the nine sends nothing until a search reaches it, then answers each search with a
  broadcast. So a host cannot be told from the wire, as on the Xbox 360, and the game makes none of the system
  calls the plugin watches there. One game let the player host without ever searching.
- A host answers only its own game's searches: searches of other games played to it got no answer (tried on
  two hosts). A wrong lobby would so be harmless but useless.
- A search frame stays good: a host started fresh answered search frames recorded in an earlier run of the
  game (tried on one game). So the plugin can find out whether its own game hosts by handing it any member's search and seeing
  whether an answer comes, and can keep a member's last search to repeat it. That matters for the game that
  searches only once per refresh, where the one frame goes out before the room is connected.
- Eight of the nine games name themselves in every search and answer: the game's id and its version stand in
  the clear at a fixed place, 21 bytes from the end of the payload. The plugin can take the lobby's id from
  the first search frame, and tell versions of a game apart. The oldest game uses an earlier frame form
  without this; for such games the id would come from the game's own executable on the disc device, which the
  emulator itself reads it from (not yet tried from the plugin).
- One game switches to a second executable for multiplayer. In the first captures the console's own network
  stack came back for a moment during the switch; with the plugin standing in (the trials above), the emulator
  did not ask for the callbacks again across it.
- The plugin was loaded when the first of these games started and stood aside. Whether it was still loaded for
  the later ones was not checked.
- Not known: what the games send once a player joins (it takes a second player to see), how much delay their
  network code accepts, whether an answer that comes seconds after a one-time search is still shown, and
  whether a system message box can be shown over the emulator for naming a lobby.
