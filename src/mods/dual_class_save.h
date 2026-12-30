// The Dual class picks (src/mods/dual_class.cpp): one text file beside the saves, one line per hero.
//
//   a18a252b2d2225fd = witchdoctor 471
//   <hero id hex>     = <second class> [<passive power id>]
//
// The hero id is written in the hex the save names its hero files with, so a player can see which
// line is which hero. The class is a name, not a number to look up. A line that does not parse is
// skipped rather than dropping the rest of the file, and Save writes what Load read, so a hand edit
// is kept as it was typed. Nothing here knows the game's types: the store is text, and the game's
// save files stay untouched by it.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <map>
#include <string>

#include "hideout_save.h"

namespace D3DualClassSave {

const int kClasses = 7;  // PLAYER_CLASS_DEMONHUNTER .. PLAYER_CLASS_NECROMANCER, as the game numbers them

// The game's own numbering (X/Common/GameSwig.h: PLAYER_CLASS_DEMONHUNTER 0, BARBARIAN 1, WIZARD 2,
// WITCHDOCTOR 3, MONK 4, CRUSADER 5, NECROMANCER 6), which is the order every class-indexed table in
// the game and this mod uses - witchdoctor before monk, however the classes are listed in menus.
inline const char * const kClassNames[kClasses] = {"demonhunter", "barbarian",  "wizard",    "witchdoctor",
                                                   "monk",        "crusader",   "necromancer"};

// The class a name means, or -1. Any case.
inline int ClassOfName(const char * szName)
{
    for (int i = 0; i < kClasses; i++)
    {
        if (szName && strcasecmp(szName, kClassNames[i]) == 0)
        {
            return i;
        }
    }
    return -1;
}

inline const char * ClassNameOf(int nClass)
{
    return (nClass >= 0 && nClass < kClasses) ? kClassNames[nClass] : "none";
}

// What one hero chose: the second class, and the passive power it picked from that class (0 for none).
struct Pick
{
    int nClass = -1;
    uint64_t uPassivePower = 0;
};

using Picks = std::map<uint64_t, Pick>;  // by hero id

// One file line into a hero id and its pick; false when the line is blank, a comment, or names a
// class the game doesn't have.
inline bool ParseLine(const std::string & sLine, uint64_t & uHeroId, Pick & tPick)
{
    char szHero[32], szClass[32];
    unsigned long long uPassive = 0;
    szHero[0] = szClass[0] = 0;
    const int nFields = sscanf(sLine.c_str(), "%31[0-123456789abcdefABCDEF] = %31[a-zA-Z] %llu", szHero, szClass, &uPassive);
    if (nFields < 2)
    {
        return false;
    }
    const uint64_t uId = strtoull(szHero, NULL, 16);
    const int nClass = ClassOfName(szClass);
    if (!uId || nClass < 0)
    {
        return false;
    }
    uHeroId = uId;
    tPick.nClass = nClass;
    tPick.uPassivePower = uPassive;
    return true;
}

// The file's text, with a comment line for each hero. Lines the game can't use are left out.
inline std::string Format(const Picks & mapPicks)
{
    std::string sText = "# Dual class picks: <hero id> = <second class> [<passive power id>]\n";
    for (const auto & kv : mapPicks)
    {
        if (kv.second.nClass < 0)
        {
            continue;
        }
        char sz[128];
        snprintf(sz, sizeof sz, "%llx = %s", (unsigned long long)kv.first, ClassNameOf(kv.second.nClass));
        sText += sz;
        if (kv.second.uPassivePower)
        {
            snprintf(sz, sizeof sz, " %llu", (unsigned long long)kv.second.uPassivePower);
            sText += sz;
        }
        sText += "\n";
    }
    return sText;
}

// Read the picks. False when the file cannot be read; an empty file is an empty list and true.
inline bool Load(const std::string & sFile, Picks & mapPicks)
{
    std::string sText;
    if (!D3HideoutSave::ReadText(sFile, sText))
    {
        return false;
    }
    mapPicks.clear();
    size_t nFrom = 0;
    while (nFrom <= sText.size())
    {
        size_t nTo = sText.find('\n', nFrom);
        const std::string sLine = sText.substr(nFrom, nTo == std::string::npos ? std::string::npos : nTo - nFrom);
        if (!sLine.empty() && sLine[0] != '#')
        {
            uint64_t uHeroId = 0;
            Pick tPick;
            if (ParseLine(sLine, uHeroId, tPick))
            {
                mapPicks[uHeroId] = tPick;
            }
        }
        if (nTo == std::string::npos)
        {
            break;
        }
        nFrom = nTo + 1;
    }
    return true;
}

// Write the picks, replacing the file the same way the hideout's files do (a failed write leaves
// the last good file readable).
inline bool Save(const std::string & sFile, const Picks & mapPicks)
{
    return D3HideoutSave::WriteText(sFile, Format(mapPicks));
}

}  // namespace D3DualClassSave
