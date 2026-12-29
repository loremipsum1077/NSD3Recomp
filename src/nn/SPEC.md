---
id: nsd3recomp-nn
type: module-design
status: draft
title: 'nn layer: the Switch SDK services, on the host'
parent: nsd3recomp-architecture
depends-on: [nsd3recomp-host]
tags: [platform, sdk]
---

# nn layer

## Responsibility

Stand in for the Nintendo SDK the game was written against, one directory per SDK area (`os`, `fs`,
`hid`, `account`, `mem`, `socket`, `ldn`, `oe`, `time`, `settings`, `nfp`, `nifm`, `nsd`, `ssl`,
`swkbd`, `web`, `aoc`, `diag`, `err`, `ec`, `friends`, `misc`). About 2,191 functions of SDK and
runtime code have no source in the decomp; roughly 80 decomp files actually touch `nn::`, 30 of them
in the client. This module is what they call instead.

## Boundary

- **Implements the Switch's signatures and object sizes, not the host's.** A function's linker name
  includes its parameter types, so this layer spells types the way the Switch does (`unsigned long`,
  not `uint64_t`), and an SDK object is exactly as big as the Switch made it (a light event is 12
  bytes, a libc mutex 32). Host state is kept inside those bytes or behind a pointer stored there.
- **Nothing here reaches the decomp's internals.** It depends on host services (`nsd3recomp-host`)
  and on libc/pthread/SDL, never on game code, so the decomp stays byte-identical above it.
- Each area keeps its own `unimplemented.c` listing what is still a stand-in. A stand-in is a known
  gap, not a silent stub: the areas listed as stubs below report unavailable rather than guessing.

## What each area is allowed to be

Recorded once, from `docs/ARCHITECTURE.md`, and the boundary each area must respect:

| Area | Plan |
|---|---|
| `os`, `time`, `settings`, `diag`, `result`, `misc` | Implement on pthreads and host clocks |
| `mem` | The game's heap, and the only door to the host allocator (`malloc` in this program is the game's) |
| `fs` | Implement: the copy's `romfs` (or a converted pack) plus the save folder |
| `hid` | Implement on SDL's controllers, with the game's controller layouts and dead zones |
| `account` | One profile per player; local co-op players get a profile bound to a controller |
| `oe` | Minimal: operating mode, focus, performance hints |
| `ldn` | Local wireless, carried over the LAN with the LAN co-op mod; encrypted with monocypher |
| `socket`, `nifm`, `ssl`, `nsd`, `friends` | Stub. The only socket that reaches anywhere is a LAN co-op session address or a hosted server |
| `nfp` (amiibo), `swkbd`, `web`, `err`, `aoc`, `vi` | Stub or minimal: report unavailable |

## Decisions

- **Option B of the graphics decision** (keep the game's NVN backend and implement NVN under it, see
  `nsd3recomp-architecture`) is why the SDK layer is allowed to be this thin: the game's own draw
  path is left alone, so the SDK only has to answer what the game actually asks.
- **Network stays stubbed on purpose.** Nothing in the base game may reach a real network; multiplayer
  is `ldn` over LAN plus the self-hosted server, so a working `nsd`/`nifm` would let the game talk to
  services this project deliberately never contacts.
