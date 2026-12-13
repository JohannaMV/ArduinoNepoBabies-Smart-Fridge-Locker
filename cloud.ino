#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include "secrets.h"

extern int doorState[3];   // from the main file: 0 = main door, 1 = locker 1, 2 = locker 2 (HIGH = open)
void sendAlarm(int alarmNumber);
void clearAlarms();

static WiFiClientSecure net;
static PubSubClient mqtt(net);
static Preferences prefs;

static const unsigned long SENSOR_EVERY_MS = 20000;   // channel A
static const unsigned long MIN_GAP_MS      = 16000;   // ThingSpeak free tier: 15 s per channel

// latest values from the Uno
static float lw1 = 0, lw2 = 0, lt = 0, lh = 0;

// Queues, so nothing is lost when entries come faster than ThingSpeak allows
struct AccessEntry { int user; int result; int reason; int comp; };
static AccessEntry accessQ[8];
static int aCount = 0;

struct EventEntry { int shelf; float grams; int authorised; };
static EventEntry eventQ[4];
static int eCount = 0;

static long eventId = 0;            // saved in flash, so it survives a reboot
static long lastHandledReply = 0;
static unsigned long lastSensorPub = 0, lastEventPub = 0, lastAccessPub = 0;
static unsigned long lastWifiTry = 0, lastMqttTry = 0;

void cloudSetLatest(float w1, float w2, float t, float h) {
  lw1 = w1; lw2 = w2; lt = t; lh = h;
}

// user: 1 or 2 (0 = unknown card). result: 1 = success, 0 = failed.
// reason: 0 = ok, 1 = unknown card, 2 = wrong PIN, 3 = locked out
// compartment: locker opened (1 or 2), 0 if none
void cloudSendAccess(int user, int result, int reason, int compartment) {
  if (aCount == 8) {                         // full: drop the oldest
    for (int i = 1; i < 8; i++) accessQ[i - 1] = accessQ[i];
    aCount--;
  }
  accessQ[aCount++] = {user, result, reason, compartment};
}

void cloudQueueEvent(int shelf, float grams, int authorised) {
  if (eCount == 4) {
    for (int i = 1; i < 4; i++) eventQ[i - 1] = eventQ[i];
    eCount--;
  }
  eventQ[eCount++] = {shelf, grams, authorised};
}

// Reply from Streamlit = eventId * 10 + answer (1 = me, 2 = somebody else, 3 = dismiss)
static void onMessage(char *topic, byte *payload, unsigned int length) {
  char s[16];
  if (length > 15) length = 15;
  memcpy(s, payload, length);
  s[length] = 0;
  long v = (long)atof(s);
  long id = v / 10;
  int ans = v % 10;

  if (id == eventId && id != lastHandledReply && id > 0) {
    lastHandledReply = id;
    if (ans == 1) Serial.println("Owner confirmed: it was them.");
    if (ans == 2) { Serial.println("Owner says: somebody else!"); sendAlarm(2); }
    if (ans == 3) { Serial.println("Alarm dismissed from the dashboard."); clearAlarms(); }
  }
}

void cloudSetup() {
  prefs.begin("fridge", false);
  eventId = prefs.getLong("eid", 0);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);        // does not wait: the lock works without Wi-Fi

  net.setInsecure();                       // encrypted, but doesn't verify the server
  mqtt.setServer("mqtt3.thingspeak.com", 8883);
  mqtt.setCallback(onMessage);
  mqtt.setBufferSize(512);
  mqtt.setSocketTimeout(3);
}

static bool publishTo(const char *channel, const char *payload) {
  char topic[48];
  snprintf(topic, sizeof(topic), "channels/%s/publish", channel);
  return mqtt.publish(topic, payload);
}

// Call every loop. Never waits for long.
void cloudUpdate() {
  unsigned long now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    if (now - lastWifiTry > 10000) { lastWifiTry = now; WiFi.reconnect(); }
    return;
  }
  if (!mqtt.connected()) {
    if (now - lastMqttTry > 15000 || lastMqttTry == 0) {   // a failed attempt pauses the loop for a moment
      lastMqttTry = now;
      if (mqtt.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASS)) {
        char topic[64];
        snprintf(topic, sizeof(topic), "channels/%s/subscribe/fields/field1", CH_REPLY);
        mqtt.subscribe(topic);
        Serial.println("MQTT connected");
      } else {
        Serial.println("MQTT connect failed (check secrets.h)");
      }
    }
    return;
  }
  mqtt.loop();

  char payload[200];

  // Channel A: sensors every 20 s
  if (lastSensorPub == 0 || now - lastSensorPub >= SENSOR_EVERY_MS) {
    snprintf(payload, sizeof(payload),
             "field1=%.1f&field2=%.1f&field3=%.1f&field4=%.0f&field5=%d&field6=%d&field7=%d&field8=%d",
             lw1, lw2, lt, lh,
             doorState[1] == HIGH ? 1 : 0,    // field5: locker 1 door
             doorState[2] == HIGH ? 1 : 0,    // field6: locker 2 door
             doorState[0] == HIGH ? 1 : 0,    // field7: main door
             servoMaskValue());               // field8: servos open (bit 0 = servo 1 ...)
    if (publishTo(CH_SENSORS, payload)) lastSensorPub = now;
  }

  // Channel B: one food event at a time
  if (eCount > 0 && (lastEventPub == 0 || now - lastEventPub >= MIN_GAP_MS)) {
    EventEntry e = eventQ[0];
    snprintf(payload, sizeof(payload), "field1=%ld&field2=%d&field3=%.1f&field4=%d",
             eventId + 1, e.shelf, e.grams, e.authorised);
    if (publishTo(CH_EVENTS, payload)) {
      eventId++;
      prefs.putLong("eid", eventId);
      for (int i = 1; i < eCount; i++) eventQ[i - 1] = eventQ[i];
      eCount--;
      lastEventPub = now;
    }
  }

  // Channel C: one login attempt at a time
  if (aCount > 0 && (lastAccessPub == 0 || now - lastAccessPub >= MIN_GAP_MS)) {
    AccessEntry a = accessQ[0];
    snprintf(payload, sizeof(payload), "field1=%d&field2=%d&field3=%d&field4=%d",
             a.user, a.result, a.reason, a.comp);
    if (publishTo(CH_ACCESS, payload)) {
      for (int i = 1; i < aCount; i++) accessQ[i - 1] = accessQ[i];
      aCount--;
      lastAccessPub = now;
    }
  }
}
