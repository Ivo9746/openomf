#ifndef GL3_HD_RENDERER_H
#define GL3_HD_RENDERER_H

#include "video/renderers/renderer.h"

// "OpenGL3-HD": the HD renderer (docs/hd-remaster/14-phase4-results.md). Draws HD art from a compiled pack over the
// classic indexed image; without a pack (or with HD art switched off) it shows the Original image ("Original+").
void gl3_hd_renderer_set_callbacks(renderer *gl3_hd_renderer);

#endif // GL3_HD_RENDERER_H
