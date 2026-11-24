#include "fan_control.h"

#include <esp_log.h>

#include <app/clusters/fan-control-server/CodegenIntegration.h>
#include <app/clusters/fan-control-server/FanControlCluster.h>
#include <app/clusters/fan-control-server/fan-control-delegate.h>
#include <app/reporting/reporting.h>
#include <platform/PlatformManager.h>

#include "evlog.h"
#include "fan_logic.h"
#include "fan_rf.h"
#include "hbfan_config.h"

using namespace chip::app::Clusters;
using chip::Protocols::InteractionModel::Status;

static const char *TAG = "fan_ctl";

// All of this state is touched only on the Matter thread (delegate, attribute callback and
// scheduled work all run there).
static uint16_t s_endpoint_id;
static hbfan_speed_t s_target = HBFAN_OFF;     // what the fan should be doing now
static hbfan_speed_t s_last_on = HBFAN_HIGH;   // last non-off speed, for resume
static hbfan_speed_t s_last_on_saved = HBFAN_OFF;
static bool s_resume_pending;                  // a "turn on" write arrived while off
static bool s_settling;                        // settle_work is writing the rounded percent back

static void show_speed(hbfan_speed_t speed);

// Runs on the Matter thread right after a "turn on" was resolved to the last speed: shows that
// speed at once, so Home doesn't display the 100% it wrote until the request settles (about 1 s
// later). The kick-start on the RF side is never shown either way.
static void show_resumed_work(intptr_t arg)
{
    hbfan_speed_t speed = (hbfan_speed_t)arg;
    if (speed == s_target) {
        show_speed(speed);
    }
}

static hbfan_speed_t speed_from_mode(FanControl::FanModeEnum mode)
{
    switch (mode) {
    case FanControl::FanModeEnum::kOff: return HBFAN_OFF;
    case FanControl::FanModeEnum::kLow: return HBFAN_LOW;
    case FanControl::FanModeEnum::kMedium: return HBFAN_MED;
    default: return HBFAN_HIGH;  // High, On, Smart
    }
}

static hbfan_speed_t speed_from_state(FanControl::FanModeEnum mode, const chip::app::DataModel::Nullable<chip::Percent> &percent)
{
    return percent.IsNull() ? speed_from_mode(mode) : hbfan_speed_from_percent(percent.Value());
}

class HbFanDelegate : public FanControl::Delegate {
public:
    explicit HbFanDelegate(chip::EndpointId endpoint) : FanControl::Delegate(endpoint) {}

    Status HandleStep(FanControl::StepDirectionEnum, bool, bool) override
    {
        return Status::UnsupportedCommand;  // Step feature not advertised
    }

    void OnFanDriveStateChanged(const FanControl::FanDriveState &state) override
    {
        if (s_settling) {
            return;  // our own write-back of the rounded percent, not a new request
        }
        hbfan_speed_t want = speed_from_state(state.mode, state.percentSetting);
        bool resumed = false;
        if (s_resume_pending) {
            s_resume_pending = false;
            if (s_target == HBFAN_OFF) {
                hbfan_speed_t speed = hbfan_resume_speed(want, s_last_on);
                if (speed != want) {
                    ESP_LOGI(TAG, "turn on: resuming last speed %d", speed);
                    evlog_add(EV_RESUME, (uint8_t)speed, 0);
                    resumed = true;
                }
                want = speed;
            }
        }
        ESP_LOGI(TAG, "drive state: mode %d, percent %d -> target %d", (int)state.mode,
                 state.percentSetting.IsNull() ? -1 : state.percentSetting.Value(), want);
        evlog_add(EV_DRIVE, (uint8_t)want,
                  (uint32_t)state.mode | ((uint32_t)(state.percentSetting.IsNull() ? 255 : state.percentSetting.Value()) << 8));
        if (want != s_target) {
            s_target = want;
            if (want != HBFAN_OFF) {
                s_last_on = want;
            }
        }
        // While the slider moves, report PercentCurrent as the raw value. When the request settles
        // it is set to 33/66/100, so it always changes at that point. Apple Home only redrew the
        // slider when PercentCurrent changed: without this, a drag that stayed in the same speed
        // band (e.g. low to 14%) left the slider at 14%.
        if (resumed) {
            // Home wrote 100% (or High) to turn the fan on; show the resumed speed instead. The
            // cluster can't be written from inside this callback, so it runs right after.
            CHIP_ERROR err = chip::DeviceLayer::PlatformMgr().ScheduleWork(show_resumed_work, (intptr_t)want);
            if (err != CHIP_NO_ERROR) {
                ESP_LOGE(TAG, "failed to schedule the resumed-speed display: %" CHIP_ERROR_FORMAT, err.Format());
            }
        } else if (!state.percentSetting.IsNull()) {
            FanControlCluster *cluster = FanControl::FindClusterOnEndpoint(s_endpoint_id);
            if (cluster != nullptr) {
                cluster->SetPercentCurrent(state.percentSetting.Value());
            }
        }
        // Request on every change, even within the same speed band, so the RF task's 1 s
        // debounce restarts and the rounded percent is not written back mid-drag.
        fan_rf_request(want);
    }
};

