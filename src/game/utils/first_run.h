/**
 * @file first_run.h
 * @brief Settings for a player's first start of the HD remaster (docs/hd-remaster/18-phase12-results.md).
 *
 * When there is no settings file yet, the game starts with the HD renderer and a window that fits the desktop
 * instead of the classic renderer in a 640x400 window. Everything else keeps its default. A settings file that
 * exists is never changed, and neither is a run that names its renderer (--force-renderer, as every test does).
 */
#ifndef FIRST_RUN_H
#define FIRST_RUN_H

#include "game/utils/settings.h"

#define FIRST_RUN_RENDERER "OpenGL3-HD"
#define FIRST_RUN_FALLBACK_RENDERER "OpenGL3"

// The window is a whole multiple of the original 320x200 game at twice its size, so pixels stay square and even.
#define FIRST_RUN_BASE_W 640
#define FIRST_RUN_BASE_H 400

// Room left for the window's title bar and borders, below the usable desktop height.
#define FIRST_RUN_FRAME_H 40

/**
 * @brief The largest window of whole multiples of 640x400 that fits in the usable desktop area, at least 640x400.
 * @param usable_w, usable_h Usable desktop size (without the taskbar); 0 or less if unknown.
 * @param w, h The window size.
 */
void first_run_window_size(int usable_w, int usable_h, int *w, int *h);

/**
 * @brief Changes the default settings into those of a first start: the HD renderer and a window that fits.
 * @param s Settings, as loaded with no settings file.
 * @param usable_w, usable_h Usable desktop size; 0 or less if unknown (the window then stays at its default).
 */
void first_run_apply(settings *s, int usable_w, int usable_h);

#endif // FIRST_RUN_H
