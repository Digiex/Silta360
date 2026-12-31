# Silta360 user guide

Silta360 lets Xbox 360 games that play over **System Link** find each other over the internet. You install it,
start a game and choose System Link in the game's own menus; Silta360 connects you to other players of the same
game. It needs no account and has no server of its own: consoles connect directly to each other.

It also plays with [xenia-edge](https://github.com/has207/xenia-edge), the emulator, in the same lobbies.

## What you need

- An Xbox 360 that runs homebrew (a console with a modified system, such as RGH or JTAG). Consoles started with
  a software-only exploit have not been tried yet.
- The console on your home network with internet access, by cable or wifi.
- A game with a System Link mode, and the same game for everyone you play with. Players should also have the
  same title update of the game: a game may refuse, or not show, a host with another version.

Silta360 removes the console's System Link ping limit by itself on the system versions DashLaunch has its
ping patch for (2.0.9199.0 to 2.0.17559.0). Only 2.0.17559.0 has been tried on a console: on another version,
turn on the ping patch of your launcher as well (DashLaunch: `pingpatch`) if games will not connect over the
internet. The two work together.

## What other players see

- **Your gamertag** is sent to the players you connect to. An offline profile's gamertag is whatever you named
  the profile.
- **Your public IP address** can be seen by anyone who joins or watches a public lobby of the game you are
  playing, not only by the players in your match. That is how consoles connect directly. In a private room only
  those who know the room's name can see it.
- **A lobby you name** is listed publicly with its name, the game and the number of players.

Silta360 shows this notice once on the console, and you can turn automatic lobbies off there.

## Installing

There are two packages. Both contain the same plugin, `silta360.xex`, which does the work under the game; they
differ in where you open its page. Silverdash360 users take the Silverdash plugin, everyone else the standalone
app.

### The standalone app: `Silta360-<version>.zip`

For any dashboard.

1. Unzip it on a PC and copy the folder to the console's hard drive or a USB drive, such as `Hdd1:\Apps\Silta360`.
2. Start its `default.xex` from your dashboard or file manager.
3. The app starts the plugin by itself. The plugin then stays on until the console restarts, also after you
   leave the app. The first time, read the notice about what other players see.

To have it on from every start, open **Settings** in the app and turn on **Start with the console**. This puts
the plugin in a free plugin slot of DashLaunch's `launch.ini` (the first one found on the first USB drive or the
hard drive) and keeps a copy of the file as it was, `launch.ini.before-silta360`, beside it. The row is not shown
when the console has no `launch.ini`.

> A plugin loaded this early that misbehaves can stop a console from starting. That happened once during
> development and never since. Before you turn this on, know how you would put `launch.ini` back without the
> console: the drive in a PC, or another way to start the console. Do not move or delete the app's folder while
> the slot points into it; turn the row off first.

### The Silverdash360 plugin: `Silta360-Silverdash-<version>.zip`

