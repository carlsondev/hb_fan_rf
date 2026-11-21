#include "fan_control.h"

#include <esp_log.h>

#include <app/clusters/fan-control-server/CodegenIntegration.h>
#include <app/clusters/fan-control-server/FanControlCluster.h>
#include <app/clusters/fan-control-server/fan-control-delegate.h>
#include <app/reporting/reporting.h>
#include <platform/PlatformManager.h>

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
        if (s_resume_pending) {
            s_resume_pending = false;
            if (s_target == HBFAN_OFF) {
                hbfan_speed_t resumed = hbfan_resume_speed(want, s_last_on);
                if (resumed != want) {
                    ESP_LOGI(TAG, "turn on: resuming last speed %d", resumed);
                }
                want = resumed;
            }
        }
        ESP_LOGI(TAG, "drive state: mode %d, percent %d -> target %d", (int)state.mode,
                 state.percentSetting.IsNull() ? -1 : state.percentSetting.Value(), want);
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
        if (!state.percentSetting.IsNull()) {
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

// Runs on the Matter thread once the RF task has settled on a target: reports the rounded
// speed back (so Home's slider shows 33/66/100) and saves the resume speed.
static void settle_work(intptr_t arg)
{
    hbfan_speed_t settled = (hbfan_speed_t)arg;
    if (settled != s_target) {
        return;  // superseded by a newer request
    }
    FanControlCluster *cluster = FanControl::FindClusterOnEndpoint(s_endpoint_id);
    if (cluster != nullptr) {
        uint8_t percent = hbfan_percent_for_speed(settled);
        s_settling = true;
        cluster->SetPercentSetting(chip::app::DataModel::MakeNullable(percent));
        s_settling = false;
        cluster->SetPercentCurrent(percent);
        cluster->SetSpeedCurrent((uint8_t)settled);
        // Also report both even if unchanged, in case a controller missed the change.
        MatterReportingAttributeChangeCallback(s_endpoint_id, FanControl::Id, FanControl::Attributes::PercentSetting::Id);
        MatterReportingAttributeChangeCallback(s_endpoint_id, FanControl::Id, FanControl::Attributes::PercentCurrent::Id);
        ESP_LOGI(TAG, "settled: speed %d, reported %u%%", settled, percent);
    }
    if (s_last_on != s_last_on_saved) {
        if (hbfan_config_set_last_on((uint8_t)s_last_on) == ESP_OK) {
            s_last_on_saved = s_last_on;
        }
    }
}

// Runs on the Matter thread after a press of the fan's own remote: show its state in Home.
// Nothing is transmitted (the remote is the authority; see STATUS.md).
static void remote_work(intptr_t arg)
{
    hbfan_speed_t speed = (hbfan_speed_t)arg;
    s_target = speed;
    s_resume_pending = false;
    if (speed != HBFAN_OFF) {
        s_last_on = speed;
    }
    FanControlCluster *cluster = FanControl::FindClusterOnEndpoint(s_endpoint_id);
    if (cluster != nullptr) {
        uint8_t percent = hbfan_percent_for_speed(speed);
        s_settling = true;  // not a request from a controller: don't send it back out
        cluster->SetPercentSetting(chip::app::DataModel::MakeNullable(percent));
        s_settling = false;
        cluster->SetPercentCurrent(percent);
        cluster->SetSpeedCurrent((uint8_t)speed);
        MatterReportingAttributeChangeCallback(s_endpoint_id, FanControl::Id, FanControl::Attributes::PercentSetting::Id);
        MatterReportingAttributeChangeCallback(s_endpoint_id, FanControl::Id, FanControl::Attributes::PercentCurrent::Id);
        ESP_LOGI(TAG, "remote: Home now shows speed %d (%u%%)", speed, percent);
    }
    if (s_last_on != s_last_on_saved) {
        if (hbfan_config_set_last_on((uint8_t)s_last_on) == ESP_OK) {
            s_last_on_saved = s_last_on;
        }
    }
}

// Called from the RF task.
static void on_rf_remote(hbfan_speed_t speed)
{
    CHIP_ERROR err = chip::DeviceLayer::PlatformMgr().ScheduleWork(remote_work, (intptr_t)speed);
    if (err != CHIP_NO_ERROR) {
        ESP_LOGE(TAG, "failed to schedule remote update: %" CHIP_ERROR_FORMAT, err.Format());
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
    // The cluster restores FanMode from its own storage; take that as the fan's current state
    // and do not transmit at boot.
    s_target = speed_from_state(cluster->GetFanMode(), cluster->GetPercentSetting());
    ESP_LOGI(TAG, "restored: target %d, last on %d", s_target, s_last_on);

    static HbFanDelegate delegate(endpoint_id);
    FanControl::SetDefaultDelegate(endpoint_id, &delegate);

    fan_rf_start(s_target, on_rf_settled, on_rf_remote);
}
