// ==============================================================================
// 🚀 EyudiOS CH375B STANDALONE USB HOST & DOSYA SİSTEMİ MOTORU (.ino)
// ==============================================================================
// Bu sketch, EyudiOS ESP32-S3 projesindeki CH375FS ve EyuFS sürücülerinin 
// tamamını (Mount, Dizin Listeleme, Dosya Okuma, Dosya Yazma, Silme, Bilgi)
// bağımsız olarak çalıştırmak ve test etmek için hazırlanmıştır.
//
// 🎯 VARSAYILAN HEDEF: ESP32-S3 (PlatformIO & Arduino IDE Uyumlu)
//
// 🔌 ESP32-S3 DONANIM BAĞLANTILARI:
// ------------------------------------------------------------------------------
//   VARSAYILAN PIN SETİ (Set 1 - EyudiOS README standardı):
//     - CH375B TXD  --->  ESP32-S3 GPIO 1  (ESP RX - Veri Okuma)
//     - CH375B RXD  <---  ESP32-S3 GPIO 2  (ESP TX - Komut Yazma)
//
//   ALTERNATİF PIN SETİ (Set 2 - EyudiOS SystemConfig standardı):
//     - CH375B TXD  --->  ESP32-S3 GPIO 3  (ESP RX)
//     - CH375B RXD  <---  ESP32-S3 GPIO 46 (ESP TX)
//     (Not: Seri ekrandan 'p' yazarak çalışma anında Set 1 ile Set 2 arasında geçiş yapabilirsiniz!)
//
//   GÜÇ VE TOPRAK (ÇOK ÖNEMLİ):
//     - CH375B VCC  --->  ESP32 5V (USB Bellekler 5V olmadan ÇALIŞMAZ!)
//     - CH375B GND  --->  ESP32 GND (Ortak Toprak)
//
// ⚠️ CH375B MODÜL JUMPER AYARI:
//     CH375B P5 başlığındaki jumper RS232 (Seri) modunda takılı olmalıdır.
// ==============================================================================

#include <Arduino.h>

// ------------------------------------------------------------------------------
// ESP32-S3 Seri Port ve Pin Konfigürasyonu (Varsayılan)
// ------------------------------------------------------------------------------
#if defined(ESP32)
  #define BOARD_NAME "ESP32-S3"
  int rxPin = 1;  // Varsayılan RX: GPIO 1
  int txPin = 2;  // Varsayılan TX: GPIO 2
  HardwareSerial CH375_UART(1); // HardwareSerial 1
#elif defined(__AVR_ATmega32U4__)
  #define BOARD_NAME "Arduino Leonardo (ATmega32u4)"
  int rxPin = 0;
  int txPin = 1;
  #define CH375_UART Serial1
#else
  #define BOARD_NAME "Generic MCU"
  int rxPin = 1;
  int txPin = 2;
  #define CH375_UART Serial1
#endif

// ------------------------------------------------------------------------------
// CH375B Donanımsal Komut Sabitleri (EyudiOS CH375Driver.h'dan)
// ------------------------------------------------------------------------------
#define CMD_HEADER_BYTE1     0x57
#define CMD_HEADER_BYTE2     0xAB

