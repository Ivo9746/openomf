/**
 * @file classic_render.h
 * @brief Draws game objects from a render snapshot the way the original game does.
 * @copyright MIT License
 */

#ifndef CLASSIC_RENDER_H
#define CLASSIC_RENDER_H

#include "game/presentation/render_snapshot.h"

/** @brief Draw one sprite. */
void classic_render_object(const snap_object *obj);

/** @brief Draw the shadow of one sprite on the arena floor, if it casts one. */
void classic_render_shadow(const snap_object *obj);

/** @brief Draw all objects and shadows in the original's layer order. */
void classic_render_objects(const render_snapshot *snapshot);

#endif // CLASSIC_RENDER_H
