# Speaker & Melody Test (`TCC P-840KP` on ESP32-S3 Reverse TFT Feather)

PlatformIO test project for the `TCC P-840KP` `8 Ω / 0.25 W` speaker on **Pin `D5` (`GPIO 5`)** with melody cycling via the onboard **`D2`** button (`GPIO 2`, Active-HIGH `INPUT_PULLDOWN`).

## Melodies (Press Onboard `D2` to Cycle)
1. **Mode 1 (Default):** 3-step alert beeps (`LOW` → `MEDIUM` → `HIGH` PWM volume at `2 kHz`).
2. **Mode 2:** *Turkey in the Straw* (G Major fiddle / ice cream truck jingle).
3. **Mode 3:** *Kingdom of Predators* — Yoshihisa Hirano (*Hunter x Hunter*, D Minor 3/4).
4. **Mode 4:** *Requiem Aranea* — Yoshihisa Hirano (*Hunter x Hunter*, B Minor 3/4).

Pressing **`D2`** immediately interrupts the current note and advances to the next track.

## Safe Wiring
- `Feather D5 (GPIO 5)` → `1 kΩ` (or `3× 330 Ω` in series) → `2N2222 Base` (middle pin)
- `2N2222 Emitter` (left pin facing flat side) → `Feather GND`
- `Feather 3V3` → `83–110 Ω` (`3–4× 330 Ω` in parallel, or `1× 330 Ω` for quieter volume) → `Speaker (+)` → `Speaker (-)` → `2N2222 Collector` (right pin)
- `1N4001 diode` across speaker terminals (**silver stripe toward `3V3` / resistor side**)
