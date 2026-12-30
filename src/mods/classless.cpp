// Classless hero (setting classless; issue #299). Experimental, off by default (Mods: Experimental).
//
// A hero keeps its own class (items, loot, conversations, paragon and saves still see the class
// it was made as) but can put any class's active skills on its skill bar. The skill plays on the
// hero's own body with the nearest animation that body has (sometimes none), which our tests
// showed is stable for every kind of skill: casts, channels, movement, melee.
//
// How the game is taught:
// - A hero's skills come from its class's skill kit (HeroData::arSkillKit). The game asks the kit
//   for a skill's entry (unlock level, rune levels, category) through
//   SkillKitGetMatchingActiveSkillEntry. With the setting on, a skill the hero's kit lacks is
//   looked up in the other classes' kits (D3ModClasslessActiveEntry), so training it, its rune
//   levels and the check when a hero loads all work. With it off the game's load check drops
//   other classes' skills from the bar, as it does any skill the kit lacks.
// - The console skill menu shows one class's six categories. Classless forces its "elective"
//   paging (left/right past the last category) and lets that paging go on through the other
//   classes: after the hero's sixth category comes the next class's first, and so on round all
//   seven (D3ModClasslessStepClass). The header names the class. Selecting a ring slot opens the
//   class of the skill in it.
// - A skill costs the hero's own resource. Other classes' costs are scaled by the size of the two
//   classes' pools (a 40 Arcane Power Meteor costs 40 Fury; a 150 Mana Zombie Charger about 20
//   Fury) through the game's own per-skill cost override, so the hero's resource pays and the
//   "Not enough" checks agree (D3ModClasslessUpdate). Skills that generate another class's
//   resource don't fill the hero's.
// - Passives: Classless leaves them the hero's own class's. Dual class makes a hero's kit answer with
//   its second class's trait entry too (D3ModClasslessTraitEntry), so the game will train and keep one
//   of those passives, and grants it (src/mods/dual_class.cpp).
//
// classless = swap (not in the menu; prototype) also gives the hero the skill's class's body
// while it uses the skill (ActorCommonData::ChangeActor, as Mirror Image's clones use), so the
// skill plays its own animations, and gives its own body back after a moment with no skill. The
// client lets the server play a skill that swaps the body instead of playing it first.
#include "X/Common/ActorCommonData.h"
#include "X/Common/Attributes/FastAttribConstantsSwig.h"
#include "X/Common/Definitions/GameBalanceDefinition.h"
#include "X/Common/Definitions/HeroDefinition.h"
#include "X/Common/Definitions/PowerDefinition.h"
#include "X/Common/Definitions/SkillKitDefinition.h"
#include "X/Common/Player.h"
#include "X/Common/Powers/PowersCommon.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/TagMaps/PowerTags.h"
#include "X/Server/Actors/ActorPowers.h"

#include <float.h>
#include <stdio.h>
#include <string.h>

#include <chrono>
#include <map>
#include <mutex>
#include <set>

// Dual class (src/mods/dual_class.cpp): with Classless off, the second class a hero chose is the
// only other class its kit answers with.
const ActiveSkillEntry * D3ModDualClassEntryForKit(SNO snoSkillKit, SNO snoPower);
const TraitEntry * D3ModDualClassTraitEntryForKit(SNO snoSkillKit, SNO snoPower);
int D3ModDualClassClassOf(uint64_t uHeroId);

