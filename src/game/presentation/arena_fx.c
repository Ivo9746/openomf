#include "game/presentation/arena_fx.h"
#include "game/common_defines.h"
#include "game/protos/object.h"
#include "utils/miscmath.h"
#include "video/enums.h"
#include <math.h>
#include <string.h>

// An ambience emitter: particles start at a steady rate, each where and how a hash of its number says. A particle's
// state is a function of its number and the time only, so there is no state from one frame to the next.
typedef struct ambient_emitter {
    float rate;                           // particles per tick
    float life_min, life_max;             // ticks
    float x_min, x_max, y_min, y_max;     // where they start
    float vx_min, vx_max, vy_min, vy_max; // units per tick
    float gravity;                        // added to vy per tick
    float sway;                           // sideways wobble, units
    float size_min, size_max;             // half width
    float grow;                           // size added per tick
    float r, g, b;                        // colour (times the alpha for covering particles)
    float alpha;                          // 0: adds light; > 0: covers
    float flicker;                        // brightness varies by up to this fraction
    video_particle_shape shape;
} ambient_emitter;

#define MAX_EMITTERS 2

typedef struct arena_ambience {
    ambient_emitter emitters[MAX_EMITTERS];
    int count;
    float hazard_r, hazard_g, hazard_b; // colour of the hazards' glow and light
} arena_ambience;

// clang-format off
static const arena_ambience ambiences[] = {
    // Stadium: dust motes drifting down through the floodlights
    [SCENE_ARENA0 - SCENE_ARENA0] = {{
        {0.5f, 80, 140, 20, 300, 25, 170, -0.06f, 0.06f, 0.02f, 0.08f, 0, 2.0f, 0.5f, 1.0f, 0, 0.32f, 0.32f, 0.36f, 0, 0.3f, VIDEO_PARTICLE_GLOW},
    }, 1, 1.0f, 0.9f, 0.75f},
    // Danger Room: low haze over the floor
    [SCENE_ARENA1 - SCENE_ARENA0] = {{
        {0.12f, 120, 200, 0, 320, 165, 200, -0.15f, 0.15f, -0.08f, -0.03f, 0, 3.0f, 9.0f, 15.0f, 0.04f, 0.03f, 0.032f, 0.035f, 0.1f, 0, VIDEO_PARTICLE_SMOKE},
    }, 1, 0.8f, 0.9f, 1.0f},
    // Power Plant: blue motes, and sparks jumping off the machines now and then
    [SCENE_ARENA2 - SCENE_ARENA0] = {{
        {0.4f, 60, 120, 0, 320, 20, 190, -0.05f, 0.05f, -0.06f, 0.04f, 0, 1.5f, 0.5f, 1.0f, 0, 0.2f, 0.32f, 0.6f, 0, 0.5f, VIDEO_PARTICLE_GLOW},
        {0.15f, 6, 12, 0, 320, 20, 120, -2.5f, 2.5f, -2.0f, 1.0f, 0.12f, 0, 0.4f, 0.6f, 0, 0.7f, 0.9f, 1.2f, 0, 0.4f, VIDEO_PARTICLE_STREAK},
    }, 2, 0.5f, 0.7f, 1.0f},
    // Fire Pit: embers rising from the grates, and heat haze
    [SCENE_ARENA3 - SCENE_ARENA0] = {{
        {1.0f, 50, 100, 10, 310, 175, 200, -0.2f, 0.2f, -1.1f, -0.5f, 0, 4.0f, 0.6f, 1.3f, 0, 1.0f, 0.42f, 0.1f, 0, 0.5f, VIDEO_PARTICLE_GLOW},
        {0.08f, 100, 160, 0, 320, 170, 200, -0.1f, 0.1f, -0.4f, -0.2f, 0, 3.0f, 8.0f, 12.0f, 0.06f, 0.02f, 0.012f, 0.01f, 0.12f, 0, VIDEO_PARTICLE_SMOKE},
    }, 2, 1.0f, 0.55f, 0.2f},
    // Desert: sand blown across the dunes
    [SCENE_ARENA4 - SCENE_ARENA0] = {{
        {0.3f, 60, 110, 40, 480, 140, 200, -2.0f, -1.0f, -0.1f, 0.05f, 0, 1.0f, 5.0f, 12.0f, 0.03f, 0.094f, 0.078f, 0.054f, 0.12f, 0, VIDEO_PARTICLE_SMOKE},
        {0.6f, 20, 40, 60, 480, 100, 200, -5.0f, -3.0f, -0.05f, 0.05f, 0, 0, 0.3f, 0.4f, 0, 0.22f, 0.19f, 0.14f, 0, 0.2f, VIDEO_PARTICLE_STREAK},
    }, 2, 1.0f, 0.8f, 0.45f},
};
// clang-format on

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

