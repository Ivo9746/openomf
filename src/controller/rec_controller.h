#ifndef REC_CONTROLLER_H
#define REC_CONTROLLER_H

#include "controller/controller.h"
#include "formats/rec.h"
#include "utils/hashmap.h"

void rec_controller_create(controller *ctrl, int player, sd_rec_file *rec);
void rec_controller_free(controller *ctrl);
/** @brief The last tick the controller read inputs for; it reads each tick once. For tests that go back in time. */
uint32_t rec_controller_get_last_tick(const controller *ctrl);
void rec_controller_set_last_tick(controller *ctrl, uint32_t tick);

#endif // REC_CONTROLLER_H
