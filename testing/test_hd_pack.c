#include "common.h"
#include "utils/log.h"
#include "video/hd_pack.h"

#include <math.h>
#include <string.h>

static const char *good_tsv = "# path\tfingerprint\ttexture\tlayer\tx\ty\twidth\theight\tcolormask\r\n"
                              "af/FIGHTR0/move0/sprite0\t00000000000000aa\tFIGHTR0\t0\t2\t2\t40\t60\t1\r\n"
                              "af/FIGHTR0/move1/sprite0\t00000000000000aa\tFIGHTR0\t0\t2\t2\t40\t60\t1\r\n"
                              "bk/ARENA0/anim1/sprite0\tFFFFFFFFFFFFFFFF\tARENA0\t1\t100\t3\t8\t9\t0\n"
                              "\n";

static void test_parse_index(void) {
    hd_pack *pack = hd_pack_parse("dir", good_tsv);
    CU_ASSERT_PTR_NOT_NULL_FATAL(pack);
    CU_ASSERT_EQUAL(hd_pack_entry_count(pack), 3);
    CU_ASSERT_EQUAL(hd_pack_file_count(pack), 2);
    CU_ASSERT_STRING_EQUAL(hd_pack_file_stem(pack, 0), "FIGHTR0");
    CU_ASSERT_STRING_EQUAL(hd_pack_file_stem(pack, 1), "ARENA0");
    CU_ASSERT_TRUE(hd_pack_file_has_mask(pack, 0));
    CU_ASSERT_FALSE(hd_pack_file_has_mask(pack, 1));

    const hd_pack_entry *e = hd_pack_find(pack, 0xaaULL);
    CU_ASSERT_PTR_NOT_NULL_FATAL(e);
    CU_ASSERT_EQUAL(e->file, 0);
    CU_ASSERT_EQUAL(e->w, 40);
    CU_ASSERT_EQUAL(e->h, 60);
    CU_ASSERT_TRUE(e->colormask);
    // The same image under another path in the same file: listed once more, chained after the first
    const hd_pack_entry *same = hd_pack_find_next(pack, e);
    CU_ASSERT_PTR_NOT_NULL_FATAL(same);
    CU_ASSERT_EQUAL(same->fingerprint, 0xaaULL);
    CU_ASSERT_PTR_NULL(hd_pack_find_next(pack, same));

    e = hd_pack_find(pack, 0xFFFFFFFFFFFFFFFFULL);
    CU_ASSERT_PTR_NOT_NULL_FATAL(e);
    CU_ASSERT_EQUAL(e->file, 1);
    CU_ASSERT_EQUAL(e->layer, 1);
    CU_ASSERT_EQUAL(e->x, 100);
    CU_ASSERT_EQUAL(e->y, 3);
    CU_ASSERT_FALSE(e->colormask);
    CU_ASSERT_PTR_NULL(hd_pack_find_next(pack, e));

    CU_ASSERT_PTR_NULL(hd_pack_find(pack, 0xabULL));
    CU_ASSERT_PTR_NULL(hd_pack_find(NULL, 0xaaULL));
    hd_pack_close(&pack);
    CU_ASSERT_PTR_NULL(pack);
}

static void test_reject_malformed_index(void) {
    log_init(); // rejected lines are logged
    static const char *bad[] = {
        "a\t00000000000000aa\tF\t0\t0\t0\t1\t1\n",               // too few fields
        "a\t00000000000000aa\tF\t0\t0\t0\t1\t1\t0\textra\n",     // too many fields
        "a\t000000000000aa\tF\t0\t0\t0\t1\t1\t0\n",             // short fingerprint
        "a\t00000000000000ag\tF\t0\t0\t0\t1\t1\t0\n",           // not hex
        "a\t00000000000000aa\tF\t0\t0\t0\t0\t1\t0\n",           // zero width
        "a\t00000000000000aa\tF\t0\t0\t0\t1\t1\t2\n",           // colormask is 0 or 1
        "a\t00000000000000aa\tF\t-1\t0\t0\t1\t1\t0\n",          // negative
        "a\t00000000000000aa\t../F\t0\t0\t0\t1\t1\t0\n",        // texture name is not a plain file stem
        "a\t00000000000000aa\tF\t0\t16000\t0\t1000\t1\t0\n",    // outside any page
        "# only a comment\n",                                   // no frames
    };
    for(unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        hd_pack *pack = hd_pack_parse("dir", bad[i]);
        CU_ASSERT_PTR_NULL(pack);
        hd_pack_close(&pack);
    }
    log_close();
}

