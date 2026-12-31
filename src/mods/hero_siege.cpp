// The Hero Siege mod's first slice (D3_MOD_HERO_SIEGE, setting hero_siege, at the next
// start): a castle to hold against timed monster waves, made from the player's own game data
// (docs/HERO-SIEGE.md, docs/hero-siege/WAVES.md and docs/hero-siege/LANES.md).
//
// What it makes, under SNO numbers of its own (kFirstSno on, above the hideout's 930000s):
//   a world, D3Mod_HeroSiege_Hub, from a fixed-layout world of the game's (its sky, music),
//   with three of the game's cathedral scenes on it: the hub room, one lane north of it, and
//   the lane's gate room, with filler scenes around them;
//   a level area that is a town, so a hero there can rest and town-portal out;
//   for each of the three scenes a copy that keeps the scenery and lights but not the
//   dungeon's monsters and chests, with a marker set of ours: the hub's starts and its stone
//   door back to the town.
// The lane's gate is where the wave scheduler spawns monsters; the hub side of the lane has
// the leak region: a monster that walks into it is called out on screen and in the log.
//
// A stone door stands in each town the hero visits (spawned as an actor, not a marker): using
// it warps the hero's own party to the hub, and that moment starts the run's clock.
//
// The wave schedule is <save folder>/hero_siege/waves.txt, or the one below when there is
// none (written to waves-default.txt beside it for copying). It is read once, on the machine
// that hosts; the times are what the scheduler fires by. Words, as the zone files' are:
//
//     first <seconds>            when the first wave comes (default 10)
//     interval <seconds>         how far apart the waves are (default 30)
//     wave <actor> [count <n>] [boss]   what comes; without a count: 5 + the wave's number
//     gate <x> <y>               the lane's spawn point (default: the gate room's middle)
//     leak <x> <y> <radius>      the hub side region (default: the hub's north door)
//
// The files are written to <save folder>/hero_siege/files and opened through the Loose Files
// mod's hooks (src/mods/loose_files.cpp), which that mod must therefore be built in for.
#include "hero_siege.h"

#include "../compat/d3_mod_settings.h"

#include "X/Common/ActorCommonData.h"
#include "X/Common/Attributes/FastAttribute.h"
#include "X/Common/Definitions/GlobalDefinition.h"
#include "X/Common/Definitions/GameBalanceDefinition.h"
#include "X/Common/Definitions/LevelAreaDefinition.h"
#include "X/Common/Definitions/StringListDefinition.h"
#include "X/Common/Definitions/WorldDefinition.h"
#include "X/Common/GlobalSNO.h"
#include "X/Common/Monsters.h"
#include "X/Common/Networking/GameMessage.h"
#include "X/Common/Player.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Common/SceneCommon.h"
#include "X/Common/Target.h"
#include "X/Common/World.h"
#include "X/Common/WorldPlace.h"
#include "X/Server/Actors/Actors.h"
#include "X/Server/LuaScript/ScriptUtil.h"
#include "X/Server/PlayerList.h"
#include "X/Server/SPlayer.h"
#include "X/Server/SWorld.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

extern "C" const char * d3_save_dir(void);                             // src/nn/fs/fs.cpp
extern "C" void d3_fs_mount_written(const char * name, const char * folder);   // src/nn/fs/fs.cpp
LPCSTR SNOGroupGetName(const SNOGroup snoGroup);                       // X/Common/SNO/SNOGroups.cpp
LPCSTR SNOGetGroupExtension(SNOGroup snoGroup);                        // X/Common/SNO/SNOGroups.cpp
const SNOGroupInfo * SNOGroupGetInfo(const SNOGroup snoGroup);         // X/Common/SNO/SNOGroups.cpp
void SNOFileAddEntry(SNOTOC::TOCType eType, const SNOGroup snoGroup, const uint32 uGuid, LPCSTR szFileNameNoExtension);  // X/Common/SNO/SNOFiles.cpp
SNOElement * SNOFileOpenForRead(const SNOName & snoname);              // X/Common/SNO/SNOFiles.cpp
void SNOFileClose(SNOElement * ptSNOElement);                          // X/Common/SNO/SNOFiles.cpp
void SGameACDChangeWorld(ACDID idACD, SNO snoWorld, uint32 uEntranceGUID, PlayerWarpReason eReason, float flWarpFadeInSecs,
                         const Player * ptLeadPlayer);                 // X/Server/SGame.cpp
BOOL SPlayerFindGoodSpawnLocation(const WorldPlace & placeStart, WorldPlace & placeResult, float flSearchRadius);  // X/Server/SPlayer.cpp
void SceneCommonDataActivate(const SSceneID idSScene);  // X/Common/SceneCommon.cpp:729
void InactiveMarkerActivateAllInScene(SSceneID idSScene);  // X/Common/InactiveMarker.cpp:2941
void SPlayerMarkSceneAsEntered(const SSceneID idSScene);  // X/Server/SPlayer.cpp:4471
SNO ActGetCurrentHubWorldSNO();                                        // X/Common/Act.cpp
void D3ModLooseForget(int32 snoGroup, uint32 uGuid);                   // src/mods/loose_files.cpp
ActorID GBAddWithEncounterAddStruct(ActorAddStruct & tActorAdd, EncounterAddStruct & tEncounterAdd);  // X/Server/Actors/Actors.cpp

namespace
{

const char * const kWorld = "D3Mod_HeroSiege_Hub";
const char * const kLevelArea = "A1_D3Mod_HeroSiege_Hub";  // LevelAreaGetAct reads the act off the name
const uint32 kFirstSno = 950000;    // above every number the game uses, and above the hideout's
const uint32 kWorldSno = kFirstSno;
const uint32 kLevelAreaSno = kFirstSno + 1;
const uint32 kTownStart = 172;      // the number of every town's return start
// The hub's own start number, like a hideout zone's 199172: a number no marker set of the
// template world's owns, so the only start it can resolve to is the one we put in the hub.
const uint32 kSiegeStart = 199180;
const char * const kExitActor = "Dungeon_Stone_Portal";  // a stone door, the same one the towns have

// The slice's ground, in the world's numbers (1 is about a hero's foot). Three of the game's
// cathedral rooms, one behind the other as a zone lays them out: the gate room with the lane
// behind it, the hub room last, fillers around them so the map has no holes.
struct Fixed
{
    const char * szScene;
    float x, y;
    bool bFill;
};
const Fixed kFixed[] = {
    {"trDun_Cath_E_Entrance_02", 480, 240, false},   // the lane's gate room
    {"trDun_Cath_NSW_01", 480, 480, false},          // the lane
    {"trDun_Cath_NS_01", 480, 720, false},           // the castle hub
    {"trDun_Cath_01_Filler", 240, 240, true},
    {"trDun_Cath_01_Filler", 720, 240, true},
    {"trDun_Cath_01_Filler", 240, 480, true},
    {"trDun_Cath_01_Filler", 720, 480, true},
    {"trDun_Cath_01_Filler", 240, 720, true},
    {"trDun_Cath_01_Filler", 720, 720, true},
    {"trDun_Cath_01_Filler", 480, 0, true},
    {"trDun_Cath_01_Filler", 480, 960, true},
    {"trDun_Cath_01_Filler", 240, 960, true},
    {"trDun_Cath_01_Filler", 720, 960, true},
};
// Where in them: the gate's spawn point, the hub side's leak region, the heroes' start, and
// the hub's own stone door back to the town. They are hints: the build snaps each onto the
// tile's nearest walkable ground cell, because a hand-picked point may hold no ground at all.
const float kGateX = 470, kGateY = 823;   // at the castle's gate, where the heroes stand their watch
const float kLeakX = 478, kLeakY = 823, kLeakR = 50;  // a monster past the gate line has entered the castle
const float kStartX = 600, kStartY = 840;
const float kDoorX = 600, kDoorY = 740;   // by the castle gate, the way a hero came in
float gGateZ = 0, gStartZ = 0, gDoorZ = 0;
float gStartX = kStartX, gStartY = kStartY;
float gDoorX = kDoorX, gDoorY = kDoorY;
// The hub's markers hang off the copied castle tile, the way a dungeon's do, so its start
// number is in the world's table once the game has read the tile.
// The fixed-layout world whose sky, music and event rules the hub borrows. a1trDun_Level04 is
// the world the game itself puts the cathedral scenes in (src/mods/hideout.cpp's default zone
// pairs them the same way).
const char * const kWorldTemplates[] = {"a1trDun_Level04", "trDun_Leoric_Level01"};

const char * const kDefaultSchedule = R"(# The Hero Siege slice's wave schedule (src/mods/hero_siege.cpp says what the lines mean).
# Times are seconds from the moment you first enter the castle through the town's stone door.
# Copy this file to waves.txt and change that one.
first 10
interval 30

wave ZombieSkinny_A
wave Skeleton_C
wave Zombie_C
wave Zombie_C count 6 boss
)";

