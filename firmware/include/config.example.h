#pragma once

// Copy this file to config.h and fill it in. Git ignores config.h, so your Wi-Fi and
// MQTT passwords stay on your computer.

// Your 2.4 GHz network.
#define WIFI_SSID "your-network"
#define WIFI_PASSWORD "your-password"

// The bridge answers at http://ap2.local/ as well as its IP address.
#define HOSTNAME "ap2"

// Pair (bond) with the AP2 after connecting. The connection is kept if this fails.
#define USE_BONDING true

// How often to ask the AP2 for its state, which also picks up button presses.
#define POLL_MS 5000

// If the AP2 is out of reach, a request to turn the fan ON is dropped after this
// long, so it can't start hours later. A request to turn it off never expires.
#define ON_REQUEST_EXPIRES_MS (10UL * 60 * 1000)

// Home Assistant / MQTT. Leave MQTT_HOST empty to switch it off.
// The AP2 appears in Home Assistant by itself if the MQTT integration is set up.
#define MQTT_HOST ""
#define MQTT_PORT 1883
#define MQTT_USER ""
#define MQTT_PASSWORD ""
#define MQTT_TOPIC "ap2"

// Level used when something just says "on" without a speed.
#define DEFAULT_ON_LEVEL 2
