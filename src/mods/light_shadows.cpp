// Light shadows (setting light_shadows, 0 to 1, off unless set): the game's point lights, such as
// torches, candles and the hero's own light, cast short shadows. (Spells give off no point lights
// in the console data: they would need lights of their own to cast shadows.)
//
// Diablo III lights each draw with a list of the lights near it, and only the sun casts shadows
// (one shadow map round the hero, SubObjectGfx.cpp). A light here has no shadow map: the renderer
// (d3_light_shadows: src/gfx/vulkan/vk_post.cpp DrawLightShadows, src/gfx/metal/nvn_metal.mm) steps
// through the depth buffer from each pixel towards each of the brightest lights on screen, and
// where something stands in the way takes off roughly the share of the pixel's light that light
// gave it (worked out from its distance, radius, colour and the surface's facing). Screen-space,
// so a shadow is short and only something on screen can cast one.
//
// CGame.cpp's sSceneDraw calls D3ModLightShadows once the solid world and the sky are drawn and
// before anything see-through (patches/X/Client/CGame.cpp.patch): spell effects, ground warnings,
// auras, damage numbers and the HUD are drawn over the darkened world as they are, so the shadows
// never hide what a fight needs to show.
//
// D3_LIGHT_SHADOWS_LOG=1 writes the lights chosen to d3.log every 2 seconds.
// D3_LIGHT_SHADOWS_TUNE="length thickness" changes how far a shadow reaches and how thick an
// object is taken to be (world units; 12 and 2.5 unless set).
#include "X/Client/Camera/Camera.h"
#include "X/Client/Gfx/Gfx.h"
#include "X/Client/RWindow.h"
#include "X/Sigma/Math/Matrix.h"
#include "X/Sigma/Math/Rect.h"
#include "X/Sigma/RGBAColor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

const Camera & CameraManagerGetCamera(const int32 nCameraIndex);   // X/Client/Camera/CameraManager.cpp
extern "C" int d3_lights_for_shadows(float * pflOut, int nMax);      // patches/X/Client/Lights.cpp.patch

// Shared with the renderers (src/gfx/vulkan/vk_post.h d3post::LightShadows, src/gfx/metal/nvn_metal.mm;
// keep them in step).
struct D3LightShadows
{
    float proj[4];          // the projection's _11, _22, _33 (times _34's sign) and _43, as the picture filters'
    int width, height;      // the part of the depth buffer the 3D picture used
    float strength;         // 0 to 1, or up to 3 for a stronger look: more of each light taken off,
                            // falling off more slowly, and shadows half as long again
    float length;           // how far a shadow reaches, in world units
    float thickness;        // how thick something in the depth buffer is taken to be
    int count;              // lights below, 0 to 4
    float light[4][4];      // view space (x right, y up, z the distance ahead), radius
    float color[4][3];      // the light's colour and brightness, 0 to 2
};
extern "C" __attribute__((weak)) void d3_light_shadows(const D3LightShadows * ptShadows);

// Spell glow (setting spell_glow, 0 to 2, off unless set): the light spell effects, fire and other
// see-through glows give off brightens the ground, walls and monsters round them. Nothing in the
// game's data says where that light is or what colour (spells have no lights of their own), so it is
// taken from the picture: the renderer keeps what the see-through layers added to the scene (the
// picture after them less a copy from before), a quarter size and blurred wide, and the next frame
// brightens the solid world by it, in its colour, before those layers are drawn again: the effects
// themselves, ground warnings and the HUD are not changed. Shared with the renderers
// (src/gfx/vulkan/vk_post.h d3post::SpellGlow, src/gfx/metal/nvn_metal.mm).
struct D3SpellGlow
{
    float proj[4];
    int width, height;
    float strength;
};
extern "C" __attribute__((weak)) void d3_spell_glow(const D3SpellGlow * ptGlow, int nPhase);

// Light fog (setting light_fog, 0 to 2, off unless set): the air round torches, lanterns, candles
// and other lights near the hero glows softly in their colour, as in a dusty or smoky room. The
// renderer works out, for each pixel, how much of the ray from the eye to the surface passes through
// each light's sphere (a closed form, no steps) and adds that light. Drawn once the see-through layers
// are, so effects and the world alike are seen through it; it only adds light, so nothing is hidden.
// Same lights as the shadows (D3LightShadows, strength: the fog's), without the hero's own.
extern "C" __attribute__((weak)) void d3_light_fog(const D3LightShadows * ptFog);

