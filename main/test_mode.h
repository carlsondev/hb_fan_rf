// Standalone button test mode: the DevKitM-1 BOOT button (GPIO9) steps through
// and sends a fixed list of test frames; the onboard RGB LED (GPIO8) shows state.
//
//   short press  : send the current step's frame (LED white while sending)
//   hold 1 s     : advance to the next step (LED blinks the step number in the fan's color)
//
// Result after a send: LED returns to the fan's color on success, or blinks red 3x on error
// (for example, the CC1101 is not responding).
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// radio_ok: whether cc1101_init/hb_fan_tx_init succeeded (only used for the boot indication).
void test_mode_start(bool radio_ok);

// Registers the `step` console command. Call after the console REPL is created.
void test_mode_register_cmd(void);

#ifdef __cplusplus
}
#endif
