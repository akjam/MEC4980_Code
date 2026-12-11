#include <Arduino.h>
#include "config.h"

// Wiring reminder (NEVER connect an 8-ohm speaker directly to an ESP32-S3 GPIO!):
//   Option A (recommended):
//     GPIO D5 -> 1k ohm (or 3x 330 ohm in series) -> 2N2222 Base
//     2N2222 Emitter -> GND
//     Feather 3V3 -> 82-110 ohm (3-4x 330 ohm parallel, or 1x 330 ohm) -> Speaker(+)
//     Speaker(-) -> 2N2222 Collector
//     1N4001 flyback diode across Speaker (cathode stripe toward 3V3/resistor side)

enum MelodyMode : uint8_t {
  MODE_BEEPS = 0,                // 1: Default Beeps (LOW / MED / HIGH)
  MODE_ICE_CREAM = 1,            // 2: Turkey in the Straw (Ice Cream Truck)
  MODE_KINGDOM_OF_PREDATORS = 2, // 3: Kingdom of Predators (Hunter x Hunter)
  MODE_REQUIEM_ARANEA = 3,       // 4: Requiem Aranea (Hunter x Hunter)
  MODE_COUNT
};

struct Note {
  uint16_t freqHz;     // 0 = rest (silence)
  uint16_t durationMs;
};

// Equal-temperament musical note frequencies (Hz)
constexpr uint16_t NOTE_REST = 0;
constexpr uint16_t NOTE_FS4  = 370;
constexpr uint16_t NOTE_G4   = 392;
constexpr uint16_t NOTE_GS4  = 415;
constexpr uint16_t NOTE_A4   = 440;
constexpr uint16_t NOTE_AS4  = 466;
constexpr uint16_t NOTE_BB4  = 466;
constexpr uint16_t NOTE_B4   = 494;
constexpr uint16_t NOTE_C5   = 523;
constexpr uint16_t NOTE_CS5  = 554;
constexpr uint16_t NOTE_D5   = 587;
constexpr uint16_t NOTE_DS5  = 622;
constexpr uint16_t NOTE_E5   = 659;
constexpr uint16_t NOTE_F5   = 698;
constexpr uint16_t NOTE_FS5  = 740;
constexpr uint16_t NOTE_G5   = 784;
constexpr uint16_t NOTE_GS5  = 831;
constexpr uint16_t NOTE_A5   = 880;
constexpr uint16_t NOTE_AS5  = 932;
constexpr uint16_t NOTE_BB5  = 932;
constexpr uint16_t NOTE_B5   = 988;
constexpr uint16_t NOTE_C6   = 1047;
constexpr uint16_t NOTE_CS6  = 1109;
constexpr uint16_t NOTE_D6   = 1175;
constexpr uint16_t NOTE_E6   = 1319;
constexpr uint16_t NOTE_F6   = 1397;
constexpr uint16_t NOTE_FS6  = 1480;
constexpr uint16_t NOTE_G6   = 1568;

// Authentic "Turkey in the Straw" (G Major fiddle melody), slowed ~10+ BPM
constexpr uint16_t S = 90;  // Sixteenth note (ms)
constexpr uint16_t E = 180; // Eighth note (ms)
constexpr uint16_t Q = 360; // Quarter note (ms)
constexpr uint16_t H = 720; // Half note (ms)

