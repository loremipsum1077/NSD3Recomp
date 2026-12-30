// Dual class (setting dual_class; Mods: Experimental). Experimental, off by default.
//
// A hero keeps its own class - its gear, loot rolls, paragon, its own four passives, its body - and
// plays one chosen second class's active skills and one of that class's passives. Which second class,
// and which passive, is each hero's own choice, saved beside the saves in dual_class.txt
// (src/mods/dual_class_save.h) so two heroes of the same class can carry different pairings.
//
// This file holds the choices and their store. The game-facing changes hang off the Classless family,
// which already teaches the game to read another class's skill entries, page the skill menu past the
// hero's own class, and scale a foreign skill's cost into the hero's own resource:
// SkillKitDefinition.cpp, UISkillsConsole.cpp, Powers.cpp and CPlayerInput.cpp in patches/.
// Classless and Dual class can both be on: for a hero with its own pairing, that pairing is what its
// kit gains, and Classless's free paging stays open.
#include "X/Common/ActorCommonData.h"
#include "X/Common/Attributes/FastAttribConstantsSwig.h"
#include "X/Common/Player.h"
#include "X/Common/Definitions/PowerDefinition.h"
#include "X/Common/Powers/PowersCommon.h"
#include "X/Common/Definitions/SkillKitDefinition.h"
#include "X/Common/SNO/SNOFiles.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <chrono>

#include "dual_class_save.h"

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp

// Classless (src/mods/classless.cpp) already knows every class's skill kit, and its kit fallback is
// the line the game asks; Dual class answers through it rather than patching the same line twice.
int D3ModClasslessKitClass(SNO snoSkillKit);
int D3ModClasslessClassKit(int nClass);
const TraitEntry * D3ModClasslessClassTraitEntry(int nClass, SNO snoPower);
const ActiveSkillEntry * D3ModClasslessClassEntry(int nClass, SNO snoPower);
float D3ModClasslessCostFor(ActorCommonData & tACD, SNO snoPower);
float D3ModClasslessResourceBase(int nClass);
int D3ModClasslessClassPassives(int nClass, SNO * outPowers, int * outLevels, int nMax);
// X/Server/SPlayer.cpp, not declared in a header: put a passive in the hero's first empty passive slot.
void SPlayerAssignToEmptyTraitSlot(Player & tPlayer, SNO snoPower);
// X/Common/Player.cpp, not declared in a header: the passive the game has in one of the hero's slots.
SNO PlayerGetPowerInTraitSlot(const Player & tPlayer, const int32 nSlot);
// Below: whether a passive is one of the pairing class's, used by the hero's own passive scan too.
int D3ModDualClassHasTrait(int snoPower, int nPairClass);

namespace {

using namespace D3DualClassSave;

std::mutex s_tLock;
Picks s_mapPicks;
std::map<int, std::set<int>> s_mapClaims;  // a hero's own class -> the second classes its heroes chose
std::map<uint64_t, SNO> s_mapGranted;     // hero id -> the extra passive this mod gave it
std::map<uint64_t, int> s_mapLockedOut;   // hero id -> the level it last had no passive unlocked at
std::set<SNO> s_mapRejected;              // a trait entry the game will not apply, said once
std::set<int> s_mapNothingToSay;          // a class already reported as having none the game applies
std::string s_sFile;
time_t s_tWritten = 0;
long s_nSize = -1;
bool s_bLoaded = false;

// The screens that say the pairing to the player, named by the site number their patch passes:
// the main menu's game row, the hero select list, the hero profile card. Each says one line per run.
const int kScreens = 3;
const char * kScreenNames[kScreens] = { "the main menu row", "the hero select list", "the hero profile card" };
bool s_rgScreenSaid[kScreens] = { false, false, false };

const std::string & sPath()
{
    if (s_sFile.empty())
    {
        const char * szDir = d3_save_dir();
        s_sFile = std::string(szDir && *szDir ? szDir : ".") + "/dual_class.txt";
    }
    return s_sFile;
}

// Read the file again when it changed on disk, so a pick made in the skill menu is seen by the
// server side within a second, as mods.txt choices are.
void sRefresh()
{
    struct stat tStat;
    const bool bThere = stat(sPath().c_str(), &tStat) == 0;
    if (s_bLoaded && bThere && tStat.st_mtime == s_tWritten && (long)tStat.st_size == s_nSize)
    {
        return;
    }
    Picks mapPicks;
    if (!bThere || !Load(sPath(), mapPicks))
    {
        s_mapPicks.clear();
        s_bLoaded = true;
        s_tWritten = 0;
        s_nSize = -1;
        return;
    }
    s_mapPicks = mapPicks;
    s_bLoaded = true;
    s_tWritten = tStat.st_mtime;
    s_nSize = (long)tStat.st_size;
    fprintf(stderr, "dual class: %d pairing%s read from %s\n", (int)s_mapPicks.size(), s_mapPicks.size() == 1 ? "" : "s",
            sPath().c_str());
}

// What the hero chose, whatever the setting says now - only used to say in the log what the setting
// changes about the game's own answers. Call it with s_tLock held (it refreshes the store).
Pick sStoredLocked(uint64_t uHeroId)
{
    Pick tPick;
    if (!uHeroId)
    {
        return tPick;
    }
    sRefresh();
    const auto it = s_mapPicks.find(uHeroId);
    if (it != s_mapPicks.end())
    {
        tPick = it->second;
    }
    return tPick;
}

// The same, for a caller with no lock of its own. std::mutex is not reentrant: s_tLock is held here,
// so anything already inside it must use sStoredLocked.
Pick sStoredOf(uint64_t uHeroId)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    return sStoredLocked(uHeroId);
}

