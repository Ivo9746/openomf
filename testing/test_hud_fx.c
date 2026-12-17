#include "common.h"
#include "game/common_defines.h"
#include "game/presentation/hud_fx.h"
#include "video/enums.h"
#include "video/hud_font.h"

#include <math.h>
#include <string.h>

// Snapshots and HUDs are large: keep them out of the stack.
static render_snapshot snap;
static hud_trail trail;
static video_hud hud;

static void setup(void) {
    memset(&snap, 0, sizeof(snap));
    snap.scene_id = SCENE_ARENA0;
    snap.tick = 100;
    snap.hud.valid = true;
    for(int i = 0; i < 2; i++) {
        snap_hud_player *p = &snap.hud.players[i];
        p->health = 300;
        p->health_max = 300;
        p->endurance = 0;
        p->endurance_max = 400;
        p->ping = -1;
        p->show_name = true;
        p->show_total = true;
        strcpy(p->name, i == 0 ? "CRYSTAL" : "SHIRRO");
        strcpy(p->har, i == 0 ? "JAGUAR" : "ELECTRA");
        strcpy(p->total, "0");
    }
    hud_trail_reset(&trail);
}

// Observe ticks first..last with player 1's health taken from health(tick)
static void observe(uint32_t first, uint32_t last, int health) {
    for(uint32_t t = first; t <= last; t++) {
        snap.tick = t;
        snap.hud.players[0].health = health;
        hud_trail_observe(&trail, &snap);
    }
}

// The bars are the values of the tick, as arena.c turns them into the classic bars: also between two ticks.
static void test_bars_show_the_tick(void) {
    setup();
    snap.hud.players[0].health = 100;
    snap.hud.players[0].endurance = 300; // a quarter of the rest left: flashing
    snap.hud.players[1].health = -20;    // below 0 is an empty bar
    snap.hud.players[1].endurance = 100;
    hud_model a, b;
    hud_model_build(&snap, NULL, 100.0f, &a);
    CU_ASSERT_TRUE(a.visible);
    CU_ASSERT_EQUAL(a.health[0].fill, 100.0f / 300.0f);
    CU_ASSERT_EQUAL(a.health[1].fill, 0.0f);
    CU_ASSERT_EQUAL(a.endurance[0].fill, 0.25f);
    CU_ASSERT_EQUAL(a.endurance[1].fill, 0.75f);
    CU_ASSERT_TRUE(a.endurance[0].flash);
    CU_ASSERT_FALSE(a.endurance[1].flash);
    CU_ASSERT_FALSE(a.health[0].flash);
    // Endurance below 0 (stunned): the classic bar is empty, and flashes
    snap.hud.players[1].endurance = -5;
    hud_model_build(&snap, NULL, 100.0f, &b);
    CU_ASSERT_EQUAL(b.endurance[1].fill, 0.0f);
    CU_ASSERT_TRUE(b.endurance[1].flash);
    snap.hud.players[1].endurance = 100;
    hud_model_build(&snap, NULL, 99.25f, &b);
    for(int i = 0; i < 2; i++) {
        CU_ASSERT_EQUAL(a.health[i].fill, b.health[i].fill);
        CU_ASSERT_EQUAL(a.endurance[i].fill, b.endurance[i].fill);
        CU_ASSERT_EQUAL(a.endurance[i].flash, b.endurance[i].flash);
    }

    // Hidden (--hide-ui) or no fight: nothing
    snap.hud.hidden = true;
    hud_model_build(&snap, NULL, 100.0f, &a);
    CU_ASSERT_FALSE(a.visible);
    CU_ASSERT_EQUAL(hud_fx_build(&a, NULL, &hud), 0);
    snap.hud.hidden = false;
    snap.hud.valid = false;
    hud_model_build(&snap, NULL, 100.0f, &a);
    CU_ASSERT_FALSE(a.visible);
}