static const Note ICE_CREAM_MELODY[] = {
  // --- Part A (Verse) ---
  {NOTE_B5, E}, {NOTE_A5, E},
  {NOTE_G5, E}, {NOTE_G5, S}, {NOTE_G5, S}, {NOTE_G5, E}, {NOTE_B4, S}, {NOTE_C5, S},
  {NOTE_D5, E}, {NOTE_E5, E}, {NOTE_D5, E}, {NOTE_B4, E},
  {NOTE_G5, E}, {NOTE_A5, E}, {NOTE_B5, E}, {NOTE_B5, E},
  {NOTE_B5, E}, {NOTE_A5, E}, {NOTE_A5, Q},

  {NOTE_B5, E}, {NOTE_A5, E},
  {NOTE_G5, E}, {NOTE_G5, S}, {NOTE_G5, S}, {NOTE_G5, E}, {NOTE_B4, S}, {NOTE_C5, S},
  {NOTE_D5, E}, {NOTE_E5, E}, {NOTE_D5, E}, {NOTE_B4, E},
  {NOTE_G5, E}, {NOTE_A5, E}, {NOTE_B5, E}, {NOTE_D6, E},
  {NOTE_B5, E}, {NOTE_A5, E}, {NOTE_G5, Q}, {NOTE_REST, E},

  // --- Part B (Chorus: "Turkey in the straw, ha ha!") ---
  {NOTE_B5, E}, {NOTE_D6, E}, {NOTE_B5, E}, {NOTE_D6, E}, {NOTE_D6, Q}, {NOTE_D6, Q},
  {NOTE_C6, E}, {NOTE_E6, E}, {NOTE_C6, E}, {NOTE_E6, E}, {NOTE_E6, Q}, {NOTE_E6, Q},
  {NOTE_G6, E}, {NOTE_G6, E}, {NOTE_D6, E}, {NOTE_D6, E},
  {NOTE_B5, E}, {NOTE_B5, E}, {NOTE_A5, E}, {NOTE_G5, E},
  {NOTE_D5, E}, {NOTE_E5, E}, {NOTE_G5, E}, {NOTE_A5, E},
  {NOTE_B5, E}, {NOTE_A5, E}, {NOTE_G5, H}, {NOTE_REST, H}
};

// ============================================================================
// Mode 3: "Kingdom of Predators" — Yoshihisa Hirano (Hunter x Hunter)
// Key: D Minor | 3/4 dramatic string theme (~84 BPM quarter pulse)
// ============================================================================
constexpr uint16_t KP_E  = 230;  // Eighth pulse
constexpr uint16_t KP_Q  = 460;  // Quarter note
constexpr uint16_t KP_DQ = 690;  // Dotted quarter
constexpr uint16_t KP_H  = 920;  // Half note
constexpr uint16_t KP_DH = 1380; // Dotted half (full 3/4 bar)

static const Note KINGDOM_OF_PREDATORS_MELODY[] = {
  // Ominous opening D-minor theme statement (violin/cello lament)
  {NOTE_D5, KP_Q}, {NOTE_F5, KP_Q}, {NOTE_E5, KP_Q},
  {NOTE_D5, KP_H}, {NOTE_A4, KP_Q},
  {NOTE_BB4, KP_DQ}, {NOTE_A4, KP_E}, {NOTE_G4, KP_Q},
  {NOTE_A4, KP_DH},

  // Rising suspense phrase
  {NOTE_D5, KP_Q}, {NOTE_F5, KP_Q}, {NOTE_G5, KP_Q},
  {NOTE_A5, KP_H}, {NOTE_G5, KP_Q},
  {NOTE_F5, KP_DQ}, {NOTE_E5, KP_E}, {NOTE_D5, KP_Q},
  {NOTE_E5, KP_H}, {NOTE_CS5, KP_Q},

  // Dramatic climax peak (Dm -> C -> Bb -> A7 -> Dm)
  {NOTE_D6, KP_H}, {NOTE_C6, KP_Q},
  {NOTE_BB5, KP_Q}, {NOTE_A5, KP_Q}, {NOTE_G5, KP_Q},
  {NOTE_A5, KP_DQ}, {NOTE_G5, KP_E}, {NOTE_F5, KP_Q},
  {NOTE_E5, KP_H}, {NOTE_CS5, KP_Q},

  // Tragic resolving descent
  {NOTE_D5, KP_Q}, {NOTE_F5, KP_Q}, {NOTE_A5, KP_Q},
  {NOTE_BB5, KP_Q}, {NOTE_A5, KP_Q}, {NOTE_G5, KP_Q},
  {NOTE_F5, KP_Q}, {NOTE_E5, KP_Q}, {NOTE_CS5, KP_Q},
  {NOTE_D5, KP_DH}, {NOTE_REST, KP_H}
};

// ============================================================================
// Mode 4: "Requiem Aranea" — Yoshihisa Hirano (Hunter x Hunter)
// Key: B Minor | 3/4 Andante (~100 BPM) choral requiem motif
// ============================================================================
constexpr uint16_t RA_E  = 200;  // Eighth
constexpr uint16_t RA_Q  = 400;  // Quarter
constexpr uint16_t RA_DQ = 600;  // Dotted quarter
constexpr uint16_t RA_H  = 800;  // Half note
constexpr uint16_t RA_DH = 1200; // Dotted half (full 3/4 measure)

