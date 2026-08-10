void setup() {
  // Initialize serial communication at 115200 baud
  Serial.begin(115200);
  
  // Wait a moment for the USB serial port to fully connect
  delay(2000); 

  Serial.println("=====================================");
  Serial.println("Waveshare ESP32-C6-Touch Initialized!");
  Serial.println("=====================================");
}

void loop() {
  Serial.println("Hello from the ESP32-C6! System is running normally...");
  delay(1000); // Wait for 1 second
}
