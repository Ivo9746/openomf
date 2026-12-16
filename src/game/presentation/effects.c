#include "game/presentation/effects.h"
#include "utils/log.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define FX_PI 3.14159265f
#define MAX_LAYERS 5

// One kind of particle in a burst. Speeds are in units per tick, angles in radians: 0 points away from the other
// HAR (behind the one that was hit), -pi/2 points up.
typedef struct fx_layer {
    fx_shape shape;
    bool additive; // adds light; otherwise covers what is behind
    int count_min, count_max;
    float speed_min, speed_max;
    float angle, spread; // direction, and how far either side of it
    float gravity;       // units per tick per tick, down
    float drag;          // velocity falls by exp(-drag) per tick
    float life_min, life_max;
    float size0, size1; // half width at birth and at the end of life
    float stretch;      // streaks: half length per unit of speed
    float jitter;       // spawn within this radius
    float offset_y;     // spawn this far below (+) or above (-) the event's position
    float c0[4], c1[4]; // colour and strength at birth and at the end of life
    bool floor;         // stops at the arena floor
} fx_layer;

typedef struct fx_emitter {
    int layer_count;
    fx_layer layers[MAX_LAYERS];
} fx_emitter;

// clang-format off
#define SPARK_COLOURS {1.0f, 0.95f, 0.75f, 1.0f}, {1.0f, 0.45f, 0.1f, 0.0f}
static const fx_emitter emitters[PRESENTATION_EVENT_TYPE_COUNT] = {
    [PRESENTATION_EVENT_HIT] = {3, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 4, 4, 9, 13, 0, 0, 0, {1.0f, 0.95f, 0.8f, 0.9f}, {1.0f, 0.7f, 0.4f, 0.0f}, false},
        {FX_SHAPE_STREAK, true, 14, 20, 3, 8, 0, 1.3f, 0.35f, 0.12f, 6, 12, 0.9f, 0.5f, 1.2f, 2, 0, SPARK_COLOURS, false},
        {FX_SHAPE_GLOW, true, 5, 8, 1, 3, -FX_PI / 2, FX_PI, 0.15f, 0.05f, 10, 18, 1.6f, 0.6f, 0, 3, 0, {1.0f, 0.7f, 0.3f, 0.9f}, {1.0f, 0.3f, 0.05f, 0.0f}, false},
    }},
    [PRESENTATION_EVENT_HIT_PROJECTILE] = {3, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 5, 5, 11, 16, 0, 0, 0, {1.0f, 0.8f, 0.5f, 0.9f}, {1.0f, 0.4f, 0.1f, 0.0f}, false},
        {FX_SHAPE_STREAK, true, 14, 20, 3, 8, 0, 1.5f, 0.3f, 0.12f, 6, 12, 0.9f, 0.5f, 1.2f, 3, 0, {1.0f, 0.85f, 0.5f, 1.0f}, {1.0f, 0.25f, 0.05f, 0.0f}, false},
        {FX_SHAPE_SMOKE, false, 3, 4, 0.4f, 1.2f, -FX_PI / 2, FX_PI, -0.04f, 0.08f, 16, 26, 3, 9, 0, 4, 0, {0.3f, 0.28f, 0.26f, 0.45f}, {0.2f, 0.2f, 0.2f, 0.0f}, false},
    }},
    [PRESENTATION_EVENT_HIT_HAZARD] = {2, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 5, 5, 12, 20, 0, 0, 0, {0.75f, 0.9f, 1.0f, 1.0f}, {0.3f, 0.5f, 1.0f, 0.0f}, false},
        {FX_SHAPE_STREAK, true, 16, 24, 4, 9, 0, FX_PI, 0.05f, 0.15f, 4, 9, 0.8f, 0.5f, 1.8f, 4, 0, {0.85f, 0.95f, 1.0f, 1.0f}, {0.3f, 0.5f, 1.0f, 0.0f}, false},
    }},
    [PRESENTATION_EVENT_BLOCK] = {2, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 3, 3, 6, 9, 0, 0, 0, {0.55f, 0.85f, 1.0f, 0.9f}, {0.2f, 0.5f, 1.0f, 0.0f}, false},
        {FX_SHAPE_STREAK, true, 8, 12, 2, 5, 0, 0.9f, 0.2f, 0.15f, 4, 8, 0.8f, 0.4f, 1.4f, 1, 0, {0.5f, 0.8f, 1.0f, 1.0f}, {0.15f, 0.4f, 1.0f, 0.0f}, false},
    }},
    [PRESENTATION_EVENT_BLOCK_PROJECTILE] = {2, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 3, 3, 7, 10, 0, 0, 0, {0.55f, 0.85f, 1.0f, 0.9f}, {0.2f, 0.5f, 1.0f, 0.0f}, false},
        {FX_SHAPE_STREAK, true, 8, 12, 2, 5, 0, 1.1f, 0.2f, 0.15f, 4, 8, 0.8f, 0.4f, 1.4f, 2, 0, {0.5f, 0.8f, 1.0f, 1.0f}, {0.15f, 0.4f, 1.0f, 0.0f}, false},
    }},
    [PRESENTATION_EVENT_WALL] = {2, {
        {FX_SHAPE_CHUNK, false, 6, 10, 2, 5, -FX_PI / 2, 1.2f, 0.4f, 0.02f, 14, 22, 1.3f, 1.0f, 1.0f, 10, -50, {0.45f, 0.42f, 0.4f, 1.0f}, {0.3f, 0.28f, 0.26f, 0.0f}, true},
        {FX_SHAPE_SMOKE, false, 4, 6, 0.5f, 1.5f, -FX_PI / 2, FX_PI, -0.02f, 0.08f, 18, 30, 5, 14, 0, 10, -40, {0.55f, 0.5f, 0.45f, 0.45f}, {0.5f, 0.47f, 0.43f, 0.0f}, false},
    }},
    [PRESENTATION_EVENT_LAND] = {1, {
        {FX_SHAPE_SMOKE, false, 6, 8, 1, 2.5f, -FX_PI / 2, 1.45f, 0.06f, 0.15f, 12, 20, 4, 10, 0, 8, -2, {0.6f, 0.55f, 0.5f, 0.35f}, {0.55f, 0.5f, 0.45f, 0.0f}, false},
    }},
    [PRESENTATION_EVENT_SCRAP] = {3, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 5, 5, 14, 22, 0, 0, -50, {1.0f, 0.85f, 0.6f, 0.9f}, {1.0f, 0.4f, 0.1f, 0.0f}, false},
        {FX_SHAPE_CHUNK, false, 10, 14, 2, 6, -FX_PI / 2, 1.3f, 0.4f, 0.02f, 24, 40, 1.4f, 1.1f, 1.0f, 12, -50, {0.4f, 0.4f, 0.42f, 1.0f}, {0.25f, 0.25f, 0.27f, 0.0f}, true},
        {FX_SHAPE_STREAK, true, 12, 16, 3, 8, -FX_PI / 2, FX_PI, 0.35f, 0.1f, 8, 16, 0.9f, 0.5f, 1.2f, 12, -50, SPARK_COLOURS, false},
    }},
    [PRESENTATION_EVENT_DEFEAT] = {5, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 6, 6, 24, 40, 0, 0, -50, {1.0f, 0.9f, 0.7f, 1.0f}, {1.0f, 0.5f, 0.2f, 0.0f}, false},
        {FX_SHAPE_GLOW, true, 12, 16, 1, 3, -FX_PI / 2, FX_PI, -0.05f, 0.1f, 10, 16, 6, 12, 0, 12, -50, {1.0f, 0.7f, 0.3f, 0.9f}, {0.8f, 0.2f, 0.05f, 0.0f}, false},
        {FX_SHAPE_SMOKE, false, 10, 14, 0.6f, 2, -FX_PI / 2, FX_PI, -0.08f, 0.05f, 30, 50, 8, 20, 0, 12, -50, {0.25f, 0.22f, 0.2f, 0.6f}, {0.15f, 0.15f, 0.15f, 0.0f}, false},
        {FX_SHAPE_STREAK, true, 20, 30, 4, 10, -FX_PI / 2, FX_PI, 0.35f, 0.08f, 10, 20, 1.0f, 0.5f, 1.2f, 10, -50, SPARK_COLOURS, false},
        {FX_SHAPE_CHUNK, false, 8, 12, 3, 7, -FX_PI / 2, 1.2f, 0.4f, 0.02f, 25, 40, 1.5f, 1.2f, 1.0f, 12, -50, {0.3f, 0.3f, 0.32f, 1.0f}, {0.2f, 0.2f, 0.22f, 0.0f}, true},
    }},
    [PRESENTATION_EVENT_DESTRUCTION] = {5, {
        {FX_SHAPE_GLOW, true, 1, 1, 0, 0, 0, 0, 0, 0, 8, 8, 30, 60, 0, 0, -50, {1.0f, 0.9f, 0.7f, 1.0f}, {1.0f, 0.5f, 0.2f, 0.0f}, false},
        {FX_SHAPE_GLOW, true, 20, 28, 1, 4, -FX_PI / 2, FX_PI, -0.05f, 0.1f, 12, 20, 7, 14, 0, 16, -50, {1.0f, 0.7f, 0.3f, 0.9f}, {0.8f, 0.2f, 0.05f, 0.0f}, false},
        {FX_SHAPE_SMOKE, false, 16, 22, 0.6f, 2.5f, -FX_PI / 2, FX_PI, -0.08f, 0.05f, 36, 60, 9, 24, 0, 16, -50, {0.22f, 0.2f, 0.18f, 0.65f}, {0.12f, 0.12f, 0.12f, 0.0f}, false},
        {FX_SHAPE_STREAK, true, 36, 48, 4, 11, -FX_PI / 2, FX_PI, 0.35f, 0.08f, 12, 24, 1.0f, 0.5f, 1.2f, 14, -50, SPARK_COLOURS, false},
        {FX_SHAPE_CHUNK, false, 16, 22, 3, 8, -FX_PI / 2, 1.3f, 0.4f, 0.02f, 30, 50, 1.6f, 1.3f, 1.0f, 16, -50, {0.3f, 0.3f, 0.32f, 1.0f}, {0.2f, 0.2f, 0.22f, 0.0f}, true},
    }},
};
// clang-format on