// Bounce light (setting ssgi, 0 to 2, off unless set): the light the solid world gives off lights
// what is round it: a lit red carpet tints the wall beside it, a bright floor lifts what stands on
// it, a corner away from the light gets a little of the room's colour. Screen-space global
// illumination: the renderer gathers, at half size, the colour of points of the picture round each
// pixel that face it, smooths that over pixels at about the same distance, and brightens each
// surface by it in its own colour. Drawn once the solid world is, before the shadows; settings as
// the spell glow's (D3SpellGlow, strength the bounce's).
extern "C" __attribute__((weak)) void d3_bounce_light(const D3SpellGlow * ptBounce);
// The same picture once the see-through layers are drawn, for the next frame's bounce: some of what
// they hold (the rift obelisk) is in the depth from the start but not in the colour the bounce is
// gathered from, and would reflect the lit ground behind it onto the ground round it.
extern "C" __attribute__((weak)) void d3_bounce_light_drawn(const D3SpellGlow * ptBounce);

namespace {

const int kMost = 4;
unsigned sgnSeen = ~0u;
float sgflStrength;
float sgflGlow;
float sgflFog;
float sgflBounce;
float sgflLength = 12.0f, sgflThickness = 2.5f;
// What the renderers' gather is multiplied by at ssgi 1. The scene's colours are dark (a lit dungeon
// wall is about 0.15), so the gather alone lifts a surface by only 1 to 3%, less than a torch flickers.
const float kBounceGain = 10.0f;

void sReadSettings()
{
    const unsigned n = d3_mod_generation();
    if (n == sgnSeen)
    {
        return;
    }
    sgnSeen = n;
    float fl = d3_mod_float("light_shadows", 0.0f);
    sgflStrength = fl < 0 ? 0 : fl > 3 ? 3 : fl;      // above 1: stronger and longer (see D3LightShadows)
    fl = d3_mod_float("spell_glow", 0.0f);
    sgflGlow = fl < 0 ? 0 : fl > 4 ? 4 : fl;
    fl = d3_mod_float("light_fog", 0.0f);
    sgflFog = fl < 0 ? 0 : fl > 4 ? 4 : fl;
    fl = d3_mod_float("ssgi", 0.0f);
    sgflBounce = fl < 0 ? 0 : fl > 4 ? 4 : fl;
    if (const char * sz = getenv("D3_LIGHT_SHADOWS_TUNE"))
    {
        float flLength, flThickness;
        if (sscanf(sz, "%f %f", &flLength, &flThickness) == 2 && flLength > 0 && flThickness > 0)
        {
            sgflLength = flLength;
            sgflThickness = flThickness;
        }
    }
    fprintf(stderr, "light shadows: %.2f (reach %.1f, thickness %.1f), spell glow %.2f, light fog %.2f\n", sgflStrength, sgflLength,
            sgflThickness, sgflGlow, sgflFog);
    fprintf(stderr, "bounce light: %.2f\n", sgflBounce);
}

struct Pick
{
    float view[4];
    float color[3];
    float fromHero;
    float score;
};

}  // namespace

