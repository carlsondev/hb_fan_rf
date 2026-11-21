// RF side of the Matter fan: one task owns the CC1101. It transmits speed requests and, between
// transmissions, listens on GDO2 for the fan's own remote.
#pragma once

#include <esp_err.h>

#include "fan_logic.h"

#ifdef __cplusplus
extern "C" {
#endif

// Called from the RF task once app requests have settled, just before transmitting.
typedef void (*fan_rf_settled_cb_t)(hbfan_speed_t target);

// Called from the RF task when a press of this fan's remote has finished (last frame of the
// burst). The board does not re-send it: the remote is the authority, this only updates Home.
typedef void (*fan_rf_remote_cb_t)(hbfan_speed_t speed);

// Starts the CC1101 and the RF task. `assumed_sent` is the speed the fan is believed to be at
// (restored state), so boot does not transmit. Returns the CC1101 init result; the task still
// runs (and logs) if the radio is missing.
esp_err_t fan_rf_start(hbfan_speed_t assumed_sent, fan_rf_settled_cb_t settled_cb, fan_rf_remote_cb_t remote_cb);

// Asks for a speed. Non-blocking. Requests are debounced: the RF task transmits once no new
// request has arrived for 1 s, so a slider drag sends one command. A remote press that finishes
// while a request is pending or kick-starting cancels it (the most recent action wins).
void fan_rf_request(hbfan_speed_t target);

#ifdef __cplusplus
}
#endif
