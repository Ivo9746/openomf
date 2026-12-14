#version 330 core

// HD renderer: the colour of each pixel's base palette index (the R channel of the paletted framebuffer) in the
// live palette, without the framebuffer effects (remap, translucency, additive index). hd_post.frag compares it
// with the classic result to carry those effects over to HD art.

in vec2 tex_coord;
uniform sampler2D palette;
uniform sampler2D framebuffer;

layout (location = 0) out vec4 color;

void main() {
    vec4 texel = textureLod(framebuffer, tex_coord, 0);
    int idx = int(texel.r * 1023.0 + 0.5);
    color = texelFetch(palette, ivec2(idx, 0), 0);
}
