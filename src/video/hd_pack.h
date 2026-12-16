/**
 * @file hd_pack.h
 * @brief Compiled HD art packs (the output of `hdtool pack`) for the HD renderer.
 *
 * A compiled pack is a folder with `atlas.tsv` and, per game file, `<FILE>.ktx2` (premultiplied RGBA8 texture
 * array) and optionally `<FILE>.mask.ktx2` (colormask array with the same layout). See
 * docs/hd-remaster/13-phase3-results.md. Optional `<FILE>.normal.ktx2` (normal map: R, G = x, y of the surface
 * normal, 128 = flat; y points up) and `<FILE>.emissive.ktx2` (R = how much the art glows by itself) have the same
 * layout too (docs/hd-remaster/19-phase8-results.md). Frames are found by the fingerprint of their original image, so
 * the renderer needs nothing but the surface it is asked to draw. Nothing here touches the simulation.
 */

#ifndef HD_PACK_H
#define HD_PACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HD_PACK_STEM_SIZE 13
#define HD_PACK_MAX_FILES 64 ///< Texture arrays (game files) in one pack

typedef struct hd_pack_entry {
    uint64_t fingerprint; ///< frame_fingerprint() of the original image
    uint16_t file;        ///< Index of the texture array (game file) that holds the art
    uint16_t layer;       ///< Layer (page) in that array
    uint16_t x, y, w, h;  ///< Rectangle of the art in the layer, in texels
    bool colormask;       ///< The mask array has this rectangle too
} hd_pack_entry;

typedef struct hd_pack hd_pack;

/**
 * @brief Set where the HD renderer looks for a pack, and whether HD art is used at all.
 * @param dir Compiled pack folder; NULL or "" means no pack.
 * @param enabled false selects "Original+": the HD renderer draws only the original sprites.
 * @param render_height Height of the HD framebuffer in pixels; 0 means the height of the game's viewport.
 */
void hd_pack_configure(const char *dir, bool enabled, int render_height);
const char *hd_pack_configured_dir(void);
bool hd_pack_configured_enabled(void);
int hd_pack_configured_render_height(void);

/**
 * @brief Widescreen for the HD renderer: in the arenas, fill the window up to 21:9 instead of showing 4:3.
 *
 * Read every frame, so it applies at once. Only with the 4:3 aspect setting; other scenes stay 4:3.
 */
void hd_pack_configure_widescreen(bool widescreen);
bool hd_pack_configured_widescreen(void);

/** @brief OpenGL3-HD: draw objects between the last two ticks (snapshot interpolation). */
void hd_pack_configure_interpolation(bool interpolation);
bool hd_pack_configured_interpolation(void);

/** @brief OpenGL3-HD particles: none, over the classic sparks and scrap, or instead of them. */
typedef enum hd_particles
{
    HD_PARTICLES_OFF = 0,
    HD_PARTICLES_ON,
    HD_PARTICLES_REPLACE,
    HD_PARTICLES_COUNT
} hd_particles;
void hd_pack_configure_particles(hd_particles particles);
hd_particles hd_pack_configured_particles(void);

/** @brief OpenGL3-HD screen shake: a screen_shake_mode (game/presentation/screen_shake.h). */
void hd_pack_configure_screen_shake(int mode);
int hd_pack_configured_screen_shake(void);

/** @brief OpenGL3-HD: arena light and the light of effects (game/presentation/lighting.h). */
void hd_pack_configure_lighting(bool lighting);
bool hd_pack_configured_lighting(void);

/** @brief OpenGL3-HD shadows: the original flat ones, or soft contact shadows instead. */
typedef enum hd_shadows
{
    HD_SHADOWS_CLASSIC = 0,
    HD_SHADOWS_SOFT,
    HD_SHADOWS_COUNT
} hd_shadows;
void hd_pack_configure_shadows(hd_shadows shadows);
hd_shadows hd_pack_configured_shadows(void);

/** @brief OpenGL3-HD glow around bright light. */
typedef enum hd_bloom
{
    HD_BLOOM_OFF = 0,
    HD_BLOOM_LOW,
    HD_BLOOM_HIGH,
    HD_BLOOM_COUNT
} hd_bloom;
void hd_pack_configure_bloom(hd_bloom bloom);
hd_bloom hd_pack_configured_bloom(void);

/**
 * @brief Open a compiled pack: read and check atlas.tsv. Texture arrays are read later, on demand.
 * @return The pack, or NULL (logged) when the folder has no valid atlas.tsv.
 */
hd_pack *hd_pack_open(const char *dir);
void hd_pack_close(hd_pack **pack);

/** @brief Parse atlas.tsv text (exposed for tests). Returns NULL on any malformed line. */
hd_pack *hd_pack_parse(const char *dir, const char *tsv);

const hd_pack_entry *hd_pack_find(const hd_pack *pack, uint64_t fingerprint);
/** @brief The next entry with the same fingerprint (the same image in another game file), or NULL. */
const hd_pack_entry *hd_pack_find_next(const hd_pack *pack, const hd_pack_entry *entry);
int hd_pack_entry_count(const hd_pack *pack);
int hd_pack_file_count(const hd_pack *pack);
const char *hd_pack_file_stem(const hd_pack *pack, int file);
bool hd_pack_file_has_mask(const hd_pack *pack, int file);

/**
 * @brief Read one texture array of the pack.
 * @param pack The pack.
 * @param file File index (hd_pack_entry.file).
 * @param mask true for the colormask array.
 * @param size Output: width and height of every layer.
 * @param layers Output: number of layers.
 * @param data Output: size * size * 4 * layers bytes, layer after layer. Free with omf_free().
 */
bool hd_pack_read_array(const hd_pack *pack, int file, bool mask, int *size, int *layers, uint8_t **data);

/** @brief The texture arrays a game file can have in a pack. */
typedef enum hd_pack_array
{
    HD_PACK_ARRAY_ALBEDO = 0,
    HD_PACK_ARRAY_MASK,
    HD_PACK_ARRAY_NORMAL,
    HD_PACK_ARRAY_EMISSIVE,
} hd_pack_array;

/** @brief Whether the pack folder has this array of a file (normal and emissive arrays are optional). */
bool hd_pack_has_array(const hd_pack *pack, int file, hd_pack_array kind);

/** @brief Read one texture array of the pack, as hd_pack_read_array(). */
bool hd_pack_read_array_of(const hd_pack *pack, int file, hd_pack_array kind, int *size, int *layers, uint8_t **data);

/**
 * @brief Check a KTX2 file image in memory: RGBA8 (vkFormat 37 or 43), 2D, one face, one mip level, no
 * supercompression, square, layer count >= 1, and level data inside the buffer.
 * @return true and the layout, or false.
 */
bool hd_pack_parse_ktx2(const uint8_t *buf, size_t len, int *size, int *layers, size_t *data_offset);

#endif // HD_PACK_H
