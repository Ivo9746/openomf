#include "game/utils/first_run.h"
#include "utils/c_string_util.h"

void first_run_window_size(int usable_w, int usable_h, int *w, int *h) {
    int scale = 1;
    while(FIRST_RUN_BASE_W * (scale + 1) <= usable_w &&
          FIRST_RUN_BASE_H * (scale + 1) <= usable_h - FIRST_RUN_FRAME_H) {
        scale++;
    }
    *w = FIRST_RUN_BASE_W * scale;
    *h = FIRST_RUN_BASE_H * scale;
}

void first_run_apply(settings *s, int usable_w, int usable_h) {
    strncpy_or_truncate(s->video.renderer, FIRST_RUN_RENDERER, sizeof(s->video.renderer));
    if(usable_w > 0 && usable_h > 0) {
        first_run_window_size(usable_w, usable_h, &s->video.screen_w, &s->video.screen_h);
    }
}