// The hero's pick, or nothing when the mod is off or the hero never chose one.
Pick sPickOf(uint64_t uHeroId)
{
    if (!d3_mod_on("dual_class"))
    {
        return Pick();
    }
    return sStoredOf(uHeroId);
}

// The run's own notes (what each hero was given, which trait entries the game refuses, which hero
// already heard why it has nothing) are shared with the kit lookups, which the game can call from
// another thread in the middle of this mod's own pass through the game's passive code. So each of
// these takes the lock for its own look only: nothing here holds s_tLock across a call into the game.
SNO sPassiveGivenTo(uint64_t uHeroId)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    const auto it = s_mapGranted.find(uHeroId);
    return it == s_mapGranted.end() ? SNO_NONE : it->second;
}

void sMarkGranted(uint64_t uHeroId, SNO snoPassive)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    s_mapGranted[uHeroId] = snoPassive;
}

void sForgetGrant(uint64_t uHeroId)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    s_mapGranted.erase(uHeroId);
}

bool sGameTakesPassive(SNO snoPassive)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    return s_mapRejected.count(snoPassive) == 0;
}

void sMarkPassiveRefused(SNO snoPassive)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    s_mapRejected.insert(snoPassive);
}

// True the first time only, so a hero that is too low for any of them hears it once per level.
bool sSaidLockedOut(uint64_t uHeroId, int nHeroLevel)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    const auto it = s_mapLockedOut.find(uHeroId);
    if (it != s_mapLockedOut.end() && it->second == nHeroLevel)
    {
        return false;
    }
    s_mapLockedOut[uHeroId] = nHeroLevel;
    return true;
}

// True the first time only, for a class with no passive the game will take at all.
bool sSaidNoPassive(int nClass)
{
    std::lock_guard<std::mutex> tGuard(s_tLock);
    return s_mapNothingToSay.insert(nClass).second;
}

// The passive skills a class's own kits list, cached per class and named once with the level each
// unlocks at, so a pick can be given as a number and the menu can show them.
const std::vector<std::pair<SNO, int> > & sClassPassives(int nClass)
{
    static std::map<int, std::vector<std::pair<SNO, int> > > mapPassives;
    std::map<int, std::vector<std::pair<SNO, int> > >::iterator it = mapPassives.find(nClass);
    if (it != mapPassives.end())
    {
        return it->second;
    }
    SNO arPowers[24];
    int arLevels[24];
    const int nFound = D3ModClasslessClassPassives(nClass, arPowers, arLevels, 24);
    std::vector<std::pair<SNO, int> > & rVec = mapPassives[nClass];
    fprintf(stderr, "dual class: %s passives", ClassNameOf(nClass));
    for (int i = 0; i < nFound; i++)
    {
        rVec.push_back(std::make_pair(arPowers[i], arLevels[i]));
        fprintf(stderr, " %d@%d", (int)arPowers[i], arLevels[i]);
    }
    fprintf(stderr, "\n");
    return rVec;
}

// The passive this hero gains when its level reaches it: the one it picked when its second class
// really lists it, otherwise the first that class lists that this hero's level reaches. The second
// class's own unlock levels decide, not the hero's. SNO_NONE when nothing is unlocked yet.
SNO sPassiveFor(int nSecondClass, uint64_t uPicked, int nHeroLevel)
{
    const std::vector<std::pair<SNO, int> > & rVec = sClassPassives(nSecondClass);
    for (size_t i = 0; i < rVec.size(); i++)
    {
        if ((uint64_t)rVec[i].first == uPicked && nHeroLevel >= rVec[i].second)
        {
            return rVec[i].first;
        }
    }
    for (size_t i = 0; i < rVec.size(); i++)
    {
        if (nHeroLevel >= rVec[i].second)
        {
            return rVec[i].first;
        }
    }
    return SNO_NONE;
}

