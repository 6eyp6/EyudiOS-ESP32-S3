#include "Globals.h"
#include <esp_task_wdt.h>
#include "WadManager.h"
#include "DoomEngine.h"
#include "driver/temp_sensor.h"
#include "EyuMirrorService.h"
#include "RetroEngine.h"
#include "SysProfiler.h"

// ── Doom Engine App ───────────────────────────────────────
void openDoom(String wadPath) {
  logToFile("[DOOM-DEBUG] openDoom started");
  if (wadPath == "") wadPath = selectedWadPath;
  if (wadPath == "") wadPath = "/sd/doom1.wad"; // Default

  logToFile("[DOOM-DEBUG] Closing WAD...");
  // Release WadManager file handles so Doom can safely open the file
  wadMgr.closeWad();

  logToFile("[DOOM-DEBUG] Initializing eyeDoom...");
  if (!eyeDoom.init(wadPath)) {
      logToFile("[DOOM-DEBUG] eyeDoom init failed!");
      addSystemLog("[DOOM] Failed to initialize PrBoom");
      desktopMessage = "HATA: Doom baslatilamadi!";
      desktopNeedsRedraw = true;
      return;
  }
  logToFile("[DOOM-DEBUG] eyeDoom init succeeded. Setting flags...");
  showDoom = true;
  doomWadLoaded = true;
  currentApp = "Doom";
  desktopNeedsRedraw = true;
  logToFile("[DOOM-DEBUG] openDoom finished");
}

void closeDoom() {
  showDoom = false;
  doomWadLoaded = false;
  doom_mouse_dx = 0;
  doom_mouse_dy = 0;
  doom_mouse_buttons = 0;
  currentApp = "";
  eyeDoom.stop();
  desktopNeedsRedraw = true;
}

// --- Key Repeat Logic for Apps (Continuous polling for held keys) ---
static uint32_t lastAppRepeatTick = 0;
static uint8_t repeatingAppHID = 0xFF;

void processAppRepeatingKeys() {
  if (!heldKeys) return; 

  uint32_t now = millis();
  uint8_t currentHID = 0xFF;

  // Priority: Backspace, Arrows
  if      (heldKeys[0x2A]) currentHID = 0x2A; // Backspace
  else if (heldKeys[0x52]) currentHID = 0x52; // Up
  else if (heldKeys[0x51]) currentHID = 0x51; // Down
  else if (heldKeys[0x50]) currentHID = 0x50; // Left
  else if (heldKeys[0x4F]) currentHID = 0x4F; // Right

  if (currentHID == 0xFF) {
    repeatingAppHID = 0xFF;
    return;
  }

  // If this is the start of a press or a key switch
  if (currentHID != repeatingAppHID) {
    repeatingAppHID = currentHID;
    lastAppRepeatTick = now + 400; // Initial Delay Period (400ms)
    return;
  }

  // If initial delay has passed, tick at high frequency
  if (now >= lastAppRepeatTick) {
    lastAppRepeatTick = now + 50; // Repeat Interval (50ms = 20Hz)
    
    ParsedKey pk;
    pk.printableChar=0; pk.isShift=false; pk.isCtrl=false; pk.isAlt=false; pk.isCmd=false;
    pk.normalizedKey = ""; 
    pk.isBackspace = (currentHID == 0x2A);
    pk.isArrow = (currentHID >= 0x4F && currentHID <= 0x52);
    pk.isEnter = false; pk.isEscape = false;
    if (pk.isArrow) pk.arrowDirection = (currentHID == 0x52 ? 0 : currentHID == 0x51 ? 1 : currentHID == 0x50 ? 2 : 3);
    
    // Explicitly handle repeat-friendly actions
    if (showEyuditor)      handleEyuditorInputKey(pk);
    else if (showEsdos)    handleEsdosInputKey(pk);
    else if (showFileManager) handleFileManagerInputKey(pk);
  }
}

void renderDoomFrame() {
  if (!showDoom) return;

  static uint32_t lastDoomUpdate = 0;
  uint32_t now = millis();
  float dt = (now - lastDoomUpdate) / 1000.0f;
  if (dt > 0.1f) dt = 0.1f;
  lastDoomUpdate = now;

  eyeDoom.update(dt);
}

void handleDoomInput(ParsedKey key) {
  // Escape key is passed to PrBoom's event loop to open Doom's menu.
  // F10 key acts as the emergency exit to return to EsDOS/Desktop.
  if (key.normalizedKey == "F10" || key.normalizedKey == "f10") {
    closeDoom();
  }
  // F11 toggles fullscreen / small window
  if (key.normalizedKey == "F11" || key.normalizedKey == "f11") {
    eyeDoom.toggleFullscreen();
  }
}

float getChipTemperature() {
    static float cachedTemp = 42.0f;
    static unsigned long lastTempRead = 0;
    if (lastTempRead != 0 && (millis() - lastTempRead < 2000)) {
        return cachedTemp;
    }
    lastTempRead = millis();

    temp_sensor_config_t temp_sensor = TSENS_CONFIG_DEFAULT();
    temp_sensor.dac_offset = TSENS_DAC_L2;
    temp_sensor_set_config(temp_sensor);
    temp_sensor_start();
    
    uint32_t tsens_out = 0;
    temp_sensor_read_raw(&tsens_out);
    temp_sensor_stop();
    
    // Basit bir donusturme (yaklasik)
    cachedTemp = (float)tsens_out * 0.1f + 10.0f;
    return cachedTemp;
}

// ============================================================
// === FILE MANAGER ==========================================
// ============================================================

// File Manager motoru src/FileManager.cpp dosyasina tasindi.

// Eyuditor içeriğini kaydet (filePath ile)
void saveFile(String filePath) {
  if (!sdCardPresent && !usbPresent) return;
  File file = SD.open(filePath, FILE_WRITE);
  if (file) {
    for (int i = 0; i < eyuditorLineCount; i++) file.println(eyuLines[i]);
    file.close();
    desktopMessage = "Kaydedildi: " + filePath;
    scanFiles();
    fileManagerNeedsRedraw = true;
  }
}


// ============================================================
// === ESDOS SHELL ===========================================
// ============================================================

void addEsdosOutput(String line) {
  if (esdosOutputCount < MAX_ESDOS_OUTPUT) esdosOutput[esdosOutputCount++] = line;
  else {
    for (int i = 0; i < MAX_ESDOS_OUTPUT - 1; i++) esdosOutput[i] = esdosOutput[i+1];
    esdosOutput[MAX_ESDOS_OUTPUT - 1] = line;
  }
  esdosNeedsRedraw = true;
}

// Yardımcı: tam yol
String esdosFullPath(String p) {
  if (p.length() == 0) return esdosCurrentPath;
  if (p.startsWith("/sd/")) p = p.substring(3);
  else if (p.startsWith("sd/")) p = p.substring(2);
  else if (p == "/sd" || p == "sd") p = "/";
  if (p.startsWith("/") || p.startsWith("http://") || p.startsWith("https://")) return p;
  return esdosCurrentPath + p;
}

