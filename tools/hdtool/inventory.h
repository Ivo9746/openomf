/*
 * Inventory of every original sprite frame of the HARs (FIGHTR*.AF) and scenes (*.BK), read from the game data the
 * same way the game loads it (resources/animation.c), with the same frame keys and fingerprints.
 */
#ifndef HDTOOL_INVENTORY_H
#define HDTOOL_INVENTORY_H

#include "resources/frame_key.h"
#include "utils/compat.h"
#include "video/vga_palette.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Palette indices 0-47 are the three player colour ranges (16 shades each): the colormask regions. They hold the
// pilot's colours for HAR sprites (shifted by 48 for player 2) and in the scenes that load them (arenas, MECHLAB,
// MELEE, NEWSROOM, VS); elsewhere (INTRO, END, ...) they are ordinary scene colours.
#define HD_PLAYER_COLOR_INDICES 48

typedef struct hd_frame {
    frame_key key;
    char path[FRAME_KEY_PATH_SIZE]; // path key
    char fingerprint_hex[FRAME_FINGERPRINT_HEX_SIZE];
    int w, h;                       // original size
    int pos_x, pos_y;               // origin offset (sprite.pos): where (0, 0) of the image is drawn
    uint16_t ranges;                // bit r: uses palette indices 16r..16r+15
    const uint8_t *pixels;          // decoded palette indices, row by row; 0 is transparent
    const vga_palette *palette;     // for previews: the scene's first palette; arena 0's for HARs
    int reference_of;               // a "missing" sprite that shows another frame of the file: its index, else -1
    int first;                      // first frame with the same fingerprint (itself if it is the first)
    int uses;                       // on the first frame: number of frames with this fingerprint
    bool player_colors;             // this frame shows pilot colours (indices 1-47 in a player-colour context)
    bool colormask;                 // on the first frame: some frame with this image shows pilot colours
    bool mixed;                     // on the first frame: the image is also used where 1-47 are ordinary colours
} hd_frame;

typedef struct hd_inventory {
    hd_frame *frames;
    int count;
    int capacity;
    int images; // distinct fingerprints
    int mixed;  // images used both with pilot colours and with ordinary colours
    // owned storage
    uint8_t **pixel_buffers;
    int pixel_buffer_count;
    vga_palette *palettes;
    int palette_count;
    char resource_dir[1024]; // where the game files were read from
} hd_inventory;

bool hd_inventory_load(hd_inventory *inv, const char *resource_dir);
void hd_inventory_free(hd_inventory *inv);

/** Index of the frame with this path key, or -1. */
int hd_inventory_find_path(const hd_inventory *inv, const char *path);

/**
 * snprintf() for file names and paths: if the result does not fit in `size` bytes, exits the tool with an error
 * instead of going on with a cut-off name.
 */
void path_printf(char *out, size_t size, const char *fmt, ...) ATTR_FORMAT_PRINTF(3, 4);

#endif // HDTOOL_INVENTORY_H
