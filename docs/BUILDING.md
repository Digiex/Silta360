# Building

Both targets are built on Linux or WSL. Nothing is fetched automatically yet; point the scripts at your own checkouts.

## Dependencies

| Variable | What | Notes |
|---|---|---|
| `MBEDTLS` | Mbed TLS 3.x source tree | TLS 1.2 client, configured by `cfg/mbedtls_config.h` |
| `SECP256K1` | bitcoin-core/secp256k1 source tree | Schnorr signatures for Nostr events |
| `LIBJUICE` | libjuice source tree | ICE; use the commit xenia-edge pins to stay compatible |
| `XSDK` | xsdk checkout, built (console plugin only) | Default `~/xsdk-adk`; needs `build/libxsdk_plugin.a` and `build/libxsdk.a` |
| `XSDK_GCC` | Toolchain prefix (console plugin only) | Default `~/xsdk-gcc/bin/powerpc-xsdk-elf-` |
| `BUILD` | Where object files go | Default `~/build/silta-pc` or `~/build/silta-xenon` |

A checkout of xenia-edge has matching copies of secp256k1 and libjuice under `third_party/`.

## PC development program

Needs `x86_64-w64-mingw32-gcc`.

```sh
MBEDTLS=... SECP256K1=... LIBJUICE=... ./build_pc.sh
```

Output: `out/silta.exe`.

```
silta ROOM [ADDRESS|-] [SECONDS]
```

It joins the room, lists peers and counts their frames. Environment variables:

| Variable | Effect |
|---|---|
| `SILTA_ROOTS` | PEM file of root certificates to use in place of the built-in ones |
| `SILTA_LOG` | Write the log to this file |
| `SILTA_DEBUG`, `SILTA_ICE_DEBUG` | More log output |
| `SILTA_NO_STUN` | Use host addresses only |
| `SILTA_RELAY` | Relays to use in place of the built-in ones, with spaces between |
| `SILTA_RELAY_FAST` | With `SILTA_RELAY`: a failed relay rests for 8 s at first in place of 5 min, for tests |
| `SILTA_BIND` | Local IPv4 address for the ICE socket |
| `SILTA_TUNNEL` | Address to listen on as the peer of a xenia instance's LAN tunnel on this PC |
| `SILTA_RAW` | `OWN:THEIR`, two UDP ports: whole Ethernet frames with no tag, one per datagram, between port OWN here and port THEIR on the address given after the room. For an original Xbox emulator's UDP network mode (xemu: `bind_addr` the address and THEIR, `remote_addr` this PC and OWN); only its System Link frames go to the room |

## Console plugin

```sh
MBEDTLS=... SECP256K1=... LIBJUICE=... ./build_xenon.sh 0x90400000
```

The address is where the plugin loads, and it must be clear of every system module, because those load at
fixed addresses of their own and one that finds its place taken does not load at all. `0x916C0000`, used
before, covered the storage device picker (`0x916D0000`): with the plugin loaded, a game that asked where to
save got "This feature is temporarily unavailable" instead. `0x90400000` is clear of the system modules checked
(those in the flash and on the hard drive of the last system version, retail mode) and of the launcher plugins
seen so far.

The first argument is the address the plugin loads at. It must be free on the console: other plugins occupy
their own ranges. A second argument `none` builds without direct connections (relay code only).

Output: `out/silta360.xex` (the plugin), `out/default.xex` (a development loader title that loads the plugin
from its own folder) and `out/siltaload.dll` (the load call for apps; see [LOADING.md](LOADING.md)). With `ADK` set
to the folder of the Xbox 360 ADK's SDK package (`~/.nuget/packages/adk360.sdk/VERSION`, there once the app has
been restored; a checkout of the kit works too) the script also writes `out/siltaload.relocs`, with the
`tools/xex-relocs.py` of that folder, which lets an app's build move the DLL;
`DLL_BASE` changes the address it is linked at (default 0x8B000000). Also `out/linktest.xex`, a test title that is silent for a minute and then sends System Link
broadcasts for half a minute, for testing automatic lobbies without a game (put it on the console as a `default.xex` in a
folder of its own).

