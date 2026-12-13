// Serial link to the servo Arduino (Uno 2)
// Uno 2 pin 2 (RX) <- ESP32 GPIO17 (TX)
// Uno 2 pin 3 (TX) -> ESP32 GPIO16 (RX), through a divider (1k in series, 2k to GND)
#define SERVO_RX_PIN 16
#define SERVO_TX_PIN 17

HardwareSerial ServoSerial(1);

static int servoMask = 0;      // bit 0 = servo 1 open, bit 1 = servo 2 open, ...
static char servoBuf[24];
static int servoLen = 0;

void servoSetup() {
  ServoSerial.begin(9600, SERIAL_8N1, SERVO_RX_PIN, SERVO_TX_PIN);
}

void servoOpen(int n)  { ServoSerial.print("O,"); ServoSerial.println(n); }
void servoClose(int n) { ServoSerial.print("C,"); ServoSerial.println(n); }

int servoMaskValue() { return servoMask; }

// Reads "D,<n>,OPEN" / "D,<n>,CLOSED" status lines from Uno 2
void servoUpdate() {
  while (ServoSerial.available()) {
    char c = ServoSerial.read();
    if (c == '\n') {
      servoBuf[servoLen] = 0;
      servoLen = 0;
      int n;
      char word[8];
      if (sscanf(servoBuf, "D,%d,%7s", &n, word) == 2 && n >= 1 && n <= 4) {
        if (strcmp(word, "OPEN") == 0) servoMask |= (1 << (n - 1));
        else                           servoMask &= ~(1 << (n - 1));
      }
    } else if (c != '\r' && servoLen < (int)sizeof(servoBuf) - 1) {
      servoBuf[servoLen++] = c;
    }
  }
}
