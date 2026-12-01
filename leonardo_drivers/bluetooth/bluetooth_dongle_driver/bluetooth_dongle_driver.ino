// ==============================================================================
// LEAN & OPTIMIZED PS4 BLUETOOTH DRIVER FOR LEONARDO (Fits comfortably in 28KB)
// ==============================================================================
// 🔌 DONANIM BAĞLANTILARI (Hardware UART - ATmega32u4):
//   Leonardo Pin 0 (RX1 / Alıcı) <--- ESP32-S3 GPIO 46 (TX)
//   Leonardo Pin 1 (TX1 / Verici) ---> ESP32-S3 GPIO 3  (RX)
//   Leonardo GND                 <---> ESP32-S3 GND (Ortak Toprak)
// ==============================================================================
#include <PS4BT.h>
#include <SPI.h>

USB Usb;
BTD Btd(&Usb);
PS4BT PS4(&Btd);

bool espVerified = false;
unsigned long lastDriverStatusTime = 0;

struct ButtonState {
  const char* name;
  bool lastState;
};

#define NUM_BUTTONS 14
ButtonState buttons[NUM_BUTTONS] = {
  {"UP", false}, {"DOWN", false}, {"LEFT", false}, {"RIGHT", false},
  {"X", false}, {"TRIANGLE", false}, {"CIRCLE", false}, {"SQUARE", false},
  {"L1", false}, {"R1", false}, {"L2", false}, {"R2", false},
  {"SELECT", false}, {"START", false}
};

int16_t lastLX = 0, lastLY = 0, lastRX = 0, lastRY = 0;
unsigned long lastAnalogTime = 0;
const int DEADZONE = 15;

void sendButton(const char* name, bool pressed) {
  Serial1.print(F("GP,1,"));
  Serial1.print(name);
  Serial1.print(F(","));
  Serial1.println(pressed ? '1' : '0');
}

void checkButton(int index, bool currentState) {
  if (currentState != buttons[index].lastState) {
    buttons[index].lastState = currentState;
    sendButton(buttons[index].name, currentState);
  }
}

void checkAnalog(int16_t lx, int16_t ly, int16_t rx, int16_t ry) {
  if (abs(lx) < DEADZONE) lx = 0;
  if (abs(ly) < DEADZONE) ly = 0;
  if (abs(rx) < DEADZONE) rx = 0;
  if (abs(ry) < DEADZONE) ry = 0;

  unsigned long now = millis();
  if (now - lastAnalogTime >= 16) {
    if (lx != lastLX || ly != lastLY || rx != lastRX || ry != lastRY) {
      lastLX = lx;
      lastLY = ly;
      lastRX = rx;
      lastRY = ry;
      lastAnalogTime = now;

      Serial1.print(F("GPA,1,"));
      Serial1.print(lx);
      Serial1.print(F(","));
      Serial1.print(ly);
      Serial1.print(F(","));
      Serial1.print(rx);
      Serial1.print(F(","));
      Serial1.println(ry);
    }
  }
}

void resetButtons() {
  for (int i = 0; i < NUM_BUTTONS; i++) {
    if (buttons[i].lastState) {
      buttons[i].lastState = false;
      sendButton(buttons[i].name, false);
    }
  }
}

void handlePS4() {
  checkButton(0, PS4.getButtonPress(UP));
  checkButton(1, PS4.getButtonPress(DOWN));
  checkButton(2, PS4.getButtonPress(LEFT));
  checkButton(3, PS4.getButtonPress(RIGHT));
  
  checkButton(4, PS4.getButtonPress(CROSS));
  checkButton(5, PS4.getButtonPress(TRIANGLE));
  checkButton(6, PS4.getButtonPress(CIRCLE));
  checkButton(7, PS4.getButtonPress(SQUARE));
  
  checkButton(8, PS4.getButtonPress(L1));
  checkButton(9, PS4.getButtonPress(R1));
  checkButton(10, PS4.getButtonPress(L2));
  checkButton(11, PS4.getButtonPress(R2));
  
  checkButton(12, PS4.getButtonPress(SHARE));
  checkButton(13, PS4.getButtonPress(OPTIONS));

  int16_t lx = (int16_t)PS4.getAnalogHat(LeftHatX) - 127;
  int16_t ly = (int16_t)PS4.getAnalogHat(LeftHatY) - 127;
  int16_t rx = (int16_t)PS4.getAnalogHat(RightHatX) - 127;
  int16_t ry = (int16_t)PS4.getAnalogHat(RightHatY) - 127;
  checkAnalog(lx, ly, rx, ry);
}

void setup() {
  // Sadece ESP32-S3 ile haberleştiğimiz donanımsal UART portunu açıyoruz
  Serial1.begin(115200);

  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  if (Usb.Init() == -1) {
    Serial1.println(F("SYS,USB_ERR"));
  }
}

void loop() {
  Usb.Task();

  // ESP32-S3 ile el sıkışma
  if (!espVerified) {
    unsigned long now = millis();
    if (now - lastDriverStatusTime >= 500) {
      lastDriverStatusTime = now;
      Serial1.println(F("SYS,DRV:BTDONGLE"));
    }

    if (Serial1.available()) {
      String resp = Serial1.readStringUntil('\n');
      resp.trim();
      if (resp == "SYS,ACK") {
        espVerified = true;
        digitalWrite(LED_BUILTIN, HIGH);
      }
    }
    delay(1);
    return;
  }

  if (PS4.connected()) {
    handlePS4();
  } else {
    resetButtons();
  }

  delay(1);
}