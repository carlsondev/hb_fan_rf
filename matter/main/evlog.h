// Persistent event log: compact 16-byte records in a dedicated flash partition ("evlog", 96 KB,
// about 6,000 records), kept as a ring so the newest events always survive. Survives reboots and
// power loss. Read it with `matter esp hbfan log`.
//
// Each record carries the boot number (counted in NVS), milliseconds since that boot, an event
// type and two small values. There is no wall clock on the board: map times by noting the
// current boot and uptime (`matter esp hbfan now`) against real time.
//
// evlog_add() is safe from any task (not from ISRs) and never blocks: records go through a queue
// to a low-priority writer task, so flash writes never stall the Matter thread or the RF task.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EV_BOOT = 1,          // a: reset reason (esp_reset_reason_t), val: boot number
    EV_RESTORE,           // a: restored speed, val: last_on | (source << 8)  source 1=NVS state, 2=FanMode
    EV_HEARTBEAT,         // a: flags (bit0 Thread attached, bit1 radio ok, bits4-7 fabrics), val: free heap KB << 16 | RF task loop age s
    EV_THREAD,            // a: 1 attached, 0 detached
    EV_COMMISSION,        // a: 1 complete, 2 fail-safe expired, 3 window opened, 4 window closed, 5 fabric removed, 6 fabric committed
    EV_ATTR_WRITE,        // a: Fan Control attribute id, val: value written
    EV_DRIVE,             // a: target speed, val: mode | percent << 8 (percent 255 = null)
    EV_RESUME,            // a: resumed speed
    EV_SETTLED,           // a: settled speed (reported to Home)
    EV_REPORT,            // a: speed Home was set to without a request (remote press or revert)
    EV_KICK,              // a: final target after the kick
    EV_SEND,              // a: speed sent, val: esp_err_t (0 = ok) | attempt << 24
    EV_ALREADY,           // a: speed already at, nothing sent
    EV_GIVE_UP,           // a: target given up on, val: speed Home reverts to
    EV_REMOTE,            // a: speed from the remote, val: frames
    EV_REMOTE_IGNORED,    // a: 1 fragment, 2 other DIP, val: frames
    EV_REMOTE_OVERRIDE,   // a remote press cancelled a pending app request
    EV_RADIO_RECOVER,     // a: 1 ok, 0 failed, val: esp_err_t
    EV_RADIO_CHECK_FAIL,  // the idle radio check found the chip reset or misconfigured
    EV_RX_OVERFLOW,       // val: total pulses dropped
    EV_NVS_ERROR,         // val: esp_err_t
    EV_LOG_CLEARED,
    EV_MAX
} evlog_type_t;

// Finds the partition, scans for the newest record, counts this boot in NVS and starts the
// writer task. Logs EV_BOOT. Call once, early in app_main after nvs_flash_init().
void evlog_init(void);

void evlog_add(evlog_type_t type, uint8_t a, uint32_t val);

// Prints the newest `max` records (0 = all), oldest first, to the console.
void evlog_dump(int max);

// Erases the log (keeps counting boots).
void evlog_clear(void);

// Boot number of this run (0 if the log is unavailable).
uint32_t evlog_boot(void);

#ifdef __cplusplus
}
#endif
