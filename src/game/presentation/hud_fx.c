#include "game/presentation/hud_fx.h"
#include "console/console.h"
#include "resources/fonts.h"
#include "utils/allocator.h"
#include "utils/miscmath.h"
#include "video/enums.h"
#include "video/hd_pack.h"
#include "video/hud_font.h"
#include "video/video.h"

#include <stdio.h>
#include <string.h>

// The classic HUD's layout (arena.c, score.c), in 320x200 units
#define BAR_X_LEFT 4
#define BAR_X_RIGHT 216
#define BAR_W 101
#define HEALTH_Y 4
#define HEALTH_H 8
#define ENDURANCE_Y 13
#define ENDURANCE_H 4
#define NAME_X_LEFT 4
#define NAME_X_RIGHT 161
#define NAME_Y 18
#define HAR_Y 25
#define SCORE_X_LEFT 4
#define SCORE_X_RIGHT 316
#define SCORE_Y 32
#define PING_X_LEFT 5
#define PING_X_RIGHT 160
#define PING_Y 40
#define FRAME_WIDTH 0.5f   // units of frame around a bar
#define SHADOW_OFFSET 0.5f // units the letters' shadow lies right of and below them

static video_hud_font hud_font;
static bool hud_font_tried = false;

void hud_trail_reset(hud_trail *trail) {
    memset(trail, 0, sizeof(*trail));
}

void hud_trail_observe(hud_trail *trail, const render_snapshot *snapshot) {
    if(!snapshot->hud.valid) {
        trail->valid = false;
        return;
    }
    if(!trail->valid || trail->scene_id != snapshot->scene_id) {
        hud_trail_reset(trail);
        trail->valid = true;
        trail->scene_id = snapshot->scene_id;
    }
    for(int i = 0; i < 2; i++) {
        // A tick seen again (after a rollback) replaces it and every tick after it
        int n = trail->count[i];
        while(n > 0 && trail->past[i][n - 1].tick >= snapshot->tick) {
            n--;
        }
        if(n == HUD_TRAIL_HISTORY) {
            memmove(&trail->past[i][0], &trail->past[i][1], sizeof(trail->past[i][0]) * (HUD_TRAIL_HISTORY - 1));
            n--;
        }
        trail->past[i][n].tick = snapshot->tick;
        trail->past[i][n].health = hud_health_fill(&snapshot->hud.players[i]);
        trail->count[i] = n + 1;
    }
}

float hud_health_fill(const snap_hud_player *player) {
    if(player->health_max <= 0) {
        return 0.0f;
    }
    return (float)clamp(player->health, 0, player->health_max) / (float)player->health_max;
}

float hud_endurance_fill(const snap_hud_player *player) {
    // Below 0 (stunned), the classic bar is empty
    if(player->endurance_max <= 0 || (float)player->endurance < 0) {
        return 0.0f;
    }
    return clampf(((float)player->endurance_max - (float)player->endurance) / (float)player->endurance_max, 0.0f, 1.0f);
}

static float trail_value(const hud_trail *trail, int player, uint32_t tick, float time, float fill) {
    float value = fill;
    if(trail == NULL || !trail->valid) {
        return value;
    }
    for(int k = 0; k < trail->count[player]; k++) {
        const uint32_t t = trail->past[player][k].tick;
        if(t > tick) {
            break; // after the tick drawn (not yet taken back by a rollback)
        }
        const float age = time - (float)t - HUD_TRAIL_HOLD;
        const float v = trail->past[player][k].health - HUD_TRAIL_DRAIN * (age > 0.0f ? age : 0.0f);
        value = v > value ? v : value;
    }
    return value > 1.0f ? 1.0f : value;
}

void hud_model_build(const render_snapshot *snapshot, const hud_trail *trail, float time, hud_model *out) {
    memset(out, 0, sizeof(*out));
    out->hud = &snapshot->hud;
    out->visible = snapshot->hud.valid && !snapshot->hud.hidden;
    if(!out->visible) {
        return;
    }
    const bool flash_on = (snapshot->tick / HUD_FLASH_TICKS) % 2 == 1;
    for(int i = 0; i < 2; i++) {
        const snap_hud_player *p = &snapshot->hud.players[i];
        out->health[i].fill = hud_health_fill(p);
        out->health[i].trail = trail_value(trail, i, snapshot->tick, time, out->health[i].fill);
        const float en = hud_endurance_fill(p);
        out->endurance[i].fill = en;
        out->endurance[i].trail = en;
        out->endurance[i].flash = en * 100 < 50; // as arena.c
        out->endurance[i].flash_on = out->endurance[i].flash && flash_on;
    }
}

