/**
 * @file art_viewer.h
 * @brief HD art viewer (--viewer): every frame of a HAR or scene, original and HD art side by side, with marks.
 * @details A tool for artists and reviewers (docs/hd-remaster/22-phase11-results.md), run instead of the game. It
 *          only reads the game files and draws; it has no game state. Needs OpenGL3-HD: the marks and texts are drawn
 *          on its HUD layer, at screen resolution.
 *
 *          spec: "<file>[,move=N][,frame=N][,mode=split|hd|classic][,marks=oahd][,pilot=N][,light=off|on|point]
 *          [,lightpos=XxY]", e.g. "FIGHTR0,move=12,frame=3". file is a HAR (FIGHTR0..FIGHTR10) or a scene
 *          (ARENA0, MECHLAB, ...); move is also the animation number of a scene. Marks: o = the original's outline,
 *          a = anchor, h = hit points, d = where the art's silhouette differs from the original (needs art_dir).
 * @copyright MIT License
 */

#ifndef ART_VIEWER_H
#define ART_VIEWER_H

#include "utils/path.h"
#include <stdbool.h>

/**
 * @brief Runs the viewer until the window is closed or Escape is pressed.
 * @param spec What to show first, see above
 * @param art_dir Source HD pack (PNG files) for the silhouette and anchor checks; not set: no checks
 * @param shot Not set: interactive. Set: draw the frame of spec, save a screenshot to this file, and return (tests)
 * @return false when the spec or the game files are wrong, or the renderer cannot show the viewer
 */
bool art_viewer_run(const char *spec, const path *art_dir, const path *shot);

#endif // ART_VIEWER_H