#define CMD_RESET_ALL        0x05  // Çipi yeniden başlatır
#define CMD_CHECK_EXIST      0x06  // İletişim testi (Verinin tersini döndürür)
#define CMD_SET_USB_MODE     0x15  // USB modunu ayarlar (0x06 = Host Modu)
#define CMD_GET_STATUS       0x22  // Kesme/Durum kodunu alır
#define CMD_RD_USB_DATA      0x28  // Tampon bellekten veri okur
#define CMD_WR_USB_DATA      0x2C  // Tampon belleğe veri yazar
#define CMD_SET_FILE_NAME    0x2F  // Dosya/Dizin adı tanımlar (8.3 formatında)
#define CMD_DISK_INIT        0x51  // Diski sıfırlar ve başlatır
#define CMD_DISK_MOUNT       0x31  // FAT dosya sistemini monte eder
#define CMD_FILE_OPEN        0x32  // Dosya açar veya dizin listelemeyi başlatır
#define CMD_FILE_ENUM_GO     0x33  // Sıradaki dosya kaydına geçer
#define CMD_FILE_CREATE      0x34  // Yeni dosya oluşturur
#define CMD_FILE_ERASE       0x35  // Dosya siler
#define CMD_FILE_CLOSE       0x36  // Dosyayı kapatır
#define CMD_BYTE_LOCATE      0x39  // Dosya imlecini taşır (Seek)
#define CMD_BYTE_READ        0x3A  // Dosyadan bayt bloğu okur
#define CMD_BYTE_RD_GO       0x3B  // Okumaya devam et
#define CMD_BYTE_WRITE       0x3C  // Dosyaya bayt bloğu yazar
#define CMD_BYTE_WR_GO       0x3D  // Yazmaya devam et
#define CMD_DISK_QUERY       0x3F  // Disk kapasite ve sektör bilgisi

// Kesme ve Durum Kodları
#define ANS_RET_SUCCESS      0x51  // İşlem başarılı (Mod ayarı için)
#define USB_INT_SUCCESS      0x14  // USB işlemi başarılı
#define USB_INT_CONNECT      0x15  // USB cihaz takıldı
#define USB_INT_DISCONNECT   0x16  // USB cihaz çıkarıldı
#define USB_INT_BUF_OVER     0x17  // Tampon bellek taştı
#define USB_INT_DISK_READ    0x1D  // Diskten veri okuma hazır
#define USB_INT_DISK_WRITE   0x1E  // Diske veri yazma hazır
#define ERR_DISK_DISCON      0x82  // Disk bağlantısı kesik
#define ERR_STATUS_ERR       0x42  // Dosya bulunamadı / Hata
#define ERR_MISS_FILE        0x42  // Dosya yok / listenin sonu
#define ERR_FOUND_NAME       0x43  // Dizin adı bulundu

// Global Durum Değişkenleri
bool useHeaderPrefix = true;      // 0x57 0xAB ön eki kullanımı
uint32_t currentBaud = 9600;       // Fabrika çıkış varsayılanı: 9600 Baud
bool diskMounted = false;

// ------------------------------------------------------------------------------
// Düşük Seviyeli İletişim Fonksiyonları
// ------------------------------------------------------------------------------
void clearSerialBuffer() {
  while (CH375_UART.available()) {
    CH375_UART.read();
  }
}

void sendCmd(uint8_t cmd) {
  if (useHeaderPrefix) {
    CH375_UART.write(CMD_HEADER_BYTE1);
    delayMicroseconds(5);
    CH375_UART.write(CMD_HEADER_BYTE2);
    delayMicroseconds(5);
  }
  CH375_UART.write(cmd);
  delayMicroseconds(10);
}

void sendDataByte(uint8_t data) {
  CH375_UART.write(data);
  delayMicroseconds(5);
}

int readByteWithTimeout(unsigned long timeoutMs = 600) {
  unsigned long start = millis();
  while (!CH375_UART.available()) {
    if (millis() - start > timeoutMs) return -1;
    delay(1);
  }
  return CH375_UART.read();
}

uint8_t queryStatusInterrupt(unsigned long timeoutMs = 3000) {
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    sendCmd(CMD_GET_STATUS);
    int st = readByteWithTimeout(150);
    if (st >= 0) return (uint8_t)st;
    delay(15);
  }
  return 0xFF; // Zaman aşımı
}

