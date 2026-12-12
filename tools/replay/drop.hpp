// Synthetic item catalog and boundaries for the catch-up drop orchestration.
// Targeting, fallback draws, level cap, cooldown and progression come from Decomp.
#include <algorithm>
#include "X/Common/HirelingSwig.h"
#include "X/Common/ItemsSwig.h"

namespace drop {
using PlayerClass = int32;
using HirelingClass = int32;
using GBID = int32;
constexpr int ACDID_INVALID = -1, LC_UNKNOWN = 0;
namespace blz { using std::min; }

static struct State {
    int victimLevel, playerClass, count;
    int slot, level, modified, spawned, event;
    int targets[4][2];
} state;

static ActorCommonData& ACDGet(int id) { return *ACDTryToGet(id); }
struct LooteeInfo {
    SNO snoTreasureClass;
    struct { int nLevel; } tLooteeParams;
    void InitializeFromACD(const ActorCommonData&, int) { tLooteeParams.nLevel = state.victimLevel; }
};
struct LootSpecifier {
    struct { int gbid; } hGBItem;
    int eTargetedPlayerClass, eTargetedHirelingClass;
    void FillInTargetedClass(PlayerClass, RNG*, BOOL);
};
struct LootSpecifierArray {
    LootSpecifier entries[4]{};
    int count = 0;
    int GetArraySize() const { return count; }
    LootSpecifier& operator[](int i) { return entries[i]; }
};

static bool LootGetLootSpecifiers(const LooteeInfo& info, int, LootSpecifierArray& list,
                                  const void*, BOOL, int, const void*) {
    state.slot = info.snoTreasureClass;
    state.level = info.tLooteeParams.nLevel;
    if (state.count < 0) return false;
    list.count = state.count;
    for (int i = 0; i < list.count; ++i) list[i].hGBItem.gbid = i + 1;
    return true;
}
static int PlayerGetPlayerClass(const Player*) { return state.playerClass; }
static bool ItemHasLabel(int id, decltype(ITL_FOLLOWER_SPECIAL) label) { return id == 2 && label == ITL_FOLLOWER_SPECIAL; }
static bool ItemUsableByHireling(int, int which) { return which == 2; }
static bool ItemMeetsOwnerClassRestrictions(int id, int cls, BOOL check) {
    return check && (id == 1 || (id == 3 && (cls == 0 || cls == 2 || cls == 5)));
}
static bool GameActiveGameCommonDataIsServer() { return true; }
static bool GameActiveGameCommonDataIsClient() { return false; }
struct Server { RNG& rng; };
struct Client { RNG& rngLocal; };
static Server SGameGlobalsGet() { return {draws}; }
static Client CGameGlobalsGet() { std::abort(); }
static void LootModifyBeforeSpawning(LootSpecifierArray&, const ActorCommonData&, int) {
    actor.order = 10 * actor.order + 1;
    ++state.modified;
}
static void FlippiesCreateOnActor(const ActorCommonData&, int, LootSpecifierArray& list,
                                  int, uint32 event, float, int, const LooteeInfo*, const void*, int, void*) {
    actor.order = 10 * actor.order + 2;
    ++state.spawned;
    state.event = event;
    for (int i = 0; i < list.count; ++i) {
        state.targets[i][0] = list[i].eTargetedPlayerClass;
        state.targets[i][1] = list[i].eTargetedHirelingClass;
    }
}
} // namespace drop