// After a hit the trail holds the health before it for a moment, then drains to the fill at a steady speed.
static void test_damage_trail(void) {
    setup();
    observe(1, 50, 300);
    observe(51, 60, 150); // half the health taken at tick 51
    hud_model m;
    hud_model_build(&snap, &trail, 60.0f, &m);
    CU_ASSERT_EQUAL(m.health[0].fill, 0.5f);
    CU_ASSERT_DOUBLE_EQUAL(m.health[0].trail, 1.0f, 1e-6);
    CU_ASSERT_EQUAL(m.health[1].trail, m.health[1].fill); // player 2 took nothing

    // Draining from tick 50 + hold: halfway there, the trail is half as long
    const float drain_ticks = 0.5f / HUD_TRAIL_DRAIN;
    const float t = 50.0f + HUD_TRAIL_HOLD + drain_ticks / 2.0f;
    observe(61, (uint32_t)ceilf(t), 150);
    hud_model_build(&snap, &trail, t, &m);
    CU_ASSERT_DOUBLE_EQUAL(m.health[0].trail, 0.75f, 1e-4);

    // Between ticks the trail moves smoothly: a quarter tick later it is a quarter tick's drain shorter
    hud_model later;
    hud_model_build(&snap, &trail, t + 0.25f, &later);
    CU_ASSERT_DOUBLE_EQUAL(m.health[0].trail - later.health[0].trail, 0.25f * HUD_TRAIL_DRAIN, 1e-4);

    // And then it is gone
    const uint32_t end = (uint32_t)(50.0f + HUD_TRAIL_HOLD + drain_ticks) + 1;
    observe((uint32_t)ceilf(t) + 1, end, 150);
    hud_model_build(&snap, &trail, (float)end, &m);
    CU_ASSERT_EQUAL(m.health[0].trail, m.health[0].fill);
}

// A rollback that takes a hit back leaves no damage on the trail; a hit confirmed after a rollback stays on it.
static void test_trail_after_rollback(void) {
    setup();
    observe(1, 20, 300);
    observe(21, 25, 200); // predicted: a hit at tick 21
    // The rollback goes back to tick 21, where the hit did not happen after all
    observe(21, 30, 300);
    hud_model m;
    hud_model_build(&snap, &trail, 30.0f, &m);
    CU_ASSERT_EQUAL(m.health[0].fill, 1.0f);
    CU_ASSERT_EQUAL(m.health[0].trail, 1.0f);

    // The other way around: predicted no hit, the rollback shows one at tick 35
    observe(31, 40, 300);
    observe(35, 40, 100);
    hud_model_build(&snap, &trail, 40.0f, &m);
    CU_ASSERT_DOUBLE_EQUAL(m.health[0].fill, 1.0f / 3.0f, 1e-6);
    CU_ASSERT_DOUBLE_EQUAL(m.health[0].trail, 1.0f, 1e-6);

    // Drawing a tick before the newest seen (no entries from after it count)
    observe(41, 41, 0);
    snap.tick = 40;
    snap.hud.players[0].health = 100;
    hud_model_build(&snap, &trail, 40.0f, &m);
    CU_ASSERT_DOUBLE_EQUAL(m.health[0].trail, 1.0f, 1e-6);

    // A new scene starts afresh
    snap.scene_id = SCENE_ARENA1;
    observe(1, 1, 50);
    hud_model_build(&snap, &trail, 1.0f, &m);
    CU_ASSERT_EQUAL(m.health[0].trail, m.health[0].fill);
}

static const video_hud_item *find_rect(uint8_t color, uint8_t anchor, float y) {
    for(int i = 0; i < hud.count; i++) {
        const video_hud_item *it = &hud.items[i];
        if(it->kind == VIDEO_HUD_RECT && it->color == color && it->anchor == anchor && fabsf(it->y - y) < 1e-4f) {
            return it;
        }
    }
    return NULL;
}

