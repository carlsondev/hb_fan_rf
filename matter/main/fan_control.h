// Glue between the Matter Fan Control cluster and the RF task.
#pragma once

#include <cstdint>

#include <esp_matter.h>

// Call once from the Matter event callback on kServerReady (runs on the Matter thread).
// Attaches the fan delegate, restores state without transmitting, and starts the RF task.
void fan_control_server_ready(uint16_t endpoint_id);

