/**
 * @file frame_key.h
 * @brief Identity of an original sprite frame, used to find its HD replacement.
 * @details Every frame has two names (docs/hd-remaster/06-assets-and-hd-pipeline.md §5.2):
 *          - a path key such as "af/FIGHTR2/move12/sprite4" or "bk/ARENA0/anim5/sprite0": where the frame is, for
 *            people;
 *          - a fingerprint: a 64-bit hash of the decoded original image. Frames that look the same have the same
 *            fingerprint wherever they are used, so one HD drawing covers all of them, and a pack keeps working
 *            if a mod reorders frames.
 *          The fingerprint is FNV-1a (64-bit) over width, height, transparent index and the pixel indices. It never
 *          changes for the same image: HD packs and their manifests depend on that.
 * @copyright MIT License
 */

#ifndef FRAME_KEY_H
#define FRAME_KEY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum frame_source
{
    FRAME_SOURCE_NONE = 0, ///< Not from a game file (made at runtime); has no HD replacement
    FRAME_SOURCE_AF,       ///< HAR file, FIGHTR*.AF
    FRAME_SOURCE_BK,       ///< Scene file, *.BK
} frame_source;

#define FRAME_KEY_FILE_SIZE 13 // DOS file stem (8 characters), with room to spare
#define FRAME_KEY_PATH_SIZE 64 // longest path key, e.g. "af/FIGHTR10/move69/sprite255" with room to spare
#define FRAME_FINGERPRINT_HEX_SIZE 17

typedef struct frame_key {
    uint64_t fingerprint; ///< 0 when there is no image
    uint8_t source;       ///< frame_source
    uint8_t anim;         ///< AF move or BK animation number
    uint16_t frame;       ///< Sprite number in the animation
    char file[FRAME_KEY_FILE_SIZE]; ///< File stem in upper case, e.g. "FIGHTR2"
} frame_key;

/** @brief Fingerprint of a decoded original image (palette indices, one byte per pixel). */
uint64_t frame_fingerprint(int w, int h, int transparent, const uint8_t *pixels);

/** @brief The same, pixel by pixel: begin, then add every pixel in row order. */
uint64_t frame_fingerprint_begin(int w, int h, int transparent);
uint64_t frame_fingerprint_add(uint64_t fingerprint, uint8_t pixel);

/** @brief Fill in a key. The file name may be a stem or a file name ("FIGHTR2.AF"); it is upper-cased. */
void frame_key_set(frame_key *key, frame_source source, const char *file, int anim, int frame, uint64_t fingerprint);

/** @brief True if the key names a frame of a game file. */
bool frame_key_is_set(const frame_key *key);

/**
 * @brief Write the path key, e.g. "af/FIGHTR2/move12/sprite4".
 * @return false if the key is not set or the buffer is too small
 */
bool frame_key_path(const frame_key *key, char *buf, size_t size);

/** @brief Write a fingerprint as 16 lower-case hex digits. */
void frame_fingerprint_hex(uint64_t fingerprint, char out[FRAME_FINGERPRINT_HEX_SIZE]);

#endif // FRAME_KEY_H
