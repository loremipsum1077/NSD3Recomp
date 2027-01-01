// Passes the Vulkan renderer draws over the game's picture (src/gfx/vulkan/vk_post.cpp):
// AMD FidelityFX FSR 1 upscaling (EASU) and sharpening (RCAS) when the picture is shown, and
// the picture filters (src/mods/filters.cpp: looks, ambient occlusion, fog, outlines) before
// the HUD is drawn. Kept apart from nvn_vulkan.cpp so that it can be tried on its own
// (tools/vk_post_test.cpp), with its own Vulkan functions.
#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

namespace d3post {

// An image the passes read: in the GENERAL layout, with a view for sampling (no swizzle).
struct Source
{
    VkImage image;
    VkImageView view;
    VkFormat format;
    int width, height;
};

// The picture filters' settings, as src/mods/filters.cpp passes them (D3SceneFilters).
struct Filters
{
    int look;
    float strength;
    float vignette, grain, fringe, crt, pixel;
    float tiltshift, ao, fog, outline;
    int upscale;
    float proj[4];
    int width, height;
    int colorblind;
    float strobe;           // reduce strobing: 0 off, 1 full
};

// Loads the functions and makes the shaders. False (and every call after does nothing) when
// something cannot be made.
bool Start(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, VkPhysicalDevice gpu, VkDevice device);
void Stop();

// The GPU has finished the frame that last used `slot` (0 to kSlots - 1, the renderer's frames in
// flight): its descriptor sets can be used again, and the passes recorded next use them.
constexpr int kSlots = 3;
void FrameDone(int slot = 0);

// The window's images are about to be destroyed (their drawing views go with them).
void SwapchainChanged();

// Draws `source` into `target` (a window image in the TRANSFER_DST_OPTIMAL layout, left in it)
// at x, y, w, h: with FSR 1 when `fsr` is set and the picture is made bigger, then sharpened
// by RCAS with `sharpen` (0 for none, 1 for the most). False when neither applies or the
// passes are not available: the caller then copies the picture across itself.
bool Present(VkCommandBuffer cb, const Source & source, VkImage target, VkFormat targetFormat, int x, int y, int w, int h,
             bool fsr, float sharpen);

// The picture filters over `color` (in the GENERAL layout; `colorAttach` a view to draw into
// it), with the scene's depth (or none). False when there was nothing to do.
bool SceneFilters(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source * depth, const Filters & f,
                  float seconds, int debug);

// The light shadows' settings, as src/mods/light_shadows.cpp passes them (D3LightShadows).
struct LightShadows
{
    float proj[4];
    int width, height;
    float strength, length, thickness;
    int count;
    float light[4][4];
    float color[4][3];
};

// Lights cast short shadows on the scene's `color` (in the GENERAL layout; `colorAttach` a view
// to draw into it), worked out from its `depth`: drawn once the solid world is, before anything
// see-through. With MSAA, `msaaAttach` is the multisampled picture the scene is being drawn into
// (`msaaSamples` a pixel), darkened the same way. False when there was nothing to do.
bool DrawLightShadows(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const LightShadows & s,
                      VkImageView msaaAttach = VK_NULL_HANDLE, VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT);

// The light fog (src/mods/light_shadows.cpp d3_light_fog, same settings as the shadows', strength
// the fog's): the air round the lights glows, added to the scene and, with MSAA, the multisampled one.
bool DrawLightFog(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const LightShadows & s,
                  VkImageView msaaAttach = VK_NULL_HANDLE, VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT);

// Bounce light (setting ssgi; settings as the spell glow's, strength the bounce's): light the
// solid world round each point gives it, gathered at half size from the picture and its depth,
// smoothed, then each surface brightened by it in its own colour (and the multisampled picture).
struct SpellGlow;
bool DrawBounceLight(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const SpellGlow & g,
                     VkImageView msaaAttach = VK_NULL_HANDLE, VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT);
// The scene's `color` once its see-through layers are drawn (single-sampled, resolved), kept at half
// size for the next frame's bounce light: what those layers draw over solid depth (the rift obelisk)
// then gives off its own colour, not the lit ground behind it.
bool BounceLightDrawn(VkCommandBuffer cb, const Source & color, const SpellGlow & g);

// HDR output (setting hdr_output; post/hdr.frag): the finished `frame` (GENERAL layout, as big as the
// window) into the window image `target`, left in the TRANSFER_DST_OPTIMAL layout: as HDR10 (`pq`) or
// scRGB, white at `paper` nits, nothing past `peak`.
bool ShowHdr(VkCommandBuffer cb, const Source & frame, VkImage target, VkFormat targetFormat, bool pq, float paper, float peak);

// HDR output: round the game's bloom and colour correction, which keep their result under white. The
// first scales the light past white in the scene's 16-bit `color` down to white, and keeps how much
// (post/over.frag); the second scales the corrected picture up again by as much. Both as DrawToneMap.
bool HoldLight(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, int width, int height,
               VkImageView msaaAttach = VK_NULL_HANDLE, VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT);
bool GiveLightBack(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, int width, int height,
                   VkImageView msaaAttach = VK_NULL_HANDLE, VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT);

// The HDR tone map (setting hdr): the scene's 16-bit `color`, `width` x `height` of it, eased back
// under `ceiling` (1: white; more with HDR output) above `knee` (post/tone.frag), drawn over itself from a copy. Single-sampled: after
// the MSAA resolve.
bool DrawToneMap(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, int width, int height, float knee, float ceiling,
                 VkImageView msaaAttach = VK_NULL_HANDLE, VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT);

// The spell glow's settings, as src/mods/light_shadows.cpp passes them (D3SpellGlow).
struct SpellGlow
{
    float proj[4];
    int width, height;      // the 3D picture's part of the scene's targets
    float strength;         // 0 for none
};

// Spell glow, once the solid world is drawn (before anything see-through): the light the
// see-through layers gave off last frame (SpellGlowCapture) brightens what is round it, then the
// scene is copied as it stands. With MSAA, `msaaAttach` is the multisampled picture, brightened too.
bool SpellGlowApply(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const SpellGlow & g,
                    VkImageView msaaAttach = VK_NULL_HANDLE, VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT);
// Once the see-through layers are drawn: what they added to the scene since SpellGlowApply's copy,
// a quarter size and blurred, for the next frame's SpellGlowApply.
bool SpellGlowCapture(VkCommandBuffer cb, const Source & color, const Source & depth, const SpellGlow & g);

}  // namespace d3post
