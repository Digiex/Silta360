# Reloading a changed build crashes the console (research)

This records why unloading the plugin and loading a *different* build, same boot, with automatic lobbies
having been on, can restart the console — and why the obvious fix is harder than it looks on this hardware.
It is kept so the work can be picked up again; the shipped behaviour is **a plugin update applies on a
console restart** (see the decision at the end).

## Symptom

Unload the plugin (`q`) after host-watching had been on, then load a *different* build of it without
restarting, and the console restarts about a dozen seconds later — in three of five tries. The *same* file
loaded again never did (~twenty tries); a different build with host-watching never turned on never did
(eight). So the trigger is specifically: host-watch installed → unload → a different build at the same base.

## Cause

Host-watching writes a jump over the first instructions of a few system (xam.xex) functions, pointing at an
entry/bridge inside **this image** (base `0x90400000`). The clean unload restores those prologues before the
image is freed. But a hardware thread can still be *inside* the patched prologue — its instruction cache and
pipeline already hold the old jump — at the moment of restore. It finishes the jump to the old entry address.
On a reload of the *same* build that address holds the same code, so nothing is seen; but a *different* build
lays its code out differently, so the stale jump lands in the wrong code and faults. The `icbi` in the writer
only reaches the current core, and a core already executing the sequence can't be called back regardless. The
faulting calls are not the watched session calls or the frame callbacks — a build that gave those up and
stayed loaded counted none arriving — consistent with a stale *entry jump*, not a live handler.

## The fix that would work, and why it is hard here

The durable fix is a **persistent dispatch**: put the entry/bridge in memory that outlives any one build, at a
fixed address, holding a data word per function (0 = run the original, else the image handler). The prologue is
patched once per boot to jump there; a reload only rewrites the data word — no system code is rewritten, so no
core is ever left jumping into code a reload has moved.

The hard part is *where* that dispatch lives. On a modified retail 360 (kernel 17559) there is **no way to
allocate executable memory at runtime**:

- `mmap`/`mprotect` with `PROT_EXEC` → `ENOTSUP`; `NtAllocateVirtualMemory` gives non-executable low memory.
- `MmAllocatePhysicalMemoryEx(PAGE_EXECUTE_READWRITE, …)` returns NULL; with `PAGE_READWRITE` it returns the
  uncached `0xE0000000` physical window, which faults on instruction fetch. (Tried on hardware: a watched
  function jumped into `0xE1B94104` there and the fetch itself faulted — a continuable exception that loops.)
- `MmSetAddressProtect` cannot add executability to any of these.
- `XexReserveCodeBuffer` (xboxkrnl ordinal `0x36B`) — the kernel's "reserve executable space" call the native
  image JIT uses — is **stubbed on the retail kernel** (returns `0xC000001C`); it works only on a devkit.

The only CPU-executable memory is a page `elf2xex` marked as `Code` in a **loaded XEX image**: the kernel
reports those pages execute-read (`MmQueryAddressProtect(addr) & 0xFF` is `0x20` or `0x40`) and writes to them
stick — which is exactly why the prologue patch works at all. (Confirmed in the sibling homebrew SDK's
on-console page tests and its Mono JIT, which takes code memory from a `.jit` image section rather than any
runtime call.)

So a persistent dispatch must live in the Code pages of an **always-loaded image**. Two viable homes:

1. **A code cave in xam.xex** — the tail padding of its code section (XEX sections are 64 KB-aligned, so a code
   page ends in zero padding). It is executable (it's `Code`), writable (the prologue patch proves it), and
   persistent (xam stays loaded for the whole dashboard session). Reuses the existing hook logic; needs a
   validated, genuinely-unused cave located per xam build, and is version-specific.
2. **A dedicated always-resident module** whose own code section holds the dispatch region (the pattern the
   native-image code cache uses: a `.space` reservation in a module's `.text`, not `XexReserveCodeBuffer`). No
   xam-poking, but it adds a module that must be loaded once and kept resident across the reloadable plugin's
   unload/reload.

Either way, code written into the region must be flushed to the instruction stream over **128-byte** cache
lines: per line `dcbst`; `sync`; per line `icbi`; `sync`; `isync`. A dispatch stub may run in a DPC, so it must
use integer/GPR instructions only (no FP or VMX — `check_plugin` enforces this for the whole plugin).

## Decision (for now)

Not built. The only thing a persistent dispatch buys is hot-swapping to a *different* build without a restart,
and the cost is either poking xam or shipping a second resident module. A plugin loaded once per boot never
hits the crash, and the same build reloaded never does; only a same-boot swap to a different build does. So:

**A plugin update applies on a console restart.** The persistent-slot deployment the watch is meant for
restarts to take an update anyway; during development, restart the console between build swaps. The `q`
(unload) command logs a reminder when host-watching had been on.

The research above is enough to revive the persistent-dispatch fix (option 1 or 2) if no-restart hot-swap
becomes worth it.
