#version 330 core

// HD renderer particle pass. Writes premultiplied colour into the particle layer, which hd_post.frag puts over the
// finished image: light (alpha 0) is added, smoke and debris cover what is behind.

in vec2 local;
flat in vec4 color;
flat in vec3 shape; // shape (0 glow, 1 streak, 2 smoke, 3 chunk), variant, length / width

layout (location = 0) out vec4 out_color;

void main() {
    float cover = 0.0;
    int kind = int(shape.x + 0.5);
    float variant = shape.y;
    float ratio = shape.z;
    if(kind == 0) {
        // Glow: bright middle, soft falloff
        float d2 = dot(local, local);
        cover = exp(-d2 * 4.0) - exp(-4.0);
    } else if(kind == 1) {
        // Streak: distance to the line, in half widths
        float x = abs(local.x) * ratio;
        float d = length(vec2(max(x - (ratio - 1.0), 0.0), local.y));
        cover = 1.0 - smoothstep(0.0, 1.0, d);
        cover *= cover;
    } else if(kind == 2) {
        // Smoke: a soft disc with a ragged edge
        float d = length(local);
        float angle = atan(local.y, local.x);
        float edge = 0.8 + 0.12 * sin(angle * 5.0 + variant * 6.2832) + 0.08 * sin(angle * 9.0 - variant * 12.566);
        cover = 1.0 - smoothstep(edge * 0.35, edge, d);
    } else {
        // Chunk: a box with one corner cut off, lit from above
        vec2 p = abs(local);
        float cut = local.x * (variant > 0.5 ? 1.0 : -1.0) + local.y;
        if(p.x > 1.0 || p.y > 1.0 || cut > 1.1) {
            discard;
        }
        cover = 1.0;
        float light = 0.75 + 0.35 * (0.5 - 0.5 * local.y) + 0.15 * variant;
        out_color = vec4(color.rgb * light, color.a);
        return;
    }
    if(cover <= 0.0) {
        discard;
    }
    out_color = color * cover;
}