void executeEsdosCommand(String cmd) {
  cmd.trim();
  if (cmd.length() == 0) { addEsdosOutput(""); return; }

  // Geçmiş
  if (esdosHistoryCount < 10) esdosHistory[esdosHistoryCount++] = cmd;
  else { for (int i = 0; i < 9; i++) esdosHistory[i] = esdosHistory[i+1]; esdosHistory[9] = cmd; }
  esdosHistoryIndex = esdosHistoryCount;

  addEsdosOutput(esdosCurrentPath + "> " + cmd);

  // Komut + parametreyi ayır
  int sp = cmd.indexOf(' ');
  String c = (sp == -1) ? cmd : cmd.substring(0, sp); c.toLowerCase();
  String p = (sp == -1) ? "" : cmd.substring(sp + 1); p.trim();
  
  // Tırnak işareti soyma: "dosya adi" -> dosya adi
  auto stripQuotes = [](String s) -> String {
    s.trim();
    if (s.startsWith("\"") && s.endsWith("\"") && s.length() >= 2)
      return s.substring(1, s.length() - 1);
    return s;
  };
  p = stripQuotes(p);

  // ── Dosya sistemi ──────────────────────────────────────────
  if (c == "ls" || c == "dir") {
    String path = p.length() > 0 ? esdosFullPath(p) : esdosCurrentPath;
    String openPath = path;
    if (openPath.length() > 1 && openPath.endsWith("/")) openPath.remove(openPath.length()-1);
    if (openPath.length() == 0) openPath = "/";
    File r = SD.open(openPath);
    if (!r || !r.isDirectory()) { addEsdosOutput("Hata: klasor acilamadi: " + openPath); return; }
    int count = 0;
    while (count < 30) {
      File e = r.openNextFile();
      if (!e) break;
      String nm = String(e.name());
      int sl = nm.lastIndexOf('/');
      if (sl >= 0) nm = nm.substring(sl + 1);
      addEsdosOutput( (e.isDirectory() ? "[DIR]  " : "[FILE] ") + nm
                     + (e.isDirectory() ? "" : "  (" + String(e.size()) + " B)") );
      e.close(); count++;
    }
    r.close();
    addEsdosOutput("--- " + String(count) + " eleman ---");

  } else if (c == "cd") {
      if (p == ".." || p.length() == 0 || p == "/") {
        if (p == "/") esdosCurrentPath = "/";
        else {
          int ls = esdosCurrentPath.lastIndexOf('/', esdosCurrentPath.length() - 2);
          esdosCurrentPath = (ls >= 0) ? esdosCurrentPath.substring(0, ls+1) : "/";
        }
        addEsdosOutput(esdosCurrentPath);
      } else {
        String np = esdosFullPath(p);
        if (!np.endsWith("/")) np += "/";
        File d = SD.open(np);
        if (d && d.isDirectory()) { 
          esdosCurrentPath = np; 
          addEsdosOutput(esdosCurrentPath); 
        } else {
          // Sondaki / olmadan dene (bazı SD lib farkları için)
          if (np.endsWith("/")) np.remove(np.length()-1);
          d = SD.open(np);
          if (d && d.isDirectory()) {
            esdosCurrentPath = np + "/";
            addEsdosOutput(esdosCurrentPath);
          } else addEsdosOutput("Hata: Dizin bulunamadi: " + p);
        }
        if (d) d.close();
      }

  } else if (c == "pwd") {
    addEsdosOutput(esdosCurrentPath);

  } else if (c == "cat" || c == "type") {
    // Dosyayı ekrana yaz
    String path = esdosFullPath(p);
    File f = SD.open(path);
    if (!f || f.isDirectory()) { addEsdosOutput("Dosya bulunamadi: " + p); return; }
    int lines = 0;
    String line;
    while (f.available() && lines < 20) {
      char ch = f.read();
      if (ch == '\n' || ch == '\r') {
        if (line.length() > 0 || ch == '\n') { addEsdosOutput(line); line = ""; lines++; }
      } else line += ch;
    }
    if (line.length() > 0) addEsdosOutput(line);
    if (f.available()) addEsdosOutput("... (truncated)");
    f.close();

  } else if (c == "head") {
    // İlk N satır
    int n = 5;
    String path = esdosCurrentPath + p;
    if (p.indexOf(' ') != -1) {
      n = p.substring(0, p.indexOf(' ')).toInt();
      path = esdosFullPath(p.substring(p.indexOf(' ') + 1));
    } else path = esdosFullPath(p);
    File f = SD.open(path);
    if (!f) { addEsdosOutput("Bulunamadi: " + p); return; }
    int cnt = 0; String ln;
    while (f.available() && cnt < n) {
      char ch = f.read();
      if (ch == '\n') { addEsdosOutput(ln); ln = ""; cnt++; }
      else if (ch != '\r') ln += ch;
    }
    f.close();

  } else if (c == "touch" || c == "mk") {
    // Boş dosya oluştur
    String path = esdosFullPath(p);
    File f = SD.open(path, FILE_WRITE);
    if (f) { f.close(); addEsdosOutput("Olusturuldu: " + p); }
    else addEsdosOutput("Olusturulamadi!");

  } else if (c == "mkdir") {
    String path = esdosFullPath(p);
    bool ok = SD.mkdir(path);
    addEsdosOutput(ok ? "Klasor olusturuldu." : "Hata (zaten var?)");

  } else if (c == "rm" || c == "del") {
    String path = esdosFullPath(p);
    bool ok = SD.remove(path);
    addEsdosOutput(ok ? "Silindi: " + p : "Silinemedi!");

  } else if (c == "rmdir") {
    String path = esdosFullPath(p);
    bool ok = SD.rmdir(path);
    addEsdosOutput(ok ? "Klasor silindi." : "Silinemedi (bos olmayabilir).");

  } else if (c == "cp" || c == "copy") {
    int sep = p.indexOf(' ');
    if (sep == -1) { addEsdosOutput("Kullanim: cp <kaynak> <hedef>"); return; }
    String src = esdosFullPath(p.substring(0, sep));
    String dst = esdosFullPath(p.substring(sep+1));
    File s = SD.open(src), d = SD.open(dst, FILE_WRITE);
    if (s && d) { while(s.available()) d.write(s.read()); addEsdosOutput("Kopyalandi."); }
    else addEsdosOutput("Kopyalama hatasi!");
    if (s) s.close(); if (d) d.close();

  } else if (c == "mv" || c == "move" || c == "ren") {
    int sep = p.indexOf(' ');
    if (sep == -1) { addEsdosOutput("Kullanim: mv <kaynak> <hedef>"); return; }
    String src = esdosFullPath(p.substring(0, sep));
    String dst = esdosFullPath(p.substring(sep+1));
    bool ok = SD.rename(src, dst);
    addEsdosOutput(ok ? "Tasindi / yeniden adlandirildi." : "Hata!");

  } else if (c == "size" || c == "fsize") {
    String path = esdosFullPath(p);
    File f = SD.open(path);
    if (f) { addEsdosOutput(p + ": " + String(f.size()) + " B"); f.close(); }
    else addEsdosOutput("Bulunamadi.");

  } else if (c == "df") {
    // SD kart boşluk bilgisi (yaklaşık)
    if (sdCardPresent) {
      uint64_t total = SD.totalBytes(), used = SD.usedBytes();
      char buf[60];
      snprintf(buf, sizeof(buf), "Toplam: %llu KB  Kullanilan: %llu KB",
               total/1024, used/1024);
      addEsdosOutput(String(buf));
    } else if (usbPresent) {
      uint64_t total = CH375FS.totalBytes(), used = CH375FS.usedBytes();
      char buf[80];
      snprintf(buf, sizeof(buf), "USB Toplam: %llu MB  Kullanilan: %llu MB",
               total/(1024*1024), used/(1024*1024));
      addEsdosOutput(String(buf));
    } else addEsdosOutput("Hafiza birimi algilanamadi.");

  } else if (c == "sdinfo" || c == "storage") {
    SDInfoStruct info = EyuFS.getSDInfo();
    auto formatB = [](uint64_t bytes) -> String {
        if (bytes >= (1ULL << 30)) {
            float gb = (float)bytes / (1024.0f * 1024.0f * 1024.0f);
            return String(gb, 2) + " GB (" + String((uint64_t)(bytes / (1024 * 1024))) + " MB)";
        } else if (bytes >= (1ULL << 20)) {
            float mb = (float)bytes / (1024.0f * 1024.0f);
            return String(mb, 2) + " MB (" + String((uint64_t)(bytes / 1024)) + " KB)";
        } else if (bytes >= 1024) {
            float kb = (float)bytes / 1024.0f;
            return String(kb, 2) + " KB (" + String(bytes) + " B)";
        }
        return String(bytes) + " B";
    };

    addEsdosOutput("--- SD / DEPOLAMA DONANIM BILGISI ---");
    addEsdosOutput(" Baglanti Protokolu: " + info.mode);
    addEsdosOutput(" Kart / Medya Turu:  " + info.cardType);
    addEsdosOutput(" Otobus Frekansi:    " + String(info.frequencyHz / 1000000) + " MHz (" + String(info.frequencyHz) + " Hz)");
    addEsdosOutput(" Sektor / Blok:      " + String(info.sectorSize) + " Byte");
    addEsdosOutput(" Toplam Kapasite:    " + formatB(info.totalBytes));
    addEsdosOutput(" Kullanilan Alan:    " + formatB(info.usedBytes));
    addEsdosOutput(" Bos Depolama Alani: " + formatB(info.freeBytes));

  } else if (c == "sdmode") {
    if (p == "spi") {
        sdMode = 0; saveSettings();
        addEsdosOutput("SD Modu 'SPI' yapildi. Etkinlesmesi icin 'reboot' atin.");
    } else if (p == "sdmmc1") {
        sdMode = 1; saveSettings();
        addEsdosOutput("SD Modu 'SDMMC 1-Bit' yapildi. Etkinlesmesi icin 'reboot' atin.");
    } else if (p == "sdmmc4") {
        sdMode = 2; saveSettings();
        addEsdosOutput("SD Modu 'SDMMC 4-Bit' yapildi. Etkinlesmesi icin 'reboot' atin.");
    } else {
        addEsdosOutput("Kullanim: sdmode <spi | sdmmc1 | sdmmc4>");
    }

  } else if (c == "vgamode") {
    int mode = p.toInt();
    if (mode == 3 || mode == 8) {
        vgaBitMode = mode; saveSettings();
        addEsdosOutput("VGA Modu '" + String(vgaBitMode) + "-Bit' yapildi. Etkinlesmesi icin 'reboot' atin.");
    } else {
        addEsdosOutput("Kullanim: vgamode <3 | 8>");
    }

  } else if (c == "setpin") {
    int spIdx = p.indexOf(' ');
    if (spIdx != -1) {
        String pinName = p.substring(0, spIdx); pinName.toLowerCase();
        int pinVal = p.substring(spIdx + 1).toInt();
        if (pinName == "audio" || pinName == "sound") {
            audioPin = pinVal; saveSettings();
            addEsdosOutput("Audio PDM Pini GPIO " + String(audioPin) + " yapildi.");
        } else if (pinName == "cs") {
            sdPinCS = pinVal; saveSettings();
            addEsdosOutput("SD CS Pini GPIO " + String(sdPinCS) + " yapildi.");
        } else if (pinName == "sck" || pinName == "clk") {
            sdPinSCK = pinVal; saveSettings();
            addEsdosOutput("SD SCK Pini GPIO " + String(sdPinSCK) + " yapildi.");
        } else if (pinName == "mosi" || pinName == "cmd") {
            sdPinMOSI = pinVal; saveSettings();
            addEsdosOutput("SD MOSI Pini GPIO " + String(sdPinMOSI) + " yapildi.");
        } else if (pinName == "miso" || pinName == "d0") {
            sdPinMISO = pinVal; saveSettings();
            addEsdosOutput("SD MISO Pini GPIO " + String(sdPinMISO) + " yapildi.");
        } else {
            addEsdosOutput("Bilinmeyen pin. Desteklenen: audio, cs, sck, mosi, miso");
        }
        addEsdosOutput("NOT: Değişikliğin uygulanması için 'reboot' atın.");
    } else {
        addEsdosOutput("Kullanim: setpin <audio|cs|sck|mosi|miso> <gpio_num>");
    }

  } else if (c == "usbinfo") {
    if (usbPresent) {
      addEsdosOutput("CH375 USB Host: Bagli ve Monte Edilmis");
      uint64_t total = CH375FS.totalBytes(), used = CH375FS.usedBytes();
      char buf[80];
      snprintf(buf, sizeof(buf), "Kapasite: %llu MB | Dolu: %llu MB", total / (1024*1024), used / (1024*1024));
      addEsdosOutput(String(buf));
    } else {
      addEsdosOutput("CH375 USB Host: Bagli degil.");
    }

  } else if (c == "usbls") {
    if (!usbPresent) { addEsdosOutput("USB bellek takili degil."); return; }
    CH375::CH375FileImpl dir = CH375FS.open("/", CH375::READ_ONLY);
    if (dir && dir.isDirectory()) {
      CH375::FileInfo info;
      while (dir.openNextFile(info)) {
        char buf[280];
        if (info.isDir) {
          snprintf(buf, sizeof(buf), "[DIR] %s", info.name);
        } else {
          snprintf(buf, sizeof(buf), "%s (%u Bytes)", info.name, (unsigned)info.size);
        }
        addEsdosOutput(String(buf));
      }
      dir.close();
    } else {
      addEsdosOutput("Dosya bulunamadi veya listelenemedi.");
    }

  } else if (c == "usbcat") {
    if (!usbPresent) { addEsdosOutput("USB bellek takili degil."); return; }
    if (p.length() == 0) { addEsdosOutput("Kullanim: usbcat <dosya>"); return; }
    String path = p;
    if (!path.startsWith("/")) path = "/" + path;
    CH375::CH375FileImpl file = CH375FS.open(path, CH375::READ_ONLY);
    if (file) {
      uint8_t buffer[64];
      while (file.available()) {
        int readBytes = file.read(buffer, sizeof(buffer));
        if (readBytes <= 0) break;
        String line = "";
        for (int i = 0; i < readBytes; i++) {
          line += (char)buffer[i];
        }
        addEsdosOutput(line);
      }
      file.close();
    } else {
      addEsdosOutput("Dosya acilamadi.");
    }

  } else if (c == "usbrm") {
    if (!usbPresent) { addEsdosOutput("USB bellek takili degil."); return; }
    if (p.length() == 0) { addEsdosOutput("Kullanim: usbrm <dosya>"); return; }
    String path = p;
    if (!path.startsWith("/")) path = "/" + path;
    if (CH375FS.remove(path)) {
      addEsdosOutput("Silindi: " + path);
    } else {
      addEsdosOutput("Silme hatasi!");
    }

  // ── EyuMirror PC Ekran Yansıtma & Kontrol ──────────────────
  } else if (c == "mirror" || c == "eyumirror") {
    String p1 = "";
    String p2 = "";
    int spIdx = p.indexOf(' ');
    if (spIdx != -1) {
      p1 = p.substring(0, spIdx);
      p2 = p.substring(spIdx + 1);
      p1.trim();
      p2.trim();
    } else {
      p1 = p;
      p1.trim();
    }

    if (p1 == "status") {
      addEsdosOutput("=== EyuMirror Durumu ===");
      addEsdosOutput("UART (Serial): " + String(isEyuMirrorSerialActive() ? "AKTIF (2000000 Baud)" : "PASIF (115200 Baud)") + 
                     " | Acilista: " + (mirrorAutoStartUart ? "ON" : "OFF"));
      String tcpState = "PASIF";
      if (isEyuMirrorTcpActive()) {
        tcpState = "AKTIF (Istemci Bagli)";
      } else if (isEyuMirrorTcpServerRunning()) {
        tcpState = "DINLIYOR (Port: " + String(mirrorTcpPort) + ")";
      }
      addEsdosOutput("Wi-Fi TCP: " + tcpState + " | Acilista: " + (mirrorAutoStartTcp ? "ON" : "OFF"));
      if (WiFi.status() == WL_CONNECTED) {
        addEsdosOutput("  IP: " + WiFi.localIP().toString() + " | Port: " + String(mirrorTcpPort));
      } else {
        addEsdosOutput("  Wi-Fi: Bagli degil");
      }
    } else if (p1 == "uart") {
      if (p2 == "on" || p2 == "start" || p2 == "1") {
        startEyuMirror();
        addEsdosOutput("EyuMirror UART: AKTIF! (2000000 Baud).");
      } else if (p2 == "off" || p2 == "stop" || p2 == "0") {
        stopEyuMirror();
        addEsdosOutput("EyuMirror UART: Durduruldu (115200 Baud).");
      } else {
        addEsdosOutput("Kullanim: mirror uart <on|off>");
        addEsdosOutput("Mevcut Durum: " + String(isEyuMirrorSerialActive() ? "AKTIF" : "PASIF"));
      }
    } else if (p1 == "tcp") {
      if (p2 == "on" || p2 == "start" || p2 == "1") {
        startEyuMirrorTcp();
        addEsdosOutput("EyuMirror TCP: AKTIF! (Port: " + String(mirrorTcpPort) + ").");
        if (WiFi.status() == WL_CONNECTED) {
          addEsdosOutput("IP: " + WiFi.localIP().toString());
        } else {
          addEsdosOutput("Uyari: Wi-Fi henuz bagli degil.");
        }
      } else if (p2 == "off" || p2 == "stop" || p2 == "0") {
        stopEyuMirrorTcp();
        addEsdosOutput("EyuMirror TCP: Durduruldu.");
      } else {
        addEsdosOutput("Kullanim: mirror tcp <on|off>");
        addEsdosOutput("Mevcut Durum: " + String(isEyuMirrorTcpActive() ? "AKTIF (Bagli)" : (isEyuMirrorTcpServerRunning() ? "DINLIYOR" : "PASIF")));
      }
    } else if (p1 == "on" || p1 == "start" || p1 == "1") {
      startEyuMirror();
      startEyuMirrorTcp();
      addEsdosOutput("EyuMirror: Hem UART hem TCP baslatildi.");
      if (WiFi.status() == WL_CONNECTED) {
        addEsdosOutput("Wi-Fi IP: " + WiFi.localIP().toString() + " | Port: " + String(mirrorTcpPort));
      }
    } else if (p1 == "off" || p1 == "stop" || p1 == "0") {
      stopEyuMirror();
      stopEyuMirrorTcp();
      addEsdosOutput("EyuMirror: Hem UART hem TCP durduruldu.");
    } else if (p1 == "autostart" || p1 == "auto") {
      String subTarget = "";
      String subVal = "";
      int subSp = p2.indexOf(' ');
      if (subSp != -1) {
        subTarget = p2.substring(0, subSp);
        subVal = p2.substring(subSp + 1);
        subTarget.trim();
        subVal.trim();
      } else {
        subVal = p2;
        subVal.trim();
      }

      bool turnOn = (subVal == "on" || subVal == "1" || subVal == "true" || subVal == "acik");
      bool turnOff = (subVal == "off" || subVal == "0" || subVal == "false" || subVal == "kapali");

      if (subTarget == "uart") {
        if (turnOn || turnOff) {
          mirrorAutoStartUart = turnOn;
          saveSettings();
          addEsdosOutput("EyuMirror UART Otomatik Baslatma: " + String(turnOn ? "ACIK" : "KAPALI") + " (settings.json)");
        } else {
          addEsdosOutput("Kullanim: mirror autostart uart <on|off>");
        }
      } else if (subTarget == "tcp") {
        if (turnOn || turnOff) {
          mirrorAutoStartTcp = turnOn;
          saveSettings();
          addEsdosOutput("EyuMirror TCP Otomatik Baslatma: " + String(turnOn ? "ACIK" : "KAPALI") + " (settings.json)");
        } else {
          addEsdosOutput("Kullanim: mirror autostart tcp <on|off>");
        }
      } else if (turnOn || turnOff) {
        mirrorAutoStartUart = turnOn;
        mirrorAutoStartTcp = turnOn;
        saveSettings();
        addEsdosOutput("EyuMirror (UART & TCP) Otomatik Baslatma: " + String(turnOn ? "ACIK" : "KAPALI") + " (settings.json)");
      } else {
        addEsdosOutput("EyuMirror Otomatik Baslatma (settings.json):");
        addEsdosOutput("  UART: " + String(mirrorAutoStartUart ? "ACIK" : "KAPALI"));
        addEsdosOutput("  TCP:  " + String(mirrorAutoStartTcp ? "ACIK" : "KAPALI"));
        addEsdosOutput("Kullanim:");
        addEsdosOutput("  mirror autostart uart <on|off>");
        addEsdosOutput("  mirror autostart tcp <on|off>");
        addEsdosOutput("  mirror autostart <on|off>");
      }
    } else if (p1 == "port") {
      int newPort = p2.toInt();
      if (newPort > 0 && newPort <= 65535) {
        mirrorTcpPort = (uint16_t)newPort;
        saveSettings();
        addEsdosOutput("EyuMirror TCP Portu: " + String(mirrorTcpPort) + " (settings.json)");
      } else {
        addEsdosOutput("Mevcut Port: " + String(mirrorTcpPort));
        addEsdosOutput("Kullanim: mirror port <1-65535>");
      }
    } else {
      addEsdosOutput("=== EyuMirror Kullanim ===");
      addEsdosOutput("  mirror uart <on|off>       - USB Seri yansitma");
      addEsdosOutput("  mirror tcp <on|off>        - Wi-Fi TCP yansitma");
      addEsdosOutput("  mirror <on|off>            - UART ve TCP'yi baslat/durdur");
      addEsdosOutput("  mirror status              - Detayli durum ve IP bilgisi");
      addEsdosOutput("  mirror autostart uart <on|off> - UART acilista baslat (settings.json)");
      addEsdosOutput("  mirror autostart tcp <on|off>  - TCP acilista baslat (settings.json)");
      addEsdosOutput("  mirror port <port>         - TCP dinleme portunu ayarla");
    }


  // ── Script çalıştır ───────────────────────────────────────
  } else if (c == "run") {
    if (p.length() == 0) { addEsdosOutput("Kullanim: run <dosya.eyu> [-fps] [-debug]"); return; }
    
    bool showFPS = p.indexOf("-fps") != -1;
    bool showDebug = p.indexOf("-debug") != -1;
    String file = p; 
    file.replace("-fps", ""); 
    file.replace("-debug", ""); 
    file.trim();
    if (!file.endsWith(".eyu")) file += ".eyu";
    
    String fullPath = esdosFullPath(file);
    if (!SD.exists(fullPath)) {
      if (SD.exists("/scripts/" + file)) fullPath = "/scripts/" + file;
    }
    
    if (SD.exists(fullPath)) {
      String msg = "Baslatiliyor: " + file;
      if (showFPS) msg += " (FPS)";
      if (showDebug) msg += " (Debug)";
      addEsdosOutput(msg);
      
      vmShowFps = showFPS;
      vmDebugActive = showDebug;
      runEyuScript(fullPath);
    } else {
      addEsdosOutput("Hata: dosya bulunamadi: " + file);
    }

  } else if (c == "sdreset" || c == "sdretry" || c == "sd") {
    addEsdosOutput("SD kart yeniden deneniyor...");
    retrySDCard();
    addEsdosOutput(sdCardPresent ? "SD Kart Baglandi OK!" : "SD Kart Baglanti Hatasi!");

  } else if (c == "sdmode") {
    if (p.length() > 0) {
      String modeInput = p;
      modeInput.toLowerCase(); modeInput.trim();
      if (modeInput == "spi" || modeInput == "0") sdMode = 0;
      else if (modeInput == "sdmmc1" || modeInput == "1" || modeInput == "sdmmc") sdMode = 1;
      else if (modeInput == "sdmmc4" || modeInput == "2" || modeInput == "4bit") sdMode = 2;
      else {
        addEsdosOutput("Gecersiz mod! (spi/0, sdmmc1/1, sdmmc4/2)");
        return;
      }
      saveSettings();
      const char* modeNames[] = {"SPI", "SDMMC 1-Bit", "SDMMC 4-Bit"};
      addEsdosOutput("SD Modu " + String(modeNames[sdMode]) + " olarak ayarlandi. Yeniden deneniyor...");
      retrySDCard();
      addEsdosOutput(sdCardPresent ? "SD Kart Baglandi OK!" : "SD Kart Baglanti Hatasi!");
    } else {
      const char* modeNames[] = {"SPI", "SDMMC 1-Bit", "SDMMC 4-Bit"};
      addEsdosOutput("Mevcut SD Modu: " + String(modeNames[sdMode]));
      addEsdosOutput("Kullanim: sdmode <spi|sdmmc1|sdmmc4>");
    }

  } else if (c == "edit" || c == "open") {
    String path = esdosFullPath(p);
    openEyuditor(path);
    showEsdos = false;

  } else if (c == "retro" || c == "gb") {
    if (p == "audio" || p == "sound") {
      addEsdosOutput(String("Retro Ses Cikisi: ") + (retroUseI2S ? "I2S DAC (16-Bit Stereo)" : "Buzzer (PWM - GPIO " + String(buzzerPin) + ") [Varsayilan]"));
      addEsdosOutput("Degistirmek icin: retro audio buzzer | retro audio i2s");
      return;
    } else if (p == "audio buzzer" || p == "sound buzzer") {
      retroUseI2S = false;
      addEsdosOutput("Retro Ses Cikisi: BUZZER (Varsayilan) olarak ayarlandi.");
      return;
    } else if (p == "audio i2s" || p == "sound i2s") {
      retroUseI2S = true;
      addEsdosOutput("Retro Ses Cikisi: I2S DAC olarak ayarlandi.");
      return;
    }
    String path = (p.length() > 0) ? esdosFullPath(p) : "";
    showEsdos = false;
    currentApp = "";
    openRetro(path);

  } else if (c == "fm" || c == "files") {
    showEsdos = false;
    currentApp = "";
    openFileManager(p.length() > 0 ? p : esdosCurrentPath);

  // ── Sistem & Bellek Profiler ────────────────────────────────
  } else if (c == "mem" || c == "free") {
    if (p == "sram" || p == "detailed" || p == "full" || p == "harita") {
      auto lines = SysProfiler::getSramReportLines();
      for (const auto &l : lines) addEsdosOutput(l);
    } else if (p == "tasks" || p == "ps") {
      auto lines = SysProfiler::getTaskMonitorLines();
      for (const auto &l : lines) addEsdosOutput(l);
    } else if (p == "cpu" || p == "top") {
      auto lines = SysProfiler::getCpuLoadLines();
      for (const auto &l : lines) addEsdosOutput(l);
    } else if (p == "psram") {
      auto lines = SysProfiler::getPsramReportLines();
      for (const auto &l : lines) addEsdosOutput(l);
    } else if (p == "subsys") {
      auto lines = SysProfiler::getSubsystemMemoryLines();
      for (const auto &l : lines) addEsdosOutput(l);
    } else {
      // Hızlı Özet
      uint32_t sramTotal = heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
      uint32_t sramFree  = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
      uint32_t sramMin   = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
      uint32_t sramMax   = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
      
      uint32_t psramTotal = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
      uint32_t psramFree  = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
      uint32_t psramMin   = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
      uint32_t psramMax   = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);

      addEsdosOutput("--- INTERNAL SRAM ---");
      addEsdosOutput("Total: " + String(sramTotal/1024) + " KB | Free: " + String(sramFree/1024) + " KB");
      addEsdosOutput("MinFree: " + String(sramMin/1024) + " KB | MaxBlk: " + String(sramMax/1024) + " KB");
      
      if (psramTotal > 0) {
        addEsdosOutput("--- EXTERNAL PSRAM ---");
        addEsdosOutput("Total: " + String(psramTotal/1024) + " KB | Free: " + String(psramFree/1024) + " KB");
        addEsdosOutput("MinFree: " + String(psramMin/1024) + " KB | MaxBlk: " + String(psramMax/1024) + " KB");
      } else {
        addEsdosOutput("--- NO PSRAM DETECTED ---");
      }
      addEsdosOutput("-> Komutlar: sram, tasks, cpu, psram, subsys, sysinfo");
    }

  } else if (c == "sram") {
    auto lines = SysProfiler::getSramReportLines();
    for (const auto &l : lines) addEsdosOutput(l);

  } else if (c == "tasks" || c == "ps") {
    auto lines = SysProfiler::getTaskMonitorLines();
    for (const auto &l : lines) addEsdosOutput(l);

  } else if (c == "top" || c == "cpu") {
    auto lines = SysProfiler::getCpuLoadLines();
    for (const auto &l : lines) addEsdosOutput(l);

  } else if (c == "psram") {
    auto lines = SysProfiler::getPsramReportLines();
    for (const auto &l : lines) addEsdosOutput(l);

  } else if (c == "subsys") {
    auto lines = SysProfiler::getSubsystemMemoryLines();
    for (const auto &l : lines) addEsdosOutput(l);

  } else if (c == "sysinfo" || c == "profiler") {
    auto l1 = SysProfiler::getSramReportLines();
    for (const auto &l : l1) addEsdosOutput(l);
    auto l2 = SysProfiler::getCpuLoadLines();
    for (const auto &l : l2) addEsdosOutput(l);
    auto l3 = SysProfiler::getTaskMonitorLines();
    for (const auto &l : l3) addEsdosOutput(l);
    auto l4 = SysProfiler::getPsramReportLines();
    for (const auto &l : l4) addEsdosOutput(l);
    auto l5 = SysProfiler::getSubsystemMemoryLines();
    for (const auto &l : l5) addEsdosOutput(l);
    SysProfiler::logAllToLogcat();

  } else if (c == "uptime") {
    uint32_t s = millis() / 1000;
    char buf[30]; snprintf(buf, sizeof(buf), "%02d:%02d:%02d", s/3600, (s%3600)/60, s%60);
    addEsdosOutput("Uptime: " + String(buf));

  } else if (c == "temp" || c == "temperature") {
    float t = getChipTemperature();
    addEsdosOutput("Cip Sicakligi: " + String(t, 1) + " C");

  } else if (c == "ver" || c == "version") {
    addEsdosOutput(EYUDIOS_FULL_VERSION " - " ESDOS_FULL_NAME);
    addEsdosOutput(EYUSCRIPT_FULL_NAME " | " WEBBROWSER_FULL_NAME);
    addEsdosOutput("ESP32-S3 @ " + String(ESP.getCpuFreqMHz()) + " MHz");

  } else if (c == "reset" || c == "reboot") {
    addEsdosOutput("Yeniden baslatiliyor...");
    delay(500); ESP.restart();

  // ── WiFi ──────────────────────────────────────────────────
  } else if (c == "wifi") {
    if (p == "status") {
      bool connected = (WiFi.status() == WL_CONNECTED);
      wifiConnected = connected;
      addEsdosOutput(connected
        ? "Bagli: " + WiFi.SSID() + " | IP: " + WiFi.localIP().toString()
        : "Bagli degil.");
    } else if (p == "off" || p == "disconnect") {
      WiFi.disconnect(true);
      vTaskDelay(pdMS_TO_TICKS(200));
      wifiConnected = false;
      addEsdosOutput("WiFi kesildi.");
    } else if (p == "scan") {
      addEsdosOutput("WiFi aglari taraniyor...");
      esdosNeedsRedraw = true;
      if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        drawEsdos(); videodisplay.show();
        xSemaphoreGiveRecursive(systemMutex);
      }
      
      WiFi.mode(WIFI_STA);
      WiFi.disconnect(false);
      vTaskDelay(pdMS_TO_TICKS(100));
      
      int n = WiFi.scanNetworks(false, true); // Async scan = false, show_hidden = true
      if (n <= 0) { 
        addEsdosOutput("Ag bulunamadi veya tarama zaman asimi!"); 
        vkbCallbackType = "";
      } else {
        wifiNetworkCount = 0;
        addEsdosOutput("--- " + String(n) + " Ag Bulundu ---");
        for (int i = 0; i < n && i < 15; i++) {
          wifiNetworks[i] = WiFi.SSID(i);
          wifiNetworkCount++;
          String sec = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN) ? "[ACIK]" : "[SIFRELI]";
          addEsdosOutput(String(i + 1) + ". " + WiFi.SSID(i) + " (" + String(WiFi.RSSI(i)) + " dBm) " + sec);
        }
        addEsdosOutput("---");
        addEsdosOutput("Baglanmak istediginiz ag numarasini girin (1-" + String(wifiNetworkCount) + "):");
        vkbCallbackType = "wifi_select_index";
        esdosCommand = ""; esdosCursorPos = 0;
      }
      WiFi.scanDelete();
    } else if (p.length() > 0 && isDigit(p[0])) {
      int idx = p.toInt() - 1;
      if (idx >= 0 && idx < wifiNetworkCount) {
        String targetSSID = wifiNetworks[idx];
        addEsdosOutput("Secilen Ag: " + targetSSID);
        addEsdosOutput("Sifreyi girin ve Enter'a basin:");
        vkbCallbackType = "wifi_inline";
        vkbCallbackParam = targetSSID;
        esdosCommand = ""; esdosCursorPos = 0;
      } else {
        addEsdosOutput("Gecersiz ag numarasi! (1-" + String(wifiNetworkCount) + ")");
      }
    } else if (p.indexOf(' ') != -1) {
      // wifi SSID pass — non-blocking spinner ile baglan
      int sp2 = p.indexOf(' ');
      String ssid = p.substring(0, sp2); ssid.replace("\"",""); ssid.trim();
      String pass = p.substring(sp2+1); pass.replace("\"",""); pass.trim();

      WiFi.mode(WIFI_STA);
      WiFi.disconnect(false);
      vTaskDelay(pdMS_TO_TICKS(100));
      WiFi.begin(ssid.c_str(), pass.c_str());
      addEsdosOutput("Baglaniliyor: " + ssid);
      esdosNeedsRedraw = true;

      // Spinner ile max 15 saniye bekle
      const char* spin = "|/-\\";
      int tick = 0;
      unsigned long t0 = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
        desktopMessage = String("WiFi... ") + spin[tick % 4];
        tick++; esdosNeedsRedraw = true;
        if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
          drawEsdos(); videodisplay.show();
          xSemaphoreGiveRecursive(systemMutex);
        }
        vTaskDelay(pdMS_TO_TICKS(300));
      }
      desktopMessage = "";
      if (WiFi.status() == WL_CONNECTED) {
        wifiConnected = true;
        currentSSID = ssid;
        wifiSSID = ssid; wifiPassword = pass;
        saveWiFiCredentials();
        blinkStatusLED(EYU_LED_GREEN, 2, 100);
        addEsdosOutput("Baglandi! IP: " + WiFi.localIP().toString());
      } else {
        wifiConnected = false;
        WiFi.disconnect(true);
        addEsdosOutput("HATA: Baglanamadi. SSID/sifre kontrol edin.");
      }
    } else {
      addEsdosOutput("wifi status|disconnect|scan|<SSID> <sifre>");
    }

  } else if (c == "ip") {
    addEsdosOutput(WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "Bagli degil.");

  } else if (c == "ping") {
    if (p.length() == 0) { addEsdosOutput("Kullanim: ping <host>"); return; }
    addEsdosOutput("Adrese paket gonderiliyor...");
    pingHost(p);
    addEsdosOutput(lastPingResult);

  } else if (c == "services") {
    currentApp = "Services";
    desktopNeedsRedraw = true;

  // ── HTTP ──────────────────────────────────────────────────
  } else if (c == "httpget") {
    if (!p.startsWith("http")) { addEsdosOutput("Kullanim: httpget <url>"); return; }
    // Gerçek WiFi durumu kontrolü
    if (WiFi.status() != WL_CONNECTED) {
      wifiConnected = false;
      addEsdosOutput("HATA: WiFi bagli degil! Once: wifi <ssid> <sifre>");
      return;
    }
    wifiConnected = true;
    // Non-blocking HTTP GET with spinner animation
    addEsdosOutput("Baglaniliyor: " + p.substring(0, 40));
    esdosNeedsRedraw = true;
    
    // Use a local struct to pass URL + result back
    struct HttpGetResult { String url; String result; bool done; };
    static HttpGetResult hgr;
    hgr.url = p; hgr.result = ""; hgr.done = false;
    
    xTaskCreatePinnedToCore([](void* pv) {
      HttpGetResult* r = (HttpGetResult*)pv;
      HTTPClient http; http.setTimeout(10000);
      http.begin(r->url);
      http.addHeader("User-Agent", EYUDIOS_USER_AGENT_SHORT);
      int code = http.GET();
      if (code == 200) {
        String body = http.getString();
        r->result = "HTTP 200 OK (" + String(body.length()) + " B)\n";
        // First 5 lines
        int idx = 0, nl = 0;
        while (idx < (int)body.length() && nl < 5) {
          int end = body.indexOf('\n', idx);
          if (end == -1) { r->result += body.substring(idx); break; }
          r->result += body.substring(idx, end) + "\n";
          idx = end + 1; nl++;
        }
      } else {
        const char* desc[] = {"","","","",
          "Gecersiz Istek","Yetkisiz","","Yasak","Bulunamadi","","","","","","",
          "Sunucu Hatasi","Kotu Gecit","Kullanılamiyor"};
        if (code == 404) r->result = "404 Sayfa Bulunamadi";
        else if (code == 403) r->result = "403 Erisim Engellendi";
        else if (code == -1) r->result = "Baglanti Kurulamadi";
        else if (code == -11) r->result = "Zaman Asimi";
        else r->result = "HTTP Hata: " + String(code);
      }
      http.end();
      r->done = true;
      vTaskDelete(NULL);
    }, "esdos_http", 8192, &hgr, 1, nullptr, 0);
    
    // Spinner loop (~10 saniye max, 500ms adim)
    const char* spin = "|/-\\";
    int tick = 0;
    unsigned long start = millis();
    while (!hgr.done && millis() - start < 12000) {
      desktopMessage = String("httpget... ") + spin[tick % 4];
      tick++; esdosNeedsRedraw = true;
      // Ekranı güncelle
      if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
        drawEsdos(); videodisplay.show();
        xSemaphoreGiveRecursive(systemMutex);
      }
      vTaskDelay(pdMS_TO_TICKS(300));
    }
    desktopMessage = "";
    // Sonuçları yaz
    if (hgr.done) {
      int idx = 0;
      while (idx < (int)hgr.result.length()) {
        int end = hgr.result.indexOf('\n', idx);
        if (end == -1) { addEsdosOutput(hgr.result.substring(idx)); break; }
        String ln = hgr.result.substring(idx, end);
        if (ln.length() > 0) addEsdosOutput(ln);
        idx = end + 1;
      }
    } else {
      addEsdosOutput("Zaman asimi (12s)!");
    }

  } else if (c == "httpget-save" || c == "wget") {
    // wget <url> <dosya>
    int sep = p.indexOf(' ');
    if (sep == -1) { addEsdosOutput("Kullanim: wget <url> <dosya>"); return; }
    String url = p.substring(0, sep), fp = esdosFullPath(p.substring(sep+1));
    addEsdosOutput("Indiriliyor: " + url.substring(0, 36));
    
    // Background download with spinner
    struct WgetResult { String url; String fp; String result; bool done; };
    static WgetResult wgr;
    wgr.url = url; wgr.fp = fp; wgr.result = ""; wgr.done = false;
    
    xTaskCreatePinnedToCore([](void* pv) {
      WgetResult* r = (WgetResult*)pv;
      HTTPClient http; http.setTimeout(15000);
      http.begin(r->url);
      int code = http.GET();
      if (code == 200) {
        if (sdCardPresent) {
          File f = SD.open(r->fp, FILE_WRITE);
          if (f) {
            WiFiClient* stream = http.getStreamPtr();
            uint8_t buf[256]; int total = 0;
            while (http.connected()) {
              int avail = stream->available();
              if (avail) {
                int rd = stream->readBytes(buf, min(avail, 256));
                f.write(buf, rd); total += rd;
              } else { vTaskDelay(1); }
              if (total > 500000) break; // 500KB limit
            }
            f.close();
            r->result = "Kaydedildi: " + r->fp + " (" + String(total) + " B)";
          } else r->result = "HATA: Dosya acilamadi: " + r->fp;
        } else r->result = "HATA: SD kart yok";
      } else {
        if (code == -1) r->result = "HATA: Baglanti kurulamadi";
        else r->result = "HATA: HTTP " + String(code);
      }
      http.end();
      r->done = true;
      vTaskDelete(NULL);
    }, "esdos_wget", 8192, &wgr, 1, nullptr, 0);
    
    const char* spin2 = "|/-\\";
    int tick2 = 0;
    unsigned long st2 = millis();
    while (!wgr.done && millis() - st2 < 30000) {
      desktopMessage = String("wget... ") + spin2[tick2 % 4];
      tick2++; esdosNeedsRedraw = true;
      if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
        drawEsdos(); videodisplay.show();
        xSemaphoreGiveRecursive(systemMutex);
      }
      vTaskDelay(pdMS_TO_TICKS(300));
    }
    desktopMessage = "";
    addEsdosOutput(wgr.done ? wgr.result : "Zaman asimi (30s)!");



  } else if (c == "wad") {
    int sp = p.indexOf(' ');
    String sub = (sp == -1) ? p : p.substring(0, sp);
    String param = (sp == -1) ? "" : p.substring(sp + 1);

    if (sub == "load") {
      if (param.length() == 0) { addEsdosOutput("Kullanim: wad load <path>"); return; }
      String full = esdosFullPath(param);
      if (wadMgr.openWad(full)) addEsdosOutput("WAD Yuklendi: " + full);
      else addEsdosOutput("WAD Yukleme Hatasi! (Magic error?)");
    } else if (sub == "info") {
      addEsdosOutput(wadMgr.getWadInfo());
    } else if (sub == "find") {
      int idx = wadMgr.findLump(param.c_str());
      if (idx != -1) {
        uint32_t s = wadMgr.getLumpSize(idx);
        addEsdosOutput("Bulundu: " + param + " (Index: " + String(idx) + ", Size: " + String(s) + " B)");
        void* data = wadMgr.getLumpData(idx);
        if (data) addEsdosOutput("-> PSRAM'e cekildi OK.");
      } else addEsdosOutput("Lump bulunamadi: " + param);
    } else if (sub == "close") {
      wadMgr.closeWad();
      addEsdosOutput("WAD Kapatildi.");
    } else {
      addEsdosOutput("wad load|info|find|close");
    }

  // ── Yardım ────────────────────────────────────────────────
  } else if (c == "runbg") {
    // Arkaplanda script calistir
    if (p.length() == 0) { addEsdosOutput("Kullanim: runbg <dosya.eyu>"); return; }
    String path = esdosFullPath(p);
    int slot = runBgScript(path);
    if (slot >= 0) {
      addEsdosOutput("BG[" + String(slot) + "] baslatildi: " + path);
    } else {
      addEsdosOutput("HATA: Tum BG slotlar dolu! (max " + String(MAX_BG_TASKS) + ")");
    }

  } else if (c == "bglist" || c == "bgs") {
    // Aktif bg task'lari listele
    bool any = false;
    for (int i = 0; i < MAX_BG_TASKS; i++) {
      if (bgTasks[i].active) {
        addEsdosOutput("BG[" + String(i) + "] " + bgTasks[i].filePath);
        any = true;
      }
    }
    if (!any) addEsdosOutput("Aktif BG task yok.");

  } else if (c == "killbg" || c == "bgkill") {
    // Bir BG task'ini durdur
    if (p.length() == 0) { addEsdosOutput("Kullanim: killbg <slot_no>"); return; }
    int slot = p.toInt();
    if (slot >= 0 && slot < MAX_BG_TASKS && bgTasks[slot].active) {
      stopBgScript(slot);
      addEsdosOutput("BG[" + String(slot) + "] durduruldu.");
    } else {
      addEsdosOutput("Gecersiz slot ya da slot aktif degil.");
    }

  } else if (c == "help") {
    int page = p.toInt();
    if (page <= 1) {
      addEsdosOutput("=== EsDOS Yardim [1/6] (Dosya & Depolama) ===");
      addEsdosOutput("ls / dir [yol]   - Dizin icerigini listele");
      addEsdosOutput("cd <yol|..>      - Dizin degistir | pwd");
      addEsdosOutput("cat/type/head    - Dosya icerigini oku");
      addEsdosOutput("mkdir/rmdir <ad> - Klasor olustur/sil");
      addEsdosOutput("rm/del/cp/mv     - Dosya sil/kopyala/tasi");
      addEsdosOutput("touch/mk <ad>    - Bos dosya olustur");
      addEsdosOutput("unzip <zip> <h>  - ZIP arşivi cikart");
      addEsdosOutput("sdinfo/sdmode    - SD detay & mod degistir (0-2)");
      addEsdosOutput("> help 2 (Sistem & Donanim)");
    } else if (page == 2) {
      addEsdosOutput("=== EsDOS Yardim [2/6] (Sistem & Donanim) ===");
      addEsdosOutput("run <f.eyu> [-fps]- Script calistir");
      addEsdosOutput("runbg/bglist/bgkill - Arkaplan scriptleri");
      addEsdosOutput("edit/open/fm     - Editor & Dosya Yoneticisi");
      addEsdosOutput("mem/sram/psram   - SRAM/PSRAM detayli harita");
      addEsdosOutput("tasks/cpu/subsys - Gorevler, CPU yuku & Modul RAM");
      addEsdosOutput("uptime/temp/ver  - Calisma suresi, sicaklik, surum");
      addEsdosOutput("setpin/vgamode   - Pin & VGA (3/8-bit) ayari");
      addEsdosOutput("grid/layout <0-2>- Masaustu duzeni (0-2)");
      addEsdosOutput("> help 3 (Ağ & İletişim)");
    } else if (page == 3) {
      addEsdosOutput("=== EsDOS Yardim [3/6] (Ağ & İletişim) ===");
      addEsdosOutput("wifi [scan|off]  - WiFi aglari & baglanti");
      addEsdosOutput("ip / ping <host> - IP adresi & ping atma");
      addEsdosOutput("httpget/wget <u >- HTTP oku / dosya indir");
      addEsdosOutput("udp [start|stop] - Uzaktan UDP loglama");
      addEsdosOutput("ftp/browse <url> - FTP Sunucu & Web Tarayici");
      addEsdosOutput("wss [connect|send]- WebSocket baglanti & mesaj");
      addEsdosOutput("> help 4 (USB & Çevre Birimleri)");
    } else if (page == 4) {
      addEsdosOutput("=== EsDOS Yardim [4/6] (USB & Çevre Birimleri) ===");
      addEsdosOutput("usbinfo/usbls/cat- CH375 USB Bellek komutlari");
      addEsdosOutput("usbrm <dosya>    - USB bellekten dosya sil");
      addEsdosOutput("mirror [uart|tcp|auto]- EyuMirror PC ekran yansitma & kontrol");
      addEsdosOutput("bt [scan|off|on] - Bluetooth tarama & baglanti");
      addEsdosOutput("pinmode <p> <m>  - Pin mod ayarla (IN/OUT/PULLUP)");
      addEsdosOutput("dw <p> <0|1>     - DigitalWrite (Pin L/H)");
      addEsdosOutput("dr <p> / ar <p>  - DigitalRead / AnalogRead pin");
      addEsdosOutput("> help 5 (Ses & Video Oynatici)");
    } else if (page == 5) {
      addEsdosOutput("=== EsDOS Yardim [5/6] (Ses & Video Oynatici) ===");
      addEsdosOutput("video play <f> [fps] - Video oynat (MJPEG/RAW/RGB)");
      addEsdosOutput("video status|stop|pause|resume - Video kontrol");
      addEsdosOutput("play <f>/radio   - Muzik & Internette Radyo");
      addEsdosOutput("audio stop|vol   - Ses seviyesi & durdur");
      addEsdosOutput("tone <hz> <ms>   - Bip / ton jeneratoru");
      addEsdosOutput("bmp <f> [x] [y]  - Resim yansit / tam ekran preview");
      addEsdosOutput("> help 6 (WAD/Doom & Loglama)");
    } else {
      addEsdosOutput("=== EsDOS Yardim [6/6] (WAD/Doom & Loglama) ===");
      addEsdosOutput("wad load|info|find- Doom WAD yonetimi");
      addEsdosOutput("debug <on|off>   - Serial debug log ac/kapat");
      addEsdosOutput("logmode <0-2>    - Log hedefi (0:Serial, 1:SD, 2:İkisi)");
      addEsdosOutput("logmode eyuscript- EyuVM detayli debug ac/kap");
      addEsdosOutput("wp <0-5|load f>  - Canli/Statik Duvar kagidi");
      addEsdosOutput("clear / cls      - EsDOS ekranini temizle");
    }

  } else if (c == "logmode" || c == "log") {
    String subCmd = p;
    subCmd.trim();
    if (subCmd.startsWith("eyuscript") || subCmd.startsWith("vm")) {
      int spaceIdx = subCmd.indexOf(' ');
      if (spaceIdx != -1) {
        String val = subCmd.substring(spaceIdx + 1);
        val.trim();
        val.toLowerCase();
        if (val == "true" || val == "1" || val == "on") {
          vmDebugActive = true;
        } else if (val == "false" || val == "0" || val == "off") {
          vmDebugActive = false;
        }
        saveSettings();
        addEsdosOutput("EyuVM Detayli Debug: " + String(vmDebugActive ? "ACIK (ON)" : "KAPALI (OFF)"));
      } else {
        addEsdosOutput("Mevcut EyuVM Debug: " + String(vmDebugActive ? "ACIK (ON)" : "KAPALI (OFF)"));
        addEsdosOutput("Kullanim: logmode eyuscript <true|false|1|0|on|off>");
      }
    } else if (p.length() > 0 && isDigit(p[0])) {
      logMode = constrain(p.toInt(), 0, 2);
      saveSettings();
      const char* modes[] = {"0: Serial (Seri Ekran)", "1: SD (/system_logs.txt)", "2: BOTH (Serial + SD)"};
      addEsdosOutput("Log Modu Ayarlandi: " + String(modes[logMode]));
    } else {
      const char* modes[] = {"0: Serial (Seri Ekran)", "1: SD (/system_logs.txt)", "2: BOTH (Serial + SD)"};
      addEsdosOutput("Mevcut Log Modu: " + String(modes[logMode]));
      addEsdosOutput("Mevcut EyuVM Debug: " + String(vmDebugActive ? "ACIK" : "KAPALI"));
      addEsdosOutput("Kullanim: logmode <0|1|2> veya logmode eyuscript <true|false>");
      addEsdosOutput("  0: Serial (Seri Ekran / USB)");
      addEsdosOutput("  1: SD Card (/system_logs.txt)");
      addEsdosOutput("  2: BOTH (Serial Ekran + SD Card)");
      addEsdosOutput("  eyuscript: EyuVM debug cikti modu");
    }

  } else if (c == "udp" || c == "udpservice") {
    if (p == "start" || p == "on") {
      startUdpLogService();
      addEsdosOutput("UDP Debug Servisi Core 0 uzerinde BASLATILDI (Port: " + String(udpLogPort) + ").");
    } else if (p == "stop" || p == "off") {
      stopUdpLogService();
      addEsdosOutput("UDP Debug Servisi KAPATILDI.");
    } else if (p.startsWith("port ")) {
      int newPort = p.substring(5).toInt();
      if (newPort > 0 && newPort < 65535) {
        udpLogPort = newPort;
        if (udpLogServiceRunning) {
          stopUdpLogService();
          startUdpLogService();
        }
        addEsdosOutput("UDP Portu " + String(udpLogPort) + " olarak degistirildi.");
      } else {
        addEsdosOutput("Gecersiz port numarasi!");
      }
    } else {
      addEsdosOutput("--- UDP DEBUG SERVISI BILGISI ---");
      addEsdosOutput(" Durum: " + String(udpLogServiceRunning ? "AKTIF (Core 0 Task)" : "KAPALI"));
      addEsdosOutput(" Port:  " + String(udpLogPort));
      addEsdosOutput(" WiFi:  " + String(wifiConnected ? WiFi.localIP().toString() : "Bagli Degil"));
      addEsdosOutput("Kullanim: udp <start | stop | port <num>>");
    }

  } else if (c == "debug") {
    if (p == "on" || p == "1") {
      debugMode = true;
      saveSettings();
      addEsdosOutput("Serial Debug modu ACILDI.");
    } else if (p == "off" || p == "0") {
      debugMode = false;
      saveSettings();
      addEsdosOutput("Serial Debug modu KAPATILDI.");
    } else {
      addEsdosOutput("Debug modu: " + String(debugMode ? "ACIK" : "KAPALI"));
      addEsdosOutput("Kullanim: debug <on|off>");
    }

  } else if (c == "logcat") {
    int page = 0;
    if (p == "1" || p == "status 1" || p == "list 1") page = 1;
    else if (p == "2" || p == "status 2" || p == "list 2") page = 2;

    if (p == "list" || p == "status" || p.length() == 0 || page > 0) {
      String status = getLogCategoriesStatus(page);
      int idx = 0;
      while (idx < (int)status.length()) {
        int end = status.indexOf('\n', idx);
        if (end == -1) { addEsdosOutput(status.substring(idx)); break; }
        String line = status.substring(idx, end);
        if (line.length() > 0) addEsdosOutput(line);
        idx = end + 1;
      }
      addEsdosOutput("Kullanim: logcat <kategori> <on|off> | logcat [1|2]");
    } else {
      int sp2 = p.indexOf(' ');
      if (sp2 != -1) {
        String catStr = p.substring(0, sp2);
        String stateStr = p.substring(sp2 + 1);
        catStr.trim(); stateStr.trim(); stateStr.toLowerCase();
        bool enable = (stateStr == "on" || stateStr == "1" || stateStr == "true");
        if (setCategoryState(catStr, enable)) {
          saveSettings();
          addEsdosOutput("Logcat [" + catStr + "] -> " + String(enable ? "ON" : "OFF") + " (settings.json kaydedildi)");
          if (enable && (catStr == "system" || catStr == "sys")) {
            auto l1 = SysProfiler::getSramReportLines();
            for (const auto &l : l1) addEsdosOutput(l);
            auto l2 = SysProfiler::getCpuLoadLines();
            for (const auto &l : l2) addEsdosOutput(l);
            auto l3 = SysProfiler::getTaskMonitorLines();
            for (const auto &l : l3) addEsdosOutput(l);
            auto l4 = SysProfiler::getPsramReportLines();
            for (const auto &l : l4) addEsdosOutput(l);
            auto l5 = SysProfiler::getSubsystemMemoryLines();
            for (const auto &l : l5) addEsdosOutput(l);
          }
        } else {
          addEsdosOutput("Bilinmeyen kategori: " + catStr);
        }
      } else {
        String catStr = p; catStr.trim();
        bool st = getCategoryState(catStr);
        addEsdosOutput("Logcat [" + catStr + "] durumu: " + String(st ? "ON" : "OFF"));
        if (st && (catStr == "system" || catStr == "sys")) {
          auto l1 = SysProfiler::getSramReportLines();
          for (const auto &l : l1) addEsdosOutput(l);
          auto l2 = SysProfiler::getCpuLoadLines();
          for (const auto &l : l2) addEsdosOutput(l);
          auto l3 = SysProfiler::getTaskMonitorLines();
          for (const auto &l : l3) addEsdosOutput(l);
          auto l4 = SysProfiler::getPsramReportLines();
          for (const auto &l : l4) addEsdosOutput(l);
          auto l5 = SysProfiler::getSubsystemMemoryLines();
          for (const auto &l : l5) addEsdosOutput(l);
        }
      }
    }


  } else if (c == "ftp") {
    if (p.startsWith("start")) {
      if (!wifiConnected) { addEsdosOutput("Hata: Once WiFi bagla!"); }
      else { 
        ftpDebugMode = (p.indexOf("-debug") != -1);
        startFtpServer(); 
        String msg = "FTP baslatildi: " + WiFi.localIP().toString() + ":21";
        if (ftpDebugMode) msg += " [-DEBUG ACTIVE]";
        addEsdosOutput(msg); 
      }
    } else if (p == "stop") {
      stopFtpServer(); ftpDebugMode = false; addEsdosOutput("FTP durduruldu.");
    } else if (p == "status" || p == "") {
      addEsdosOutput(ftpRunning ? ("FTP AKTIF | IP: " + WiFi.localIP().toString() + ":21") : "FTP KAPALI");
    } else {
      addEsdosOutput("ftp start [-debug] | stop | status");
    }

  } else if (c == "browse" || c == "browser") {
    showEsdos = false;
    currentApp = "";
    openWebBrowser(p);


  } else if (c == "audio" || c == "play" || c == "tone") {
    if (c == "tone") {
      int hz=440,ms=100; sscanf(p.c_str(),"%d %d",&hz,&ms);
      audioBeep(hz, ms); addEsdosOutput("Bip: " + String(hz) + " Hz");
    } else if (p == "init") {
      initAudio(); addEsdosOutput("Ses motoru baslatildi.");
    } else if (p.startsWith("play ")) {
      String path = esdosFullPath(p.substring(5)); path.trim();
      bool ok = audioPlay(path);
      addEsdosOutput(ok ? ("Oynatiliyor: " + path) : "Hata: " + path);
    } else if (p.startsWith("radio") || p == "radio") {
      String path = "/radio.txt";
      if (p.startsWith("radio ")) {
        path = p.substring(6); path.trim();
      }
      path = esdosFullPath(path);
      addEsdosOutput("Radyo baglaniyor (" + path + ")...");
      bool ok = playRadioFromConfig(path);
      addEsdosOutput(ok ? "Radyo oynatiliyor." : "Radyo baglanti hatasi!");
    } else if (p == "stop") {
      audioStop(); addEsdosOutput("Ses durduruldu.");
    } else if (p == "pause") {
      audioPause(); addEsdosOutput("Duraklandi/Devam edildi.");
    } else if (p.startsWith("volume ")) {
      audioSetVolume(p.substring(7).toInt());
      addEsdosOutput("Ses: " + String(audioVolume) + "%");
    } else if (p == "status") {
      addEsdosOutput(audioStatus());
    } else if (p.length() > 2) {
      String path = esdosFullPath(p);
      bool ok;
      if (path.endsWith(".txt")) {
        addEsdosOutput("Radyo baglaniyor (" + path + ")...");
        ok = playRadioFromConfig(path);
      } else {
        ok = audioPlay(path);
      }
      addEsdosOutput(ok ? ("Oynatiliyor: " + path) : "Hata: " + path);
    } else {
      addEsdosOutput("audio play|radio|stop|pause|volume|status | tone <hz> <ms>");
    }

  } else if (c == "video" || c == "playvideo" || c == "streamvideo" || c == "vstop" || c == "vstatus") {
    #include "VideoPlayer.h"
    String subCmd = p;
    subCmd.trim();
    
    if (c == "vstop") subCmd = "stop";
    else if (c == "vstatus") subCmd = "status";

    if (subCmd.startsWith("play ")) {
      String filePart = subCmd.substring(5);
      filePart.trim();

      String audioParam = "";
      int audioIdx = filePart.indexOf("-audio");
      if (audioIdx != -1) {
        String afterAudio = filePart.substring(audioIdx + 6);
        afterAudio.trim();
        filePart = filePart.substring(0, audioIdx);
        filePart.trim();

        if (afterAudio.length() > 0 && !afterAudio.startsWith("-")) {
          int spaceIdx = afterAudio.indexOf(' ');
          if (spaceIdx != -1) {
            audioParam = afterAudio.substring(0, spaceIdx);
          } else {
            audioParam = afterAudio;
          }
          audioParam.trim();
        } else {
          audioParam = "auto";
        }
      }

      char vPath[128]; int fps = 25;
      vPath[0] = '\0';
      int n = sscanf(filePart.c_str(), "%127s %d", vPath, &fps);
      if (n >= 1 && strlen(vPath) > 0) {
        String full = esdosFullPath(vPath);
        playVideo(full, fps, audioParam);
      } else {
        addEsdosOutput("Kullanim: video play <dosya|url> [fps] [-audio [ses_yolu]]");
      }
    } else if (subCmd == "stop") {
      stopVideo();
      addEsdosOutput("Video durduruldu.");
    } else if (subCmd == "pause") {
      pauseVideo();
      addEsdosOutput("Video duraklatildi.");
    } else if (subCmd == "resume") {
      resumeVideo();
      addEsdosOutput("Video devam ettiriliyor.");
    } else if (subCmd == "status") {
      addEsdosOutput(videoStatus());
    } else {
      addEsdosOutput("Kullanim:");
      addEsdosOutput("  video play <f|url> [fps] [-audio [ses]] - Video & Ses Oynat");
      addEsdosOutput("  video status                           - Oynatıcı durumu");
      addEsdosOutput("  video stop                             - Oynatmayı durdur");
      addEsdosOutput("  video pause|resume                     - Duraklat / Devam");
    }

  } else if (c == "bmp" || c == "view") {
    if (p.length() == 0) {
      addEsdosOutput("Kullanim: bmp <dosya.bmp> [x] [y] | view <dosya.bmp>");
    } else {
      String pathPart = p;
      if (p.startsWith("preview ")) pathPart = p.substring(8);
      
      char path[64]; int userX = -1, userY = -1;
      int parsed = sscanf(pathPart.c_str(), "%63s %d %d", path, &userX, &userY);
      if (parsed >= 1) {
        String full = esdosFullPath(path);
        full.replace("[", ""); full.replace("]", "");
        
        bool isEmbeddedBoot = (full.equalsIgnoreCase("/boot.bmp") || full.equalsIgnoreCase("boot.bmp"));
        if (!isEmbeddedBoot && !SD.exists(full)) {
          addEsdosOutput("HATA: Dosya bulunamadi: " + full);
          return;
        }
        
        // Read BMP dimensions to center image automatically
        int imgW = 0, imgH = 0;
        if (isEmbeddedBoot) {
          imgW = 100;
          imgH = 100;
        } else {
          File imgF = SD.open(full);
          if (imgF) {
            imgF.seek(18);
            imgF.read((uint8_t*)&imgW, 4);
            imgF.read((uint8_t*)&imgH, 4);
            imgF.close();
            imgW = abs(imgW);
            imgH = abs(imgH);
          }
        }
        
        int drawX = (userX >= 0) ? userX : ((imgW > 0 && imgW <= SCREEN_WIDTH) ? (SCREEN_WIDTH - imgW) / 2 : 0);
        int drawY = (userY >= 0) ? userY : ((imgH > 0 && imgH <= SCREEN_HEIGHT) ? (SCREEN_HEIGHT - imgH) / 2 : 0);
        
        addEsdosOutput("Gorsel aciliyor: " + full + " [ESC: Cikis]");
        
        // Full screen viewer mode
        bool oldShow = showEsdos;
        viewerExitRequested = false;
        viewerPauseToggleRequested = false;
        bmpPreviewActive = true; 
        
        // Render BMP to both buffers so display remains stable during buffer swaps
        for (int b = 0; b < 2; b++) {
          if (systemMutex) xSemaphoreTakeRecursive(systemMutex, portMAX_DELAY);
          videodisplay.fillScreen(COLOR_BACKGROUND);
          renderBMP(full.c_str(), drawX, drawY, true);
          
          // Subtle exit hint
          videodisplay.fillRect(SCREEN_WIDTH - 92, SCREEN_HEIGHT - 16, 88, 14, videodisplay.RGB(10, 15, 25));
          videodisplay.drawRect(SCREEN_WIDTH - 92, SCREEN_HEIGHT - 16, 88, 14, videodisplay.RGB(0, 150, 220));
          videodisplay.setTextSize(1);
          videodisplay.setTextColor(videodisplay.RGB(0, 230, 255));
          videodisplay.setCursor(SCREEN_WIDTH - 87, SCREEN_HEIGHT - 13);
          videodisplay.print("ESC/Q: Cikis");
          videodisplay.show();
          if (systemMutex) xSemaphoreGiveRecursive(systemMutex);
        }
        
        // Drain enter key bounce
        unsigned long drainStart = millis();
        while (millis() - drainStart < 250) {
          pumpBlockingViewerInputs(true);
          viewerExitRequested = false;
          viewerPauseToggleRequested = false;
          heldKeys[0x28] = false; // Enter
          heldKeys[0x29] = false; // ESC
          lastKeyDownHID = 0;
          keyEventAvailable = false;
          scriptKeyAvailable = false;
          scriptKeyBuffer = "";
          usb_left_button = false;
          vTaskDelay(pdMS_TO_TICKS(10));
        }

        // Loop until ESC/Q/Backspace/Enter/Space or mouse click
        unsigned long viewStart = millis();
        while (millis() - viewStart < 300000) { // 5 minutes max preview
          pumpBlockingViewerInputs(true);
          
          bool isEsc = viewerExitRequested || heldKeys[0x29] || (lastKeyDownHID == 0x29) || 
                       (scriptKeyAvailable && (scriptKeyBuffer == "escape" || scriptKeyBuffer == "ESCAPE" || scriptKeyBuffer == "0x29" || scriptKeyBuffer == "\x1b"));
          
          if (isEsc) {
            viewerExitRequested = false;
            viewerPauseToggleRequested = false;
            heldKeys[0x29] = false;
            heldKeys[0x28] = false;
            lastKeyDownHID = 0;
            keyEventAvailable = false;
            scriptKeyAvailable = false;
            scriptKeyBuffer = "";
            usb_left_button = false;
            break;
          }
          esp_task_wdt_reset();
          vTaskDelay(pdMS_TO_TICKS(20));
        }
        
        viewerExitRequested = false;
        viewerPauseToggleRequested = false;
        bmpPreviewActive = false;
        showEsdos = oldShow;
        esdosNeedsRedraw = true;
        desktopNeedsRedraw = true;
        staticBackgroundDrawn = false;
      }
    }

  } else if (c == "pinmode") {
    int pin; char mode[16];
    if (sscanf(p.c_str(),"%d %15s", &pin, mode) >= 2) {
      int m = INPUT;
      if (strcmp(mode,"OUTPUT")==0 || strcmp(mode,"OUT")==0) m=OUTPUT;
      else if (strcmp(mode,"INPUT_PULLUP")==0 || strcmp(mode,"PULLUP")==0) m=INPUT_PULLUP;
      pinMode(pin, m); addEsdosOutput("Pin " + String(pin) + " mod: " + mode);
    } else addEsdosOutput("Kullanim: pinmode <pin> <INPUT/OUTPUT/PULLUP>");

  } else if (c == "dw") {
    int pin; char val[8];
    if (sscanf(p.c_str(),"%d %7s", &pin, val) >= 2) {
      int v = (strcmp(val,"HIGH")==0 || strcmp(val,"1")==0) ? HIGH : LOW;
      digitalWrite(pin, v); addEsdosOutput("Pin " + String(pin) + " -> " + val);
    } else addEsdosOutput("Kullanim: dw <pin> <1/0/HIGH/LOW>");

  } else if (c == "dr") {
    int pin = p.toInt();
    int v = digitalRead(pin);
    addEsdosOutput("Pin " + String(pin) + " Digital: " + String(v));

  } else if (c == "ar") {
    int pin = p.toInt();
    int v = analogRead(pin);
    addEsdosOutput("Pin " + String(pin) + " Analog: " + String(v));


  } else if (c == "unzip" || c == "extract") {
    int sp2 = p.indexOf(' ');
    if (sp2 == -1) { addEsdosOutput("Kullanim: unzip <dosya.zip> <hedef_klasor>"); }
    else {
      String zf = esdosFullPath(p.substring(0, sp2));
      String zd = esdosFullPath(p.substring(sp2+1));
      addEsdosOutput("Cikartiliyor: " + zf + " -> " + zd);
      String zErr;
      if (unzipFile(zf, zd, zErr)) addEsdosOutput("Basarili: " + zd);
      else addEsdosOutput("Hata: " + zErr);
    }

  } else if (c == "theme") {
    if (p == "list") {
      addEsdosOutput("0=Green  1=Blue  2=Amber  3=Cyan");
    } else if (p.length() > 0 && isDigit(p[0])) {
      int t = p.toInt();
      applyTheme(t); saveThemeSettings();
      addEsdosOutput("Tema degistirildi: " + p);
    } else {
      addEsdosOutput("Kullanim: theme <0-3> | theme list");
    }

  } else if (c == "wallpaper" || c == "wp") {
    if (p == "list") {
      addEsdosOutput("0=Static 1=Matrix 2=Starfield 3=Plasma 4=Rain 5=BMP");
    } else if (p.startsWith("load ")) {
      String file = esdosFullPath(p.substring(5));
      extern bool loadWallpaperBMP(const char* path);
      addEsdosOutput("BMP yukleniyor: " + file);
      if (loadWallpaperBMP(file.c_str())) addEsdosOutput("Wallpaper basariyla kuruldu.");
      else addEsdosOutput("HATA: BMP yuklenemedi!");
    } else if (p.length() > 0 && isDigit(p[0])) {
      wallpaperMode = constrain(p.toInt(), 0, 5);
      saveThemeSettings(); staticBackgroundDrawn = false; desktopNeedsRedraw = true;
      addEsdosOutput("Wallpaper modu: " + p);
    } else {
      addEsdosOutput("Kullanim: wp <0-5> | wp load <dosya.bmp> | wp list");
    }

  } else if (c == "audio") {
    int sp2 = p.indexOf(' ');
    String sub = (sp2 == -1) ? p : p.substring(0, sp2); sub.toLowerCase();
    String val = (sp2 == -1) ? "" : p.substring(sp2 + 1); val.trim();

    if (sub == "play") {
      if (val.length() == 0) { addEsdosOutput("Kullanim: audio play <dosya>"); return; }
      String path = esdosFullPath(val);
      audioPlay(path);
      addEsdosOutput("Caliniyor: " + path);
    } else if (sub == "stop") {
      audioStop();
      addEsdosOutput("Audio durduruldu.");
    } else if (sub == "pause") {
      audioPause();
      addEsdosOutput("Audio duraklatildi.");
    } else if (sub == "vol" || sub == "volume") {
      int v = val.toInt();
      audioSetVolume(v);
      addEsdosOutput("Ses seviyesi: " + String(v));
    } else if (sub == "status") {
      addEsdosOutput("Audio Status: " + audioStatus());
    } else {
      addEsdosOutput("Alt komutlar: play, stop, pause, vol, status");
    }

  } else if (c == "bt") {
    if (p == "scan" || p == "pair") {
      addEsdosOutput("Bluetooth taramasi baslatildi (biraz surebilir)...");
      pairNewBluetoothDevice();
      addEsdosOutput("Tarama bitti.");
    } else if (p == "reset") {
      clearBluetoothDevices();
      addEsdosOutput("BLE cihaz listesi temizlendi.");
    } else if (p == "off") {
      toggleBluetoothService(false);
      addEsdosOutput("Bluetooth servis kapatildi.");
    } else if (p == "on") {
      toggleBluetoothService(true);
      addEsdosOutput("Bluetooth servis acildi.");
    } else {
      addEsdosOutput("Alt komutlar: scan, reset, on, off");
    }

  } else if (c == "grid" || c == "layout") {
    if (p == "list") {
      addEsdosOutput("0=Normal  1=Buyuk Grid  2=Liste");
    } else if (p.length() > 0 && isDigit(p[0])) {
      desktopGridMode = constrain(p.toInt(), 0, 2);
      saveThemeSettings(); staticBackgroundDrawn = false; desktopNeedsRedraw = true;
      const char* names[] = {"Normal", "Buyuk Grid (4 sutun)", "Minimal Liste"};
      addEsdosOutput(String("Layout: ") + names[desktopGridMode]);
    } else {
      addEsdosOutput("Kullanim: grid <0-2> | grid list");
    }


  } else if (c == "wad") {
    if (p.startsWith("load ")) {
      String path = esdosFullPath(p.substring(5));
      if (wadMgr.openWad(path)) {
        selectedWadPath = path;
        addEsdosOutput("WAD yuklendi: " + path);
      } else {
        addEsdosOutput("HATA: WAD acilamadi!");
      }
    } else if (p == "info" || p == "status") {
      addEsdosOutput(wadMgr.getWadInfo());
    } else if (p.startsWith("find ")) {
      String name = p.substring(5); name.trim();
      int idx = wadMgr.findLump(name.c_str());
      if (idx != -1) addEsdosOutput("Lump [" + String(idx) + "]: " + String(wadMgr.getLumpSize(idx)) + " bytes");
      else addEsdosOutput("Lump bulunamadi.");
    } else if (p == "close") {
      wadMgr.closeWad(); addEsdosOutput("WAD kapatildi.");
    } else {
      addEsdosOutput("wad load|status|find|close");
    }

  } else if (c == "clear" || c == "cls") {
    esdosOutputCount = 0; addEsdosOutput(ESDOS_FULL_NAME " - help yazin");

  } else if (c == "exit" || c == "quit") {
    showEsdos = false; currentApp = ""; desktopNeedsRedraw = true; staticBackgroundDrawn = false;

  } else {
    addEsdosOutput("Bilinmeyen komut: " + c + "  (help yazin)");
  }
}

