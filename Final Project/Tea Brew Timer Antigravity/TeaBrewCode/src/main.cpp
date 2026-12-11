#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <math.h>
#include <esp_timer.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Adafruit_MAX1704X.h>

// =====================================================================
// PIN DEFINITIONS (Adafruit ESP32-S3 Reverse TFT Feather, PID 5691)
// =====================================================================

// External 1.69" 240x280 ST7789V3 Display (Rows 16j-20j + 21a)
#define EXT_TFT_RST   39  // 16j (TX)
#define EXT_TFT_DC    38  // 17j (RX)
#define EXT_TFT_CS    37  // 18j (MI - freed from hardware SPI MISO below)
#define EXT_TFT_MOSI  35  // 19j (MO)
#define EXT_TFT_SCK   36  // 20j (SCK)
#define EXT_TFT_BLK   11  // 21a (D11) - Display Backlight

// 5x Front Panel Pushbuttons (active LOW with INPUT_PULLUP)
#define BTN_UP        16  // 24j (A2)
#define BTN_DOWN      17  // 25j (A1)
#define BTN_START     18  // 26j (A0)
#define BTN_VOL       15  // 23j (A3)
#define BTN_VIB       14  // 22j (A4)

// Switches & Power Sense
// Master Toggle Switch is on hardware EN pin (physically cuts Feather power)
#define SW_HEATER      8  // 21j (A5)  - HIGH = Heater switch ON (10k pulldown)
#define SW_EXT_PWR    13  // 23a (D13) - ~2.44V with 4.87V buck, 0V unplugged

// Outputs & NTC Thermistor
#define SPEAKER_PIN    5  // 17b (D5)  - TCC P-840KP 8-Ohm speaker via 2N2222
#define TEMP_PIN       6  // 18a (D6)  - ZYLTECH 100k NTC divider (ADC1)
#define HEATER_PIN     9  // 19b (D9)  - TB6612FNG PWMA + PWMB (2x 12V 7W pads)
#define VIB_MOTOR_PIN 10  // 20a (D10) - SEM 8A26BB 3V motor via 2N2222

// =====================================================================
// HARDWARE TUNING CONSTANTS (Matched to Official BOM.txt)
// =====================================================================
#define DISPLAY_ROTATION  3            // Flipped 180 degrees

// ZYLTECH 100k-Ohm NTC Thermistor with 10k-Ohm pull-up resistor to 3.3V
const float NTC_SERIES_R  = 10000.0f;  // 10k resistor from 3.3V to D6
const float NTC_R0        = 100000.0f; // 100k thermistor at 25C
const float NTC_BETA      = 3950.0f;   // Standard Zyltech 100k NTC Beta
const float VCC_MV        = 3300.0f;

const float TARGET_TEMP_C     = 65.0f; // Heater shuts OFF at 65C
const float HEATER_HYST_C     = 1.0f;  // Heater turns back ON below 64C

const int MAX_SECONDS         = 600;     // 10 minutes max
const int DEFAULT_SECONDS     = 240;     // 4 minutes default
const unsigned long AUTO_OFF_MS      = 120000; // 2-minute inactivity screen sleep
const unsigned long AUTO_OFF_BEEP_MS = 2000;   // 2-second beep when auto power-off triggers
const unsigned long HOLD_RESET_MS    = 800;    // Hold START 0.8s while brewing to reset
const unsigned long CHEAT_TIMEOUT_MS = 2500;   // Max time allowed between cheat-code steps

// Button debounce timing (fast press detect, strict release filter)
const unsigned long BTN_PRESS_DEBOUNCE_MS   = 25;
const unsigned long BTN_RELEASE_DEBOUNCE_MS = 50;

// Speaker: Channel 0 (Timer 0), 31.25 kHz carrier gated at ~2.8 kHz
#define SPEAKER_LEDC_CH        0
#define SPEAKER_CARRIER_HZ     31250
#define SPEAKER_HALF_PERIOD_US 179     // 1,000,000 / (2 * 2793 Hz)

// Vibration motor: Channel 2 (Timer 1 - separate from speaker!), 500 Hz 8-bit
#define VIB_LEDC_CH            2
#define VIB_FREQ_HZ            500
const unsigned long VIB_PREVIEW_ON_MS  = 140;
const unsigned long VIB_PREVIEW_OFF_MS = 75;
const int VIB_PREVIEW_PULSES           = 3;

// Amplitude / duty levels: {OFF, LOW, MED, HIGH} (0-255)
const int speakerAmpLevels[] = {0, 50, 150, 255};
const int vibDuty[]          = {0, 50, 125, 255};

// =====================================================================
// OBJECTS, BUTTON STRUCT & STATE
// =====================================================================
Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, EXT_TFT_CS, EXT_TFT_DC, EXT_TFT_RST);
Adafruit_MAX17048 maxlipo;
bool hasFuelGauge = false;

