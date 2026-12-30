// Tests the Dual class pick file: reading a player's hand-edited lines, writing what the game
// chose, and the class names. No game build needed (any C++17 compiler):
//   c++ -std=c++17 -I src tools/test_dual_class.cpp -o /tmp/test_dual_class && /tmp/test_dual_class
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "mods/dual_class_save.h"

using namespace D3DualClassSave;

#ifdef _WIN32
// The port replaces a file it is about to overwrite without unlinking the good copy first
// (src/mods/hideout_save.h). The test does the same with the Win32 call.
#include <windows.h>
extern "C" int d3_replace_file_win32(const char * szTemp, const char * szFile)
{
    return MoveFileExA(szTemp, szFile, MOVEFILE_REPLACE_EXISTING) ? 1 : 0;
}
#else
#include <sys/stat.h>
#endif

static int g_nFails;

static void Check(bool bOk, const char * szWhat)
{
    printf("%-52s %s\n", szWhat, bOk ? "ok" : "FAIL");
    if (!bOk)
    {
        g_nFails++;
    }
}

static uint64_t Hero(const char * szLine)
{
    uint64_t uHeroId = 0;
    Pick tPick;
    return ParseLine(szLine, uHeroId, tPick) ? uHeroId : 0;
}

static Pick Parsed(const char * szLine)
{
    uint64_t uHeroId = 0;
    Pick tPick;
    if (!ParseLine(szLine, uHeroId, tPick))
    {
        tPick.nClass = -99;
    }
    return tPick;
}

int main()
{
#ifdef _WIN32
    char szDir[MAX_PATH];
    snprintf(szDir, sizeof szDir, "%s\\d3_dual_class_test", getenv("TMP") ? getenv("TMP") : ".");
    CreateDirectoryA(szDir, NULL);
    const std::string sFile = std::string(szDir) + "\\dual_class.txt";
#else
    const std::string sFile = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/d3_dual_class_test.txt";
#endif

    // What a line has to say: the hero id in the hex the save names it with, a class the game has,
    // and a passive power that may be left out.
    Check(Hero("a18a252b2d2225fd = witchdoctor") == 0xa18a252b2d2225fdull, "hero id reads from its hex");
    Check(Parsed("a18a252b2d2225fd = witchdoctor").nClass == 3, "class name reads (witchdoctor)");
    Check(Parsed("deadbeef = WIZARD 471").nClass == 2, "class name reads any case");
    Check(Parsed("deadbeef = wizard 471").uPassivePower == 471, "passive power reads when given");
    Check(Parsed("deadbeef = wizard").uPassivePower == 0, "no passive means none chosen");
    Check(Parsed("deadbeef=monk").nClass == 4, "spaces around = are optional");

    // The numbers are the game's own (X/Common/GameSwig.h: witchdoctor 3, monk 4), not a menu order.
    // A name has to land on the class the rest of the game means by that number, both ways.
    Check(Parsed("1 = demonhunter").nClass == 0 && Parsed("1 = barbarian").nClass == 1 &&
              Parsed("1 = wizard").nClass == 2 && Parsed("1 = witchdoctor").nClass == 3 &&
              Parsed("1 = monk").nClass == 4 && Parsed("1 = crusader").nClass == 5 &&
              Parsed("1 = necromancer").nClass == 6,
          "every class name reads to the game's own class number");
    Check(std::string(ClassNameOf(3)) == "witchdoctor" && std::string(ClassNameOf(4)) == "monk",
          "and a class number names back the class it means");
    Check(Hero("A18A252B2D2225FD = monk") != 0, "id hex reads any case");

    // A hand edit that says something the game can't use must not lose the rest of the file.
    Check(Hero("zz = barbarian") == 0, "an id that is not hex is skipped");
    Check(Hero("a18a252b2d2225fd = paladin") == 0, "a class the game lacks is skipped");
    Check(Hero("0 = barbarian") == 0, "hero id 0 is not a hero");
    Check(Hero("# a18a252b2d2225fd = barbarian") == 0, "a commented line is skipped");
    Check(Hero("") == 0, "a blank line is skipped");
    Check(Hero("nonsense") == 0, "a line with no = is skipped");

    // The names the file writes are the names it reads, both ways, for all seven classes.
    bool bNamesRoundTrip = true;
    for (int i = 0; i < kClasses; i++)
    {
        if (ClassOfName(ClassNameOf(i)) != i)
        {
            bNamesRoundTrip = false;
        }
    }
    Check(bNamesRoundTrip, "all seven class names read back as the class they name");
    Check(ClassOfName(ClassNameOf(-1)) == -1 && ClassOfName(NULL) == -1, "no class has no name");

    // Write what the game chose, read it back: ids, classes and passives survive the file.
    Picks mapPicks;
    mapPicks[0xa18a252b2d2225fdull] = Pick{4, 0};
    mapPicks[0x1234ull] = Pick{3, 9876543210ull};
    Check(Save(sFile, mapPicks), "the picks file is written");
    Picks mapBack;
    Check(Load(sFile, mapBack), "the picks file is read");
    Check(mapBack.size() == 2, "both heroes are back");
    Check(mapBack[0xa18a252b2d2225fdull].nClass == 4 && mapBack[0xa18a252b2d2225fdull].uPassivePower == 0,
          "the pick without a passive comes back without one");
    Check(mapBack[0x1234ull].nClass == 3 && mapBack[0x1234ull].uPassivePower == 9876543210ull,
          "the chosen passive comes back as the same power");
    Check(mapBack.count(0x9999ull) == 0, "a hero that never chose is not in the file");

    // A file a player edited by hand, and a file that isn't there at all.
    const std::string sEdited = sFile + ".edited";
    std::string sText = "# Dual class picks\nffff = barbarian\n1234 = monk 55\nnot a line\n";
    Check(D3HideoutSave::WriteText(sEdited, sText), "a hand-edited file is written");
    Picks mapEdited;
    Check(Load(sEdited, mapEdited) && mapEdited.size() == 2, "a hand-edited file reads, junk line skipped");
    Check(mapEdited[0x1234ull].uPassivePower == 55, "the hand-written passive is kept");
    Picks mapNone;
    Check(!Load(sFile + ".missing", mapNone), "a file that is not there says so");

    printf("%s (%d)\n", g_nFails ? "FAILED" : "pass", g_nFails);
    return g_nFails ? 1 : 0;
}
