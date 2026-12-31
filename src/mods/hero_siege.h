#ifndef HERO_SIEGE_H
#define HERO_SIEGE_H

// Shared with the playtest bot (src/mods/playtest.cpp), which asks how the siege is doing
// while it walks the proof run. The values are the server's counts (src/mods/hero_siege.cpp);
// in a single machine's game they are also this machine's.

// The castle hub's world number, or 0 when the slice was not made.
int D3ModHeroSiegeWorld(void);
// The stone door the slice stands in the town, as the server's actor-common-data number
// (the client's own number for it differs), or 0 when none stands.
int D3ModHeroSiegeDoor(void);
// The door's actor SNO and where the server stands it, so a client-side test can find the
// door in its own table (SNO_NONE when no door stands).
int D3ModHeroSiegeDoorSno(void);
void D3ModHeroSiegeDoorPos(float * px, float * py);
// How many waves have come through the gate, how many leaked into the castle, and how many
// wave monsters have been killed (each counted once).
int D3ModHeroSiegeWaves(void);
int D3ModHeroSiegeLeaks(void);
int D3ModHeroSiegeKills(void);
// Where the heroes stand in the hub, so a test can walk back there (the leak region is
// measured from this spot).
void D3ModHeroSiegeStart(int * px, int * py);

#endif
