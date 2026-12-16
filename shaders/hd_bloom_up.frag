#version 330 core

// Bloom, step 2: double the image again (dual filter upsample), added to the next larger step.

in vec2 tex_coord;
uniform sampler2D src;
uniform vec2 texel; // size of a texel of src

layout (location = 0) out vec4 color;

void main() {
    vec2 h = texel * 0.5;
    vec3 sum = texture(src, tex_coord + vec2(-h.x * 2.0, 0.0)).rgb;
    sum += texture(src, tex_coord + vec2(-h.x, h.y)).rgb * 2.0;
    sum += texture(src, tex_coord + vec2(0.0, h.y * 2.0)).rgb;
    sum += texture(src, tex_coord + vec2(h.x, h.y)).rgb * 2.0;
    sum += texture(src, tex_coord + vec2(h.x * 2.0, 0.0)).rgb;
    sum += texture(src, tex_coord + vec2(h.x, -h.y)).rgb * 2.0;
    sum += texture(src, tex_coord + vec2(0.0, -h.y * 2.0)).rgb;
    sum += texture(src, tex_coord + vec2(-h.x, -h.y)).rgb * 2.0;
    color = vec4(sum / 12.0, 1.0);
}
