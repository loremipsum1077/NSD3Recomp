#version 450
// HDR tone map (src/mods/light_shadows.cpp D3ModToneMap; setting hdr): with the scene drawn in 16-bit
// float colour, light that added up past white (stacked fire, spells, glows) is still there. Up to
// `knee` nothing changes; above it, each pixel's brightest channel is eased towards white along a
// curve that never quite reaches it, keeping the pixel's hue, so a bright fire keeps its colour and
// its detail instead of clipping to a flat yellow-white. Drawn from a copy of the scene (`source`)
// back over it. With HDR output (setting hdr_output) it eases towards `ceiling` instead, the monitor's
// peak brightness, and brighter light is left past white for hdr.frag; each colour then goes along the
// curve by itself, as holding all three back for the brightest left blue light dimmer than it is in
// SDR. Metal's is tone_fragment in src/gfx/metal/nvn_metal.mm, always under white; keep the two in step.
// size: the 3D picture's width and height, knee, ceiling (1: white).
layout(push_constant) uniform Constants { vec4 size; } p;
layout(set = 0, binding = 0) uniform sampler2D source;
layout(location = 0) out vec4 result;

void main()
{
    vec4 c = texelFetch(source, ivec2(gl_FragCoord.xy), 0);
    vec3 rgb = max(c.rgb, vec3(0.0));
    float m = max(rgb.r, max(rgb.g, rgb.b));
    float knee = p.size.z;
    if (p.size.w > 1.0)
    {
        float room = p.size.w - knee;
        rgb = mix(rgb, knee + room * (1.0 - exp(-(rgb - knee) / room)), greaterThan(rgb, vec3(knee)));
    }
    else if (m > knee)
    {
        float room = p.size.w - knee;
        float eased = knee + room * (1.0 - exp(-(m - knee) / room));
        rgb *= eased / m;
    }
    result = vec4(rgb, c.a);
}