static const Note REQUIEM_ARANEA_MELODY[] = {
  // Opening B-minor arpeggio & Lacrimosa-inspired choral lament
  {NOTE_B4, RA_Q}, {NOTE_D5, RA_Q}, {NOTE_FS5, RA_Q},
  {NOTE_G5, RA_DQ}, {NOTE_FS5, RA_E}, {NOTE_E5, RA_Q},
  {NOTE_D5, RA_Q}, {NOTE_CS5, RA_Q}, {NOTE_B4, RA_Q},
  {NOTE_FS5, RA_DH},

  // Weeping descending choral phrase (Em -> Bm -> F#7)
  {NOTE_B4, RA_Q}, {NOTE_CS5, RA_Q}, {NOTE_D5, RA_Q},
  {NOTE_E5, RA_DQ}, {NOTE_D5, RA_E}, {NOTE_CS5, RA_Q},
  {NOTE_B4, RA_Q}, {NOTE_AS4, RA_Q}, {NOTE_CS5, RA_Q},
  {NOTE_FS5, RA_DH},

  // Soprano / choir dramatic high peak
  {NOTE_B5, RA_H}, {NOTE_A5, RA_Q},
  {NOTE_G5, RA_DQ}, {NOTE_FS5, RA_E}, {NOTE_E5, RA_Q},
  {NOTE_D5, RA_Q}, {NOTE_E5, RA_Q}, {NOTE_FS5, RA_Q},
  {NOTE_FS5, RA_H}, {NOTE_E5, RA_Q},

  // Final cadence resolving to B minor
  {NOTE_D5, RA_Q}, {NOTE_CS5, RA_Q}, {NOTE_B4, RA_Q},
  {NOTE_AS4, RA_H}, {NOTE_CS5, RA_Q},
  {NOTE_B4, RA_DH}, {NOTE_REST, RA_H}
};

static MelodyMode currentMode = MODE_BEEPS;
static bool lastBtnReading = false;
static bool stableBtnState = false;
static uint32_t lastDebounceTime = 0;

static void speakerInit() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcAttach(SPEAKER_PIN, TONE_FREQ_HZ, 8);
  ledcWrite(SPEAKER_PIN, 0);
#else
  ledcSetup(0, TONE_FREQ_HZ, 8);
  ledcAttachPin(SPEAKER_PIN, 0);
  ledcWrite(0, 0);
#endif
}

static void speakerOff() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcWrite(SPEAKER_PIN, 0);
#else
  ledcWrite(0, 0);
#endif
}

static void speakerTone(uint32_t freqHz, uint8_t duty8Bit) {
  if (freqHz == 0 || duty8Bit == 0) {
    speakerOff();
    return;
  }
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcChangeFrequency(SPEAKER_PIN, freqHz, 8);
  ledcWrite(SPEAKER_PIN, duty8Bit);
#else
  ledcChangeFrequency(0, freqHz, 8);
  ledcWrite(0, duty8Bit);
#endif
}

static const char* modeName(MelodyMode mode) {
  switch (mode) {
    case MODE_BEEPS:                return "Default Beeps (LOW / MED / HIGH)";
    case MODE_ICE_CREAM:            return "Turkey in the Straw (Ice Cream Truck)";
    case MODE_KINGDOM_OF_PREDATORS: return "Kingdom of Predators (Hunter x Hunter)";
    case MODE_REQUIEM_ARANEA:       return "Requiem Aranea (Hunter x Hunter)";
    default:                        return "Unknown";
  }
}

