// Smart fridge ESP32 controller
// Flow:
//   1. RFID card tap  -> unlocks the MAIN door (door 1).
//   2. Inside, a shared keypad: each locker has its own PIN.
//        PIN 1 -> unlocks locker 1 (door 2)
//        PIN 2 -> unlocks locker 2 (door 3)

#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <I2CKeyPad.h>

// functions that live in the other tabs (cloud.ino, servo.ino)
void cloudSetup();
void cloudUpdate();
void cloudSetLatest(float w1, float w2, float t, float h);
void cloudQueueEvent(int shelf, float grams, int authorised);
void cloudSendAccess(int user, int result, int reason, int compartment);
void servoSetup();
void servoUpdate();
void servoOpen(int n);
void servoClose(int n);
int  servoMaskValue();

// -------------------- PIN DEFINITIONS --------------------
#define SS_PIN       5
#define RST_PIN      14
#define LCD_ADDR     0x27

#define K1_SDA       26
#define K1_SCL       27

// Reed switches wired between the pin and GND (internal pull-up). HIGH = open.
#define REED_MAIN    32   // Door 1: main fridge door
#define REED_BOX1    25   // Door 2: locker 1
#define REED_BOX2    33   // Door 3: locker 2


// UART to the Arduino Uno
#define UNO_RX_PIN   13
#define UNO_TX_PIN   15

String hashUid(const String &uid);
String hashPin(const String &pin);
bool sameHash(const String &computed, const char *stored);

// -------------------- AUTHENTICATION SETTINGS --------------------
const char LOCKER1_PIN_HASH[] = "69de20085fecd3d6f08caa864c2b07c9892d1e901a62c0aa13a581626b259fcd";
const char LOCKER2_PIN_HASH[] = "1471d28b5aab53e70dde2f0b479214bfcc8f6c3339ad8b55800f7ee38ef7297b";
const char UID1_HASH[] = "00b99262db93fd9e1b49e1e6e9a8f3e49fea1e6aeeb1b244a67e9baa3a2310a5";
const char UID2_HASH[] = "050ff741e00011d5dd139f138d67bd5d46eff0178144a5ca0a70e76175c0b99f";

const byte PIN_LENGTH = 4;
const byte MAX_FAILED_ATTEMPTS = 3;
const unsigned long LOCKOUT_DURATION = 30000UL;  // 30 s lockout after 3 failures
const unsigned long ACCESS_TIMEOUT   = 120000UL;  // relock if a door is not opened in time
const unsigned long DENIED_MESSAGE_MS = 2000UL;

// -------------------- OBJECTS --------------------
MFRC522 mfrc522(SS_PIN, RST_PIN);
LiquidCrystal_I2C lcd(LCD_ADDR, 20, 4);
I2CKeyPad *kp1 = nullptr;
HardwareSerial UnoSerial(2);

char keymap[19] = "123A456B789C*0#DNF";

// -------------------- DOORS --------------------
// Index: 0 = main door, 1 = locker 1, 2 = locker 2
const uint8_t doorPins[3] = {REED_MAIN, REED_BOX1, REED_BOX2};
const char *doorNames[3] = {"Door 1 (main)", "Door 2 (locker 1)", "Door 3 (locker 2)"};

const unsigned long DOOR_DEBOUNCE_MS = 50;
int doorState[3] = {LOW, LOW, LOW};        // HIGH = open, LOW = closed
int doorRaw[3] = {LOW, LOW, LOW};
unsigned long doorChangedAt[3] = {0, 0, 0};
int lastDoorState[3] = {-1, -1, -1};

bool unlocked[3] = {false, false, false};
bool openedDuringUnlock[3] = {false, false, false};
unsigned long unlockedAt[3] = {0, 0, 0};

unsigned long doorOpenSince = 0;
unsigned long lastDoorAlarm = 0;
bool doorOpenAlarmStarted = false;

