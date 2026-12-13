#include <DHT.h>

#define DHTPIN 7
#define DHTTYPE DHT11 // DHT11 library


DHT dht(DHTPIN, DHTTYPE);

void temp_setup() {
  dht.begin();
  Serial.println("Temp sensor ready!");
}

bool temp_Read(float &temp, float &hum) {

  temp = dht.readTemperature(); // commands from library
  hum = dht.readHumidity();

  if (isnan(temp) || isnan(hum)) { // incase sensor is not detected
    return false;
  }
  return true; // reading is valid
}