// Pushes a speed into the cluster as the current state (33/66/100), without it counting as a
// controller request. Matter thread only.
static void show_speed(hbfan_speed_t speed)
{
    FanControlCluster *cluster = FanControl::FindClusterOnEndpoint(s_endpoint_id);
    if (cluster == nullptr) {
        return;
    }
    uint8_t percent = hbfan_percent_for_speed(speed);
    s_settling = true;  // not a request from a controller: don't send it back out
    cluster->SetPercentSetting(chip::app::DataModel::MakeNullable(percent));
    s_settling = false;
    cluster->SetPercentCurrent(percent);
    cluster->SetSpeedCurrent((uint8_t)speed);
    MatterReportingAttributeChangeCallback(s_endpoint_id, FanControl::Id, FanControl::Attributes::PercentSetting::Id);
    MatterReportingAttributeChangeCallback(s_endpoint_id, FanControl::Id, FanControl::Attributes::PercentCurrent::Id);
}

// Runs on the Matter thread once the RF task has settled on a target: reports the rounded
// speed back (so Home's slider shows 33/66/100) and saves the resume speed.
static void settle_work(intptr_t arg)
{
    hbfan_speed_t settled = (hbfan_speed_t)arg;
    if (settled != s_target) {
        return;  // superseded by a newer request
    }
    // show_speed() also reports both attributes even if unchanged, in case a controller missed it.
    show_speed(settled);
    ESP_LOGI(TAG, "settled: speed %d, reported %u%%", settled, hbfan_percent_for_speed(settled));
    evlog_add(EV_SETTLED, (uint8_t)settled, 0);
    if (s_last_on != s_last_on_saved) {
        if (hbfan_config_set_last_on((uint8_t)s_last_on) == ESP_OK) {
            s_last_on_saved = s_last_on;
        }
    }
}

// Runs on the Matter thread when Home should show what the fan is doing without anything being
// transmitted: after a press of the fan's own remote (the remote is the authority; see
// STATUS.md), or after an app request could not be sent.
static void report_work(intptr_t arg)
{
    hbfan_speed_t speed = (hbfan_speed_t)arg;
    s_target = speed;
    s_resume_pending = false;
    if (speed != HBFAN_OFF) {
        s_last_on = speed;
    }
    show_speed(speed);
    ESP_LOGI(TAG, "Home now shows speed %d (%u%%)", speed, hbfan_percent_for_speed(speed));
    evlog_add(EV_REPORT, (uint8_t)speed, 0);
    if (s_last_on != s_last_on_saved) {
        if (hbfan_config_set_last_on((uint8_t)s_last_on) == ESP_OK) {
            s_last_on_saved = s_last_on;
        }
    }
}

// Called from the RF task.
static void on_rf_report(hbfan_speed_t speed)
{
    CHIP_ERROR err = chip::DeviceLayer::PlatformMgr().ScheduleWork(report_work, (intptr_t)speed);
    if (err != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "failed to schedule state report: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

// Called from the RF task.
static void on_rf_settled(hbfan_speed_t target)
{
    CHIP_ERROR err = chip::DeviceLayer::PlatformMgr().ScheduleWork(settle_work, (intptr_t)target);
    if (err != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "failed to schedule state report: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

void fan_control_on_pre_update(uint32_t attribute_id, const esp_matter_attr_val_t *val)
{
    if (s_target != HBFAN_OFF) {
        return;
    }
    // Apple Home's tile turns the fan on with FanMode High when PercentSetting is non-zero, and
    // with PercentSetting 100 when it is 0 (which it is after Off). A slider drag from off sends
    // small values first, so a direct jump to 100 is treated as "turn on" too.
    uint8_t v = val->val.u8;
    if ((attribute_id == FanControl::Attributes::FanMode::Id &&
         (v == (uint8_t)FanControl::FanModeEnum::kHigh || v == (uint8_t)FanControl::FanModeEnum::kOn)) ||
        (attribute_id == FanControl::Attributes::PercentSetting::Id && v == 100)) {
        s_resume_pending = true;
    }
}

void fan_control_server_ready(uint16_t endpoint_id)
{
    static bool started;
    if (started) {
        return;
    }
    started = true;
    s_endpoint_id = endpoint_id;

    uint8_t saved = 0;
    if (hbfan_config_get_last_on(&saved) == ESP_OK && saved >= HBFAN_LOW && saved <= HBFAN_HIGH) {
        s_last_on = (hbfan_speed_t)saved;
        s_last_on_saved = s_last_on;
    }

    FanControlCluster *cluster = FanControl::FindClusterOnEndpoint(endpoint_id);
    if (cluster == nullptr) {
        ESP_LOGE(TAG, "Fan Control cluster not found on endpoint %u; fan will not respond", endpoint_id);
        return;
    }
    // Restore what the fan was last sent or seen at (our own NVS record: esp-matter keeps
    // PercentSetting volatile, so it reads 0 after a reboot). Without a record, fall back to the
    // FanMode the cluster persisted. Nothing is transmitted at boot.
    uint8_t state = 0;
    const char *from = "saved state";
    if (hbfan_config_get_state(&state) == ESP_OK) {
        s_target = (hbfan_speed_t)state;
    } else {
        s_target = speed_from_mode(cluster->GetFanMode());
        from = "FanMode";
    }
    ESP_LOGI(TAG, "restored from %s: target %d, last on %d", from, s_target, s_last_on);
    evlog_add(EV_RESTORE, (uint8_t)s_target, (uint32_t)s_last_on | ((from[0] == 's' ? 1u : 2u) << 8));
    static HbFanDelegate delegate(endpoint_id);
    FanControl::SetDefaultDelegate(endpoint_id, &delegate);

    // Show it in Home. show_speed() marks the write as ours, so it is not taken as a request.
    show_speed(s_target);

    fan_rf_start(s_target, on_rf_settled, on_rf_report);
}
