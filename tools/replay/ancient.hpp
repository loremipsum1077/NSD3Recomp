// Synthetic item properties, game rules and definition locks. The roll itself
// comes from Loot.cpp. IDs 0..3 mean mundane, eligible, forced, unequippable.
#include <algorithm>
#include "X/Common/ItemsSwig.h"

using ACDID = int;
constexpr int ACDID_INVALID = -1;
struct LootSpecifier {
    struct { int gbid; } hGBItem;
    int nLegendaryItemLevel;
    struct {
        int nLevel, nTieredLootRunLevel, nAncientChanceHandicapLevelOverride;
        int fIsCrafter, bForceCrafterAncientLegendaryChance;
        int bDisableAncientDrops, bDisablePrimalAncientDrops;
    } tLooteeParams;
    int eAncientRank = ANCIENT_RANK_NONE, fAccountBound = FALSE;
};

static int handicap, seasonal, players, failed;
static bool ItemIsLegendary(int id) { return id != 0; }
static bool sub_710050e910(int id) { return id == 2; }
static bool ItemIsEquippableByPlayerOrHireling(int id) { return id != 3; }
static int GameGetHandicapLevel() { return handicap; }
static int GameIsSeasonal() { return seasonal; }
static int GameCommonGameFlagIsSet(const char* key) {
    if (std::strcmp(key, "LootRunTieredRiftFailed")) std::abort();
    return failed;
}
namespace NephalemRiftManager { static int RiftPlayerCount() { return players; } }
namespace Math {
static int Min(int a, int b) { return std::min(a, b); }
static int Max(int a, int b) { return std::max(a, b); }
}

struct ServerFixture {
    float arAncientLegendaryChance[16]{};
    float flCrafterAncientLegendaryChance = 1;
    float flPrimalAncientLegendaryChance = 0.5f;
    int nMinimumAchievedRiftLevelToRollPrimalAncients = 3;
    ServerFixture() {
        arAncientLegendaryChance[1] = 0.5f;
        arAncientLegendaryChance[15] = 1;
    }
};
struct ScopedGlobalDefinitionLockR {
    ServerFixture server;
    ServerFixture* ptServerData = &server;
    const auto* operator->() const { return this; }
};
struct TieredLootRunLevel {
    struct { float flAncientLegendaryChance; } tLootRunValues;
};
struct ScopedGameBalanceDefinitionLockR {
    struct {
        struct { int ElementCount(size_t) const { return 4; } } serTieredLootRunLevels;
        TieredLootRunLevel ptTieredLootRunLevels[4] = {{{1}}, {{0.5f}}, {{0}}, {{1}}};
    } tTieredLootRunLevelTable;
    explicit ScopedGameBalanceDefinitionLockR(int id) {
        if (id != GLOBALSNO_GB_TIERED_LOOT_RUN_LEVELS) std::abort();
    }
    const auto* operator->() const { return this; }
};