std::string Folder() { return std::string(d3_save_dir()) + "/hero_siege"; }

// ---- the game's files, read by parts (as src/mods/hideout.cpp does) ----

typedef std::vector<uint8> Bytes;

template <class T> T Get(const Bytes & b, size_t o)
{
    T v{};
    if (o + sizeof v <= b.size())
    {
        memcpy(&v, b.data() + o, sizeof v);
    }
    return v;
}
template <class T> void Put(Bytes & b, size_t o, T v)
{
    if (o + sizeof v <= b.size())
    {
        memcpy(b.data() + o, &v, sizeof v);
    }
}
// Adds bytes at the end, 8-aligned, and returns where (as a file's offsets count).
uint32 Append(Bytes & b, const Bytes & aData)
{
    while (b.size() % 8)
    {
        b.push_back(0);
    }
    uint32 uAt = (uint32)b.size();
    b.insert(b.end(), aData.begin(), aData.end());
    return uAt;
}
void PutArray(Bytes & b, size_t o, const Bytes & aData)
{
    uint32 uAt = aData.empty() ? 0 : Append(b, aData);
    Put<uint32>(b, o, uAt);
    Put<uint32>(b, o + 4, (uint32)aData.size());
}

class GameFile
{
public:
    GameFile(SNOGroup snoGroup, SNO sno)
    {
        if (sno != SNO_NONE && SNOFileExists(snoGroup, sno))
        {
            m_pt = SNOFileOpenForRead(SNOName(snoGroup, sno));
        }
    }
    ~GameFile()
    {
        if (m_pt)
        {
            SNOFileClose(m_pt);
        }
    }
    GameFile(const GameFile &) = delete;
    GameFile & operator=(const GameFile &) = delete;
    explicit operator bool() const { return m_pt != NULL; }
    Bytes Read(uint32 uOffset, uint32 uSize)
    {
        Bytes b(uSize);
        if (m_pt && uSize)
        {
            SNOFileRead(m_pt, uOffset, uSize, b.data());
        }
        return b;
    }
    // The array a {offset, size} pair at <o> of <b> names.
    Bytes Array(const Bytes & b, size_t o) { return Read(Get<uint32>(b, o), Get<uint32>(b, o + 4)); }

private:
    SNOElement * m_pt = NULL;
};

// ---- the slice's own files ----

struct Scene
{
    std::string sName;
    float x = 0, y = 0, z = 0;
    bool bFill = false;
    SNO snoSource = SNO_NONE;
    uint32 uScene = 0;       // the copy's number, or the source's for a fill
    uint32 uMarkers = 0;     // our marker set's
    float w = 0, h = 0;      // along x and y
    struct Cell
    {
        float x0, y0, z0, x1, y1, z1;
    };
    std::vector<Cell> aCells;
};

std::vector<Scene> gScenes;
std::map<uint64, std::string> gFiles;    // (group, number) -> path in the d3hsiege mount
std::map<uint32, SNO> gSource;           // one of our numbers -> the game's file it was made from
std::mutex gFilesMutex;
bool gReady = false;

// SceneDefinition (X/Common/Definitions/SceneDefinition.h): read the ground cells, which is
// how a place's height is known.
bool ReadScene(Scene & tScene)
{
    tScene.snoSource = SNOFileLookupGUID(SCENE_SNO, tScene.sName.c_str());
    GameFile f(SCENE_SNO, tScene.snoSource);
    if (!f)
    {
        fprintf(stderr, "hero_siege: no scene %s in this game's data\n", tScene.sName.c_str());
        return false;
    }
    Bytes b = f.Read(0, 0x218);
    tScene.w = Get<int32>(b, 0x40) * 2.5f;  // navigation squares
    tScene.h = Get<int32>(b, 0x44) * 2.5f;
    Bytes aCells = f.Array(b, 0x190);       // {min, max, flags...}, 0x20 bytes
    for (size_t o = 0; o + 0x20 <= aCells.size(); o += 0x20)
    {
        if (Get<uint16>(aCells, o + 0x18) & 1)  // walkable
        {
            tScene.aCells.push_back(Get<Scene::Cell>(aCells, o));
        }
    }
    return true;
}

bool Height(const Scene & tScene, float x, float y, float & z)
{
    for (const Scene::Cell & c : tScene.aCells)
    {
        if (x >= c.x0 && x <= c.x1 && y >= c.y0 && y <= c.y1)
        {
            z = c.z1;
            return true;
        }
    }
    return false;
}

// The middle of a tile's walkable ground cell nearest a hint point, in world numbers.
bool CellNear(const Scene & tScene, float x, float y, float & cx, float & cy, float & cz)
{
    const Scene::Cell * ptBest = NULL;
    float flBest = 1e9f;
    for (const Scene::Cell & c : tScene.aCells)
    {
        const float flDist = hypotf((c.x0 + c.x1) / 2 - (x - tScene.x), (c.y0 + c.y1) / 2 - (y - tScene.y));
        if (flDist < flBest)
        {
            flBest = flDist;
            ptBest = &c;
        }
    }
    if (!ptBest)
    {
        return false;
    }
    cx = tScene.x + (ptBest->x0 + ptBest->x1) / 2;
    cy = tScene.y + (ptBest->y0 + ptBest->y1) / 2;
    cz = ptBest->z1;
    return true;
}

const Scene * SceneAt(float x, float y)
{
    for (const Scene & t : gScenes)
    {
        if (x >= t.x && y >= t.y && x < t.x + t.w && y < t.y + t.h)
        {
            return &t;
        }
    }
    return NULL;
}

// ---- markers (X/Common/Marker/Marker.h), as src/mods/hideout.cpp writes them ----

enum
{
    MARKER = 0x58,
    M_HASH = 0x0,
    M_TYPE = 0x8,
    M_ROTATION = 0xc,   // x, y, z, w
    M_POSITION = 0x1c,
    M_SNONAME = 0x28,
    M_TAGS = 0x30,      // a count, then {type, key, value}
    M_LINK_COUNT = 0x40,
    M_LINKS = 0x44,     // {marker's hash, link's name's hash}
};

struct Tag
{
    uint32 uType, uKey, uValue;
};

struct MarkerData
{
    SNO snoActor = SNO_NONE;
    uint32 uHash = 0;
    float x = 0, y = 0, z = 0, flAngle = 0;
    std::vector<Tag> aTags;
    Bytes aLinks;
};

uint32 gNextHash = 0x68500001;

