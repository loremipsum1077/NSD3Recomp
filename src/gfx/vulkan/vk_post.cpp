// Passes the Vulkan renderer draws over the game's picture: FSR 1 and RCAS when it is shown,
// and the picture filters before the HUD (see vk_post.h).
//
// FSR 1 (AMD FidelityFX Super Resolution 1.0, MIT licence, post/LICENSE-FidelityFX-FSR.txt):
// EASU scales the picture to the size it is shown at, reading it with gathers and keeping
// edges sharp where a plain stretch blurs them; RCAS then sharpens it. The shaders include
// AMD's ffx_a.h and ffx_fsr1.h unchanged; their constants are worked out here the way
// FsrEasuCon and FsrRcasCon do. The shaders are compiled ahead of time into post_spirv.inc
// (tools/post_shaders.py), so building needs no shader compiler.
//
// Every image here stays in the GENERAL layout, as in nvn_vulkan.cpp, with a full barrier
// between passes. Descriptor sets come from a pool that is emptied once the GPU has finished
// the frame (FrameDone).
#include "vk_post.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <map>
#include <utility>
#include <vector>

namespace d3post {
namespace {

#include "post/post_spirv.inc"

#define D3_POST_INSTANCE(X) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetDeviceProcAddr)
#define D3_POST_DEVICE(X)                                                                                         \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) \
    X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)        \
    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkResetDescriptorPool) X(vkAllocateDescriptorSets)     \
    X(vkUpdateDescriptorSets) X(vkCreateSampler) X(vkDestroySampler) X(vkCreateImage) X(vkDestroyImage)          \
    X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateImageView) \
    X(vkDestroyImageView) X(vkCmdPipelineBarrier) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCmdBindPipeline) \
    X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)          \
    X(vkCmdBlitImage) X(vkCmdCopyImage) X(vkDeviceWaitIdle)

#define D3_POST_DECLARE(name) PFN_##name name;
D3_POST_INSTANCE(D3_POST_DECLARE)
D3_POST_DEVICE(D3_POST_DECLARE)

enum Program { kEasu, kRcas, kCopy, kAo, kFilter, kShadows, kShadowBlend, kEmit, kBlur, kGlow, kFog, kStrobe, kStrobeApply, kTone, kGi, kGiBlur, kGiApply, kGiDrawn, kHdr, kOver, kPrograms };
enum Blend { kReplace, kMultiply, kBrighten, kAdd };   // the colour: replaced; times the pass's; plus itself times the pass's; plus the pass's

bool g_started, g_failed;
VkDevice g_device;
VkPhysicalDeviceMemoryProperties g_memory;
VkShaderModule g_vertex, g_fragment[kPrograms];
VkDescriptorSetLayout g_setLayout;
VkPipelineLayout g_layout;
VkDescriptorPool g_pools[kSlots];
VkDescriptorPool g_pool;                // the slot being recorded's (FrameDone)
VkSampler g_linear, g_nearest;
std::map<std::pair<int, VkFormat>, VkPipeline> g_pipelines;   // by program, samples (<< 8) and blend (<< 16)
std::map<VkImage, VkImageView> g_targetViews;     // views for drawing into the window's images

// An image of the passes' own.
struct Owned
{
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    int width = 0, height = 0;
    bool general = false;       // moved to the GENERAL layout yet
};
Owned g_scaled;     // EASU's output, before RCAS
Owned g_picture;    // a copy of the game's picture, which the filter pass reads
Owned g_ao;         // ambient occlusion, half size
Owned g_shadow;     // what the light shadows leave of each pixel's light, before smoothing
Owned g_before;     // the scene before its see-through layers (spell glow)
Owned g_emit, g_emitBlur, g_emitWide;   // the light they gave off, a quarter size; blurred one way; blurred both ways
bool g_glowReady;   // g_emit holds a frame's light, at the size the scene still has
Owned g_strobeSmall;        // reduce strobing: the picture blitted down to 64x36
Owned g_strobeState[2];     // its gain and remembered brightness, last frame's and this one's
int g_strobeNext;           // which of g_strobeState this frame writes
float g_strobeLast = -1.0f; // the seconds of its last frame, or -1 to start again
Owned g_toneCopy;   // the scene, copied for the tone map to read
Owned g_lightCopy;  // the scene before the game's colour correction (HoldLight)
Owned g_giDrawn;    // bounce light: the scene with its see-through layers, half size, for the next frame
int g_giDrawnWidth, g_giDrawnHeight;   // the part of the scene it stands for; 0: none kept
Owned g_giScene, g_gi, g_giBlur;   // bounce light: the scene copied; half-size light; blurred one way

void Drop(Owned & o)
{
    if (o.view) vkDestroyImageView(g_device, o.view, nullptr);
    if (o.image) vkDestroyImage(g_device, o.image, nullptr);
    if (o.memory) vkFreeMemory(g_device, o.memory, nullptr);
    o = Owned{};
}

uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    for (uint32_t i = 0; i < g_memory.memoryTypeCount; i++)
    {
        if ((bits & (1u << i)) && (g_memory.memoryTypes[i].propertyFlags & want) == want)
        {
            return i;
        }
    }
    return UINT32_MAX;
}

