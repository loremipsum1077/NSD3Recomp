---
id: nsd3recomp-audio
type: module-design
status: draft
title: 'Audio: FMOD on a software mixer'
parent: nsd3recomp-architecture
depends-on: [nsd3recomp-host]
tags: [audio, fmod, vorbis]
---

# Audio

## Responsibility

Provide the 74 FMOD functions the game calls. FMOD is the one middleware the decomp has headers for
but no source for — the library itself is part of the 2,191 functions with no source. Sounds are
decoded to 16-bit samples when a sound is created and mixed in software; the mixed stream is handed
to the host audio device that `src/host/audio.cpp` opens on SDL.

Decoders in this module: the decomp's own libvorbis for Ogg, `libatrac9/` for the PS4's ATRAC9 banks,
FMOD's ADPCM for FSB5 banks that carry it, and PCM banks that need no decoder at all.
`vorbis_setups_pcm.c` supplies the Vorbis setup packets FMOD normally keeps in the game's executable
(the Switch's are extracted by `tools/extract_vorbis_setups.py`; the zero-setup PCM profile needs
none, which is why a no-Switch desktop build stays audible without an executable-derived setup).

## Boundary

- **Its memory comes from the host, not from `malloc` or the game's heap.** The game's heaps are a
  fixed size and were never meant to hold decoded sound; the only exception is libvorbis's working
  memory, which *does* come from the game's heap — so sounds opened "non-blocking" load on one
  thread, one at a time (`ogg_alloc.c` enforces this).
- **The game never sees a host audio API.** FMOD-shaped handles and the game's own sound structures
  are all the game is given; SDL appears only through the host layer's device.
- **Silence is a permitted outcome, failure is not.** A bank whose decoder needs a setup that is not
  available stays silent rather than aborting startup — the state a no-Switch desktop build ends up
  in for FSB Vorbis banks without extracted setups.

## Rules

- Room reverb and per-sound effects (`sound_effects.cpp`) are effects this port runs itself; they can
  be turned off for diagnosis (`D3_SOUND_REVERB=0`, `D3_SOUND_EFFECTS=0`) and what was decoded,
  streamed and how loud the mix is comes out with `D3_SOUND_STATS=1`.
- Per-step sound behaviour is checked by the standalone tests under `tools/` (`test_sound_effects`,
  `test_sound_stream`, `test_sound_release`, `test_atrac9_bank`, `compare_atrac9.py`) rather than by
  playing and listening.