// MarkerSetDefinition (X/Common/Definitions/MarkerSetDefinition.h): 0xc8 bytes, then its arrays.
Bytes BuildMarkerSet(uint32 uSno, std::vector<MarkerData> aMarkers, const Scene & tScene)
{
    Bytes b(0xc8);
    Put<uint32>(b, 0, uSno);
    Bytes aData(aMarkers.size() * MARKER);
    uint32 uMarkers = Append(b, aData);
    Put<uint32>(b, 0xc, uMarkers);
    Put<uint32>(b, 0x10, (uint32)aData.size());
    Bytes aSpecial;
    for (size_t i = 0; i < aMarkers.size(); i++)
    {
        const MarkerData & t = aMarkers[i];
        size_t o = uMarkers + i * MARKER;
        Put<uint32>(b, o + M_HASH, t.uHash);
        float flHalf = t.flAngle * 3.14159265f / 360.0f;
        Put<float>(b, o + M_ROTATION + 8, sinf(flHalf));
        Put<float>(b, o + M_ROTATION + 12, cosf(flHalf));
        Put<float>(b, o + M_POSITION, t.x);
        Put<float>(b, o + M_POSITION + 4, t.y);
        Put<float>(b, o + M_POSITION + 8, t.z);
        Put<int32>(b, o + M_TYPE, 0);
        Put<int32>(b, o + M_SNONAME, ACTOR_SNO);
        Put<int32>(b, o + M_SNONAME + 4, t.snoActor);
        Bytes aTags(4 + t.aTags.size() * 12);
        Put<uint32>(aTags, 0, (uint32)t.aTags.size());
        for (size_t k = 0; k < t.aTags.size(); k++)
        {
            Put(aTags, 4 + k * 12, t.aTags[k]);
        }
        PutArray(b, o + M_TAGS, aTags);
        Put<uint32>(b, o + M_LINK_COUNT, (uint32)(t.aLinks.size() / 8));
        PutArray(b, o + M_LINKS, t.aLinks);
        aSpecial.push_back((uint8)i);
        aSpecial.push_back((uint8)(i >> 8));
    }
    Put<float>(b, 0x90, tScene.w / 2);  // aabbBounds: centre, half size, in the scene's numbers
    Put<float>(b, 0x94, tScene.h / 2);
    Put<float>(b, 0x98, 0.0f);
    Put<float>(b, 0x9c, tScene.w / 2);
    Put<float>(b, 0xa0, tScene.h / 2);
    Put<float>(b, 0xa4, 50.0f);
    Put<uint32>(b, 0xa8, 3);   // dwMarkerSetFlags, as the towns' sets have
    Put<int32>(b, 0xac, -1);   // nLabel: always used
    Put<int32>(b, 0xb0, (int32)aMarkers.size());
    PutArray(b, 0xb4, aSpecial);
    return b;
}

// The hub's markers: the starts heroes arrive by, and the stone door back to the town.
// The copied hub tile's markers, in its own numbers: the heroes' start under the number the
// slice's warp asks for (and 0, which a game started in this world would use), and the stone
// door back to the act's town, the sort every dungeon has at home. Hideout zones make their
// starts the same way, and a scene's special markers are what a world's start table reads.
std::vector<MarkerData> MarkersFor(const Scene & tScene)
{
    std::vector<MarkerData> aOut;
    if (tScene.bFill || tScene.sName != kFixed[2].szScene)
    {
        return aOut;
    }
    // Starts are the game's own portal-destination gizmos, standing on the resolved spot:
    // the game only writes a world's start table from markers whose actor resolves a portal
    // destination, and these are the ones the towns use.
    SNO snoStart = SNOFileLookupGUID(ACTOR_SNO, "Start_Location_Team_0");
    if (snoStart == SNO_NONE)
    {
        return aOut;
    }
    for (uint32 uStart : {kSiegeStart, 0u})
    {
        MarkerData t;
        t.snoActor = snoStart;
        t.uHash = gNextHash++;
        t.x = gStartX - tScene.x;
        t.y = gStartY - tScene.y;
        t.z = gStartZ;
        t.aTags.push_back({7, 0x80a04, uStart});  // PORTAL_DEST_ENTRANCE_NUMBER
        aOut.push_back(t);
    }
    // And the stone door back to the act's town, standing where the lane meets the hub.
    SNO snoDoor = SNOFileLookupGUID(ACTOR_SNO, kExitActor);
    if (snoDoor != SNO_NONE)
    {
        MarkerData t;
        t.snoActor = snoDoor;
        t.uHash = gNextHash++;
        t.x = gDoorX - tScene.x;
        t.y = gDoorY - tScene.y;
        t.z = gDoorZ;
        t.aTags.push_back({0, 0x80a01, 4u});  // PORTAL_RESOLVE_METHOD: the act's town
        aOut.push_back(t);
    }
    return aOut;
}

// A copy of one of the game's scenes: the scenery and the lights stay, the dungeon's monsters,
// chests and quests do not, and our marker set is added.
Bytes CopyScene(const Scene & tScene)
{
    GameFile f(SCENE_SNO, tScene.snoSource);
    Bytes b = f.Read(0, 0x218);
    uint32 uEnd = 0x218;
    for (uint32 o : {0x80, 0x90, 0xa0, 0xe0, 0x120, 0x168, 0x190, 0x1a8, 0x1d0, 0x1e8, 0x200})
    {
        if (Get<uint32>(b, o + 4))
        {
            uEnd = std::max(uEnd, Get<uint32>(b, o) + Get<uint32>(b, o + 4));
        }
    }
    b = f.Read(0, uEnd);
    Put<uint32>(b, 0, tScene.uScene);
    Bytes aSets = f.Array(b, 0x120);
    Bytes aKept;
    auto Keep = [&](SNO sno) {
        aKept.resize(aKept.size() + 4);
        Put<int32>(aKept, aKept.size() - 4, sno);
    };
    for (size_t o = 0; o + 4 <= aSets.size(); o += 4)
    {
        SNO sno = Get<int32>(aSets, o);
        for (const char * szWhat : {"", " (Lighting)", " (Props)"})
        {
            if (sno != SNO_NONE && sno == SNOFileLookupGUID(MARKERSET_SNO, (tScene.sName + szWhat).c_str()))
            {
                Keep(sno);
            }
        }
    }
    Keep((SNO)tScene.uMarkers);
    PutArray(b, 0x120, aKept);
    return b;
}

// WorldDefinition (X/Common/Definitions/WorldDefinition.h), made the way src/mods/hideout.cpp
// makes its zone worlds, because that pairing (world a1trDun_Level04 with the game's own
// cathedral scenes) is the proven one. The template's surroundings, music and event rules stay;
// its random-layout machinery goes; our scene list is imposed. A fixed-layout template takes
// the quiet path through the same code.
Bytes BuildWorld(uint32 uSno, uint32 uLevelArea, SNO snoTemplate, const char * szTemplate, uint32 uWorldMarkers)
{
    GameFile f(WORLD_SNO, snoTemplate);
    if (!f)
    {
        return Bytes();
    }
    Bytes b = f.Read(0, 0xc0);
    Bytes aServer = f.Array(b, 0x10);
    if (aServer.size() != 0x90)
    {
        fprintf(stderr, "hero_siege: %s is not as expected\n", szTemplate);
        return Bytes();
    }
    Bytes aMine;
    for (const Scene & t : gScenes)
    {
        Bytes c(0x100);  // SceneChunk
        Put<int32>(c, 0x0, SCENE_SNO);
        Put<uint32>(c, 0x4, t.uScene);
        Put<float>(c, 0x14, 1.0f);  // no turn
        Put<float>(c, 0x18, t.x);
        Put<float>(c, 0x1c, t.y);
        Put<float>(c, 0x20, t.z);
        for (uint32 o = 0x30; o < 0x6c; o += 4)  // SceneSpecInitialize: level areas to nDRLGIndex
        {
            Put<int32>(c, o, -1);
        }
        Put<int32>(c, 0x70, -1);  // nSceneChunk
        Put<uint32>(c, 0xac, (uint32)-1);  // no piece to fill a hole with
        Put<uint32>(c, 0x30, uLevelArea);  // the hub's area owns every tile here
        Put<uint32>(c, 0x40, uSno);      // the door back, where a tile has one, leads to this
        Put<uint32>(c, 0x44, kSiegeStart);  // hub and its start, as a hideout zone's keep the
        Put<uint32>(c, 0x48, uLevelArea);   // way back to the lair
        aMine.insert(aMine.end(), c.begin(), c.end());
    }
    // Which events the level has is up to the template's label rules. One that has to come true
    // would have the game give up on the hub when no tile here can have it, so that bit comes off.
    const uint32 LABEL_RULE = 0xb0, LABEL_ENTRY = 0x14;
    const bool bRules = Get<int32>(b, 0xc) && std::string(szTemplate).find("_LR_") == std::string::npos;
    Bytes aRules = bRules ? f.Array(aServer, 0x30) : Bytes();
    std::vector<Bytes> aEntries;
    for (size_t o = 0; o + LABEL_RULE <= aRules.size(); o += LABEL_RULE)
    {
        Bytes a = f.Array(aRules, o + 0xa8);
        for (size_t e = 0; e + LABEL_ENTRY <= a.size(); e += LABEL_ENTRY)
        {
            Put<uint32>(a, e + 4, Get<uint32>(a, e + 4) & ~4u);  // LABEL_ENTRY_FLAG_MUST_SPAWN
        }
        aEntries.push_back(a);
    }

    Put<uint32>(b, 0, uSno);
    Put<int32>(b, 0xc, 0);    // bDRLG: the layout is ours, not the template's generator's
    if (uWorldMarkers)
    {
        // Our marker set hangs off the world itself, as a town's does.
        Bytes aSets(4);
        Put<uint32>(aSets, 0, uWorldMarkers);
        PutArray(b, 0x20, aSets);      // serMarkerSets
        Put<uint32>(b, 0x28, 1);       // arMarkerSets: the count...
        Put<int32>(b, 0x2c, (int32)uWorldMarkers);  // ...and the one set
        for (uint32 o = 0x30; o < 0x40; o += 4)
        {
            Put<int32>(b, o, -1);
        }
    }
    else
    {
        Put<uint64>(b, 0x20, 0);  // serMarkerSets: none of the template's
    }
    Put<uint32>(b, 0xb8, (Get<uint32>(b, 0xb8) & ~(1u << WDF_SCENE_VALUES_CACHED)) | (1u << WDF_TREAT_AS_ONE_SCENE) | (1u << WDF_WORLD_USES_NON_UNIFORM_SCENE_SIZES));
    PutArray(b, 0x10, aServer);
    const uint32 uServer = Get<uint32>(b, 0x10);
    Put<uint64>(b, uServer + 0x0, 0);  // serDRLGParams
    PutArray(b, uServer + 0x30, aRules);
    if (!bRules)
    {
        Put<int32>(b, uServer + 0x20, 0);
        for (uint32 o = 0x68; o < 0x74; o += 4)  // arLootrunTiers
        {
            Put<int32>(b, uServer + o, -1);
        }
    }
    const uint32 uRules = Get<uint32>(b, uServer + 0x30);
    for (size_t i = 0; i < aEntries.size(); i++)
    {
        PutArray(b, uRules + i * LABEL_RULE + 0xa8, aEntries[i]);
    }
    for (uint32 o = 0x38; o < 0x58; o += 4)  // nSceneClusterIDNext, tSceneClusterSet
    {
        Put<uint32>(b, uServer + o, 0);
    }
    Put<int32>(b, uServer + 0x38, (int32)gScenes.size() + 1);
    Put<int32>(b, uServer + 0x40, 0);    // no clusters: no pieces
    PutArray(b, uServer + 0x50, Bytes());
    Put<int32>(b, uServer + 0x74, -1);   // snoScript
    Put<uint64>(b, uServer + 0x88, 0);   // serWeatherSNOs
    PutArray(b, uServer + 0x10, Bytes(0x18));  // SceneParams: ours, fresh
    const uint32 uParams = Get<uint32>(b, uServer + 0x10);
    PutArray(b, uParams, aMine);
    Put<int32>(b, uParams + 8, (int32)gScenes.size());
    return b;
}