// -------------------- KEYPAD / LOCKOUT --------------------
String enteredPIN = "";
byte failedAttempts = 0;
bool lockoutActive = false;
unsigned long lockoutStart = 0;
char previousKey = 'N';

int sessionUser = 0;             // user (1 or 2) whose card opened the main door
unsigned long lastGrantMs = 0;   // when the card was last accepted

bool deniedShowing = false;
unsigned long deniedAt = 0;

// -------------------- FAN / UNO DATA --------------------
const float FAN_ON_TEMPERATURE = 8.0;          // fan on above 8 C
bool fanOn = false;
bool hasUnoTemperature = false;
unsigned long lastUnoTemperatureUpdate = 0;
const unsigned long SENSOR_TIMEOUT = 15000UL;  // Uno sends data every ~5 s

float unoWeight1 = 0.0;
float unoWeight2 = 0.0;
float unoTemperature = 0.0;
float unoHumidity = 0.0;

char unoBuffer[64];
byte unoBufferLength = 0;

// -------------------- DOOR STATE --------------------
void updateDoorStates() {
  for (int i = 0; i < 3; i++) {
    int raw = digitalRead(doorPins[i]);
    if (raw != doorRaw[i]) {
      doorRaw[i] = raw;
      doorChangedAt[i] = millis();
    } else if (raw != doorState[i] && millis() - doorChangedAt[i] >= DOOR_DEBOUNCE_MS) {
      doorState[i] = raw;
    }
  }
}

bool anyDoorOpen() {
  return doorState[0] == HIGH || doorState[1] == HIGH || doorState[2] == HIGH;
}

// -------------------- LCD HELPERS --------------------
void showDoors() {
  lcd.setCursor(0, 0);
  lcd.print("D1:");
  lcd.print(doorState[0] == HIGH ? "O " : "C ");
  lcd.print("D2:");
  lcd.print(doorState[1] == HIGH ? "O " : "C ");
  lcd.print("D3:");
  lcd.print(doorState[2] == HIGH ? "O " : "C ");
  lcd.print("     "); 
}

void showPIN() {
  lcd.setCursor(0, 2);
  lcd.print("PIN:                ");
  lcd.setCursor(5, 2);
  for (unsigned int i = 0; i < enteredPIN.length(); i++) lcd.print('*');
}

void showMessage(const char *message) {
  lcd.setCursor(0, 3);
  lcd.print("                    ");
  lcd.setCursor(0, 3);
  lcd.print(message);
}

// -------------------- SCROLLING IDLE MESSAGE --------------------
const char SCROLL_TEXT[] = "Scan card to open the main door   ";  // trailing spaces = gap before it repeats
const unsigned long SCROLL_MS = 350;   // lower = faster
byte scrollPos = 0;
unsigned long lastScrollAt = 0;

void drawScrollLine() {
  const byte n = strlen(SCROLL_TEXT);
  lcd.setCursor(0, 1);
  for (byte i = 0; i < 20; i++) {
    lcd.print(SCROLL_TEXT[(scrollPos + i) % n]);
  }
}

void updateScroll() {
  // only scroll while waiting for a card
  if (unlocked[0] || lockoutActive || deniedShowing) return;
  if (millis() - lastScrollAt < SCROLL_MS) return;
  lastScrollAt = millis();
  drawScrollLine();
  scrollPos = (scrollPos + 1) % strlen(SCROLL_TEXT);
}
// Redraws the whole screen for the current state
void refreshScreen() {
  deniedShowing = false;
  lcd.clear();
  showDoors();

  if (lockoutActive) {
    lcd.setCursor(0, 1);
    lcd.print("SECURITY LOCKOUT");
    lcd.setCursor(0, 2);
    lcd.print("Wait 30 seconds");
  } else if (unlocked[0]) {
    lcd.setCursor(0, 1);
    lcd.print("Main door unlocked");
    showPIN();
    lcd.setCursor(0, 3);
    lcd.print("#=Enter  *=Clear");
  } else {
    scrollPos = 0;
    lastScrollAt = millis();
    drawScrollLine();
    lcd.setCursor(0, 2);
    lcd.print("Tap card on reader");
  }
}  