// ── EsDOS Klavye Handler ─────────────────────────────────────
void handleEsdosInputKey(ParsedKey key) {
  // wifi_select_index mod (Ağ numarası seçimi)
  if (vkbCallbackType == "wifi_select_index") {
    if (key.isEnter) {
      int idx = esdosCommand.toInt() - 1;
      if (idx >= 0 && idx < wifiNetworkCount) {
        String targetSSID = wifiNetworks[idx];
        addEsdosOutput("> " + esdosCommand);
        addEsdosOutput("Secilen Ag: " + targetSSID);
        addEsdosOutput("Sifreyi girin ve Enter'a basin:");
        vkbCallbackType = "wifi_inline";
        vkbCallbackParam = targetSSID;
        esdosCommand = ""; esdosCursorPos = 0;
      } else {
        addEsdosOutput("Gecersiz ag numarasi! (1-" + String(wifiNetworkCount) + ")");
        esdosCommand = ""; esdosCursorPos = 0;
      }
    } else if (key.isEscape) {
      vkbCallbackType = ""; esdosCommand = ""; esdosCursorPos = 0;
      addEsdosOutput("WiFi secimi iptal edildi.");
    } else if (key.isBackspace) {
      if (esdosCursorPos > 0) {
        esdosCommand.remove(esdosCursorPos - 1, 1);
        esdosCursorPos--;
      }
    } else if (key.printableChar >= '0' && key.printableChar <= '9') {
      esdosCommand += key.printableChar;
      esdosCursorPos++;
    }
    esdosNeedsRedraw = true;
    return;
  }

  // wifi_inline mod (Şifre girişi)
  if (vkbCallbackType == "wifi_inline") {
    if (key.isEnter) {
      String targetSSID = vkbCallbackParam;
      String targetPass = esdosCommand;
      
      addEsdosOutput("> ********");
      addEsdosOutput("Baglaniliyor: " + targetSSID + "...");
      esdosNeedsRedraw = true;
      if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        drawEsdos(); videodisplay.show();
        xSemaphoreGiveRecursive(systemMutex);
      }
      
      WiFi.mode(WIFI_STA);
      WiFi.disconnect(false);
      vTaskDelay(pdMS_TO_TICKS(100));
      WiFi.begin(targetSSID.c_str(), targetPass.c_str());
      
      int connected = 0;
      for (int i = 0; i < 20; i++) {
        if (WiFi.status() == WL_CONNECTED) { connected = 1; break; }
        vTaskDelay(pdMS_TO_TICKS(500));
      }
      
      if (connected) {
        wifiSSID = targetSSID;
        wifiPassword = targetPass;
        wifiConnected = true;
        currentSSID = targetSSID;
        saveWiFiCredentials();
        blinkStatusLED(EYU_LED_GREEN, 2, 100);
        addEsdosOutput("TEBRIKLER! WiFi Baglandi. IP: " + WiFi.localIP().toString());
      } else {
        wifiConnected = false;
        WiFi.disconnect(true);
        addEsdosOutput("HATA: WiFi Baglantisi Basarisiz!");
      }

      vkbCallbackType = "";
      esdosCommand = ""; esdosCursorPos = 0;
    } else if (key.isEscape) {
      vkbCallbackType = ""; esdosCommand = ""; esdosCursorPos = 0;
      addEsdosOutput("WiFi girisi iptal edildi.");
    } else if (key.isBackspace) {
      if (esdosCursorPos > 0) {
        esdosCommand.remove(esdosCursorPos - 1, 1);
        esdosCursorPos--;
      }
    } else if (key.isArrow) {
      if (key.arrowDirection == 2 && esdosCursorPos > 0) esdosCursorPos--;
      if (key.arrowDirection == 3 && esdosCursorPos < (int)esdosCommand.length()) esdosCursorPos++;
    } else if (key.printableChar != 0) {
      String left = esdosCommand.substring(0, esdosCursorPos);
      String right = esdosCommand.substring(esdosCursorPos);
      esdosCommand = left + key.printableChar + right;
      esdosCursorPos++;
    }
    esdosNeedsRedraw = true;
    return;
  }

  if (key.isEnter) { 
    executeEsdosCommand(esdosCommand); 
    esdosCommand = ""; esdosCursorPos = 0;
  }
  else if (key.isEscape) { 
    showEsdos = false; currentApp = ""; desktopNeedsRedraw = true; staticBackgroundDrawn = false; 
    esdosCursorPos = 0;
  }
  else if (key.isBackspace) { 
    if (esdosCursorPos > 0) {
      esdosCommand.remove(esdosCursorPos - 1, 1);
      esdosCursorPos--;
    }
  }
  else if (key.isArrow) {
    if (key.arrowDirection == 0 && esdosHistoryIndex > 0) {
      esdosCommand = esdosHistory[--esdosHistoryIndex];
      esdosCursorPos = esdosCommand.length();
    }
    else if (key.arrowDirection == 1 && esdosHistoryIndex < esdosHistoryCount - 1) {
      esdosCommand = esdosHistory[++esdosHistoryIndex];
      esdosCursorPos = esdosCommand.length();
    }
    else if (key.arrowDirection == 2 && esdosCursorPos > 0) {
      esdosCursorPos--;
    }
    else if (key.arrowDirection == 3 && esdosCursorPos < (int)esdosCommand.length()) {
      esdosCursorPos++;
    }
  }
  else if (key.isCtrl && (key.normalizedKey == "c" || key.normalizedKey == "C")) {
    esdosCommand = ""; esdosCursorPos = 0; addEsdosOutput("^C");
  }
  else if (key.printableChar != 0) { 
    String left = esdosCommand.substring(0, esdosCursorPos);
    String right = esdosCommand.substring(esdosCursorPos);
    esdosCommand = left + key.printableChar + right;
    esdosCursorPos++;
  }
  esdosNeedsRedraw = true;
}