// LevelAreaDefinition: Westmarch's copy, whose town flags come off the way a hideout zone's
// do (src/mods/hideout.cpp BuildZoneLevelArea): the hub is a dungeon, not a town, and a town
// level area over dungeon tiles is what the game's spawn search then refuses.
Bytes BuildLevelArea(uint32 uSno)
{
    GameFile f(LEVELAREA_SNO, SNOFileLookupGUID(LEVELAREA_SNO, "X1_Westm_Hub"));
    if (!f)
    {
        return Bytes();
    }
    Bytes b = f.Read(0, 0x28);
    Bytes aServer = f.Array(b, 0x20);
    Put<uint32>(b, 0, uSno);
    Put<uint32>(b, 0xc, Get<uint32>(b, 0xc) & ~((1u << 1) | (1u << 2)));  // LEVEL_AREA_FLAG_TOWN, LEVEL_AREA_FLAG_HUB_TOWN
    Put<int32>(b, 0x10, -1);
    Put<int32>(b, 0x14, -1);
    if (aServer.size() != 0x360 || Get<uint32>(aServer, 0x34c) != 0)
    {
        fprintf(stderr, "hero_siege: X1_Westm_Hub is not as expected\n");
        return Bytes();
    }
    PutArray(b, 0x20, aServer);
    return b;
}

bool WriteText(const std::string & sPath, const std::string & sText)
{
    std::ofstream f(sPath, std::ios::binary | std::ios::trunc);
    if (!f)
    {
        return false;
    }
    f << sText;
    return f.good();
}

bool Save(SNOGroup snoGroup, uint32 uSno, const Bytes & aDefinition)
{
    const SNOGroupInfo * ptInfo = SNOGroupGetInfo(snoGroup);
    if (!ptInfo)
    {
        return false;
    }
    std::string sFile = std::string(SNOGroupGetName(snoGroup)) + "/" + std::to_string(uSno) + SNOGetGroupExtension(snoGroup);
    mkdir((Folder() + "/files/" + SNOGroupGetName(snoGroup)).c_str(), 0755);
    uint32 aHeader[4] = {0xDEADBEEF, (uint32)ptInfo->tVersions.GetVersion(SIGMAPLATFORM_UNKNOWN), 0, 0};
    std::string sBytes((const char *)aHeader, sizeof aHeader);
    sBytes.append((const char *)aDefinition.data(), aDefinition.size());
    if (!WriteText(Folder() + "/files/" + sFile, sBytes))
    {
        fprintf(stderr, "hero_siege: cannot write %s\n", sFile.c_str());
        return false;
    }
    {
        std::lock_guard<std::mutex> tLock(gFilesMutex);
        gFiles[((uint64)(uint32)snoGroup << 32) | uSno] = "d3hsiege:/" + sFile;
    }
    D3ModLooseForget(snoGroup, uSno);
    return true;
}

void SetSource(uint32 uSno, SNO snoSource)
{
    std::lock_guard<std::mutex> tLock(gFilesMutex);
    gSource[uSno] = snoSource;
}

// ---- the wave schedule ----

struct Wave
{
    std::string sActor;
    int nCount = 0;    // 0: 5 + the wave's number, filled in when read
    bool bBoss = false;
};

struct Schedule
{
    int nFirst = 10;
    int nInterval = 30;
    float flGateX = kGateX, flGateY = kGateY;
    float flLeakX = kLeakX, flLeakY = kLeakY, flLeakR = kLeakR;
    std::vector<Wave> aWaves;
};

Schedule gSchedule;

bool ParseSchedule(std::istream & f, Schedule & tSchedule)
{
    std::string sLine;
    bool bAny = false;
    while (std::getline(f, sLine))
    {
        while (!sLine.empty() && (sLine.back() == '\r' || sLine.back() == ' '))
        {
            sLine.pop_back();
        }
        std::istringstream s(sLine);
        std::string sWord;
        if (!(s >> sWord) || sWord[0] == '#')
        {
            continue;
        }
        bool bOk = true;
        if (sWord == "first")
        {
            int n;
            bOk = !!(s >> n) && n >= 1 && n <= 3600 && (tSchedule.nFirst = n);
        }
        else if (sWord == "interval")
        {
            int n;
            bOk = !!(s >> n) && n >= 5 && n <= 3600 && (tSchedule.nInterval = n);
        }
        else if (sWord == "wave")
        {
            Wave t;
            std::string sTail;
            bOk = !!(s >> t.sActor) && !t.sActor.empty() && tSchedule.aWaves.size() < 64;
            while (bOk && s >> sTail)
            {
                if (sTail == "count")
                {
                    int n;
                    bOk = !!(s >> n) && n >= 1 && n <= 12 && (t.nCount = n);
                }
                else if (sTail == "boss")
                {
                    t.bBoss = true;
                }
                else
                {
                    bOk = false;
                }
            }
            if (bOk)
            {
                tSchedule.aWaves.push_back(t);
                bAny = true;
            }
        }
        else if (sWord == "gate")
        {
            bOk = !!(s >> tSchedule.flGateX >> tSchedule.flGateY);
        }
        else if (sWord == "leak")
        {
            bOk = !!(s >> tSchedule.flLeakX >> tSchedule.flLeakY >> tSchedule.flLeakR) &&
                  tSchedule.flLeakR >= 10 && tSchedule.flLeakR <= 300;
        }
        else
        {
            bOk = false;
        }
        if (!bOk)
        {
            fprintf(stderr, "hero_siege: cannot read the schedule's line \"%s\"\n", sLine.c_str());
        }
    }
    if (bAny)
    {
        for (size_t i = 0; i < tSchedule.aWaves.size(); i++)
        {
            if (tSchedule.aWaves[i].nCount <= 0)
            {
                tSchedule.aWaves[i].nCount = 5 + (int)i + 1;
            }
        }
    }
    return bAny;
}

