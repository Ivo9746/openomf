#version 330 core

// HD renderer with lighting or bloom, last pass: the lit picture plus the glow, back into the range of the screen.
// Brightness up to KNEE stays exactly as it is; above it, light rolls off smoothly towards white instead of being
// cut off. The curve scales the colour by its brightest channel, so bright light keeps its colour.

in vec2 tex_coord;
uniform sampler2D scene;
uniform sampler2D bloom;
uniform float bloom_strength; // 0 = no glow

layout (location = 0) out vec4 color;

const float KNEE = 0.95;

vec3 roll_off(vec3 c) {
    float m = max(c.r, max(c.g, c.b));
    if(m <= KNEE) {
        return c;
    }
    float r = 1.0 - KNEE;
    float mapped = KNEE + r * (1.0 - exp(-(m - KNEE) / r));
    return c * (mapped / m);
}

void main() {
    vec3 c = texture(scene, tex_coord).rgb;
    if(bloom_strength > 0.0) {
        c += texture(bloom, tex_coord).rgb * bloom_strength;
    }
    color = vec4(roll_off(c), 1.0);
}