// ------------------------------------------------------------------------------
// EyudiOS Çip İletişim & Ping-Pong Testi (CMD_CHECK_EXIST)
// ------------------------------------------------------------------------------
bool checkExistTest(uint8_t testByte) {
  clearSerialBuffer();
  sendCmd(CMD_CHECK_EXIST);
  sendDataByte(testByte);

  int resp = readByteWithTimeout(300);
  uint8_t expected = ~testByte;

  Serial.print(F("    [Test: 0x"));
  if (testByte < 16) Serial.print('0');
  Serial.print(testByte, HEX);
  Serial.print(F(" -> Beklenen: 0x"));
  if (expected < 16) Serial.print('0');
  Serial.print(expected, HEX);
  Serial.print(F(" -> Alinan: "));

  if (resp < 0) {
    Serial.println(F("ZAMAN ASIMI! (Cevap Gelmedi)]"));
    return false;
  }

  Serial.print(F("0x"));
  if (resp < 16) Serial.print('0');
  Serial.print((uint8_t)resp, HEX);
  Serial.print(F("] -> "));

  if ((uint8_t)resp == expected) {
    Serial.println(F("✅ BASARILI"));
    return true;
  } else if ((uint8_t)resp == testByte || (uint8_t)resp == 0x57 || (uint8_t)resp == 0x06) {
    Serial.println(F("⚠️ KISA DEVRE / LOOPBACK TESPİT EDİLDİ!"));
    return false;
  } else {
    Serial.println(F("❌ UYUSMADI"));
    return false;
  }
}

// UART Portunu Belirtilen Pin ve Baud Hızıyla Başlat
void initUartPort(uint32_t baud) {
  currentBaud = baud;
  #if defined(ESP32)
    CH375_UART.end();
    delay(20);
    CH375_UART.begin(currentBaud, SERIAL_8N1, rxPin, txPin);
  #elif defined(__AVR_ATmega32U4__)
    CH375_UART.begin(currentBaud);
  #endif
  delay(50);
}

// Otomatik Tespit (Sabit 9600 Baud)
bool autoDetectCH375() {
  currentBaud = 9600;
  initUartPort(9600);

  Serial.println(F("\n=================================================="));
  Serial.println(F("   🔍 CH375B BAĞLANTI DENETİMİ (SABİT 9600 BAUD)  "));
  Serial.print(F("   Aktif Pinler: RX=GPIO "));
  Serial.print(rxPin);
  Serial.print(F(", TX=GPIO "));
  Serial.println(txPin);
  Serial.println(F("=================================================="));

  delay(100);

  // Yöntem 1: Standart 0x57 0xAB ön ekli mod (9600 Baud)
  useHeaderPrefix = true;
  Serial.println(F("  1. Deneme: 0x57 0xAB Ön Ekli Seri Protokol (9600 Baud)"));
  if (checkExistTest(0x55) && checkExistTest(0xA5)) {
    Serial.println(F("  🎉 CH375B BULUNDU! (0x57 0xAB Protokolü Aktif)"));
    return true;
  }

  // Yöntem 2: Ön eksiz doğrudan bayt modu (9600 Baud)
  useHeaderPrefix = false;
  Serial.println(F("  2. Deneme: Doğrudan Bayt Protokolü (9600 Baud)"));
  if (checkExistTest(0x55) && checkExistTest(0xA5)) {
    Serial.println(F("  🎉 CH375B BULUNDU! (Doğrudan Protokol Aktif)"));
    return true;
  }

  Serial.println(F("\n⚠️ 9600 Baud'da ilk denemede yanıt gelmedi, çip sıfırlanıp tekrar deneniyor..."));
  sendCmd(CMD_RESET_ALL);
  delay(250);

  // Tekrar Yöntem 1 dene
  useHeaderPrefix = true;
  if (checkExistTest(0x55)) {
    Serial.println(F("  🎉 CH375B Reset Sonrası Bulundu!"));
    return true;
  }

  return false;
}