esp_timer_handle_t speakerToneTimer = nullptr;
volatile uint8_t speakerAmp         = 0;
volatile bool speakerHalfCycle      = false;
bool speakerTimerRunning            = false;

struct DebouncedButton {
  uint8_t pin;
  bool lastRaw;
  bool stablePressed;
  unsigned long lastChangeMs;
  bool justPressed;
  bool justReleased;
  unsigned long pressStartMs;
  bool holdHandled;
};

DebouncedButton btnUp    = {BTN_UP,    false, false, 0, false, false, 0, false};
DebouncedButton btnDown  = {BTN_DOWN,  false, false, 0, false, false, 0, false};
DebouncedButton btnStart = {BTN_START, false, false, 0, false, false, 0, false};
DebouncedButton btnVol   = {BTN_VOL,   false, false, 0, false, false, 0, false};
DebouncedButton btnVib   = {BTN_VIB,   false, false, 0, false, false, 0, false};

enum BrewState {
  STATE_READY,    // Idle / ready to start manually
  STATE_BREWING,  // Active countdown (or manually paused)
  STATE_ALARM     // Countdown hit 00:00: beeping & vibrating
};

BrewState currentState = STATE_READY;
bool manualPaused   = false;
bool autoPoweredOff = false;
bool heaterActive   = false;

int setSeconds       = DEFAULT_SECONDS;
int remainingSeconds = DEFAULT_SECONDS;

int volLevel       = 1;   // Default LOW (0=OFF, 1=LOW, 2=MED, 3=HIGH)
int vibLevel       = 1;   // Default LOW (0=OFF, 1=LOW, 2=MED, 3=HIGH)
int batteryPercent = -1;  // -1 = unknown / no battery detected

unsigned long lastTick          = 0;
unsigned long lastActivityTime  = 0;
unsigned long lastTempRead      = 0;
unsigned long lastBatteryRead   = 0;
unsigned long previewSpeakerEnd = 0;
unsigned long autoOffBeepEnd    = 0;
unsigned long previewVibStart   = 0;
bool previewVibActive           = false;
unsigned long vibKickEnd        = 0;

// Cheat-code tracker: Heater ON->OFF twice, then START
int heaterCheatCycles         = 0;
unsigned long lastCheatStepMs = 0;

float plateTempC  = 25.0f;
bool thermistorOk = true;

bool wasHeaterSwitchOn    = false;
bool wasExtPowerConnected = false;
int lastSpeakerAmp        = 0;
int lastVibPWM            = 0;

// Display dirty-flag caches (prevents flicker)
char prevMainDigits[6]   = "     ";
uint16_t prevMainColor   = 0;
char prevStatusText[32]  = "";
uint16_t prevStatusColor = 0;
char prevBatText[5]      = "    ";
int prevBatFillW         = -1;
uint16_t prevBatColor    = 0;
int prevChgState         = -1;
int prevUsbWarning       = -1;
int prevVol              = -1;
int prevVib              = -1;
int prevHeaterState      = -1;
int prevTempInt          = -999;
bool prevMugVisible      = false;
int prevSteamFrame       = -1;
bool prevZzzVisible      = false;
int prevZzzFrame         = -1;

// Forward declarations (for PlatformIO compatibility)
void drawStaticUI();
void updateDisplay(bool extPower, bool heaterOnNow, bool heaterEnabled,
                   bool autoOffCounting, int sleepRemainingSec, unsigned long now);

// =====================================================================
// PWM, TONE & BUTTON HELPERS
// =====================================================================
void initPwm(uint8_t pin, uint8_t channel, uint32_t freqHz) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcAttachChannel(pin, freqHz, 8, channel);
  ledcWrite(pin, 0);
#else
  ledcSetup(channel, freqHz, 8);
  ledcAttachPin(pin, channel);
  ledcWrite(channel, 0);
#endif
}

void writePwm(uint8_t pin, uint8_t channel, int duty) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  (void)channel;
  ledcWrite(pin, duty);
#else
  (void)pin;
  ledcWrite(channel, duty);
#endif
}

void onSpeakerToneTick(void* arg) {
  (void)arg;
  speakerHalfCycle = !speakerHalfCycle;
  writePwm(SPEAKER_PIN, SPEAKER_LEDC_CH, speakerHalfCycle ? speakerAmp : 0);
}

void setSpeaker(int amp) {
  if (amp == lastSpeakerAmp) {
    return;
  }
  lastSpeakerAmp = amp;
  speakerAmp = (uint8_t)amp;

  if (amp > 0) {
    if (!speakerTimerRunning && speakerToneTimer != nullptr) {
      speakerHalfCycle = false;
      esp_timer_start_periodic(speakerToneTimer, SPEAKER_HALF_PERIOD_US);
      speakerTimerRunning = true;
    }
  } else {
    if (speakerTimerRunning && speakerToneTimer != nullptr) {
      esp_timer_stop(speakerToneTimer);
      speakerTimerRunning = false;
    }
    speakerHalfCycle = false;
    writePwm(SPEAKER_PIN, SPEAKER_LEDC_CH, 0);
  }
}