// The passive of the pairing's class the hero has equipped in one of its four passive slots, or
// SNO_NONE. Where the game keeps passives is where the player's choice is: the Skills menu equips one
// through the game's own trait switch, so the equipped one is the pick, not a separate choice.
SNO sEquippedPairPassive(const Player & tPlayer, int nSecondClass)
{
    for (int i = 0; i < 4; i++)
    {
        const SNO snoTrait = PlayerGetPowerInTraitSlot(tPlayer, i);
        if (snoTrait != SNO_NONE && D3ModDualClassHasTrait((int)snoTrait, nSecondClass))
        {
            return snoTrait;
        }
    }
    return SNO_NONE;
}

// Give the hero a passive the way the game teaches one to its own heroes (PlayerLearnSkill in
// X/Server/LuaScript/ScriptUtil.cpp): the skill level for it on the body, the game's own passive pass,
// and a place in the hero's saved passive slots. The level goes on ATTRIBUTE_SKILL, not the total the
// passive is read from - the total is worked out from it and stays 0 when written directly.
// Whether the game set its trait flag is the answer to whether it took this one; the caller keeps or
// drops it on that.
bool sApplyPassive(Player & tPlayer, ActorCommonData & tACD, int nSecondClass, SNO snoPassive, bool bReplace)
{
    tACD.AttributesSetInt(MakeAttribKey(ATTRIBUTE_SKILL, snoPassive), 1);
    tACD.ApplyPassive(snoPassive, FALSE);
    if (!tACD.AttributesGetInt(MakeAttribKey(ATTRIBUTE_TRAIT, snoPassive)))
    {
        fprintf(stderr, "dual class: the game would not take %s (%d) as a passive\n",
                SNOToString(POWER_SNO, snoPassive).str(), (int)snoPassive);
        return false;
    }
    // The hero's own passive slots are where the game keeps them, saves them, and rebuilds them when
    // the hero loads. -1 means the hero's four are full, which is the skill menu's business to sort.
    SPlayerAssignToEmptyTraitSlot(tPlayer, snoPassive);
    int nSlot = -1;
    for (int i = 0; i < 4; i++)
    {
        if (PlayerGetPowerInTraitSlot(tPlayer, i) == snoPassive)
        {
            nSlot = i;
            break;
        }
    }
    sMarkGranted((uint64_t)tPlayer.uHeroId, snoPassive);
    const char * sWhat = bReplace ? "put back" : "granted";
    if (nSlot >= 0)
    {
        fprintf(stderr, "dual class: %s passive %s %s to hero %llx, in the hero's passive slot %d\n",
                ClassNameOf(nSecondClass), SNOToString(POWER_SNO, snoPassive).str(), sWhat, (unsigned long long)tPlayer.uHeroId, nSlot);
    }
    else
    {
        fprintf(stderr, "dual class: %s passive %s %s to hero %llx, but its four passive slots are full\n",
                ClassNameOf(nSecondClass), SNOToString(POWER_SNO, snoPassive).str(), sWhat, (unsigned long long)tPlayer.uHeroId);
    }
    return true;
}

// Give the hero one of its second class's passives: its pick first, then the rest in the order the
// class lists them, stopping at the first the game actually applies. The kit's trait entries are what
// that class's passive page offers, but only the game knows which of them it can apply (its own
// ApplyPassive decides what counts as a passive), so an entry it refuses is said once and kept out.
void sGrantPassive(Player & tPlayer, ActorCommonData & tACD, const Pick & tPick, int nHeroLevel)
{
    const std::vector<std::pair<SNO, int> > & rVec = sClassPassives(tPick.nClass);
    std::vector<SNO> arTry;
    for (size_t i = 0; i < rVec.size(); i++)
    {
        const SNO snoPassive = rVec[i].first;
        if (nHeroLevel < rVec[i].second || !sGameTakesPassive(snoPassive))
        {
            continue;
        }
        if ((uint64_t)snoPassive == tPick.uPassivePower)
        {
            arTry.insert(arTry.begin(), snoPassive);
        }
        else
        {
            arTry.push_back(snoPassive);
        }
    }
    if (arTry.empty())
    {
        return;  // nothing unlocked at this level yet, or everything unlocked was refused and said
    }
    for (size_t i = 0; i < arTry.size(); i++)
    {
        if (sApplyPassive(tPlayer, tACD, tPick.nClass, arTry[i], false))
        {
            return;
        }
        sMarkPassiveRefused(arTry[i]);
        fprintf(stderr, "dual class: %s passive %d (%s) is not one the game applies\n", ClassNameOf(tPick.nClass),
                (int)arTry[i], SNOToString(POWER_SNO, arTry[i]).str());
    }
    if (sSaidNoPassive(tPick.nClass))
    {
        fprintf(stderr, "dual class: no %s passive the game applies\n", ClassNameOf(tPick.nClass));
    }
}

}  // namespace

// The hero's second class (PLAYER_CLASS_... order), or -1 for its own class only. Any thread.
int D3ModDualClassClassOf(uint64_t uHeroId)
{
    return sPickOf(uHeroId).nClass;
}