// The light of a burst. It rises to full strength in attack ticks, then dies down until life. Flicker varies the
// strength by up to that fraction, smoothly, about twice a tick.
typedef struct fx_light {
    float r, g, b;
    float strength;
    float radius;
    float attack, life;
    float offset_y; // this far below (+) or above (-) the event's position
    float flicker;
} fx_light;

// clang-format off
static const fx_light lights[PRESENTATION_EVENT_TYPE_COUNT] = {
    [PRESENTATION_EVENT_HIT] =              {1.0f, 0.85f, 0.6f,  0.5f,  50, 0, 10,   0, 0.0f},
    [PRESENTATION_EVENT_HIT_PROJECTILE] =   {1.0f, 0.65f, 0.3f,  0.6f,  60, 0, 14,   0, 0.15f},
    [PRESENTATION_EVENT_HIT_HAZARD] =       {0.5f, 0.7f,  1.0f,  0.7f,  70, 0, 16,   0, 0.5f},
    [PRESENTATION_EVENT_BLOCK] =            {0.45f, 0.7f, 1.0f,  0.35f, 40, 0, 7,    0, 0.0f},
    [PRESENTATION_EVENT_BLOCK_PROJECTILE] = {0.45f, 0.7f, 1.0f,  0.4f,  45, 0, 8,    0, 0.0f},
    [PRESENTATION_EVENT_SCRAP] =            {1.0f, 0.6f,  0.25f, 0.5f,  60, 0, 20, -50, 0.3f},
    [PRESENTATION_EVENT_DEFEAT] =           {1.0f, 0.7f,  0.35f, 0.8f,  90, 2, 40, -50, 0.35f},
    [PRESENTATION_EVENT_DESTRUCTION] =      {1.0f, 0.65f, 0.3f,  1.0f, 110, 3, 60, -50, 0.4f},
};
// clang-format on

