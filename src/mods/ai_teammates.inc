// AI teammates, first version (D3_AI_TEAMMATES=1, only when every hero is on this machine): every local hero but player
// one plays by itself. With D3_AI_TEAMMATES=2 player one does too, and leads by exploring. It presses a controller of its own (d3_ai_pad), so the game's rules for
// walking, aiming, cooldowns and resources all still apply. Needs D3_EXTRA_PADS to join with.
//
// What each one does, best first: drink a potion when hurt, come back when too far from player
// one (one screen holds everybody), help a fallen hero up, fight what is near the party,
// stay beside player one. Ranged classes keep their distance.
extern "C" void d3_ai_pad(int player, int x, int y, int button);

#include <algorithm>
namespace AITeammates {

struct Mind {
    ACDID target = ACDID_INVALID;
    int64_t cast[6] = {}, potion = 0, until = 0, log = 0, dress = 0, fell = 0;
    int deaths = 0;
    int held = -1;
};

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
        {}, 
        {"Barbarian_Cleave", "Barbarian_Rend", "Barbarian_GroundStomp", "Barbarian_Overpower", "Barbarian_WarCry", "Barbarian_BattleRage"},
        {}, 
        {"Witchdoctor_PoisonDart", "Witchdoctor_ZombieCharger", "Witchdoctor_SummonZombieDog", "Witchdoctor_Gargantuan", "Witchdoctor_SoulHarvest", "Witchdoctor_BigBadVoodoo"},
        {}, {},
        {"P6_Necro_BoneSpikes", "P6_Necro_RaiseDead", "P6_Necro_CommandSkeletons", "P6_Necro_CorpseExplosion", "P6_Necro_BoneArmor", "P6_Necro_LandOfTheDead"},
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

// The way to the next rift floor, or the next level: the nearest portal that isn't the one the
// party came through (the portal nearest to where it arrived).
static ActorCommonData *Onward(ActorCommonData *hero)
{
    static SWorldID world = SWORLDID_INVALID;
    static Vector3D arrived;
    const auto here = hero->GetPlace();
    if (here.idSWorld != world) { world = here.idSWorld; arrived = here.wp; }
    ActorCommonData *best = nullptr;
    float near = 1e9f;
    ACDIterator it;
    while (ActorCommonDataIterate(it))
    {
        auto *a = it.ptElement;
        if (!a || !a->IsInWorld() || a->IsHidden() || !a->IsGizmo() || a->GetGizmoType() != ACTORGIZMO_PORTAL) continue;
        const auto at = a->GetPlace();
        if (at.idSWorld != here.idSWorld || hypotf(at.wp.x - arrived.x, at.wp.y - arrived.y) < 30) continue;
        const float d = hypotf(at.wp.x - here.wp.x, at.wp.y - here.wp.y);
        if (d < near) { near = d; best = a; }
    }
    return best;
}

static void Think(Player *player, ActorCommonData *hero, ActorCommonData *leader, Mind &mind, int64_t tick, float apart)
{
    static const int pads[] = {0,1,3,2,6,7,8,9,13,15,12,14,10,11,4,5};
    const auto here = hero->GetPlace(), lead = leader->GetPlace();
    const auto p = here.wp;
    const PlayerClass kind = player->ePlayerClassPortrait;
    const float reach = Ranged(kind) ? 32 : 7;
    const float far = hypotf(lead.wp.x - p.x, lead.wp.y - p.y);
    int button = -1;
    float dx = 0, dy = 0;
    const char *doing = "wait";
    const bool town = ACDIsInTown(*hero);

    if (tick > mind.dress) { mind.dress = tick + 1500; Dress(player, hero); }

    // The most useful enemy: near this hero, near the party, elites and the weakened first.
    ActorCommonData *foe = nullptr, *fallen = nullptr;
    float best = 1e9f;
    int close = 0;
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
        if (!a->IsMonster() || !a->IsAlive() || !a->IsTargetable() || !ACDIsHostile(*hero, *a, FALSE)) continue;
        if (d < 12) { ++close; awayX += (p.x - at.wp.x) / fmaxf(1, d); awayY += (p.y - at.wp.y) / fmaxf(1, d); }
        if (party > 42) continue;
        const float score = d + .4f * party + 12 * Health(a) - (a->IsElite() ? 18 : 0) - (a->id == mind.target ? 8 : 0);
        if (score < best) { best = score; foe = a; }
    }
    mind.target = foe ? foe->id : ACDID_INVALID;