static video_hud_item *add_item(video_hud *out, uint8_t kind, uint8_t color, uint8_t anchor, float amount, float x,
                                float y, float w, float h) {
    if(out->count >= VIDEO_HUD_MAX_ITEMS) {
        return NULL;
    }
    video_hud_item *item = &out->items[out->count++];
    item->x = x;
    item->y = y;
    item->w = w;
    item->h = h;
    item->anchor_amount = amount;
    item->alpha = 1.0f;
    item->kind = kind;
    item->color = color;
    item->anchor = anchor;
    item->glyph = 0;
    memset(item->rgba, 0, sizeof(item->rgba));
    return item;
}

// A bar of the classic HUD: player 1's bars are full at their left end and empty towards it (PROGRESSBAR_RIGHT),
// player 2's the other way around.
static void add_bar(video_hud *out, const hud_bar_model *bar, int player, float y, float h, uint8_t fill_color) {
    const uint8_t anchor = player == 0 ? VIDEO_ANCHOR_LEFT : VIDEO_ANCHOR_RIGHT;
    const float x = player == 0 ? BAR_X_LEFT : BAR_X_RIGHT;
    const float w = BAR_W;
    add_item(out, VIDEO_HUD_RECT, VIDEO_HUD_FRAME, anchor, 1.0f, x - FRAME_WIDTH, y - FRAME_WIDTH, w + 2 * FRAME_WIDTH,
             h + 2 * FRAME_WIDTH);
    add_item(out, VIDEO_HUD_RECT, bar->flash_on ? VIDEO_HUD_BACK_FLASH : VIDEO_HUD_BACK, anchor, 1.0f, x, y, w, h);
    const float fill_w = w * bar->fill;
    const float trail_w = w * bar->trail;
    if(trail_w > fill_w) {
        const float tx = player == 0 ? x + w - trail_w : x + fill_w;
        add_item(out, VIDEO_HUD_RECT, VIDEO_HUD_TRAIL, anchor, 1.0f, tx, y, trail_w - fill_w, h);
    }
    if(fill_w > 0.0f) {
        add_item(out, VIDEO_HUD_RECT, fill_color, anchor, 1.0f, player == 0 ? x + w - fill_w : x, y, fill_w, h);
    }
}

int hud_text_width(const char *text) {
    return (int)strlen(text) * HUD_FONT_CELL;
}

typedef struct hud_text_run {
    const char *text;
    float x, y;
    uint8_t anchor;
    float amount;
} hud_text_run;

static void add_text(video_hud *out, const video_hud_font *font, const hud_text_run *run, uint8_t color, float dx,
                     float dy) {
    const float cell_w = (float)font->glyph_w;
    const float cell_h = (float)font->glyph_h;
    float x = run->x + dx;
    for(const char *ch = run->text; *ch != 0; ch++, x += HUD_FONT_CELL) {
        const int glyph = (int)(unsigned char)*ch - VIDEO_HUD_FIRST_GLYPH;
        if(glyph <= 0 || glyph >= font->count) {
            continue; // the space, or not in the font
        }
        video_hud_item *item =
            add_item(out, VIDEO_HUD_GLYPH, color, run->anchor, run->amount, x, run->y + dy, cell_w, cell_h);
        if(item != NULL) {
            item->glyph = (uint8_t)glyph;
        }
    }
}

