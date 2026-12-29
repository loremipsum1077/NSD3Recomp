---
id: nsd3recomp-host
type: module-design
status: draft
title: 'Host layer: entry, window, input, settings, overlay'
parent: nsd3recomp-architecture
tags: [platform, sdl]
---

# Host layer

## Responsibility

Owns the process. Everything the game does happens inside a loop this directory runs: start-up
order, the window (SDL) and its full-screen/windowed state, the frame clock and frame pacing, the
controller and keyboard/mouse plumbing that `src/nn/hid` hands to the game, the audio device that
`src/audio` mixes into, the settings files, the save/game folder paths, the crash reporter and the
log the player attaches to a bug report, and the in-game overlay (stats, loot filters, menu, script
HUD) drawn over the game's own picture.

It is also where the build's two bootstrap profiles are told apart at run time, and where the
player's copy is opened: `pack.cpp` for a loose-file pack, `zar.cpp` for a PS4 `.zar`.

## Boundary

- **Talks to the host through SDL only** (window, input, audio device). No other host framework
  enters the game's view; Metal is Objective-C and Vulkan is C, both reached from `src/gfx`.
- **No game types.** It hands plain handles and the SDK-shaped objects `src/nn` defines to the game;
  nothing from the decomp's C++ types crosses here except through the interfaces `src/compat` fixes.
- **Never reads the game's data layouts.** Where the copy's files must be understood (`romfs`
  grouping, `.zar`, packs), the reader stays behind a small API and the game asks for what it wants.
- Its own code is compiled with the same prefix header as the decomp (`src/compat/d3_host_prefix.h`),
  because it shares C++ interfaces with the game.

## Rules this layer follows

These are the `docs/ARCHITECTURE.md` "rules for platform-layer code", and they bind hardest here
because this is where the game first touches the host:

- **No global objects with constructors.** The game calls into the platform layer from its own static
  initialisers, which may run before ours; state is created on first use.
- **The host allocator is called by its own name.** `malloc` in this program is the game's heap, so
  this layer must not lean on it for large or long-lived memory (decoded sound, packs).
- **One instance at a time.** A build owns its save folder; two running instances during a test
  corrupt each other's state.

## Decisions

- **SDL as the only host dependency** (built from source for Android and iOS, found or vendored
  elsewhere) rather than native windowing per platform: one input and audio path for six hosts.
  The choice is recorded here because it constrains every other module's boundary.
- **The overlay draws over the game, it is not the game's UI.** Mod settings and menus the player
  chooses live in the game's own Options > Mods menu (`nsd3recomp-mods`); the overlay is diagnostics
  and helpers (frame stats, loot filter, script HUD) that must not change what the game draws.
- **Frame pacing is measured, not assumed**: `frame_log.cpp` and `hitch.cpp` exist so a stutter can
  be attributed to shader/pipeline creation or file reads instead of guessed at.