// -------------------- UNO COMMUNICATION --------------------
// Alarm numbers understood by the Uno:
//   1  = wrong card / wrong PIN        (red LED blinks)
//   2  = owner said "somebody else"    (red LED blinks + buzzer)
//   4  = door forced / left open 30 s  (red LED blinks)
//   8  = door open for 5 minutes       (red LED blinks + buzzer beeps)
//   16 = lockout after 3 failures      (red LED blinks + buzzer)
//   32 = access granted                (green LED)
unsigned long alarmUntil[6] = {0, 0, 0, 0, 0, 0};
const unsigned long ALARM_MS[6] = {10000UL, 30000UL, 10000UL, 6000UL, LOCKOUT_DURATION, 5000UL};

void sendAlarm(int alarmNumber) {
  for (int i = 0; i < 6; i++) {
    if (alarmNumber & (1 << i)) alarmUntil[i] = millis() + ALARM_MS[i];
  }
}

void clearAlarms() {
  for (int i = 0; i < 6; i++) alarmUntil[i] = 0;
}

void updateAlarmOutput() {
  static unsigned long lastSent = 0;
  static int lastMask = -1;
  if (millis() - lastSent < 1000UL) return;
  lastSent = millis();

  int mask = 0;
  for (int i = 0; i < 6; i++) {
    if (alarmUntil[i] != 0 && millis() < alarmUntil[i]) mask |= (1 << i);
  }

  UnoSerial.print("A,");
  UnoSerial.println(mask);

  if (mask != lastMask) {
    lastMask = mask;
    Serial.print("Alarm number sent to Uno: ");
    Serial.println(mask);
  }
}

// true while a user is logged in, and for 60 s afterwards
bool sessionRecent() {
  return unlocked[0] || (lastGrantMs != 0 && millis() - lastGrantMs < 60000UL);
}

void processUnoLine(char *line) {
  float w1, w2, temperature, humidity;
  int shelf;
  float grams;

  if (sscanf(line, "W,%f,%f,%f,%f", &w1, &w2, &temperature, &humidity) == 4) {
    unoWeight1 = w1;
    unoWeight2 = w2;
    unoTemperature = temperature;
    unoHumidity = humidity;
    hasUnoTemperature = true;
    lastUnoTemperatureUpdate = millis();

    Serial.print("Uno readings | W1: "); Serial.print(unoWeight1, 1);
    Serial.print(" g | W2: "); Serial.print(unoWeight2, 1);
    Serial.print(" g | Temp: "); Serial.print(unoTemperature, 1);
    Serial.print(" C | Humidity: "); Serial.print(unoHumidity, 1);
    Serial.println(" %");

    cloudSetLatest(unoWeight1, unoWeight2, unoTemperature, unoHumidity);   
  }
  else if (sscanf(line, "E,%d,%f", &shelf, &grams) == 2) {
    Serial.print("Food removed from shelf ");
    Serial.print(shelf);
    Serial.print(": ");
    Serial.print(grams, 1);
    Serial.println(" g");

    cloudQueueEvent(shelf, grams, sessionRecent() ? 1 : 0);   
  }
}

void updateUnoSerial() {
  while (UnoSerial.available()) {
    char c = (char)UnoSerial.read();

    if (c == '\n') {
      unoBuffer[unoBufferLength] = '\0';
      if (unoBufferLength > 0) processUnoLine(unoBuffer);
      unoBufferLength = 0;
    }
    else if (c != '\r' && unoBufferLength < sizeof(unoBuffer) - 1) {
      unoBuffer[unoBufferLength++] = c;
    }
    else if (unoBufferLength >= sizeof(unoBuffer) - 1) {
      unoBufferLength = 0;  // discard an overlong line
    }
  }
}