// The passive power the hero picked from that class, or 0 for none.
uint64_t D3ModDualClassPassiveOf(uint64_t uHeroId)
{
    return sPickOf(uHeroId).uPassivePower;
}

// The hero's pairing as the game's own kit lookup asks it. Called by the skill kit and the skill
// menu (patches/X/Common/Definitions/SkillKitDefinition.cpp.patch,
// patches/X/Client/UserInterface/Console/UISkillsConsole.cpp.patch).
bool D3ModDualClassHas(uint64_t uHeroId)
{
    return sPickOf(uHeroId).nClass >= 0;
}

// Whether the row is on at all: the skill menu's paging gate. Whether a given hero has a second class
// to page to is D3ModDualClassPairingFor.
int D3ModDualClassOn()
{
    return d3_mod_on("dual_class") ? 1 : 0;
}

// The hero's second class while the setting is on, or -1 when the setting is off or the hero has no
// pairing. The skill menu pages to this class, so a pairing is a page in the hero's own menu even when
// Classless is off; the choice stays in the file with the pairing off, and this says it is not in use.
int D3ModDualClassPairingFor(uint64_t uHeroId)
{
    return d3_mod_on("dual_class") ? D3ModDualClassClassOf(uHeroId) : -1;
}

// The same for a screen that is about to *say* the pairing to the player (the main menu row, the hero
// select list, the hero profile card). Says one line per screen per run, which is the proof a run log
// carries that the pairing reaches the words the player reads rather than only the kit lookup.
int D3ModDualClassPairingShown(uint64_t uHeroId, int nSite)
{
    const int nPair = D3ModDualClassPairingFor(uHeroId);
    if (nPair < 0)
    {
        return -1;
    }
    if (nSite >= 0 && nSite < kScreens && !s_rgScreenSaid[nSite])
    {
        s_rgScreenSaid[nSite] = true;
        fprintf(stderr, "dual class: %s names hero %llx with its second class %s\n",
                kScreenNames[nSite], (unsigned long long)uHeroId, ClassNameOf(nPair));
    }
    return nPair;
}

// The same for the skill menu, which has an actor rather than a hero id. The hero is who owns that body.
int D3ModDualClassPairingForACD(ACDID idACD)
{
    if (!d3_mod_on("dual_class"))
    {
        return -1;
    }
    for (Player * ptPlayer = PlayerGetFirstInGame(); ptPlayer; ptPlayer = PlayerGetNextInGame(ptPlayer))
    {
        if (ptPlayer->idPlayerACD == idACD)
        {
            return sPickOf((uint64_t)ptPlayer->uHeroId).nClass;
        }
    }
    return -1;
}

// Whether a passive is one the pairing's class brings to the hero's passive page, or 0 when it is not
// (the hero's own passives stay untagged). The hero's four passive slots hold both classes' passives,
// so without a label on the page a second class's passive looks like an unlabelled extra; the menu
// says the class's name with the game's own wording. The class's own kit trait list is what defines
// its passives - a passive's own power carries no class restriction tag, so it cannot answer this.
int D3ModDualClassHasTrait(int snoPower, int nPairClass)
{
    return D3ModClasslessClassTraitEntry(nPairClass, (SNO)snoPower) ? 1 : 0;
}

// The passive page's numbers, for the log (the game's own counts, read where the menu builds its
// page): a pairing puts its class's passives beside the hero's own, and the hero equips one of them.
// Said when the numbers change, which is when the pairing or the hero's level does.
void D3ModDualClassTraitPageReport(int nOwnClass, int nPairClass, int nOwn, int nAll)
{
    static int s_nOwn = -1, s_nAll = -1;
    if (nOwn == s_nOwn && nAll == s_nAll)
    {
        return;
    }
    s_nOwn = nOwn;
    s_nAll = nAll;
    fprintf(stderr, "dual class: the passive page offers %d %s and %d %s passive%s\n", nOwn, ClassNameOf(nOwnClass),
            nAll - nOwn, ClassNameOf(nPairClass), (nAll - nOwn) == 1 ? "" : "s");
}