typedef struct fx_key {
    uint32_t tick;
    uint8_t type;
    uint8_t player;
    uint16_t ordinal;
    bool used;
    bool pending;  // waiting to be confirmed after a rewind
    bool started;  // started a burst (it may be over by now)
    int16_t burst; // index into bursts while that burst is drawn, or -1
} fx_key;

typedef struct fx_burst {
    bool active;
    uint8_t type;
    int8_t direction;
    uint32_t tick;
    float x, y;
    uint32_t seed;
    float life; // ticks after which every particle is gone
} fx_burst;

static fx_key keys[EFFECTS_MAX_KEYS];
static fx_burst bursts[EFFECTS_MAX_BURSTS];
static uint32_t cursor = 0;
static uint32_t last_tick = 0;
static unsigned int last_scene = 0;
static bool started = false;
static effects_stats stats;
static FILE *trace_file = NULL;

// Integer hash (lowbias32): the same input always gives the same, well-spread output.
static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static float hash01(uint32_t seed, uint32_t a, uint32_t b) {
    const uint32_t h = hash32(seed ^ hash32(a * 0x9e3779b9U + b));
    return (float)(h >> 8) / 16777216.0f;
}

static float mixf(float a, float b, float t) {
    return a + (b - a) * t;
}

static void clear_all(void) {
    memset(keys, 0, sizeof(keys));
    memset(bursts, 0, sizeof(bursts));
}