void setVibration(int targetDuty, unsigned long now) {
  int outputDuty = targetDuty;
  if (targetDuty > 0) {
    if (lastVibPWM == 0) {
      vibKickEnd = now + 45;  // 45ms full-power kick to spin the counterweight up fast
    }
    if (now < vibKickEnd) {
      outputDuty = 255;
    }
  } else {
    vibKickEnd = 0;
  }

  if (outputDuty != lastVibPWM) {
    lastVibPWM = outputDuty;
    writePwm(VIB_MOTOR_PIN, VIB_LEDC_CH, outputDuty);
  }
}

void initButton(DebouncedButton &b, unsigned long now) {
  pinMode(b.pin, INPUT_PULLUP);
  bool raw = (digitalRead(b.pin) == LOW);
  b.lastRaw = raw;
  b.stablePressed = raw;
  b.lastChangeMs = now;
  b.justPressed = false;
  b.justReleased = false;
  b.pressStartMs = now;
  b.holdHandled = raw;
}

void updateButton(DebouncedButton &b, unsigned long now) {
  b.justPressed = false;
  b.justReleased = false;

  bool raw = (digitalRead(b.pin) == LOW);
  if (raw != b.lastRaw) {
    b.lastRaw = raw;
    b.lastChangeMs = now;
  }

  unsigned long requiredMs = raw ? BTN_PRESS_DEBOUNCE_MS : BTN_RELEASE_DEBOUNCE_MS;
  if ((now - b.lastChangeMs) >= requiredMs && raw != b.stablePressed) {
    b.stablePressed = raw;
    if (b.stablePressed) {
      b.justPressed = true;
      b.pressStartMs = now;
      b.holdHandled = false;
    } else {
      b.justReleased = true;
    }
  }
}

void updateAllButtons(unsigned long now) {
  updateButton(btnUp, now);
  updateButton(btnDown, now);
  updateButton(btnStart, now);
  updateButton(btnVol, now);
  updateButton(btnVib, now);
}

// =====================================================================
// SENSOR & DISPLAY HELPERS
// =====================================================================
bool readExtPowerConnected() {
  // Two 10k resistors divide ~4.87V down to ~2.44V (0V when unplugged)
  return (analogReadMilliVolts(SW_EXT_PWR) > 1500);
}

void readThermistor() {
  long rawSum = 0;
  long mvSum  = 0;
  for (int i = 0; i < 8; i++) {
    rawSum += analogRead(TEMP_PIN);
    mvSum  += analogReadMilliVolts(TEMP_PIN);
  }
  int raw  = rawSum / 8;
  float mv = mvSum / 8.0f;

  // Catch shorted (0V) or unplugged (3.3V) thermistor so heater fails safe
  if (raw < 30 || raw > 4065 || mv < 30.0f || mv >= (VCC_MV - 5.0f)) {
    thermistorOk = false;
    return;
  }

  float rNtc = NTC_SERIES_R * (mv / (VCC_MV - mv));
  float invT = (1.0f / 298.15f) + (logf(rNtc / NTC_R0) / NTC_BETA);
  plateTempC = (1.0f / invT) - 273.15f;
  thermistorOk = true;
}

void readBatteryGauge() {
  if (!hasFuelGauge) {
    batteryPercent = -1;
    return;
  }
  float pct = maxlipo.cellPercent();
  if (isnan(pct)) {
    batteryPercent = -1;
  } else {
    batteryPercent = constrain((int)roundf(pct), 0, 100);
  }
}

void resetDisplayCache() {
  strcpy(prevMainDigits, "     ");
  prevMainColor = 0;
  prevStatusText[0] = '\0';
  prevStatusColor = 0;
  strcpy(prevBatText, "    ");
  prevBatFillW = -1;
  prevBatColor = 0;
  prevChgState = -1;
  prevUsbWarning = -1;
  prevVol = -1;
  prevVib = -1;
  prevHeaterState = -1;
  prevTempInt = -999;
  prevMugVisible = false;
  prevSteamFrame = -1;
  prevZzzVisible = false;
  prevZzzFrame = -1;
}

void enterAutoPowerOff(unsigned long now) {
  autoPoweredOff = true;
  heaterActive = false;
  heaterCheatCycles = 0;
  digitalWrite(HEATER_PIN, LOW);
  setVibration(0, now);
  currentState = STATE_READY;
  manualPaused = false;
  remainingSeconds = setSeconds;
  previewSpeakerEnd = 0;
  previewVibActive = false;

  // Turn off display and play a 2-second medium-volume power-off beep
  tft.fillScreen(ST77XX_BLACK);
  tft.enableDisplay(false);
  digitalWrite(EXT_TFT_BLK, LOW);
  autoOffBeepEnd = now + AUTO_OFF_BEEP_MS;
  setSpeaker(speakerAmpLevels[2]);
}

