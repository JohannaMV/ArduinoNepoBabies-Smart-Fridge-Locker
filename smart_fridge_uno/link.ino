#include <SoftwareSerial.h>

static SoftwareSerial espSerial(10, 11);   // RX, TX
static char buf[32];
static int len = 0;

void alertSetRemote(int m);   // defined in Alert.ino

void link_setup() { espSerial.begin(9600); }

// "E,<shelf>,<grams>"  food was taken
void link_send_event(int shelf, float grams) {
  espSerial.print("E,");
  espSerial.print(shelf);
  espSerial.print(',');
  espSerial.println(grams, 1);
}

// "W,<w1>,<w2>,<temp>,<hum>"  regular sensor data
void link_send_data(float w1, float w2, float t, float h) {
  espSerial.print("W,");
  espSerial.print(w1, 1); espSerial.print(',');
  espSerial.print(w2, 1); espSerial.print(',');
  espSerial.print(t, 1);  espSerial.print(',');
  espSerial.println(h, 1);
}

// Reads "A,<number>" lines from the ESP32 and passes the number to Alert.ino
void link_update() {
  while (espSerial.available()) {
    char c = espSerial.read();
    if (c == '\n') {
      buf[len] = 0;
      len = 0;
      int m;
      if (sscanf(buf, "A,%d", &m) == 1) alertSetRemote(m);
    } else if (c != '\r' && len < (int)sizeof(buf) - 1) {
      buf[len++] = c;
    }
  }
}