namespace {

// Up to four lights for the shadows (bFog false) or the light fog (true) into t; false when none.
// The fog leaves out the hero's own light (it would fog the hero) and looks further from the hero.
bool sPick(RWindow & tRWindow, const IRect2D & rectRender, bool bFog, float flStrength, D3LightShadows & t)
{
    const Camera & tCamera = CameraManagerGetCamera(tRWindow.GetCameraIndex());
    const Matrix4x4 & v = tCamera.mView;
    const Matrix4x4 & m = tCamera.mProjection;
    // The distance ahead is z times _34 (1 or -1), as the picture filters' depth (src/mods/filters.cpp).
    const float flZSign = m._34 < 0 ? -1.0f : 1.0f;

    static float s_aflLights[256 * 8];
    const int nLights = d3_lights_for_shadows(s_aflLights, 256);
    Pick atPicks[kMost];
    int nPicks = 0;
    for (int i = 0; i < nLights; i++)
    {
        const float * pfl = s_aflLights + i * 8;
        float flRadius = pfl[3];
        const float r = pfl[4], g = pfl[5], b = pfl[6];
        const float flBright = 0.3f * r + 0.59f * g + 0.11f * b;
        const float flFromHero = pfl[7];
        // A light filling a whole area (an outdoor fill, a huge glow) would shadow everything
        // it reaches with the same long shadows: left to the sun's. At strong and strongest the
        // hero's own light (wide, dim, carried with the hero) is let in with a shorter reach, so
        // monsters and things round the hero throw shadows away from it.
        // Its colour is often a dim night tint, so it gets a fixed, plain strength instead; and
        // its radius goes to the shader negative, so the hero's own body is never taken to
        // block it (that would put a black patch round the hero's feet).
        const bool bHero = !bFog && flStrength > 1.0f && flFromHero >= 0 && flFromHero < 12.0f && flRadius > 25.0f;
        if (bFog && flFromHero >= 0 && flFromHero < 12.0f && flRadius > 25.0f)
        {
            continue;       // the hero's own light: fog round the hero would hide them
        }
        if (bHero && flRadius > 40.0f)
        {
            flRadius = 40.0f;
        }
        if (flRadius < 1.0f || flRadius > 60.0f || flBright < 0.05f)
        {
            continue;
        }
        // Lights well away from the hero (down a stairwell, in the next room) light little of what a
        // fight shows and are often hidden behind the floor the hero stands on.
        if (flFromHero > (bFog ? 90.0f : 60.0f))
        {
            continue;
        }
        const float x = pfl[0], y = pfl[1], z = pfl[2];
        Pick t;
        t.fromHero = flFromHero;
        t.view[0] = x * v._11 + y * v._21 + z * v._31 + v._41;
        t.view[1] = x * v._12 + y * v._22 + z * v._32 + v._42;
        t.view[2] = (x * v._13 + y * v._23 + z * v._33 + v._43) * flZSign;
        t.view[3] = flRadius;
        // Off screen by more than its radius: it lights nothing seen.
        if (t.view[2] + flRadius < 0.5f)
        {
            continue;
        }
        const float flAhead = t.view[2] > 0.5f ? t.view[2] : 0.5f;
        const float flSx = t.view[0] * m._11 / flAhead, flSy = t.view[1] * m._22 / flAhead;
        const float flMargin = flRadius * (m._11 > m._22 ? m._11 : m._22) / flAhead;
        if (fabsf(flSx) > 1.0f + flMargin || fabsf(flSy) > 1.0f + flMargin)
        {
            continue;
        }
        const float flMost = r > g ? (r > b ? r : b) : (g > b ? g : b);
        const float flScale = flMost > 2.0f ? 2.0f / flMost : 1.0f;
        t.color[0] = r * flScale;
        t.color[1] = g * flScale;
        t.color[2] = b * flScale;
        if (bHero)
        {
            t.color[0] = t.color[1] = t.color[2] = 0.6f;
            t.view[3] = -flRadius;
        }
        // Bright, wide lights near the hero and the middle of the picture first.
        const float flCentre = 1.0f / (1.0f + flSx * flSx + flSy * flSy);
        const float flNear = flFromHero < 0 ? 1.0f : 1.0f / (1.0f + flFromHero * flFromHero * (1.0f / (30.0f * 30.0f)));
        t.score = (bHero ? 0.6f : flBright) * (flRadius < 25.0f ? flRadius : 25.0f) * flCentre * flNear;
        int nAt = nPicks < kMost ? nPicks++ : kMost;
        while (nAt > 0 && atPicks[nAt - 1].score < t.score)
        {
            if (nAt < kMost)
            {
                atPicks[nAt] = atPicks[nAt - 1];
            }
            nAt--;
        }
        if (nAt < kMost)
        {
            atPicks[nAt] = t;
        }
    }

    static const bool s_bLog = getenv("D3_LIGHT_SHADOWS_LOG") && *getenv("D3_LIGHT_SHADOWS_LOG") == '1';
    static time_t s_tLogged;
    if (s_bLog && !bFog && time(nullptr) - s_tLogged >= 2)
    {
        s_tLogged = time(nullptr);
        fprintf(stderr, "light shadows: %d point lights, %d chosen\n", nLights, nPicks);
        for (int i = 0; i < nPicks; i++)
        {
            const Pick & t = atPicks[i];
            fprintf(stderr, "  view %.1f %.1f %.1f radius %.1f colour %.2f %.2f %.2f from hero %.1f score %.2f\n", t.view[0], t.view[1],
                    t.view[2], t.view[3], t.color[0], t.color[1], t.color[2], t.fromHero, t.score);
        }
    }
    if (!nPicks)
    {
        return false;
    }

    t = D3LightShadows{};
    t.proj[0] = m._11;
    t.proj[1] = m._22;
    t.proj[2] = m._34 < 0 ? -m._33 : m._33;
    t.proj[3] = m._43;
    t.width = rectRender.right - rectRender.left;
    t.height = rectRender.bottom - rectRender.top;
    t.strength = flStrength;
    t.length = flStrength > 1 ? sgflLength * 1.5f : sgflLength;
    t.thickness = sgflThickness;
    t.count = nPicks;
    for (int i = 0; i < nPicks; i++)
    {
        memcpy(t.light[i], atPicks[i].view, sizeof t.light[i]);
        memcpy(t.color[i], atPicks[i].color, sizeof t.color[i]);
    }
    return true;
}

void sShadows(RWindow & tRWindow, const IRect2D & rectRender)
{
    D3LightShadows t;
    if (sgflStrength > 0 && d3_light_shadows && sPick(tRWindow, rectRender, false, sgflStrength, t))
    {
        d3_light_shadows(&t);
    }
}

// The spell glow's settings for this frame.
bool sGlow(RWindow & tRWindow, const IRect2D & rectRender, D3SpellGlow & tGlow, float flStrength)
{
    if (flStrength <= 0)
    {
        return false;
    }
    const Matrix4x4 & m = CameraManagerGetCamera(tRWindow.GetCameraIndex()).mProjection;
    tGlow = D3SpellGlow{};
    tGlow.proj[0] = m._11;
    tGlow.proj[1] = m._22;
    tGlow.proj[2] = m._34 < 0 ? -m._33 : m._33;
    tGlow.proj[3] = m._43;
    tGlow.width = rectRender.right - rectRender.left;
    tGlow.height = rectRender.bottom - rectRender.top;
    tGlow.strength = flStrength;
    return true;
}

}  // namespace