// Choose a hero's second class and passive (the Skills menu picks, and the tests). 0 keeps the
// passive the hero already picked; a class of -1 takes the pairing away from that hero. Written to
// dual_class.txt at once, so a game started later, or the other half of this process, sees it.
void D3ModDualClassPick(uint64_t uHeroId, int nClass, uint64_t uPassivePower)
{
    if (!uHeroId)
    {
        return;
    }
    std::lock_guard<std::mutex> tGuard(s_tLock);
    sRefresh();
    Pick tPick = s_mapPicks[uHeroId];
    if (nClass >= 0)
    {
        tPick.nClass = nClass;
    }
    else
    {
        s_mapPicks.erase(uHeroId);
        if (!Save(sPath(), s_mapPicks))
        {
            fprintf(stderr, "dual class: could not write %s\n", sPath().c_str());
        }
        fprintf(stderr, "dual class: hero %llx lost its second class\n", (unsigned long long)uHeroId);
        return;
    }
    if (uPassivePower)
    {
        tPick.uPassivePower = uPassivePower;
    }
    s_mapPicks[uHeroId] = tPick;
    if (!Save(sPath(), s_mapPicks))
    {
        fprintf(stderr, "dual class: could not write %s\n", sPath().c_str());
        return;
    }
    struct stat tStat;
    if (stat(sPath().c_str(), &tStat) == 0)
    {
        s_tWritten = tStat.st_mtime;
        s_nSize = (long)tStat.st_size;
    }
    fprintf(stderr, "dual class: hero %llx plays %s%s%llu\n", (unsigned long long)uHeroId, ClassNameOf(tPick.nClass),
            tPick.uPassivePower ? " passive " : "", tPick.uPassivePower);
}

// The game's kit lookup found nothing in a hero class's kit and Classless is off: answer with the
// entries of the second classes heroes of that class chose, and nothing else.
//
// A kit is shared by every hero of its class, and the lookup is not told which hero is asking, so a
// pairing is claimed for the class: in solo play that is exactly the one hero's pairing, and in co-op
// or with AI heroes a kit accepts what any of its heroes claimed this game. What each hero can put
// on its own bar is the skill menu's choice, which does know the hero.
const ActiveSkillEntry * D3ModDualClassEntryForKit(SNO snoSkillKit, SNO snoPower)
{
    if (!d3_mod_on("dual_class"))
    {
        return NULL;
    }
    const int nKitClass = D3ModClasslessKitClass(snoSkillKit);
    if (nKitClass < 0)
    {
        return NULL;  // a hireling's kit, or one the data doesn't have: the game's answer stands
    }
    std::vector<int> arClaims;
    {
        std::lock_guard<std::mutex> tGuard(s_tLock);
        const auto it = s_mapClaims.find(nKitClass);
        if (it == s_mapClaims.end())
        {
            return NULL;
        }
        arClaims.assign(it->second.begin(), it->second.end());
    }
    for (int nClass : arClaims)
    {
        if (nClass == nKitClass)
        {
            continue;
        }
        const ActiveSkillEntry * ptEntry = D3ModClasslessClassEntry(nClass, snoPower);
        if (ptEntry)
        {
            return ptEntry;
        }
    }
    return NULL;
}

// The passive half of the same answer: a hero class's kit that lacks a trait entry answers with the
// entry of the class its hero chose as second. PowerCanActorTrainTrait reads this lookup, so without
// it the server refuses to train a second class's passive, and the game would drop it from a hero
// that saved one.
const TraitEntry * D3ModDualClassTraitEntryForKit(SNO snoSkillKit, SNO snoPower)
{
    if (!d3_mod_on("dual_class"))
    {
        return NULL;
    }
    const int nKitClass = D3ModClasslessKitClass(snoSkillKit);
    if (nKitClass < 0)
    {
        return NULL;  // a hireling's kit, or one the data doesn't have: the game's answer stands
    }
    std::vector<int> arClaims;
    {
        std::lock_guard<std::mutex> tGuard(s_tLock);
        const auto it = s_mapClaims.find(nKitClass);
        if (it == s_mapClaims.end())
        {
            return NULL;
        }
        arClaims.assign(it->second.begin(), it->second.end());
    }
    for (int nClass : arClaims)
    {
        if (nClass == nKitClass)
        {
            continue;
        }
        const TraitEntry * ptEntry = D3ModClasslessClassTraitEntry(nClass, snoPower);
        if (ptEntry)
        {
            return ptEntry;
        }
    }
    return NULL;
}

// A hero of nOwnClass plays nSecondClass as its second class (the join, and a pick made in the menu).
void D3ModDualClassClaim(int nOwnClass, int nSecondClass)
{
    if (nOwnClass < 0 || nOwnClass >= kClasses || nSecondClass < 0 || nSecondClass >= kClasses || nOwnClass == nSecondClass)
    {
        return;
    }
    std::lock_guard<std::mutex> tGuard(s_tLock);
    s_mapClaims[nOwnClass].insert(nSecondClass);
}

