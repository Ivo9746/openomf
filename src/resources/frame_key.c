#include "resources/frame_key.h"
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define FNV64_OFFSET 0xcbf29ce484222325ULL
#define FNV64_PRIME 0x100000001b3ULL

static uint64_t fnv64_byte(uint64_t h, uint8_t b) {
    return (h ^ b) * FNV64_PRIME;
}

static uint64_t fnv64_u32(uint64_t h, uint32_t v) {
    for(int i = 0; i < 4; i++) {
        h = fnv64_byte(h, (uint8_t)(v >> (8 * i)));
    }
    return h;
}

uint64_t frame_fingerprint_begin(int w, int h, int transparent) {
    uint64_t hash = FNV64_OFFSET;
    hash = fnv64_u32(hash, (uint32_t)w);
    hash = fnv64_u32(hash, (uint32_t)h);
    return fnv64_u32(hash, (uint32_t)transparent);
}

uint64_t frame_fingerprint_add(uint64_t fingerprint, uint8_t pixel) {
    return fnv64_byte(fingerprint, pixel);
}

uint64_t frame_fingerprint(int w, int h, int transparent, const uint8_t *pixels) {
    uint64_t hash = frame_fingerprint_begin(w, h, transparent);
    const size_t count = (w > 0 && h > 0) ? (size_t)w * (size_t)h : 0;
    for(size_t i = 0; i < count; i++) {
        hash = fnv64_byte(hash, pixels[i]);
    }
    return hash;
}

void frame_key_set(frame_key *key, frame_source source, const char *file, int anim, int frame, uint64_t fingerprint) {
    memset(key, 0, sizeof(*key));
    key->fingerprint = fingerprint;
    key->source = (uint8_t)source;
    key->anim = (uint8_t)anim;
    key->frame = (uint16_t)frame;
    for(size_t i = 0; file != NULL && file[i] != '\0' && file[i] != '.' && i < FRAME_KEY_FILE_SIZE - 1; i++) {
        key->file[i] = (char)toupper((unsigned char)file[i]);
    }
}

bool frame_key_is_set(const frame_key *key) {
    return key->source != FRAME_SOURCE_NONE && key->file[0] != '\0';
}

bool frame_key_path(const frame_key *key, char *buf, size_t size) {
    if(!frame_key_is_set(key)) {
        return false;
    }
    int n;
    if(key->source == FRAME_SOURCE_AF) {
        n = snprintf(buf, size, "af/%s/move%u/sprite%u", key->file, (unsigned)key->anim, (unsigned)key->frame);
    } else {
        n = snprintf(buf, size, "bk/%s/anim%u/sprite%u", key->file, (unsigned)key->anim, (unsigned)key->frame);
    }
    return n > 0 && (size_t)n < size;
}

void frame_fingerprint_hex(uint64_t fingerprint, char out[FRAME_FINGERPRINT_HEX_SIZE]) {
    snprintf(out, FRAME_FINGERPRINT_HEX_SIZE, "%016" PRIx64, fingerprint);
}