// Called by sSceneDraw (patches/X/Client/CGame.cpp.patch) once the solid world and the sky are drawn.
void D3ModLightShadows(RWindow & tRWindow, const IRect2D & rectRender)
{
    sReadSettings();
    if (tRWindow.GetRWindowID() != RWindowMainWindow)
    {
        return;
    }
    D3SpellGlow tGlow;
    if (sgflBounce > 0 && d3_bounce_light && sGlow(tRWindow, rectRender, tGlow, sgflBounce * kBounceGain))
    {
        d3_bounce_light(&tGlow);
    }
    sShadows(tRWindow, rectRender);
    if (sgflGlow > 0 && d3_spell_glow && sGlow(tRWindow, rectRender, tGlow, sgflGlow))
    {
        d3_spell_glow(&tGlow, 0);
    }
}

// Called by sSceneDraw once the see-through layers (spell effects, fire, glows) are drawn.
void D3ModSpellGlowCapture(RWindow & tRWindow, const IRect2D & rectRender)
{
    if (tRWindow.GetRWindowID() != RWindowMainWindow)
    {
        return;
    }
    D3SpellGlow tGlow;
    if (sgflGlow > 0 && d3_spell_glow && sGlow(tRWindow, rectRender, tGlow, sgflGlow))
    {
        d3_spell_glow(&tGlow, 1);
    }
    if (sgflBounce > 0 && d3_bounce_light_drawn && sGlow(tRWindow, rectRender, tGlow, sgflBounce * kBounceGain))
    {
        d3_bounce_light_drawn(&tGlow);
    }
    // After the glow is taken, so the fog's light is not counted as a spell's.
    D3LightShadows tFog;
    if (sgflFog > 0 && d3_light_fog && sPick(tRWindow, rectRender, true, sgflFog, tFog))
    {
        d3_light_fog(&tFog);
    }
}

