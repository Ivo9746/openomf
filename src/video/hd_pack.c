/**
 * @file hd_pack.c
 * @brief Compiled HD art packs: atlas.tsv index and KTX2 texture arrays.
 */

#include "video/hd_pack.h"

#include "utils/allocator.h"
#include "utils/hashmap.h"
#include "utils/log.h"
#include "utils/path.h"
#include "utils/str.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HD_PACK_DIR_SIZE 256

typedef struct hd_pack {
    char dir[HD_PACK_DIR_SIZE];
    hd_pack_entry *entries;
    int *next_same; ///< Per entry: index of the next entry with the same fingerprint, or -1
    int entry_count;
    char stems[HD_PACK_MAX_FILES][HD_PACK_STEM_SIZE];
    bool has_mask[HD_PACK_MAX_FILES];
    int file_count;
    hashmap by_fingerprint; ///< fingerprint (8 bytes) -> entry index (int); the first entry wins
    struct {
        uint64_t fingerprint;
        int count;
        hd_pack_parallax_layer layers[HD_PACK_MAX_PARALLAX_LAYERS];
    } parallax[HD_PACK_MAX_PARALLAX];
    int parallax_count;
    bool has_hud;
    hd_pack_hud_theme hud;
} hd_pack;

static char configured_dir[HD_PACK_DIR_SIZE] = "";
static bool configured_enabled = true;
static int configured_render_height = 0;

void hd_pack_configure(const char *dir, bool enabled, int render_height) {
    snprintf(configured_dir, sizeof(configured_dir), "%s", dir != NULL ? dir : "");
    configured_enabled = enabled;
    configured_render_height = render_height > 0 ? render_height : 0;
}

const char *hd_pack_configured_dir(void) {
    return configured_dir;
}

bool hd_pack_configured_enabled(void) {
    return configured_enabled;
}

int hd_pack_configured_render_height(void) {
    return configured_render_height;
}

static bool configured_widescreen = false;

void hd_pack_configure_widescreen(bool widescreen) {
    configured_widescreen = widescreen;
}

bool hd_pack_configured_widescreen(void) {
    return configured_widescreen;
}

static bool configured_interpolation = false;

void hd_pack_configure_interpolation(bool interpolation) {
    configured_interpolation = interpolation;
}

bool hd_pack_configured_interpolation(void) {
    return configured_interpolation;
}

static hd_particles configured_particles = HD_PARTICLES_OFF;

void hd_pack_configure_particles(hd_particles particles) {
    configured_particles = particles >= 0 && particles < HD_PARTICLES_COUNT ? particles : HD_PARTICLES_OFF;
}

hd_particles hd_pack_configured_particles(void) {
    return configured_particles;
}

static int configured_screen_shake = 0;

void hd_pack_configure_screen_shake(int mode) {
    configured_screen_shake = mode >= 0 && mode < 4 ? mode : 0;
}

int hd_pack_configured_screen_shake(void) {
    return configured_screen_shake;
}

static bool configured_lighting = false;

void hd_pack_configure_lighting(bool lighting) {
    configured_lighting = lighting;
}

bool hd_pack_configured_lighting(void) {
    return configured_lighting;
}

static hd_shadows configured_shadows = HD_SHADOWS_CLASSIC;

void hd_pack_configure_shadows(hd_shadows shadows) {
    configured_shadows = shadows >= 0 && shadows < HD_SHADOWS_COUNT ? shadows : HD_SHADOWS_CLASSIC;
}

hd_shadows hd_pack_configured_shadows(void) {
    return configured_shadows;
}

static hd_bloom configured_bloom = HD_BLOOM_OFF;

void hd_pack_configure_bloom(hd_bloom bloom) {
    configured_bloom = bloom >= 0 && bloom < HD_BLOOM_COUNT ? bloom : HD_BLOOM_OFF;
}

hd_bloom hd_pack_configured_bloom(void) {
    return configured_bloom;
}

static bool configured_parallax = false;

void hd_pack_configure_parallax(bool parallax) {
    configured_parallax = parallax;
}

bool hd_pack_configured_parallax(void) {
    return configured_parallax;
}

static hd_ambient configured_ambient = HD_AMBIENT_OFF;

void hd_pack_configure_ambient(hd_ambient ambient) {
    configured_ambient = ambient >= 0 && ambient < HD_AMBIENT_COUNT ? ambient : HD_AMBIENT_OFF;
}