// Called by SHero.cpp when a hero joins a game (patches/X/Server/SHero.cpp.patch), after the unlocks
// pass: claim the pairing, and ask the game's own kit lookup whether it now answers for the paired
// class's skills - which is what training them and the check when a hero loads then depend on.
void D3ModDualClassOnJoin(Player & tPlayer)
{
    const Pick tPick = sStoredOf((uint64_t)tPlayer.uHeroId);
    if (tPick.nClass < 0)
    {
        return;
    }
    const bool bOn = d3_mod_on("dual_class") != 0;
    const int nOwnClass = (int)PlayerGetPlayerClass(&tPlayer);
    if (bOn)
    {
        D3ModDualClassClaim(nOwnClass, tPick.nClass);
    }

    // The hero's passive slots as the game loaded them, before this mod adds anything: whether a saved
    // pairing kept its passive through the game's own check when the hero loads shows up here.
    fprintf(stderr, "dual class: hero %llx passive slots as the game loaded them:", (unsigned long long)tPlayer.uHeroId);
    for (int i = 0; i < 4; i++)
    {
        const SNO snoTrait = PlayerGetPowerInTraitSlot(tPlayer, i);
        fprintf(stderr, " %s", snoTrait == SNO_NONE ? "-" : SNOToString(POWER_SNO, snoTrait).str());
    }
    fprintf(stderr, "\n");

    const SNO snoOwnKit = (SNO)D3ModClasslessClassKit(nOwnClass);
    const SNO snoPairKit = (SNO)D3ModClasslessClassKit(tPick.nClass);
    ActorCommonData * ptACD = ACDTryToGet(tPlayer.idPlayerACD);
    const float flHeroPool = D3ModClasslessResourceBase(nOwnClass);
    const float flPairPool = D3ModClasslessResourceBase(tPick.nClass);
    int nTotal = 0, nAccepted = 0, nCosted = 0;
    float flCostMin = 0.0f, flCostMax = 0.0f;
    ScopedSkillKitDefinitionLockR pdefKit(snoPairKit);
    if (pdefKit && snoOwnKit != SNO_NONE)
    {
        const int32 nCount = pdefKit->serActiveSkillEntries.dwSize / sizeof(ActiveSkillEntry);
        for (int32 i = 0; i < nCount; i++)
        {
            const SNO snoPower = pdefKit->arActiveSkillEntries[i].snoPower;
            if (snoPower == SNO_NONE || snoPower == INVALID_SNO)
            {
                continue;
            }
            nTotal++;
            if (SkillKitGetMatchingActiveSkillEntry(snoOwnKit, snoPower))
            {
                nAccepted++;
            }
            if (!ptACD)
            {
                continue;
            }
            const float flCost = D3ModClasslessCostFor(*ptACD, snoPower);
            if (!(flCost > 0.0f))
            {
                continue;
            }
            if (!nCosted || flCost < flCostMin)
            {
                flCostMin = flCost;
            }
            if (flCost > flCostMax)
            {
                flCostMax = flCost;
            }
            nCosted++;
        }
    }
    fprintf(stderr, "dual class: hero %llx joins as %s + %s; setting %s, the game's kit lookup answers %d of %d %s skills\n",
            (unsigned long long)tPlayer.uHeroId, ClassNameOf(nOwnClass), ClassNameOf(tPick.nClass), bOn ? "on" : "off", nAccepted,
            nTotal, ClassNameOf(tPick.nClass));
    if (nCosted && bOn)
    {
        // The same maths the server's cost pass uses: the paired class's costs are paid out of the
        // hero's own pool, scaled by the two pools and never past three quarters of it.
        fprintf(stderr, "dual class: %s costs %.1f-%.1f paid from the hero's %.0f (%s pool %.0f)\n", ClassNameOf(tPick.nClass),
                flCostMin, flCostMax, flHeroPool, ClassNameOf(tPick.nClass), flPairPool);
    }
    if (bOn)
    {
        // Named here so a pick can be written by number; the grant itself waits for the update pass,
        // which is where the game knows the hero's level.
        sClassPassives(tPick.nClass);
    }
}