static int collect_texts(const hud_model *model, hud_text_run *runs, int max, char ping_text[2][24]) {
    int n = 0;
    for(int i = 0; i < 2; i++) {
        const snap_hud_player *p = &model->hud->players[i];
        const uint8_t anchor = i == 0 ? VIDEO_ANCHOR_LEFT : VIDEO_ANCHOR_RIGHT;
        if(p->show_name && n + 2 <= max) {
            const float name_x =
                i == 0 ? NAME_X_LEFT : (float)(NAME_X_RIGHT + HUD_TEXT_BOX_W - hud_text_width(p->name));
            const float har_x = i == 0 ? NAME_X_LEFT : (float)(NAME_X_RIGHT + HUD_TEXT_BOX_W - hud_text_width(p->har));
            runs[n++] = (hud_text_run){p->name, name_x, NAME_Y, anchor, 1.0f};
            runs[n++] = (hud_text_run){p->har, har_x, HAR_Y, anchor, 1.0f};
        }
        if(p->show_total && n < max) {
            const float x = i == 0 ? SCORE_X_LEFT : (float)(SCORE_X_RIGHT - hud_text_width(p->total));
            runs[n++] = (hud_text_run){p->total, x, SCORE_Y, anchor, 1.0f};
        }
        for(int t = 0; t < p->text_count && n < max; t++) {
            runs[n++] =
                (hud_text_run){p->texts[t].text, p->texts[t].x, p->texts[t].y, anchor, p->texts[t].anchor_amount};
        }
        if(p->ping >= 0 && n < max) {
            snprintf(ping_text[i], 24, "ping %d", p->ping);
            const float x =
                i == 0 ? PING_X_LEFT : (float)(PING_X_RIGHT + HUD_TEXT_BOX_W - hud_text_width(ping_text[i]));
            runs[n++] = (hud_text_run){ping_text[i], x, PING_Y, anchor, 1.0f};
        }
    }
    return n;
}

int hud_fx_build(const hud_model *model, const video_hud_font *font, video_hud *out) {
    out->count = 0;
    out->font = font;
    if(!model->visible) {
        return 0;
    }
    for(int i = 0; i < 2; i++) {
        add_bar(out, &model->health[i], i, HEALTH_Y, HEALTH_H, VIDEO_HUD_HEALTH);
        add_bar(out, &model->endurance[i], i, ENDURANCE_Y, ENDURANCE_H, VIDEO_HUD_ENDURANCE);
    }
    if(font == NULL) {
        return out->count;
    }
    hud_text_run runs[2 * (4 + SNAP_HUD_MAX_TEXTS)];
    char ping_text[2][24];
    const int n = collect_texts(model, runs, (int)(sizeof(runs) / sizeof(runs[0])), ping_text);
    // First the shadows of all letters, then the letters (as text_draw)
    for(int r = 0; r < n; r++) {
        add_text(out, font, &runs[r], VIDEO_HUD_TEXT_SHADOW, SHADOW_OFFSET, SHADOW_OFFSET);
    }
    for(int r = 0; r < n; r++) {
        add_text(out, font, &runs[r], VIDEO_HUD_TEXT, 0.0f, 0.0f);
    }
    return out->count;
}

const video_hud_font *hud_fx_font(void) {
    if(hud_font.texels != NULL) {
        return &hud_font;
    }
    if(hud_font_tried) {
        return NULL;
    }
    hud_font_tried = true;
    const font *small = fonts_get_font(FONT_SMALL);
    if(small == NULL) {
        return NULL;
    }
    const int w = HUD_FONT_CELL;
    const int h = HUD_FONT_CELL;
    uint8_t *bits = omf_calloc((size_t)(VIDEO_HUD_GLYPHS * w * h), 1);
    for(int g = 0; g < VIDEO_HUD_GLYPHS; g++) {
        const surface *glyph = font_get_surface(small, (char)(g + VIDEO_HUD_FIRST_GLYPH));
        if(glyph == NULL || glyph->data == NULL) {
            continue;
        }
        for(int y = 0; y < h && y < glyph->h; y++) {
            for(int x = 0; x < w && x < glyph->w; x++) {
                bits[(g * h + y) * w + x] = glyph->data[y * glyph->w + x] != 0 ? 1 : 0;
            }
        }
    }
    const bool ok = hud_font_build(&hud_font, w, h, VIDEO_HUD_GLYPHS, bits);
    omf_free(bits);
    return ok ? &hud_font : NULL;
}

void hud_fx_close(void) {
    hud_font_free(&hud_font);
    hud_font_tried = false;
}

bool hud_fx_replaces_classic(void) {
    return video_hd_presentation() && video_has_hud() && hd_pack_configured_hud() && !console_window_is_open();
}
