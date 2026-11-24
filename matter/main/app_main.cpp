// hb_fan_matter: one Harbor Breeze fan as a Matter Fan device over Thread.
//
// Fan endpoint with the MultiSpeed feature only (SpeedMax 3, FanModeSequence Off/Low/Med/High).
// fan_control.cpp maps Matter writes to a speed (resuming the last speed on "turn on"),
// fan_rf.c debounces and transmits it through the CC1101 (with a high kick-start from off) and,
// between sends, listens on GDO2 for the fan's own remote so Home follows it (no re-send),
// and the DIP code and resume speed live in NVS (hbfan_config.cpp). See STATUS.md.
//
// Console: `matter esp hbfan [dip <dddd> | log [n|all] | log clear | now]`, `matter device factoryreset`,
// `matter onboardingcodes ble`. Events are kept across reboots in the evlog partition (evlog.c).
// Holding BOOT for 5 s and releasing also factory-resets.

#include <cinttypes>

#include <esp_err.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

#include <esp_matter.h>
#include <esp_matter_console.h>

#include <app_reset.h>
#include <button_gpio.h>
#include <common_macros.h>
#include <device.h>
#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
#include <platform/ESP32/OpenthreadLauncher.h>
#endif

#include <app/server/CommissioningWindowManager.h>
#include <app/server/Server.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/ESP32/ESP32Config.h>

#include "evlog.h"
#include "fan_control.h"
#include "fan_rf.h"
#include "hbfan_config.h"

static const char *TAG = "hb_fan";

using namespace esp_matter;
using namespace esp_matter::attribute;
using namespace esp_matter::endpoint;
using namespace chip::app::Clusters;

static constexpr uint8_t k_speed_max = 3;  // off, low, medium, high on the remote
static constexpr auto k_commissioning_timeout_s = 300;
static uint16_t s_fan_endpoint_id;

static void app_event_cb(const ChipDeviceEvent *event, intptr_t /*arg*/)
{
    switch (event->Type) {
    case chip::DeviceLayer::DeviceEventType::kCommissioningComplete:
        ESP_LOGI(TAG, "Commissioning complete");
        evlog_add(EV_COMMISSION, 1, 0);
        break;
    case chip::DeviceLayer::DeviceEventType::kFailSafeTimerExpired:
        ESP_LOGI(TAG, "Commissioning failed, fail safe timer expired");
        evlog_add(EV_COMMISSION, 2, 0);
        break;
    case chip::DeviceLayer::DeviceEventType::kCommissioningWindowOpened:
        ESP_LOGI(TAG, "Commissioning window opened");
        evlog_add(EV_COMMISSION, 3, 0);
        // An unpaired board never gets kServerReady (it waits for DNS-SD, which needs a Thread
        // network), so start the fan here too. fan_control_server_ready() runs only once.
        fan_control_server_ready(s_fan_endpoint_id);
        break;
    case chip::DeviceLayer::DeviceEventType::kCommissioningWindowClosed:
        ESP_LOGI(TAG, "Commissioning window closed");
        evlog_add(EV_COMMISSION, 4, 0);
        break;
    case chip::DeviceLayer::DeviceEventType::kFabricRemoved: {
        ESP_LOGI(TAG, "Fabric removed");
        evlog_add(EV_COMMISSION, 5, 0);
        // After the last controller removes us, reopen pairing so the board can be re-added
        // without a factory reset.
        if (chip::Server::GetInstance().GetFabricTable().FabricCount() == 0) {
            chip::CommissioningWindowManager &mgr = chip::Server::GetInstance().GetCommissioningWindowManager();
            if (!mgr.IsCommissioningWindowOpen()) {
                CHIP_ERROR err = mgr.OpenBasicCommissioningWindow(chip::System::Clock::Seconds16(k_commissioning_timeout_s),
                                                                  chip::CommissioningWindowAdvertisement::kDnssdOnly);
                if (err != CHIP_NO_ERROR) {
                    ESP_LOGE(TAG, "Failed to open commissioning window, err:%" CHIP_ERROR_FORMAT, err.Format());
                }
            }
        }
        break;
    }
    case chip::DeviceLayer::DeviceEventType::kFabricCommitted:
        ESP_LOGI(TAG, "Fabric committed");
        evlog_add(EV_COMMISSION, 6, 0);
        break;
    case chip::DeviceLayer::DeviceEventType::kThreadStateChange:
        if (event->ThreadStateChange.RoleChanged) {
            bool attached = chip::DeviceLayer::ConnectivityMgr().IsThreadAttached();
            ESP_LOGI(TAG, "Thread %s", attached ? "attached" : "detached");
            evlog_add(EV_THREAD, attached ? 1 : 0, 0);
        }
        break;
    case chip::DeviceLayer::DeviceEventType::kServerReady:
        fan_control_server_ready(s_fan_endpoint_id);
        break;
    default:
        break;
    }
}

