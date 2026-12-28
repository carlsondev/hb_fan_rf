// CHIP project config for hb_fan_matter (CONFIG_CHIP_PROJECT_CONFIG in sdkconfig.defaults).
// Replaces the SDK's TEST_VENDOR / TEST_PRODUCT / TEST_VERSION strings in the Basic Information
// cluster, which Apple Home shows as Manufacturer, Model and hardware version.
//
// The Vendor ID and Product ID stay at the test values 0xFFF1 / 0x8000: the device attestation
// certificate (the SDK's example DAC) is issued for that VID/PID, and a real VID needs a CSA
// membership and certified DACs. Home will keep saying "Uncertified Accessory".
#pragma once

#include "sdkconfig.h"

#define CHIP_DEVICE_CONFIG_DEVICE_VENDOR_NAME "carlsondev"
#define CHIP_DEVICE_CONFIG_DEVICE_PRODUCT_NAME "Harbor Breeze RF Bridge"
#if defined(CONFIG_HB_BOARD_FAN_BRIDGE_V1)
#define CHIP_DEVICE_CONFIG_DEFAULT_DEVICE_HARDWARE_VERSION_STRING "Fan Bridge v1.0"
#else
#define CHIP_DEVICE_CONFIG_DEFAULT_DEVICE_HARDWARE_VERSION_STRING "Perfboard v1"
#endif