The build also writes `out/lang`, one file for each translation in `strings` ([TRANSLATING.md](TRANSLATING.md));
it goes beside the plugin as a folder `lang`. Both builds need `python3` for this.

Optional environment variables for development builds:

| Variable | Effect |
|---|---|
| `LOG_ADDRESS` | IPv4 address of a PC as a 32-bit hex number; log lines go to its UDP port 4701 |
| `LOG_FILE` | Path of a log file on the console, as a device path with single backslashes |
| `DEV_PORT` | A UDP port on which the plugin also takes its commands from the network. Development only |

A build with any of these three goes to `out/dev/` instead of `out/`, so `out/` only ever holds a build that can
be given to others; the app and the Silverdash plugin take their console parts from `out/`.

| | |
|---|---|

The script checks that the plugin contains no floating-point or vector instructions, which a system plugin must
not use.

## Tests

```sh
python tests/check_upstream.py PATH_TO_XENIA_EDGE   # the room protocol's constants, as xenia-edge's source has them
bash tests/loopback.sh                              # three members of out/silta.exe in a made-up room; needs the internet
bash tests/relay.sh                                 # two members and a relay on this PC that closes subscriptions
bash tests/fallback.sh                              # relays on this PC that are down or refuse, and the spares
bash tests/strings.sh                               # the texts and languages (docs/TRANSLATING.md); no network. Run it where out/silta.exe runs
bash tests/directory.sh                             # an entry in the directory of hosted games, published and read back
gcc -Itests/fake -Isrc tests/slot_test.c src/slot.c -o slot_test && ./slot_test   # the launcher-slot code
```

On the console, `out/linktest.xex` (above) exercises lobbies, and `out/dialogtest.xex` loads the plugin from
beside itself while a system message box is up and logs how long the plugin took to answer. A plugin built with
`LOBBY_MEMBERS=1` takes one member per lobby, for testing what happens when a lobby is full; like the other
development options it goes to `out/dev/`.

## The app

`app/Silta360.App` is the configuration app for the console, built on the Xbox 360 ADK. It needs the .NET 10 SDK
and nothing else of the kit: the project's first line names the kit's SDK (`Adk360.Sdk/VERSION`), and the build
brings its NuGet packages in. It takes `silta360.xex`, `siltaload.dll` and `siltaload.relocs` from `out/`, so build the console
parts first, without `DEV_PORT` for anything you give to others.

It also takes three things that are optional, and is built without what is missing: the plugin's translations from
`out/lang`, and from a Silverdash360 checkout beside this repository the certificates covers are fetched with
(`SiltaCertificates`) and the Chinese, Japanese and Korean fonts (`SiltaFonts`, the `Assets\Fonts` folder). Without
its font the app is in English on a console set to one of those languages.

```sh
dotnet build -c Release app/Silta360.App
```

A Release build is compiled ahead of time and made one file (`Adk360SingleFile`): the app's and the runtime's
assemblies and their compiled images are all inside `default.xex`, and beside it are only the plugin, its load
call, the texts, the fonts and the certificates. The images are compiled on xenia-edge, which the build downloads
if `adk360 configure --xenia` has named none, from `app.aotprofile` beside the project: the methods the app ran
while it was recorded. What the profile does not list is compiled on the console as it is first used. To record
it again, after the page has changed much:

```sh
cd app/Silta360.App
dotnet build -c Release -p:Adk360Aot=false -p:Adk360AotRecordProfile=true
dotnet ~/.nuget/packages/adk360.sdk/VERSION/tools/build/Adk360.Build.dll run bin/Release/xbox --seconds 170 --headless
cp bin/Release/xbox/app.aotprofile app.aotprofile
```

