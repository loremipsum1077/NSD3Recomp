// AI teammates, first version (D3_AI_TEAMMATES=1, only when every hero is on this machine): every local hero but player
// one plays by itself. With D3_AI_TEAMMATES=2 player one does too, and leads by exploring. It presses a controller of its own (d3_ai_pad), so the game's rules for
// walking, aiming, cooldowns and resources all still apply. Needs D3_EXTRA_PADS to join with.
//
// What each one does, best first: drink a potion when hurt, come back when too far from player
// one (one screen holds everybody), help a fallen hero up, fight what is near the party,
// stay beside player one. Ranged classes keep their distance.
extern "C" void d3_ai_pad(int player, int x, int y, int button);

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include "X/Common/Definitions/ActDefinition.h"
namespace AITeammates {

struct Mind {
    ACDID target = ACDID_INVALID;
    int64_t cast[6] = {}, potion = 0, until = 0, log = 0, dress = 0, fell = 0;
    int deaths = 0;
    int held = -1;
    float health = 1;
};

// How each skill of the builds is meant to be used. A skill that isn't here is a plain attack.
enum Use {
    kMain,    // the attack that fills in, and builds the resource
    kSpend,   // an attack that needs `cost` resource
    kSpin,    // held down while walking through the enemies
    kPack,    // worth its cooldown on three or more enemies, or an elite
    kBuff,    // whenever there is a fight
    kAlways,  // kept up between fights too
    kGuard,   // when hurt, crowded, or facing an elite
    kEscape,  // gets away from danger
};
struct Rule { const char *power; Use use; int every; float cost, range; };
static const Rule kRules[] = {
    {"Barbarian_Whirlwind", kSpin, 0, 10, 30},          {"Barbarian_Rend", kSpend, 2500, 20, 12},
    {"Barbarian_GroundStomp", kPack, 4000, 0, 14},      {"Barbarian_FuriousCharge", kPack, 4000, 0, 30},
    {"Barbarian_WrathOfTheBerserker", kBuff, 2000, 0, 40}, {"Barbarian_BattleRage", kAlways, 60000, 20, 99},
    {"Barbarian_IgnorePain", kGuard, 4000, 0, 40},      {"X1_Barbarian_WarCry_v2", kAlways, 20000, 0, 99},
    {"X1_Crusader_FistOfTheHeavens", kSpend, 400, 30, 40}, {"X1_Crusader_SteedCharge", kBuff, 2000, 0, 40},
    {"X1_Crusader_IronSkin", kGuard, 3000, 0, 40},      {"X1_Crusader_AkaratsChampion", kBuff, 2000, 0, 40},
    {"X1_Crusader_LawsOfHope", kBuff, 5000, 0, 40},     {"X1_Crusader_Condemn", kPack, 1000, 40, 12},
    {"X1_Crusader_Provoke", kPack, 4000, 0, 14},
    {"DemonHunter_Multishot", kSpend, 300, 25, 45},     {"X1_DemonHunter_EvasiveFire", kMain, 0, 0, 40},
    {"DemonHunter_Preparation", kBuff, 20000, 0, 45},   {"X1_DemonHunter_Vengeance", kBuff, 2000, 0, 45},
    {"DemonHunter_Vault", kEscape, 1500, 8, 99},        {"X1_DemonHunter_Companion", kPack, 5000, 0, 45},
    {"X1_Monk_MysticAlly_v2", kPack, 3000, 0, 30},      {"Monk_CycloneStrike", kPack, 2500, 50, 20},
    {"Monk_WayOfTheHundredFists", kMain, 0, 0, 9},      {"X1_Monk_DashingStrike", kEscape, 2500, 0, 99},
    {"X1_Monk_Epiphany", kBuff, 2000, 0, 30},           {"Monk_Serenity", kGuard, 3000, 0, 20},
    {"P6_Necro_SkeleBomb", kPack, 2000, 0, 45},         {"P6_Necro_CommandSkeletons", kBuff, 3000, 50, 45},
    {"P6_Necro_Revive", kBuff, 1500, 0, 45},            {"P6_Necro_SiphonBlood", kMain, 0, 0, 38},
    {"P6_Necro_Decrepify", kPack, 6000, 10, 45},        {"P6_Necro_BloodRush", kEscape, 2000, 0, 99},
    {"P6_Necro_BoneArmor", kGuard, 4000, 0, 14},        {"P6_Necro_LandOfTheDead", kPack, 2000, 0, 45},
    {"Witchdoctor_PoisonDart", kMain, 0, 0, 38},        {"Witchdoctor_FetishArmy", kBuff, 2000, 0, 45},
    {"Witchdoctor_Piranhas", kPack, 2000, 60, 38},      {"Witchdoctor_SpiritWalk", kGuard, 3000, 0, 40},
    {"Witchdoctor_SoulHarvest", kPack, 5000, 12, 16},   {"Witchdoctor_Horrify", kAlways, 8000, 20, 99},
    {"Witchdoctor_SummonZombieDog", kBuff, 5000, 0, 45}, {"Witchdoctor_Gargantuan", kBuff, 5000, 0, 45},
    {"Wizard_Hydra", kPack, 5000, 15, 38},              {"Wizard_Blizzard", kPack, 5000, 40, 38},
    {"Wizard_SpectralBlade", kMain, 0, 0, 13},          {"Wizard_StormArmor", kAlways, 100000, 25, 99},
    {"x1_Wizard_blackHole", kPack, 3000, 20, 38},       {"Wizard_Teleport", kEscape, 2000, 15, 99},
};

static const Rule &RuleOf(SNO power)
{
    static const Rule plain = {"", kSpend, 4000, 40, 34};
    static std::unordered_map<int, const Rule *> known;
    auto found = known.find((int)power);
    if (found != known.end()) return *found->second;
    const Rule *rule = &plain;
    for (const auto &r : kRules)
        if (SNOFileLookupGUID(POWER_SNO, r.power) == power) rule = &r;
    return *(known[(int)power] = rule);
}

// Ground and things in the air that hurt: how far to stay from the middle of it, 0 if harmless.
static float HazardRadius(SNO actor)
{
    static const struct { const char *part; float radius; } kinds[] = {
        {"desecrator_damage", 9},    {"plagued_endcloud", 13},  {"iceclusters", 17},        {"molten_deathstart", 14},
        {"molten_deathexpl", 14},    {"molten_trail", 5},       {"petsweep", 14},           {"thunderstorm_impact", 17},
        {"teleportmine", 6},         {"frozenpulse", 15},       {"orbiter_projectile", 5},  {"orbiter_focalpoint", 5},
        {"corpsebomber_projectile", 6}, {"corpsebomber_slime", 6}, {"firenova", 8},         {"firering", 10},
        {"lr_boss_morluspellcaster", 9}, {"firestorm", 9},
    };
    static std::unordered_map<int, float> known;
    auto found = known.find((int)actor);
    if (found != known.end()) return found->second;
    std::string name = SNOToString(ACTOR_SNO, actor).str();
    for (char &c : name) c = (char)tolower((unsigned char)c);
    float radius = 0;
    for (const auto &k : kinds)
        if (name.find(k.part) != std::string::npos) radius = fmaxf(radius, k.radius);
    return known[(int)actor] = radius;
}

struct Hazard { float x, y, radius; };

// How deep a spot is in dangerous ground.
static float Danger(const std::vector<Hazard> &hazards, float x, float y)
{
    float sum = 0;
    for (const auto &h : hazards) sum += fmaxf(0, h.radius + 2 - hypotf(h.x - x, h.y - y));
    return sum;
}

static bool Ranged(PlayerClass c)
{
    return c == PLAYER_CLASS_DEMONHUNTER || c == PLAYER_CLASS_WIZARD || c == PLAYER_CLASS_WITCHDOCTOR || c == PLAYER_CLASS_NECROMANCER;
}

static float Resource(const ActorCommonData *hero, PlayerClass c)
{
    static const int kind[] = {RESOURCE_TYPE_HATRED, RESOURCE_TYPE_FURY, RESOURCE_TYPE_ARCANUM, RESOURCE_TYPE_MANA,
                               RESOURCE_TYPE_SPIRIT, RESOURCE_TYPE_FAITH, RESOURCE_TYPE_ESSENCE};
    return c >= 0 && c < 7 ? hero->AttributesGetFloat(MakeAttribKey(ATTRIBUTE_RESOURCE_CUR, kind[c])) : 0;
}

static float Health(const ActorCommonData *a)
{
    const float most = a->AttributesGetFloat(FastAttribKey(ATTRIBUTE_HITPOINTS_MAX_TOTAL));
    return most > 0 ? a->AttributesGetFloat(FastAttribKey(ATTRIBUTE_HITPOINTS_CUR)) / most : 1;
}

// Wear what the game's own comparison calls better, and fill empty skill slots. Both go to the
// server as the requests the menus send. One change at a time.
static void Dress(Player *player, ActorCommonData *hero)
{
    static std::vector<ACDID> refused;  // asked for once; the server says no inside a greater rift
    ActorCommonData *best = nullptr;
    float most = .02f;
    ACDIterator it;
    while (ActorCommonDataIterate(it))
    {
        auto *a = it.ptElement;
        if (!a || !a->IsItem() || a->IsInWorld() || a->GetInventoryLocation().idACDContainer != hero->id ||
            a->GetInventoryLocation().eSlot != SLOT_PLAYER_BACKPACK || !ItemIsEquippable(*a)) continue;
        if (std::find(refused.begin(), refused.end(), a->id) != refused.end()) continue;
        if (ItemIsUnidentified(*a)) { CACDInventoryRequestUse(*a, ACDID_INVALID, TRUE, player); return; }
        int32 slots = 0;
        InventorySlotType where[4] = {-1, -1, -1, -1};
        ACDInventoryWhereCanThisGo(*hero, a->hGB.gbid, slots, where);
        if (where[0] == -1 || !UIInventory::Console::ItemCanBeWornByThisPlayer(*hero, *a) || !ItemOwnerMeetsRequirements(*a, *hero, nullptr)) continue;
        float tough = 0, damage = 0, heal = 0;
        UIInventory::GetComparisonValues(hero, a->id, FALSE, FALSE, tough, damage, heal);
        // Damage counts for more, but not at the price of much toughness.
        const float gain = damage + .6f * tough + .1f * heal;
        if (tough > -.15f && gain > most) { most = gain; best = a; }
    }
    if (best)
    {
        int32 slots = 0;
        InventorySlotType where[4] = {-1, -1, -1, -1};
        ACDInventoryWhereCanThisGo(*hero, best->hGB.gbid, slots, where);
        refused.push_back(best->id);
        fprintf(stderr, "ai: P%d wears %s, +%.2f\n", player->nControllerIndex + 1, SNOToString(ACTOR_SNO, best->GetActorSNO()).str(), most);
        UIInventory::QuickMoveToEmptySlot(*hero, *best, slots, where, FALSE, player);
        return;
    }
    // A starter build, for a hero with nothing in a slot. Never over the player's own choice.
    static const char *const kStart[7][6] = {
        {"X1_DemonHunter_EvasiveFire", "DemonHunter_Multishot", "DemonHunter_Vault", "X1_DemonHunter_Companion", "DemonHunter_Preparation", "X1_DemonHunter_Vengeance"},
        {"Barbarian_Rend", "Barbarian_Whirlwind", "Barbarian_GroundStomp", "Barbarian_IgnorePain", "Barbarian_BattleRage", "Barbarian_WrathOfTheBerserker"},
        {"Wizard_SpectralBlade", "Wizard_Hydra", "Wizard_StormArmor", "Wizard_Blizzard", "x1_Wizard_blackHole", "Wizard_Teleport"},
        {"Witchdoctor_PoisonDart", "Witchdoctor_Piranhas", "Witchdoctor_SoulHarvest", "Witchdoctor_SpiritWalk", "Witchdoctor_Horrify", "Witchdoctor_FetishArmy"},
        {"Monk_WayOfTheHundredFists", "Monk_CycloneStrike", "X1_Monk_MysticAlly_v2", "X1_Monk_DashingStrike", "Monk_Serenity", "X1_Monk_Epiphany"},
        {"X1_Crusader_Provoke", "X1_Crusader_FistOfTheHeavens", "X1_Crusader_SteedCharge", "X1_Crusader_IronSkin", "X1_Crusader_LawsOfHope", "X1_Crusader_AkaratsChampion"},
        {"P6_Necro_SiphonBlood", "P6_Necro_SkeleBomb", "P6_Necro_CommandSkeletons", "P6_Necro_Revive", "P6_Necro_BoneArmor", "P6_Necro_BloodRush"},
    };
    const int kind = player->ePlayerClassPortrait;
    for (int i = 0; kind >= 0 && kind < 7 && i < PlayerGetNumAvailableSkillSlots(*hero) && i < 6; ++i)
        if (player->tHeroStateData.tSavedData.tActiveSkills[i].snoSkill == SNO_NONE && kStart[kind][i])
        {
            char name[64];
            snprintf(name, sizeof name, "%s", kStart[kind][i]);
            CampaignGear::Skill(player, hero, i, name);
            return;
        }
}

// The way to the next rift floor, or the next level: the nearest portal to a floor the party has
// not been on, or, back on an earlier floor, to the one that came after it. A portal that doesn't
// say where it goes counts unless it is the one the party came through (near where it first arrived).
static ActorCommonData *Onward(ActorCommonData *hero)
{
    struct Floor { SWorldID world; SNO sno; Vector3D arrived; };
    static std::vector<Floor> floors;  // in the order they were reached
    const auto here = hero->GetPlace();
    if (ACDIsInTown(*hero)) floors.clear();
    size_t now = 0;
    while (now < floors.size() && floors[now].world != here.idSWorld) ++now;
    if (now == floors.size())
    {
        floors.push_back({here.idSWorld, WorldCommonGetWorldSNO(here.idSWorld), here.wp});
        fprintf(stderr, "ai: floor %d is %s\n", (int)floors.size(), SNOToString(WORLD_SNO, floors.back().sno).str());
    }
    ActorCommonData *best = nullptr;
    float near = 1e9f;
    ACDIterator it;
    while (ActorCommonDataIterate(it))
    {
        auto *a = it.ptElement;
        if (!a || !a->IsInWorld() || a->IsHidden() || !a->IsGizmo() || a->GetGizmoType() != ACTORGIZMO_PORTAL) continue;
        const auto at = a->GetPlace();
        if (at.idSWorld != here.idSWorld) continue;
        if (a->ptResolvedDest && a->ptResolvedDest->snoWorld != SNO_NONE)
        {
            size_t to = 0;
            while (to < floors.size() && floors[to].sno != a->ptResolvedDest->snoWorld) ++to;
            if (to <= now) continue;
        }
        else if (hypotf(at.wp.x - floors[now].arrived.x, at.wp.y - floors[now].arrived.y) < 30) continue;
        const float d = hypotf(at.wp.x - here.wp.x, at.wp.y - here.wp.y);
        if (d < near) { near = d; best = a; }
    }
    static ACDID told = ACDID_INVALID;
    if (best && best->id != told)
    {
        told = best->id;
        fprintf(stderr, "ai: portal on floor %d leads to %s\n", (int)now + 1,
                best->ptResolvedDest ? SNOToString(WORLD_SNO, best->ptResolvedDest->snoWorld).str() : "somewhere unknown");
    }
    return best;
}

// A shut door, gate or lever close by, which the floor plan knows nothing about. One that doesn't
// open in six seconds of trying is left alone for a minute.
static ActorCommonData *ShutDoor(ActorCommonData *hero, int64_t tick)
{
    struct Try { int64_t spent, last; };
    static std::unordered_map<uint32, Try> tries;
    const auto here = hero->GetPlace();
    ActorCommonData *best = nullptr;
    float near = 15;
    ACDIterator it;
    while (ActorCommonDataIterate(it))
    {
        auto *a = it.ptElement;
        if (!a || !a->IsInWorld() || a->IsHidden() || !a->IsGizmo()) continue;
        const auto kind = a->GetGizmoType();
        if (kind != ACTORGIZMO_DOOR && kind != ACTORGIZMO_GATE && kind != ACTORGIZMO_SWITCH && kind != ACTORGIZMO_BREAKABLEDOOR) continue;
        const auto at = a->GetPlace();
        const float d = hypotf(at.wp.x - here.wp.x, at.wp.y - here.wp.y);
        if (at.idSWorld != here.idSWorld || fabsf(at.wp.z - here.wp.z) > 8 || d >= near || !a->IsOperatableGizmo(hero->id, FALSE)) continue;
        const auto &t = tries[(uint32)a->id];
        if (t.spent > 6000 && tick - t.last < 60000) continue;
        near = d;
        best = a;
    }
    if (best)
    {
        auto &t = tries[(uint32)best->id];
        if (tick - t.last > 60000) t.spent = 0;
        if (!t.spent) fprintf(stderr, "ai: opening %s\n", SNOToString(ACTOR_SNO, best->GetActorSNO()).str());
        t.spent += 50;
        t.last = tick;
    }
    return best;
}

static void Think(Player *player, ActorCommonData *hero, ActorCommonData *leader, Mind &mind, int64_t tick, float apart)
{
    static const int pads[] = {0,1,3,2,6,7,8,9,13,15,12,14,10,11,4,5};
    const auto here = hero->GetPlace(), lead = leader->GetPlace();
    const auto p = here.wp;
    const PlayerClass kind = player->ePlayerClassPortrait;
    const float reach = kind == PLAYER_CLASS_WIZARD ? 12 : Ranged(kind) ? 32 : 7;
    const float far = hypotf(lead.wp.x - p.x, lead.wp.y - p.y);
    int button = -1;
    float dx = 0, dy = 0;
    const char *doing = "wait";
    const bool town = ACDIsInTown(*hero);
    ActorCommonData *const onward = hero == leader ? Onward(hero) : nullptr;  // always, so it sees where each floor begins

    if (tick > mind.dress) { mind.dress = tick + 1500; Dress(player, hero); }

    // The most useful enemy: near this hero, near the party, elites and the weakened first.
    ActorCommonData *foe = nullptr, *fallen = nullptr;
    float best = 1e9f;
    int close = 0;
    std::vector<Hazard> hazards;
    std::vector<Vector3D> crowd;
    const float health = Health(hero);
    const bool hurt = health < mind.health - .08f;  // what hit it? see the log below
    mind.health = health;
    std::string nearby;
    float awayX = 0, awayY = 0;  // from the enemies close by
    ACDIterator it;
    while (ActorCommonDataIterate(it))
    {
        auto *a = it.ptElement;
        if (!a || a == hero || !a->IsInWorld() || a->IsHidden()) continue;
        const auto at = a->GetPlace();
        if (at.idSWorld != here.idSWorld || fabsf(at.wp.z - p.z) > 9) continue;
        const float d = hypotf(at.wp.x - p.x, at.wp.y - p.y), party = hypotf(at.wp.x - lead.wp.x, at.wp.y - lead.wp.y);
        if (PlayerGetByACD(a->id)) { if (!a->IsAlive() && d < 45) fallen = a; continue; }
        if (!a->IsMonster() && !a->IsItem())
        {
            const float radius = HazardRadius(a->GetActorSNO());
            if (radius > 0 && d < 60) hazards.push_back({at.wp.x, at.wp.y, radius});
            else if (hurt && d < 14 && !a->IsGizmo()) nearby += std::string(" ") + SNOToString(ACTOR_SNO, a->GetActorSNO()).str();
            continue;
        }
        if (!a->IsMonster() || !a->IsAlive() || !a->IsTargetable() || !ACDIsHostile(*hero, *a, FALSE)) continue;
        if (d < 12) { ++close; awayX += (p.x - at.wp.x) / fmaxf(1, d); awayY += (p.y - at.wp.y) / fmaxf(1, d); }
        if (party > 42) continue;
        crowd.push_back(at.wp);
        const float score = d + .4f * party + 12 * Health(a) - (a->IsElite() ? 18 : 0) - (a->id == mind.target ? 8 : 0);
        if (score < best) { best = score; foe = a; }
    }
    mind.target = foe ? foe->id : ACDID_INVALID;
    if (!nearby.empty()) fprintf(stderr, "ai: P%d hurt to %.2f near%s\n", player->nControllerIndex + 1, health, nearby.c_str());
    int pack = 0;
    if (foe)
        for (const auto &c : crowd) pack += hypotf(c.x - foe->GetPlace().wp.x, c.y - foe->GetPlace().wp.y) < 18;

    // The skill to press now: the most urgent one that is ready, worth it and in range.
    auto choose = [&](bool escape) {
        const auto &skills = player->tHeroStateData.tSavedData.tActiveSkills;
        static const int urgent[] = {1, 3, 2, 4, 5, 7, 6, 8};  // by Use
        const float reachFoe = foe ? hypotf(foe->GetPlace().wp.x - p.x, foe->GetPlace().wp.y - p.y) : 1e9f;
        const bool elite = foe && foe->IsElite();
        int pick = -1, top = 0;
        for (int i = 0; i < 6 && i < PlayerGetNumAvailableSkillSlots(*hero); ++i)
        {
            if (skills[i].snoSkill == SNO_NONE) continue;
            static const Rule basic = {"", kMain, 0, 0, 34};
            const Rule &known = RuleOf(skills[i].snoSkill), &r = i == 0 && !*known.power ? basic : known;
            if ((r.use == kEscape) != escape || urgent[r.use] <= top) continue;
            const uint32 ends = hero->AttributesGetInt(MakeAttribKey(ATTRIBUTE_POWER_COOLDOWN, skills[i].snoSkill));
            if (ends != (uint32)-1 && CGameGetPredictedServerTime() < ends) continue;
            if (mind.cast[i] && tick - mind.cast[i] < r.every) continue;
            // A demon hunter's vault costs discipline, its second resource.
            if (r.cost > 0 && !(kind == PLAYER_CLASS_DEMONHUNTER && r.use == kEscape) && Resource(hero, kind) < r.cost) continue;
            if (r.use != kAlways && r.use != kEscape && reachFoe > r.range) continue;
            if (r.use == kPack && pack < 3 && !elite) continue;
            if (r.use == kGuard && health > .6f && close < 3 && !(elite && reachFoe < 20)) continue;
            pick = i;
            top = urgent[r.use];
        }
        return pick;
    };
    auto press = [&](int slot) {
        if (slot < 0) return false;
        const unsigned b = (unsigned)Controller::GetButtonFromSlot(slot, player);
        if (b >= 16) return false;
        button = pads[b];
        mind.cast[slot] = tick;
        return true;
    };
    const float danger = Danger(hazards, p.x, p.y);
    // The sturdy ones stay in and fight until it costs them something.
    const bool sturdy = !Ranged(kind) && health > .7f;

    auto toward = [&](const WorldPlace &at, float stop) {
        dx = at.wp.x - p.x; dy = at.wp.y - p.y;
        const float len = hypotf(dx, dy);
        if (len <= stop) return false;
        float tx = dx * fminf(1, 32 / len), ty = dy * fminf(1, 32 / len);
        if (len > 7 && CampaignLeg(player, here, tx, ty)) { dx = tx; dy = ty; }
        return true;
    };

    if (far > 36) { doing = "catch up"; toward(lead, 3); if (far > 45) press(choose(true)); }
    else if (danger > 0 && !sturdy)
    {
        // The nearest spot out of it that can be walked to, and not away from the party.
        doing = "dodge";
        float least = 1e9f, bx = 0, by = 0;
        for (int i = 0; i < 16; ++i)
            for (float r : {7.f, 13.f, 20.f})
            {
                const float ax = cosf(i * .3927f) * r, ay = sinf(i * .3927f) * r;
                float foes = 0;
                for (const auto &c : crowd) foes += hypotf(c.x - p.x - ax, c.y - p.y - ay) < 9;
                const float cost = 10 * Danger(hazards, p.x + ax, p.y + ay) + 2 * Danger(hazards, p.x + ax / 2, p.y + ay / 2) + r +
                                   3 * foes + .3f * hypotf(lead.wp.x - p.x - ax, lead.wp.y - p.y - ay);
                float tx = ax, ty = ay;
                if (cost < least && CampaignLeg(player, here, tx, ty)) { least = cost; bx = tx; by = ty; }
            }
        dx = bx; dy = by;
        if (danger > 6 || health < .5f) press(choose(true));
    }
    else if (Health(hero) < .3f && close > 1 && tick % 3000 < 1800)
    {
        doing = "back off";
        const float len = fmaxf(.1f, hypotf(awayX, awayY));
        dx = awayX * 14 / len; dy = awayY * 14 / len;
        CampaignLeg(player, here, dx, dy);
        if (!press(choose(true))) press(choose(false));
    }
    else if (fallen && close < 3 && health > .5f && Danger(hazards, fallen->GetPlace().wp.x, fallen->GetPlace().wp.y) == 0)
    {
        doing = "help up";
        if (!toward(fallen->GetPlace(), 5)) { dx = dy = 0; button = 0; }
    }
    else if (foe)
    {
        const auto at = foe->GetPlace();
        doing = foe->IsElite() ? "fight elite" : "fight";
        const int pick = choose(false);
        const bool spin = pick >= 0 && RuleOf(player->tHeroStateData.tSavedData.tActiveSkills[pick].snoSkill).use == kSpin;
        const bool walking = toward(at, reach);
        if (spin)
        {
            // Through the enemy and out the other side, weaving, with the button held.
            doing = "spin";
            const float len = fmaxf(.1f, hypotf(dx, dy)), side = tick % 1800 < 900 ? 5.f : -5.f;
            const float tx = dx + dx / len * 8 - dy / len * side, ty = dy + dy / len * 8 + dx / len * side;
            dx = tx; dy = ty;
            press(pick);
        }
        else
        {
            press(pick);
            // Never walk into dangerous ground after it.
            const float len = fmaxf(.1f, hypotf(dx, dy));
            if (walking && !sturdy && Danger(hazards, p.x + dx / len * 6, p.y + dy / len * 6) > 0)
            {
                doing = "hold off";
                if (button < 0) dx = dy = 0;
            }
            if (!walking)
            {
                // Face it. A ranged hero that is being crowded steps back between casts.
                if (Ranged(kind) && kind != PLAYER_CLASS_WIZARD && close > 1 && tick % 1600 < 500) { dx = -dx; dy = -dy; button = -1; doing = "step back"; }
                else if (len > .1f) { dx /= len; dy /= len; }
            }
        }
    }
    else if (far > 11) { doing = "follow"; toward(lead, 3); }
    else if (hero == leader && !town)
    {
        // Wait for the others, then go on to the nearest floor nobody has seen.
        static CampaignNav::Plan plan;
        ActorCommonData *door = apart < 26 ? onward : nullptr;
        if (door)
        {
            const auto at = door->GetPlace().wp;
            doing = "to the portal";
            if (hypotf(at.x - p.x, at.y - p.y) < 8) { dx = at.x - p.x; dy = at.y - p.y; button = tick % 1000 < 130 ? 0 : -1; }
            else if (!plan.Steer(tick, here.idSWorld, {p.x, p.y}, 1, {at.x, at.y}, at.z, dx, dy)) door = nullptr;
        }
        ActorCommonData *shut = !door && apart < 26 ? ShutDoor(hero, tick) : nullptr;
        if (shut)
        {
            const auto at = shut->GetPlace().wp;
            doing = "open door";
            dx = at.x - p.x; dy = at.y - p.y;
            if (hypotf(dx, dy) < 9) button = tick % 700 < 130 ? 0 : -1;
        }
        else if (!door && apart < 26 && plan.Steer(tick, here.idSWorld, {p.x, p.y}, 2, {0, 0}, NAN, dx, dy)) doing = "explore";
    }

    if (button < 0 && !foe && !town)
    {
        const int pick = choose(false);
        if (pick >= 0 && RuleOf(player->tHeroStateData.tSavedData.tActiveSkills[pick].snoSkill).use == kAlways) press(pick);
    }
    if (hero == leader && UIConversation::IsUIBlockingConversationPlaying())
    {
        doing = "talk";
        dx = dy = 0;
        button = tick % 900 < 130 ? 0 : -1;
    }
    // A press lasts a few frames.
    if (tick < mind.until) button = mind.held;
    else if (button >= 0) { mind.held = button; mind.until = tick + 130; }
    const unsigned potion = (unsigned)Controller::GetPotionButton(player);
    if (Health(hero) < .5f && !town && potion < 16 && tick - mind.potion > 1500)
    {
        button = pads[potion];
        if (tick - mind.potion > 1700) mind.potion = tick;
        doing = "potion";
    }
    Vector2D from, to;
    int x = 0, y = 0;
    const float len = hypotf(dx, dy);
    if (len > .01f && WorldPointToScreenPoint(p, from, -1) &&
        WorldPointToScreenPoint(Vector3D(p.x + dx * 10 / len, p.y + dy * 10 / len, p.z), to, -1))
    {
        const float sx = to.x - from.x, sy = from.y - to.y, scale = 30000.f / fmaxf(1.f, hypotf(sx, sy));
        x = int(sx * scale); y = int(sy * scale);
    }
    if (hero == leader) d3_campaign_qa_pad(x, y, button, 1);
    else d3_ai_pad(player->nControllerIndex, x, y, button);
    if (tick > mind.log)
    {
        mind.log = tick + 1000;
        fprintf(stderr, "ai: P%d class %d hp %.2f far %.0f %s %s button %d\n", player->nControllerIndex + 1, (int)kind, Health(hero), far, doing,
                foe ? SNOToString(ACTOR_SNO, foe->GetActorSNO()).str() : "-", button);
    }
}

// A fallen hero gives the others ten seconds to help it up, then gets up by itself: at its body
// when the game allows that and the fight there is over, else at the checkpoint.
static void Fallen(Player *player, Mind &mind, int64_t tick, bool helpers, bool leads)
{
    if (!mind.fell || tick - mind.fell > 120000) { mind.fell = tick; ++mind.deaths; fprintf(stderr, "ai: P%d died, %d times\n", player->nControllerIndex + 1, mind.deaths); }
    const int c = player->nControllerIndex;
    int button = -1;
    if (tick - mind.fell > (helpers ? 10000 : 2500) && UIMultiplayerDeathMenu::Console::IsActiveForController(c) &&
        !UIMultiplayerDeathMenu::Console::PlayerHasResTimer(c))
        button = tick % 1200 < 130 ? 2 : tick % 1200 > 600 && tick % 1200 < 730 && helpers ? 3 : -1;
    if (leads) d3_campaign_qa_pad(0, 0, button, 1);
    else d3_ai_pad(c, 0, 0, button);
}

static void Tick()
{
    static const char *on = getenv("D3_AI_TEAMMATES");
    if (!on || (*on != '1' && *on != '2')) return;
    static int64_t next;
    const int64_t tick = nnosGetSystemTick() / 1000000;
    if (tick < next) return;
    next = tick + 50;
    static int64_t told;
    if (tick > told)
    {
        told = tick + 5000;
        const auto &g = GameGetActiveGameCommonData().tGameSyncedData;
        fprintf(stderr, "ai: rift level %d guardian here %d dead %d failed %d\n", g.nOpenLootRunLevel, (int)g.bLootRunBossActive,
                (int)g.bLootRunBossDead, (int)g.bTieredLootRunFailed);
        fprintf(stderr, "ai: loading %d party %d network %d screen %d hero %d\n", (int)CGameLoadingScreenIsEnabled(),
                (int)Console::Online::PartyGetOnlineState(), (int)Console::Online::GetNetworkMode(),
                (int)Console::Screens::IsScreenSetOpen(), LocalPlayerGet() != nullptr);
    }
    static int64_t opened;
    const bool screen = Console::Screens::IsScreenSetOpen();
    if (!screen) opened = 0;
    else if (!opened) opened = tick;
    else if (*on == '2' && tick - opened > 1500 && LocalPlayerGet())
    {
        fprintf(stderr, "ai: closed a menu that was open\n");
        Console::Screens::CloseScreenSet(TRUE, FALSE);
        opened = 0;
    }
    if (CGameLoadingScreenIsEnabled() || screen) return;
    // Never with anybody from another machine in the game.
    for (Player *player = PlayerGetFirstInGame(); player; player = PlayerGetNextInGame(player))
        if (!PlayerIsLocal(player)) return;
    Player *first = LocalPlayerGet();
    ActorCommonData *leader = first ? ACDTryToGet(first->idPlayerACD) : nullptr;
    if (!leader || !leader->IsInWorld()) return;
    static Mind minds[4];
    // For tests: wait, still dressing, while this file is there.
    static const std::string hold = std::string(getenv("D3_CAMPAIGN_QA") ? getenv("D3_CAMPAIGN_QA") : "") + "/hold";
    const bool wait = access(hold.c_str(), F_OK) == 0;
    int standing = 0;
    for (Player *player = PlayerGetFirstInGame(); player; player = PlayerGetNextInGame(player))
    {
        auto *hero = ACDTryToGet(player->idPlayerACD);
        standing += hero && hero->IsAlive();
    }
    float apart = 0;  // how far the farthest of the others is from player one
    for (int pass = 0; pass < 2; ++pass)
        for (Player *player = PlayerGetFirstInGame(); player; player = PlayerGetNextInGame(player))
        {
            if (!PlayerIsLocal(player) || player->nControllerIndex < 0 || player->nControllerIndex > 3) continue;
            if ((player == first) != (pass == 1) || (player == first && *on != '2')) continue;
            auto *hero = ACDTryToGet(player->idPlayerACD);
            if (hero && !hero->IsAlive()) Fallen(player, minds[player->nControllerIndex], tick, standing > 0, player == first);
            if (!hero || !hero->IsInWorld() || !hero->IsAlive()) continue;
            minds[player->nControllerIndex].fell = 0;
            if (wait)
            {
                if (tick > minds[player->nControllerIndex].dress) { minds[player->nControllerIndex].dress = tick + 700; Dress(player, hero); }
                continue;
            }
            if (hero->GetPlace().idSWorld != leader->GetPlace().idSWorld) continue;
            const auto a = hero->GetPlace().wp, b = leader->GetPlace().wp;
            apart = fmaxf(apart, hypotf(a.x - b.x, a.y - b.y));
            Think(player, hero, leader, minds[player->nControllerIndex], tick, apart);
        }
}

}  // namespace AITeammates