// ------------------------------------------------------------------------------
// EyudiOS USB Host Modu Kurulumu (CMD_SET_USB_MODE = 0x15)
// ------------------------------------------------------------------------------
bool setHostMode() {
  Serial.println(F("\n[USB] Host Modu (0x06) Ayarlaniyor..."));
  clearSerialBuffer();

  sendCmd(CMD_SET_USB_MODE);
  sendDataByte(0x06); // 0x06: Dahili SOF uretimli Host Modu
  delay(30);

  int resp = readByteWithTimeout(800);
  Serial.print(F("Mod Ayari Yaniti: 0x"));
  if (resp >= 0) {
    if (resp < 16) Serial.print('0');
    Serial.print((uint8_t)resp, HEX);
  } else {
    Serial.print(F("ZAMAN ASIMI"));
  }

  if (resp == ANS_RET_SUCCESS) {
    Serial.println(F(" (ANS_RET_SUCCESS) -> ✅ USB Host Modu Aktif!"));
    return true;
  } else {
    Serial.println(F(" -> ❌ Mod ayari basarisiz!"));
    return false;
  }
}

// ------------------------------------------------------------------------------
// EyudiOS USB Mount Motoru (CMD_DISK_INIT & CMD_DISK_MOUNT)
// ------------------------------------------------------------------------------
bool mountUsbDisk() {
  diskMounted = false;
  Serial.println(F("\n=================================================="));
  Serial.println(F("   💾 USB FLASH BELLEK MOUNT VE BASLATMA          "));
  Serial.println(F("=================================================="));

  // Durum kontrolü
  sendCmd(CMD_GET_STATUS);
  int st = readByteWithTimeout(300);
  Serial.print(F("CH375 Cihaz Durumu: 0x"));
  if (st >= 0) {
    if (st < 16) Serial.print('0');
    Serial.print((uint8_t)st, HEX);
  } else {
    Serial.print(F("Bilinmiyor"));
  }

  if (st == USB_INT_CONNECT) {
    Serial.println(F(" -> 🔌 USB Flash Bellek Portta Takili!"));
  } else if (st == USB_INT_DISCONNECT) {
    Serial.println(F(" -> ⚠️ USB Portunda Cihaz Yok! Lutfen bellek takin."));
  } else {
    Serial.println(F(" -> Durum sorgulandi."));
  }

  // 1. DISK_INIT (0x51)
  Serial.print(F("1. DISK_INIT (0x51) Komutu Gonderiliyor... "));
  clearSerialBuffer();
  sendCmd(CMD_DISK_INIT);
  uint8_t initStatus = queryStatusInterrupt(3000);
  
  Serial.print(F("Sonuc: 0x"));
  if (initStatus < 16) Serial.print('0');
  Serial.print(initStatus, HEX);

  if (initStatus == USB_INT_SUCCESS) {
    Serial.println(F(" (USB_INT_SUCCESS) -> ✅ Disk Donanimi Baslatildi."));
  } else {
    Serial.println(F(" -> ⚠️ Disk hazir degil veya henuz yanit vermedi."));
  }

  // 2. DISK_MOUNT (0x31)
  Serial.print(F("2. DISK_MOUNT (0x31) Komutu Gonderiliyor... "));
  clearSerialBuffer();
  sendCmd(CMD_DISK_MOUNT);
  uint8_t mountStatus = queryStatusInterrupt(4000);

  Serial.print(F("Sonuc: 0x"));
  if (mountStatus < 16) Serial.print('0');
  Serial.print(mountStatus, HEX);

  if (mountStatus == USB_INT_SUCCESS) {
    Serial.println(F(" (USB_INT_SUCCESS) -> 🎉 USB FLASH BELLEK MONTE EDILDI!"));
    diskMounted = true;
    return true;
  } else {
    Serial.println(F(" -> ❌ Mount Basarisiz! (Disk FAT16 veya FAT32 olmalidir)"));
    return false;
  }
}

