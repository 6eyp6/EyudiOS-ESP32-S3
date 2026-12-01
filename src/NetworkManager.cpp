#include "Globals.h"
#include "esp_wifi.h"

void loadWiFiCredentials() {
  loadSettings();
}

void saveWiFiCredentials() {
  saveSettings();
}

void clearWiFiCredentials() {
  wifiSSID = "";
  wifiPassword = "";
  saveSettings();
}

void connectToWiFi() {
  if (wifiSSID.length() == 0) return;
  WiFi.mode(WIFI_STA);
  WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());
  esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
  
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  
  wifiConnected = (WiFi.status() == WL_CONNECTED);
  if (wifiConnected) { 
    currentSSID = WiFi.SSID();
    blinkStatusLED(EYU_LED_GREEN, 2, 100);
    logCat(LOG_NET, "WiFi baglantisi basarili! IP: " + WiFi.localIP().toString());
  } else {
    logCat(LOG_NET, "WiFi baglantisi zaman asimina ugradi.");
  }
}



void scanWiFiNetworks() {
  wifiScanning = true; wifiNetworkCount = 0;
  int n = WiFi.scanNetworks();
  if (n > 0) { for (int i = 0; i < min(n, 10); i++) { wifiNetworks[i] = WiFi.SSID(i); wifiNetworkCount++; } }
  wifiScanning = false; enterMenu("NetworkList");
}

void testWiFi() {
  showSplash = true; splashMessage = "WiFi test ediliyor..."; bootMenuNeedsRedraw = true; staticBackgroundDrawn = false;
  if (wifiSSID.length() > 0) { connectToWiFi(); splashMessage = wifiConnected ? "WiFi test basarili!" : "WiFi test basarisiz!"; }
  else splashMessage = "WiFi bilgileri bulunamadi!";
}

// Sanal klavye callback - vkbCallbackType'a göre davranış
void handleVirtualKeyboardCallback(String result) {
  if (vkbCallbackType == "wifi") {
    String targetPass = result;
    String targetSSID = wifiSSID; // SSID already set in vkbCallbackParam usually or wifiSSID
    
    desktopMessage = "WiFi Baglaniliyor: " + targetSSID;
    
    WiFi.mode(WIFI_STA);
    WiFi.begin(targetSSID.c_str(), targetPass.c_str());
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    int connected = 0;
    for (int i = 0; i < 20; i++) {
       if (WiFi.status() == WL_CONNECTED) { connected = 1; break; }
       vTaskDelay(pdMS_TO_TICKS(500));
    }

    if (connected) {
      wifiPassword = targetPass;
      wifiConnected = true;
      currentSSID = targetSSID;
      saveWiFiCredentials();
      desktopMessage = "WiFi Baglandi: " + currentSSID;
    } else {
      wifiConnected = false;
      desktopMessage = "WiFi Baglanti Hatasi!";
    }
  } else if (vkbCallbackType == "newfile") {
    if (result.length() > 0 && sdCardPresent) {
      String fullPath = vkbCallbackParam + result;
      File nf = SD.open(fullPath, FILE_WRITE);
      if (nf) { nf.close(); desktopMessage = "Dosya olusturuldu: " + result; }
    }
    fileManagerNeedsRedraw = true;
  } else if (vkbCallbackType == "newfolder") {
    if (result.length() > 0 && sdCardPresent) {
      SD.mkdir(vkbCallbackParam + result);
      desktopMessage = "Klasor olusturuldu: " + result;
    }
    fileManagerNeedsRedraw = true;
  }
  // Klavyeyi kapat ve desktop'ı yenile
  closeVirtualKeyboard();
  staticBackgroundDrawn = false;
  desktopNeedsRedraw = true;
}


// Web Browser motoru src/WebBrowser.cpp dosyasina tasindi.

void toggleWifiService(bool on) {

  if (on) {
    WiFi.mode(WIFI_STA);

    wifiServiceActive = true;
    logToFile("[SERVICE] WiFi Service Started");
  } else {
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    wifiConnected = false;
    wifiServiceActive = false;
    logToFile("[SERVICE] WiFi Service Killed (RAM Saved)");
  }
}

void pingHost(String host) {
  if (!wifiConnected) { lastPingResult = "WiFi bagli degil!"; return; }
  
  IPAddress ip;
  if (!WiFi.hostByName(host.c_str(), ip)) {
    lastPingResult = "IP cozumlenemedi: " + host;
    return;
  }
  
  lastPingResult = "Ping " + host + " [" + ip.toString() + "]:\n";
  
  for (int i = 0; i < 3; i++) {
    unsigned long start = millis();
    WiFiClient client;
    client.setTimeout(2000);
    if (client.connect(ip, 80)) {
      unsigned long ms = millis() - start;
      lastPingResult += "  Yanit: 64 byte, sure=" + String(ms) + "ms\n";
      client.stop();
    } else {
      lastPingResult += "  Zaman asimi.\n";
    }
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

void handleDisplayInputKey(ParsedKey key) {
  if (key.isArrow) {
    if (key.arrowDirection == 0) { // Up
      displayAppSelection = (displayAppSelection > 0) ? displayAppSelection - 1 : 5;
    } else if (key.arrowDirection == 1) { // Down
      displayAppSelection = (displayAppSelection < 5) ? displayAppSelection + 1 : 0;
    }
  } else if (key.isEnter) {
    if (displayAppSelection < 5) {
      changeResolution(displayAppSelection, useDoubleBuffering);
    } else {
      useDoubleBuffering = !useDoubleBuffering;
      changeResolution(currentResolutionIndex, useDoubleBuffering);
    }
  } else if (key.isEscape) {
    // Escape handeled in main usually to close app, but good to ensure
    currentApp = "";
    desktopNeedsRedraw = true;
  }
}