// The classic HUD's layout: player 1's bars empty towards the left edge, player 2's towards the right edge.
static void test_layout(void) {
    setup();
    snap.hud.players[0].health = 150;
    snap.hud.players[1].health = 75;
    hud_model m;
    hud_model_build(&snap, NULL, 100.0f, &m);
    hud_fx_build(&m, NULL, &hud);
    const video_hud_item *p1 = find_rect(VIDEO_HUD_HEALTH, VIDEO_ANCHOR_LEFT, 4.0f);
    const video_hud_item *p2 = find_rect(VIDEO_HUD_HEALTH, VIDEO_ANCHOR_RIGHT, 4.0f);
    CU_ASSERT_PTR_NOT_NULL_FATAL(p1);
    CU_ASSERT_PTR_NOT_NULL_FATAL(p2);
    CU_ASSERT_DOUBLE_EQUAL(p1->w, 101.0f * 0.5f, 1e-4);
    CU_ASSERT_DOUBLE_EQUAL(p1->x + p1->w, 105.0f, 1e-4);
    CU_ASSERT_DOUBLE_EQUAL(p2->x, 216.0f, 1e-4);
    CU_ASSERT_DOUBLE_EQUAL(p2->w, 101.0f * 0.25f, 1e-4);
    CU_ASSERT_PTR_NOT_NULL(find_rect(VIDEO_HUD_ENDURANCE, VIDEO_ANCHOR_LEFT, 13.0f));
    CU_ASSERT_PTR_NOT_NULL(find_rect(VIDEO_HUD_BACK, VIDEO_ANCHOR_RIGHT, 13.0f));
    for(int i = 0; i < hud.count; i++) {
        CU_ASSERT_EQUAL(hud.items[i].kind, VIDEO_HUD_RECT); // no font: no letters
    }

    // An empty bar has no fill; a flashing one shows its other colour every HUD_FLASH_TICKS ticks
    snap.hud.players[1].health = 0;
    snap.hud.players[1].endurance = 350;
    snap.tick = HUD_FLASH_TICKS;
    hud_model_build(&snap, NULL, (float)snap.tick, &m);
    hud_fx_build(&m, NULL, &hud);
    CU_ASSERT_PTR_NULL(find_rect(VIDEO_HUD_HEALTH, VIDEO_ANCHOR_RIGHT, 4.0f));
    CU_ASSERT_PTR_NOT_NULL(find_rect(VIDEO_HUD_BACK_FLASH, VIDEO_ANCHOR_RIGHT, 13.0f));
    snap.tick = 2 * HUD_FLASH_TICKS;
    hud_model_build(&snap, NULL, (float)snap.tick, &m);
    hud_fx_build(&m, NULL, &hud);
    CU_ASSERT_PTR_NULL(find_rect(VIDEO_HUD_BACK_FLASH, VIDEO_ANCHOR_RIGHT, 13.0f));
}

// Texts: one letter per character but spaces, shadows first, player 2's right aligned to the edge of its box.
static void test_texts(void) {
    setup();
    uint8_t bits[VIDEO_HUD_GLYPHS * 36];
    memset(bits, 1, sizeof(bits)); // every glyph a full square
    video_hud_font font;
    CU_ASSERT_TRUE_FATAL(hud_font_build(&font, 6, 6, VIDEO_HUD_GLYPHS, bits));
    strcpy(snap.hud.players[1].name, "AB C");
    snap.hud.players[1].show_total = false;
    snap.hud.players[0].text_count = 1;
    strcpy(snap.hud.players[0].texts[0].text, "XY");
    snap.hud.players[0].texts[0].x = 150;
    snap.hud.players[0].texts[0].y = 90;
    snap.hud.players[0].texts[0].anchor_amount = 0.25f;
    hud_model m;
    hud_model_build(&snap, NULL, 100.0f, &m);
    const int count = hud_fx_build(&m, &font, &hud);
    int letters = 0, shadows = 0, first_letter = -1, last_shadow = -1;
    for(int i = 0; i < count; i++) {
        const video_hud_item *it = &hud.items[i];
        if(it->kind != VIDEO_HUD_GLYPH) {
            continue;
        }
        if(it->color == VIDEO_HUD_TEXT) {
            letters++;
            if(first_letter < 0) {
                first_letter = i;
            }
        } else {
            CU_ASSERT_EQUAL(it->color, VIDEO_HUD_TEXT_SHADOW);
            shadows++;
            last_shadow = i;
        }
    }
    // CRYSTAL JAGUAR 0, AB C (3 letters) ELECTRA, XY
    const int expected = 7 + 6 + 1 + 3 + 7 + 2;
    CU_ASSERT_EQUAL(letters, expected);
    CU_ASSERT_EQUAL(shadows, expected);
    CU_ASSERT_TRUE(last_shadow < first_letter);
    // "AB C": its last letter ends at the edge of player 2's text box (161 + 155)
    bool found = false;
    for(int i = 0; i < count; i++) {
        const video_hud_item *it = &hud.items[i];
        if(it->kind == VIDEO_HUD_GLYPH && it->color == VIDEO_HUD_TEXT && it->glyph == 'C' - VIDEO_HUD_FIRST_GLYPH &&
           it->anchor == VIDEO_ANCHOR_RIGHT && fabsf(it->y - 18.0f) < 1e-4f) {
            CU_ASSERT_DOUBLE_EQUAL(it->x + it->w, 316.0f, 1e-4);
            found = true;
        }
        if(it->kind == VIDEO_HUD_GLYPH && it->glyph == 'X' - VIDEO_HUD_FIRST_GLYPH && it->color == VIDEO_HUD_TEXT) {
            CU_ASSERT_DOUBLE_EQUAL(it->x, 150.0f, 1e-4);
            CU_ASSERT_DOUBLE_EQUAL(it->anchor_amount, 0.25f, 1e-6);
        }
    }
    CU_ASSERT_TRUE(found);
    CU_ASSERT_EQUAL(hud_text_width("ping 12"), 42);
    hud_font_free(&font);
}

