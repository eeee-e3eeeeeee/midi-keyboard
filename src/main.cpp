#include <Arduino.h>
#include<USB.h>
#include <USBMIDI.h>

USBMIDI MIDI;

// ---------------- CONFIGURATION ----------------
// Order = Touch_1 to Touch_6 from your schematic
const uint8_t TOUCH_PINS[]  = {13, 7, 5, 9, 3, 11};
const uint8_t NUM_TOUCH     = sizeof(TOUCH_PINS);
const int8_t  PAD_OFFSETS[] = {0, 2, 4, 7, 9, 12};   // semitones from baseNote per pad

const uint8_t SLIDER_PIN = 8;
const uint8_t SLIDER_CC  = 1;     // mod wheel
const uint8_t ENC_A = 1, ENC_B = 2;
const uint8_t ENC_CC = 74;        // filter cutoff
const int     ENC_STEP = 2;       // CC change per detent

const uint8_t BTN_PINS[] = {4, 12, 6};   // 0: octave down, 1: octave up, 2: sustain
const uint8_t NUM_BTN    = sizeof(BTN_PINS);

const uint8_t MIDI_CHANNEL = 1;
const uint8_t VELOCITY     = 100;
int           baseNote     = 60;  // C4
const float   TOUCH_ON_FRAC  = 0.10f;
const float   TOUCH_OFF_FRAC = 0.06f;
const bool    DEBUG_SERIAL   = false;
// ---------------------------------------
uint32_t touchBaseline[8];
bool     padDown[8];
int      padNote[8];
float slideSmooth = 0;
int   slideLast   = -1;
bool     btnState[8], btnLast[8];
uint32_t btnTime[8];

// Encoder (interrupt-driven quadrature decoding)
volatile int8_t  encAcc = 0;
volatile int16_t encDetents = 0;
volatile uint8_t encPrev = 0;
const int8_t ENC_TABLE[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
int encValue = 64;

void IRAM_ATTR encISR() {
  uint8_t cur = (digitalRead(ENC_A) << 1) | digitalRead(ENC_B);
  encAcc += ENC_TABLE[(encPrev << 2) | cur];
  encPrev = cur;
  if (encAcc >= 4)       { encDetents++; encAcc = 0; }
  else if (encAcc <= -4) { encDetents--; encAcc = 0; }
}

uint32_t readTouchAvg(uint8_t pin, int n = 8) {
  uint64_t sum = 0;
  for (int i = 0; i < n; i++) sum += touchRead(pin);
  return sum / n;
}
void releaseAllNotes() {
  for (uint8_t i = 0; i < NUM_TOUCH; i++) {
    if (padDown[i]) { MIDI.noteOff(padNote[i], 0, MIDI_CHANNEL); padDown[i] = false; }
  }
}

void setup() {
  if (DEBUG_SERIAL) Serial.begin(115200);

  MIDI.begin();
  USB.productName("Hair MIDI");
  USB.begin();

  for (uint8_t i = 0; i < NUM_BTN; i++) pinMode(BTN_PINS[i], INPUT_PULLUP);

  pinMode(ENC_A, INPUT_PULLUP);
  pinMode(ENC_B, INPUT_PULLUP);
  encPrev = (digitalRead(ENC_A) << 1) | digitalRead(ENC_B);
  attachInterrupt(digitalPinToInterrupt(ENC_A), encISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_B), encISR, CHANGE);

  analogReadResolution(12);

  delay(500);  // don't touch the pads during boot
  for (uint8_t i = 0; i < NUM_TOUCH; i++) touchBaseline[i] = readTouchAvg(TOUCH_PINS[i], 32);
}

void handleTouch() {
  for (uint8_t i = 0; i < NUM_TOUCH; i++) {
    uint32_t v = touchRead(TOUCH_PINS[i]);   // S3: value rises when touched
    float onThr  = touchBaseline[i] * (1.0f + TOUCH_ON_FRAC);
    float offThr = touchBaseline[i] * (1.0f + TOUCH_OFF_FRAC);

    if (DEBUG_SERIAL) { Serial.print(v); Serial.print('\t'); }
     if (!padDown[i] && v > onThr) {
      padDown[i] = true;
      padNote[i] = constrain(baseNote + PAD_OFFSETS[i], 0, 127);
      MIDI.noteOn(padNote[i], VELOCITY, MIDI_CHANNEL);
    } else if (padDown[i] && v < offThr) {
      padDown[i] = false;
      MIDI.noteOff(padNote[i], 0, MIDI_CHANNEL);       
    } else if (!padDown[i]) {
      touchBaseline[i] = (touchBaseline[i] * 255UL + v) / 256UL;   // drift tracking
    }
  }
  if (DEBUG_SERIAL) Serial.println();
}

void handleSlider() {
  slideSmooth += 0.2f * (analogRead(SLIDER_PIN) - slideSmooth);
  int val = constrain((int)(slideSmooth * 127.0f / 4095.0f + 0.5f), 0, 127);
  if (val != slideLast) {
    slideLast = val;
    MIDI.controlChange(SLIDER_CC, val, MIDI_CHANNEL);
  }
}

void handleEncoder() {
  noInterrupts();
  int16_t d = encDetents;
  encDetents = 0;
  interrupts();
  if (d != 0) {
    encValue = constrain(encValue + d * ENC_STEP, 0, 127);
    MIDI.controlChange(ENC_CC, encValue, MIDI_CHANNEL);
  }
}

void handleButtons() {
  for (uint8_t i = 0; i < NUM_BTN; i++) {
    bool pressed = (digitalRead(BTN_PINS[i]) == LOW);
    if (pressed != btnLast[i]) { btnLast[i] = pressed; btnTime[i] = millis(); }
    if ((millis() - btnTime[i]) > 10 && pressed != btnState[i]) {
      btnState[i] = pressed;
      switch (i) {
        case 0: if (pressed && baseNote > 24) { releaseAllNotes(); baseNote -= 12; } break;
        case 1: if (pressed && baseNote < 96) { releaseAllNotes(); baseNote += 12; } break;
        case 2: MIDI.controlChange(64, pressed ? 127 : 0, MIDI_CHANNEL); break;
      }
    }
  }
}

void loop() {
  handleTouch();
  handleSlider();
  handleEncoder();
  handleButtons();
  delay(2);
}
