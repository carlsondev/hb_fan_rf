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

// Called from the RF task when Home should show `speed` without anything being transmitted:
// a press of this fan's remote has finished (the remote is the authority, the board does not
// re-send it), or an app request could not be sent and Home reverts to what the fan is doing.
typedef void (*fan_rf_report_cb_t)(hbfan_speed_t speed);

// Starts the CC1101 and the RF task. `assumed_sent` is the speed the fan is believed to be at
// (restored state), so boot does not transmit. Returns the CC1101 init result; the task still
// runs if the radio is missing, and keeps trying to bring it back. The task also checks the
// radio's configuration every 10 s and reloads it after a chip reset.
esp_err_t fan_rf_start(hbfan_speed_t assumed_sent, fan_rf_settled_cb_t settled_cb, fan_rf_report_cb_t report_cb);

// Asks for a speed. Non-blocking. Requests are debounced: the RF task transmits once no new
// request has arrived for 1 s, so a slider drag sends one command. A failed send is retried
// (3 attempts, 2 s apart); if all fail, the report callback reverts Home. A low/medium request
// during a kick-start keeps the kick and changes its final speed. A remote press that finishes
// while a request is pending or kick-starting cancels it (the most recent action wins).
void fan_rf_request(hbfan_speed_t target);

// Seconds since the RF task last ran its loop (0xFFFF if it never ran). It loops every ~10 ms, so
// anything above a few seconds means it is stuck. For the heartbeat.
uint32_t fan_rf_loop_age_s(void);

// Whether the radio is currently configured and usable.
bool fan_rf_radio_ok(void);

#ifdef __cplusplus
}
#endif
