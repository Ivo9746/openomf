#include "game/presentation/screen_shake.h"
#include "game/presentation/interpolation.h"
#include <math.h>

float screen_shake_curve(float n) {
    if(n <= 0.0f) {
        return 0.0f;
    }
    return sinf(n) * 5.0f * (n / 15.0f);
}

// The counter at the display time. It counts down by one per tick, so between two ticks it is in between. A shake
// that started in the current tick counts down from one more than its first value.
static float counter_at(int previous, int current, float alpha) {
    if(current <= 0) {
        return 0.0f;
    }
    if(current > previous) {
        return (float)current + (1.0f - alpha);
    }
    return (float)previous + ((float)current - (float)previous) * alpha;
}

void screen_shake_offset(const render_snapshot *previous, const render_snapshot *current, float alpha,
                         screen_shake_mode mode, float *x, float *y) {
    switch(mode) {
        case SCREEN_SHAKE_OFF:
            *x = 0.0f;
            *y = 0.0f;
            return;
        case SCREEN_SHAKE_SMOOTH:
        case SCREEN_SHAKE_REDUCED:
            break;
        default:
            *x = (float)current->shake_x;
            *y = (float)current->shake_y;
            return;
    }
    alpha = fminf(fmaxf(alpha, 0.0f), 1.0f);
    int previous_h = current->shake_h;
    int previous_v = current->shake_v;
    if(previous != NULL && render_snapshot_can_interpolate(previous, current)) {
        previous_h = previous->shake_h;
        previous_v = previous->shake_v;
    } else {
        alpha = 1.0f;
    }
    const float strength = mode == SCREEN_SHAKE_REDUCED ? 0.5f : 1.0f;
    *x = screen_shake_curve(counter_at(previous_h, current->shake_h, alpha)) * strength;
    *y = screen_shake_curve(counter_at(previous_v, current->shake_v, alpha)) * strength;
}
