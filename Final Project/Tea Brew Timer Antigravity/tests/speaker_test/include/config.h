#pragma once

#include <Arduino.h>

// Safe free GPIO on Adafruit ESP32-S3 Reverse TFT Feather (Pin D5)
constexpr int SPEAKER_PIN = 5;

// Onboard D2 button on Adafruit ESP32-S3 Reverse TFT Feather
// NOTE: D2 is Active-HIGH and uses INPUT_PULLDOWN (LOW = released, HIGH = pressed)
constexpr int MELODY_BTN_PIN = 2;
constexpr uint32_t BTN_DEBOUNCE_MS = 40;

// Alert beep mode settings
constexpr uint32_t TONE_FREQ_HZ = 2000;
constexpr uint8_t VOL_LOW_DUTY  = 10;
constexpr uint8_t VOL_MED_DUTY  = 40;
constexpr uint8_t VOL_HIGH_DUTY = 128; // 50% duty = max square-wave loudness

// Default PWM duty for melodies (128 = 50% duty = brightest/loudest tone)
constexpr uint8_t MELODY_DUTY = 128;
