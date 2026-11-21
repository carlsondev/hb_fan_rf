// Glue between the Matter Fan Control cluster and the RF task.
#pragma once

#include <cstdint>

#include <esp_matter.h>

// Call once from the Matter event callback on kServerReady (runs on the Matter thread).
// Attaches the fan delegate, restores state without transmitting, and starts the RF task.
void fan_control_server_ready(uint16_t endpoint_id);

// Call from the attribute PRE_UPDATE callback for Fan Control writes. Used to tell a
// "turn on" (FanMode High/On while off) apart from a slider move, so the fan can resume
// its last speed.
void fan_control_on_pre_update(uint32_t attribute_id, const esp_matter_attr_val_t *val);