// A number in 0..1 for (seed, a, b)
static float hash01(uint32_t seed, uint32_t a, uint32_t b) {
    return (float)(hash32(seed ^ hash32(a * 0x9e3779b9U ^ hash32(b + 0x632be5abU))) >> 8) / 16777216.0f;
}

static float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

static const arena_ambience *ambience_of(unsigned int scene_id) {
    if(scene_id < SCENE_ARENA0 || scene_id > SCENE_ARENA4) {
        return NULL;
    }
    return &ambiences[scene_id - SCENE_ARENA0];
}

bool arena_fx_object_rect(const snap_object *obj, arena_fx_rect *out) {
    if(obj->surface == NULL) {
        return false;
    }
    const float w = (float)obj->surface->render_w * obj->x_percent;
    const float h = (float)obj->surface->render_h * obj->y_percent;
    int flip_mode = obj->flip_mode;
    if(obj->direction == OBJECT_FACE_LEFT) {
        flip_mode ^= FLIP_HORIZONTAL;
    }
    float x = fixedpt_tofloat(obj->pos.x);
    if(flip_mode & FLIP_HORIZONTAL) {
        x -= (float)(obj->sprite_pos.x + obj->correction.x) * obj->x_percent + w;
    } else {
        x += (float)(obj->sprite_pos.x + obj->correction.x) * obj->x_percent;
    }
    float y = fixedpt_tofloat(obj->pos.y);
    if(obj->flip_mode & FLIP_VERTICAL) {
        y -= (float)(obj->sprite_pos.y - obj->correction.y) * obj->y_percent + h;
    } else {
        y += (float)(obj->sprite_pos.y + obj->correction.y) * obj->y_percent;
    }
    out->x = x;
    out->y = y;
    out->w = w;
    out->h = h;
    return true;
}

int arena_fx_hazards(const render_snapshot *snapshot, arena_fx_rect *out, int max) {
    int n = 0;
    for(int i = 0; i < snapshot->count && n < max; i++) {
        const snap_object *o = &snapshot->objects[i];
        if(o->hazard && o->opacity > 0 && arena_fx_object_rect(o, &out[n]) && out[n].w > 0 && out[n].h > 0) {
            n++;
        }
    }
    return n;
}

// Brightness of a flickering source at time t: 1 - flicker .. 1, smooth
static float flicker_at(float flicker, uint32_t seed, float t) {
    if(flicker <= 0.0f) {
        return 1.0f;
    }
    const float i = floorf(t * 0.5f);
    const float f = t * 0.5f - i;
    const float a = hash01(seed, (uint32_t)(int32_t)i, 7);
    const float b = hash01(seed, (uint32_t)(int32_t)i + 1, 7);
    const float n = a + (b - a) * f * f * (3.0f - 2.0f * f);
    return 1.0f - flicker * n;
}

// One emitter's particles at time t. keep: share of the particles drawn (the level).
static int build_emitter(const ambient_emitter *e, uint32_t seed, float ox, float oy, float t, float keep,
                         fx_particle *out, int max) {
    if(e->rate <= 0.0f || max <= 0) {
        return 0;
    }
    int n = 0;
    const long first = (long)floorf((t - e->life_max) * e->rate);
    const long last = (long)floorf(t * e->rate);
    for(long k = first; k <= last && n < max; k++) {
        const uint32_t id = (uint32_t)k;
        if(hash01(seed, id, 0) >= keep) {
            continue;
        }
        const float born = (float)k / e->rate;
        const float life = lerp(e->life_min, e->life_max, hash01(seed, id, 1));
        const float age = t - born;
        if(age < 0.0f || age >= life) {
            continue;
        }
        const float vx = lerp(e->vx_min, e->vx_max, hash01(seed, id, 4));
        const float vy = lerp(e->vy_min, e->vy_max, hash01(seed, id, 5));
        const float phase = hash01(seed, id, 6) * 6.2831853f;
        fx_particle *p = &out[n++];
        memset(p, 0, sizeof(*p));
        p->x = ox + lerp(e->x_min, e->x_max, hash01(seed, id, 2)) + vx * age + e->sway * sinf(phase + age * 0.08f);
        p->y = oy + lerp(e->y_min, e->y_max, hash01(seed, id, 3)) + vy * age + 0.5f * e->gravity * age * age;
        p->size = lerp(e->size_min, e->size_max, hash01(seed, id, 8)) + e->grow * age;
        if(e->shape == VIDEO_PARTICLE_STREAK) {
            p->ax = vx * 1.5f;
            p->ay = (vy + e->gravity * age) * 1.5f;
        }
        // Fade in over the first fifth of its life, out over the last third
        const float u = age / life;
        float k_env = fminf(u / 0.2f, 1.0f) * fminf((1.0f - u) / 0.33f, 1.0f);
        k_env *= flicker_at(e->flicker, seed ^ id, age);
        p->r = e->r * k_env;
        p->g = e->g * k_env;
        p->b = e->b * k_env;
        p->a = e->alpha * k_env;
        p->shape = (float)e->shape;
        p->variant = hash01(seed, id, 9);
    }
    return n;
}