and use the app in that time where it runs with a controller (on a console: copy the profile back from the app's
folder). The kit's guide to ahead-of-time builds says how a second recording, on the compiled build, is merged in.
The profile in the repository was recorded both ways on xenia-edge on 2026-12-29 with no controller: it has the
start and the main page, and not the settings or the room dialogs.

The package is `app/Silta360.App/bin/Release/xbox`: copy the folder to the console, such as to
`Hdd1:\Apps\Silta360`, and start its `default.xex`. The app starts the plugin from its own folder, and the
plugin keeps its settings there.

## The Silverdash plugin

`app/Silta360.Plugin` puts the same page into Silverdash360. It needs a built Silverdash360 checkout (the
`Silverdash360Dir` property, or a clone beside this repository) and the console parts in `out/`. The kit's
libraries it is compiled against are the NuGet packages of the version the app uses (`SiltaAdk360Version`).

```sh
dotnet build -c Release app/Silta360.Plugin
```

Copy `app/Silta360.Plugin/bin/Release/Plugins/silta360` into the `Plugins` folder beside Silverdash's
`default.xex`. Silverdash loads it at its next start, and the plugin starts `silta360.xex` from its own folder.
`siltaload.dll` is loaded from the plugin's folder at the address it was linked for and is not moved, so
`DLL_BASE` must be free in Silverdash; the default was.

## The packages of a release

```sh
MBEDTLS=... SECP256K1=... LIBJUICE=... python tools/package.py
```

Build the console parts first, with none of the development options. The script builds the app and the
Silverdash plugin with the version of `src/update.h` (`plugin.json` must say the same) and writes to
`out/release`:

| | |
|---|---|
| `Silta360-VERSION.zip` | The standalone app. Its `silta360.xex` is also what a launcher's plugin slot loads |
| `Silta360-Silverdash-VERSION.zip` | The Silverdash360 plugin: the contents of `Plugins\silta360` |
| `silverdash-app.json`, `icon.png` | The manifest for the [Silverdash360 store](https://github.com/Digiex/Silverdash360-Store/blob/main/FORMAT.md) |

Each zip has its files at its root, with [GUIDE.md](GUIDE.md), the licence and a `licenses` folder
([THIRD-PARTY-NOTICES.md](../THIRD-PARTY-NOTICES.md) says where each text comes from; the three variables are the
checkouts the plugin was built from, here as paths `python` can open). The script stops, and writes nothing, when
the plugin in `out/` is a development build or of another version, when a build left out the plugin's
translations, the fonts or the certificates, when a package's plugin is not the one in `out/`, when settings, logs
or test titles are among the files, or when a licence text is missing. Covers the app fetched while it ran in its
build folder are left out. `--no-build` packages what the last `dotnet build` left; `--min-silverdash` is the
lowest Silverdash360 the plugin's manifest names (1.1).

A release is the tag `v` and the version, with those four files as its assets. The store lists one package for
each repository, and from this one it is the Silverdash plugin: Silverdash's users get the page inside their
dashboard, and the standalone app is the download for everyone else.

The website's download links name the release of the version in `src/update.h`, and the website is published again
when that file changes on `main`. So push a new version together with its release, or the links lead nowhere until
the release is there.

## Controlling the plugin

Apps on the console send the plugin one-line commands and read its state through `siltaload.dll`
(`silta_request`, `silta_state`; see [DESIGN.md](DESIGN.md)). A build made with `DEV_PORT` takes the same
commands as UDP datagrams on that port:

| Command | Effect |
|---|---|
| `j ROOM` | Join the room named ROOM and keep it in `silta360.ini`, to be joined again when the plugin next loads |
| `l` | Leave the room and forget it |
| `a 1`, `a 0` | Automatic lobbies on, off; kept in `silta360.ini` |
| `s` | Log state, counters and memory use |
| `t` | Test TLS to the first relay |
| `d` | Turn on connection debug logging |
| `q` | Leave and unload |

The port is unauthenticated: anyone on the network can send commands. A build without `DEV_PORT` has no such
port, and releases are built that way.