namespace {

const int kClasses = 7;          // PLAYER_CLASS_DEMONHUNTER .. PLAYER_CLASS_NECROMANCER
const int kShared = -2;          // a skill more than one class lists
const int kNoScaling = -2;       // sUpdateCosts: no class's costs to scale, only take the old ones off
const int kBackAfterMs = 1500;   // swap: back to the hero's own body after this long with no skill
const float kMaxCostShare = 0.75f;  // a scaled cost never takes more than this of the hero's pool

struct Classes
{
    SNO arMale[kClasses];
    SNO arFemale[kClasses];
    SNO arKit[kClasses];                // each class's own kit (arSkillKit[0])
    std::set<SNO> setKits;              // every kit a hero class lists
    float arPrimaryBase[kClasses];
    float arSecondaryBase[kClasses];
    std::map<SNO, int> mapPowerClass;   // class, or kShared
    std::map<SNO, const ActiveSkillEntry *> mapEntry;
    std::map<SNO, int> mapKitClass;     // a hero class's kit -> that class
};

std::once_flag s_tOnce;
Classes s_tClasses;

void sBuild()
{
    Classes & t = s_tClasses;
    for (int c = 0; c < kClasses; c++)
    {
        t.arMale[c] = t.arFemale[c] = t.arKit[c] = SNO_NONE;
        t.arPrimaryBase[c] = t.arSecondaryBase[c] = 0.0f;
        const GBID gbid = PlayerClassToGBID((PlayerClass)c);
        if (gbid == GBID_NONE)
            continue;
        const GameBalanceDefinition * pdefGB = NULL;
        const HeroData * ptHero = (const HeroData *)GBLockR(GBHandle(GB_HEROS, gbid), pdefGB, TRUE);
        if (!ptHero)
        {
            if (pdefGB)
                GBUnlockR(pdefGB);
            continue;
        }
        t.arMale[c] = ptHero->snoActorMale;
        t.arFemale[c] = ptHero->snoActorFemale;
        t.arKit[c] = ptHero->arSkillKit[0];
        t.arPrimaryBase[c] = ptHero->flAttributesPrimaryResourceBase;
        t.arSecondaryBase[c] = ptHero->flAttributesSecondaryResourceBase;
        SNO arKits[4];
        for (int k = 0; k < 4; k++)
            arKits[k] = ptHero->arSkillKit[k];
        GBUnlockR(pdefGB);

        for (int k = 0; k < 4; k++)
        {
            if (arKits[k] == SNO_NONE || arKits[k] == INVALID_SNO)
                continue;
            t.setKits.insert(arKits[k]);
            if (!t.mapKitClass.count(arKits[k]))
            {
                t.mapKitClass[arKits[k]] = c;  // hero kits belong to one class; hireling kits are not in here
            }
            ScopedSkillKitDefinitionLockR pdefKit(arKits[k]);
            if (!pdefKit)
                continue;
            const int32 nCount = pdefKit->serActiveSkillEntries.dwSize / sizeof(ActiveSkillEntry);
            for (int32 i = 0; i < nCount; i++)
            {
                const ActiveSkillEntry * ptEntry = &pdefKit->arActiveSkillEntries[i];
                const SNO snoPower = ptEntry->snoPower;
                if (snoPower == SNO_NONE || snoPower == INVALID_SNO)
                    continue;
                std::map<SNO, int>::iterator it = t.mapPowerClass.find(snoPower);
                if (it == t.mapPowerClass.end())
                {
                    t.mapPowerClass[snoPower] = c;
                    t.mapEntry[snoPower] = ptEntry;
                }
                else if (it->second != c)
                {
                    it->second = kShared;
                }
            }
        }
    }
    int nPerClass[kClasses] = {0};
    for (std::map<SNO, int>::iterator it = t.mapPowerClass.begin(); it != t.mapPowerClass.end(); ++it)
        if (it->second >= 0)
            nPerClass[it->second]++;
    fprintf(stderr, "classless: class skills DH %d Barb %d Wiz %d WD %d Monk %d Crus %d Necro %d\n", nPerClass[0],
            nPerClass[1], nPerClass[2], nPerClass[3], nPerClass[4], nPerClass[5], nPerClass[6]);
}

const Classes & sClasses()
{
    std::call_once(s_tOnce, sBuild);
    return s_tClasses;
}

bool sOn()
{
    return d3_mod_on("classless") != 0;
}

bool sSwap()
{
    return sOn() && strcmp(d3_mod_str("classless"), "swap") == 0;
}

int sPowerClass(SNO snoPower)
{
    const Classes & t = sClasses();
    std::map<SNO, int>::const_iterator it = t.mapPowerClass.find(snoPower);
    return it == t.mapPowerClass.end() ? -1 : it->second;
}

// ---- the body swap (classless = swap) ----

bool sBodyOf(SNO snoActor, int & nClass, bool & bFemale)
{
    const Classes & t = sClasses();
    for (int c = 0; c < kClasses && snoActor != SNO_NONE; c++)
    {
        if (snoActor == t.arMale[c] || snoActor == t.arFemale[c])
        {
            nClass = c;
            bFemale = snoActor == t.arFemale[c];
            return true;
        }
    }
    return false;
}

SNO sBodyFor(int nClass, bool bFemale)
{
    if (nClass < 0 || nClass >= kClasses)
        return SNO_NONE;
    const Classes & t = sClasses();
    return bFemale ? t.arFemale[nClass] : t.arMale[nClass];
}

SNO sWantedBody(SNO snoBody, SNO snoPower)
{
    const int nPowerClass = sPowerClass(snoPower);
    if (nPowerClass < 0)
        return SNO_NONE;
    int nBodyClass;
    bool bFemale;
    if (!sBodyOf(snoBody, nBodyClass, bFemale) || nBodyClass == nPowerClass)
        return SNO_NONE;
    return sBodyFor(nPowerClass, bFemale);
}

SNO sHomeBody(const ActorCommonData & tACD)
{
    int nBodyClass;
    bool bFemale;
    if (!sBodyOf(tACD.GetActorSNO(), nBodyClass, bFemale))
        return SNO_NONE;
    return sBodyFor((int)PlayerGetPlayerClass(&tACD), bFemale);
}

uint64_t sNowMs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::map<ACDID, uint64_t> s_mapLastSkill;           // server thread only
std::map<ACDID, std::set<SNO> > s_mapCostOverrides;  // server thread only

void sChangeBody(ActorCommonData & tACD, SNO snoBody, const char * szWhy)
{
    fprintf(stderr, "classless: hero %d body %d -> %d (%s)\n", (int)tACD.id, (int)tACD.GetActorSNO(), (int)snoBody, szWhy);
    tACD.ChangeActor(snoBody);
}

// ---- costs ----

FastAttribKey sCostKey(SNO snoPower)
{
    return MakeAttribKey(ATTRIBUTE_POWER_PRIMARY_RESOURCE_COST_OVERRIDE, snoPower);
}

// Another class's skill's cost in the hero's own primary resource.
float sScaledCost(const ActorCommonData & tACD, SNO snoPower, int nOwner, int nHero)
{
    const Classes & t = sClasses();
    AutoPowerDefinitionR pdefPower(snoPower);
    float flCost = PowerGetFormulaValue(&tACD, pdefPower, TAG_POWER_COST_RESOURCE, -1, -1, 0);
    if (PowerIsChannelled(tACD, pdefPower))
        flCost = PowerGetFormulaValue(&tACD, pdefPower, TAG_POWER_COST_CONTINUAL_RESOURCE, -1, -1, 0);
    if (!(flCost > 0.000001f))
        return 0.0f;
    const float flOwnerPool = pdefPower->bUseSecondaryResource ? t.arSecondaryBase[nOwner] : t.arPrimaryBase[nOwner];
    const float flHeroPool = t.arPrimaryBase[nHero];
    if (!(flOwnerPool > 0.0f) || !(flHeroPool > 0.0f))
        return flCost;
    float flScaled = flCost * flHeroPool / flOwnerPool;
    if (flScaled > flHeroPool * kMaxCostShare)
        flScaled = flHeroPool * kMaxCostShare;
    if (flScaled < 1.0f)
        flScaled = 1.0f;
    return flScaled;
}

// nAllowed: a class number scales only that class's skills (Dual class's pairing), kNoScaling scales
// none and only takes the old overrides back, anything else scales every other class (Classless).
void sUpdateCosts(Player & tPlayer, ActorCommonData & tACD, int nAllowed)
{
    std::set<SNO> & setSet = s_mapCostOverrides[tACD.id];
    std::set<SNO> setWanted;
    const int nHero = (int)PlayerGetPlayerClass(&tACD);
    if (nAllowed != kNoScaling && nHero >= 0 && nHero < kClasses)
    {
        for (int i = 0; i < NUM_SKILL_SLOTS; i++)
        {
            const SNO snoPower = tPlayer.tHeroStateData.tSavedData.tActiveSkills[i].snoSkill;
            if (snoPower == SNO_NONE || snoPower == INVALID_SNO)
                continue;
            const int nOwner = sPowerClass(snoPower);
            if (nOwner < 0 || nOwner == nHero)
                continue;
            if (nAllowed >= 0 && nOwner != nAllowed)
                continue;  // Dual class: only the paired class's skills are paid from the hero's pool
            const float flCost = sScaledCost(tACD, snoPower, nOwner, nHero);
            if (!(flCost > 0.0f))
                continue;
            setWanted.insert(snoPower);
            if (tACD.AttributesGetFloat(sCostKey(snoPower)) != flCost)
            {
                tACD.AttributesSetFloat(sCostKey(snoPower), flCost);
                fprintf(stderr, "classless: hero %d skill %d costs %.1f\n", (int)tACD.id, (int)snoPower, flCost);
            }
        }
    }
    for (std::set<SNO>::iterator it = setSet.begin(); it != setSet.end(); ++it)
        if (!setWanted.count(*it))
            tACD.AttributesSetFloat(sCostKey(*it), FLT_MAX);
    setSet.swap(setWanted);
}

// ---- the skill menu ----

int s_nViewClass = -1;  // the class the skill menu shows, -1 for the hero's own (client)

}  // namespace