void wakeFromAutoPowerOff(unsigned long now) {
  autoPoweredOff = false;
  autoOffBeepEnd = 0;
  heaterCheatCycles = 0;
  setSpeaker(0);
  lastActivityTime = now;
  remainingSeconds = setSeconds;
  manualPaused = false;
  currentState = STATE_READY;
  btnStart.holdHandled = true;
  tft.enableDisplay(true);
  digitalWrite(EXT_TFT_BLK, HIGH);
  drawStaticUI();
  resetDisplayCache();
}

// =====================================================================
// SETUP
// =====================================================================
void setup() {
  Serial.begin(115200);
  analogReadResolution(12);

  // Keep I2C rail powered for onboard MAX17048, but turn off built-in back TFT
#ifdef TFT_I2C_POWER
  pinMode(TFT_I2C_POWER, OUTPUT);
  digitalWrite(TFT_I2C_POWER, HIGH);
  delay(10);
#endif
#ifdef TFT_BACKLITE
  pinMode(TFT_BACKLITE, OUTPUT);
  digitalWrite(TFT_BACKLITE, LOW);
#endif
#ifdef TFT_CS
  pinMode(TFT_CS, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
#endif

  unsigned long now = millis();

  // Panel buttons (debounced polling, no interrupts)
  initButton(btnUp, now);
  initButton(btnDown, now);
  initButton(btnStart, now);
  initButton(btnVol, now);
  initButton(btnVib, now);

  // Switches & analog sensors (NO internal pullups)
  pinMode(SW_HEATER, INPUT);
  pinMode(SW_EXT_PWR, INPUT);
  pinMode(TEMP_PIN, INPUT);

  // Outputs (force everything OFF on boot)
  pinMode(HEATER_PIN, OUTPUT);
  digitalWrite(HEATER_PIN, LOW);

  initPwm(SPEAKER_PIN, SPEAKER_LEDC_CH, SPEAKER_CARRIER_HZ);
  initPwm(VIB_MOTOR_PIN, VIB_LEDC_CH, VIB_FREQ_HZ);
  lastSpeakerAmp = 0;
  lastVibPWM = 0;

  // Create periodic tone timer for constant-pitch speaker volume control
  esp_timer_create_args_t toneArgs = {};
  toneArgs.callback = &onSpeakerToneTick;
  toneArgs.arg = nullptr;
  toneArgs.dispatch_method = ESP_TIMER_TASK;
  toneArgs.name = "spk_tone";
  esp_timer_create(&toneArgs, &speakerToneTimer);

  // Start I2C + onboard MAX17048 battery monitor
  Wire.begin();
  hasFuelGauge = maxlipo.begin();
  readBatteryGauge();
  readThermistor();

  // Start hardware SPI without MISO so GPIO 37 (MI) works as EXT_TFT_CS
  SPI.begin(EXT_TFT_SCK, -1, EXT_TFT_MOSI, -1);
  pinMode(EXT_TFT_CS, OUTPUT);
  digitalWrite(EXT_TFT_CS, HIGH);

  // Start 1.69" ST7789V3 (240x280 -> 280x240 landscape) + turn backlight ON
  tft.init(240, 280);
  tft.setRotation(DISPLAY_ROTATION);
  pinMode(EXT_TFT_BLK, OUTPUT);
  digitalWrite(EXT_TFT_BLK, HIGH);
  drawStaticUI();
  resetDisplayCache();

  now = millis();
  lastActivityTime = now;
  lastTempRead = now;
  lastBatteryRead = now;
  wasHeaterSwitchOn = (digitalRead(SW_HEATER) == HIGH);
  wasExtPowerConnected = readExtPowerConnected();
}

// =====================================================================
// MAIN LOOP
// =====================================================================
void loop() {
  unsigned long now = millis();

  updateAllButtons(now);

  bool heaterSwitchOn    = (digitalRead(SW_HEATER) == HIGH);
  bool extPowerConnected = readExtPowerConnected();

  // 1. Auto Power-Off Sleep Mode (wake on ANY button press or switch/USB change)
  if (autoPoweredOff) {
    // Stop the 2-second auto power-off beep once it finishes
    if (autoOffBeepEnd != 0 && (long)(now - autoOffBeepEnd) >= 0) {
      autoOffBeepEnd = 0;
      setSpeaker(0);
    }

    bool anyButton = btnUp.justPressed || btnDown.justPressed ||
                     btnStart.justPressed || btnVol.justPressed || btnVib.justPressed;
    bool switchChanged = (heaterSwitchOn != wasHeaterSwitchOn) ||
                         (extPowerConnected != wasExtPowerConnected);

    wasHeaterSwitchOn = heaterSwitchOn;
    wasExtPowerConnected = extPowerConnected;

    if (anyButton || switchChanged) {
      wakeFromAutoPowerOff(now);
    }
    return;
  }

  // Track cheat code: Heater switch ON -> OFF twice, then press START
  if (heaterCheatCycles > 0 && (now - lastCheatStepMs > CHEAT_TIMEOUT_MS)) {
    heaterCheatCycles = 0;
  }
  if (!wasHeaterSwitchOn && heaterSwitchOn) {
    // Flipping ON keeps the step timer alive if within timeout
    if (heaterCheatCycles > 0 && (now - lastCheatStepMs <= CHEAT_TIMEOUT_MS)) {
      lastCheatStepMs = now;
    } else {
      heaterCheatCycles = 0;
      lastCheatStepMs = now;
    }
  } else if (wasHeaterSwitchOn && !heaterSwitchOn) {
    // Completed one ON -> OFF cycle
    if (heaterCheatCycles == 0 || (now - lastCheatStepMs <= CHEAT_TIMEOUT_MS)) {
      heaterCheatCycles++;
      if (heaterCheatCycles > 2) {
        heaterCheatCycles = 0;
      }
      lastCheatStepMs = now;
    } else {
      heaterCheatCycles = 1;
      lastCheatStepMs = now;
    }
  }

  // Track switch / USB plug changes as user activity
  if (heaterSwitchOn != wasHeaterSwitchOn || extPowerConnected != wasExtPowerConnected) {
    lastActivityTime = now;
  }
  wasHeaterSwitchOn = heaterSwitchOn;
  wasExtPowerConnected = extPowerConnected;

  // Pressing any button other than START resets the cheat-code sequence
  if (btnUp.justPressed || btnDown.justPressed || btnVol.justPressed || btnVib.justPressed) {
    heaterCheatCycles = 0;
  }

  // 2. Process Debounced Buttons (strictly 1 action per physical press)
  if (btnUp.justPressed) {
    lastActivityTime = now;
    if (currentState == STATE_BREWING) {
      remainingSeconds = min(MAX_SECONDS, remainingSeconds + 30);
    } else {
      setSeconds = min(MAX_SECONDS, setSeconds + 30);
      remainingSeconds = setSeconds;
      currentState = STATE_READY;
      manualPaused = false;
    }
  }

  if (btnDown.justPressed) {
    lastActivityTime = now;
    if (currentState == STATE_BREWING) {
      if (remainingSeconds > 30) {
        remainingSeconds -= 30;
      } else if (remainingSeconds > 5) {
        remainingSeconds = 5;
      }
    } else {
      setSeconds = max(30, setSeconds - 30);
      remainingSeconds = setSeconds;
      currentState = STATE_READY;
      manualPaused = false;
    }
  }

  // START button:
  // - If cheat code (2x Heater ON->OFF) was just entered, trigger Auto Power-Off
  // - In READY or ALARM: fires immediately on press, never repeats while held
  // - In BREWING: tap (< 0.8s) pauses/resumes; hold (>= 0.8s) resets once
  if (btnStart.justPressed) {
    if (heaterCheatCycles == 2 && !heaterSwitchOn &&
        (now - lastCheatStepMs <= CHEAT_TIMEOUT_MS)) {
      btnStart.holdHandled = true;
      enterAutoPowerOff(now);
      return;
    }
    heaterCheatCycles = 0;

    lastActivityTime = now;
    if (currentState == STATE_ALARM) {
      remainingSeconds = setSeconds;
      currentState = STATE_READY;
      manualPaused = false;
      btnStart.holdHandled = true;
    } else if (currentState == STATE_READY) {
      if (remainingSeconds <= 0) {
        remainingSeconds = setSeconds;
      }
      currentState = STATE_BREWING;
      manualPaused = false;
      lastTick = now;
      btnStart.holdHandled = true;
    }
  }

  if (currentState == STATE_BREWING && btnStart.stablePressed && !btnStart.holdHandled) {
    if (now - btnStart.pressStartMs >= HOLD_RESET_MS) {
      btnStart.holdHandled = true;
      lastActivityTime = now;
      currentState = STATE_READY;
      manualPaused = false;
      remainingSeconds = setSeconds;
    }
  }

  if (btnStart.justReleased && !btnStart.holdHandled) {
    lastActivityTime = now;
    if (currentState == STATE_BREWING) {
      manualPaused = !manualPaused;
      if (!manualPaused) {
        lastTick = now;
      }
    }
  }

  if (btnVol.justPressed) {
    lastActivityTime = now;
    volLevel = (volLevel + 1) % 4;
    previewSpeakerEnd = (volLevel > 0) ? (now + 240) : 0;
  }

  if (btnVib.justPressed) {
    lastActivityTime = now;
    vibLevel = (vibLevel + 1) % 4;
    if (vibLevel > 0) {
      previewVibStart = now;
      previewVibActive = true;
    } else {
      previewVibActive = false;
    }
  }

  // 3. Countdown Timer Logic
  if (currentState == STATE_BREWING && !manualPaused && (now - lastTick >= 1000)) {
    lastTick += 1000;
    if (remainingSeconds > 0) {
      remainingSeconds--;
    }
    if (remainingSeconds == 0) {
      currentState = STATE_ALARM;
    }
  }

  // 4. Read NTC Thermistor every 500ms
  if (now - lastTempRead >= 500) {
    lastTempRead = now;
    readThermistor();
  }

  // 5. Read Real MAX17048 Battery % every 3 seconds
  if (now - lastBatteryRead >= 3000) {
    lastBatteryRead = now;
    readBatteryGauge();
  }

  // 6. Heater Control (USB-C + Heater Switch + Valid Thermistor + Hysteresis)
  bool heaterEnabled = (extPowerConnected && heaterSwitchOn);

  if (heaterEnabled && thermistorOk) {
    if (!heaterActive && plateTempC < (TARGET_TEMP_C - HEATER_HYST_C)) {
      heaterActive = true;
    } else if (heaterActive && plateTempC >= TARGET_TEMP_C) {
      heaterActive = false;
    }
  } else {
    heaterActive = false;
  }
  digitalWrite(HEATER_PIN, heaterActive ? HIGH : LOW);

  // 7. Inactivity Auto-Sleep Logic
  bool activelyBusy = (currentState == STATE_BREWING && !manualPaused) ||
                      (currentState == STATE_ALARM) ||
                      heaterEnabled;

  if (activelyBusy) {
    lastActivityTime = now;
  }

  unsigned long idleElapsed = now - lastActivityTime;
  if (!activelyBusy && idleElapsed >= AUTO_OFF_MS) {
    enterAutoPowerOff(now);
    return;
  }

  int sleepRemainingSec = max(0, (int)((AUTO_OFF_MS - idleElapsed + 999) / 1000));

  // 8. Speaker & Vibration Motor Outputs
  int targetSpeaker = 0;
  int targetVib     = 0;

  if (currentState == STATE_ALARM) {
    previewVibActive = false;
    bool pulseOn = (now % 600) < 350;
    targetSpeaker = pulseOn ? speakerAmpLevels[volLevel] : 0;
    targetVib     = pulseOn ? vibDuty[vibLevel] : 0;
  } else {
    targetSpeaker = (now < previewSpeakerEnd) ? speakerAmpLevels[volLevel] : 0;

    if (previewVibActive) {
      unsigned long elapsed = now - previewVibStart;
      unsigned long stepMs  = VIB_PREVIEW_ON_MS + VIB_PREVIEW_OFF_MS;
      unsigned long totalMs = (VIB_PREVIEW_PULSES * VIB_PREVIEW_ON_MS) +
                              ((VIB_PREVIEW_PULSES - 1) * VIB_PREVIEW_OFF_MS);
      if (elapsed >= totalMs) {
        previewVibActive = false;
        targetVib = 0;
      } else {
        bool pulseOn = (elapsed % stepMs) < VIB_PREVIEW_ON_MS;
        targetVib = pulseOn ? vibDuty[vibLevel] : 0;
      }
    }
  }

  setSpeaker(targetSpeaker);
  setVibration(targetVib, now);

  // 9. Update 280x240 ST7789 Display
  updateDisplay(extPowerConnected, heaterActive, heaterEnabled, !activelyBusy, sleepRemainingSec, now);
}

// =====================================================================
// DISPLAY DRAWING (280x240 Landscape, Rounded-Corner Safe Margins)
// =====================================================================
void drawStaticUI() {
  tft.fillScreen(ST77XX_BLACK);
  tft.drawLine(8, 37, 272, 37, ST77XX_WHITE);

  // Battery outline (shifted right slightly to clear rounded top-left corner)
  tft.drawRect(18, 11, 20, 12, ST77XX_WHITE);
  tft.fillRect(38, 14, 2, 6, ST77XX_WHITE);
}

void drawTeaMugBody() {
  tft.fillRoundRect(212, 136, 42, 42, 7, ST77XX_WHITE);
  tft.fillRect(216, 139, 34, 6, ST77XX_ORANGE);

  tft.drawRoundRect(253, 144, 13, 26, 5, ST77XX_WHITE);
  tft.drawRoundRect(254, 145, 11, 24, 4, ST77XX_WHITE);
  tft.drawRoundRect(255, 146, 9, 22, 3, ST77XX_WHITE);

  tft.fillRoundRect(208, 180, 50, 3, 1, ST77XX_CYAN);
}

void drawTeaMugSteam(int frame) {
  tft.fillRect(210, 96, 48, 38, ST77XX_BLACK);
  uint16_t steamColor = ST77XX_CYAN;

  for (int i = 0; i < 3; i++) {
    int baseX = 220 + (i * 13);
    int dir = ((i + frame) % 2 == 0) ? -3 : 3;
    int yShift = (frame == 1) ? -2 : 0;

    for (int t = 0; t < 2; t++) {
      tft.drawLine(baseX + t, 132 + yShift, baseX + dir + t, 122 + yShift, steamColor);
      tft.drawLine(baseX + dir + t, 122 + yShift, baseX - dir + t, 111 + yShift, steamColor);
      tft.drawLine(baseX - dir + t, 111 + yShift, baseX + dir + t, 100 + yShift, steamColor);
    }
  }
}

void drawSleepingZzz(int frame) {
  tft.setTextSize(2);
  tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(214, 158);
  tft.print("z");

  if (frame >= 1) {
    tft.setTextSize(3);
    tft.setTextColor(ST77XX_CYAN);
    tft.setCursor(228, 138);
    tft.print("Z");
  } else {
    tft.fillRect(228, 138, 18, 24, ST77XX_BLACK);
  }

  if (frame >= 2) {
    tft.setTextSize(4);
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(244, 112);
    tft.print("Z");
  } else {
    tft.fillRect(244, 112, 24, 32, ST77XX_BLACK);
  }
}

void updateDisplay(bool extPower, bool heaterOnNow, bool heaterEnabled,
                   bool autoOffCounting, int sleepRemainingSec, unsigned long now) {
  // 1. Battery Indicator (Top-Left)
  int displayPct = (batteryPercent >= 0) ? batteryPercent : 0;
  uint16_t batColor = extPower ? ST77XX_GREEN :
                      (batteryPercent < 0 ? ST77XX_WHITE :
                      (displayPct > 20 ? ST77XX_YELLOW : ST77XX_RED));
  int fillW = (batteryPercent >= 0) ? map(displayPct, 0, 100, 0, 16) : 0;

  if (fillW != prevBatFillW || batColor != prevBatColor) {
    prevBatFillW = fillW;
    tft.fillRect(20, 13, 16, 8, ST77XX_BLACK);
    if (fillW > 0) {
      tft.fillRect(20, 13, fillW, 8, batColor);
    }
  }

  char curBatText[5] = "    ";
  char rawPct[6];
  if (batteryPercent >= 0) {
    snprintf(rawPct, sizeof(rawPct), "%d%%", batteryPercent);
  } else {
    snprintf(rawPct, sizeof(rawPct), "--%%");
  }
  for (int i = 0; i < 4 && rawPct[i] != '\0'; i++) {
    curBatText[i] = rawPct[i];
  }

  for (int i = 0; i < 4; i++) {
    if (curBatText[i] != prevBatText[i] || batColor != prevBatColor) {
      int charX = 46 + (i * 12);
      tft.fillRect(charX, 10, 12, 16, ST77XX_BLACK);
      if (curBatText[i] != ' ') {
        tft.setCursor(charX, 10);
        tft.setTextSize(2);
        tft.setTextColor(batColor);
        tft.write(curBatText[i]);
      }
      prevBatText[i] = curBatText[i];
    }
  }
  prevBatColor = batColor;

  // "CHG" badge
  int curChgState = extPower ? 1 : 0;
  if (curChgState != prevChgState) {
    prevChgState = curChgState;
    tft.fillRect(100, 10, 38, 16, ST77XX_BLACK);
    if (extPower) {
      tft.setCursor(100, 10);
      tft.setTextSize(2);
      tft.setTextColor(ST77XX_GREEN);
      tft.print("CHG");
    }
  }

  // Bottom USB-C Heater Warning
  int curUsbWarn = extPower ? 0 : 1;
  if (curUsbWarn != prevUsbWarning) {
    prevUsbWarning = curUsbWarn;
    tft.fillRect(16, 200, 248, 24, ST77XX_BLACK);
    if (!extPower) {
      tft.setCursor(20, 204);
      tft.setTextSize(2);
      tft.setTextColor(ST77XX_ORANGE);
      tft.print("Plug USB-C for heat!");
    }
  }

  // 2. Right-Side Animated Icon: Steaming Mug OR Sleeping Zzz
  bool showMug = (currentState == STATE_BREWING && !manualPaused) || heaterEnabled;
  bool showZzz = (!showMug && autoOffCounting);

  if (showMug) {
    if (prevZzzVisible) {
      prevZzzVisible = false;
      prevZzzFrame = -1;
      tft.fillRect(206, 94, 66, 94, ST77XX_BLACK);
    }
    if (!prevMugVisible) {
      prevMugVisible = true;
      drawTeaMugBody();
      prevSteamFrame = -1;
    }
    int steamFrame = (now / 500) % 2;
    if (steamFrame != prevSteamFrame) {
      prevSteamFrame = steamFrame;
      drawTeaMugSteam(steamFrame);
    }
  } else if (showZzz) {
    if (prevMugVisible) {
      prevMugVisible = false;
      prevSteamFrame = -1;
      tft.fillRect(206, 94, 66, 94, ST77XX_BLACK);
    }
    if (!prevZzzVisible) {
      prevZzzVisible = true;
      prevZzzFrame = -1;
      tft.fillRect(206, 94, 66, 94, ST77XX_BLACK);
    }
    int zFrame = (now / 500) % 3;
    if (zFrame != prevZzzFrame) {
      prevZzzFrame = zFrame;
      drawSleepingZzz(zFrame);
    }
  } else if (prevMugVisible || prevZzzVisible) {
    prevMugVisible = false;
    prevSteamFrame = -1;
    prevZzzVisible = false;
    prevZzzFrame = -1;
    tft.fillRect(206, 94, 66, 94, ST77XX_BLACK);
  }

  // 3. Main Countdown Clock (Single-Digit Refresh)
  int mins = remainingSeconds / 60;
  int secs = remainingSeconds % 60;
  char curDigits[6];
  snprintf(curDigits, sizeof(curDigits), "%02d:%02d", mins, secs);
  uint16_t curMainColor = (currentState == STATE_ALARM) ? ST77XX_RED : ST77XX_WHITE;

  for (int i = 0; i < 5; i++) {
    if (curDigits[i] != prevMainDigits[i] || curMainColor != prevMainColor) {
      int charX = 18 + (i * 36);
      tft.fillRect(charX, 44, 36, 48, ST77XX_BLACK);
      tft.setCursor(charX, 44);
      tft.setTextSize(6);
      tft.setTextColor(curMainColor);
      tft.write(curDigits[i]);
      prevMainDigits[i] = curDigits[i];
    }
  }
  prevMainColor = curMainColor;

  // 4. Status Line
  char statusText[32];
  uint16_t statusColor = ST77XX_CYAN;

  if (!thermistorOk && heaterEnabled) {
    snprintf(statusText, sizeof(statusText), "TEMP SENSOR ERR");
    statusColor = ST77XX_RED;
  } else if (currentState == STATE_ALARM) {
    snprintf(statusText, sizeof(statusText), "BREW COMPLETE!");
    statusColor = ST77XX_RED;
  } else if (currentState == STATE_BREWING) {
    if (manualPaused) {
      snprintf(statusText, sizeof(statusText), "PAUSED");
      statusColor = ST77XX_YELLOW;
    } else {
      snprintf(statusText, sizeof(statusText), "BREWING...");
      statusColor = ST77XX_GREEN;
    }
  } else {
    if (heaterEnabled) {
      snprintf(statusText, sizeof(statusText), "WARMING...");
      statusColor = ST77XX_ORANGE;
    } else if (now - lastActivityTime >= 10000) {
      int sMins = sleepRemainingSec / 60;
      int sSecs = sleepRemainingSec % 60;
      snprintf(statusText, sizeof(statusText), "AUTO OFF: %02d:%02d", sMins, sSecs);
      statusColor = ST77XX_CYAN;
    } else {
      snprintf(statusText, sizeof(statusText), "PRESS START");
      statusColor = ST77XX_CYAN;
    }
  }

  int newLen = strlen(statusText);
  int oldLen = strlen(prevStatusText);
  int maxLen = max(newLen, oldLen);

  for (int i = 0; i < maxLen; i++) {
    int charX = 12 + (i * 12);
    if (i >= newLen) {
      tft.fillRect(charX, 98, 12, 16, ST77XX_BLACK);
    } else if (i >= oldLen || statusText[i] != prevStatusText[i] || statusColor != prevStatusColor) {
      tft.fillRect(charX, 98, 12, 16, ST77XX_BLACK);
      tft.setCursor(charX, 98);
      tft.setTextSize(2);
      tft.setTextColor(statusColor);
      tft.write(statusText[i]);
    }
  }
  strcpy(prevStatusText, statusText);
  prevStatusColor = statusColor;

  // 5. Beep, Vibrate, and Heater Rows
  const char* levels[] = {"OFF ", "LOW ", "MED ", "HIGH"};

  if (volLevel != prevVol) {
    prevVol = volLevel;
    tft.fillRect(12, 124, 190, 20, ST77XX_BLACK);
    tft.setCursor(12, 124);
    tft.setTextSize(2);
    tft.setTextColor(ST77XX_WHITE);
    tft.printf("Beep:    %s", levels[volLevel]);
  }

  if (vibLevel != prevVib) {
    prevVib = vibLevel;
    tft.fillRect(12, 148, 190, 20, ST77XX_BLACK);
    tft.setCursor(12, 148);
    tft.setTextSize(2);
    tft.setTextColor(ST77XX_WHITE);
    tft.printf("Vibrate: %s", levels[vibLevel]);
  }

  int tempInt = thermistorOk ? (int)roundf(plateTempC) : -999;
  if ((int)heaterOnNow != prevHeaterState || tempInt != prevTempInt) {
    prevHeaterState = (int)heaterOnNow;
    prevTempInt = tempInt;
    tft.fillRect(12, 172, 192, 20, ST77XX_BLACK);
    tft.setCursor(12, 172);
    tft.setTextSize(2);
    tft.setTextColor(heaterOnNow ? ST77XX_RED : ST77XX_WHITE);
    if (thermistorOk) {
      tft.printf("Heater:  %s %dC", heaterOnNow ? "ON " : "OFF", tempInt);
    } else {
      tft.print("Heater:  ERR");
    }
  }
}