static void put32(uint8_t *p, uint32_t v) {
    for(int i = 0; i < 4; i++) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

// A minimal KTX2 file image as hdtool writes it: 2x2, 3 layers, data at offset 160.
static size_t make_ktx2(uint8_t *buf, uint32_t format, uint32_t layers, uint32_t levels) {
    static const uint8_t id[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    memset(buf, 0, 160 + 2 * 2 * 4 * 3);
    memcpy(buf, id, sizeof(id));
    put32(buf + 12, format);
    put32(buf + 16, 1);
    put32(buf + 20, 2);
    put32(buf + 24, 2);
    put32(buf + 32, layers);
    put32(buf + 36, 1);
    put32(buf + 40, levels);
    put64(buf + 80, 160);
    put64(buf + 88, 2 * 2 * 4 * (uint64_t)layers);
    return 160 + 2 * 2 * 4 * (size_t)layers;
}

static void test_parse_ktx2(void) {
    uint8_t buf[160 + 2 * 2 * 4 * 3];
    int size = 0, layers = 0;
    size_t offset = 0;
    size_t len = make_ktx2(buf, 43, 3, 1);
    CU_ASSERT_TRUE(hd_pack_parse_ktx2(buf, len, &size, &layers, &offset));
    CU_ASSERT_EQUAL(size, 2);
    CU_ASSERT_EQUAL(layers, 3);
    CU_ASSERT_EQUAL(offset, 160);

    CU_ASSERT_FALSE(hd_pack_parse_ktx2(buf, len - 1, &size, &layers, &offset)); // truncated data
    len = make_ktx2(buf, 145, 3, 1);                                             // BC7: not supported yet
    CU_ASSERT_FALSE(hd_pack_parse_ktx2(buf, len, &size, &layers, &offset));
    len = make_ktx2(buf, 43, 3, 2); // mip levels
    CU_ASSERT_FALSE(hd_pack_parse_ktx2(buf, len, &size, &layers, &offset));
    len = make_ktx2(buf, 43, 3, 1);
    buf[0] = 0;
    CU_ASSERT_FALSE(hd_pack_parse_ktx2(buf, len, &size, &layers, &offset));
}

static void test_configuration(void) {
    hd_pack_configure("some/dir", false, 2160);
    CU_ASSERT_STRING_EQUAL(hd_pack_configured_dir(), "some/dir");
    CU_ASSERT_FALSE(hd_pack_configured_enabled());
    CU_ASSERT_EQUAL(hd_pack_configured_render_height(), 2160);
    hd_pack_configure(NULL, true, -5);
    CU_ASSERT_STRING_EQUAL(hd_pack_configured_dir(), "");
    CU_ASSERT_TRUE(hd_pack_configured_enabled());
    CU_ASSERT_EQUAL(hd_pack_configured_render_height(), 0);
    CU_ASSERT_PTR_NULL(hd_pack_open(""));
}

static const char *parallax_tsv = "# background\ttexture\tlayer\tx\ty\twidth\theight\tdepth\r\n"
                                  "00000000000000aa\tPLX-ARENA0\t0\t2\t2\t640\t400\t400\n"
                                  "00000000000000aa\tPLX-ARENA0\t0\t2\t404\t640\t400\t700\n"
                                  "00000000000000aa\tPLX-ARENA0\t1\t2\t2\t640\t400\t1000\n"
                                  "00000000000000bb\tPLX-ARENA1\t0\t2\t2\t640\t400\t500\n";

// Parallax layers are found by the fingerprint of the background, back to front, in a texture array of their own.
static void test_parse_parallax(void) {
    hd_pack *pack = hd_pack_parse("dir", good_tsv);
    CU_ASSERT_PTR_NOT_NULL_FATAL(pack);
    CU_ASSERT_EQUAL(hd_pack_parallax_count(pack), 0);
    CU_ASSERT_TRUE(hd_pack_parse_parallax(pack, parallax_tsv));
    CU_ASSERT_EQUAL(hd_pack_parallax_count(pack), 2);
    const hd_pack_parallax_layer *layers = NULL;
    CU_ASSERT_EQUAL_FATAL(hd_pack_find_parallax(pack, 0xaa, &layers), 3);
    CU_ASSERT_STRING_EQUAL(hd_pack_file_stem(pack, layers[0].art.file), "PLX-ARENA0");
    CU_ASSERT_FALSE(hd_pack_file_has_mask(pack, layers[0].art.file));
    CU_ASSERT_EQUAL(layers[1].art.y, 404);
    CU_ASSERT_EQUAL(layers[2].art.layer, 1);
    CU_ASSERT_EQUAL(layers[0].art.w, 640);
    CU_ASSERT_EQUAL(layers[0].art.h, 400);
    CU_ASSERT_DOUBLE_EQUAL(layers[0].depth, 0.4, 1e-6);
    CU_ASSERT_DOUBLE_EQUAL(layers[2].depth, 1.0, 1e-6);
    CU_ASSERT_EQUAL(hd_pack_find_parallax(pack, 0xbb, &layers), 1);
    CU_ASSERT_EQUAL(hd_pack_find_parallax(pack, 0xcc, &layers), 0);
    CU_ASSERT_EQUAL(hd_pack_find_parallax(NULL, 0xaa, &layers), 0);
    // Sprites are still found as before
    CU_ASSERT_PTR_NOT_NULL(hd_pack_find(pack, 0xaa));
    hd_pack_close(&pack);
}

// A malformed parallax.tsv gives no parallax at all, and leaves the sprites alone.
static void test_reject_malformed_parallax(void) {
    const char *bad[] = {
        "00000000000000aa\tPLX-ARENA0\t0\t2\t2\t640\t400\n",             // no depth
        "00000000000000aa\tPLX-ARENA0\t0\t2\t2\t640\t400\t1001\n",       // deeper than the playfield
        "00000000000000aa\tPLX-ARENA0\t0\t2\t2\t0\t400\t500\n",          // empty
        "00000000000000aa\t\t0\t2\t2\t640\t400\t500\n",                  // no texture
        "0000000000000aa\tPLX-ARENA0\t0\t2\t2\t640\t400\t500\n",         // short fingerprint
        "00000000000000aa\tPLX-ARENA0\t0\t2\t2\t640\t400\t500\textra\n", // too many fields
        "00000000000000aa\tPLX-A\t0\t2\t2\t64\t40\t500\n"                // layers of a background apart
        "00000000000000bb\tPLX-B\t0\t2\t2\t64\t40\t500\n"
        "00000000000000aa\tPLX-A\t0\t2\t2\t64\t40\t900\n",
        "00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n" // nine layers
        "00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n"
        "00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n"
        "00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n"
        "00000000000000aa\tP\t0\t0\t0\t1\t1\t1\n",
    };
    log_init(); // rejected lines are logged
    for(size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        hd_pack *pack = hd_pack_parse("dir", good_tsv);
        CU_ASSERT_PTR_NOT_NULL_FATAL(pack);
        CU_ASSERT_FALSE(hd_pack_parse_parallax(pack, bad[i]));
        CU_ASSERT_EQUAL(hd_pack_parallax_count(pack), 0);
        CU_ASSERT_PTR_NOT_NULL(hd_pack_find(pack, 0xaa));
        hd_pack_close(&pack);
    }
    log_close();
}

// On screen a layer moves by depth times the shake; the playfield (depth 1) is never shifted against it.
static void test_parallax_shift(void) {
    const float moves[] = {-12.0f, -0.5f, 0.0f, 3.0f, 24.0f};
    for(size_t i = 0; i < sizeof(moves) / sizeof(moves[0]); i++) {
        const float m = moves[i];
        CU_ASSERT_DOUBLE_EQUAL(hd_parallax_shift(1.0f, m), 0.0, 1e-6);
        CU_ASSERT_DOUBLE_EQUAL(m + hd_parallax_shift(0.4f, m), 0.4 * m, 1e-5);
        CU_ASSERT_DOUBLE_EQUAL(m + hd_parallax_shift(0.0f, m), 0.0, 1e-6);
        CU_ASSERT_DOUBLE_EQUAL(hd_parallax_shift(1.5f, m), 0.0, 1e-6); // never past the playfield
        CU_ASSERT_DOUBLE_EQUAL(hd_parallax_shift(-1.0f, m), -m, 1e-6); // never moves against the shake
    }
    // Further layers move less
    CU_ASSERT_TRUE(fabsf(10.0f + hd_parallax_shift(0.4f, 10.0f)) < fabsf(10.0f + hd_parallax_shift(0.7f, 10.0f)));
}

static void test_phase9_configuration(void) {
    hd_pack_configure_parallax(true);
    CU_ASSERT_TRUE(hd_pack_configured_parallax());
    hd_pack_configure_parallax(false);
    CU_ASSERT_FALSE(hd_pack_configured_parallax());
    hd_pack_configure_ambient(HD_AMBIENT_HIGH);
    CU_ASSERT_EQUAL(hd_pack_configured_ambient(), HD_AMBIENT_HIGH);
    hd_pack_configure_ambient((hd_ambient)7);
    CU_ASSERT_EQUAL(hd_pack_configured_ambient(), HD_AMBIENT_OFF);
}

// hud.tsv: per role one to three colours, RGB or RGBA; the outline in thousandths of a font pixel.
static void test_parse_hud_theme(void) {
    hd_pack_hud_theme theme;
    CU_ASSERT_TRUE(hd_pack_parse_hud_theme(&theme, "# role\ttop\tmiddle\tbottom\r\n"
                                                   "health\tFF0000\t00FF0080\t0000ff\r\n"
                                                   "trail\tFFFFFF80\n"
                                                   "text\t102030\t405060\n"
                                                   "outline\t250\n"));
    CU_ASSERT_TRUE(theme.set[VIDEO_HUD_HEALTH]);
    CU_ASSERT_TRUE(theme.set[VIDEO_HUD_TRAIL]);
    CU_ASSERT_TRUE(theme.set[VIDEO_HUD_TEXT]);
    CU_ASSERT_FALSE(theme.set[VIDEO_HUD_FRAME]);
    CU_ASSERT_EQUAL(theme.rgba[VIDEO_HUD_HEALTH][0][0], 255);
    CU_ASSERT_EQUAL(theme.rgba[VIDEO_HUD_HEALTH][0][3], 255);
    CU_ASSERT_EQUAL(theme.rgba[VIDEO_HUD_HEALTH][1][1], 255);
    CU_ASSERT_EQUAL(theme.rgba[VIDEO_HUD_HEALTH][1][3], 0x80);
    CU_ASSERT_EQUAL(theme.rgba[VIDEO_HUD_HEALTH][2][2], 255);
    // Fewer colours repeat the last one
    CU_ASSERT_EQUAL(theme.rgba[VIDEO_HUD_TRAIL][2][3], 0x80);
    CU_ASSERT_EQUAL(theme.rgba[VIDEO_HUD_TEXT][2][0], 0x40);
    CU_ASSERT_DOUBLE_EQUAL(theme.outline, 0.25, 1e-6);

    // No outline line: the renderer's own
    CU_ASSERT_TRUE(hd_pack_parse_hud_theme(&theme, "frame\t000000\n"));
    CU_ASSERT_TRUE(theme.outline < 0.0f);

    for(int i = 0; i < VIDEO_HUD_COLOR_COUNT; i++) {
        CU_ASSERT_EQUAL(hd_pack_hud_role(hd_pack_hud_role_name(i)), i);
    }
    CU_ASSERT_EQUAL(hd_pack_hud_role("shield"), -1);

    const char *bad[] = {"shield\tFF0000\n", "health\n",        "health\tFF00\n",       "health\tGG0000\n",
                         "outline\t-5\n",    "outline\t3000\n", "health\t1\t2\t3\t4\n", "outline\t100\t1\n"};
    for(unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CU_ASSERT_FALSE(hd_pack_parse_hud_theme(&theme, bad[i]));
        CU_ASSERT_FALSE(theme.set[VIDEO_HUD_HEALTH]); // nothing is kept of a malformed theme
    }
}

static void test_hud_configuration(void) {
    const bool before = hd_pack_configured_hud();
    hd_pack_configure_hud(true);
    CU_ASSERT_TRUE(hd_pack_configured_hud());
    hd_pack_configure_hud(false);
    CU_ASSERT_FALSE(hd_pack_configured_hud());
    hd_pack_configure_hud(before);
}

void hd_pack_test_suite(CU_pSuite suite) {
    ADD_TEST("Test atlas index parsing", test_parse_index);
    ADD_TEST("Test malformed atlas index lines are rejected", test_reject_malformed_index);
    ADD_TEST("Test KTX2 header checks", test_parse_ktx2);
    ADD_TEST("Test HD pack configuration", test_configuration);
    ADD_TEST("Test parallax index parsing", test_parse_parallax);
    ADD_TEST("Test malformed parallax lines are rejected", test_reject_malformed_parallax);
    ADD_TEST("Test parallax layers move by depth, the playfield not at all", test_parallax_shift);
    ADD_TEST("Test parallax and ambience configuration", test_phase9_configuration);
    ADD_TEST("Test HUD theme parsing", test_parse_hud_theme);
    ADD_TEST("Test HUD configuration", test_hud_configuration);
}