// ------------------------------------------------------------------------------
// EyudiOS Dosya Sistemi Fonksiyonu: Dizin Listeleme (ls / dir)
// ------------------------------------------------------------------------------
void listDirectory(const char* dirPath = "/*") {
  if (!diskMounted) {
    Serial.println(F("⚠️ Disk monte edilmemis! Once 'm' ile diski monte edin."));
    return;
  }

  Serial.print(F("\n--- 📁 Dizin Listesi: "));
  Serial.print(dirPath);
  Serial.println(F(" ---"));

  clearSerialBuffer();
  sendCmd(CMD_SET_FILE_NAME);
  CH375_UART.print(dirPath);
  CH375_UART.write((uint8_t)0x00); // Null sonlandirici
  delay(10);

  sendCmd(CMD_FILE_OPEN);
  uint8_t st = queryStatusInterrupt(2500);

  Serial.print(F("Dizin Arama Durum Kodu (st): 0x"));
  if (st < 16) Serial.print('0');
  Serial.println(st, HEX);

  int count = 0;
  while (st == USB_INT_DISK_READ || st == USB_INT_SUCCESS) {
    sendCmd(CMD_RD_USB_DATA);
    int len = readByteWithTimeout(200);

    if (len > 0) {
      uint8_t buf[32];
      for (int i = 0; i < len && i < 32; i++) {
        buf[i] = (uint8_t)readByteWithTimeout(100);
      }
      for (int i = 32; i < len; i++) readByteWithTimeout(50);

      // FAT Dizin Blogu Ayristirma
      char name[13];
      int nIdx = 0;
      for (int i = 0; i < 8; i++) {
        if (buf[i] != ' ') name[nIdx++] = buf[i];
      }
      if (buf[8] != ' ') {
        name[nIdx++] = '.';
        for (int i = 8; i < 11; i++) {
          if (buf[i] != ' ') name[nIdx++] = buf[i];
        }
      }
      name[nIdx] = '\0';

      bool isDir = (buf[11] & 0x10) != 0;
      uint32_t size = ((uint32_t)buf[28]) |
                      (((uint32_t)buf[29]) << 8) |
                      (((uint32_t)buf[30]) << 16) |
                      (((uint32_t)buf[31]) << 24);

      count++;
      Serial.print(F("  "));
      if (count < 10) Serial.print(' ');
      Serial.print(count);
      Serial.print(F(". ["));
      Serial.print(name);
      Serial.print(F("]"));
      for (int s = strlen(name); s < 14; s++) Serial.print(' ');

      if (isDir) {
        Serial.println(F("<KLASOR>"));
      } else {
        Serial.print(size);
        Serial.println(F(" Bayt"));
      }
    }

    sendCmd(CMD_FILE_ENUM_GO);
    st = queryStatusInterrupt(1500);
  }

  if (count == 0) {
    Serial.println(F("  (Dizin bos veya okunabilir dosya bulunamadi)"));
  } else {
    Serial.print(F("Toplam "));
    Serial.print(count);
    Serial.println(F(" dosya/klasor bulundu."));
  }
}

// ------------------------------------------------------------------------------
// EyudiOS Dosya Sistemi Fonksiyonu: Dosya Okuma (cat)
// ------------------------------------------------------------------------------
void readFileContent(const char* filePath) {
  if (!diskMounted) {
    Serial.println(F("⚠️ Disk monte edilmemis!"));
    return;
  }

  Serial.print(F("\n--- 📄 Dosya Okunuyor: "));
  Serial.print(filePath);
  Serial.println(F(" ---"));

  clearSerialBuffer();
  sendCmd(CMD_SET_FILE_NAME);
  CH375_UART.print(filePath);
  CH375_UART.write((uint8_t)0x00);
  delay(10);

  sendCmd(CMD_FILE_OPEN);
  uint8_t st = queryStatusInterrupt(2000);

  if (st != USB_INT_SUCCESS) {
    Serial.println(F("❌ Dosya acilamadi! (Dosya yok veya ad hatali)"));
    return;
  }

  Serial.println(F(">>> DOSYA ICERIGI BASLANGICI:"));
  uint32_t totalRead = 0;

  while (true) {
    clearSerialBuffer();
    sendCmd(CMD_BYTE_READ);
    sendDataByte(64); // Low byte
    sendDataByte(0);  // High byte

    uint8_t readSt = queryStatusInterrupt(2000);
    if (readSt == USB_INT_DISK_READ) {
      sendCmd(CMD_RD_USB_DATA);
      int len = readByteWithTimeout(200);
      for (int i = 0; i < len; i++) {
        int b = readByteWithTimeout(100);
        if (b >= 0) {
          totalRead++;
          if (b >= 32 && b <= 126) {
            Serial.print((char)b);
          } else if (b == '\r' || b == '\n') {
            Serial.print((char)b);
          } else {
            Serial.print(F("[0x"));
            if (b < 16) Serial.print('0');
            Serial.print(b, HEX);
            Serial.print(F("]"));
          }
        }
      }
      sendCmd(CMD_BYTE_RD_GO);
    } else if (readSt == USB_INT_SUCCESS) {
      break;
    } else {
      break;
    }
  }

  Serial.println(F("\n<<< DOSYA ICERIGI SONU."));
  Serial.print(F("Toplam Okunan: "));
  Serial.print(totalRead);
  Serial.println(F(" Bayt."));

  sendCmd(CMD_FILE_CLOSE);
  sendDataByte(0x00);
  queryStatusInterrupt(500);
}