void ReadSchedule()
{
    mkdir(Folder().c_str(), 0755);
    std::string sText;
    {
        std::ifstream f(Folder() + "/waves.txt");
        if (f)
        {
            std::ostringstream s;
            s << f.rdbuf();
            sText = s.str();
        }
    }
    if (sText.empty())
    {
        WriteText(Folder() + "/waves-default.txt", kDefaultSchedule);
        sText = kDefaultSchedule;
    }
    std::istringstream s(sText);
    Schedule t;
    if (!ParseSchedule(s, t))
    {
        fprintf(stderr, "hero_siege: waves.txt has no waves; using the default schedule\n");
        std::istringstream sDefault(kDefaultSchedule);
        ParseSchedule(sDefault, t);
    }
    gSchedule = t;
    for (size_t i = 0; i < gSchedule.aWaves.size(); i++)
    {
        const Wave & w = gSchedule.aWaves[i];
        fprintf(stderr, "hero_siege: schedule: wave %zu at +%d s: %d %s%s\n", i + 1,
                gSchedule.nFirst + gSchedule.nInterval * (int)i, w.nCount, w.sActor.c_str(),
                w.bBoss ? " boss" : "");
    }
}

// ---- Register and Build: what the game is shown, and the files it opens ----

void AddSceneEntry(uint32 uScene)
{
    std::string sName = "D3Mod_HeroSiege_" + std::to_string(uScene - kFirstSno);
    SNOFileAddEntry(SNOTOC::TT_CORE, SCENE_SNO, uScene, sName.c_str());
    SNOFileAddEntry(SNOTOC::TT_CORE, MARKERSET_SNO, uScene + 1, sName.c_str());
}

// The list the game reads before it opens files: the hub's world, level area, scenes and
// marker sets, and the schedule that the run will follow.
void Register()
{
    ReadSchedule();
    SNOFileAddEntry(SNOTOC::TT_CORE, WORLD_SNO, kWorldSno, kWorld);
    SNOFileAddEntry(SNOTOC::TT_CORE, LEVELAREA_SNO, kLevelAreaSno, kLevelArea);
    uint32 uNext = kLevelAreaSno + 1;
    gScenes.clear();
    for (const Fixed & t : kFixed)
    {
        Scene tScene;
        tScene.sName = t.szScene;
        tScene.x = t.x;
        tScene.y = t.y;
        tScene.bFill = t.bFill;
        if (!t.bFill)
        {
            tScene.uScene = uNext++;
            tScene.uMarkers = uNext++;
            AddSceneEntry(tScene.uScene);
        }
        gScenes.push_back(tScene);
    }
}

// Once the game has started, before its menus (src/mods/dev.cpp): the files themselves.
void Build()
{
    mkdir((Folder() + "/files").c_str(), 0755);
    d3_fs_mount_written("d3hsiege", (Folder() + "/files").c_str());

    SNO snoTemplate = SNO_NONE;
    const char * szTemplateUsed = kWorldTemplates[0];
    for (const char * const szProbe : {"A1_trDun_Level04", "trDun_Leoric_Level01", "trDun_Leoric_Level02", "trDun_Leoric_Level03", "trOUT_Town", "a1trDun_Level04", "a2dun_Zolt_Lobby"})
    {
        fprintf(stderr, "hero_siege: probe world %s -> %u\n", szProbe,
                (unsigned)SNOFileLookupGUID(WORLD_SNO, szProbe));
        fprintf(stderr, "hero_siege: probe level area %s -> %u\n", szProbe,
                (unsigned)SNOFileLookupGUID(LEVELAREA_SNO, szProbe));
    }
    fflush(stderr);
    for (const char * szName : kWorldTemplates)
    {
        snoTemplate = SNOFileLookupGUID(WORLD_SNO, szName);
        if (snoTemplate != SNO_NONE)
        {
            szTemplateUsed = szName;
            fprintf(stderr, "hero_siege: hub borrows world %s\n", szName);
            fflush(stderr);
            break;
        }
    }

    for (Scene & t : gScenes)
    {
        if (!ReadScene(t))
        {
            fprintf(stderr, "hero_siege: not made\n");
            return;
        }
        if (t.bFill)
        {
            t.uScene = (uint32)t.snoSource;
        }
    }

    // The named points snap onto the tiles' real floors: SceneDefinition's walkable cells.
    // A hint that holds no ground is no spawn point, no start and no door to stand at.
    const Scene * ptHub = SceneAt(kStartX, kStartY);
    {
        float x, y, z;
        const Scene * ptGate = SceneAt(kGateX, kGateY);
        if (ptGate && CellNear(*ptGate, kGateX, kGateY, x, y, z))
        {
            gSchedule.flGateX = x;
            gSchedule.flGateY = y;
            gGateZ = z;
        }
        if (ptHub && CellNear(*ptHub, kStartX, kStartY, x, y, z))
        {
            gStartX = x;
            gStartY = y;
            gStartZ = z;
        }
        if (ptHub && CellNear(*ptHub, kDoorX, kDoorY, x, y, z))
        {
            gDoorX = x;
            gDoorY = y;
            gDoorZ = z;
        }
        fprintf(stderr, "hero_siege: gate (%d, %d, %d), start (%d, %d, %d), door (%d, %d, %d)\n",
                (int)gSchedule.flGateX, (int)gSchedule.flGateY, (int)gGateZ,
                (int)gStartX, (int)gStartY, (int)gStartZ, (int)gDoorX, (int)gDoorY, (int)gDoorZ);
        fflush(stderr);
    }

    Bytes aWorld = BuildWorld(kWorldSno, kLevelAreaSno, snoTemplate, szTemplateUsed, 0);
    // What the saved world's tile table actually says: which scene SNO each tile names, its
    // level area and its way back.
    if (!aWorld.empty())
    {
        uint32 uSrv = Get<uint32>(aWorld, 0x10), uSrvSize = Get<uint32>(aWorld, 0x14);
        if (uSrv && uSrvSize >= 0x20)
        {
            uint32 uPar = Get<uint32>(aWorld, uSrv + 0x10), uParSize = Get<uint32>(aWorld, uSrv + 0x14);
            if (uPar && uParSize >= 0x10)
            {
                uint32 uChk = Get<uint32>(aWorld, uPar), uChkSize = Get<uint32>(aWorld, uPar + 4);
                std::string sChunks;
                for (uint32 i = 0; i * 0x100 < uChkSize && i < 16; i++)
                {
                    char sz[64];
                    snprintf(sz, sizeof sz, " [%u:%u] area %u next %u start %u",
                             Get<uint32>(aWorld, uChk + i * 0x100), Get<uint32>(aWorld, uChk + i * 0x100 + 4),
                             Get<uint32>(aWorld, uChk + i * 0x100 + 0x30), Get<uint32>(aWorld, uChk + i * 0x100 + 0x40),
                             Get<uint32>(aWorld, uChk + i * 0x100 + 0x44));
                    sChunks += sz;
                }
                fprintf(stderr, "hero_siege: tiles:%s\n", sChunks.c_str());
                fflush(stderr);
            }
        }
    }
    Bytes aLevelArea = BuildLevelArea(kLevelAreaSno);
    if (aWorld.empty() || aLevelArea.empty())
    {
        fprintf(stderr, "hero_siege: not made\n");
        return;
    }
    SetSource(kWorldSno, snoTemplate);
    SetSource(kLevelAreaSno, SNOFileLookupGUID(LEVELAREA_SNO, "X1_Westm_Hub"));
    bool bOk = Save(LEVELAREA_SNO, kLevelAreaSno, aLevelArea);
    for (const Scene & t : gScenes)
    {
        if (t.bFill)
        {
            continue;
        }
        SetSource(t.uScene, t.snoSource);
        bOk = bOk && Save(MARKERSET_SNO, t.uMarkers, BuildMarkerSet(t.uMarkers, MarkersFor(t), t));
        bOk = bOk && Save(SCENE_SNO, t.uScene, CopyScene(t));
    }
    bOk = bOk && Save(WORLD_SNO, kWorldSno, aWorld);
    gReady = bOk;
    if (gReady)
    {
        fprintf(stderr, "hero_siege: ready: %zu scenes; %d waves, first at +%d s, %d s apart\n",
                gScenes.size(), (int)gSchedule.aWaves.size(), gSchedule.nFirst, gSchedule.nInterval);
    }
}

