#pragma once

// Optional compile-time defaults.
// The firmware can also be configured through the setup portal.
//
// To use this file:
//   cp include/config.example.h include/config.h
// Then edit include/config.h.
// include/config.h is ignored by git.

#define DEFAULT_WIFI_SSID ""
#define DEFAULT_WIFI_PASSWORD ""

#define DEFAULT_MQTT_HOST ""
#define DEFAULT_MQTT_PORT 1883
#define DEFAULT_MQTT_USERNAME ""
#define DEFAULT_MQTT_PASSWORD ""

#define DEFAULT_HEATER_NAME "WilhelmHeater1"
#define DEFAULT_HEATER_ADDRESS ""
#define DEFAULT_HEATER_PASSWORD ""

#define DEFAULT_DEVICE_ID "wilhelm_terrasse1"
#define DEFAULT_DEVICE_NAME "Wilhelm Terrasse1"

#define DEFAULT_WEB_USERNAME "admin"
#define DEFAULT_WEB_PASSWORD "wilhelm123"
#define DEFAULT_SETUP_AP_PASSWORD "wilhelm123"

#define DEFAULT_KEEP_BLUETOOTH_WHEN_OFF true

// Security/recovery.
// GPIO0 is normally the BOOT button on many ESP32 dev boards.
#define SETUP_BUTTON_PIN 0
#define SETUP_BUTTON_HOLD_MS 3000

// Development helper. Set to true for one boot to erase saved settings.
// Remember to set it back to false and flash again afterwards.
#define RESET_CONFIG_ON_BOOT false