// -------------------- LOCK CONTROL --------------------
// These only track the logical lock state. If you add a solenoid or relay
// for a door, switch it on in unlockDoor() and off in lockDoor().
void unlockDoor(int d) {
  unlocked[d] = true;
  openedDuringUnlock[d] = false;
  unlockedAt[d] = millis();
  servoOpen(d + 1);   // servo 1 = main door, 2 = locker 1, 3 = locker 2
}

void lockDoor(int d) {
  unlocked[d] = false;
  openedDuringUnlock[d] = false;
  servoClose(d + 1);  
}

// -------------------- AUTHENTICATION --------------------
void registerFailedAttempt(const char *method) {
  enteredPIN = "";
  failedAttempts++;

  Serial.print("Access denied (");
  Serial.print(method);
  Serial.print("). Failed attempts: ");
  Serial.println(failedAttempts);

  sendAlarm(1);  // [CHANGED] was 2: red LED blinks on the Uno (no buzzer)

  // log the failed attempt to ThingSpeak (channel C)
  int who = (strcmp(method, "PIN") == 0) ? sessionUser : 0;   // unknown card = user 0
  int reason = (strcmp(method, "PIN") == 0) ? 2 : 1;          // 1 = unknown card, 2 = wrong PIN
  cloudSendAccess(who, 0, reason, 0);

  if (failedAttempts >= MAX_FAILED_ATTEMPTS) {
    lockoutActive = true;
    lockoutStart = millis();
    failedAttempts = 0;
    Serial.println("SECURITY LOCKOUT: too many failed attempts");
    refreshScreen();
    sendAlarm(16);
    cloudSendAccess(who, 0, 3, 0);   // 3 = locked out
  } else {
    lcd.setCursor(0, 1);
    lcd.print("Access Denied!      ");
    if (unlocked[0]) {
      showPIN();
    } else {
      lcd.setCursor(0, 2);
      lcd.print("                    ");
    }
    showMessage("Try again...");
    deniedShowing = true;
    deniedAt = millis();
  }
}

// Stage 1: a valid card unlocks the main door
void grantMainAccess(const char *userName) {
  failedAttempts = 0;
  enteredPIN = "";
  unlockDoor(0);
  lastGrantMs = millis();                 
  cloudSendAccess(sessionUser, 1, 0, 0);   // card login (channel C)

  Serial.print("MAIN DOOR UNLOCKED by card: ");
  Serial.println(userName);

  refreshScreen();
  showMessage("Open door, enter PIN");
  sendAlarm(32);  // green LED on the Uno
}

// Stage 2: a valid PIN unlocks that locker
void checkPIN() {
  if (enteredPIN.length() != PIN_LENGTH) {
    showMessage("PIN must be 4 digits");
    enteredPIN = "";
    showPIN();
    return;
  }

  int locker = 0;
  String pinHash = hashPin(enteredPIN);
  if (sameHash(pinHash, LOCKER1_PIN_HASH)) locker = 1;
  else if (sameHash(pinHash, LOCKER2_PIN_HASH)) locker = 2;

  if (locker == 0) {
    registerFailedAttempt("PIN");
    return;
  }

  failedAttempts = 0;
  enteredPIN = "";
  unlockDoor(locker);
  cloudSendAccess(sessionUser, 1, 0, locker);   // which locker was opened

  Serial.print("LOCKER ");
  Serial.print(locker);
  Serial.println(" UNLOCKED by PIN");

  showPIN();
  char msg[21];
  snprintf(msg, sizeof(msg), "Open locker %d door", locker);
  showMessage(msg);
  sendAlarm(32);
}

