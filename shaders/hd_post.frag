#version 330 core

// HD renderer, last pass: put the HD layer over the classic image.
//
//   classic: the Original renderer's 320x200 result (palette, remaps, translucency, additive index, shadows)
//   plain:   the same pixels with the live palette only (hd_plain.frag)
//   hd:      premultiplied HD art drawn in the game's order; alpha 0 where an original sprite was drawn last
//
// Where the classic image differs from the plain one, something was drawn over the pixel with a framebuffer
// effect (a shadow, a translucent sprite, an additive overlay). The same change is applied to the HD colour with
// transfer(). Where there is no HD art the result is the classic pixel itself.
//
// Particles (hd_particle.frag), when there are any, go over the result: premultiplied, so light adds and smoke covers.

in vec2 tex_coord;
uniform sampler2D classic;
uniform sampler2D plain;
uniform sampler2D hd;
uniform sampler2D fx;
uniform int has_fx;

layout (location = 0) out vec4 color;

// Change c the way p became f: darkening scales towards black, brightening moves towards white.
vec3 transfer(vec3 c, vec3 f, vec3 p) {
    const float EPS = 1.0 / 1024.0;
    vec3 ratio = mix(vec3(1.0), f / max(p, vec3(EPS)), greaterThan(p, vec3(EPS)));
    vec3 lift = mix(vec3(0.0), (f - p) / max(vec3(1.0) - p, vec3(EPS)), greaterThan(vec3(1.0) - p, vec3(EPS)));
    vec3 down = c * ratio;
    vec3 up = c + (vec3(1.0) - c) * lift;
    return clamp(mix(up, down, lessThanEqual(f, p)), 0.0, 1.0);
}

void main() {
    vec4 f = texture(classic, tex_coord);
    vec4 p = texture(plain, tex_coord);
    vec4 h = texture(hd, tex_coord);
    vec4 result;
    if(h.a <= 0.0) {
        result = f; // exactly the Original renderer's pixel
    } else {
        vec3 c = h.rgb + (1.0 - h.a) * p.rgb;
        result = vec4(transfer(c, f.rgb, p.rgb), 1.0);
    }
    if(has_fx != 0) {
        vec4 x = texture(fx, tex_coord);
        result.rgb = clamp(x.rgb + (1.0 - x.a) * result.rgb, 0.0, 1.0);
    }
    color = result;
}