hd_ambient hd_pack_configured_ambient(void) {
    return configured_ambient;
}

static bool configured_hud = false;

void hd_pack_configure_hud(bool hd) {
    configured_hud = hd;
}

bool hd_pack_configured_hud(void) {
    return configured_hud;
}

static const char *hud_role_names[VIDEO_HUD_COLOR_COUNT] = {
    "frame", "back", "back_flash", "health", "endurance", "trail", "text", "text_shadow",
};

int hd_pack_hud_role(const char *name) {
    for(int i = 0; i < VIDEO_HUD_COLOR_COUNT; i++) {
        if(strcmp(name, hud_role_names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

const char *hd_pack_hud_role_name(int role) {
    return role >= 0 && role < VIDEO_HUD_COLOR_COUNT ? hud_role_names[role] : "";
}

// Split off the next tab-separated field of a line. Returns NULL when the line has no more fields.
static char *next_field(char **cursor) {
    char *start = *cursor;
    if(start == NULL) {
        return NULL;
    }
    char *tab = strchr(start, '\t');
    if(tab != NULL) {
        *tab = 0;
        *cursor = tab + 1;
    } else {
        *cursor = NULL;
    }
    return start;
}

static bool parse_uint(const char *text, unsigned long max, unsigned long *out) {
    if(text == NULL || *text == 0 || !isdigit((unsigned char)*text)) {
        return false;
    }
    char *end = NULL;
    unsigned long v = strtoul(text, &end, 10);
    if(*end != 0 || v > max) {
        return false;
    }
    *out = v;
    return true;
}

static bool parse_fingerprint(const char *text, uint64_t *out) {
    if(text == NULL || strlen(text) != 16) {
        return false;
    }
    uint64_t v = 0;
    for(int i = 0; i < 16; i++) {
        const char c = text[i];
        unsigned d;
        if(c >= '0' && c <= '9') {
            d = (unsigned)(c - '0');
        } else if(c >= 'a' && c <= 'f') {
            d = (unsigned)(c - 'a' + 10);
        } else if(c >= 'A' && c <= 'F') {
            d = (unsigned)(c - 'A' + 10);
        } else {
            return false;
        }
        v = (v << 4) | d;
    }
    *out = v;
    return true;
}

static int find_or_add_file(hd_pack *pack, const char *stem) {
    for(int i = 0; i < pack->file_count; i++) {
        if(strcmp(pack->stems[i], stem) == 0) {
            return i;
        }
    }
    if(pack->file_count >= HD_PACK_MAX_FILES || strlen(stem) == 0 || strlen(stem) >= HD_PACK_STEM_SIZE) {
        return -1;
    }
    for(const char *c = stem; *c; c++) {
        if(!isalnum((unsigned char)*c) && *c != '_' && *c != '-') {
            return -1; // used in a file name: no separators or dots
        }
    }
    snprintf(pack->stems[pack->file_count], HD_PACK_STEM_SIZE, "%s", stem);
    return pack->file_count++;
}

// Parse one data line (already without its line ending). Returns false if it is malformed.
static bool parse_line(hd_pack *pack, char *line, hd_pack_entry *entry) {
    char *cursor = line;
    const char *path = next_field(&cursor);
    const char *fingerprint = next_field(&cursor);
    const char *stem = next_field(&cursor);
    const char *values[6];
    for(int i = 0; i < 6; i++) {
        values[i] = next_field(&cursor);
    }
    if(path == NULL || *path == 0 || cursor != NULL || !parse_fingerprint(fingerprint, &entry->fingerprint)) {
        return false;
    }
    unsigned long v[6];
    static const unsigned long max[6] = {4095, 16383, 16383, 16384, 16384, 1};
    for(int i = 0; i < 6; i++) {
        if(!parse_uint(values[i], max[i], &v[i])) {
            return false;
        }
    }
    // v: layer, x, y, width, height, colormask
    if(v[3] == 0 || v[4] == 0 || v[1] + v[3] > 16384 || v[2] + v[4] > 16384) {
        return false;
    }
    const int file = stem != NULL ? find_or_add_file(pack, stem) : -1;
    if(file < 0) {
        return false;
    }
    entry->file = (uint16_t)file;
    entry->layer = (uint16_t)v[0];
    entry->x = (uint16_t)v[1];
    entry->y = (uint16_t)v[2];
    entry->w = (uint16_t)v[3];
    entry->h = (uint16_t)v[4];
    entry->colormask = v[5] != 0;
    if(entry->colormask) {
        pack->has_mask[file] = true;
    }
    return true;
}

hd_pack *hd_pack_parse(const char *dir, const char *tsv) {
    hd_pack *pack = omf_calloc(1, sizeof(hd_pack));
    snprintf(pack->dir, sizeof(pack->dir), "%s", dir != NULL ? dir : "");
    hashmap_create(&pack->by_fingerprint);

    // Count lines for the entry array
    int capacity = 1;
    for(const char *c = tsv; *c; c++) {
        capacity += *c == '\n';
    }
    pack->entries = omf_calloc((size_t)capacity, sizeof(hd_pack_entry));
    pack->next_same = omf_calloc((size_t)capacity, sizeof(int));

    const size_t len = strlen(tsv);
    char *text = omf_malloc(len + 1);
    memcpy(text, tsv, len + 1);
    int line_no = 0;
    bool ok = true;
    char *line = text;
    while(line != NULL && *line && ok) {
        char *eol = strchr(line, '\n');
        char *next = NULL;
        if(eol != NULL) {
            *eol = 0;
            next = eol + 1;
        }
        size_t n = strlen(line);
        if(n > 0 && line[n - 1] == '\r') {
            line[n - 1] = 0;
        }
        line_no++;
        if(line[0] != 0 && line[0] != '#') {
            hd_pack_entry *entry = &pack->entries[pack->entry_count];
            if(parse_line(pack, line, entry)) {
                const int index = pack->entry_count++;
                pack->next_same[index] = -1;
                void *found = NULL;
                if(hashmap_get(&pack->by_fingerprint, &entry->fingerprint, sizeof(uint64_t), &found, NULL) != 0) {
                    hashmap_put(&pack->by_fingerprint, &entry->fingerprint, sizeof(uint64_t), &index, sizeof(int));
                } else {
                    // Chain it after the first entry with this fingerprint, keeping file order otherwise
                    int first;
                    memcpy(&first, found, sizeof(int));
                    int last = first;
                    while(pack->next_same[last] >= 0) {
                        last = pack->next_same[last];
                    }
                    pack->next_same[last] = index;
                }
            } else {
                log_error("HD pack: %s/atlas.tsv line %d is malformed", pack->dir, line_no);
                ok = false;
            }
        }
        line = next;
    }
    omf_free(text);
    if(!ok || pack->entry_count == 0) {
        if(ok) {
            log_error("HD pack: %s/atlas.tsv lists no frames", pack->dir);
        }
        hd_pack_close(&pack);
        return NULL;
    }
    return pack;
}

static bool parse_parallax_line(hd_pack *pack, char *line) {
    char *cursor = line;
    const char *fingerprint = next_field(&cursor);
    const char *stem = next_field(&cursor);
    const char *values[6];
    for(int i = 0; i < 6; i++) {
        values[i] = next_field(&cursor);
    }
    uint64_t fp;
    if(cursor != NULL || !parse_fingerprint(fingerprint, &fp) || stem == NULL || *stem == 0) {
        return false;
    }
    unsigned long v[6];
    static const unsigned long max[6] = {4095, 16383, 16383, 16384, 16384, 1000};
    for(int i = 0; i < 6; i++) {
        if(!parse_uint(values[i], max[i], &v[i])) {
            return false;
        }
    }
    // v: layer, x, y, width, height, depth
    if(v[3] == 0 || v[4] == 0 || v[1] + v[3] > 16384 || v[2] + v[4] > 16384) {
        return false;
    }
    // The layers of a background are listed together
    int set = pack->parallax_count - 1;
    if(set < 0 || pack->parallax[set].fingerprint != fp) {
        for(int i = 0; i < pack->parallax_count; i++) {
            if(pack->parallax[i].fingerprint == fp) {
                return false; // listed apart
            }
        }
        if(pack->parallax_count >= HD_PACK_MAX_PARALLAX) {
            return false;
        }
        set = pack->parallax_count++;
        pack->parallax[set].fingerprint = fp;
        pack->parallax[set].count = 0;
    }
    if(pack->parallax[set].count >= HD_PACK_MAX_PARALLAX_LAYERS) {
        return false;
    }
    const int file = find_or_add_file(pack, stem);
    if(file < 0) {
        return false;
    }
    hd_pack_parallax_layer *layer = &pack->parallax[set].layers[pack->parallax[set].count++];
    memset(layer, 0, sizeof(*layer));
    layer->art.fingerprint = fp;
    layer->art.file = (uint16_t)file;
    layer->art.layer = (uint16_t)v[0];
    layer->art.x = (uint16_t)v[1];
    layer->art.y = (uint16_t)v[2];
    layer->art.w = (uint16_t)v[3];
    layer->art.h = (uint16_t)v[4];
    layer->depth = (float)v[5] / 1000.0f;
    return true;
}

bool hd_pack_parse_parallax(hd_pack *pack, const char *tsv) {
    const size_t len = strlen(tsv);
    char *text = omf_malloc(len + 1);
    memcpy(text, tsv, len + 1);
    int line_no = 0;
    bool ok = true;
    char *line = text;
    while(line != NULL && *line && ok) {
        char *eol = strchr(line, '\n');
        char *next = NULL;
        if(eol != NULL) {
            *eol = 0;
            next = eol + 1;
        }
        size_t n = strlen(line);
        if(n > 0 && line[n - 1] == '\r') {
            line[n - 1] = 0;
        }
        line_no++;
        if(line[0] != 0 && line[0] != '#' && !parse_parallax_line(pack, line)) {
            log_error("HD pack: %s/parallax.tsv line %d is malformed: no parallax", pack->dir, line_no);
            ok = false;
        }
        line = next;
    }
    omf_free(text);
    if(!ok) {
        pack->parallax_count = 0;
    }
    return ok;
}

int hd_pack_find_parallax(const hd_pack *pack, uint64_t background_fingerprint, const hd_pack_parallax_layer **layers) {
    if(pack == NULL) {
        return 0;
    }
    for(int i = 0; i < pack->parallax_count; i++) {
        if(pack->parallax[i].fingerprint == background_fingerprint) {
            *layers = pack->parallax[i].layers;
            return pack->parallax[i].count;
        }
    }
    return 0;
}

int hd_pack_parallax_count(const hd_pack *pack) {
    return pack != NULL ? pack->parallax_count : 0;
}

static bool parse_hud_color(const char *text, uint8_t rgba[4]) {
    const size_t len = strlen(text);
    if(len != 6 && len != 8) {
        return false;
    }
    for(size_t i = 0; i < len; i++) {
        const char ch = text[i];
        if(!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) {
            return false;
        }
    }
    const unsigned long v = strtoul(text, NULL, 16);
    if(len == 6) {
        rgba[0] = (uint8_t)(v >> 16);
        rgba[1] = (uint8_t)(v >> 8);
        rgba[2] = (uint8_t)v;
        rgba[3] = 255;
    } else {
        rgba[0] = (uint8_t)(v >> 24);
        rgba[1] = (uint8_t)(v >> 16);
        rgba[2] = (uint8_t)(v >> 8);
        rgba[3] = (uint8_t)v;
    }
    return true;
}

static bool parse_hud_line(hd_pack_hud_theme *theme, char *line) {
    char *fields[4];
    int count = 0;
    char *cursor = line;
    while(cursor != NULL) {
        if(count >= 4) {
            return false;
        }
        fields[count++] = next_field(&cursor);
    }
    if(count < 2) {
        return false;
    }
    if(strcmp(fields[0], "outline") == 0) {
        unsigned long v;
        if(count != 2 || !parse_uint(fields[1], 2000, &v)) {
            return false;
        }
        theme->outline = (float)v / 1000.0f;
        return true;
    }
    const int role = hd_pack_hud_role(fields[0]);
    if(role < 0) {
        return false;
    }
    for(int i = 0; i < 3; i++) {
        const char *text = fields[i + 1 < count ? i + 1 : count - 1];
        if(!parse_hud_color(text, theme->rgba[role][i])) {
            return false;
        }
    }
    theme->set[role] = true;
    return true;
}

bool hd_pack_parse_hud_theme(hd_pack_hud_theme *theme, const char *tsv) {
    memset(theme, 0, sizeof(*theme));
    theme->outline = -1.0f;
    const size_t len = strlen(tsv);
    char *text = omf_malloc(len + 1);
    memcpy(text, tsv, len + 1);
    bool ok = true;
    char *line = text;
    while(line != NULL && *line && ok) {
        char *eol = strchr(line, '\n');
        char *next = NULL;
        if(eol != NULL) {
            *eol = 0;
            next = eol + 1;
        }
        size_t n = strlen(line);
        if(n > 0 && line[n - 1] == '\r') {
            line[n - 1] = 0;
        }
        if(line[0] != 0 && line[0] != '#' && !parse_hud_line(theme, line)) {
            ok = false;
        }
        line = next;
    }
    omf_free(text);
    if(!ok) {
        memset(theme, 0, sizeof(*theme));
        theme->outline = -1.0f;
    }
    return ok;
}

const hd_pack_hud_theme *hd_pack_hud_theme_of(const hd_pack *pack) {
    return pack != NULL && pack->has_hud ? &pack->hud : NULL;
}

float hd_parallax_shift(float depth, float move) {
    const float d = depth < 0.0f ? 0.0f : depth > 1.0f ? 1.0f : depth;
    return -(1.0f - d) * move;
}

hd_pack *hd_pack_open(const char *dir) {
    if(dir == NULL || *dir == 0) {
        return NULL;
    }
    path file;
    path_from_c(&file, dir);
    path_append(&file, "atlas.tsv");
    if(!path_exists(&file)) {
        log_info("HD pack: no atlas.tsv in %s", dir);
        return NULL;
    }
    str text;
    str_create(&text);
    if(!str_from_file(&text, &file)) {
        log_error("HD pack: cannot read %s", path_c(&file));
        str_free(&text);
        return NULL;
    }
    hd_pack *pack = hd_pack_parse(dir, str_c(&text));
    str_free(&text);
    if(pack != NULL) {
        path_from_c(&file, dir);
        path_append(&file, "parallax.tsv");
        if(path_exists(&file)) {
            str_create(&text);
            if(str_from_file(&text, &file)) {
                hd_pack_parse_parallax(pack, str_c(&text));
            } else {
                log_error("HD pack: cannot read %s", path_c(&file));
            }
            str_free(&text);
        }
        path_from_c(&file, dir);
        path_append(&file, "hud.tsv");
        if(path_exists(&file)) {
            str_create(&text);
            if(!str_from_file(&text, &file)) {
                log_error("HD pack: cannot read %s", path_c(&file));
            } else if(hd_pack_parse_hud_theme(&pack->hud, str_c(&text))) {
                pack->has_hud = true;
            } else {
                log_error("HD pack: %s/hud.tsv is malformed: the HUD keeps the game's colours", dir);
            }
            str_free(&text);
        }
        log_info("HD pack: %d frames in %d texture arrays from %s, %d backgrounds with parallax layers%s",
                 pack->entry_count, pack->file_count, dir, pack->parallax_count, pack->has_hud ? ", a HUD theme" : "");
    }
    return pack;
}

void hd_pack_close(hd_pack **pack) {
    hd_pack *obj = *pack;
    if(obj != NULL) {
        hashmap_free(&obj->by_fingerprint);
        omf_free(obj->entries);
        omf_free(obj->next_same);
        omf_free(obj);
        *pack = NULL;
    }
}

const hd_pack_entry *hd_pack_find(const hd_pack *pack, uint64_t fingerprint) {
    if(pack == NULL) {
        return NULL;
    }
    void *value = NULL;
    if(hashmap_get((hashmap *)&pack->by_fingerprint, &fingerprint, sizeof(uint64_t), &value, NULL) != 0) {
        return NULL;
    }
    int index;
    memcpy(&index, value, sizeof(int));
    return &pack->entries[index];
}

const hd_pack_entry *hd_pack_find_next(const hd_pack *pack, const hd_pack_entry *entry) {
    if(pack == NULL || entry == NULL) {
        return NULL;
    }
    const int next = pack->next_same[entry - pack->entries];
    return next >= 0 ? &pack->entries[next] : NULL;
}

int hd_pack_entry_count(const hd_pack *pack) {
    return pack != NULL ? pack->entry_count : 0;
}

int hd_pack_file_count(const hd_pack *pack) {
    return pack != NULL ? pack->file_count : 0;
}

const char *hd_pack_file_stem(const hd_pack *pack, int file) {
    return pack->stems[file];
}

bool hd_pack_file_has_mask(const hd_pack *pack, int file) {
    return pack->has_mask[file];
}

static uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t get_u64(const uint8_t *p) {
    return (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32);
}

bool hd_pack_parse_ktx2(const uint8_t *buf, size_t len, int *size, int *layers, size_t *data_offset) {
    static const uint8_t id[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    const size_t header = 12 + 4 * 9 + 8 * 2 + 24; // identifier, header, index, one level entry
    if(len < header || memcmp(buf, id, sizeof(id)) != 0) {
        return false;
    }
    const uint32_t vk_format = get_u32(buf + 12);
    const uint32_t type_size = get_u32(buf + 16);
    const uint32_t w = get_u32(buf + 20);
    const uint32_t h = get_u32(buf + 24);
    const uint32_t depth = get_u32(buf + 28);
    const uint32_t layer_count = get_u32(buf + 32);
    const uint32_t faces = get_u32(buf + 36);
    const uint32_t levels = get_u32(buf + 40);
    const uint32_t supercompression = get_u32(buf + 44);
    // VK_FORMAT_R8G8B8A8_UNORM (37) or _SRGB (43); the HD renderer blends in the palette's own (sRGB) space.
    if((vk_format != 37 && vk_format != 43) || type_size != 1 || w == 0 || w != h || w > 16384 || depth != 0 ||
       layer_count == 0 || layer_count > 4096 || faces != 1 || levels != 1 || supercompression != 0) {
        return false;
    }
    const uint64_t level_offset = get_u64(buf + 80);
    const uint64_t level_length = get_u64(buf + 88);
    const uint64_t expected = (uint64_t)w * w * 4 * layer_count;
    if(level_length != expected || level_offset > len || level_length > len - level_offset) {
        return false;
    }
    *size = (int)w;
    *layers = (int)layer_count;
    *data_offset = (size_t)level_offset;
    return true;
}

static const char *array_suffix(hd_pack_array kind) {
    switch(kind) {
        case HD_PACK_ARRAY_MASK:
            return ".mask";
        case HD_PACK_ARRAY_NORMAL:
            return ".normal";
        case HD_PACK_ARRAY_EMISSIVE:
            return ".emissive";
        default:
            return "";
    }
}

static void array_path(const hd_pack *pack, int file, hd_pack_array kind, path *p) {
    char name[HD_PACK_STEM_SIZE + 16];
    snprintf(name, sizeof(name), "%s%s.ktx2", pack->stems[file], array_suffix(kind));
    path_from_c(p, pack->dir);
    path_append(p, name);
}

bool hd_pack_has_array(const hd_pack *pack, int file, hd_pack_array kind) {
    if(pack == NULL || file < 0 || file >= pack->file_count) {
        return false;
    }
    if(kind == HD_PACK_ARRAY_MASK) {
        return pack->has_mask[file];
    }
    path p;
    array_path(pack, file, kind, &p);
    return path_is_file(&p);
}

bool hd_pack_read_array(const hd_pack *pack, int file, bool mask, int *size, int *layers, uint8_t **data) {
    return hd_pack_read_array_of(pack, file, mask ? HD_PACK_ARRAY_MASK : HD_PACK_ARRAY_ALBEDO, size, layers, data);
}

bool hd_pack_read_array_of(const hd_pack *pack, int file, hd_pack_array kind, int *size, int *layers, uint8_t **data) {
    if(pack == NULL || file < 0 || file >= pack->file_count) {
        return false;
    }
    path p;
    array_path(pack, file, kind, &p);
    size_t len = 0;
    if(!path_filesize(&p, &len) || len == 0) {
        log_error("HD pack: cannot read %s", path_c(&p));
        return false;
    }
    uint8_t *buf = omf_malloc(len);
    size_t offset = 0;
    if(!path_read_file(&p, (char *)buf, len) || !hd_pack_parse_ktx2(buf, len, size, layers, &offset)) {
        log_error("HD pack: %s is not an uncompressed RGBA8 KTX2 texture array", path_c(&p));
        omf_free(buf);
        return false;
    }
    if(offset > 0) {
        memmove(buf, buf + offset, (size_t)*size * (size_t)*size * 4 * (size_t)*layers);
    }
    *data = buf;
    return true;
}
