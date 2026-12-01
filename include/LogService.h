#ifndef LOG_SERVICE_H
#define LOG_SERVICE_H

#include <Arduino.h>

// ============================================================
// === EYUDIOS LOG SERVICE CONFIGURATION ===
// ============================================================
// Projedeki tüm log ayarlarını ve kategori anahtarlarını buradan
// kolayca (true / false) değiştirerek yönetebilirsiniz.

extern bool debugMode;            // Tüm Seri Port Logları Ana Şalteri (Master Switch)

// Kategori Bazlı Log Açma / Kapama Bayrakları (13 Temel Kategori + Ekstra)
extern bool logEyuscriptActive;   // [SCRIPT] EyuScript yorumlayıcı logları
extern bool logBtActive;          // [BT]     Bluetooth logları
extern bool logWifiActive;        // [WIFI]   WiFi bağlantı/tarama logları
extern bool logSdActive;          // [SD]     SD Kart ve Dosya Sistemi logları
extern bool logVgaActive;         // [VGA]    VGA Sürücü ve Ekran Modu logları
extern bool logBootActive;        // [BOOT]   Açılış, Donanım & Init logları
extern bool logGuiActive;         // [GUI]    Masaüstü, Render, Pencere & Ekran logları
extern bool logFtpActive;         // [FTP]    FTP Sunucu logları
extern bool logNetActive;         // [NET]    UDP/TCP & Ağ Servisleri logları
extern bool logDoomActive;        // [DOOM]   Doom Motoru logları
extern bool logAudioActive;       // [AUDIO]  Ses / I2S / Synth logları
extern bool logVideoActive;       // [VIDEO]  Video Oynatıcı & Streaming logları
extern bool logCh375Active;       // [CH375]  CH375 USB Host Sürücü logları
extern bool logMutexActive;       // [MUTEX]  Mutex & RTOS kilit logları
extern bool logInputActive;       // [INP]    USB, Klavye, Fare & Girdi logları
extern bool logSystemActive;      // [SYS]    Genel Sistem & Bellek Raporu logları

enum LogCategory {
    LOG_EYUSCRIPT,
    LOG_BT,
    LOG_WIFI,
    LOG_SD,
    LOG_VGA,
    LOG_BOOT,
    LOG_GUI,
    LOG_FTP,
    LOG_NET,
    LOG_DOOM,
    LOG_AUDIO,
    LOG_VIDEO,
    LOG_CH375,
    LOG_MUTEX,
    LOG_INPUT,
    LOG_SYS
};

// Ana Loglama Fonksiyonları
void logToFile(String message);
void logCat(LogCategory cat, const String &msg);
void logCatf(LogCategory cat, const char *fmt, ...);

// LogKategori Yardımcıları (EsDOS ve Settings için)
bool setCategoryState(String catName, bool enable);
bool getCategoryState(String catName);
void setAllCategories(bool enable);
String getLogCategoriesStatus(int page = 0);

#endif // LOG_SERVICE_H

