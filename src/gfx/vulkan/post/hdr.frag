#version 450
// HDR output (setting hdr_output): the finished frame (the game's picture, its HUD and our overlays;
// gamma-encoded, 1 is white, brighter light goes past it) to what an HDR window takes. White is
// shown at `paper` nits and nothing goes past `peak`. HDR10: Rec. 2020 colours on the PQ curve, 0
// to 1 for up to 10000 nits. scRGB: linear light, 1 for 80 nits.
// The display curve is a plain 2.2, as a monitor shows an SDR game; Windows' own sRGB curve for SDR
// windows lifts dark rooms to grey.
layout(push_constant) uniform Constants { vec4 light; } p;     // paper, peak, 1 for HDR10 (0 scRGB), unused
layout(set = 0, binding = 0) uniform sampler2D source;
layout(location = 0) out vec4 result;

vec3 pq(vec3 nits)
{
    vec3 y = pow(clamp(nits / 10000.0, 0.0, 1.0), vec3(0.1593017578125));
    return pow((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y), vec3(78.84375));
}

void main()
{
    vec3 c = texelFetch(source, ivec2(gl_FragCoord.xy), 0).rgb;
    c = clamp(mix(c, vec3(0.0), isnan(c)), 0.0, 64.0);
    vec3 nits = pow(c, vec3(2.2)) * p.light.x;
    float m = max(nits.r, max(nits.g, nits.b));
    if (m > p.light.y) nits *= p.light.y / m;      // the hue is kept
    if (p.light.z < 0.5)
    {
        result = vec4(nits / 80.0, 1.0);
        return;
    }
    const mat3 to2020 = mat3(0.627404, 0.069097, 0.016391, 0.329283, 0.919540, 0.088013, 0.043313, 0.011362, 0.895595);
    vec3 code = pq(to2020 * nits);
    // Half a step of fixed noise either way, so that dark gradients don't band in 10 bits. Black stays black.
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
    if (m > 0.0) code += noise / 1023.0;
    result = vec4(clamp(code, 0.0, 1.0), 1.0);
}
