#pragma once
#include <stdint.h>
typedef struct {
    float scale, percent, applied_scale, applied_percent;
} DaveWorldScaleState;
uint8_t dave_world_scale_begin(DaveWorldScaleState*, float, float);
void dave_world_scale_applied(DaveWorldScaleState*, float, float);
uint8_t dave_world_scale_observe(DaveWorldScaleState*, float, float);
