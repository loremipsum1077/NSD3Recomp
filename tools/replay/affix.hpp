// Synthetic list and balance services only. source.py supplies selection,
// class weighting and both upgrade helpers inside this namespace.
#include "X/Common/ItemsSwig.h"
namespace AffixReplay {
using GBID = int32;
using AffixType = int32;
using AncientRank = int32;
using HirelingClass = int32;
using POS = int;
constexpr int GBID_NONE = -1, GB_AFFIXES = 8, IQL_LEGENDARY = 9;
struct GBHandle { GBID gbid; };
constexpr GBHandle cghgbNone{GBID_NONE};
struct GBHandleList {
    int count;
    POS GetHeadPosition() const { return count ? 1 : 0; }
    GBHandle GetNext(POS& pos) const {
        GBHandle h{pos};
        pos = pos == count ? 0 : pos + 1;
        return h;
    }
};
struct LootSpecifier {
    GBHandle hGBItem;
    int eIQL, eAncientRank, eTargetedPlayerClass, eTargetedHirelingClass;
};
struct AffixTableEntry {
    int nFrequencyWeight, nClassFrequencyWeight[7], nHirelingFrequencyWeight[4];
    int eAffixType, gbidLegendaryUprankAffix;
};
static AffixTableEntry entries[9];
static int size;
static std::string visits;
static bool GBIDExists(int id, int group) {
    if (group != GB_AFFIXES) std::abort();
    return id > 0 && id <= size;
}
struct ScopedItemAffixLockR {
    int id;
    explicit ScopedItemAffixLockR(int key) : id(key) {
        if (!GBIDExists(id, GB_AFFIXES)) std::abort();
        visits += " " + std::to_string(id);
    }
    const AffixTableEntry* operator->() const { return &entries[id]; }
    operator const AffixTableEntry*() const { return &entries[id]; }
};
static bool ItemIsLegendary(int) { std::abort(); } // short-circuited for legendary quality
struct Server { RNG& rng; };
static Server SGameGlobalsGet() { return {draws}; }

static GBID LootChooseAffixFromList(const LootSpecifier&, AffixType&, const GBHandleList&, int32);
static bool run() {
    LootSpecifier spec{};
    GBHandleList list{};
    std::string label;
    int limit, last;
    if (!(std::cin >> label >> limit >> last >> spec.eIQL >> spec.eAncientRank
          >> spec.eTargetedPlayerClass >> spec.eTargetedHirelingClass >> list.count >> size)
        || size < 0 || size > 8 || list.count < 0 || list.count > size
        || spec.eTargetedPlayerClass < -1 || spec.eTargetedPlayerClass > 6
        || spec.eTargetedHirelingClass < 0 || spec.eTargetedHirelingClass > 1
        || spec.eAncientRank < 0 || spec.eAncientRank > 2) return false;
    for (int i = 1; i <= size; ++i) {
        auto& row = entries[i];
        if (!(std::cin >> row.nFrequencyWeight >> row.nClassFrequencyWeight[0]
              >> row.nClassFrequencyWeight[6] >> row.nHirelingFrequencyWeight[1]
              >> row.eAffixType >> row.gbidLegendaryUprankAffix)) return false;
    }
    visits.clear();
    auto chosen = LootChooseAffixFromList(spec, last, list, limit);
    std::cout << chosen << " " << last << visits;
    return true;
}
}
