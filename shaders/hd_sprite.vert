#version 330 core

// HD renderer sprite pass: one instance per sprite, in the game's drawing order.
layout (location = 0) in vec4 in_dst;     // destination rectangle in 320x200 units
layout (location = 1) in vec4 in_hd;      // HD art rectangle in texels (width 0: no HD art)
layout (location = 2) in ivec4 in_src;    // original image rectangle in the index atlas
layout (location = 3) in ivec4 in_params; // layer, flip mode | has colormask << 2, transparent index, options
layout (location = 4) in ivec4 in_pal;    // palette offset, palette limit, remap row, opacity

uniform mat4 projection;
uniform vec2 scale; // framebuffer pixels per 320x200 unit

out vec2 local; // 0..1 across the destination rectangle, top left = (0, 0)
flat out vec4 dst;
flat out vec4 hd;
flat out ivec4 src;
flat out ivec4 params;
flat out ivec4 pal;

const vec2 corners[4] = vec2[](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

void main() {
    dst = in_dst;
    hd = in_hd;
    src = in_src;
    params = in_params;
    pal = in_pal;

    // Original sprites decide coverage per 320x200 pixel in the fragment shader: grow the quad by one framebuffer
    // pixel so that every pixel whose 320x200 position is inside the rectangle gets a fragment.
    vec2 margin = (in_hd.z > 0.0) ? vec2(0.0) : vec2(1.0) / scale;
    vec2 corner = corners[gl_VertexID];
    vec2 pos = in_dst.xy - margin + corner * (in_dst.zw + 2.0 * margin);
    local = (pos - in_dst.xy) / in_dst.zw;
    gl_Position = projection * vec4(pos, 0.0, 1.0);
}