void effects_reset(void) {
    clear_all();
    cursor = presentation_events_cursor();
    started = false;
}

const effects_stats *effects_get_stats(void) {
    return &stats;
}

bool effects_trace_open(const path *filename) {
    if(!path_is_set(filename)) {
        return true;
    }
    trace_file = path_fopen(filename, "wb");
    if(trace_file == NULL) {
        log_error("Unable to open effects trace file %s", path_c(filename));
        return false;
    }
    return true;
}

void effects_trace_close(void) {
    if(trace_file != NULL) {
        fclose(trace_file);
        trace_file = NULL;
    }
}

static float emitter_life(const fx_emitter *e) {
    const float light_life = lights[e - emitters].strength > 0.0f ? lights[e - emitters].life : 0.0f;
    float life = light_life;
    for(int i = 0; i < e->layer_count; i++) {
        life = fmaxf(life, e->layers[i].life_max);
    }
    return life;
}

// Stop drawing a burst, and forget it in the key that started it.
static void end_burst(int index) {
    if(index < 0 || index >= EFFECTS_MAX_BURSTS) {
        return;
    }
    bursts[index].active = false;
    for(int i = 0; i < EFFECTS_MAX_KEYS; i++) {
        if(keys[i].used && keys[i].burst == index) {
            keys[i].burst = -1;
        }
    }
}

// Events that come every tick while something lasts (a HAR held against the wall) start a burst at most this often.
static uint32_t min_ticks_between(presentation_event_type type) {
    switch(type) {
        case PRESENTATION_EVENT_WALL:
            return 8;
        case PRESENTATION_EVENT_LAND:
            return 4;
        default:
            return 0;
    }
}

static bool started_recently(const presentation_event *ev) {
    const uint32_t gap = min_ticks_between(ev->type);
    for(int i = 0; gap > 0 && i < EFFECTS_MAX_KEYS; i++) {
        const fx_key *k = &keys[i];
        if(k->used && !k->pending && k->started && k->type == ev->type && k->player == ev->player_id &&
           k->tick < ev->tick && k->tick + gap > ev->tick) {
            return true;
        }
    }
    return false;
}

// A free slot, or the oldest burst.
static int take_burst(void) {
    int oldest = 0;
    for(int i = 0; i < EFFECTS_MAX_BURSTS; i++) {
        if(!bursts[i].active) {
            return i;
        }
        if(bursts[i].tick < bursts[oldest].tick) {
            oldest = i;
        }
    }
    end_burst(oldest);
    return oldest;
}

