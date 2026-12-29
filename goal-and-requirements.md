---
id: nsd3recomp-goal
type: goal-and-requirements
status: draft
title: Diablo III 2.7.7 as a native desktop game
tags: [goal, scope]
---

## Goal

Run Diablo III's last update, **2.7.7**, as a native game on ordinary computers — Windows, Linux,
the Steam Deck and Apple silicon Macs, with Android and iPhone/iPad in beta — starting from a copy
of the game the player already owns for Nintendo Switch or PS4. The player's copy supplies the game's
data and its program version; this project supplies everything that let the game run on a console,
rebuilt for a desktop. The result is the complete game, offline, at the host machine's own
resolution and frame rate.

## Problem

The newest Diablo III exists only as console software. Blizzard's PC client of the same era is a
different build, and the Switch build has never been ported, so 2.7.7 cannot be played on a desktop
without new work. The Switch build is bound to its console: the `nn::` SDK services (threads, files,
controllers, profiles, local wireless), NVN graphics on the Switch's GM107-family GPU with shaders
that exist only as GPU machine code, FMOD audio that has no source, the console's save format, and
its game data in Blizzard's console packages.

The companion decompilation (NSDiablo3Decomp) recovers the game itself as C and C++ source, but
source alone is not a runnable game: everything *below* the game code belonged to the console. This
repository is that below. It is a **source port** — the decomp's source is compiled with the host
compiler and the console's layer is replaced underneath it; the original machine code is never
translated. See `architecture`.

The wider draw, stated here as inferred rather than confirmed: keeping a discontinued console build
playable, and making a closed game hackable by the people who play it.

## Audience

- Players who own a legally obtained copy — Switch *Eternal Collection* updated to 2.7.7, or PS4
  *Reaper of Souls – Ultimate Evil Edition* with its 2.7.7 update — and want it on a desktop, a
  handheld PC, or a phone or tablet.
- Players who want the game modified, and modders who build from source for that.

## Capabilities

**The game, uncut.** Campaign through Act V, Adventure Mode with bounties, Nephalem and Greater
Rifts, Reaper of Souls, Rise of the Necromancer, local co-op and PvP with up to four players on one
machine. Saves live on the host and survive new builds.

**A console-free runtime.** Program entry, window or full screen, main loop and frame pacing; the
`nn::` services the game calls, on SDL/pthread/Vulkan/Metal; the Switch's NVN driver implemented on
Metal and on Vulkan, with a do-nothing driver so a headless host build needs no GPU; the FMOD
functions the game calls, on a software mixer; the game's sample banks decoded without FMOD's own
library.

**Shaders from machine code.** The game's GPU programs, which have no source, are translated once
per copy into host shader code and cached.

**Game data supplied by the player.** Textures, models, particles, sound banks and strings are
converted from the player's copy into a private pack, or read from the copy in place; the game's
data symbols are generated from the copy at build time.

**Play modifications, in the game's own UI.** Resolution and frame rate beyond the console's,
picture filters and upscaling, camera changes, mouse and keyboard, keyboard-typed hero names, offline
seasons with a rotation calendar, Challenge Rifts, disabled events, hidden areas, run speed and
experience rates, enchanting and monster-level changes, a hideout and a zone builder, LAN play, and
self-hosted online servers.

**Several hosts, one game source.** macOS and iOS through Metal; Windows, Linux, the Steam Deck and
Android through Vulkan; a headless build that runs the game's server side with no window.

## Non-goals

- **No game content here.** No game data, executables, machine code, keys, title keys or Nintendo SDK
  material is stored in this repository, and no tool of ours decrypts anything or asks for a key.
  The player hands over files that are already readable.
- **No machine-code translation.** The port does not lift the original AArch64 instructions to host
  instructions.
- **No rewriting of the game.** The decomp's source is read-only here; what the port needs is placed
  underneath it (compatibility headers, platform layer, replacements), not written into it.
- **No Blizzard or Nintendo services.** Battle.net, Blizzard's servers and Nintendo's network
  services are never contacted; online play means a server the player runs.
- **No import of console or legacy saves.** A desktop build initialises its own save folder.
- **No paid-signature or store path.** Windows builds are unsigned; iOS builds are sideloaded.

## Requirements

- The copy must be at the version the decomp is built from: the Switch program must be
  `C2.7.7.92380`, the PS4 copy its 2.7.7 update (2.7.6 is accepted with documented caveats). A build
  refuses a program of another version rather than compiling against the wrong one.
- Every bootstrap profile is exclusive: Switch-derived inputs and the PS4-derived desktop v1 inputs
  are never substituted for one another inside one build.
- The port must run the game's own files unmodified in spirit: the game reads its data from the
  player's copy where a conversion is not needed, and the copy stays where the player put it.
- GPL-3.0 applies to this repository's code and stays here.
