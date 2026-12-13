
#include "HX711.h" // library for hx711 module

const int LC2_DT_pin = 4; // required pins
const int LC2_SCK_pin = 5;

const float LC2_CALIBRATION_FACTOR = 700.44; // calibration factor defined

HX711 scale2;

void loadCell_2_Setup() { // function to set scale 2 
  scale2.begin(LC2_DT_pin, LC2_SCK_pin);

  while (!scale2.is_ready()) {
    delay(100);
  }

  scale2.set_scale(LC2_CALIBRATION_FACTOR);
  delay(2000);
  scale2.read_average(10);
  scale2.tare(20);// Keep the platform empty during tare
  Serial.println("Load Cell 2 Ready!");
}

bool loadCell_2_Read(float &weight){ // stores weight as float
  if (!scale2.is_ready()){
    return false;
  }
  weight = scale2.get_units(2); // gets avg of 2 units
  return true;
}
