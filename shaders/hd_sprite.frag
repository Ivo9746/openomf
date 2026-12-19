#version 330 core

// HD renderer sprite pass. Writes premultiplied HD art, or a hole (alpha 0) where an original sprite is drawn, so
// that hd_post.frag shows the classic pixel there. Dual-source blending: dst = color + dst * factor.
//
// Soft shadows (params.y & 16) are a dark round shape on the floor, drawn in the game's order: HARs drawn after
// them cover them. Their strength is in hd.x.
//
// Parallax layers (params.y & 128) are HD art whose quad is params.w >> 16 units larger on every side than the
// background: the art is mirrored into that margin, so that a layer moved against the screen shake shows no edge.
//
// Material pass (pass_mode 1, with lighting): the same sprites again, into the material layer that hd_scene.frag
// lights the picture with: R, G = surface normal (0.5 = flat), B = emissive, A = lit (0 for the HUD).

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
uniform sampler2DArray hd_normal;  // normal map: R, G = x, y of the normal (0.5 = flat)
uniform sampler2DArray hd_emissive; // emissive: R = how much the art glows by itself
uniform int pass_mode;            // 0 = colour, 1 = material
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

// The colour of an index on screen now: palette effects (HAR flashes, scene fades), and the remap of SPRITE_REMAP
vec3 live_color(int index) {
    if((params.w & 1) != 0) {
        index = int(texelFetch(remaps, ivec2(index, pal.z), 0).r);
    }
    return texelFetch(palette, ivec2(index, 0), 0).rgb;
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
    if(pass_mode == 1) {
        color = vec4(0.5, 0.5, 0.0, (params.y & 8) != 0 ? 0.0 : 1.0);
    } else {
        color = vec4(0.0);
    }
    factor = vec4(0.0);
}

// Where in the art (0..1) this fragment is, before flipping.
vec2 art_uv() {
    if((params.y & 128) == 0) {
        return local;
    }
    float margin = float(params.w >> 16);
    vec2 uv = (local * dst.zw - margin) / (dst.zw - 2.0 * margin);
    uv = mix(uv, -uv, lessThan(uv, vec2(0.0)));
    uv = mix(uv, 2.0 - uv, greaterThan(uv, vec2(1.0)));
    return clamp(uv, 0.0, 1.0);
}

vec3 hd_coord() {
    vec2 uv = art_uv();
    if((params.y & 1) != 0) {
        uv.x = 1.0 - uv.x;
    }
    if((params.y & 2) != 0) {
        uv.y = 1.0 - uv.y;
    }
    return vec3((hd.xy + uv * hd.zw) / hd_page, float(params.x));
}

void draw_hd_material() {
    vec3 coord = hd_coord();
    float a = texture(hd_albedo, coord).a * (pal.w / 255.0);
    if(a < 1.0 / 512.0) {
        discard;
    }
    // Normal and emissive maps are premultiplied by their alpha like the art (filtering stays right at the edges);
    // where an image has none, they are transparent: flat, no glow.
    vec2 n = vec2(0.5);
    if((params.y & 32) != 0) {
        vec4 nm = texture(hd_normal, coord);
        n = nm.a > 1.0 / 512.0 ? nm.rg / nm.a : vec2(0.5);
        if((params.y & 1) != 0) {
            n.x = 1.0 - n.x; // mirrored art: the normal points the other way
        }
        if((params.y & 2) != 0) {
            n.y = 1.0 - n.y;
        }
    }
    float e = 0.0;
    if((params.y & 64) != 0) {
        vec4 em = texture(hd_emissive, coord);
        e = em.a > 1.0 / 512.0 ? em.r / em.a : 0.0;
    }
    float lit = (params.y & 8) != 0 ? 0.0 : 1.0;
    color = vec4(n * a, e * a, lit * a);
    factor = vec4(1.0 - a);
}

void draw_soft_shadow() {
    if(pass_mode == 1) {
        discard;
    }
    float d = length((local - 0.5) * 2.0);
    float a = hd.x * (1.0 - smoothstep(0.25, 1.0, d));
    if(a <= 0.0) {
        discard;
    }
    color = vec4(0.0, 0.0, 0.0, a);
    factor = vec4(1.0 - a);
}

void draw_hd() {
    vec2 uv = art_uv();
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

    // Pilot colours: the art's grey level is the shade within the pilot's 16-colour ramps. The ramps are read as they
    // are on screen now, so palette effects follow the art, not the pixels of the original.
    float sum = 0.0;
    vec3 tint = vec3(0.0);
    if((params.y & 4) != 0 && mask.a > 0.0) {
        vec3 w = clamp(mask.rgb / art.a, 0.0, 1.0);
        sum = min(w.r + w.g + w.b, 1.0);
        float shade = clamp(rgb.r, 0.0, 1.0) * 15.0;
        int s0 = int(floor(shade));
        int s1 = min(s0 + 1, 15);
        float t = shade - float(s0);
        for(int k = 0; k < 3; k++) {
            vec3 c0 = live_color(apply_offset(16 * k + s0));
            vec3 c1 = live_color(apply_offset(16 * k + s1));
            tint += w[k] * mix(c0, c1, t);
        }
    }

    // Other colours: the original pixel under this point, or the one beside it with the colour most like the art
    // (HD edges do not follow the original pixels), tells how the palette changed this colour.
    if(sum < 1.0) {
        ivec2 texel = ivec2(floor(uv * vec2(src.zw)));
        int found = -1;
        float nearest = 1e9;
        for(int i = 0; i < 9; i++) {
            int n = (i + 4) % 9; // the pixel under this point first
            int index = original_index(texel + ivec2(n % 3 - 1, n / 3 - 1));
            if(index == params.z) {
                continue;
            }
            vec3 d = base_color(apply_offset(index)) - rgb;
            float apart = dot(d, d);
            if(apart < nearest - 1e-5) {
                nearest = apart;
                found = apply_offset(index);
            }
        }
        if(found >= 0) {
            rgb = transfer(rgb, live_color(found), base_color(found));
        }
    }
    rgb = rgb * (1.0 - sum) + tint;

    float alpha = art.a * (pal.w / 255.0);
    color = vec4(rgb * alpha, alpha);
    factor = vec4(1.0 - alpha);
}

void main() {
    if((params.y & 16) != 0) {
        draw_soft_shadow();
    } else if(hd.z > 0.0) {
        if(pass_mode == 1) {
            draw_hd_material();
        } else {
            draw_hd();
        }
    } else {
        draw_original();
    }
}