// `o` at this size and format, made again when either changes (the GPU must be done with
// the old one: the caller's frames are waited for).
bool Ensure(Owned & o, VkFormat format, int w, int h, VkImageUsageFlags usage)
{
    if (o.image && o.format == format && o.width == w && o.height == h)
    {
        return true;
    }
    if (o.image)
    {
        vkDeviceWaitIdle(g_device);
        Drop(o);
    }
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(g_device, &ci, nullptr, &o.image) != VK_SUCCESS)
    {
        o.image = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_device, o.image, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(g_device, &ai, nullptr, &o.memory) != VK_SUCCESS)
    {
        o.memory = VK_NULL_HANDLE;
        Drop(o);
        return false;
    }
    vkBindImageMemory(g_device, o.image, o.memory, 0);
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = o.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(g_device, &vi, nullptr, &o.view) != VK_SUCCESS)
    {
        o.view = VK_NULL_HANDLE;
        Drop(o);
        return false;
    }
    o.format = format;
    o.width = w;
    o.height = h;
    o.general = false;
    return true;
}

void ToGeneral(VkCommandBuffer cb, Owned & o)
{
    if (o.general)
    {
        return;
    }
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = o.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    o.general = true;
}

void Barrier(VkCommandBuffer cb)
{
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

void Transition(VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

VkShaderModule Module(const uint32_t * code, size_t bytes)
{
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    return vkCreateShaderModule(g_device, &ci, nullptr, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

// `samples`: the target's (a multisampled picture's for the light shadows); `blend`: how the pass's
// colour goes into the target's (Blend).
VkPipeline PipelineFor(int program, VkFormat format, VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT, int blend = kReplace)
{
    const int key = program | (static_cast<int>(samples) << 8) | (blend << 16);
    auto known = g_pipelines.find({key, format});
    if (known != g_pipelines.end())
    {
        return known->second;
    }
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = g_vertex;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = g_fragment[program];
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = samples;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState ba = {};
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (blend != kReplace)
    {
        ba.blendEnable = VK_TRUE;
        ba.srcColorBlendFactor = blend == kMultiply ? VK_BLEND_FACTOR_ZERO : blend == kAdd ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_DST_COLOR;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        ba.dstColorBlendFactor = blend == kMultiply ? VK_BLEND_FACTOR_SRC_COLOR : VK_BLEND_FACTOR_ONE;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
        ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    }
    VkPipelineColorBlendStateCreateInfo cbs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbs.attachmentCount = 1;
    cbs.pAttachments = &ba;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &format;
    VkGraphicsPipelineCreateInfo gp = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.pNext = &ri;
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cbs;
    gp.pDynamicState = &dy;
    gp.layout = g_layout;
    VkPipeline p = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(g_device, VK_NULL_HANDLE, 1, &gp, nullptr, &p) != VK_SUCCESS)
    {
        fprintf(stderr, "post: could not make pass %d for format %d\n", program, static_cast<int>(format));
        p = VK_NULL_HANDLE;
    }
    g_pipelines[{key, format}] = p;
    return p;
}

// One full-screen pass of `program` into `target` (drawn at x, y, w, h; a window image is in
// COLOR_ATTACHMENT_OPTIMAL by then, anything else in GENERAL), reading up to three images.
bool Draw(VkCommandBuffer cb, int program, VkImageView target, VkFormat format, VkImageLayout layout, int x, int y, int w, int h,
          VkImageView t0, VkImageView t1, VkImageView t2, const void * constants, uint32_t size,
          VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT, int blend = kReplace)
{
    VkPipeline pipeline = PipelineFor(program, format, samples, blend);
    if (!pipeline)
    {
        return false;
    }
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = g_pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &g_setLayout;
    VkDescriptorSet set;
    if (vkAllocateDescriptorSets(g_device, &ai, &set) != VK_SUCCESS)
    {
        return false;
    }
    VkDescriptorImageInfo images[3] = {{g_linear, t0, VK_IMAGE_LAYOUT_GENERAL},
                                       {g_nearest, t1 ? t1 : t0, VK_IMAGE_LAYOUT_GENERAL},
                                       {g_linear, t2 ? t2 : t0, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[3];
    for (int i = 0; i < 3; i++)
    {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstSet = set;
        writes[i].dstBinding = static_cast<uint32_t>(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
    }
    vkUpdateDescriptorSets(g_device, 3, writes, 0, nullptr);
    VkRenderingAttachmentInfo ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = target;
    ca.imageLayout = layout;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{x, y}, {static_cast<uint32_t>(w), static_cast<uint32_t>(h)}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cb, g_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, size, constants);
    VkViewport viewport = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    vkCmdSetViewport(cb, 0, 1, &viewport);
    vkCmdSetScissor(cb, 0, 1, &ri.renderArea);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    Barrier(cb);
    return true;
}

uint32_t Bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

// FsrEasuCon (ffx_fsr1.h) for the whole of an inW x inH picture shown at outW x outH.
struct EasuConstants { uint32_t con[4][4]; int32_t offset[4]; };
EasuConstants EasuCon(float inW, float inH, float outW, float outH, int x, int y)
{
    EasuConstants c = {};
    c.con[0][0] = Bits(inW / outW);
    c.con[0][1] = Bits(inH / outH);
    c.con[0][2] = Bits(0.5f * inW / outW - 0.5f);
    c.con[0][3] = Bits(0.5f * inH / outH - 0.5f);
    c.con[1][0] = Bits(1.0f / inW);
    c.con[1][1] = Bits(1.0f / inH);
    c.con[1][2] = Bits(1.0f / inW);
    c.con[1][3] = Bits(-1.0f / inH);
    c.con[2][0] = Bits(-1.0f / inW);
    c.con[2][1] = Bits(2.0f / inH);
    c.con[2][2] = Bits(1.0f / inW);
    c.con[2][3] = Bits(2.0f / inH);
    c.con[3][0] = Bits(0.0f);
    c.con[3][1] = Bits(4.0f / inH);
    c.offset[0] = x;
    c.offset[1] = y;
    return c;
}

// FsrRcasCon: sharpness in stops below the most (0 is the sharpest); only the 32-bit value is
// read by the float shader.
struct RcasConstants { uint32_t con[4]; int32_t offset[4]; };
RcasConstants RcasCon(float stops, int x, int y)
{
    RcasConstants c = {};
    c.con[0] = Bits(exp2f(-stops));
    c.offset[0] = x;
    c.offset[1] = y;
    return c;
}

VkImageView TargetView(VkImage image, VkFormat format)
{
    auto known = g_targetViews.find(image);
    if (known != g_targetViews.end())
    {
        return known->second;
    }
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(g_device, &vi, nullptr, &view) != VK_SUCCESS)
    {
        return VK_NULL_HANDLE;
    }
    g_targetViews[image] = view;
    return view;
}

}  // namespace

bool Start(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, VkPhysicalDevice gpu, VkDevice device)
{
    if (g_started || g_failed)
    {
        return g_started;
    }
    g_failed = true;
    g_device = device;
#define D3_POST_LOAD_INSTANCE(name) name = reinterpret_cast<PFN_##name>(getInstanceProcAddr(instance, #name));
    D3_POST_INSTANCE(D3_POST_LOAD_INSTANCE)
#define D3_POST_LOAD_DEVICE(name) name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));
    D3_POST_DEVICE(D3_POST_LOAD_DEVICE)
#define D3_POST_CHECK(name) if (!name) { fprintf(stderr, "post: no %s\n", #name); return false; }
    D3_POST_INSTANCE(D3_POST_CHECK)
    D3_POST_DEVICE(D3_POST_CHECK)
    vkGetPhysicalDeviceMemoryProperties(gpu, &g_memory);

    g_vertex = Module(kPostVertexSpirv, sizeof kPostVertexSpirv);
    g_fragment[kEasu] = Module(kEasuSpirv, sizeof kEasuSpirv);
    g_fragment[kRcas] = Module(kRcasSpirv, sizeof kRcasSpirv);
    g_fragment[kCopy] = Module(kCopySpirv, sizeof kCopySpirv);
    g_fragment[kAo] = Module(kAoSpirv, sizeof kAoSpirv);
    g_fragment[kFilter] = Module(kFilterSpirv, sizeof kFilterSpirv);
    g_fragment[kShadows] = Module(kShadowsSpirv, sizeof kShadowsSpirv);
    g_fragment[kShadowBlend] = Module(kShadowBlendSpirv, sizeof kShadowBlendSpirv);
    g_fragment[kEmit] = Module(kEmitSpirv, sizeof kEmitSpirv);
    g_fragment[kBlur] = Module(kBlurSpirv, sizeof kBlurSpirv);
    g_fragment[kGlow] = Module(kGlowSpirv, sizeof kGlowSpirv);
    g_fragment[kFog] = Module(kFogSpirv, sizeof kFogSpirv);
    g_fragment[kStrobe] = Module(kStrobeSpirv, sizeof kStrobeSpirv);
    g_fragment[kStrobeApply] = Module(kStrobeApplySpirv, sizeof kStrobeApplySpirv);
    g_fragment[kTone] = Module(kToneSpirv, sizeof kToneSpirv);
    g_fragment[kGi] = Module(kGiSpirv, sizeof kGiSpirv);
    g_fragment[kGiBlur] = Module(kGiBlurSpirv, sizeof kGiBlurSpirv);
    g_fragment[kGiApply] = Module(kGiApplySpirv, sizeof kGiApplySpirv);
    g_fragment[kGiDrawn] = Module(kGiDrawnSpirv, sizeof kGiDrawnSpirv);
    g_fragment[kHdr] = Module(kHdrSpirv, sizeof kHdrSpirv);
    g_fragment[kOver] = Module(kOverSpirv, sizeof kOverSpirv);
    for (VkShaderModule m : g_fragment)
    {
        if (!m)
        {
            fprintf(stderr, "post: a shader was refused\n");
            return false;
        }
    }
    if (!g_vertex)
    {
        return false;
    }
    VkDescriptorSetLayoutBinding binds[3];
    for (int i = 0; i < 3; i++)
    {
        binds[i] = {static_cast<uint32_t>(i), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo sl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sl.bindingCount = 3;
    sl.pBindings = binds;
    if (vkCreateDescriptorSetLayout(g_device, &sl, nullptr, &g_setLayout) != VK_SUCCESS)
    {
        return false;
    }
    VkPushConstantRange range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};     // every Vulkan GPU has 128
    VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &g_setLayout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(g_device, &pl, nullptr, &g_layout) != VK_SUCCESS)
    {
        return false;
    }
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * 64};
    VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = 64;
    dp.poolSizeCount = 1;
    dp.pPoolSizes = &size;
    for (VkDescriptorPool & pool : g_pools)
    {
        if (vkCreateDescriptorPool(g_device, &dp, nullptr, &pool) != VK_SUCCESS)
        {
            return false;
        }
    }
    g_pool = g_pools[0];
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 0.25f;
    if (vkCreateSampler(g_device, &si, nullptr, &g_linear) != VK_SUCCESS)
    {
        return false;
    }
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(g_device, &si, nullptr, &g_nearest) != VK_SUCCESS)
    {
        return false;
    }
    g_failed = false;
    g_started = true;
    return true;
}

void Stop()
{
    if (!g_started)
    {
        return;
    }
    vkDeviceWaitIdle(g_device);
    SwapchainChanged();
    Drop(g_scaled);
    Drop(g_picture);
    Drop(g_ao);
    Drop(g_shadow);
    Drop(g_before);
    Drop(g_emit);
    Drop(g_emitBlur);
    Drop(g_emitWide);
    Drop(g_strobeSmall);
    Drop(g_strobeState[0]);
    Drop(g_strobeState[1]);
    Drop(g_toneCopy);
    Drop(g_lightCopy);
    Drop(g_giScene);
    Drop(g_gi);
    Drop(g_giBlur);
    Drop(g_giDrawn);
    g_giDrawnWidth = g_giDrawnHeight = 0;
    for (auto & p : g_pipelines)
    {
        if (p.second) vkDestroyPipeline(g_device, p.second, nullptr);
    }
    g_pipelines.clear();
    vkDestroySampler(g_device, g_linear, nullptr);
    vkDestroySampler(g_device, g_nearest, nullptr);
    for (VkDescriptorPool & pool : g_pools)
    {
        vkDestroyDescriptorPool(g_device, pool, nullptr);
        pool = VK_NULL_HANDLE;
    }
    vkDestroyPipelineLayout(g_device, g_layout, nullptr);
    vkDestroyDescriptorSetLayout(g_device, g_setLayout, nullptr);
    vkDestroyShaderModule(g_device, g_vertex, nullptr);
    for (VkShaderModule m : g_fragment)
    {
        vkDestroyShaderModule(g_device, m, nullptr);
    }
    g_started = false;
}

void FrameDone(int slot)
{
    if (g_started && slot >= 0 && slot < kSlots)
    {
        vkResetDescriptorPool(g_device, g_pools[slot], 0);
        g_pool = g_pools[slot];
    }
}

void SwapchainChanged()
{
    for (auto & v : g_targetViews)
    {
        vkDestroyImageView(g_device, v.second, nullptr);
    }
    g_targetViews.clear();
}

bool Present(VkCommandBuffer cb, const Source & source, VkImage target, VkFormat targetFormat, int x, int y, int w, int h,
             bool fsr, float sharpen)
{
    const bool bigger = w > source.width || h > source.height;
    const bool easu = fsr && bigger;
    const bool rcas = sharpen > 0.0f;
    if (!g_started || (!easu && !rcas) || w <= 0 || h <= 0)
    {
        return false;
    }
    VkImageView targetView = TargetView(target, targetFormat);
    if (!targetView)
    {
        return false;
    }
    // What RCAS (or the final copy) reads: a picture as big as the output.
    VkImageView full = source.view;
    if (easu || (bigger || w != source.width || h != source.height))
    {
        // (HDR output's picture goes past white, which 8 bits can't hold.)
        const VkFormat format = source.format == VK_FORMAT_R16G16B16A16_SFLOAT ? source.format : VK_FORMAT_R8G8B8A8_UNORM;
        if (!Ensure(g_scaled, format, w, h,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        {
            return false;
        }
        ToGeneral(cb, g_scaled);
        if (easu)
        {
            EasuConstants c = EasuCon(static_cast<float>(source.width), static_cast<float>(source.height), static_cast<float>(w),
                                      static_cast<float>(h), 0, 0);
            if (!Draw(cb, kEasu, g_scaled.view, g_scaled.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, source.view, VK_NULL_HANDLE,
                      VK_NULL_HANDLE, &c, sizeof c))
            {
                return false;
            }
        }
        else
        {
            // Sharpening only, of a picture shown at another size: stretched first, as the
            // present would have, then sharpened at the size it is seen.
            VkImageBlit blit = {};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.srcOffsets[1] = {source.width, source.height, 1};
            blit.dstSubresource = blit.srcSubresource;
            blit.dstOffsets[1] = {w, h, 1};
            vkCmdBlitImage(cb, source.image, VK_IMAGE_LAYOUT_GENERAL, g_scaled.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                           VK_FILTER_LINEAR);
            Barrier(cb);
        }
        full = g_scaled.view;
    }
    Transition(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    bool drawn;
    if (rcas)
    {
        // Settings 0.25 to 1 are 2 to 0 stops below the sharpest.
        const float s = sharpen > 1.0f ? 1.0f : sharpen;
        RcasConstants c = RcasCon((1.0f - s) * 2.0f, x, y);
        drawn = Draw(cb, kRcas, targetView, targetFormat, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, x, y, w, h, full, VK_NULL_HANDLE,
                     VK_NULL_HANDLE, &c, sizeof c);
    }
    else
    {
        RcasConstants c = RcasCon(0, x, y);
        drawn = Draw(cb, kCopy, targetView, targetFormat, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, x, y, w, h, full, VK_NULL_HANDLE,
                     VK_NULL_HANDLE, &c, sizeof c);
    }
    Transition(cb, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    return drawn;
}

// Reduce strobing (Filters::strobe): the picture is blitted down to 64x36, one pixel works out
// how much a sudden jump in its brightness is held back (strobe.frag), and the picture is
// multiplied by that (strobeapply.frag). Before the HUD, so menus and text keep their colours.
static bool StrobeLimit(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, float strength, float seconds)
{
    const int sw = 64, sh = 36;
    const VkImageUsageFlags stateUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (!Ensure(g_strobeSmall, VK_FORMAT_R8G8B8A8_UNORM, sw, sh, VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !Ensure(g_strobeState[0], VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1, stateUsage) ||
        !Ensure(g_strobeState[1], VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1, stateUsage))
    {
        return false;
    }
    const bool fresh = !g_strobeState[0].general || !g_strobeState[1].general;
    ToGeneral(cb, g_strobeSmall);
    ToGeneral(cb, g_strobeState[0]);
    ToGeneral(cb, g_strobeState[1]);
    VkImageBlit blit = {};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {color.width, color.height, 1};
    blit.dstSubresource = blit.srcSubresource;
    blit.dstOffsets[1] = {sw, sh, 1};
    vkCmdBlitImage(cb, color.image, VK_IMAGE_LAYOUT_GENERAL, g_strobeSmall.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
    Barrier(cb);
    // A gap of more than a second (a loading screen, a pause) starts again from what is shown.
    const float dt = seconds - g_strobeLast;
    const bool restart = fresh || g_strobeLast < 0.0f || dt < 0.0f || dt > 1.0f;
    g_strobeLast = seconds;
    const bool linear = color.format == VK_FORMAT_R8G8B8A8_SRGB || color.format == VK_FORMAT_B8G8R8A8_SRGB;
    struct { float a[4]; } gpu = {{restart ? 0.0f : dt, restart ? 1.0f : 0.0f, strength, linear ? 1.0f : 0.0f}};
    Owned & before = g_strobeState[g_strobeNext ^ 1];
    Owned & now = g_strobeState[g_strobeNext];
    g_strobeNext ^= 1;
    if (!Draw(cb, kStrobe, now.view, now.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, 1, 1, g_strobeSmall.view, before.view, VK_NULL_HANDLE,
              &gpu, sizeof gpu))
    {
        return false;
    }
    return Draw(cb, kStrobeApply, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, color.width, color.height, now.view,
                VK_NULL_HANDLE, VK_NULL_HANDLE, &gpu, sizeof gpu, VK_SAMPLE_COUNT_1_BIT, kMultiply);
}

static bool PictureFilters(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source * depth, const Filters & f,
                    float seconds, int debug);

bool SceneFilters(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source * depth, const Filters & f,
                  float seconds, int debug)
{
    if (!g_started || !colorAttach)
    {
        return false;
    }
    const bool any = (f.look && f.strength > 0) || f.vignette || f.grain || f.fringe || f.crt || f.pixel || f.tiltshift || f.ao ||
                     f.fog || f.outline || f.colorblind || debug;
    bool drawn = any && PictureFilters(cb, color, colorAttach, depth, f, seconds, debug);
    if (f.strobe > 0.0f)
    {
        drawn = StrobeLimit(cb, color, colorAttach, f.strobe, seconds) || drawn;
    }
    else
    {
        g_strobeLast = -1.0f;
    }
    return drawn;
}

static bool PictureFilters(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source * depth, const Filters & f,
                    float seconds, int debug)
{
    if (depth && (depth->width < f.width || depth->height < f.height))
    {
        depth = nullptr;        // not the scene's
    }
    const bool useDepth = depth && (f.ao > 0 || f.fog > 0 || f.outline > 0);
    struct { float a[4], b[4], c[4], proj[4], size[4], d[4]; } gpu = {};
    gpu.a[0] = static_cast<float>(f.look);
    if (debug == 1) gpu.a[0] = 100;     // D3_FILTER_DEBUG=ao: the ambient occlusion alone
    if (debug == 2) gpu.a[0] = 101;     // =depth: the distance in bands of 20
    gpu.a[1] = f.strength;
    gpu.a[2] = f.vignette;
    gpu.a[3] = f.grain;
    gpu.b[0] = f.fringe;
    gpu.b[1] = f.crt;
    gpu.b[2] = f.pixel;
    gpu.b[3] = f.tiltshift;
    gpu.c[0] = useDepth ? f.ao : 0;
    gpu.c[1] = useDepth ? f.fog : 0;
    gpu.c[2] = useDepth ? f.outline : 0;
    gpu.c[3] = fmodf(seconds, 1000.0f);
    memcpy(gpu.proj, f.proj, sizeof gpu.proj);
    gpu.size[0] = static_cast<float>(color.width);
    gpu.size[1] = static_cast<float>(color.height);
    gpu.size[2] = static_cast<float>(f.width > 0 ? f.width : (depth ? depth->width : color.width));
    gpu.size[3] = static_cast<float>(f.height > 0 ? f.height : (depth ? depth->height : color.height));
    gpu.d[0] = static_cast<float>(f.colorblind);
    gpu.d[1] = color.format == VK_FORMAT_R8G8B8A8_SRGB || color.format == VK_FORMAT_B8G8R8A8_SRGB ? 1.0f : 0.0f;

    if (!Ensure(g_picture, color.format, color.width, color.height, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
    {
        return false;
    }
    ToGeneral(cb, g_picture);
    VkImageCopy copy = {};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {static_cast<uint32_t>(color.width), static_cast<uint32_t>(color.height), 1};
    vkCmdCopyImage(cb, color.image, VK_IMAGE_LAYOUT_GENERAL, g_picture.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    Barrier(cb);
    VkImageView depthView = useDepth ? depth->view : VK_NULL_HANDLE;
    VkImageView aoView = VK_NULL_HANDLE;
    if (gpu.c[0] > 0)
    {
        const int w = (color.width + 1) / 2, h = (color.height + 1) / 2;
        if (Ensure(g_ao, VK_FORMAT_R8_UNORM, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
        {
            ToGeneral(cb, g_ao);
            if (Draw(cb, kAo, g_ao.view, g_ao.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_picture.view, depthView, g_picture.view,
                     &gpu, sizeof gpu))
            {
                aoView = g_ao.view;
            }
        }
        if (!aoView)
        {
            gpu.c[0] = 0;
        }
    }
    return Draw(cb, kFilter, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, color.width, color.height, g_picture.view,
                depthView, aoView, &gpu, sizeof gpu);
}

bool DrawLightShadows(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const LightShadows & s,
                      VkImageView msaaAttach, VkSampleCountFlagBits msaaSamples)
{
    if (!g_started || !colorAttach || s.count <= 0 || s.strength <= 0)
    {
        return false;
    }
    const int w = s.width < color.width ? s.width : color.width;
    const int h = s.height < color.height ? s.height : color.height;
    if (w <= 0 || h <= 0 || depth.width < w || depth.height < h)
    {
        return false;
    }
    struct { float proj[4], size[4], reach[4], light[4][4]; uint32_t color[4]; } gpu = {};
    static_assert(sizeof gpu == 128, "the push constants every GPU has");
    memcpy(gpu.proj, s.proj, sizeof gpu.proj);
    gpu.size[0] = static_cast<float>(w);
    gpu.size[1] = static_cast<float>(h);
    gpu.size[2] = s.strength < 1 ? s.strength : 1;
    gpu.size[3] = static_cast<float>(s.count > 4 ? 4 : s.count);
    gpu.reach[0] = s.length;
    gpu.reach[1] = s.thickness;
    gpu.reach[2] = s.strength > 1 ? s.strength : 1;       // stronger: more of each light taken, slower falloff
    memcpy(gpu.light, s.light, sizeof gpu.light);
    for (int i = 0; i < 4; i++)
    {
        uint32_t packed = 0;
        for (int k = 0; k < 3; k++)
        {
            float f = s.color[i][k] * (255.0f / 2.0f) + 0.5f;
            packed |= static_cast<uint32_t>(f < 0 ? 0 : f > 255 ? 255 : f) << (8 * k);
        }
        gpu.color[i] = packed;
    }
    if (!Ensure(g_shadow, VK_FORMAT_R8G8B8A8_UNORM, color.width, color.height, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
    {
        return false;
    }
    ToGeneral(cb, g_shadow);
    if (!Draw(cb, kShadows, g_shadow.view, g_shadow.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, color.view, depth.view, color.view, &gpu,
              sizeof gpu))
    {
        return false;
    }
    // Into the multisampled picture the scene is still being drawn into (MSAA), so what is drawn
    // next keeps every sample, and into the game's own, which holds the scene as far as it is
    // resolved, so whatever reads it before the next resolve has the shadows too.
    if (msaaAttach && !Draw(cb, kShadowBlend, msaaAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_shadow.view, depth.view,
                            g_shadow.view, &gpu, sizeof gpu, msaaSamples, kMultiply))
    {
        return false;
    }
    return Draw(cb, kShadowBlend, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_shadow.view, depth.view, g_shadow.view,
                &gpu, sizeof gpu, VK_SAMPLE_COUNT_1_BIT, kMultiply);
}

bool DrawLightFog(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const LightShadows & s,
                  VkImageView msaaAttach, VkSampleCountFlagBits msaaSamples)
{
    if (!g_started || !colorAttach || s.count <= 0 || s.strength <= 0)
    {
        return false;
    }
    const int w = s.width < color.width ? s.width : color.width;
    const int h = s.height < color.height ? s.height : color.height;
    if (w <= 0 || h <= 0 || depth.width < w || depth.height < h)
    {
        return false;
    }
    struct { float proj[4], size[4], reach[4], light[4][4]; uint32_t color[4]; } gpu = {};
    static_assert(sizeof gpu == 128, "the push constants every GPU has");
    memcpy(gpu.proj, s.proj, sizeof gpu.proj);
    gpu.size[0] = static_cast<float>(w);
    gpu.size[1] = static_cast<float>(h);
    gpu.size[2] = s.strength;
    gpu.size[3] = static_cast<float>(s.count > 4 ? 4 : s.count);
    memcpy(gpu.light, s.light, sizeof gpu.light);
    for (int i = 0; i < 4; i++)
    {
        uint32_t packed = 0;
        for (int k = 0; k < 3; k++)
        {
            float f = s.color[i][k] * (255.0f / 2.0f) + 0.5f;
            packed |= static_cast<uint32_t>(f < 0 ? 0 : f > 255 ? 255 : f) << (8 * k);
        }
        gpu.color[i] = packed;
    }
    // As the shadows: into the multisampled picture too, which the game resolves next.
    if (msaaAttach && !Draw(cb, kFog, msaaAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, depth.view, depth.view, depth.view,
                            &gpu, sizeof gpu, msaaSamples, kAdd))
    {
        return false;
    }
    return Draw(cb, kFog, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, depth.view, depth.view, depth.view, &gpu,
                sizeof gpu, VK_SAMPLE_COUNT_1_BIT, kAdd);
}

namespace {
struct GlowGpu { float proj[4], size[4], scale[4]; };
}  // namespace

bool BounceLightDrawn(VkCommandBuffer cb, const Source & color, const SpellGlow & g)
{
    g_giDrawnWidth = g_giDrawnHeight = 0;
    const int w = g.width < color.width ? g.width : color.width;
    const int h = g.height < color.height ? g.height : color.height;
    if (!g_started || g.strength <= 0 || w <= 0 || h <= 0)
    {
        return false;
    }
    const int hw = (w + 1) / 2, hh = (h + 1) / 2;
    if (!Ensure(g_giDrawn, color.format, hw, hh, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
    {
        return false;
    }
    ToGeneral(cb, g_giDrawn);
    const float unused[4] = {};
    if (!Draw(cb, kGiDrawn, g_giDrawn.view, g_giDrawn.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, hw, hh, color.view, VK_NULL_HANDLE,
              VK_NULL_HANDLE, unused, sizeof unused))
    {
        return false;
    }
    g_giDrawnWidth = w;
    g_giDrawnHeight = h;
    return true;
}

bool DrawBounceLight(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const SpellGlow & g,
                     VkImageView msaaAttach, VkSampleCountFlagBits msaaSamples)
{
    const int w = g.width < color.width ? g.width : color.width;
    const int h = g.height < color.height ? g.height : color.height;
    if (!g_started || !colorAttach || g.strength <= 0 || w <= 0 || h <= 0 || depth.width < w || depth.height < h)
    {
        return false;
    }
    const int hw = (w + 1) / 2, hh = (h + 1) / 2;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (!Ensure(g_giScene, color.format, color.width, color.height, VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !Ensure(g_gi, VK_FORMAT_R16G16B16A16_SFLOAT, hw, hh, use) || !Ensure(g_giBlur, VK_FORMAT_R16G16B16A16_SFLOAT, hw, hh, use))
    {
        return false;
    }
    ToGeneral(cb, g_giScene);
    ToGeneral(cb, g_gi);
    ToGeneral(cb, g_giBlur);
    VkImageCopy copy = {};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    vkCmdCopyImage(cb, color.image, VK_IMAGE_LAYOUT_GENERAL, g_giScene.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    Barrier(cb);
    GlowGpu gpu = {};
    memcpy(gpu.proj, g.proj, sizeof gpu.proj);
    gpu.size[0] = static_cast<float>(w);
    gpu.size[1] = static_cast<float>(h);
    gpu.size[2] = static_cast<float>(hw);
    gpu.size[3] = static_cast<float>(hh);
    gpu.scale[3] = g.strength;
    // Last frame's picture with its see-through layers, when it was kept at this size and format.
    const bool drawn = g_giDrawn.image && g_giDrawnWidth == w && g_giDrawnHeight == h && g_giDrawn.format == color.format;
    gpu.scale[0] = drawn ? 1.0f : 0.0f;
    g_giDrawnWidth = g_giDrawnHeight = 0;               // used once: never an older frame's
    if (!Draw(cb, kGi, g_gi.view, g_gi.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, hw, hh, g_giScene.view, depth.view,
              drawn ? g_giDrawn.view : g_giScene.view, &gpu, sizeof gpu))
    {
        return false;
    }
    gpu.scale[2] = 0;
    if (!Draw(cb, kGiBlur, g_giBlur.view, g_giBlur.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, hw, hh, g_gi.view, VK_NULL_HANDLE, VK_NULL_HANDLE,
              &gpu, sizeof gpu))
    {
        return false;
    }
    gpu.scale[2] = 1;
    if (!Draw(cb, kGiBlur, g_gi.view, g_gi.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, hw, hh, g_giBlur.view, VK_NULL_HANDLE, VK_NULL_HANDLE,
              &gpu, sizeof gpu))
    {
        return false;
    }
    if (msaaAttach && !Draw(cb, kGiApply, msaaAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_gi.view, depth.view,
                            VK_NULL_HANDLE, &gpu, sizeof gpu, msaaSamples, kBrighten))
    {
        return false;
    }
    return Draw(cb, kGiApply, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_gi.view, depth.view, VK_NULL_HANDLE, &gpu,
                sizeof gpu, VK_SAMPLE_COUNT_1_BIT, kBrighten);
}

bool ShowHdr(VkCommandBuffer cb, const Source & frame, VkImage target, VkFormat targetFormat, bool pq, float paper, float peak)
{
    VkImageView view = g_started ? TargetView(target, targetFormat) : VK_NULL_HANDLE;
    if (!view)
    {
        return false;
    }
    Transition(cb, target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    const float gpu[4] = {paper, peak, pq ? 1.0f : 0.0f, 0};
    const bool drawn = Draw(cb, kHdr, view, targetFormat, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, frame.width, frame.height,
                            frame.view, VK_NULL_HANDLE, VK_NULL_HANDLE, gpu, sizeof gpu);
    Transition(cb, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    return drawn;
}

namespace {

// A pass of post/over.frag over `color` and its multisampled picture, from g_lightCopy.
bool OverPass(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, int w, int h, bool back, VkImageView msaaAttach,
              VkSampleCountFlagBits msaaSamples)
{
    const float gpu[4] = {static_cast<float>(w), static_cast<float>(h), back ? 1.0f : 0.0f, 0.0f};
    const Blend blend = back ? kMultiply : kReplace;
    if (msaaAttach && !Draw(cb, kOver, msaaAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_lightCopy.view, VK_NULL_HANDLE,
                            VK_NULL_HANDLE, gpu, sizeof gpu, msaaSamples, blend))
    {
        return false;
    }
    return Draw(cb, kOver, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_lightCopy.view, VK_NULL_HANDLE, VK_NULL_HANDLE,
                gpu, sizeof gpu, VK_SAMPLE_COUNT_1_BIT, blend);
}

}  // namespace

bool HoldLight(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, int width, int height, VkImageView msaaAttach,
               VkSampleCountFlagBits msaaSamples)
{
    const int w = width < color.width ? width : color.width;
    const int h = height < color.height ? height : color.height;
    if (!g_started || !colorAttach || w <= 0 || h <= 0 ||
        !Ensure(g_lightCopy, color.format, color.width, color.height, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
    {
        return false;
    }
    ToGeneral(cb, g_lightCopy);
    VkImageCopy copy = {};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    vkCmdCopyImage(cb, color.image, VK_IMAGE_LAYOUT_GENERAL, g_lightCopy.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    Barrier(cb);
    return OverPass(cb, color, colorAttach, w, h, false, msaaAttach, msaaSamples);
}

bool GiveLightBack(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, int width, int height, VkImageView msaaAttach,
                   VkSampleCountFlagBits msaaSamples)
{
    if (!g_started || !colorAttach || !g_lightCopy.view || g_lightCopy.width != color.width || g_lightCopy.height != color.height)
    {
        return false;
    }
    const int w = width < color.width ? width : color.width;
    const int h = height < color.height ? height : color.height;
    return OverPass(cb, color, colorAttach, w, h, true, msaaAttach, msaaSamples);
}

bool DrawToneMap(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, int width, int height, float knee, float ceiling, VkImageView msaaAttach,
                 VkSampleCountFlagBits msaaSamples)
{
    const int w = width < color.width ? width : color.width;
    const int h = height < color.height ? height : color.height;
    if (!g_started || !colorAttach || w <= 0 || h <= 0)
    {
        return false;
    }
    if (!Ensure(g_toneCopy, color.format, color.width, color.height, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
    {
        return false;
    }
    ToGeneral(cb, g_toneCopy);
    VkImageCopy copy = {};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    vkCmdCopyImage(cb, color.image, VK_IMAGE_LAYOUT_GENERAL, g_toneCopy.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    Barrier(cb);
    const float gpu[4] = {static_cast<float>(w), static_cast<float>(h), knee, ceiling};
    // With MSAA, every sample of the multisampled picture gets the resolved, tone-mapped colour,
    // so a later resolve gives the same picture.
    if (msaaAttach && !Draw(cb, kTone, msaaAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_toneCopy.view, VK_NULL_HANDLE,
                            VK_NULL_HANDLE, gpu, sizeof gpu, msaaSamples))
    {
        return false;
    }
    return Draw(cb, kTone, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_toneCopy.view, VK_NULL_HANDLE, VK_NULL_HANDLE,
                gpu, sizeof gpu);
}

namespace {


GlowGpu GlowConstants(const Source & color, const SpellGlow & g, int w, int h)
{
    GlowGpu gpu = {};
    memcpy(gpu.proj, g.proj, sizeof gpu.proj);
    gpu.size[0] = static_cast<float>(w);
    gpu.size[1] = static_cast<float>(h);
    gpu.size[2] = static_cast<float>((w + 3) / 4);
    gpu.size[3] = static_cast<float>((h + 3) / 4);
    gpu.scale[0] = static_cast<float>(w) / static_cast<float>(color.width);
    gpu.scale[1] = static_cast<float>(h) / static_cast<float>(color.height);
    gpu.scale[3] = g.strength;
    return gpu;
}

bool GlowSize(const Source & color, const Source & depth, const SpellGlow & g, int & w, int & h)
{
    w = g.width < color.width ? g.width : color.width;
    h = g.height < color.height ? g.height : color.height;
    return w > 0 && h > 0 && depth.width >= w && depth.height >= h;
}

}  // namespace

bool SpellGlowApply(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source & depth, const SpellGlow & g,
                    VkImageView msaaAttach, VkSampleCountFlagBits msaaSamples)
{
    int w, h;
    if (!g_started || !colorAttach || g.strength <= 0 || !GlowSize(color, depth, g, w, h))
    {
        g_glowReady = false;
        return false;
    }
    GlowGpu gpu = GlowConstants(color, g, w, h);
    const int ew = static_cast<int>(gpu.size[2]), eh = static_cast<int>(gpu.size[3]);
    bool drawn = false;
    if (g_glowReady && g_emitWide.width == ew && g_emitWide.height == eh)
    {
        // The light last frame's see-through layers gave off, on the solid world drawn this frame.
        if (msaaAttach)
        {
            Draw(cb, kGlow, msaaAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_emitWide.view, depth.view, g_emit.view,
                 &gpu, sizeof gpu, msaaSamples, kAdd);
        }
        drawn = Draw(cb, kGlow, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_emitWide.view, depth.view,
                     g_emit.view, &gpu, sizeof gpu, VK_SAMPLE_COUNT_1_BIT, kAdd);
    }
    g_glowReady = false;
    // The scene as it is before its see-through layers, for SpellGlowCapture.
    if (!Ensure(g_before, color.format, color.width, color.height, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
    {
        return drawn;
    }
    ToGeneral(cb, g_before);
    VkImageCopy copy = {};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    vkCmdCopyImage(cb, color.image, VK_IMAGE_LAYOUT_GENERAL, g_before.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    Barrier(cb);
    return drawn;
}

bool SpellGlowCapture(VkCommandBuffer cb, const Source & color, const Source & depth, const SpellGlow & g)
{
    int w, h;
    g_glowReady = false;
    if (!g_started || g.strength <= 0 || !GlowSize(color, depth, g, w, h) || !g_before.image || g_before.format != color.format ||
        g_before.width != color.width || g_before.height != color.height)
    {
        return false;
    }
    GlowGpu gpu = GlowConstants(color, g, w, h);
    const int ew = static_cast<int>(gpu.size[2]), eh = static_cast<int>(gpu.size[3]);
    const VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (!Ensure(g_emit, VK_FORMAT_R16G16B16A16_SFLOAT, ew, eh, use) || !Ensure(g_emitBlur, VK_FORMAT_R16G16B16A16_SFLOAT, ew, eh, use) ||
        !Ensure(g_emitWide, VK_FORMAT_R16G16B16A16_SFLOAT, ew, eh, use))
    {
        return false;
    }
    ToGeneral(cb, g_emit);
    ToGeneral(cb, g_emitBlur);
    ToGeneral(cb, g_emitWide);
    if (!Draw(cb, kEmit, g_emit.view, g_emit.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, ew, eh, color.view, depth.view, g_before.view, &gpu,
              sizeof gpu))
    {
        return false;
    }
    gpu.scale[2] = 0;
    if (!Draw(cb, kBlur, g_emitBlur.view, g_emitBlur.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, ew, eh, g_emit.view, VK_NULL_HANDLE,
              VK_NULL_HANDLE, &gpu, sizeof gpu))
    {
        return false;
    }
    gpu.scale[2] = 1;
    if (!Draw(cb, kBlur, g_emitWide.view, g_emitWide.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, ew, eh, g_emitBlur.view, VK_NULL_HANDLE,
              VK_NULL_HANDLE, &gpu, sizeof gpu))
    {
        return false;
    }
    g_glowReady = true;
    return true;
}

}  // namespace d3post
