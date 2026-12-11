#include <Arduino.h>

int count = 0;

void setup() {
  Serial.begin(115200);
  delay(2000); // Give Serial Monitor time to connect

  pinMode(LED_BUILTIN, OUTPUT);

  // Turn on power to the built-in screen and its backlight
  pinMode(TFT_I2C_POWER, OUTPUT);
  digitalWrite(TFT_I2C_POWER, HIGH);
  delay(100);

  pinMode(TFT_BACKLITE, OUTPUT);
  digitalWrite(TFT_BACKLITE, HIGH);

  Serial.println("Board is alive!");
}

void loop() {
  count++;
  digitalWrite(LED_BUILTIN, HIGH);
  Serial.print("Alive! Count: ");
  Serial.println(count);
  delay(500);

  digitalWrite(LED_BUILTIN, LOW);
  delay(500);
}