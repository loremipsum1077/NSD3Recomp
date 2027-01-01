// What the monitor under the game's window does with HDR, for HDR output (setting hdr_output).
#pragma once

struct D3HdrDisplay
{
    int on;             // 1: HDR is on for that monitor; 0: off; -1: not known (not Windows)
    float peak;         // the brightest it says it shows, in nits; 0: not known
    float white;        // the brightness Windows gives SDR windows there, in nits; 0: not known
};

// Cheap enough to call every frame: looked at once a second, and Windows is asked again only when
// the window is on another monitor or the displays' settings changed.
D3HdrDisplay d3_hdr_display();