    auto toward = [&](const WorldPlace &at, float stop) {
        dx = at.wp.x - p.x; dy = at.wp.y - p.y;
        const float len = hypotf(dx, dy);
        if (len <= stop) return false;
        float tx = dx * fminf(1, 32 / len), ty = dy * fminf(1, 32 / len);
        if (len > 7 && CampaignLeg(player, here, tx, ty)) { dx = tx; dy = ty; }
        return true;
    };

    if (far > 36) { doing = "catch up"; toward(lead, 3); }
    else if (Health(hero) < .3f && close > 1 && tick % 3000 < 1800)
    {
        doing = "back off";
        const float len = fmaxf(.1f, hypotf(awayX, awayY));
        dx = awayX * 14 / len; dy = awayY * 14 / len;
        CampaignLeg(player, here, dx, dy);
    }
    else if (fallen && close < 3)
    {
        doing = "help up";
        if (!toward(fallen->GetPlace(), 5)) { dx = dy = 0; button = 0; }
    }
    else if (foe)
    {
        const auto at = foe->GetPlace();
        doing = foe->IsElite() ? "fight elite" : "fight";
        const bool walking = toward(at, reach);
        if (!walking)
        {
            const float len = fmaxf(.1f, hypotf(dx, dy));
            const auto &skills = player->tHeroStateData.tSavedData.tActiveSkills;
            const int slots = PlayerGetNumAvailableSkillSlots(*hero);
            int pick = -1;
            for (int i : {2, 3, 4, 5, 1, 0})
            {
                if (i >= slots || skills[i].snoSkill == SNO_NONE) continue;
                const uint32 ends = hero->AttributesGetInt(MakeAttribKey(ATTRIBUTE_POWER_COOLDOWN, skills[i].snoSkill));
                if (ends != (uint32)-1 && CGameGetPredictedServerTime() < ends) continue;
                if (i == 1 && Resource(hero, kind) < 40) continue;
                if (i > 1 && tick - mind.cast[i] < 4000) continue;
                pick = i;
                break;
            }
            if (pick >= 0)
            {
                const unsigned b = (unsigned)Controller::GetButtonFromSlot(pick, player);
                if (b < 16) { button = pads[b]; mind.cast[pick] = tick; }
            }
            // Face it. A ranged hero that is being crowded steps back between casts.
            if (Ranged(kind) && close > 1 && tick % 1600 < 500) { dx = -dx; dy = -dy; button = -1; doing = "step back"; }
            else if (len > .1f) { dx /= len; dy /= len; }
        }
    }
    else if (far > 11) { doing = "follow"; toward(lead, 3); }
    else if (hero == leader && !town)
    {
        // Wait for the others, then go on to the nearest floor nobody has seen.
        static CampaignNav::Plan plan;
        auto *door = apart < 26 ? Onward(hero) : nullptr;
        if (door)
        {
            const auto at = door->GetPlace().wp;
            doing = "to the portal";
            if (hypotf(at.x - p.x, at.y - p.y) < 8) { dx = at.x - p.x; dy = at.y - p.y; button = tick % 1000 < 130 ? 0 : -1; }
            else if (!plan.Steer(tick, here.idSWorld, {p.x, p.y}, 1, {at.x, at.y}, at.z, dx, dy)) door = nullptr;
        }
        if (!door && apart < 26 && plan.Steer(tick, here.idSWorld, {p.x, p.y}, 2, {0, 0}, NAN, dx, dy)) doing = "explore";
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
