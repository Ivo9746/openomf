#ifndef OBJECT_ARRAY_H
#define OBJECT_ARRAY_H

#include "video/enums.h"
#include <epoxy/gl.h>

typedef struct object_array object_array;

typedef enum object_array_blend_mode
{
    MODE_SET = 0,
    MODE_REMAP = 1,
    MODE_ADD = 2,
    MODE_TRANSLUCENT = 3,
    MODE_SPRITE_SHADOW = 4,
} object_array_blend_mode;

typedef struct {
    int start;
    int end;
    object_array_blend_mode mode;
} object_array_batch;

object_array *object_array_create(GLfloat src_w, GLfloat src_h);
void object_array_free(object_array **array);

void object_array_prepare(object_array *array);
void object_array_finish(object_array *array);
void object_array_begin(const object_array *array, object_array_batch *state);
bool object_array_get_batch(const object_array *array, object_array_batch *state, object_array_blend_mode *mode);
void object_array_draw(const object_array *array, object_array_batch *state);
// Batches of a part of the array only: begin at item start, stop before item limit.
void object_array_begin_at(const object_array *array, object_array_batch *state, int start);
bool object_array_get_batch_until(const object_array *array, object_array_batch *state, object_array_blend_mode *mode,
                                  int limit);
// Bind the array's vertex layout again (for renderers that draw with other vertex arrays in between).
void object_array_bind(const object_array *array);
void object_array_add(object_array *array, int x, int y, int w, int h, int tx, int ty, int tw, int th, int flags,
                      int transparency, int remap_offset, int remap_rounds, int pal_offset, int pal_limit, int opacity,
                      unsigned int options);

#endif // OBJECT_ARRAY_H
