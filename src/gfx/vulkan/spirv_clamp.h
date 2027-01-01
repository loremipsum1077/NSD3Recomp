// A fragment shader with its colour kept between 0 and a limit: 1, as an 8-bit target keeps it, or
// more. With HDR output the game's window is 16-bit float, and the HUD's blending with a colour or an
// alpha past 1 there left light past white, or less than none (1 - alpha below 0), at the edges of its
// parts; so did the sharpening in the shader that copies the 3D picture there.
#pragma once
#include <stdint.h>
#include <string.h>

#include <initializer_list>
#include <vector>

// `in` with what it writes to output 0 clamped to 0 to `limit` as main returns (not a number becomes 0).
// False, with `out` empty, when it is not a shader with a vec4 of floats there.
inline bool ClampFragmentOutput(const uint32_t * in, size_t count, float limit, std::vector<uint32_t> & out)
{
    out.clear();
    if (count < 5 || in[0] != 0x07230203)
    {
        return false;
    }
    const uint32_t bound = in[3];
    if (!bound || bound > (1u << 22))
    {
        return false;
    }
    enum { kExtInstImport = 11, kMemoryModel = 14, kEntryPoint = 15, kTypeFloat = 22, kTypeVector = 23, kTypePointer = 32,
           kConstant = 43, kConstantComposite = 44, kFunction = 54, kVariable = 59, kLoad = 61, kStore = 62,
           kDecorate = 71, kReturn = 253, kExtInst = 12 };
    uint32_t glsl = 0, entry = 0, variable = 0, pointer = 0, vec4 = 0, real = 0;
    std::vector<uint8_t> first(bound, 0), second(bound, 0);      // ids decorated Location 0; with a second blend index
    size_t memoryModel = 0, functions = 0;
    for (size_t i = 5; i < count;)
    {
        const uint32_t op = in[i] & 0xffff, length = in[i] >> 16;
        if (!length || i + length > count)
        {
            return false;
        }
        const uint32_t * w = in + i;
        if (op == kExtInstImport && length >= 6 && !memcmp(w + 2, "GLSL.std.450", 12)) glsl = w[1];
        if (op == kMemoryModel) memoryModel = i;
        if (op == kEntryPoint && length >= 4 && w[1] == 4) entry = w[2];
        if (op == kDecorate && length >= 4 && w[1] < bound && w[2] == 30 && w[3] == 0) first[w[1]] = 1;
        if (op == kDecorate && length >= 4 && w[1] < bound && w[2] == 32 && w[3] != 0) second[w[1]] = 1;
        if (op == kVariable && length >= 4 && w[3] == 3 && w[2] < bound && first[w[2]] && !second[w[2]])
        {
            variable = w[2];
            pointer = w[1];
        }
        if (op == kFunction && !functions) functions = i;
        i += length;
    }
    if (!memoryModel || !entry || !variable || !functions)
    {
        return false;
    }
    bool isFloat = false;
    for (int pass = 0; pass < 3; pass++)        // the variable's pointer, its vector, its float
    {
        for (size_t i = 5; i < functions; i += in[i] >> 16)
        {
            const uint32_t op = in[i] & 0xffff;
            const uint32_t * w = in + i;
            if (pass == 0 && op == kTypePointer && w[1] == pointer) vec4 = w[3];
            if (pass == 1 && op == kTypeVector && w[1] == vec4 && w[3] == 4) real = w[2];
            if (pass == 2 && op == kTypeFloat && w[1] == real && w[2] == 32) isFloat = true;
        }
    }
    if (!isFloat)
    {
        return false;
    }
    uint32_t next = bound;
    auto put = [&out](uint32_t op, std::initializer_list<uint32_t> words) {
        out.push_back(static_cast<uint32_t>(words.size() + 1) << 16 | op);
        out.insert(out.end(), words);
    };
    out.reserve(count + 64);
    out.insert(out.end(), in, in + 5);
    uint32_t zero4 = 0, one4 = 0;
    bool inMain = false;
    for (size_t i = 5; i < count;)
    {
        const uint32_t op = in[i] & 0xffff, length = in[i] >> 16;
        if (i == memoryModel && !glsl)
        {
            glsl = next++;
            uint32_t name[4] = {};
            memcpy(name, "GLSL.std.450", 12);
            put(kExtInstImport, {glsl, name[0], name[1], name[2], name[3]});
        }
        if (i == functions)
        {
            const uint32_t zero = next++, one = next++;
            zero4 = next++;
            one4 = next++;
            put(kConstant, {real, zero, 0});
            uint32_t bits;
            memcpy(&bits, &limit, 4);
            put(kConstant, {real, one, bits});
            put(kConstantComposite, {vec4, zero4, zero, zero, zero, zero});
            put(kConstantComposite, {vec4, one4, one, one, one, one});
        }
        if (op == kFunction) inMain = in[i + 2] == entry;
        if (op == kReturn && inMain)
        {
            const uint32_t was = next++, is = next++;
            put(kLoad, {vec4, was, variable});
            put(kExtInst, {vec4, is, glsl, 81, was, zero4, one4});      // NClamp
            put(kStore, {variable, is});
        }
        out.insert(out.end(), in + i, in + i + length);
        i += length;
    }
    out[3] = next;
    return true;
}