// Server, once per update (src/mods/cheats.cpp): give each hero with a pairing its second class's one
// passive, and keep it. Two things make this a pass rather than a join-time call: the hero's level is
// not filled in when the join hook runs (a fresh hero reads level 0 there), and a hero that levels up
// unlocks more of the second class's passives later. The game also rebuilds a hero's passives when gear
// or a skill change runs its own passive pass, which drops a passive the hero was never trained in.
void D3ModDualClassUpdate()
{
    static unsigned s_nUpdates;
    if (!d3_mod_on("dual_class") || (++s_nUpdates % 30) != 0)
    {
        return;
    }
    for (Player * ptPlayer = PlayerGetFirstInGame(); ptPlayer; ptPlayer = PlayerGetNextInGame(ptPlayer))
    {
        const uint64_t uHeroId = (uint64_t)ptPlayer->uHeroId;
        const Pick tPick = sPickOf(uHeroId);
        if (tPick.nClass < 0)
        {
            continue;
        }
        ActorCommonData * ptACD = ACDTryToGet(ptPlayer->idPlayerACD);
        if (!ptACD || !ptACD->IsInWorld())
        {
            continue;
        }
        // The level the game itself compares a skill's unlock against, on the body the passive has to
        // land on (the skill menu reads this one through the player; a fresh hero's copy in Player is
        // still 0 when the join chain runs).
        const int nLevel = ptACD->AttributesGetInt(FastAttribKey(ATTRIBUTE_LEVEL));

        // What the hero itself has equipped from the pairing's class. The Skills menu equips a passive
        // with the game's own trait switch, so when there is one, that is the hero's pick: the file is
        // written to match the hero, and there is nothing left to grant.
        const SNO snoEquipped = sEquippedPairPassive(*ptPlayer, tPick.nClass);
        if (snoEquipped != SNO_NONE)
        {
            if ((uint64_t)snoEquipped != tPick.uPassivePower)
            {
                D3ModDualClassPick(uHeroId, tPick.nClass, (uint64_t)snoEquipped);
            }
            if (sPassiveGivenTo(uHeroId) != snoEquipped)
            {
                sMarkGranted(uHeroId, snoEquipped);
            }
            if (!ptACD->AttributesGetInt(MakeAttribKey(ATTRIBUTE_TRAIT, snoEquipped)))
            {
                sApplyPassive(*ptPlayer, *ptACD, tPick.nClass, snoEquipped, true);  // the game's own pass dropped it
            }
            continue;
        }

        const SNO snoGiven = sPassiveGivenTo(uHeroId);
        if (snoGiven != SNO_NONE)
        {
            if (ptACD->AttributesGetInt(MakeAttribKey(ATTRIBUTE_TRAIT, snoGiven)))
            {
                continue;  // this hero has it, and the game still knows it
            }
            // The game dropped it (a gear or skill change rebuilt the hero). Put it back; if it now
            // won't take it either, that entry goes back to being tried over.
            sForgetGrant(uHeroId);
            sApplyPassive(*ptPlayer, *ptACD, tPick.nClass, snoGiven, true);
            continue;
        }
        if (sPassiveFor(tPick.nClass, tPick.uPassivePower, nLevel) == SNO_NONE && sSaidLockedOut(uHeroId, nLevel))
        {
            fprintf(stderr, "dual class: no %s passive unlocked for hero %llx at level %d\n", ClassNameOf(tPick.nClass),
                    (unsigned long long)uHeroId, nLevel);
        }
        sGrantPassive(*ptPlayer, *ptACD, tPick, nLevel);
    }
}

// Picking the second class in the Skills menu (the patch to UISkillsConsole.cpp calls this from the
// screen's own update with the game's left shoulder button). What the player is looking at is the pick:
// a press on the hero's own class page starts or stops browsing all seven classes, a press on another
// class's page arms it and a press there again commits it. Two presses because the pairing is saved with
// the heroes and a stray press should not rewrite one. Only the pairing changes here: what the hero has
// equipped stays as the hero left it, and the new class's passive can only go into a slot already free.
struct PickUI
{
    PickUI() : nArmed(-1), bBrowse(false), bDown(false), uArmMs(0), uSeenMs(0), nHint(0) {}
    int nArmed;    // the class waiting for its second press, -1 for none
    bool bBrowse;  // the class ring walks all seven while this is on
    bool bDown;    // the shoulder as the last update saw it, so holding it is one press
    uint64_t uArmMs;
    uint64_t uSeenMs;
    int nHint;     // 0 nothing to say, 1 press to change, 2 picking, 3 armed
};

std::mutex s_tPickLock;                  // the menu's own state, taken on its own and held short
std::map<uint64_t, PickUI> s_mapPickUI;
const uint64_t kArmLapseMs = 6000;      // an armed pick waits this long for its second press
const uint64_t kBrowseLapseMs = 60000;  // browsing gives up when the player stops paging

uint64_t sPickNowMs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// Whether this hero's skill menu is browsing every class right now (the paging functions take it).
int D3ModDualClassBrowseAll(uint64_t uHeroId)
{
    if (!uHeroId)
    {
        return 0;
    }
    std::lock_guard<std::mutex> tGuard(s_tPickLock);
    const auto it = s_mapPickUI.find(uHeroId);
    return it != s_mapPickUI.end() && it->second.bBrowse ? 1 : 0;
}

// The same for a caller holding an actor instead of a hero id (the skill menu's skill lists).
int D3ModDualClassBrowseAllACD(ACDID idACD)
{
    if (!d3_mod_on("dual_class"))
    {
        return 0;
    }
    for (Player * ptPlayer = PlayerGetFirstInGame(); ptPlayer; ptPlayer = PlayerGetNextInGame(ptPlayer))
    {
        if (ptPlayer->idPlayerACD == idACD)
        {
            return D3ModDualClassBrowseAll((uint64_t)ptPlayer->uHeroId);
        }
    }
    return 0;
}