int D3ModClasslessOn()
{
    return sOn() ? 1 : 0;
}

// What this hero would pay for another class's skill, in its own primary resource: 0 when the skill
// costs nothing, isn't a class skill, or is the hero's own class's. Dual class reports its paired
// class's costs with this (src/mods/dual_class.cpp).
float D3ModClasslessCostFor(ActorCommonData & tACD, SNO snoPower)
{
    const int nHero = (int)PlayerGetPlayerClass(&tACD);
    const int nOwner = sPowerClass(snoPower);
    if (nHero < 0 || nHero >= kClasses || nOwner < 0 || nOwner == nHero)
        return 0.0f;
    return sScaledCost(tACD, snoPower, nOwner, nHero);
}

// A class's own primary resource pool, which is what a foreign cost is scaled by (0 when the data
// doesn't have it).
float D3ModClasslessResourceBase(int nClass)
{
    if (nClass < 0 || nClass >= kClasses)
        return 0.0f;
    return sClasses().arPrimaryBase[nClass];
}

// The passive skills a class's own kits list, in kit order, with the level that unlocks each. The
// game keeps its passives as the kit's trait entries and shows the ones that aren't hidden and whose
// power is displayed, so this asks the same of the data (the console skill menu filters the same way).
int D3ModClasslessClassPassives(int nClass, SNO * outPowers, int * outLevels, int nMax)
{
    if (nClass < 0 || nClass >= kClasses || !outPowers || nMax <= 0)
        return 0;
    const Classes & t = sClasses();
    std::set<SNO> setSeen;
    int n = 0;
    for (std::set<SNO>::const_iterator itKit = t.setKits.begin(); itKit != t.setKits.end() && n < nMax; ++itKit)
    {
        std::map<SNO, int>::const_iterator itClass = t.mapKitClass.find(*itKit);
        if (itClass == t.mapKitClass.end() || itClass->second != nClass)
            continue;
        ScopedSkillKitDefinitionLockR pdefKit(*itKit);
        if (!pdefKit)
            continue;
        const int32 nCount = pdefKit->serTraitEntries.dwSize / sizeof(TraitEntry);
        for (int32 i = 0; i < nCount && n < nMax; i++)
        {
            const TraitEntry & tEntry = pdefKit->arTraitEntries[i];
            if (tEntry.snoPower == SNO_NONE || tEntry.snoPower == INVALID_SNO || tEntry.fHide || setSeen.count(tEntry.snoPower))
                continue;
            if (!PowerIsDisplayed(AutoPowerDefinitionR(tEntry.snoPower)))
                continue;
            setSeen.insert(tEntry.snoPower);
            outPowers[n] = tEntry.snoPower;
            if (outLevels)
                outLevels[n] = tEntry.nMasteryReq;
            n++;
        }
    }
    return n;
}

