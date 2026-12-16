#version 330 core

// HD renderer with lighting or bloom (docs/hd-remaster/19-phase8-results.md): the picture of hd_post.frag, lit, into
// a half-float image that hd_bloom_*.frag and hd_final.frag finish. Without lighting and bloom hd_post.frag draws
// the picture directly, as before.
//
// Light multiplies what is there: the arena light from top to floor, the key light on surfaces with a normal map
// (flat surfaces get exactly the arena light), and point lights (hits, explosions). Emissive art adds its own
// colour. The HUD (material alpha 0) is not lit. Particles go over the lit picture: their light may pass white.

in vec2 tex_coord;
uniform sampler2D classic;
uniform sampler2D plain;
uniform sampler2D hd;
uniform sampler2D fx;
uniform sampler2D material; // R, G = normal (0.5 = flat), B = emissive, A = lit
uniform int has_fx;

uniform int lit;
uniform vec3 ambient_top;
uniform vec3 ambient_bottom;
uniform vec3 key_dir;
uniform float key_strength;
uniform float emissive_gain;
uniform int light_count;
uniform vec4 light_pos[32]; // x, y, radius, height in 320x200 units
uniform vec3 light_col[32];
uniform float view_w; // units across the view: 320 + 2 * view_e
uniform float view_e; // units beside the playfield on each side

layout (location = 0) out vec4 color;

const float UNIT_ASPECT = 1.2; // a 320x200 unit is 1.2 times as tall as it is wide on a 4:3 screen

// Same as hd_post.frag: change c the way p became f.
vec3 transfer(vec3 c, vec3 f, vec3 p) {
    const float EPS = 1.0 / 1024.0;
    vec3 ratio = mix(vec3(1.0), f / max(p, vec3(EPS)), greaterThan(p, vec3(EPS)));
    vec3 lift = mix(vec3(0.0), (f - p) / max(vec3(1.0) - p, vec3(EPS)), greaterThan(vec3(1.0) - p, vec3(EPS)));
    vec3 down = c * ratio;
    vec3 up = c + (vec3(1.0) - c) * lift;
    return clamp(mix(up, down, lessThanEqual(f, p)), 0.0, 1.0);
}

// How much a light from direction l (towards the light) brightens a surface with normal n, relative to a flat
// surface: 1 for a flat one, more where the surface faces the light, less where it faces away.
float facing(vec3 n, vec3 l) {
    return clamp(dot(n, l) / max(l.z, 0.2), 0.0, 2.0);
}

void main() {
    vec4 f = texture(classic, tex_coord);
    vec4 p = texture(plain, tex_coord);
    vec4 h = texture(hd, tex_coord);
    vec3 c;
    if(h.a <= 0.0) {
        c = f.rgb;
    } else {
        c = transfer(h.rgb + (1.0 - h.a) * p.rgb, f.rgb, p.rgb);
    }

    if(lit != 0) {
        vec4 m = texture(material, tex_coord);
        if(m.a > 0.5) {
            // This pixel in 320x200 units (texture rows count from the bottom)
            vec2 at = vec2(tex_coord.x * view_w - view_e, (1.0 - tex_coord.y) * 200.0);
            vec2 nxy = m.rg * 2.0 - 1.0;
            vec3 n = vec3(nxy, sqrt(max(1.0 - dot(nxy, nxy), 0.0)));
            vec3 light = mix(ambient_top, ambient_bottom, clamp(at.y / 200.0, 0.0, 1.0));
            light *= mix(1.0, facing(n, key_dir), key_strength);
            for(int i = 0; i < light_count; i++) {
                vec2 d = light_pos[i].xy - at;
                d.y *= UNIT_ASPECT;
                float r = light_pos[i].z;
                float k = clamp(1.0 - dot(d, d) / (r * r), 0.0, 1.0);
                if(k > 0.0) {
                    vec3 l = normalize(vec3(d.x, -d.y, light_pos[i].w)); // normal maps: y points up
                    light += light_col[i] * (k * k) * facing(n, l);
                }
            }
            c = c * light + c * m.b * emissive_gain;
        }
    }

    if(has_fx != 0) {
        vec4 x = texture(fx, tex_coord);
        c = x.rgb + (1.0 - x.a) * c;
    }
    color = vec4(max(c, vec3(0.0)), 1.0);
}