// ------------------------------------------------------------------------------
// EyudiOS Dosya Sistemi Fonksiyonu: Dosya Yazma (write)
// ------------------------------------------------------------------------------
void writeFileContent(const char* filePath, const char* content) {
  if (!diskMounted) {
    Serial.println(F("⚠️ Disk monte edilmemis!"));
    return;
  }

  Serial.print(F("\n--- ✏️ Dosya Yaziliyor: "));
  Serial.print(filePath);
  Serial.println(F(" ---"));

  clearSerialBuffer();
  sendCmd(CMD_SET_FILE_NAME);
  CH375_UART.print(filePath);
  CH375_UART.write((uint8_t)0x00);
  delay(10);

  sendCmd(CMD_FILE_CREATE);
  uint8_t st = queryStatusInterrupt(2000);
  if (st != USB_INT_SUCCESS) {
    Serial.println(F("❌ Dosya olusturulamadi!"));
    return;
  }

  uint16_t len = strlen(content);
  sendCmd(CMD_BYTE_WRITE);
  sendDataByte((uint8_t)(len & 0xFF));
  sendDataByte((uint8_t)((len >> 8) & 0xFF));

  uint8_t wrSt = queryStatusInterrupt(2000);
  if (wrSt == USB_INT_DISK_WRITE) {
    // CH375/CH376 veri talep komutu: CMD_WR_REQ_DATA (0x2D)
    sendCmd(0x2D);
    int reqLen = readByteWithTimeout(200);
    if (reqLen <= 0) reqLen = len;

    for (int i = 0; i < reqLen && i < len; i++) {
      sendDataByte((uint8_t)content[i]);
    }
    sendCmd(CMD_BYTE_WR_GO);
    queryStatusInterrupt(2000);
  }

  sendCmd(CMD_FILE_CLOSE);
  sendDataByte(0x01);
  queryStatusInterrupt(1000);

  Serial.print(F("✅ Dosya basariyla yazildi! Yazilan: "));
  Serial.print(len);
  Serial.println(F(" Bayt."));
}

// ------------------------------------------------------------------------------
// EyudiOS Dosya Sistemi Fonksiyonu: Dosya Silme (rm)
// ------------------------------------------------------------------------------
void deleteFile(const char* filePath) {
  if (!diskMounted) {
    Serial.println(F("⚠️ Disk monte edilmemis!"));
    return;
  }

  Serial.print(F("\n--- 🗑️ Dosya Siliniyor: "));
  Serial.print(filePath);
  Serial.println(F(" ---"));

  clearSerialBuffer();
  sendCmd(CMD_SET_FILE_NAME);
  CH375_UART.print(filePath);
  CH375_UART.write((uint8_t)0x00);
  delay(10);

  sendCmd(CMD_FILE_ERASE);
  uint8_t st = queryStatusInterrupt(2000);

  if (st == USB_INT_SUCCESS) {
    Serial.println(F("✅ Dosya basariyla silindi!"));
  } else {
    Serial.println(F("❌ Dosya silinemedi veya dosya bulunamadi."));
  }
}

