// Tiny item catalog; the source checkout supplies the filters, weighting and roll.
using GBID = int32;
constexpr GBID GBID_NONE = -1;
constexpr int GB_ITEMS = 2;
struct SharedLooteeParams {
    int nLevel, nForcedILevel, fIsVendor, bDisableTormentCheck, bDisableTormentDrops, unk_50;
};
struct Item {
    GBID gbid;
    uint32 dwFlags;
    int nItemLevel, eMinAct;
    uint32 nSeasonRequiredToDrop;
};
struct ItemDefinition {
    int nItemLevel, nLegendaryDropWeight, nClassLegendaryDropWeight[7];
};
struct GameBalanceDefinition {};
struct GBHandle {
    int gbid;
    GBHandle(int table, int id) : gbid(id) { if (table != GB_ITEMS) std::abort(); }
};
struct ItemAppGlobals {
    int nItems;
    Item ptItems[8];
};
static ItemAppGlobals catalog;
static struct { ItemAppGlobals* ptItemAppGlobals; } sgtAppGlobals{&catalog};
static ItemDefinition definitions[8];
static ItemDefinition* GBLockR(GBHandle h, const GameBalanceDefinition*& table, BOOL) {
    table = nullptr;
    for (int i = 0; i < catalog.nItems; ++i)
        if (catalog.ptItems[i].gbid == h.gbid) return &definitions[i];
    std::abort();
}
static void GBUnlockR(const GameBalanceDefinition*&) {}

struct GameCommonData {
    struct { int nItemWeight, nItemIndex; } arItemWeights[ITEM_WEIGHT_ARRAY_MAX_SIZE];
};
static GameCommonData gcd;
static GameCommonData& SGameGetGameCommonData() { return gcd; }
struct Draws { RNG& rng; };
static Draws SGameGlobalsGet() { return {draws}; }
static int season;
static int GameGetCurrentSeason() { return season; }
static Act GameGetCurrentAct() { return 0; }
namespace OnlineService { static int GetServerContentFlags() { return 2; } }
static bool ItemHasLabel(int id, int label) { return id == label; }
static bool ACDIsInTieredLootRun(const ActorCommonData&) { return false; }
static bool sub_7100897970(int, const ActorCommonData*) { return true; }
namespace Console { namespace Online {
static bool GetGBIDBlacklistData(int, uint32*) { return false; }
}}
