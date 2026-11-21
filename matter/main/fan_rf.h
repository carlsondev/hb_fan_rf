// RF side of the Matter fan: one task owns the CC1101 and turns speed requests into frames.
#pragma once

#include <esp_err.h>

#include "fan_logic.h"

#ifdef __cplusplus
extern "C" {
#endif

// Called from the RF task once requests have settled, just before transmitting.
typedef void (*fan_rf_settled_cb_t)(hbfan_speed_t target);

// Starts the CC1101 and the RF task. `assumed_sent` is the speed the fan is believed to be at
// (restored state), so boot does not transmit. Returns the CC1101 init result; the task still
// runs (and logs) if the radio is missing.
esp_err_t fan_rf_start(hbfan_speed_t assumed_sent, fan_rf_settled_cb_t settled_cb);

// Asks for a speed. Non-blocking. Requests are debounced: the RF task transmits once no new
// request has arrived for 1 s, so a slider drag sends one command.
void fan_rf_request(hbfan_speed_t target);

#ifdef __cplusplus
}
#endif