// A free key slot, or the oldest key.
static int take_key(void) {
    int oldest = 0;
    for(int i = 0; i < EFFECTS_MAX_KEYS; i++) {
        if(!keys[i].used) {
            return i;
        }
        if(keys[i].tick < keys[oldest].tick) {
            oldest = i;
        }
    }
    return oldest;
}

static void start_burst(fx_key *key, const presentation_event *ev, uint32_t now) {
    const fx_emitter *e = &emitters[ev->type];
    key->burst = -1;
    key->started = false;
    if((e->layer_count == 0 && lights[ev->type].strength <= 0.0f) || started_recently(ev)) {
        return;
    }
    const float life = emitter_life(e);
    if((float)now - (float)ev->tick > life) {
        return; // over before it could be seen
    }
    const int index = take_burst();
    fx_burst *b = &bursts[index];
    b->active = true;
    b->type = (uint8_t)ev->type;
    b->direction = (int8_t)(ev->direction < 0 ? -1 : 1);
    b->tick = ev->tick;
    b->x = (float)ev->pos.x;
    b->y = (float)ev->pos.y;
    b->seed = hash32(ev->tick * 2654435761U ^ hash32(((uint32_t)ev->type << 8) | ((uint32_t)ev->player_id << 16) |
                                                     ((uint32_t)key->ordinal << 20)));
    b->life = life;
    key->burst = (int16_t)index;
    key->started = true;
    stats.bursts++;
    if(ev->replayed || ev->tick + 1 < now) {
        stats.late++;
    }
}

static void trace_line(const char *what, const fx_key *key, const presentation_event *ev) {
    if(trace_file == NULL) {
        return;
    }
    if(ev != NULL) {
        fprintf(trace_file, "%" PRIu32 " %s p%u %d %d\n", ev->tick, what, ev->player_id + 1u, ev->pos.x, ev->pos.y);
    } else {
        fprintf(trace_file, "%" PRIu32 " cancel %s p%u #%u\n", key->tick,
                presentation_event_name((presentation_event_type)key->type), key->player + 1u, key->ordinal);
    }
}

static void read_event(const presentation_event *ev, uint32_t now, bool log) {
    if(ev->type == PRESENTATION_EVENT_REWIND) {
        for(int i = 0; i < EFFECTS_MAX_KEYS; i++) {
            if(keys[i].used && keys[i].tick >= ev->tick) {
                keys[i].pending = true;
            }
        }
        return;
    }
    if(ev->type >= PRESENTATION_EVENT_TYPE_COUNT) {
        return;
    }
    // Its number among the events of the same tick, type and player seen since the last rewind
    uint16_t ordinal = 0;
    for(int i = 0; i < EFFECTS_MAX_KEYS; i++) {
        const fx_key *k = &keys[i];
        if(k->used && !k->pending && k->tick == ev->tick && k->type == ev->type && k->player == ev->player_id) {
            ordinal++;
        }
    }
    for(int i = 0; i < EFFECTS_MAX_KEYS; i++) {
        fx_key *k = &keys[i];
        if(k->used && k->pending && k->tick == ev->tick && k->type == ev->type && k->player == ev->player_id &&
           k->ordinal == ordinal) {
            k->pending = false; // shown already: keep it as it is
            stats.matched++;
            return;
        }
    }
    fx_key *k = &keys[take_key()];
    if(k->used) {
        end_burst(k->burst);
    }
    k->used = true;
    k->pending = false;
    k->tick = ev->tick;
    k->type = (uint8_t)ev->type;
    k->player = ev->player_id;
    k->ordinal = ordinal;
    start_burst(k, ev, now);
    if(log) {
        trace_line(presentation_event_name(ev->type), k, ev);
    }
}