void updateKeypad() {
  // The keypad is inside the fridge, so it only works once the main door is unlocked.
  if (kp1 == nullptr || !unlocked[0] || lockoutActive) return;

  char key = kp1->getChar();

  if (key == 'N' || key == 'F') {
    previousKey = 'N';
    return;
  }
  if (key == previousKey) return;  // wait for the key to be released
  previousKey = key;

  if (key >= '0' && key <= '9') {
    Serial.println("Keypad: digit pressed");
  } else {
    Serial.print("Keypad key: ");
    Serial.println(key);
  }

  if (key == '*') {
    enteredPIN = "";
    showPIN();
    showMessage("PIN cleared");
  }
  else if (key == '#') {
    checkPIN();
  }
  else if (key >= '0' && key <= '9') {
    if (enteredPIN.length() < PIN_LENGTH) {
      enteredPIN += key;
      showPIN();
    }
  }
}

void checkRFID() {
  if (lockoutActive || unlocked[0]) return;

  if (!mfrc522.PICC_IsNewCardPresent()) return;
  if (!mfrc522.PICC_ReadCardSerial()) return;

  String uid = "";
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    if (mfrc522.uid.uidByte[i] < 0x10) uid += "0";
    uid += String(mfrc522.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();

String uidHash = hashUid(uid);
Serial.println("Card scanned (hash " + uidHash.substring(0, 8) + "...)");

if (sameHash(uidHash, UID1_HASH)) {
  sessionUser = 1;
  grantMainAccess("User 1");
}
else if (sameHash(uidHash, UID2_HASH)) {
  sessionUser = 2;
  grantMainAccess("User 2");
}
else {
    registerFailedAttempt("card");
  }

  mfrc522.PICC_HaltA();
  mfrc522.PCD_StopCrypto1();
}

void updateLockout() {
  if (lockoutActive && millis() - lockoutStart >= LOCKOUT_DURATION) {
    lockoutActive = false;
    enteredPIN = "";
    Serial.println("Security lockout ended. Authentication enabled.");
    refreshScreen();
  }
}

void updateDeniedMessage() {
  if (deniedShowing && millis() - deniedAt >= DENIED_MESSAGE_MS) {
    refreshScreen();  // also clears deniedShowing
  }
}

// -------------------- DOOR MONITORING --------------------
void checkDoors() {
  bool changed = false;

  for (int d = 0; d < 3; d++) {
    int s = doorState[d];
    if (s == lastDoorState[d]) continue;
    changed = true;

    Serial.print(doorNames[d]);
    Serial.println(s == HIGH ? " OPEN" : " CLOSED");

    // A door opening while it is locked is a forced entry.
    if (s == HIGH && lastDoorState[d] != HIGH && !unlocked[d]) {
      Serial.print("ALARM: ");
      Serial.print(doorNames[d]);
      Serial.println(" FORCED OPEN");
      sendAlarm(4);
    }

    lastDoorState[d] = s;
  }

  if (changed) showDoors();
}

// Relock each door once it has been opened and closed again, or if it was never opened in time
void updateDoorSessions() {
  bool changed = false;

  for (int d = 0; d < 3; d++) {
    if (!unlocked[d]) continue;

    if (doorState[d] == HIGH) openedDuringUnlock[d] = true;

    bool closedAfterUse = openedDuringUnlock[d] && doorState[d] == LOW;
    bool expired = !openedDuringUnlock[d] && millis() - unlockedAt[d] >= ACCESS_TIMEOUT;

    if (closedAfterUse || expired) {
      Serial.print(doorNames[d]);
      Serial.println(closedAfterUse ? " closed. Locked again." : " not opened in time. Locked again.");
      lockDoor(d);

      if (d == 0) {
        // Main door finished: end the session. Lockers that were never opened lock again.
        for (int i = 1; i < 3; i++) {
          if (unlocked[i] && !openedDuringUnlock[i]) lockDoor(i);
        }
        enteredPIN = "";
        mfrc522.PCD_Init(); 
      }
      changed = true;
    }
  }

  if (changed) refreshScreen();
}

const unsigned long DOOR_WARN_MS = 30000UL;   
bool doorWarnSent = false;                  

void updateDoorOpenAlarm() {
  if (anyDoorOpen()) {
    if (doorOpenSince == 0) {
      doorOpenSince = millis();
      doorOpenAlarmStarted = false;
    }

    // A door left open for 30 s: red LED blinks until it is closed.
    if (millis() - doorOpenSince >= DOOR_WARN_MS) {
      sendAlarm(4);
      doorWarnSent = true;
    }

    // Alarm if any door stays open for more than five minutes.
    if (millis() - doorOpenSince >= 300000UL) {
      if (!doorOpenAlarmStarted || millis() - lastDoorAlarm >= 4000UL) {
        sendAlarm(8);
        lastDoorAlarm = millis();
        doorOpenAlarmStarted = true;
      }
    }
  } else {
    doorOpenSince = 0;
    doorOpenAlarmStarted = false;
    if (doorWarnSent) {            // everything closed: stop the door alarms
      alarmUntil[2] = 0;
      alarmUntil[3] = 0;
      doorWarnSent = false;
    }
  }
}


// -------------------- KEYPAD SETUP --------------------
void setupKeypad(I2CKeyPad *&kp, int sda, int scl, uint8_t number) {
  Wire1.begin(sda, scl);
  uint8_t address = 0;

  for (uint8_t addr = 0x20; addr <= 0x3F; addr++) {
    if (addr > 0x27 && addr < 0x38) continue;
    Wire1.beginTransmission(addr);
    if (Wire1.endTransmission() == 0) {
      address = addr;
      break;
    }
  }

  if (address == 0) {
    Serial.print("Keypad ");
    Serial.print(number);
    Serial.println(" not found. Check wiring, power and soldering.");
    return;
  }

  Serial.print("Keypad ");
  Serial.print(number);
  Serial.print(" found at 0x");
  Serial.println(address, HEX);

  kp = new I2CKeyPad(address, &Wire1);
  if (kp->begin()) {
    kp->loadKeyMap(keymap);
  } else {
    Serial.print("Keypad ");
    Serial.print(number);
    Serial.println(" begin failed.");
    delete kp;
    kp = nullptr;
  }
}

// -------------------- SETUP --------------------
void setup() {
  Serial.begin(115200);
  delay(1000);

  UnoSerial.begin(9600, SERIAL_8N1, UNO_RX_PIN, UNO_TX_PIN);
  servoSetup();  

  Wire.begin(22, 21);  // LCD: SDA = 22, SCL = 21

  SPI.begin();
  mfrc522.PCD_Init();
  mfrc522.PCD_DumpVersionToSerial();  // shows whether the RC522 is responding

  pinMode(REED_MAIN, INPUT_PULLUP);
  pinMode(REED_BOX1, INPUT_PULLUP);
  pinMode(REED_BOX2, INPUT_PULLUP);


  lcd.init();
  lcd.backlight();

  setupKeypad(kp1, K1_SDA, K1_SCL, 1);

  // Read the starting door states so a door that is already open at boot
  // is not reported as a forced entry.
  for (int i = 0; i < 3; i++) {
    doorRaw[i] = digitalRead(doorPins[i]);
    doorState[i] = doorRaw[i];
    lastDoorState[i] = doorState[i];
  }

  refreshScreen();

  cloudSetup();   // starts Wi-Fi in the background; the lock works without it

  Serial.println("Smart Fridge ESP32 ready.");
  Serial.println("Card opens the main door; locker PINs open the lockers.");
}

// -------------------- MAIN LOOP --------------------
void loop() {
  updateUnoSerial();

  updateDoorStates();
  checkDoors();
  updateDoorSessions();
  updateDoorOpenAlarm();

  updateLockout();
  updateDeniedMessage();
  updateScroll();
  updateKeypad();
  checkRFID();

  servoUpdate();        
  cloudUpdate();        
  updateAlarmOutput();  

  delay(10);
}
