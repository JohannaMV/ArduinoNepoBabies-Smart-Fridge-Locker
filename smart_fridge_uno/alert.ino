#define RED_LED    8
#define GREEN_LED  6
#define BUZZER_PIN 9

static int mask = 0;               // alarm number from the ESP32
static unsigned long lastCmd = 0;  // when it last arrived
static bool tempBad = false;       // temperature too low or too high

void alert_setup() {
  pinMode(RED_LED, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
}

// Called by Link.ino when "A,<number>" arrives from the ESP32
void alertSetRemote(int m) {
  mask = m;
  lastCmd = millis();
}

// Called from the main file after each temperature reading
void alertSetTemp(bool bad) { tempBad = bad; }

// Call every loop()
void alert_update() {
  // Failsafe: no message for 5 s means the ESP32 is gone, so clear the alarms
  if (mask != 0 && millis() - lastCmd > 5000) mask = 0;

  unsigned long t = millis();
  bool blink = (t / 400) % 2;

  // Red: blinks for any event alarm (bits 1, 2, 4, 16), solid for a temperature problem
  bool eventAlarm = mask & (1 | 2 | 4 | 8 | 16);
  bool red = eventAlarm ? blink : tempBad;

  // Green: access granted (bit 32)
  bool green = mask & 32;

  // Buzzer: continuous for "somebody else" (2) or lockout (16),
  // beeping for door open over 5 minutes (8)
  bool buzzer = false;
  if (mask & (2 | 16)) buzzer = true;
  else if (mask & 8)   buzzer = (t % 1000) < 400;

  digitalWrite(RED_LED, red);
  digitalWrite(GREEN_LED, green);
  digitalWrite(BUZZER_PIN, buzzer);
}
