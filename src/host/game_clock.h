// The client's clock above 60 frames a second (issue 247; game_clock.cpp says how).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Once a frame, from AppIdle (X/Common/Game.cpp, patched in cmake/DecompSources.cmake):
// <now> is the game clock (3000 ticks a second), <smoothed> the game's own smoothing of it.
// Returns the time the client is given.
unsigned long long d3_game_clock(unsigned long long now, unsigned long long smoothed);
// From sClientCheckClock (X/Client/CGame.cpp): the predicted server time is <error> ticks off
// after <ticks> client ticks.
void d3_game_clock_check(float error, unsigned ticks);
// The frame log's "clock:" line for the frames since the last call, without a newline; 0 when
// there were none. Any thread.
int d3_game_clock_line(char * out, unsigned long size);
// Issue 304 (game_pause.cpp): the game's time stops while the main thread is stuck in a game this
// process hosts alone. GameClockGetTime asks d3_game_pause_time; AppIdle calls
// d3_game_pause_frame once a frame. d3_game_pause_line is the frame log's addition to the
// "clock:" line ("" when the world did not wait), and starts its counts afresh.
unsigned d3_game_pause_time(unsigned raw);
void d3_game_pause_frame(unsigned raw, int pausable);
int d3_game_pause_line(char * out, unsigned long size);
// Nonzero for a moment after a loading screen lifts in such a game: sClientCheckClock then sets
// the predicted server time to the server's at once instead of slewing it.
int d3_game_pause_snap(void);

#ifdef __cplusplus
}
#endif
