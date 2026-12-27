# Loading the plugin

The plugin is a system DLL. Once loaded it stays across titles until the console restarts. There are three ways
to get it loaded, and Silta360 aims to support all of them.

| Way | Who it is for | State |
|---|---|---|
| **From an app** (`silta_load`, `siltaload.dll`) | Everyone: Silverdash, the standalone app, any other program | Works on a retail-mode console from the loader title; the .NET binding is not written yet |
| **Launcher plugin slot** (`launch.ini`) | Consoles with a launcher that loads plugins at boot | Working on a retail-mode console |
| **Development loader** (`out/default.xex`) | Development | Works |

## From an app

```c
#include "load.h"
int32_t status = silta_load("\\Device\\Harddisk0\\Partition1\\Apps\\Silta360\\silta360.xex");
```

The kernel loads a system DLL only for a thread of the system process, so `silta_load` makes such a thread for
the one call. It needs no kernel offsets and nothing from a launcher. It answers 0 when the plugin loaded,
`SILTA_LOAD_ALREADY` when it was loaded before, or the kernel's status.

.NET apps built with the Xbox 360 ADK put `siltaload.dll` and `siltaload.relocs` beside their `default.xex`:

```csharp
[DllImport("siltaload.dll", EntryPoint = "#1")] static extern int silta_load(string path);
[DllImport("siltaload.dll", EntryPoint = "#2")] static extern int silta_is_loaded(string name);
```

The plugin loads at a fixed address (the first argument of `build_xenon.sh`), which must be free of other
plugins.

## From a launcher's plugin slot

On a console whose launcher loads plugins as the console starts, give one of the `plugin` lines in `launch.ini`
the plugin's path, such as `plugin3 = Hdd:\Apps\Silta360\silta360.xex`. The plugin then starts with the console,
waits for the network and joins its kept room.

The configuration page does this for you: **Start with the console** puts the plugin, from where the app or
dashboard plugin has it, in the first free slot, and takes it out again. It changes that one line of the first
`launch.ini` it finds on the first USB drive or the hard drive, and keeps the file as it was beside it as
`launch.ini.before-silta360` the first time. The row is not shown where there is no such file. Do not move or
delete the app while the slot points into it; turn the row off first.

**A plugin that misbehaves this early can stop the console from starting.** That happened once in testing, with
an early build, and the cause was not found; later builds started every time. Before using a slot:

- Keep a copy of the working `launch.ini`.
- Know how you would put it back without the console starting: the drive in a PC, or a second way to start
  the console that does not read that file.
- Prefer loading from the app unless you need the plugin before any app runs. A plugin loaded by the app cannot
  affect the console's start.

## Software-only exploits

Consoles started with a software-only exploit (Bad Update and the entry points built on it, such as ABadAvatar)
run the retail 2.0.17559.0 kernel with patches applied in memory by a payload. Nothing is written to the console,
and the state lasts until it powers off or restarts. What follows is from those projects' own documentation; none
of it has been tested with Silta360 yet.

- **The payload decides what works.** The exploit starts one program from the USB stick; that program applies the
  patches.
- **XeUnshackle** applies the same hypervisor and kernel patches a modified console image has, loads a launcher
  from memory and reads a `launch.ini` from the USB stick, including its plugin slots. Its documentation says
  plugins that work on a modified console should work.
- **FreeMyXe** applies patches too but loads no launcher and no plugins. It removes the System Link ping limit
  itself and blocks connections to Xbox Live.
- **What this means for Silta360:** loading from an app is the one way that covers both payloads, since it needs
  only the patched kernel. That the plugin lasts "until restart" matches what these consoles offer anyway.
- **Open points to test:** that an unsigned system DLL loads under each payload; that the ping limit is removed
  under XeUnshackle (through its launcher settings, or by the plugin itself on kernel 17559); that the relays are reachable where a payload blocks Live.

Sources: the README files of [Xbox360BadUpdate](https://github.com/grimdoomer/Xbox360BadUpdate),
[ABadAvatar](https://github.com/shutterbug2000/ABadAvatar), [XeUnshackle](https://github.com/Byrom90/XeUnshackle)
and [FreeMyXe](https://github.com/FreeMyXe/FreeMyXe), and the [Free60 wiki](https://free60.org/Hacks/Bad_Update_Hack/).
