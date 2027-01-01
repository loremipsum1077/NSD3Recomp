#version 450
// HDR output (setting hdr_output): the game's bloom and colour correction end in a shader that keeps
// its result under white, which cut off the light the 16-bit scene holds past it. So before them
// (size.z 0) each pixel brighter than white is scaled down to white, keeping its hue, and after them
// (size.z 1, multiplied over the corrected picture) scaled up again by as much. Pixels under white go
// through both unchanged. `source`: a copy of the scene from before the first.
// size: the 3D picture's width and height, which of the two, unused.
layout(push_constant) uniform Constants { vec4 size; } p;
layout(set = 0, binding = 0) uniform sampler2D source;
layout(location = 0) out vec4 result;

void main()
{
    vec4 c = texelFetch(source, ivec2(gl_FragCoord.xy), 0);
    vec3 rgb = clamp(mix(c.rgb, vec3(0.0), isnan(c.rgb)), 0.0, 64.0);
    float over = max(1.0, max(rgb.r, max(rgb.g, rgb.b)));
    result = p.size.z < 0.5 ? vec4(rgb / over, c.a) : vec4(vec3(over), 1.0);
}
