#version 330 core

// HD renderer sprite pass. Writes premultiplied HD art, or a hole (alpha 0) where an original sprite is drawn, so
// that hd_post.frag shows the classic pixel there. Dual-source blending: dst = color + dst * factor.

in vec2 local;
flat in vec4 dst;
flat in vec4 hd;
flat in ivec4 src;
flat in ivec4 params;
flat in ivec4 pal;

uniform usampler2D atlas;         // original images, palette index per texel
uniform usampler2D remaps;        // remap tables
uniform sampler2D palette;        // live palette (with flashes and fades)
uniform sampler2D base_palette;   // palette without palette transforms
uniform sampler2DArray hd_albedo; // premultiplied HD art
uniform sampler2DArray hd_mask;   // colormask: R, G, B = primary, secondary, tertiary pilot colour
uniform float hd_page;            // width and height of a layer of the HD arrays
uniform vec2 scale;               // framebuffer pixels per 320x200 unit
uniform int origin_x;             // units left of the playfield in a widescreen view (0 at 4:3)

layout (location = 0, index = 0) out vec4 color;
layout (location = 0, index = 1) out vec4 factor;

const float PHI = 1.61803398874989484820459;

// Same as palette.frag, so that opacity dithering covers the same pixels as in the classic image.
float noise(in vec2 v) {
    return fract(tan(10 * PHI * v.y) + (float(0x6b) * v.x) / 256.0);
}

int apply_offset(int index) {
    if(index <= pal.y) {
        index = clamp(index + pal.x, 0, pal.y);
    }
    return index;
}

vec3 base_color(int index) {
    return texelFetch(base_palette, ivec2(index, 0), 0).rgb;
}

// Same as hd_post.frag: change c the way p became f.
vec3 transfer(vec3 c, vec3 f, vec3 p) {
    const float EPS = 1.0 / 1024.0;
    vec3 ratio = mix(vec3(1.0), f / max(p, vec3(EPS)), greaterThan(p, vec3(EPS)));
    vec3 lift = mix(vec3(0.0), (f - p) / max(vec3(1.0) - p, vec3(EPS)), greaterThan(vec3(1.0) - p, vec3(EPS)));
    vec3 down = c * ratio;
    vec3 up = c + (vec3(1.0) - c) * lift;
    return clamp(mix(up, down, lessThanEqual(f, p)), 0.0, 1.0);
}

int original_index(ivec2 texel) {
    return int(texelFetch(atlas, src.xy + clamp(texel, ivec2(0), src.zw - 1), 0).r);
}

void draw_original() {
    // The 320x200 pixel this fragment belongs to (framebuffer rows count from the bottom, like the classic FBO).
    // fb counts from the left of the view, as gl_FragCoord does in the classic pass (for noise()).
    vec2 fb = floor(gl_FragCoord.xy / scale);
    ivec2 at = ivec2(int(fb.x) - origin_x, 199 - int(fb.y));
    ivec2 d0 = ivec2(dst.xy);
    ivec2 dsize = ivec2(dst.zw);
    if(any(lessThan(at, d0)) || any(greaterThanEqual(at, d0 + dsize))) {
        discard;
    }
    ivec2 texel = ivec2(floor((vec2(at - d0) + 0.5) * vec2(src.zw) / vec2(dsize)));
    if((params.y & 1) != 0) {
        texel.x = src.z - 1 - texel.x;
    }
    if((params.y & 2) != 0) {
        texel.y = src.w - 1 - texel.y;
    }
    if(original_index(texel) == params.z || noise(fb + 0.5) > pal.w / 255.0) {
        discard;
    }
    color = vec4(0.0);
    factor = vec4(0.0);
}

void draw_hd() {
    vec2 uv = local;
    if((params.y & 1) != 0) {
        uv.x = 1.0 - uv.x;
    }
    if((params.y & 2) != 0) {
        uv.y = 1.0 - uv.y;
    }
    vec3 coord = vec3((hd.xy + uv * hd.zw) / hd_page, float(params.x));
    vec4 art = texture(hd_albedo, coord);
    vec4 mask = texture(hd_mask, coord);
    if(art.a < 1.0 / 512.0) {
        discard;
    }
    vec3 rgb = art.rgb / art.a;

    // Pilot colours: the art's grey level is the shade within the pilot's 16-colour ramps.
    if((params.y & 4) != 0 && mask.a > 0.0) {
        vec3 w = clamp(mask.rgb / art.a, 0.0, 1.0);
        float sum = min(w.r + w.g + w.b, 1.0);
        float shade = clamp(rgb.r, 0.0, 1.0) * 15.0;
        int s0 = int(floor(shade));
        int s1 = min(s0 + 1, 15);
        float t = shade - float(s0);
        vec3 tint = vec3(0.0);
        for(int k = 0; k < 3; k++) {
            vec3 c0 = base_color(apply_offset(16 * k + s0));
            vec3 c1 = base_color(apply_offset(16 * k + s1));
            tint += w[k] * mix(c0, c1, t);
        }
        rgb = rgb * (1.0 - sum) + tint;
    }

    // Palette state (HAR flashes, scene fades, remapped sprites): find the original pixel under this point, or a
    // neighbour where the HD outline reaches past the original one, and change the colour as the palette did.
    ivec2 texel = ivec2(floor(uv * vec2(src.zw)));
    int index = original_index(texel);
    const ivec2 around[4] = ivec2[](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
    for(int i = 0; i < 4 && index == params.z; i++) {
        index = original_index(texel + around[i]);
    }
    if(index != params.z) {
        int base_index = apply_offset(index);
        int live_index = base_index;
        if((params.w & 1) != 0) { // SPRITE_REMAP
            live_index = int(texelFetch(remaps, ivec2(base_index, pal.z), 0).r);
        }
        vec3 live = texelFetch(palette, ivec2(live_index, 0), 0).rgb;
        rgb = transfer(rgb, live, base_color(base_index));
    }

    float alpha = art.a * (pal.w / 255.0);
    color = vec4(rgb * alpha, alpha);
    factor = vec4(1.0 - alpha);
}

void main() {
    if(hd.z > 0.0) {
        draw_hd();
    } else {
        draw_original();
    }
}