// ------------------------------------------------------------------------------
// EyudiOS Disk Kapasite ve Bilgi Sorgusu (info / CMD_DISK_QUERY)
// ------------------------------------------------------------------------------
void printDiskInfo() {
  Serial.println(F("\n--- ℹ️ CH375B & Disk Durum Bilgisi ---"));
  Serial.print(F("  Hedef MCU         : ")); Serial.println(F(BOARD_NAME));
  Serial.print(F("  Aktif Pinler      : RX=GPIO ")); Serial.print(rxPin);
  Serial.print(F(", TX=GPIO ")); Serial.println(txPin);
  Serial.print(F("  Baud Hizi         : ")); Serial.print(currentBaud); Serial.println(F(" Baud"));
  Serial.print(F("  Protokol On Eki   : ")); Serial.println(useHeaderPrefix ? F("0x57 0xAB Aktif") : F("Dogrudan Mod"));
  Serial.print(F("  Mount Durumu      : ")); Serial.println(diskMounted ? F("✅ Monte Edilmis") : F("❌ Bagli Degil"));

  if (diskMounted) {
    clearSerialBuffer();
    sendCmd(CMD_DISK_QUERY);
    uint8_t st = queryStatusInterrupt(2000);
    if (st == USB_INT_SUCCESS) {
      sendCmd(CMD_RD_USB_DATA);
      int len = readByteWithTimeout(200);
      if (len >= 8) {
        uint32_t totalSectors = ((uint32_t)readByteWithTimeout(100)) |
                                (((uint32_t)readByteWithTimeout(100)) << 8) |
                                (((uint32_t)readByteWithTimeout(100)) << 16) |
                                (((uint32_t)readByteWithTimeout(100)) << 24);
        uint32_t freeSectors = ((uint32_t)readByteWithTimeout(100)) |
                               (((uint32_t)readByteWithTimeout(100)) << 8) |
                               (((uint32_t)readByteWithTimeout(100)) << 16) |
                               (((uint32_t)readByteWithTimeout(100)) << 24);
        
        uint64_t totalMb = (uint64_t)totalSectors * 512 / (1024 * 1024);
        uint64_t freeMb = (uint64_t)freeSectors * 512 / (1024 * 1024);

        Serial.print(F("  Toplam Kapasite   : ")); Serial.print((uint32_t)totalMb); Serial.println(F(" MB"));
        Serial.print(F("  Bos Alan          : ")); Serial.print((uint32_t)freeMb); Serial.println(F(" MB"));
      }
    }
  }
}

// ------------------------------------------------------------------------------
// Menü ve Yardım Ekranı
// ------------------------------------------------------------------------------
void printHelp() {
  Serial.println(F("\n=================================================="));
  Serial.println(F("         CH375B TEST & DOSYA MOTORU MENÜSÜ        "));
  Serial.println(F("=================================================="));
  Serial.println(F("  [t]      -> İletişim Testi (Check Exist 0x55 / 0xA5)"));
  Serial.println(F("  [h]      -> USB Host Moduna Geç (0x06)"));
  Serial.println(F("  [m]      -> USB Flash Belleği Başlat ve Monte Et (Mount)"));
  Serial.println(F("  [l]      -> Kök Dizindeki Dosyaları Listele (ls)"));
  Serial.println(F("  [c]      -> /TEST.TXT Dosyasını Oku (cat)"));
  Serial.println(F("  [w]      -> /TEST.TXT Dosyası Yaz (write test)"));
  Serial.println(F("  [d]      -> /TEST.TXT Dosyasını Sil (rm)"));
  Serial.println(F("  [i]      -> Disk Bilgisi ve Kapasite Sorgula (info)"));
  Serial.println(F("  [p]      -> Pin Değiştir (GPIO 1/2 <-> GPIO 3/46)"));
  Serial.println(F("  [b]      -> Baud Hızı Değiştir (9600 <-> 115200)"));
  Serial.println(F("  [r]      -> CH375B Çipini Resetle (RESET_ALL)"));
  Serial.println(F("  [?]      -> Bu Menüyü Göster"));
  Serial.println(F("=================================================="));
  Serial.print(F("Komut girin (Aktif Pinler: RX="));
  Serial.print(rxPin);
  Serial.print(F(", TX="));
  Serial.print(txPin);
  Serial.print(F(" | Hız: "));
  Serial.print(currentBaud);
  Serial.println(F(" Baud):\n"));
}