// ============================================================
// === EYUDITOR ===============================================
// ============================================================

void openEyuditor(String path) {
  eyuditorPath = path; eyuditorLineCount = 1; eyuditorCursorRow = 0; eyuditorCursorCol = 0;
  eyuditorFirstVisibleRow = 0;
  for (int i = 0; i < EYU_MAX_LINES; i++) eyuLines[i][0] = '\0';
  if (sdCardPresent) {
    File f = SD.open(path);
    if (f) {
      int r = 0, c = 0;
      while (f.available()) {
        char ch = f.read();
        if (ch == '\r') continue;
        if (ch == '\n') { r++; c = 0; eyuditorLineCount++; if (r >= EYU_MAX_LINES) break; }
        else if (c < EYU_MAX_COLS) { eyuLines[r][c++] = ch; eyuLines[r][c] = '\0'; }
      }
      f.close();
    }
  }
  showEyuditor = true; currentApp = "Eyuditor"; eyuditorNeedsRedraw = true; staticBackgroundDrawn = false;
}

void saveEyuditor() {
  if (sdCardPresent) {
    File f = SD.open(eyuditorPath, FILE_WRITE);
    if (f) {
      for (int i = 0; i < eyuditorLineCount; i++) f.println(eyuLines[i]);
      f.close();
      desktopMessage = "Kaydedildi: " + eyuditorPath;
    }
  }
}