// The glow of a hazard, and sparks flying off it
static int build_hazard(const arena_ambience *amb, const snap_object *o, const arena_fx_rect *r, float t, float keep,
                        fx_particle *out, int max) {
    if(max <= 0) {
        return 0;
    }
    const float cx = r->x + r->w * 0.5f;
    const float cy = r->y + r->h * 0.5f;
    const float s = fminf(fmaxf(r->w, r->h), 80.0f);
    const uint32_t seed = hash32(o->object_id * 0x27d4eb2dU);
    const float glow = 0.3f * flicker_at(0.3f, seed, t) * (float)o->opacity / 255.0f;
    fx_particle *p = &out[0];
    memset(p, 0, sizeof(*p));
    p->x = cx;
    p->y = cy;
    p->size = s * 0.55f;
    p->r = amb->hazard_r * glow;
    p->g = amb->hazard_g * glow;
    p->b = amb->hazard_b * glow;
    p->shape = (float)VIDEO_PARTICLE_GLOW;
    int n = 1;
    const ambient_emitter sparks = {0.5f,
                                    8,
                                    16,
                                    -s * 0.3f,
                                    s * 0.3f,
                                    -s * 0.3f,
                                    s * 0.3f,
                                    -1.2f,
                                    1.2f,
                                    -1.5f,
                                    0.5f,
                                    0.1f,
                                    0,
                                    0.4f,
                                    0.6f,
                                    0,
                                    amb->hazard_r * 0.9f,
                                    amb->hazard_g * 0.9f,
                                    amb->hazard_b * 0.9f,
                                    0,
                                    0.3f,
                                    VIDEO_PARTICLE_STREAK};
    n += build_emitter(&sparks, seed, cx, cy, t, keep, out + n, max - n);
    return n;
}

int arena_fx_build(const render_snapshot *snapshot, float time, int level, fx_particle *out, int max) {
    const arena_ambience *amb = ambience_of(snapshot->scene_id);
    if(amb == NULL || level <= ARENA_FX_OFF) {
        return 0;
    }
    const float keep = level >= ARENA_FX_HIGH ? 1.0f : 0.5f;
    int n = 0;
    for(int i = 0; i < amb->count; i++) {
        const uint32_t seed = hash32(snapshot->scene_id * 31u + (uint32_t)i + 1u);
        n += build_emitter(&amb->emitters[i], seed, 0.0f, 0.0f, time, keep, out + n, max - n);
    }
    for(int i = 0; i < snapshot->count && n < max; i++) {
        const snap_object *o = &snapshot->objects[i];
        arena_fx_rect r;
        if(o->hazard && o->opacity > 0 && arena_fx_object_rect(o, &r) && r.w > 0 && r.h > 0) {
            n += build_hazard(amb, o, &r, time, keep, out + n, max - n);
        }
    }
    return n;
}

int arena_fx_lights(const render_snapshot *snapshot, float time, int level, video_light *out, int max) {
    const arena_ambience *amb = ambience_of(snapshot->scene_id);
    if(amb == NULL || level <= ARENA_FX_OFF) {
        return 0;
    }
    int n = 0;
    for(int i = 0; i < snapshot->count && n < max; i++) {
        const snap_object *o = &snapshot->objects[i];
        arena_fx_rect r;
        if(!o->hazard || o->opacity == 0 || !arena_fx_object_rect(o, &r) || r.w <= 0 || r.h <= 0) {
            continue;
        }
        const float s = fminf(fmaxf(r.w, r.h), 80.0f);
        const float k = 0.55f * flicker_at(0.3f, hash32(o->object_id * 0x27d4eb2dU), time) * (float)o->opacity / 255.0f;
        video_light *l = &out[n++];
        l->x = r.x + r.w * 0.5f;
        l->y = r.y + r.h * 0.5f;
        l->radius = 50.0f + s * 0.5f;
        l->height = l->radius * 0.35f;
        l->r = amb->hazard_r * k;
        l->g = amb->hazard_g * k;
        l->b = amb->hazard_b * k;
    }
    return n;
}
