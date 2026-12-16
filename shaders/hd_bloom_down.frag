#version 330 core

// Bloom, step 1 (docs/hd-remaster/19-phase8-results.md): halve the image (dual filter downsample). The first step
// keeps only light brighter than white: the picture itself does not glow, light that adds up past it does.

in vec2 tex_coord;
uniform sampler2D src;
uniform vec2 texel; // size of a texel of src
uniform int first;  // the first step reads the lit picture: keep only what is brighter than white

layout (location = 0) out vec4 color;

const float THRESHOLD = 1.0;
const float KNEE = 0.05;

vec3 bright(vec3 c) {
    float m = max(c.r, max(c.g, c.b));
    float soft = clamp(m - THRESHOLD + KNEE, 0.0, 2.0 * KNEE);
    soft = soft * soft / (4.0 * KNEE);
    float w = max(soft, m - THRESHOLD) / max(m, 1e-4);
    return c * w;
}

vec3 sample_src(vec2 uv) {
    vec3 c = texture(src, uv).rgb;
    return first != 0 ? bright(c) : c;
}

void main() {
    vec2 h = texel * 0.5;
    vec3 sum = sample_src(tex_coord) * 4.0;
    sum += sample_src(tex_coord - h);
    sum += sample_src(tex_coord + h);
    sum += sample_src(tex_coord + vec2(h.x, -h.y));
    sum += sample_src(tex_coord - vec2(h.x, -h.y));
    color = vec4(sum / 8.0, 1.0);
}
