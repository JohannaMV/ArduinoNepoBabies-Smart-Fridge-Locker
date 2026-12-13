#pragma once
#define WIFI_SSID      "IOT"
#define WIFI_PASS      "R0bot1c$IOT@MDX"

// ThingSpeak > Devices > MQTT (one device, authorised for all four channels)
#define MQTT_CLIENT_ID "LAwRNCYvAzsZDRkmNCsWBQg"
#define MQTT_USER      "LAwRNCYvAzsZDRkmNCsWBQg"
#define MQTT_PASS      "QL8Jp1GTxJ3tz2Ak4VizXMXG"

// Channel IDs
#define CH_SENSORS "3585377"   // A: weights, temperature, humidity, reeds, servos
#define CH_EVENTS  "3613945"   // B: food removed events
#define CH_ACCESS  "3613949"   // C: login attempts
#define CH_REPLY   "3613951"   // D: replies from Streamlit
