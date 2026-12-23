#version 460
// The scanout of scanout_fsh.glsl for the lower screen, without a pattern of
// alternating light and dark lines. Scaled to the console's 720p panel such a
// pattern changes at almost every row, which makes the LCD itself flicker, and
// go on doing so for some seconds after the picture is gone. Only rows that
// repeat with a period of two guest rows are replaced, by a grey of the same
// light; everything else passes through unchanged.
layout(binding = 0) uniform sampler2D pica_scanout;
layout(std140, binding = 0) uniform ScanoutParams {
    vec4 pica_params; // x: flip (0/1), y: one guest row in U, zw: uv scale
    vec4 pica_offset; // xy: uv offset, zw: min uv clamp
    vec4 pica_clamp;  // xy: max uv clamp
};
layout(location = 0) in vec2 pica_uv;
layout(location = 0) out vec4 pica_color;

vec4 Row(vec2 uv, float rows) {
    return texture(pica_scanout, clamp(uv + vec2(rows * pica_params.y, 0.0), pica_offset.zw, pica_clamp.xy));
}

float Differ(vec3 a, vec3 b) {
    vec3 d = abs(a - b);
    return max(d.r, max(d.g, d.b));
}

void main() {
    vec2 uv = vec2(pica_uv.y, pica_uv.x);
    if (pica_params.x != 0.0) uv.y = 1.0 - uv.y;
    uv = uv * pica_params.zw + pica_offset.xy;
    vec4 center = Row(uv, 0.0);
    vec3 before = Row(uv, -1.0).rgb;
    vec3 after = Row(uv, 1.0).rgb;
    // The rows on both sides are alike, and so is the one two rows away.
    float unlike = max(Differ(before, after),
                       min(Differ(center.rgb, Row(uv, -2.0).rgb), Differ(center.rgb, Row(uv, 2.0).rgb)));
    vec3 other = 0.5 * (before + after);
    vec3 even = sqrt(0.5 * (center.rgb * center.rgb + other * other));
    pica_color = vec4(mix(even, center.rgb, smoothstep(0.04, 0.10, unlike)), center.a);
}