For [Silverdash360](https://github.com/Digiex/Silverdash360) 1.1 or later; it has not been tried on 1.0. Where Silverdash's store lists
Silta360, install it from there and skip these steps. By hand:

1. Unzip it into a folder named `silta360` inside the `Plugins` folder beside Silverdash's `default.xex`, so that
   `Plugins\silta360\plugin.json` exists.
2. Restart Silverdash. Silta360 has its own page there, with the same settings as the app.

### Both installed

Only one copy of the plugin runs at a time: the one loaded first, until the console restarts. The app and the
Silverdash page both show and control whichever copy is running. Settings are kept beside the copy that is
running, so they can differ between the two folders.

## Playing

### Public lobbies (automatic)

1. Start the game and go to its System Link menu.
2. **To host:** create a System Link match. Silta360 asks you to name your lobby. Name it, and it is open to
   players over the internet; a notification gives you a short **code** to tell your friends. Press B instead
   and the match stays on your own network.
3. **To join:** search for System Link matches. Silta360 joins the game's lobby and the match appears in the
   game's own list, as if the host were on your network. If several lobbies are hosted, Silta360 asks which one
   to search; if nobody hosts, it says so and you wait in the game's shared lobby.

Notifications tell you when a player connects or disconnects, and when a lobby opens or closes. The app's page
lists games that were hosted lately and how many players are in their lobbies.

On some consoles Silta360 cannot tell hosting from searching. There it is not able to ask for a lobby name, and
joins the game's shared lobby whenever anyone looks for players of the game you are running.

### Private rooms

A private room is a name you make up. Everyone who enters the same name plays together, and nobody else can
find the room.

1. On the Silta360 page choose **New private room** and type a name. Make it hard to guess.
2. Tell your friends the name; they enter the same one.
3. Start the game and use its System Link menus as on a home network.

The room is kept until you choose **Leave**, also over restarts. While you are in a private room you are not in
any public lobby. If you search from a private room that nobody else is in, and public lobbies of the game are
hosted, Silta360 asks whether to stay or to search one of them.

### With xenia-edge

A xenia-edge player joins a lobby by giving the emulator the lobby's room name as its test room
(`--network_test_room="..."`, with the default `network_transport = "tunnel"`):

| To join | Room name |
|---|---|
| A game's shared lobby | `Silta360 lobby XXXXXXXX`, where `XXXXXXXX` is the game's title ID as eight hexadecimal digits |
| A host's named lobby | `Silta360 lobby XXXXXXXX CODE`, with the code the host was given |
| A private room | the room's name, exactly as typed on the console |

No other software is needed on either side. A console, xenia-edge on another network and xenia-edge on the
console's network have played a three-player match this way.

## Settings

| Setting | What it does |
|---|---|
| **Automatic lobbies** | Joins public lobbies for you, and asks before opening yours. Off: only private rooms. |
| **Notifications** | The pop-ups for lobbies, rooms and players. |
| **Guide button menu** | Press the Guide button twice quickly in a game for Silta360's menu (see below). Off: the Guide button is left alone. |
| **Start with the console** | Loads the plugin from the launcher's plugin slot (see Installing). |
| **Language** | Same as the console, or one you pick. Thirty languages besides English; the translations were made by machine and not yet read by native speakers. |
| **Add a relay** | Relays introduce players to each other; game traffic does not pass through them. Everyone in a room must share at least one. Change them only if you know why. |

Settings are kept in `silta360.ini` beside the plugin.

### The Guide button menu

Press the Guide button twice within about half a second. The Guide opens and closes as it always does, and
Silta360's menu follows it, over the game or the dashboard. It says which lobby or private room you are in and
how many other players are connected, and offers:

- **Leave the lobby** or **Leave the room**. A lobby you left is not joined again by itself while the same game
  runs; **Join** in the menu takes you back.
- **Join** a hosted lobby of the game you are in, or for an original Xbox game **Join or create a lobby**.
- **Enter a private room**, typed with the console's keyboard.
- **Turn automatic lobbies off** or **on**.

A single press, or two slow ones, do what they always did.

## Updates

When the plugin starts it checks this project's releases once and shows "Update available. Open Silta360 to
install it." if there is a newer one. The check tells GitHub your console's IP address and nothing else.

To update, open Silta360, go to its settings and choose **Update**:

- **The app** shows the new version and what changed, downloads it from GitHub and puts it in place. It then
  asks whether to restart the console now or later. The new version of the bridge runs from the console's next
  start; until then the old one stays loaded and keeps working. Your settings, your room and your saved rooms
  stay. The version you had is kept in the folder `bak`.
- **In Silverdash360** the row opens Silta360's page in the dashboard's store, which updates it.

The download tells GitHub your console's IP address and nothing else.

You can still update by hand: copy the new package's files over the old ones, then restart the console.
Copying over leaves `silta360.ini`, which holds your settings and room, as it is. Do not delete the folder
first unless you want to start afresh.

## When something does not work

| What you see | What to try |
|---|---|
| "The bridge is down", or the page says Silta360 is not running | Choose **Start Silta360**. After a restart it must be started again unless it starts with the console. |
| "couldn't connect to a player", or a player shown as not reached | Two routers that both give every connection a different outside port cannot connect directly; mobile networks and some provider networks do this. One side on another network usually fixes it. Silta360 has no relay for game traffic. |
| The match is listed but joining fails or times out | Check the ping patch (see What you need). Check that both have the same title update of the game. |
| Nothing is listed in the game | Check on the page that you are in the lobby you expect, and that the other player is on the bridge. A private room keeps you out of public lobbies. |
| "The time could not be had from the network" | Set the console's clock; secure connections need the right date. |
| The console does not start after turning on **Start with the console** | Put `launch.ini.before-silta360` back as `launch.ini` from a PC. |

## Removing

1. If **Start with the console** is on, turn it off first.
2. Restart the console, so the plugin is no longer loaded.
3. Delete the app's folder, or the `silta360` folder in Silverdash's `Plugins`.

## Original Xbox games

Games the console runs through its built-in compatibility for the original Xbox are carried too. When such a
game sets its network up, usually as it starts, Silta360 asks over the game: join a hosted lobby of that game,
create one, or play offline. A private room carries the game without asking. The question can be had again
from the Guide button menu.

- The other players can be on consoles with Silta360, or on a PC emulator of the original Xbox connected
  through `silta.exe` ([BUILDING.md](BUILDING.md)).
- With automatic lobbies off and no private room, Silta360 stands aside and the game's System Link works on
  the local network as it does without Silta360. Entering a private room or turning automatic lobbies on from
  the Guide button menu brings Silta360 in during the game. The line `xbox=0` in `silta360.ini` makes it stand
  aside always.
- Some boot-time plugins switch the network of these games off. Silta360 then says once that the game's network
  did not start; these games have no System Link on such a console until that plugin is not loaded.
- Tried with one game. Reports of games that work, and that do not, are welcome.

## Not tried yet

Consoles started with a software-only exploit, two consoles in one lobby, more than three players, and play
sessions of several hours. Reports are welcome at <https://github.com/Digiex/Silta360/issues>.

## Licence

Silta360 is free for noncommercial use under the licence in `LICENSE.md`. The licences of the software it is
built from are in `THIRD-PARTY-NOTICES.md` and the `licenses` folder.
