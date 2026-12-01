// ==============================================================================
// USB HID KLAVYE & FARE SÜRÜCÜSÜ (Arduino Leonardo / ATmega32u4)
// ==============================================================================
// 🔌 DONANIM BAĞLANTILARI (Hardware UART - Serial1):
//   Leonardo Pin 0 (RX1 / Alıcı) <--- ESP32-S3 GPIO 46 (TX)
//   Leonardo Pin 1 (TX1 / Verici) ---> ESP32-S3 GPIO 3  (RX)
//   Leonardo GND                 <---> ESP32-S3 GND (Ortak Toprak)
// ==============================================================================
#include <hidboot.h>
#include <usbhub.h>

#ifdef dobogusinclude
#include <spi4teensy3.h>
#endif
#include <SPI.h>

class MouseRptParser : public MouseReportParser
{
  protected:
    void OnMouseMove(MOUSEINFO *mi);
    void OnLeftButtonUp(MOUSEINFO *mi);
    void OnLeftButtonDown(MOUSEINFO *mi);
    void OnRightButtonUp(MOUSEINFO *mi);
    void OnRightButtonDown(MOUSEINFO *mi);
    void OnMiddleButtonUp(MOUSEINFO *mi);
    void OnMiddleButtonDown(MOUSEINFO *mi);

  public:
    void flushMouse();
    
  private:
    int16_t accX = 0, accY = 0;
    uint32_t lastFlush = 0;
};

void MouseRptParser::flushMouse()
{
  if (accX == 0 && accY == 0) return;

  uint32_t now = millis();
  if (now - lastFlush < 16) return; 
  lastFlush = now;

  Serial1.print("M,");
  Serial1.print(accX);
  Serial1.print(",");
  Serial1.println(accY);
  accX = 0;
  accY = 0;
}

void MouseRptParser::OnMouseMove(MOUSEINFO *mi)
{
  accX += mi->dX;
  accY += mi->dY;
};

void MouseRptParser::OnLeftButtonUp (MOUSEINFO *mi) { (void)mi; Serial1.println("MB,1,0"); };
void MouseRptParser::OnLeftButtonDown (MOUSEINFO *mi) { (void)mi; Serial1.println("MB,1,1"); };
void MouseRptParser::OnRightButtonUp (MOUSEINFO *mi) { (void)mi; Serial1.println("MB,2,0"); };
void MouseRptParser::OnRightButtonDown (MOUSEINFO *mi) { (void)mi; Serial1.println("MB,2,1"); };
void MouseRptParser::OnMiddleButtonUp (MOUSEINFO *mi) { (void)mi; Serial1.println("MB,4,0"); };
void MouseRptParser::OnMiddleButtonDown (MOUSEINFO *mi) { (void)mi; Serial1.println("MB,4,1"); };

class KbdRptParser : public KeyboardReportParser
{
  protected:
    void OnControlKeysChanged(uint8_t before, uint8_t after);
    void OnKeyDown  (uint8_t mod, uint8_t key);
    void OnKeyUp    (uint8_t mod, uint8_t key);
    void OnKeyPressed(uint8_t key);
};

void KbdRptParser::OnKeyDown(uint8_t mod, uint8_t key) {
    uint8_t c = OemToAscii(mod, key);
    Serial1.print("KD,");
    Serial1.print(mod, HEX);
    Serial1.print(",");
    Serial1.print(key, HEX);
    Serial1.print(",");
    Serial1.println(c, DEC);
}

void KbdRptParser::OnKeyUp(uint8_t mod, uint8_t key) {
    uint8_t c = OemToAscii(mod, key);
    Serial1.print("KU,");
    Serial1.print(mod, HEX);
    Serial1.print(",");
    Serial1.print(key, HEX);
    Serial1.print(",");
    Serial1.println(c, DEC);
}

void KbdRptParser::OnControlKeysChanged(uint8_t before, uint8_t after) {}
void KbdRptParser::OnKeyPressed(uint8_t key) {}

USB Usb;
USBHub Hub(&Usb);