// The class whose skill kit lists a skill, or -1 (none, or more than one class).
int D3ModClasslessPowerClass(int snoPower)
{
    if (!sOn())
        return -1;
    const int nClass = sPowerClass((SNO)snoPower);
    return nClass >= 0 ? nClass : -1;
}

// SkillKitGetMatchingActiveSkillEntry found no entry for a skill in a kit: with the setting on and
// a hero class's kit, another class's entry for it.
const ActiveSkillEntry * D3ModClasslessActiveEntry(SNO snoSkillKit, SNO snoPower)
{
    if (!sOn())
    {
        // Classless off: only the second class this hero chose may answer (src/mods/dual_class.cpp).
        return D3ModDualClassEntryForKit(snoSkillKit, snoPower);
    }
    const Classes & t = sClasses();
    if (!t.setKits.count(snoSkillKit))
        return NULL;
    std::map<SNO, const ActiveSkillEntry *>::const_iterator it = t.mapEntry.find(snoPower);
    return it == t.mapEntry.end() ? NULL : it->second;
}

// The hero class that lists this skill kit, or -1 (a hireling's kit, or one the data doesn't have).
// Not a setting choice: which class owns a kit is a fact about the data. Used by Dual class.
int D3ModClasslessKitClass(SNO snoSkillKit)
{
    const Classes & t = sClasses();
    std::map<SNO, int>::const_iterator it = t.mapKitClass.find(snoSkillKit);
    return it == t.mapKitClass.end() ? -1 : it->second;
}