void effects_update(uint32_t tick, unsigned int scene_id, bool log) {
    presentation_event events[PRESENTATION_EVENT_CAPACITY];
    int count = 0;
    bool rewound = false;
    while(count < PRESENTATION_EVENT_CAPACITY && presentation_events_read(&cursor, &events[count])) {
        rewound |= events[count].type == PRESENTATION_EVENT_REWIND;
        count++;
    }

    // Another scene, or a new game state (the next REC): what came before is gone
    if(started && (scene_id != last_scene || (tick < last_tick && !rewound))) {
        clear_all();
        count = 0; // can't tell which game state these belong to
    }
    started = true;
    last_scene = scene_id;
    last_tick = tick;

    for(int i = 0; i < count; i++) {
        read_event(&events[i], tick, log);
    }

    for(int i = 0; i < EFFECTS_MAX_KEYS; i++) {
        fx_key *k = &keys[i];
        if(!k->used) {
            continue;
        }
        if(k->pending && k->tick < tick) {
            // The simulation is past this tick again and the event did not come back: it didn't happen
            if(log) {
                trace_line(NULL, k, NULL);
            }
            end_burst(k->burst);
            k->used = false;
            stats.cancelled++;
        } else if(!k->pending && k->tick + EFFECTS_KEY_TICKS < tick) {
            k->used = false; // too old to be rolled back
        }
    }
    for(int i = 0; i < EFFECTS_MAX_BURSTS; i++) {
        if(bursts[i].active && (float)tick - (float)bursts[i].tick > bursts[i].life + 1.0f) {
            end_burst(i);
        }
    }
}

int effects_active_bursts(void) {
    int n = 0;
    for(int i = 0; i < EFFECTS_MAX_BURSTS; i++) {
        n += bursts[i].active;
    }
    return n;
}

// Where a particle is after t ticks: constant gravity, and drag that slows it down exponentially.
static void motion(const fx_layer *l, float vx, float vy, float t, float *x, float *y, float *svx, float *svy) {
    if(l->drag > 0.0f) {
        const float decay = expf(-l->drag * t);
        const float f = (1.0f - decay) / l->drag;
        *x = vx * f;
        *y = vy * f + l->gravity * (t - f) / l->drag;
        *svx = vx * decay;
        *svy = vy * decay + l->gravity * f;
    } else {
        *x = vx * t;
        *y = vy * t + 0.5f * l->gravity * t * t;
        *svx = vx;
        *svy = vy + l->gravity * t;
    }
}

static int build_burst(const fx_burst *b, float age, fx_particle *out, int max) {
    const fx_emitter *e = &emitters[b->type];
    int n = 0;
    for(int li = 0; li < e->layer_count; li++) {
        const fx_layer *l = &e->layers[li];
        const uint32_t seed = b->seed + (uint32_t)li * 0x632be5abU;
        const int range = l->count_max - l->count_min + 1;
        const int count = l->count_min + (int)(hash01(seed, 0xffff, 0) * (float)range);
        for(int i = 0; i < count; i++) {
            const uint32_t p = (uint32_t)i + 1;
            const float life = mixf(l->life_min, l->life_max, hash01(seed, p, 1));
            if(age > life) {
                continue;
            }
            if(n >= max) {
                stats.dropped++;
                continue;
            }
            const float k = life > 0.0f ? age / life : 1.0f;
            const float speed = mixf(l->speed_min, l->speed_max, hash01(seed, p, 2));
            float angle = l->angle + (hash01(seed, p, 3) * 2.0f - 1.0f) * l->spread;
            float vx = cosf(angle) * speed;
            const float vy = sinf(angle) * speed;
            // Angle 0 points away from the other HAR: behind the one that was hit, against its facing
            vx *= (float)-b->direction;
            const float jr = l->jitter * sqrtf(hash01(seed, p, 4));
            const float ja = hash01(seed, p, 5) * 2.0f * FX_PI;
            float dx, dy, svx, svy;
            motion(l, vx, vy, age, &dx, &dy, &svx, &svy);
            fx_particle *o = &out[n];
            o->x = b->x + cosf(ja) * jr + dx;
            o->y = b->y + l->offset_y + sinf(ja) * jr + dy;
            if(l->floor && o->y > EFFECTS_FLOOR_Y) {
                o->y = EFFECTS_FLOOR_Y;
                svx = svy = 0.0f;
            }
            o->size = mixf(l->size0, l->size1, k);
            o->ax = o->ay = 0.0f;
            if(l->shape == FX_SHAPE_STREAK) {
                o->ax = svx * l->stretch;
                o->ay = svy * l->stretch;
                if(fabsf(o->ax) + fabsf(o->ay) < o->size) {
                    o->ax = o->size; // too slow to have a direction: a dot
                }
            } else if(l->shape == FX_SHAPE_CHUNK) {
                // Spins for a while, then lies still
                const float spin = (hash01(seed, p, 6) * 2.0f - 1.0f) * 0.4f * fminf(age, 6.0f);
                const float rot = hash01(seed, p, 7) * 2.0f * FX_PI + spin;
                const float len = o->size * mixf(1.0f, 2.2f, hash01(seed, p, 8));
                o->ax = cosf(rot) * len;
                o->ay = sinf(rot) * len;
            }
            const float strength = mixf(l->c0[3], l->c1[3], k);
            o->r = mixf(l->c0[0], l->c1[0], k) * strength;
            o->g = mixf(l->c0[1], l->c1[1], k) * strength;
            o->b = mixf(l->c0[2], l->c1[2], k) * strength;
            o->a = l->additive ? 0.0f : strength;
            o->shape = (float)l->shape;
            o->variant = hash01(seed, p, 9);
            n++;
        }
    }
    return n;
}

