#ifndef VIDEO_ENUMS_H
#define VIDEO_ENUMS_H

typedef enum
{
    // If this is on, then we remap sprite using the selected index and blit.
    // Otherwise we use sprite palette indexes as remap selection indexes and modify existing image.
    SPRITE_REMAP = 0x01,
    // Render sprite at 1/4th height, and use four samples of its mask to generate a coverage
    SPRITE_SHADOW = 0x02,
    // This implements the "bg" tag feature. Add indexes together in the postprocess.
    // Requires FBUFOPT_CREDITS.
    SPRITE_INDEX_ADD = 0x04,
    // Draw the sprite translucent. Used by shadows moves, chronos's stasis.
    SPRITE_TRANSLUCENT = 0x08,
    // OpenGL3-HD: draw the original image even where the HD pack has art for it (the art viewer). Other renderers
    // ignore it.
    SPRITE_NO_HD = 0x10,
} renderer_options;

typedef enum
{
    // Set when displaying the credits.
    // SPRITE_INDEX_ADD requires this, and is allowed to break
    // whatever effects aren't used on the credits.
    FBUFOPT_CREDITS = 0x01,
    // Set in the arenas: a renderer that supports widescreen may show more than the 320x200 playfield there
    // (extended background, HUD at the edges). Other scenes are shown at 4:3.
    FBUFOPT_WIDE = 0x02,
} renderer_framebuffer_options;

// Where a draw belongs in a view wider than the 320x200 playfield. Renderers without widescreen ignore it.
typedef enum
{
    VIDEO_ANCHOR_PLAYFIELD = 0, // the playfield; a widescreen view clips it to the 320x200 area
    VIDEO_ANCHOR_LEFT,          // HUD at the left edge of the view
    VIDEO_ANCHOR_CENTER,        // HUD in the middle of the view, not clipped
    VIDEO_ANCHOR_RIGHT,         // HUD at the right edge of the view
} video_anchor;

typedef enum
{
    FLIP_NONE = 0,
    FLIP_HORIZONTAL = 0x1,
    FLIP_VERTICAL = 0x2,
} video_flip_mode;

#endif // VIDEO_ENUMS_H
