#include <Servo.h>
#include <SoftwareSerial.h>

// Link to the ESP32: Uno pin 2 = RX, pin 3 = TX
SoftwareSerial espSerial(2, 3);

// Servo 1 = main door, servo 2 = compartment 1, servo 3 = compartment 2
const int NUM = 3;
const int SERVO_PINS[NUM] = {4, 5, 6};

// Angles per servo (0 to 180). Tune these with the test command (see below).
const int ANGLE_CLOSED[NUM] = {0,   0,   0};     // locked
const int ANGLE_OPEN[NUM]   = {150, 150, 150};   // unlocked

const unsigned long MOVE_MS = 900;               // time a servo needs to reach its angle
const unsigned long OPEN_TIMEOUT_MS = 35000;     // failsafe: relock if the ESP32 never sends "C"

// true  = the servo keeps pushing while the latch is open (use this if the latch springs back)
// false = the servo is released after it moves (less heat and current)
const bool HOLD_WHILE_OPEN = true;

Servo servos[NUM];
bool isOpen[NUM] = {false, false, false};
unsigned long openedAt[NUM] = {0, 0, 0};
byte pending[NUM] = {0, 0, 0};                   // 0 = nothing, 1 = open, 2 = close, 3 = test angle
int testAngle[NUM] = {0, 0, 0};
int busy = -1;                                   // servo that is moving now (-1 = none)
unsigned long movedAt = 0;

char buf[20];
int len = 0;

// Tell the ESP32 what a servo is doing: "D,<n>,OPEN" or "D,<n>,CLOSED"
void sendStatus(int n, bool open) {
  espSerial.print("D,");
  espSerial.print(n);
  espSerial.println(open ? ",OPEN" : ",CLOSED");
}

// Start moving one servo. Only one servo moves at a time, to keep the current low.
void startMove(int i, int angle, bool open) {
  servos[i].attach(SERVO_PINS[i]);
  servos[i].write(angle);
  busy = i;
  movedAt = millis();
  isOpen[i] = open;
  if (open) openedAt[i] = millis();
  sendStatus(i + 1, open);
}


void handleLine(char *line) {
  int n, angle;
  if (sscanf(line, "O,%d", &n) == 1 && n >= 1 && n <= NUM) pending[n - 1] = 1;
  else if (sscanf(line, "C,%d", &n) == 1 && n >= 1 && n <= NUM) pending[n - 1] = 2;
  else if (sscanf(line, "A,%d,%d", &n, &angle) == 2 && n >= 1 && n <= NUM) {
    if (angle < 0) angle = 0;
    if (angle > 180) angle = 180;
    testAngle[n - 1] = angle;
    pending[n - 1] = 3;
  }
}

// Collects characters until a newline
void feed(char c) {
  if (c == '\n') {
    buf[len] = 0;
    len = 0;
    handleLine(buf);
  } else if (c != '\r' && len < (int)sizeof(buf) - 1) {
    buf[len++] = c;
  }
}

void setup() {
  Serial.begin(9600);        // USB: lets you test by typing commands in the Serial Monitor
  espSerial.begin(9600);

  for (int i = 0; i < NUM; i++) pending[i] = 2;   // everything starts locked, one servo at a time
}

void loop() {
  while (espSerial.available()) feed(espSerial.read());
  while (Serial.available())    feed(Serial.read());

  // Finish the current move. Release the servo unless it has to hold the latch open.
  if (busy >= 0 && millis() - movedAt >= MOVE_MS) {
    if (!(HOLD_WHILE_OPEN && isOpen[busy])) servos[busy].detach();
    busy = -1;
  }

  // Failsafe: relock anything left open too long
  for (int i = 0; i < NUM; i++) {
    if (isOpen[i] && pending[i] == 0 && millis() - openedAt[i] >= OPEN_TIMEOUT_MS) pending[i] = 2;
  }

  // Start the next queued move when no servo is moving
  if (busy < 0) {
    for (int i = 0; i < NUM; i++) {
      if (pending[i] == 0) continue;
      if (pending[i] == 1)      startMove(i, ANGLE_OPEN[i], true);
      else if (pending[i] == 2) startMove(i, ANGLE_CLOSED[i], false);
      else                      startMove(i, testAngle[i], true);   
      pending[i] = 0;
      break;
    }
  }
}
