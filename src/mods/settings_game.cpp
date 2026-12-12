// What the game's patched lines need from the mods' settings beyond a value
// (src/compat/d3_mod_settings.h; cmake/DecompSources.cmake).
#include <math.h>
#include <stddef.h>
#include <stdio.h>

extern "C" unsigned long long d3_host_ram_bytes(void);  // src/host/mod_settings.cpp

// The shadow map's size in texels a side (setting shadow_size, at the next start): 1024 (the
// Switch's), 2048 or 4096. Unset, the Graphics mod's Shadows item picks 2048 (on) or 1024.
int D3ModShadowSize()
{
    const int nSize = d3_mod_start_int("shadow_size", -1);
    if (nSize == 1024 || nSize == 2048 || nSize == 4096)
    {
        return nSize;
    }
    return d3_mod_start_has("graphics", "Shadows") ? 2048 : 1024;
}

// The game gives its screen-sized buffers a fixed budget, sized for 1600x900
// (GRAPHICS_PERSISTENT_MEMORY_SIZE, X/Sigma/Memory/SigmaMemory.cpp). It is raised in
// proportion to the render size's pixels (never lowered, and kept under 2 GB, which is as
// far as the heap's 32-bit sizes are known to be safe), and for a shadow map bigger than the
// Switch's 1024: its two 16-bit colour targets (8 bytes a texel) and depth target (4 bytes)
// take 20 MB at 1024, 80 MB at 2048 (128 MB more is given) and 320 MB at 4096 (512 MB more).
size_t D3ModGraphicsBudget()
{
    const unsigned long long kSwitch = 390070272;  // 0x17400000
    unsigned long long budget = kSwitch;
    unsigned long long pixels = static_cast<unsigned long long>(d3_mod_start_dim("render_size", 0, 1600)) *
                                static_cast<unsigned long long>(d3_mod_start_dim("render_size", 1, 900));
    if (pixels > 1440000)
    {
        budget = kSwitch * pixels / 1440000;
    }
    if (budget > 2013265920)
    {
        budget = 2013265920;
    }
    budget = budget / 1048576 * 1048576;
    const int nShadow = D3ModShadowSize();
    if (nShadow >= 4096)
    {
        budget += 536870912;
    }
    else if (nShadow >= 2048)
    {
        budget += 134217728;
    }
    return static_cast<size_t>(budget);
}

// The render size's shape, width over height (1600x900 when unset).
static float sRenderAspect()
{
    return static_cast<float>(d3_mod_start_dim("render_size", 0, 1600)) /
           static_cast<float>(d3_mod_start_dim("render_size", 1, 900));
}

// The game's cameras keep their height of view whatever the screen's shape, so a screen
// taller than 16:9 (16:10, the Steam Deck's) would see less to the sides. A camera drawing the
// whole screen (its shape is the render size's; a UI picture of another shape is left alone)
// gets a taller view instead, as wide as at 16:9. <aFOV> is the vertical angle, in radians.
static const float kWide = 16.0f / 9.0f;

static float sTallFOV(float aFOV, float flAspect)
{
    return 2.0f * atanf(tanf(aFOV * 0.5f) * kWide / flAspect);
}

float D3ModTallFOV(float aFOV, float flAspectRatio)
{
    const float flScreen = sRenderAspect();
    if (flScreen >= kWide - 0.01f || fabsf(flAspectRatio - flScreen) > 0.001f)
    {
        return aFOV;
    }
    return sTallFOV(aFOV, flScreen);
}

// The area around a player that the game loads scenes for (X/Common/SceneCommon.cpp) is a
// camera's view at a fixed 1366x768. It takes the render size's shape when that is wider, and
// the taller view when it is taller, so nothing at the screen's edges is left unloaded.
float D3ModSceneView(float & aFOV, float flAspectRatio)
{
    const float flScreen = sRenderAspect();
    if (flScreen > flAspectRatio)
    {
        return flScreen;
    }
    if (flScreen < kWide - 0.01f)
    {
        aFOV = sTallFOV(aFOV, flScreen);
    }
    return flAspectRatio;
}

// The menus' backdrop camera (X/Client/Battlenet/Subsystems/FrontendBackgroundCameraManager.cpp):
// on a wider screen, 16:9's width of view (a narrower vertical angle, so the painted scene
// fills the screen), zoomed in at most 1.6 times so the hero's head stays in at 32:9; on a
// taller one the game's own angle, undoing D3ModTallFOV's change.
float D3ModMenuFOV(float aFOV, float flAspectRatio)
{
    if (flAspectRatio > kWide + 0.01f)
    {
        return sTallFOV(aFOV, fminf(flAspectRatio, kWide * 1.6f));
    }
    if (D3ModTallFOV(aFOV, flAspectRatio) != aFOV)
    {
        return 2.0f * atanf(tanf(aFOV * 0.5f) * flAspectRatio / kWide);
    }
    return aFOV;
}

// The most the textures' cache (the GPU heap, X/Client/Gfx/NX64/NX64NVNCore.cpp) may hold
// (issue 304). The Switch's 1.18 GB filled up with the PS4's textures (the PS4's data,
// D3_NO_SWITCH, or the PS4 pack's Textures part), and each texture that did not fit then
// purged the cache one texture at a time: 100 to 170 ms of the frames after a change of act. 3 GB
// held every texture of a run from New Tristram through a rift, Act II and Act V and back to
// Act II with no purge; the heap takes memory only as it fills, so the cost is what is cached:
// about 1 GB more on that run. A PC with more memory may cache more, for longer sessions across
// more areas: 3 GB below 24 GB of memory (16 GB PCs, the Steam Deck), a fifth of it from there,
// up to 6 GB (at 32 GB); never more than a fifth of the memory, nor less than the Switch's
// amount. The setting texture_cache (Options > Video > Texture cache, at the next start) picks
// another: 0 (Fixed) 3 GB whatever the memory, 1 to 64 that many GB; unset or -1 is the above. The
// amount is logged once ("textures: cache up to ..."). Phones and tablets keep the Switch's
// amount.
size_t D3ModTextureCacheBudget()
{
    const unsigned long long kSwitch = 0x49c00000ULL;
#if (defined(D3_NO_SWITCH) || defined(D3_PS4_TEXTURES)) && !defined(__ANDROID__) && !defined(D3_IOS)
    static unsigned long long s_ullBudget;
    if (!s_ullBudget)
    {
        const unsigned long long kGB = 1ULL << 30;
        const unsigned long long ullRam = d3_host_ram_bytes();
        const int nSetting = d3_mod_start_int("texture_cache", -1);
        unsigned long long ullBudget = 3 * kGB;
        if (nSetting == 0)
        {
            ullBudget = 3 * kGB;
        }
        else if (nSetting > 0 && nSetting <= 64)
        {
            ullBudget = static_cast<unsigned long long>(nSetting) * kGB;
        }
        else if (ullRam)
        {
            ullBudget = ullRam >= 24 * kGB ? ullRam / 5 : 3 * kGB;
            ullBudget = ullBudget < 6 * kGB ? ullBudget : 6 * kGB;
            ullBudget = ullBudget < ullRam / 5 ? ullBudget : ullRam / 5;
            ullBudget = ullBudget > kSwitch ? ullBudget : kSwitch;
        }
        fprintf(stderr, "textures: cache up to %.1f GB (%.0f GB of memory)\n", ullBudget / double(kGB),
                ullRam / double(kGB));
        s_ullBudget = ullBudget;
    }
    return static_cast<size_t>(s_ullBudget);
#else
    return static_cast<size_t>(kSwitch);
#endif
}