// ------------------------------------------------------------------------------
// SETUP
// ------------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(1200);

  Serial.println(F("\n\n=================================================="));
  Serial.println(F("  🚀 EyudiOS ESP32-S3 CH375B STANDALONE SÜRÜCÜSÜ  "));
  Serial.print(F("  Hedef: "));
  Serial.println(F(BOARD_NAME));
  Serial.println(F("=================================================="));

  // 1. Varsayılan UART Portunu Başlat (GPIO 1 RX, GPIO 2 TX @ 9600 Baud)
  initUartPort(9600);

  // 2. CH375 Çipini Sıfırla
  Serial.println(F("CH375B Donanımsal Sıfırlama Gönderiliyor..."));
  sendCmd(CMD_RESET_ALL);
  delay(200);

  // 3. Otomatik Tarama ve Tanıma
  if (autoDetectCH375()) {
    // 4. Host Modunu Kur
    if (setHostMode()) {
      delay(200);
      // 5. USB Bellek Varsa Monte Et
      mountUsbDisk();
    }
  }

  printHelp();
}

// ------------------------------------------------------------------------------
// LOOP
// ------------------------------------------------------------------------------
void loop() {
  if (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n' || c == ' ') return;

    switch (c) {
      case 't':
      case 'T':
        Serial.println(F("\n[KOMUT] İletişim Testi Yürütülüyor..."));
        checkExistTest(0x55);
        checkExistTest(0xA5);
        checkExistTest(0x3C);
        break;

      case 'h':
      case 'H':
        setHostMode();
        break;

      case 'm':
      case 'M':
        mountUsbDisk();
        break;

      case 'l':
      case 'L':
        listDirectory("/*");
        break;

      case 'c':
      case 'C':
        readFileContent("/TEST.TXT");
        break;

      case 'w':
      case 'W':
        writeFileContent("/TEST.TXT", "Merhaba! EyudiOS ESP32-S3 CH375B Testi Basarili!\r\n");
        break;

      case 'd':
      case 'D':
        deleteFile("/TEST.TXT");
        break;

      case 'i':
      case 'I':
        printDiskInfo();
        break;

      case 'p':
      case 'P':
        #if defined(ESP32)
          if (rxPin == 1 && txPin == 2) {
            rxPin = 3;
            txPin = 46;
          } else {
            rxPin = 1;
            txPin = 2;
          }
          Serial.print(F("\n[PİN DEĞİŞTİRİLDİ] Yeni Pinler: RX=GPIO "));
          Serial.print(rxPin);
          Serial.print(F(", TX=GPIO "));
          Serial.println(txPin);
          initUartPort(currentBaud);
          autoDetectCH375();
        #else
          Serial.println(F("Bu özellik sadece ESP32 üzerinde aktiftir."));
        #endif
        break;

      case 'b':
      case 'B':
        if (currentBaud == 9600) {
          initUartPort(115200);
        } else {
          initUartPort(9600);
        }
        Serial.print(F("\n[BAUD DEĞİŞTİRİLDİ] Yeni Hız: "));
        Serial.print(currentBaud);
        Serial.println(F(" Baud"));
        autoDetectCH375();
        break;

      case 'r':
      case 'R':
        Serial.println(F("\n[KOMUT] Donanımsal Reset Gönderiliyor..."));
        sendCmd(CMD_RESET_ALL);
        delay(200);
        autoDetectCH375();
        break;

      case '?':
        printHelp();
        break;

      default:
        Serial.print(F("Bilinmeyen komut: '"));
        Serial.print(c);
        Serial.println(F("'. Menü için '?' yazın."));
        break;
    }
  }

  delay(10);
}