// The distance field: over 0.5 on ink, 0.5 at the edge, falling away from it, 0 out of reach.
static void test_font_distance_field(void) {
    uint8_t bits[2 * 4 * 4];
    memset(bits, 0, sizeof(bits));
    bits[1 * 4 + 1] = 1; // glyph 0: one ink pixel at (1, 1); glyph 1: empty
    video_hud_font font;
    CU_ASSERT_FALSE(hud_font_build(&font, 0, 4, 2, bits));
    CU_ASSERT_TRUE_FATAL(hud_font_build(&font, 4, 4, 2, bits));
    const int s = HUD_FONT_SCALE;
    const int p = HUD_FONT_PAD * s;
    CU_ASSERT_EQUAL(font.cell_w, (4 + 2 * HUD_FONT_PAD) * s);
    // The middle of the ink pixel: half a pixel from the edge
    const int mid = p + s + s / 2;
    const uint8_t centre = hud_font_texel(&font, 0, mid, mid);
    CU_ASSERT_TRUE(centre > 128);
    // Just outside the pixel, then further away
    const uint8_t edge_out = hud_font_texel(&font, 0, p + 2 * s, mid);
    const uint8_t further = hud_font_texel(&font, 0, p + 2 * s + s / 2, mid);
    CU_ASSERT_TRUE(edge_out < 128 && edge_out > 100);
    CU_ASSERT_TRUE(further < edge_out);
    // Inside, right at the edge
    const uint8_t edge_in = hud_font_texel(&font, 0, p + 2 * s - 1, mid);
    CU_ASSERT_TRUE(edge_in >= 128 && edge_in < 150);
    // Far from the ink, and the empty glyph
    CU_ASSERT_EQUAL(hud_font_texel(&font, 0, font.cell_w - 1, font.cell_h - 1), 0);
    for(int y = 0; y < font.cell_h; y++) {
        for(int x = 0; x < font.cell_w; x++) {
            CU_ASSERT_EQUAL(hud_font_texel(&font, 1, x, y), 0);
        }
    }
    // Symmetric around the pixel (texels p + s .. p + 2s - 1)
    const int before = p + s - 4;
    const int after = p + 2 * s - 1 + 4;
    CU_ASSERT_EQUAL(hud_font_texel(&font, 0, before, mid), hud_font_texel(&font, 0, after, mid));
    CU_ASSERT_EQUAL(hud_font_texel(&font, 0, mid, before), hud_font_texel(&font, 0, mid, after));
    uint32_t id = font.id;
    hud_font_free(&font);
    CU_ASSERT_PTR_NULL(font.texels);
    CU_ASSERT_TRUE(hud_font_build(&font, 4, 4, 2, bits));
    CU_ASSERT_NOT_EQUAL(font.id, id); // a new font: renderers upload it again
    hud_font_free(&font);
}

void hud_fx_test_suite(CU_pSuite suite) {
    ADD_TEST("Test HD HUD bars show the values of the tick", test_bars_show_the_tick);
    ADD_TEST("Test HD HUD damage trail", test_damage_trail);
    ADD_TEST("Test HD HUD damage trail after a rollback", test_trail_after_rollback);
    ADD_TEST("Test HD HUD layout", test_layout);
    ADD_TEST("Test HD HUD texts", test_texts);
    ADD_TEST("Test HD HUD font distance field", test_font_distance_field);
}
