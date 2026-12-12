// Issue 304: the world waits while the main thread is stuck.
//
// In a game this process hosts alone (single player or local co-op), the server runs on its own
// thread and the client on the main thread, and both take their time from GameClockGetTime
// (X/Common/Game.cpp). When the client's frame stalls (loading the files for a new area, say)
// the server keeps going. After a stall of 1 to 1.5 s the client's clock slips
// (sSlipTheClock, X/Client/CGame.cpp) and the predicted server time trails the server's by 60
// to 90 ticks, which sClientCheckClock closes at up to 4 times speed: the world races for a
// second or two after the load.
//
// Here the time GameClockGetTime gives every thread stops moving once the main thread has not
// finished a frame for kHoldAfter, and the stalled time is taken out of the game's time when
// the main thread comes back, so the client and the server both see a short step (at most
// kHoldAfter) and carry on at normal speed. Monsters do not act while the picture is stuck.
// Only while the client is in a game with no loading screen up (a loading screen's waits may
// need the server to go on) and every player in it is on this machine (a single player game is
// hosted as a network game; with a player from elsewhere the server's time must go on), and for
// at most kMaxHold of one stall, so a wait on the server that was not foreseen costs at most
// that long.
//
// D3_STALL_PAUSE=0 when starting the game turns it off; D3_STALL_PAUSE=<ms> sets kHoldAfter.
#include "host/game_clock.h"

#include <stdio.h>
#include <stdlib.h>

#include <mutex>

namespace {

const unsigned kTicksPerSecond = 3000;              // the game clock's ticks (SigmaGetGameClockTicks)
const unsigned kMaxHold = 5 * kTicksPerSecond;     // the longest one stall is held

unsigned HoldAfter()
{
    static const unsigned hold = [] {
        const char * env = getenv("D3_STALL_PAUSE");
        const int ms = env && *env ? atoi(env) : 250;
        return ms > 0 ? (unsigned)ms * kTicksPerSecond / 1000 : 0u;
    }();
    return hold;
}

std::mutex & g_lock = *new std::mutex;
bool g_started = false;
bool g_pausable = false;    // at the main thread's last frame: a local game, no loading screen
unsigned g_lastFrame = 0;   // the raw clock at the main thread's last frame
unsigned g_offset = 0;      // ticks taken out of the game's time so far

// Frame log counts (since the last d3_game_pause_line).
unsigned g_pauses = 0;
double g_pausedMs = 0;
double g_longestMs = 0;

// Ticks of the current stall that are held, for a raw clock reading <raw>.
unsigned HeldLocked(unsigned raw)
{
    const unsigned hold = HoldAfter();
    if (!g_started || !g_pausable || hold == 0)
    {
        return 0;
    }
    const int since = (int)(raw - g_lastFrame);     // (the clock is 32 bits: by difference)
    if (since <= (int)hold)
    {
        return 0;
    }
    const unsigned over = (unsigned)since - hold;
    return over < kMaxHold ? over : kMaxHold;
}

} // namespace

// GameClockGetTime (patched): the game's time for a raw clock reading, any thread.
extern "C" unsigned d3_game_pause_time(unsigned raw)
{
    std::lock_guard<std::mutex> hold(g_lock);
    return raw - g_offset - HeldLocked(raw);
}

// The main thread, once a frame before it reads the clock (patched into AppIdle): <pausable>
// when the client is in a game this process hosts alone, with no loading screen up.
extern "C" void d3_game_pause_frame(unsigned raw, int pausable)
{
    std::lock_guard<std::mutex> hold(g_lock);
    const unsigned held = HeldLocked(raw);
    if (held > 0)
    {
        g_offset += held;
        const double ms = held * 1000.0 / kTicksPerSecond;
        g_pauses++;
        g_pausedMs += ms;
        g_longestMs = ms > g_longestMs ? ms : g_longestMs;
        static const bool log = [] {
            const char * env = getenv("D3_STALL_PAUSE_LOG");
            return env && *env && atoi(env) != 0;
        }();
        if (log)
        {
            fprintf(stderr, "clock: the world waited %.0f ms for a stalled frame\n", ms);
        }
    }
    g_started = true;
    g_lastFrame = raw;
    g_pausable = pausable != 0;
}

// For the frame log: "; the world waited for 2 stalled frames (1180 ms, longest 1050 ms)", or
// "" when it did not.
extern "C" int d3_game_pause_line(char * out, unsigned long size)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (size == 0)
    {
        return 0;
    }
    out[0] = 0;
    if (g_pauses == 0)
    {
        return 0;
    }
    snprintf(out, size, "; the world waited for %u stalled frame%s (%.0f ms, longest %.0f ms)", g_pauses,
             g_pauses == 1 ? "" : "s", g_pausedMs, g_longestMs);
    g_pauses = 0;
    g_pausedMs = g_longestMs = 0;
    return 1;
}
