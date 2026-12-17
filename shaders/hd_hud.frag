#version 330 core

// HD renderer HUD pass, over the finished picture (premultiplied alpha). Letters come from a signed distance field
// of the game's own font: 0.5 is the edge of a letter, and `spread` texels away it reaches 0 or 1, so the letters
// keep sharp edges at any size.

in vec2 uv;
in vec4 color;
flat in vec4 outline;
flat in vec4 params;

uniform sampler2D font;
uniform vec2 font_size; // texels

layout (location = 0) out vec4 out_color;

void main() {
    if(params.x < 0.5) {
        out_color = color;
        return;
    }
    float field = texture(font, uv / font_size).r;
    float dist = (field - 0.5) * 2.0 * params.z;        // texels from the edge, inside > 0
    float aa = max(fwidth(dist) * 0.5, 0.0001);         // half a screen pixel
    float fill = clamp(dist / aa + 0.5, 0.0, 1.0);
    float rim = clamp((dist + params.y) / aa + 0.5, 0.0, 1.0);
    out_color = color * fill + outline * (rim * (1.0 - fill));
}
