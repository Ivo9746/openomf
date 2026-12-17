#version 330 core

// HD renderer HUD pass: one instance per rectangle or letter (video_hud.h), in units of the view (-E .. 320 + E).
layout (location = 0) in vec4 in_rect;   // x, y, width, height
layout (location = 1) in vec4 in_uv;     // letters: cell in the font's distance field, in texels
layout (location = 2) in vec4 in_top;    // premultiplied colour at the top; letters: their colour
layout (location = 3) in vec4 in_bottom; // premultiplied colour at the bottom; letters: their outline
layout (location = 4) in vec4 in_params; // kind (0 rectangle, 1 letter), outline width and spread in texels

uniform mat4 projection;

out vec2 uv;
out vec4 color;
flat out vec4 outline;
flat out vec4 params;

const vec2 corners[4] = vec2[](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

void main() {
    vec2 corner = corners[gl_VertexID];
    uv = in_uv.xy + corner * in_uv.zw;
    color = in_params.x > 0.5 ? in_top : mix(in_top, in_bottom, corner.y);
    outline = in_bottom;
    params = in_params;
    gl_Position = projection * vec4(in_rect.xy + corner * in_rect.zw, 0.0, 1.0);
}