// Polls onboard D2 button (Active-HIGH, INPUT_PULLDOWN).
// Returns true if D2 was newly pressed and mode was cycled.
static bool checkModeButton() {
  bool reading = (digitalRead(MELODY_BTN_PIN) == HIGH);
  if (reading != lastBtnReading) {
    lastDebounceTime = millis();
    lastBtnReading = reading;
  }

  if ((millis() - lastDebounceTime) >= BTN_DEBOUNCE_MS) {
    if (reading != stableBtnState) {
      stableBtnState = reading;
      if (stableBtnState) {
        speakerOff();
        currentMode = static_cast<MelodyMode>((currentMode + 1) % MODE_COUNT);
        Serial.printf("\n>>> D2 pressed! Switched melody to [%u/%u]: %s\n",
                      static_cast<unsigned>(currentMode) + 1,
                      static_cast<unsigned>(MODE_COUNT),
                      modeName(currentMode));
        return true;
      }
    }
  }
  return false;
}

// Delay helper that returns true immediately if D2 is pressed
static bool waitOrSwitch(uint32_t durationMs) {
  uint32_t start = millis();
  while ((millis() - start) < durationMs) {
    if (checkModeButton()) {
      return true;
    }
    delay(5);
  }
  return false;
}

// Plays one note with a brief crisp articulation gap; returns true if interrupted by D2
static bool playToneInterruptible(uint32_t freqHz, uint8_t duty8Bit, uint32_t durationMs, uint32_t gapMs) {
  speakerTone(freqHz, duty8Bit);
  if (waitOrSwitch(durationMs)) {
    speakerOff();
    return true;
  }
  speakerOff();
  if (gapMs > 0 && waitOrSwitch(gapMs)) {
    return true;
  }
  return false;
}

static void runBeepMode() {
  Serial.println("Beep: LOW volume");
  if (playToneInterruptible(TONE_FREQ_HZ, VOL_LOW_DUTY, 250, 350)) return;

  Serial.println("Beep: MEDIUM volume");
  if (playToneInterruptible(TONE_FREQ_HZ, VOL_MED_DUTY, 250, 350)) return;

  Serial.println("Beep: HIGH volume");
  if (playToneInterruptible(TONE_FREQ_HZ, VOL_HIGH_DUTY, 250, 1200)) return;
}

static void playMelodyArray(const Note* notes, size_t count, uint8_t legatoPct) {
  for (size_t i = 0; i < count; ++i) {
    const Note& n = notes[i];
    if (n.freqHz == NOTE_REST) {
      speakerOff();
      if (waitOrSwitch(n.durationMs)) return;
    } else {
      uint32_t soundMs = (static_cast<uint32_t>(n.durationMs) * legatoPct) / 100;
      uint32_t gapMs   = n.durationMs - soundMs;
      if (playToneInterruptible(n.freqHz, MELODY_DUTY, soundMs, gapMs)) return;
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(MELODY_BTN_PIN, INPUT_PULLDOWN);
  speakerInit();
  delay(800);

  Serial.println("===================================================");
  Serial.println("TCC P-840KP Speaker & Melody Test (ESP32-S3 Feather)");
  Serial.printf("Speaker Pin: GPIO %d (D5) | Switch Button: D2 (GPIO %d)\n",
                SPEAKER_PIN, MELODY_BTN_PIN);
  Serial.printf("Starting Mode [1/%u]: %s\n",
                static_cast<unsigned>(MODE_COUNT), modeName(currentMode));
  Serial.println("Press onboard D2 anytime to cycle melodies!");
  Serial.println("===================================================");
}

void loop() {
  if (checkModeButton()) {
    return;
  }

  switch (currentMode) {
    case MODE_BEEPS:
      runBeepMode();
      break;
    case MODE_ICE_CREAM:
      playMelodyArray(ICE_CREAM_MELODY,
                      sizeof(ICE_CREAM_MELODY) / sizeof(ICE_CREAM_MELODY[0]), 85);
      break;
    case MODE_KINGDOM_OF_PREDATORS:
      playMelodyArray(KINGDOM_OF_PREDATORS_MELODY,
                      sizeof(KINGDOM_OF_PREDATORS_MELODY) / sizeof(KINGDOM_OF_PREDATORS_MELODY[0]), 94);
      break;
    case MODE_REQUIEM_ARANEA:
      playMelodyArray(REQUIEM_ARANEA_MELODY,
                      sizeof(REQUIEM_ARANEA_MELODY) / sizeof(REQUIEM_ARANEA_MELODY[0]), 95);
      break;
    default:
      currentMode = MODE_BEEPS;
      break;
  }
}
