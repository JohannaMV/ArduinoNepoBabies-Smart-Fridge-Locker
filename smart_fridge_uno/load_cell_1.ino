
#include "HX711.h" // library for load cell amplifier

const int LC1_DT_pin = 3; // pins for load cell 1
const int LC1_SCK_pin = 2;

const float LC1_CALIBRATION_FACTOR = 686.21; // calibration factor for load cell 1

HX711 scale1; // creating HX711 object

void loadCell_1_Setup() { // function to set scale
  scale1.begin(LC1_DT_pin, LC1_SCK_pin);

  while (!scale1.is_ready()) {
    delay(100);
  }

  scale1.set_scale(LC1_CALIBRATION_FACTOR);
  delay(2000);
  scale1.read_average(10);
  scale1.tare(20);  // Keep the platform empty during tare
  Serial.println("Load Cell 1 Ready!");
}

bool loadCell_1_Read(float &weight){ // stores weight as float
  if (!scale1.is_ready()){
    return false;
  }
  weight = scale1.get_units(2); // gets avg of 2 units
  return true;
}