// The entry a class's own kit has for a skill, or NULL. Used by Dual class, which offers a paired
// class's entries and nothing else.
const ActiveSkillEntry * D3ModClasslessClassEntry(int nClass, SNO snoPower)
{
    if (nClass < 0 || nClass >= kClasses)
        return NULL;
    ScopedSkillKitDefinitionLockR pdefKit((SNO)sClasses().arKit[nClass]);
    if (!pdefKit)
        return NULL;
    const int32 nCount = pdefKit->serActiveSkillEntries.dwSize / sizeof(ActiveSkillEntry);
    for (int32 i = 0; i < nCount; i++)
    {
        if (pdefKit->arActiveSkillEntries[i].snoPower == snoPower)
            return &pdefKit->arActiveSkillEntries[i];
    }
    return NULL;
}

// A class's own trait entry for one of its passives, or NULL. The kit's trait entries are where the
// game keeps passives, so this is the same lookup the game does for its own class, on that class's kit.
const TraitEntry * D3ModClasslessClassTraitEntry(int nClass, SNO snoPower)
{
    if (nClass < 0 || nClass >= kClasses)
        return NULL;
    ScopedSkillKitDefinitionLockR pdefKit((SNO)sClasses().arKit[nClass]);
    if (!pdefKit)
        return NULL;
    const int32 nCount = pdefKit->serTraitEntries.dwSize / sizeof(TraitEntry);
    for (int32 i = 0; i < nCount; i++)
    {
        if (pdefKit->arTraitEntries[i].snoPower == snoPower)
            return &pdefKit->arTraitEntries[i];
    }
    return NULL;
}

// SkillKitGetMatchingTraitEntry found no entry for a passive in a hero class's kit: with Classless on,
// the entry from whichever class lists it; with Classless off, only the second class a hero chose
// answers, through D3ModDualClassTraitEntryForKit.
const TraitEntry * D3ModClasslessTraitEntry(SNO snoSkillKit, SNO snoPower)
{
    if (!sOn())
        return D3ModDualClassTraitEntryForKit(snoSkillKit, snoPower);
    const Classes & t = sClasses();
    if (!t.setKits.count(snoSkillKit))
        return NULL;
    const int nClass = sPowerClass(snoPower);
    return nClass < 0 ? NULL : D3ModClasslessClassTraitEntry(nClass, snoPower);
}

// A class's own skill kit, for the skill menu.
int D3ModClasslessClassKit(int nClass)
{
    if (nClass < 0 || nClass >= kClasses)
        return SNO_NONE;
    return (int)sClasses().arKit[nClass];
}

// The class the skill menu shows for a hero of nHeroClass, whose second class is nPairClass (-1 when
// it has none). Classless pages through all seven classes; with Classless off a dual-class hero has
// two pages only, its own class and the class it chose as second.
int D3ModClasslessViewClass(int nHeroClass, int nPairClass, int nBrowseAll)
{
    if (sOn() && s_nViewClass >= 0 && s_nViewClass < kClasses)
        return s_nViewClass;
    // With Classless off the menu normally has two pages: the hero's own class and the one that hero
    // chose. Dual class's picking (src/mods/dual_class.cpp) opens the whole ring while the player is
    // looking for a second class, so a class they have not chosen yet can be looked at first.
    if (!sOn() && s_nViewClass >= 0 && s_nViewClass < kClasses && (nBrowseAll || s_nViewClass == nPairClass))
        return s_nViewClass;
    return nHeroClass;
}