// HDR (setting hdr, at the next start, off unless set): the scene is drawn in 16-bit float colour
// (patches/X/Client/RWindow.cpp.patch), so light that adds up past white is kept; here, once the
// scene and its outlines are drawn and before FXAA, the copy to the screen and the HUD
// (CGame.cpp.patch), the renderer eases it back under white (post/tone.frag): unchanged up to the
// knee, then each pixel's brightest channel curves towards white, hue kept. HDR output (setting
// hdr_output) draws the scene the same way, but curves towards the monitor's peak. Shared with the
// renderers (keep in step).
struct D3ToneMap
{
    int width, height;
    float knee;
};
extern "C" __attribute__((weak)) void d3_tone_map(const D3ToneMap * ptTone);

void D3ModToneMap(RWindow & tRWindow, const IRect2D & rectRender)
{
    static const bool s_bOn = d3_mod_start_int("hdr", 0) > 0 || d3_mod_start_int("hdr_output", 0) > 0;
    if (!s_bOn || !d3_tone_map || tRWindow.GetRWindowID() != RWindowMainWindow)
    {
        return;
    }
    D3ToneMap t;
    t.width = rectRender.right - rectRender.left;
    t.height = rectRender.bottom - rectRender.top;
    t.knee = 0.8f;
    d3_tone_map(&t);
}

// HDR output: the game's bloom and colour correction (PostFX.cpp PostFXDraw) keep their result under
// white, so the light past it is taken off their source before them (`bBefore`) and given back to
// their result after (d3_hold_light, src/gfx/vulkan/nvn_vulkan.cpp).
extern "C" __attribute__((weak)) int d3_hold_light(const D3ToneMap * ptTone, int nPhase);

// X/Client/Gfx/Gfx.cpp, not in its header.
void GfxGetRenderTargets(RenderTarget * ptRenderTargets);
void GfxSetRenderTargets(const RenderTarget * ptRenderTargets);
SNO GfxGetDepthTarget();
void GfxSetDepthTarget(const SNO sno);
void GfxSetRenderAndDepthTarget(const SNO snoRenderTarget, const SNO snoDepthTarget, const CubeMapFace eCubeMapFace);
void GfxRenderClear(BOOL fClearTarget, BOOL fClearZBuffer, BOOL fClearStencilBuffer, const RGBAColor & rgbaTargetColor);
void GfxViewportSet(const IRect2D & rectViewport);
void GfxViewportScaleBiasGet(Vector4D & vScaleBias);
void GfxViewportScaleBiasSet(const Vector4D & vScaleBias);

void D3ModHoldLight(RWindow & tRWindow, const IRect2D & rectRender, SNO snoSource, SNO snoDest, bool bBefore)
{
    static const bool s_bOn = d3_mod_start_int("hdr_output", 0) > 0;
    if (!s_bOn || !d3_hold_light || tRWindow.GetRWindowID() != RWindowMainWindow)
    {
        return;
    }
    static bool s_bHeld;
    if (!bBefore && !s_bHeld)
    {
        return;
    }
    D3ToneMap t;
    t.width = rectRender.right - rectRender.left;
    t.height = rectRender.bottom - rectRender.top;
    t.knee = 0.0f;
    RenderTarget tTargets[2];
    GfxGetRenderTargets(tTargets);
    const SNO snoDepth = GfxGetDepthTarget();
    Vector4D vScaleAndBias;
    GfxViewportScaleBiasGet(vScaleAndBias);
    // (A clear of nothing hands the renderer the target just set, which otherwise waits for a draw.)
    GfxSetRenderAndDepthTarget(bBefore ? snoSource : snoDest, SNO_NONE, CUBEMAPFACE_POSX);
    GfxRenderClear(FALSE, FALSE, FALSE, crgbaBlack);
    if (bBefore)
    {
        s_bHeld = d3_hold_light(&t, 0) != 0;
    }
    else
    {
        d3_hold_light(&t, 1);
        if (snoSource != snoDest)
        {
            GfxSetRenderAndDepthTarget(snoSource, SNO_NONE, CUBEMAPFACE_POSX);
            GfxRenderClear(FALSE, FALSE, FALSE, crgbaBlack);
            d3_hold_light(&t, 2);
        }
    }
    GfxSetRenderTargets(tTargets);
    GfxSetDepthTarget(snoDepth);
    GfxViewportSet(rectRender);
    GfxViewportScaleBiasSet(vScaleAndBias);
}