// ---- the run ----

struct Unit
{
    ACDID idACD;
    int nWave;       // the wave that brought it, from 1
    bool bLeaked;
    bool bCredited;  // its death has been counted for one seat
};

// Guards the run state. Recursive because the server's Run() holds it while it calls SpawnWave,
// and the same tick then re-enters through the door checks (a plain std::mutex deadlocked the
// server thread there).
std::recursive_mutex gRunMutex;
time_t gRunStart = 0;         // 0: no hero has entered the castle yet
int gWaveFired = 0;           // waves the scheduler has sent
int gLeaks = 0;
int gKills = 0;
int gKillsBySeat[8] = {0};
std::vector<Unit> gUnits;
ACDID gidTownDoor = ACDID_INVALID;
SNO snoDoorWorld = SNO_NONE;
SNO snoDoorActor = SNO_NONE;
float flDoorX = 0.f, flDoorY = 0.f;
int nDoorCool = 0;

void Say(const std::string & sText)
{
    fprintf(stderr, "hero_siege: %s\n", sText.c_str());
    fflush(stderr);
}

// A line every player sees, with the text from the string hook below.
void Announce(const char * szLabel)
{
    DisplayGameMessageForAllPlayers(szLabel, STRINGLIST_DEFAULT_INT_PARAM, STRINGLIST_DEFAULT_INT_PARAM);
}

// The hero this machine plays with, when one is in the castle hub.
ActorCommonData * sHubHero(SNO snoHub, WorldPlace * pPlace)
{
    for (const Player * pt = PlayerGetFirstInGame(); pt; pt = PlayerGetNextInGame(pt))
    {
        ActorCommonData * ptACD = ACDTryToGet(pt->idPlayerACD);
        if (ptACD && ptACD->IsInWorld() && !ptACD->IsLoading() &&
            WorldCommonGetWorldSNO(ptACD->GetPlace().idSWorld) == snoHub)
        {
            if (pPlace)
            {
                *pPlace = ptACD->GetPlace();
            }
            return ptACD;
        }
    }
    return NULL;
}

// Looks up an actor by its file name. Names typed in waves.txt are matched as written first,
// then as lowercase: the game's older monster files are lowercase (zombie_r) while its newer
// actors keep their capitals (Dungeon_Stone_Portal).
static SNO ActorSnoByName(const std::string & sName)
{
    SNO sno = SNOFileLookupGUID(ACTOR_SNO, sName.c_str());
    if (sno == SNO_NONE)
    {
        std::string sLower = sName;
        for (char & c : sLower)
        {
            c = (char)tolower(c);
        }
        sno = SNOFileLookupGUID(ACTOR_SNO, sLower.c_str());
    }
    return sno;
}

// One wave at the lane's gate: the wave's monsters in a ring around the spawn point, each on
// the ordinary monster team, each told that the hero is the enemy to walk to.
void SpawnWave(int nWaveIndex, ActorCommonData & tHero)
{
    const Wave & w = gSchedule.aWaves[nWaveIndex];
    SNO snoActor = ActorSnoByName(w.sActor);
    if (snoActor == SNO_NONE)
    {
        Say("schedule: no actor " + w.sActor + " in this game's data; wave skipped");
        return;
    }
    WorldPlace tHeroPlace = tHero.GetPlace();
    const float flGateZ = gGateZ;  // snapped onto the gate room's floor when the hub was made
    int nMade = 0;
    int nGood = 0, nGB = 0;  // diagnostics: how far the spawn path got (probe for the first waves)
    std::vector<Unit> aNew;
    for (int k = 0; k < w.nCount; k++)
    {
        WorldPlace tPlace = tHeroPlace;
        const float flAng = (float)k * 6.2831853f / (float)w.nCount;
        const float flRadius = 4.0f + (float)k * 1.5f;
        tPlace.wp.x = gSchedule.flGateX + cosf(flAng) * flRadius;
        tPlace.wp.y = gSchedule.flGateY + sinf(flAng) * flRadius;
        tPlace.wp.z = flGateZ;
        WorldPlace tFound;
        if (SPlayerFindGoodSpawnLocation(tPlace, tFound, 20.0f))
        {
            tPlace = tFound;
            nGood++;
        }
        ActorAddStruct tActorAdd;
        tActorAdd.tSNOName.snoGroup = ACTOR_SNO;
        tActorAdd.tSNOName.snoHandle = snoActor;
        tActorAdd.snoActor = snoActor;
        tActorAdd.tPlace = tPlace;
        tActorAdd.eMonsterRarity = w.bBoss ? MR_BOSS : MR_NORMAL;
        tActorAdd.eTeam = (Team)10;  // TEAM_MONSTER_0: hostile to the heroes, as the dungeon's are
        tActorAdd.dwActorAddFlags |= (1 << ACTORADD_EVEN_WHEN_STUCK);
        tActorAdd.dwActorAddFlags |= (1 << ACTORADD_DONT_PERTURB);
        ScenesCommonNavMeshNodeFromPlace(tActorAdd.tPlace, &tActorAdd.tNavMeshHandle, FALSE, FALSE);
        GBHandleList listGroupAffixes(GBGetHandlePool());
        EncounterAddStruct tEncounterAdd;
        EncounterAddInitialize(tEncounterAdd, listGroupAffixes);
        ActorID idActor = GBAddWithEncounterAddStruct(tActorAdd, tEncounterAdd);
        if (idActor != ACTORID_INVALID)
        {
            nGB++;
        }
        ACDID idACD = idActor == ACTORID_INVALID ? ACDID_INVALID : ACDFindByActor(idActor);
        ActorCommonData * ptACD = ACDTryToGet(idACD);
        if (!ptACD)
        {
            fprintf(stderr, "hero_siege: spawn k=%d at (%d, %d, %d) goodloc=%d gbadd=%d\n", k,
                    (int)tPlace.wp.x, (int)tPlace.wp.y, (int)tPlace.wp.z, k == 0 ? 1 : 0,
                    idActor == ACTORID_INVALID ? 0 : 1);
            fflush(stderr);
            continue;  // its death, if it died, already passed through the kill hook
        }
        // The way the fight cheats make two monsters attack each other (src/mods/cheats.cpp):
        // the monster's own pathing and powers take it to the hero from there.
        ptACD->AttributesSetInt(ATTRIBUTE_FORCED_ENEMY_ACDID, (int32)tHero.id);
        Unit tUnit;
        tUnit.idACD = idACD;
        tUnit.nWave = nWaveIndex + 1;
        tUnit.bLeaked = false;
        tUnit.bCredited = false;
        aNew.push_back(tUnit);
        nMade++;
    }
    {
        std::lock_guard<std::recursive_mutex> tLock(gRunMutex);
        gUnits.insert(gUnits.end(), aNew.begin(), aNew.end());
    }
    Say("spawn probe: gate z=" + std::to_string(flGateZ) + " hero at (" + std::to_string((int)tHeroPlace.wp.x) +
        ", " + std::to_string((int)tHeroPlace.wp.y) + ", " + std::to_string((int)tHeroPlace.wp.z) +
        ") good=" + std::to_string(nGood) + " gbadd=" + std::to_string(nGB) + " made=" + std::to_string(nMade));
    const time_t tNow = time(NULL);
    const int nScheduled = gSchedule.nFirst + gSchedule.nInterval * nWaveIndex;
    Say("wave " + std::to_string(nWaveIndex + 1) + " fired at +" + std::to_string((long)(tNow - gRunStart)) +
        " s (scheduled +" + std::to_string(nScheduled) + " s): " + std::to_string(nMade) + " of " +
        std::to_string(w.nCount) + " " + w.sActor + (w.bBoss ? " boss" : "") + " at the gate (" +
        std::to_string((int)gSchedule.flGateX) + ", " + std::to_string((int)gSchedule.flGateY) + ")");
    Announce("General:D3Mod_HeroSiegeWave");
}