static esp_err_t app_identification_cb(identification::callback_type_t type, uint16_t /*endpoint_id*/, uint8_t effect_id,
                                       uint8_t effect_variant, void * /*priv_data*/)
{
    ESP_LOGI(TAG, "Identify: type %u, effect %u, variant %u", type, effect_id, effect_variant);
    return ESP_OK;
}

static const char *fan_attr_name(uint32_t attribute_id)
{
    switch (attribute_id) {
    case FanControl::Attributes::FanMode::Id: return "FanMode";
    case FanControl::Attributes::FanModeSequence::Id: return "FanModeSequence";
    case FanControl::Attributes::PercentSetting::Id: return "PercentSetting";
    case FanControl::Attributes::PercentCurrent::Id: return "PercentCurrent";
    case FanControl::Attributes::SpeedMax::Id: return "SpeedMax";
    case FanControl::Attributes::SpeedSetting::Id: return "SpeedSetting";
    case FanControl::Attributes::SpeedCurrent::Id: return "SpeedCurrent";
    default: return "other";
    }
}

static esp_err_t app_attribute_update_cb(attribute::callback_type_t type, uint16_t endpoint_id, uint32_t cluster_id,
                                         uint32_t attribute_id, esp_matter_attr_val_t *val, void * /*priv_data*/)
{
    if (endpoint_id == s_fan_endpoint_id && cluster_id == FanControl::Id) {
        if (type == PRE_UPDATE) {
            if (attribute_id == FanControl::Attributes::FanMode::Id ||
                attribute_id == FanControl::Attributes::PercentSetting::Id ||
                attribute_id == FanControl::Attributes::SpeedSetting::Id) {
                evlog_add(EV_ATTR_WRITE, (uint8_t)attribute_id, val->val.u8);
            }
            fan_control_on_pre_update(attribute_id, val);
        }
        // u8 covers every Fan Control attribute we expose; 255 means null for the nullable ones.
        ESP_LOGI(TAG, "%s %s (0x%04" PRIx32 ") = %u (val type %d)", type == PRE_UPDATE ? "PRE " : "POST",
                 fan_attr_name(attribute_id), attribute_id, val->val.u8, (int)val->type);
    }
    return ESP_OK;
}

// Every 15 minutes (first after 1 minute): Thread attached, radio ok, fabric count, free heap and
// how long ago the RF task last ran its loop. A stuck RF task or a lost network shows up here.
static void heartbeat_task(void * /*arg*/)
{
    vTaskDelay(pdMS_TO_TICKS(60 * 1000));
    for (;;) {
        bool attached = false;
        uint8_t fabrics = 0;
        {
            esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
            attached = chip::DeviceLayer::ConnectivityMgr().IsThreadAttached();
            fabrics = chip::Server::GetInstance().GetFabricTable().FabricCount();
        }
        uint8_t flags = (attached ? 1 : 0) | (fan_rf_radio_ok() ? 2 : 0) | (uint8_t)((fabrics & 0x0F) << 4);
        uint32_t heap_kb = esp_get_free_heap_size() / 1024;
        evlog_add(EV_HEARTBEAT, flags, (heap_kb << 16) | (fan_rf_loop_age_s() & 0xFFFF));
        vTaskDelay(pdMS_TO_TICKS(15 * 60 * 1000));
    }
}

static void button_init(void)
{
    button_handle_t handle = NULL;
    const button_config_t btn_cfg = {0};
    const button_gpio_config_t btn_gpio_cfg = button_driver_get_config();
    if (iot_button_new_gpio_device(&btn_cfg, &btn_gpio_cfg, &handle) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create button device");
        return;
    }
    app_reset_button_register(handle);
}

// Stores a per-board serial number (HBRF- plus the last 3 bytes of the base MAC) in the
// chip-factory NVS namespace, where the Basic Information cluster reads SerialNumber from.
// One firmware image serves all three boards, so the serial can't be a build-time constant.
static void ensure_serial_number()
{
    using chip::DeviceLayer::Internal::ESP32Config;
    if (ESP32Config::ConfigValueExists(ESP32Config::kConfigKey_SerialNum)) {
        return;
    }
    uint8_t mac[6] = {};
    if (esp_read_mac(mac, ESP_MAC_BASE) != ESP_OK) {
        ESP_LOGW(TAG, "could not read the MAC; serial number stays at the fallback");
        return;
    }
    char serial[16];
    snprintf(serial, sizeof(serial), "HBRF-%02X%02X%02X", mac[3], mac[4], mac[5]);
    CHIP_ERROR err = ESP32Config::WriteConfigValueStr(ESP32Config::kConfigKey_SerialNum, serial);
    if (err == CHIP_NO_ERROR) {
        ESP_LOGI(TAG, "serial number set to %s", serial);
    } else {
        ESP_LOGW(TAG, "could not store the serial number: %" CHIP_ERROR_FORMAT, err.Format());
    }
}

