// declaring function from load_cell_1
void loadCell_1_Setup();
bool loadCell_1_Read(float &weight);

// declaring function from load_cell_2
void loadCell_2_Setup();
bool loadCell_2_Read(float &weight);

// declaring function from temperature
void temp_setup();
bool temp_Read(float &temp,float &hum);

// declaring function from alert (buzzer, LED)
void alert_setup();
void alert_update();
void alertSetTemp(bool bad);

// declaring functions from link (arduino to esp32)
void link_setup();
void link_update();
void link_send_event(int shelf, float grams);
void link_send_data(float w1, float w2, float temp,float hum);

// Food removal triggers
const float removal_threshold = 20.0; // food kept or taken away
const float noise_readings = 5.0; // small changes are ignored
const int confirm_readings = 3; // 3 consecutive readings taken

struct Shelf { //  list of variables and their data types   
  const char *name;
  int number;
  float baseline;
  int dropCount;
  int riseCount;
  bool initialised;
};

Shelf shelf1 = {"Shelf 1", 1, 0, 0, 0, false}; // assigning the initial values for all the variables
Shelf shelf2 = {"Shelf 2", 2, 0, 0, 0, false};

// initialising  all the variables and millis functions
float last_weight1 = 0, last_weight2 = 0, last_T = 0, last_H = 0;
unsigned long last_temp = 0; //millis function syntax, stores the timestamp of last reading
unsigned long last_send = 0; // timestamp of last send data to esp32
unsigned long last_print = 0; // last print to the serial monitor (so that different sensor values don't collide)

// notify user when food is taken
void notifyUser(const Shelf &s, float removedGrams){
  Serial.print("Food taken from");
  Serial.println(s.name);
  link_send_event(s.number, removedGrams);
}

void checkShelf(Shelf &s, float weight){
  if (!s.initialised){  // first reading is seen as the baseline
    s.baseline = weight;
    s.initialised = true;
    return; 
  }
   
   float diff = weight - s.baseline;
   if (diff <= -removal_threshold) { // if the weight is dropped
    s.dropCount++;
    s.riseCount = 0;
    if(s.dropCount >= confirm_readings){
       notifyUser(s, -diff);
       s.baseline = weight;
       s.dropCount = 0;
    }     
  }
  else if(diff >= removal_threshold){
    s.riseCount++;
    s.dropCount = 0;
    if (s.riseCount >= confirm_readings) {
      Serial.println("Food added to");
      Serial.println(s.name);
      s.baseline = weight;
      s.riseCount = 0;
    }
  }
  else {
    s.dropCount = 0;
    s.riseCount = 0;
    if (fabs(diff) < noise_readings){ // fabs = absolute decimal value, removes negative numbers
      s.baseline = weight;
    }
  }
}
void setup(){ // runs once
  Serial.begin(38400);
  Serial.println("Smart Fridge initializing..");

  alert_setup();
  link_setup();
  loadCell_1_Setup(); // setup only ready after the load cells are ready
  loadCell_2_Setup();
  temp_setup();  // calling from temperature file

  Serial.println("Smart Fridge ready!");
}

void loop(){
  float w1, w2;
  if (loadCell_1_Read(w1)) {
    last_weight1 = w1;
    checkShelf(shelf1, w1);
  }
  if (loadCell_2_Read(w2)) {
    last_weight2 = w2;
    checkShelf(shelf2, w2);
  }
   
  if (millis() - last_temp >= 2000){ // check if 2s have passed (DHT11 can only read every 2s)
    last_temp = millis(); // reset the timestamp to new reading
    float temp, hum;
    if (temp_Read(temp, hum)) {
      last_T = temp;
      last_H = hum;
      alertSetTemp(temp > 8.0 || temp <2.0);
    }
    else{
      Serial.println("DHT11 not detected!");
    }
  }
  // Send the latest values to the ESP32 every 5 seconds
  if (millis() - last_send >= 5000) {
    last_send = millis();
    link_send_data(last_weight1, last_weight2, last_T, last_H);
  }  

  // Print to the Serial Monitor once per second (so it doesn't flood)
  if (millis() - last_print >= 1000) {
    last_print = millis();
    Serial.print("LC1: "); Serial.print(last_weight1, 1);
    Serial.print(" g | LC2: "); Serial.print(last_weight2, 1);
    Serial.print(" g | Temp: "); Serial.print(last_T, 1);
    Serial.print(" C | Hum: "); Serial.print(last_H, 0);
    Serial.println(" %");
  }

  link_update();    // listen for alarm numbers from the ESP32
  alert_update();   // drive the LEDs and buzzer
  delay(10);
}