// What the menu says about picking: 0 nothing, 1 press the shoulder to change, 2 picking (page to a
// class and press), 3 armed (press again to take *pnClass).
int D3ModDualClassPickHint(uint64_t uHeroId, int * pnClass)
{
    if (pnClass)
    {
        *pnClass = -1;
    }
    if (!uHeroId)
    {
        return 0;
    }
    std::lock_guard<std::mutex> tGuard(s_tPickLock);
    const auto it = s_mapPickUI.find(uHeroId);
    if (it == s_mapPickUI.end())
    {
        return 0;
    }
    if (pnClass)
    {
        *pnClass = it->second.nArmed;
    }
    return it->second.nHint;
}

// One Skills menu update for this hero: the class page it is looking at and whether the shoulder is
// held. Returns 1 when the menu should read its lists again. Pass uNowMs 0 for the clock, or a time of
// the caller's (the tests use their own, so a lapse is checked without waiting for one).
int D3ModDualClassSkillPress(uint64_t uHeroId, int nHeroClass, int nViewedClass, int bDown, uint64_t uNowMs)
{
    if (!uHeroId || nHeroClass < 0 || nHeroClass >= kClasses || !d3_mod_on("dual_class"))
    {
        return 0;
    }
    if (!uNowMs)
    {
        uNowMs = sPickNowMs();
    }

    bool bChanged = false;
    bool bCommit = false;
    int nCommit = -1;
    {
        std::lock_guard<std::mutex> tGuard(s_tPickLock);
        PickUI & tUI = s_mapPickUI[uHeroId];

        if (tUI.nArmed >= 0 && uNowMs > tUI.uArmMs + kArmLapseMs)
        {
            fprintf(stderr, "dual class: hero %llx never confirmed taking %s as its second class\n",
                    (unsigned long long)uHeroId, ClassNameOf(tUI.nArmed));
            tUI.nArmed = -1;
            tUI.uArmMs = 0;
            tUI.nHint = tUI.bBrowse ? 2 : 1;
            bChanged = true;
        }
        if (tUI.bBrowse && tUI.uSeenMs && uNowMs > tUI.uSeenMs + kBrowseLapseMs)
        {
            fprintf(stderr, "dual class: hero %llx stopped picking\n", (unsigned long long)uHeroId);
            tUI.bBrowse = false;
            tUI.nArmed = -1;
            tUI.nHint = 1;
            bChanged = true;
        }

        const bool bFresh = bDown != 0 && !tUI.bDown;
        tUI.bDown = bDown != 0;
        tUI.uSeenMs = uNowMs;
        if (!bFresh)
        {
            return bChanged ? 1 : 0;
        }

        if (nViewedClass == nHeroClass)
        {
            tUI.bBrowse = !tUI.bBrowse;
            tUI.nArmed = -1;
            tUI.uArmMs = 0;
            tUI.nHint = tUI.bBrowse ? 2 : 1;
            bChanged = true;
            fprintf(stderr, "dual class: hero %llx %s picking; the class ring %s\n", (unsigned long long)uHeroId,
                    tUI.bBrowse ? "starts" : "stops",
                    tUI.bBrowse ? "walks all seven classes" : "goes back to the hero's own class and its second");
        }
        else if (!tUI.bBrowse)
        {
            tUI.bBrowse = true;
            tUI.nArmed = -1;
            tUI.nHint = 2;
            bChanged = true;
            fprintf(stderr, "dual class: hero %llx starts picking; the class ring walks all seven classes\n",
                    (unsigned long long)uHeroId);
        }
        else if (tUI.nArmed == nViewedClass)
        {
            bCommit = true;
            nCommit = nViewedClass;
            tUI.bBrowse = false;
            tUI.nArmed = -1;
            tUI.uArmMs = 0;
            tUI.nHint = 1;
        }
        else
        {
            tUI.nArmed = nViewedClass;
            tUI.uArmMs = uNowMs;
            tUI.nHint = 3;
            bChanged = true;
            fprintf(stderr, "dual class: hero %llx is about to take %s as its second class; press again to confirm\n",
                    (unsigned long long)uHeroId, ClassNameOf(nViewedClass));
        }
    }

    if (!bCommit)
    {
        return bChanged ? 1 : 0;
    }
    // The pairing is the player's choice. The passive the hero equipped from the class it is leaving is
    // the hero's equipment and stays; this mod's own grant record is dropped so the new class's passive
    // gets its turn, into a free slot only.
    D3ModDualClassPick(uHeroId, nCommit, 0);
    D3ModDualClassClaim(nHeroClass, nCommit);
    sForgetGrant(uHeroId);
    fprintf(stderr, "dual class: hero %llx now plays %s as its second class; what it had equipped stays equipped\n",
            (unsigned long long)uHeroId, ClassNameOf(nCommit));
    return 1;
}

namespace SHero {
void D3ModDualClassOnJoin(Player & tPlayer)
{
    ::D3ModDualClassOnJoin(tPlayer);
}
}  // namespace SHero