extern "C" void app_main()
{
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // The partition is full or from a newer NVS format and can't be used as is. Erasing loses
        // pairing and the DIP code, but the alternative is a board that never starts Matter.
        ESP_LOGE(TAG, "NVS unusable (%s); erasing it", esp_err_to_name(nvs_err));
        nvs_err = nvs_flash_erase();
        if (nvs_err == ESP_OK) {
            nvs_err = nvs_flash_init();
        }
    }
    if (nvs_err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(nvs_err));
    }
    evlog_init();
    if (nvs_err != ESP_OK) {
        evlog_add(EV_NVS_ERROR, 0, (uint32_t)nvs_err);
    } else {
        ensure_serial_number();
    }
    button_init();

    char dip[HBFAN_DIP_LEN + 1] = {};
    if (hbfan_config_get_dip(dip) == ESP_OK) {
        ESP_LOGI(TAG, "DIP code %s", dip);
    } else {
        ESP_LOGW(TAG, "DIP code not set. Run: matter esp hbfan dip <dddd>");
    }

    node::config_t node_config;
    node_t *node = node::create(&node_config, app_attribute_update_cb, app_identification_cb);
    ABORT_APP_ON_FAILURE(node != nullptr, ESP_LOGE(TAG, "Failed to create Matter node"));

    fan::config_t fan_config;
    fan_config.fan_control.fan_mode = (uint8_t)FanControl::FanModeEnum::kOff;
    fan_config.fan_control.fan_mode_sequence = (uint8_t)FanControl::FanModeSequenceEnum::kOffLowMedHigh;
    fan_config.fan_control.percent_setting = (uint8_t)0;
    endpoint_t *endpoint = fan::create(node, &fan_config, ENDPOINT_FLAG_NONE, nullptr);
    ABORT_APP_ON_FAILURE(endpoint != nullptr, ESP_LOGE(TAG, "Failed to create fan endpoint"));
    s_fan_endpoint_id = endpoint::get_id(endpoint);

    // MultiSpeed only. No rocking, wind or airflow direction: Apple Home turns each into a control
    // (Oscillate, the direction button) that these fans can't do.
    cluster_t *fan_cluster = cluster::get(endpoint, FanControl::Id);
    cluster::fan_control::feature::multi_speed::config_t multi_speed_config;
    multi_speed_config.speed_max = k_speed_max;
    multi_speed_config.speed_setting = (uint8_t)0;
    ABORT_APP_ON_FAILURE(cluster::fan_control::feature::multi_speed::add(fan_cluster, &multi_speed_config) == ESP_OK,
                         ESP_LOGE(TAG, "Failed to add MultiSpeed feature"));
    ESP_LOGI(TAG, "Fan created with endpoint_id %d", s_fan_endpoint_id);

    // Note: esp-matter keeps PercentSetting / SpeedSetting volatile (not saved to flash), so
    // restoring the fan state after a reboot needs our own NVS record (step 3).

#if CHIP_DEVICE_CONFIG_ENABLE_THREAD
    // Native 802.15.4 radio, no host; same settings as the esp-matter light example.
    esp_openthread_platform_config_t config = {
        .radio_config = {.radio_mode = RADIO_MODE_NATIVE},
        .host_config = {.host_connection_mode = HOST_CONNECTION_MODE_NONE},
        .port_config = {.storage_partition_name = "nvs", .netif_queue_size = 10, .task_queue_size = 10},
    };
    set_openthread_platform_config(&config);
#endif

    esp_err_t err = esp_matter::start(app_event_cb);
    ABORT_APP_ON_FAILURE(err == ESP_OK, ESP_LOGE(TAG, "Failed to start Matter, err:%d", err));

    if (xTaskCreate(heartbeat_task, "heartbeat", 3072, NULL, 2, NULL) != pdPASS) {
        ESP_LOGE(TAG, "could not start the heartbeat task");
    }

#if CONFIG_ENABLE_CHIP_SHELL
    esp_matter::console::diagnostics_register_commands();
    esp_matter::console::factoryreset_register_commands();
    esp_matter::console::attribute_register_commands();
    hbfan_config_register_console();
    esp_matter::console::init();
#endif
}