HIDBoot<USB_HID_PROTOCOL_KEYBOARD | USB_HID_PROTOCOL_MOUSE> HidComposite(&Usb);
HIDBoot<USB_HID_PROTOCOL_KEYBOARD> HidKeyboard(&Usb);
HIDBoot<USB_HID_PROTOCOL_MOUSE> HidMouse(&Usb);

KbdRptParser KbdPrs;
MouseRptParser MousePrs;

// --- El Sıkışma & Bağlantı Durumu Değişkenleri ---
bool espVerified = false;
unsigned long lastDriverStatusTime = 0;
unsigned long lastHeartbeatTime = 0;
unsigned long lastEspActivityTime = 0;

bool kbdConnectedState = false;
bool mseConnectedState = false;

void setup()
{
  Serial.begin(115200);   // USB Serial (PC Debug)
  Serial1.begin(115200);  // Hardware UART (Pin 0 RX1, Pin 1 TX1 -> ESP32-S3)

  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  Serial.println("USB HID Monitor Starting...");

  if (Usb.Init() == -1) {
    Serial.println("USB Init failed");
    Serial1.println("SYS,USB_ERR");
  } else {
    Serial.println("USB Init successful");
  }

  delay(100);

  HidComposite.SetReportParser(0, &KbdPrs);
  HidComposite.SetReportParser(1, &MousePrs);
  HidKeyboard.SetReportParser(0, &KbdPrs);
  HidMouse.SetReportParser(0, &MousePrs);

  Serial.println("HID Parsers configured - Ready!");
}

void loop()
{
  Usb.Task();
  unsigned long now = millis();

  // USB Cihaz (Klavye/Mouse) Takılma & Çıkarılma Durum Kontrolü
  bool kbdConn = HidKeyboard.isReady() || HidComposite.isReady();
  bool mseConn = HidMouse.isReady() || HidComposite.isReady();

  if (kbdConn != kbdConnectedState) {
    kbdConnectedState = kbdConn;
    Serial1.println(kbdConnectedState ? "ST,KBD,1" : "ST,KBD,0");
    Serial.println(kbdConnectedState ? "Keyboard Connected!" : "Keyboard Disconnected!");
  }

  if (mseConn != mseConnectedState) {
    mseConnectedState = mseConn;
    Serial1.println(mseConnectedState ? "ST,MSE,1" : "ST,MSE,0");
    Serial.println(mseConnectedState ? "Mouse Connected!" : "Mouse Disconnected!");
  }

  // ESP32'den gelen komut veya Kalp Atışı (Ping/Ack) Dinleme
  while (Serial1.available()) {
    String resp = Serial1.readStringUntil('\n');
    resp.trim();
    lastEspActivityTime = now;

    if (resp == "SYS,ACK") {
      espVerified = true;
      digitalWrite(LED_BUILTIN, HIGH);
    } else if (resp == "SYS,PING") {
      Serial1.println("SYS,PONG");
    } else if (resp == "SYS,RESET_HANDSHAKE") {
      espVerified = false;
      digitalWrite(LED_BUILTIN, LOW);
    }
  }

  // El Sıkışma (Handshake) Aşaması
  if (!espVerified) {
    if (now - lastDriverStatusTime >= 500) {
      lastDriverStatusTime = now;
      Serial1.println("SYS,DRV:NORMAL");
    }
    delay(1);
    return;
  }

  // Periyodik Kalp Atışı Kontrolü (ESP32 koparsa Handshake sıfırla)
  if (now - lastHeartbeatTime >= 3000) {
    lastHeartbeatTime = now;
    if (lastEspActivityTime > 0 && (now - lastEspActivityTime > 6000)) {
      // 6 saniyedir ESP32'den ses yoksa bağlantı kopmuş demektir, handshake sıfırla
      espVerified = false;
      digitalWrite(LED_BUILTIN, LOW);
      Serial.println("ESP32 Connection Timeout! Resetting Handshake...");
      return;
    }
  }

  // Normal Çalışma Aşaması
  MousePrs.flushMouse();
  delay(1);
}