// The menu pages past a class's last (nStep 1) or first (-1) category: shows the next or the
// previous class. Returns 1 when it did, so the menu reads its lists again.
int D3ModClasslessStepClass(int nHeroClass, int nStep, int nPairClass, int nBrowseAll)
{
    if (nHeroClass < 0 || nHeroClass >= kClasses)
        return 0;
    if (sOn() || nBrowseAll)
    {
        // The hero's class comes first, then the others in the game's order.
        const int nNow = D3ModClasslessViewClass(nHeroClass, nPairClass, nBrowseAll);
        int nOrder = (nNow - nHeroClass + kClasses) % kClasses;
        nOrder = (nOrder + nStep + kClasses) % kClasses;
        s_nViewClass = (nHeroClass + nOrder) % kClasses;
        return 1;
    }
    if (nPairClass < 0)
        return 0;  // dual class off, or this hero has no second class: the game's own paging
    s_nViewClass = D3ModClasslessViewClass(nHeroClass, nPairClass, nBrowseAll) == nHeroClass ? nPairClass : nHeroClass;
    return 1;
}

// A ring slot was selected: show the class of the skill in it (the hero's own when empty).
void D3ModClasslessViewPower(int snoPower, int nHeroClass, int nPairClass, int nBrowseAll)
{
    int nClass = D3ModClasslessPowerClass(snoPower);
    if (nClass < 0 && !sOn() && nPairClass >= 0 && nPairClass != nHeroClass &&
        D3ModClasslessClassEntry(nPairClass, (SNO)snoPower))
        nClass = nPairClass;
    s_nViewClass = nClass >= 0 ? nClass : nHeroClass;
}

// Client (CPlayerInput.cpp): whether using this skill on this body changes the body (swap), so
// the client must let the server play its animation.
int D3ModClasslessSwaps(int snoBody, int snoPower)
{
    if (!sSwap())
        return 0;
    return sWantedBody((SNO)snoBody, (SNO)snoPower) != SNO_NONE;
}

// Server (Powers.cpp, PowerStartEx): a skill passed its checks and is about to start.
void D3ModClasslessBeforePower(ActorCommonData & tACD, int snoPower)
{
    if (!sSwap() || !ACDIsPlayer(tACD.id))
        return;
    if (sPowerClass((SNO)snoPower) < 0)
        return;
    s_mapLastSkill[tACD.id] = sNowMs();
    const SNO snoBody = sWantedBody(tACD.GetActorSNO(), (SNO)snoPower);
    if (snoBody != SNO_NONE)
        sChangeBody(tACD, snoBody, "skill");
}

// Server, once per update (src/mods/cheats.cpp).
void D3ModClasslessUpdate()
{
    static unsigned s_nUpdates;
    const bool bOn = sOn();
    const bool bSwap = sSwap();
    const bool bDual = d3_mod_on("dual_class") != 0;  // paired heroes' costs run through this loop too
    static bool s_bWasAny;
    if (!bOn && !bDual && !s_bWasAny)
        return;
    const bool bCosts = (++s_nUpdates % 30) == 0 || (bOn || bDual) != s_bWasAny;
    s_bWasAny = bOn || bDual;
    const uint64_t uNow = sNowMs();
    for (Player * ptPlayer = PlayerGetFirstInGame(); ptPlayer; ptPlayer = PlayerGetNextInGame(ptPlayer))
    {
        ActorCommonData * ptACD = ACDTryToGet(ptPlayer->idPlayerACD);
        if (!ptACD || !ptACD->IsInWorld())
            continue;
        if (bCosts)
        {
            // Classless scales every class it lets a hero use. With Classless off, a hero that chose a
            // second class scales that class's skills only, and a hero with no pairing scales nothing -
            // its own skills keep the game's costs.
            int nAllowed = kNoScaling;
            if (bOn)
                nAllowed = -1;
            else if (bDual)
            {
                const int nPair = D3ModDualClassClassOf((uint64_t)ptPlayer->uHeroId);
                if (nPair >= 0)
                    nAllowed = nPair;
            }
            sUpdateCosts(*ptPlayer, *ptACD, nAllowed);
        }
        const SNO snoHome = sHomeBody(*ptACD);
        if (snoHome == SNO_NONE || ptACD->GetActorSNO() == snoHome)
            continue;
        if (bSwap)
        {
            if (ActorPowersGetPrimary((ActorID)ACDGetOwner(ptACD->id)) != POWERID_INVALID)
            {
                s_mapLastSkill[ptACD->id] = uNow;
                continue;
            }
            if (uNow - s_mapLastSkill[ptACD->id] < (uint64_t)kBackAfterMs)
                continue;
        }
        sChangeBody(*ptACD, snoHome, bSwap ? "idle" : "swap off");
    }
}