int effects_build(float time, fx_particle *out, int max) {
    int n = 0;
    // Oldest first, so newer effects are drawn on top
    int order[EFFECTS_MAX_BURSTS];
    int count = 0;
    for(int i = 0; i < EFFECTS_MAX_BURSTS; i++) {
        if(bursts[i].active) {
            int j = count++;
            while(j > 0 && bursts[order[j - 1]].tick > bursts[i].tick) {
                order[j] = order[j - 1];
                j--;
            }
            order[j] = i;
        }
    }
    for(int i = 0; i < count; i++) {
        const fx_burst *b = &bursts[order[i]];
        const float age = time - (float)b->tick;
        if(age < 0.0f || age > b->life) {
            continue;
        }
        n += build_burst(b, age, out + n, max - n);
    }
    return n;
}

// Strength of a burst's light after age ticks, 0 when it is out.
static float light_strength(const fx_light *l, uint32_t seed, float age) {
    if(l->strength <= 0.0f || age < 0.0f || age >= l->life) {
        return 0.0f;
    }
    float s;
    if(age < l->attack) {
        s = age / l->attack;
    } else {
        const float k = 1.0f - (age - l->attack) / (l->life - l->attack);
        s = k * k;
    }
    if(l->flicker > 0.0f) {
        // Smooth noise: a random value every half tick, blended between
        const float u = age * 2.0f;
        const float i = floorf(u);
        const float t = u - i;
        const float a = hash01(seed, 0x5eed, (uint32_t)i);
        const float b = hash01(seed, 0x5eed, (uint32_t)i + 1);
        const float n = mixf(a, b, t * t * (3.0f - 2.0f * t));
        s *= 1.0f - l->flicker * n;
    }
    return s * l->strength;
}

int effects_build_lights(float time, video_light *out, int max) {
    int n = 0;
    float weakest_strength[VIDEO_MAX_LIGHTS];
    for(int i = 0; i < EFFECTS_MAX_BURSTS && max > 0; i++) {
        const fx_burst *b = &bursts[i];
        if(!b->active) {
            continue;
        }
        const fx_light *l = &lights[b->type];
        const float s = light_strength(l, b->seed, time - (float)b->tick);
        if(s <= 0.0f) {
            continue;
        }
        int slot = n;
        if(n >= max || n >= VIDEO_MAX_LIGHTS) {
            // Full: replace the weakest light if this one is stronger
            slot = 0;
            for(int j = 1; j < n; j++) {
                if(weakest_strength[j] < weakest_strength[slot]) {
                    slot = j;
                }
            }
            if(weakest_strength[slot] >= s) {
                continue;
            }
        } else {
            n++;
        }
        video_light *o = &out[slot];
        o->x = b->x;
        o->y = b->y + l->offset_y;
        o->radius = l->radius;
        o->height = l->radius * 0.35f;
        o->r = l->r * s;
        o->g = l->g * s;
        o->b = l->b * s;
        weakest_strength[slot] = s;
    }
    return n;
}