// The stone door that leads here, standing in the town the hero is in.
void PlaceTownDoor(ActorCommonData & tHero)
{
    const SNO snoWorld = WorldCommonGetWorldSNO(tHero.GetPlace().idSWorld);
    if (snoWorld == (SNO)kWorldSno)
    {
        return;
    }
    if (gidTownDoor != ACDID_INVALID && snoDoorWorld == snoWorld)
    {
        ActorCommonData * ptDoor = ACDTryToGet(gidTownDoor);
        if (ptDoor && ptDoor->IsInWorld())
        {
            return;
        }
        gidTownDoor = ACDID_INVALID;
    }
    SNO snoActor = SNOFileLookupGUID(ACTOR_SNO, kExitActor);
    if (snoActor == SNO_NONE)
    {
        return;
    }
    WorldPlace tPlace = tHero.GetPlace();
    // Stand it a few steps ahead of the hero's own walk point: the hero's spot is walkable by
    // definition, while the spawn-location search can land the door on a ledge they can't reach.
    tPlace.wp.y += 10.0f;
    ActorAddStruct tActorAdd;
    tActorAdd.tSNOName.snoGroup = ACTOR_SNO;
    tActorAdd.tSNOName.snoHandle = snoActor;
    tActorAdd.snoActor = snoActor;
    tActorAdd.tPlace = tPlace;
    tActorAdd.dwActorAddFlags |= (1 << ACTORADD_EVEN_WHEN_STUCK);
    tActorAdd.dwActorAddFlags |= (1 << ACTORADD_DONT_PERTURB);
    ScenesCommonNavMeshNodeFromPlace(tActorAdd.tPlace, &tActorAdd.tNavMeshHandle, FALSE, FALSE);
    GBHandleList listGroupAffixes(GBGetHandlePool());
    EncounterAddStruct tEncounterAdd;
    EncounterAddInitialize(tEncounterAdd, listGroupAffixes);
    ActorID idActor = GBAddWithEncounterAddStruct(tActorAdd, tEncounterAdd);
    if (idActor == ACTORID_INVALID)
    {
        Say("the game would not add a stone door here");
        return;
    }
    gidTownDoor = ACDFindByActor(idActor);
    snoDoorWorld = snoWorld;
    snoDoorActor = snoActor;
    flDoorX = tPlace.wp.x;
    flDoorY = tPlace.wp.y;
    Say(std::string("stone door stands in ") + SNOToString(WORLD_SNO, snoWorld).str() + " at (" +
        std::to_string((int)tPlace.wp.x) + ", " + std::to_string((int)tPlace.wp.y) + ")");
}

// Warps the hero and the others on this machine to the castle hub.
bool sGo(ACDID idACDPlayer)
{
    const Player * ptPlayer = PlayerGetByACD(idACDPlayer);
    if (!gReady || !ptPlayer)
    {
        return false;
    }
    if (!SPlayerIsLocal(*ptPlayer))
    {
        PlayerDisplayErrorMessage(idACDPlayer, GAMEERROR_PLAYER_NOT_ALLOWED_IN_WORLD);
        return false;
    }
    SGameACDChangeWorld(ptPlayer->idPlayerACD, (SNO)kWorldSno, kSiegeStart, (PlayerWarpReason)10, 0.0f, NULL);
    for (const Player * pt = PlayerGetFirstInGame(); pt; pt = PlayerGetNextInGame(pt))
    {
        if (pt != ptPlayer && PlayersAreLocalToEachOther(*ptPlayer, *pt))
        {
            SGameACDChangeWorld(pt->idPlayerACD, (SNO)kWorldSno, kSiegeStart, (PlayerWarpReason)10, 0.0f, ptPlayer);
        }
    }
    return true;
}

// Once per server update (src/mods/hooks.cpp): the door in the town, the waves due, and what
// reached the castle. All of it on the host's clock and the host's thread.
void Run()
{
    if (!gReady || !d3_mod_start_on("hero_siege"))
    {
        return;
    }
    const Player * ptFirst = PlayerGetFirstInGame();
    ActorCommonData * ptHero = ptFirst ? ACDTryToGet(ptFirst->idPlayerACD) : NULL;
    if (!ptHero || !ptHero->IsInWorld() || ptHero->IsLoading())
    {
        return;
    }
    const SNO snoWorld = WorldCommonGetWorldSNO(ptHero->GetPlace().idSWorld);
    if (snoWorld != (SNO)kWorldSno)
    {
        // A town: the level area says so, or the world is the act's current hub (which the
        // game says it is even before the town's level area is known to the hero).
        if (ACDIsInTown(*ptHero) || snoWorld == ActGetCurrentHubWorldSNO())
        {
            PlaceTownDoor(*ptHero);
            // Walking up to the stone door opens it: the server warps the party into the hub.
            // (The SGizmo hook covers using it by hand; proximity is how the walk-through works
            // even where town clutter keeps the hero a few steps short of the collider.)
            if (gidTownDoor != ACDID_INVALID)
            {
                const WorldPlace tAt = ptHero->GetPlace();
                if (nDoorCool > 0)
                {
                    nDoorCool--;
                }
                else if (hypotf(tAt.wp.x - flDoorX, tAt.wp.y - flDoorY) <= 7.0f)
                {
                    if (sGo(ptHero->id))
                    {
                        Say("the party walks through the stone door");
                    }
                    nDoorCool = 40;
                }
            }
        }
        return;
    }

    std::lock_guard<std::recursive_mutex> tLock(gRunMutex);
    const time_t tNow = time(NULL);
    if (gRunStart == 0)
    {
        gRunStart = tNow;
        Say("run start: " + std::to_string(gSchedule.aWaves.size()) + " waves, first at +" +
            std::to_string(gSchedule.nFirst) + " s, " + std::to_string(gSchedule.nInterval) +
            " s apart; leak region at (" + std::to_string((int)gSchedule.flLeakX) + ", " +
            std::to_string((int)gSchedule.flLeakY) + ") radius " + std::to_string((int)gSchedule.flLeakR));
        // Once per run: the hub world's own start table and how many scene entries it has —
        // whether the game found our door-and-start markers when it built the world.
        {
            SWorld * ptSWorld = SWorldGet(ptHero->GetPlace().idSWorld);
            if (ptSWorld)
            {
                EntranceLocation tLoc;
                Say(std::string("hub probe: start 199180 ") +
                    (ptSWorld->tEntranceMap.Lookup(kSiegeStart, tLoc) ? "registered" : "missing") +
                    ", start 0 " + (ptSWorld->tEntranceMap.Lookup(0u, tLoc) ? "registered" : "missing") +
                    ", create stage " + std::to_string(ptSWorld->eCreateStage));
                int nScenes = 0;
                SceneCommonData * ptSCD = NULL;
                SceneCommonDataIterator tIt;
                while (SceneCommonDataArrayIterate(tIt, ptSCD, SkipHolodeckScenes))
                {
                    if (ptSCD->idSWorld == ptHero->GetPlace().idSWorld)
                    {
                        nScenes++;
                    }
                }
                Say("hub probe: scene entries " + std::to_string(nScenes));
                // The engine's own "keep every scene active" idea (SWorld.cpp's finalize pass):
                // a wave at the gate and a hero at the hub need the whole lane alive on the
                // server, not just the tile the hero happens to stand on.
                for (ptSCD = NULL, tIt = {}; SceneCommonDataArrayIterate(tIt, ptSCD, SkipHolodeckScenes);)
                {
                    if (ptSCD->idSWorld == ptHero->GetPlace().idSWorld)
                    {
                        SPlayerMarkSceneAsEntered(ptSCD->idSScene);
                        SceneCommonDataActivate(ptSCD->idSScene);
                        InactiveMarkerActivateAllInScene(ptSCD->idSScene);
                    }
                }
                Say("hub probe: scenes activated");
            }
        }
        // Once per run: which points from the gate down to the start the game will spawn
        // someone at, so the gate point can sit on walkable ground.
        std::string sWalk;
        int nShown = 0;
        for (int x = 240; x <= 980 && nShown < 160; x += 40)
        {
            for (int y = 220; y <= 1200 && nShown < 160; y += 40)
            {
                WorldPlace tAt = ptHero->GetPlace();
                tAt.wp.x = (float)x;
                tAt.wp.y = (float)y;
                WorldPlace tFound;
                if (SPlayerFindGoodSpawnLocation(tAt, tFound, 8.0f))
                {
                    char sz[32];
                    snprintf(sz, sizeof sz, " (%d,%d)->(%d,%d)", x, y, (int)tFound.wp.x, (int)tFound.wp.y);
                    sWalk += sz;
                    nShown++;
                }
            }
        }
        Say("walkable probe:" + sWalk);
        for (auto tNamed : {std::make_pair("gate", std::make_pair(gSchedule.flGateX, gSchedule.flGateY)),
                            std::make_pair("start", std::make_pair(gStartX, gStartY)),
                            std::make_pair("door", std::make_pair(gDoorX, gDoorY))})
        {
            for (float flR = 0.0f; flR <= 120.0f; flR += 10.0f)
            {
                WorldPlace tAt = ptHero->GetPlace();
                tAt.wp.x = tNamed.second.first;
                tAt.wp.y = tNamed.second.second;
                WorldPlace tFound;
                if (SPlayerFindGoodSpawnLocation(tAt, tFound, flR))
                {
                    Say(std::string("nearness ") + tNamed.first + " r=" + std::to_string((int)flR) +
                        " -> (" + std::to_string((int)tFound.wp.x) + ", " + std::to_string((int)tFound.wp.y) + ")");
                    break;
                }
            }
        }
    }

    // The waves due by the schedule. A wave whose moment passed while no hero was in the
    // castle comes as soon as one is.
    while (gWaveFired < (int)gSchedule.aWaves.size())
    {
        const int nDue = (int)gSchedule.nFirst + gSchedule.nInterval * gWaveFired;
        if (tNow - gRunStart < nDue)
        {
            break;
        }
        SpawnWave(gWaveFired, *ptHero);
        gWaveFired++;
    }

    // What reached the castle, and which units are still about.
    std::vector<Unit> aLive;
    for (const Unit & t : gUnits)
    {
        Unit u = t;
        ActorCommonData * ptACD = ACDTryToGet(u.idACD);
        if (!ptACD)
        {
            continue;  // gone; its death, if it died, already passed through the kill hook
        }
        const WorldPlace tAt = ptACD->GetPlace();
        if (!u.bLeaked && WorldCommonGetWorldSNO(tAt.idSWorld) == (SNO)kWorldSno &&
            hypotf(tAt.wp.x - gSchedule.flLeakX, tAt.wp.y - gSchedule.flLeakY) <= gSchedule.flLeakR)
        {
            u.bLeaked = true;
            gLeaks++;
            Say("leak " + std::to_string(gLeaks) + ": a wave " + std::to_string(u.nWave) + " monster " +
                "reached the castle at +" + std::to_string((long)(tNow - gRunStart)) + " s");
            Announce("General:D3Mod_HeroSiegeLeaked");
        }
        aLive.push_back(u);
    }
    gUnits = aLive;
}

}  // namespace