void handleEyuditorInputKey(ParsedKey key) {
  if (key.isEscape) {
    showEyuditor = false; currentApp = "";
    staticBackgroundDrawn = false; desktopNeedsRedraw = true;
    return;
  }
  if (key.isArrow) {
    if (key.arrowDirection == 0 && eyuditorCursorRow > 0) {
      eyuditorCursorRow--;
      int len = (int)strlen(eyuLines[eyuditorCursorRow]);
      if (eyuditorCursorCol > len) eyuditorCursorCol = len;
    }
    else if (key.arrowDirection == 1 && eyuditorCursorRow < eyuditorLineCount - 1) {
      eyuditorCursorRow++;
      int len = (int)strlen(eyuLines[eyuditorCursorRow]);
      if (eyuditorCursorCol > len) eyuditorCursorCol = len;
    }
    else if (key.arrowDirection == 2 && eyuditorCursorCol > 0) {
      eyuditorCursorCol--;
    }
    else if (key.arrowDirection == 3 && eyuditorCursorCol < (int)strlen(eyuLines[eyuditorCursorRow])) {
      eyuditorCursorCol++;
    }
  } else if (key.isBackspace) {
    if (eyuditorCursorCol > 0) {
      int len = strlen(eyuLines[eyuditorCursorRow]);
      memmove(&eyuLines[eyuditorCursorRow][eyuditorCursorCol-1],
              &eyuLines[eyuditorCursorRow][eyuditorCursorCol],
              len - eyuditorCursorCol + 1);
      eyuditorCursorCol--;
    } else if (eyuditorCursorRow > 0) {
      int pr = eyuditorCursorRow - 1;
      int pl = strlen(eyuLines[pr]);
      int cl = strlen(eyuLines[eyuditorCursorRow]);
      if (pl + cl <= EYU_MAX_COLS) {
        strcat(eyuLines[pr], eyuLines[eyuditorCursorRow]);
        for (int i = eyuditorCursorRow; i < eyuditorLineCount - 1; i++) strcpy(eyuLines[i], eyuLines[i+1]);
        eyuditorLineCount--; eyuditorCursorRow--; eyuditorCursorCol = pl;
      } else {
        desktopMessage = "Satir cok uzun, birlestirilemez!";
      }
    }
  } else if (key.isEnter) {
    if (eyuditorLineCount < EYU_MAX_LINES) {
      // Step 1: Shift lines down
      for (int i = eyuditorLineCount; i > eyuditorCursorRow + 1; i--) {
        strncpy(eyuLines[i], eyuLines[i-1], EYU_MAX_COLS);
        eyuLines[i][EYU_MAX_COLS] = '\0';
      }
      // Step 2: Split current line
      strncpy(eyuLines[eyuditorCursorRow+1], &eyuLines[eyuditorCursorRow][eyuditorCursorCol], EYU_MAX_COLS);
      eyuLines[eyuditorCursorRow+1][EYU_MAX_COLS] = '\0';
      eyuLines[eyuditorCursorRow][eyuditorCursorCol] = '\0';
      
      eyuditorLineCount++; eyuditorCursorRow++; eyuditorCursorCol = 0;
    } else {
      desktopMessage = "Maksimum satir sayisina ulasildi!";
    }
  } else if (key.printableChar != 0) {
    int len = strlen(eyuLines[eyuditorCursorRow]);
    if (len < EYU_MAX_COLS && eyuditorCursorCol < EYU_MAX_COLS) {
      memmove(&eyuLines[eyuditorCursorRow][eyuditorCursorCol+1],
              &eyuLines[eyuditorCursorRow][eyuditorCursorCol],
              len - eyuditorCursorCol + 1);
      eyuLines[eyuditorCursorRow][eyuditorCursorCol] = key.printableChar;
      eyuditorCursorCol++;
    }
  }
  eyuditorNeedsRedraw = true;
}