// ---- the mod's hooks and files ----

void D3ModHeroSiegeRegister()
{
    if (d3_mod_start_on("hero_siege") && gScenes.empty())
    {
        Register();
    }
}

void D3ModHeroSiegeBuild()
{
    if (d3_mod_start_on("hero_siege") && !gReady)
    {
        Build();
    }
}

// The path of one of the slice's files, or NULL (src/mods/loose_files.cpp).
const char * D3ModHeroSiegeFile(int32 snoGroup, uint32 uGuid)
{
    if (!gReady)
    {
        return NULL;
    }
    std::lock_guard<std::mutex> tLock(gFilesMutex);
    auto it = gFiles.find(((uint64)(uint32)snoGroup << 32) | uGuid);
    return it == gFiles.end() ? NULL : it->second.c_str();
}

// The game's file that one of the slice's was made from, whose map picture (a scene's) and
// list of files to load it shares; any other number is its own.
SNO D3ModHeroSiegeSource(SNO sno)
{
    if ((uint32)sno < kFirstSno)
    {
        return sno;
    }
    std::lock_guard<std::mutex> tLock(gFilesMutex);
    auto it = gSource.find((uint32)sno);
    return it == gSource.end() ? sno : it->second;
}

// The stone door in the town: using it takes the operator's own party to the castle.
bool D3ModHeroSiegeOperate(ActorCommonData & tACDGizmo, ActorCommonData * ptACDOperator)
{
    if (!gReady || !ptACDOperator)
    {
        return false;
    }
    if (tACDGizmo.GetActorSNO() == snoDoorActor &&
        WorldCommonGetWorldSNO(tACDGizmo.GetPlace().idSWorld) == snoDoorWorld)
    {
        fprintf(stderr, "hero_siege: door operated gizmo=%u want=%u\n",
                (unsigned)(unsigned long)tACDGizmo.id, (unsigned)(unsigned long)gidTownDoor);
        fflush(stderr);
    }
    if (tACDGizmo.id != gidTownDoor)
    {
        return false;
    }
    return sGo(ptACDOperator->id);
}

// The server's clock (src/mods/hooks.cpp, from SPlayer.cpp).
void D3ModHeroSiegeUpdate()
{
    Run();
}

// As a wave monster dies (the kill hook in patches/X/Server/LuaScript/ScriptEvent.cpp.patch):
// its death is counted once, toward the hero who landed the blow.
void D3ModHeroSiegeOnKill(ACDID idACDVictim, ACDID idACDKiller)
{
    if (!gReady)
    {
        return;
    }
    ActorCommonData * ptVictim = ACDTryToGet(idACDVictim);
    std::lock_guard<std::recursive_mutex> tLock(gRunMutex);
    for (Unit & t : gUnits)
    {
        if (t.idACD != idACDVictim || t.bCredited)
        {
            continue;
        }
        t.bCredited = true;
        gKills++;
        int nSeat = 0;
        const Player * ptKiller = ACDGetControllingPlayer(idACDKiller);
        if (ptKiller)
        {
            nSeat = ptKiller->nControllerIndex + 1;
            if (nSeat >= 1 && nSeat <= 8)
            {
                gKillsBySeat[nSeat - 1]++;
            }
        }
        const std::string sName = ptVictim ? SNOToString(ACTOR_SNO, ptVictim->GetActorSNO()).str() : "monster";
        Say("kill " + std::to_string(gKills) + ": a wave " + std::to_string(t.nWave) + " " + sName +
            " credited to seat " + std::to_string(nSeat) + ", once");
        return;
    }
}

// The slice's few words, in the game's own message system (src/mods/hooks.cpp).
const char * D3ModHeroSiegeString(SNO snoStringList, const char * szLabel)
{
    if (!szLabel)
    {
        return NULL;
    }
    if (strcmp(szLabel, "D3Mod_HeroSiegeWave") == 0)
    {
        return "Monsters are coming through the gate!";
    }
    if (strcmp(szLabel, "D3Mod_HeroSiegeLeaked") == 0)
    {
        return "A monster reached the castle!";
    }
    if (strcmp(szLabel, kLevelArea) == 0 && snoStringList == GlobalSNOGet(GLOBALSNO_STRINGLIST_LEVEL_AREAS))
    {
        return "Hero Siege";  // what the map and the area's label call the castle
    }
    return NULL;
}

// Being there tells the Mods page that the mod is built in (src/mods/mod_rows.h).
extern "C" int d3_mod_hero_siege_built(void)
{
    return 1;
}

// ---- what the playtest bot may ask about the run (hero_siege.h) ----

int D3ModHeroSiegeWorld(void)
{
    return gReady ? (int)kWorldSno : 0;
}

int D3ModHeroSiegeDoor(void)
{
    return (int)gidTownDoor;
}

int D3ModHeroSiegeDoorSno(void)
{
    return (int)snoDoorActor;
}

void D3ModHeroSiegeDoorPos(float * px, float * py)
{
    if (px)
    {
        *px = flDoorX;
    }
    if (py)
    {
        *py = flDoorY;
    }
}

int D3ModHeroSiegeWaves(void)
{
    std::lock_guard<std::recursive_mutex> tLock(gRunMutex);
    return gWaveFired;
}

int D3ModHeroSiegeLeaks(void)
{
    std::lock_guard<std::recursive_mutex> tLock(gRunMutex);
    return gLeaks;
}

int D3ModHeroSiegeKills(void)
{
    std::lock_guard<std::recursive_mutex> tLock(gRunMutex);
    return gKills;
}

void D3ModHeroSiegeStart(int * px, int * py)
{
    *px = (int)gStartX;
    *py = (int)gStartY;
}
