#include "LogService.h"
#include "Globals.h"
#include "SysProfiler.h"

// ============================================================
// === LOG SERVICE KONTROL BAYRAKLARI (AYARLAR) ===
// ============================================================

bool debugMode          = true;   // Ana Şalter: Tüm seri port çıktıları açık mı?

// 13 Kategori Bayrakları (Varsayılan: Yalnızca SD ve WIFI açık, diğerleri kapalı)
bool logEyuscriptActive = false;  // [SCRIPT]
bool logBtActive        = false;  // [BT]
bool logWifiActive      = true;   // [WIFI] (AÇIK)
bool logSdActive        = true;   // [SD]   (AÇIK)
bool logVgaActive       = false;  // [VGA]
bool logBootActive      = false;  // [BOOT]
bool logGuiActive       = false;  // [GUI]
bool logFtpActive       = false;  // [FTP]
bool logNetActive       = false;  // [NET]
bool logDoomActive      = false;  // [DOOM]
bool logAudioActive     = false; // [AUDIO]
bool logVideoActive     = false; // [VIDEO]
bool logCh375Active     = false; // [CH375]
bool logMutexActive     = false;  // [MUTEX]
bool logInputActive     = false;  // [INP]
bool logSystemActive    = false;  // [SYS]

// ============================================================
// === MERKEZİ LOG SERVICE UYGULAMASI ===
// ============================================================

void logToFile(String message) {
    if (!debugMode || message.length() == 0) return;

    logDebug(message);
    
    if (ftpDebugMode) addEsdosOutput(message);
    
    if (systemMutex && xSemaphoreTakeRecursive(systemMutex, 0) == pdTRUE) {
        addSystemLog(message);
        if (!bootComplete) updateBootStatus(message);
        xSemaphoreGiveRecursive(systemMutex);
    }
}

static bool isCategoryActive(LogCategory cat) {
    switch (cat) {
        case LOG_EYUSCRIPT: return logEyuscriptActive;
        case LOG_BT:        return logBtActive;
        case LOG_WIFI:      return logWifiActive;
        case LOG_SD:        return logSdActive;
        case LOG_VGA:       return logVgaActive;
        case LOG_BOOT:      return logBootActive;
        case LOG_GUI:       return logGuiActive;
        case LOG_FTP:       return logFtpActive;
        case LOG_NET:       return logNetActive;
        case LOG_DOOM:      return logDoomActive;
        case LOG_AUDIO:     return logAudioActive;
        case LOG_VIDEO:     return logVideoActive;
        case LOG_CH375:     return logCh375Active;
        case LOG_MUTEX:     return logMutexActive;
        case LOG_INPUT:     return logInputActive;
        case LOG_SYS:       return logSystemActive;
        default:            return true;
    }
}

static const char* getCategoryPrefix(LogCategory cat) {
    switch (cat) {
        case LOG_EYUSCRIPT: return "[SCRIPT] ";
        case LOG_BT:        return "[BT] ";
        case LOG_WIFI:      return "[WIFI] ";
        case LOG_SD:        return "[SD] ";
        case LOG_VGA:       return "[VGA] ";
        case LOG_BOOT:      return "[BOOT] ";
        case LOG_GUI:       return "[GUI] ";
        case LOG_FTP:       return "[FTP] ";
        case LOG_NET:       return "[NET] ";
        case LOG_DOOM:      return "[DOOM] ";
        case LOG_AUDIO:     return "[AUDIO] ";
        case LOG_VIDEO:     return "[VIDEO] ";
        case LOG_CH375:     return "[CH375] ";
        case LOG_MUTEX:     return "[MUTEX] ";
        case LOG_INPUT:     return "[INP] ";
        case LOG_SYS:       return "[SYS] ";
        default:            return "[LOG] ";
    }
}

void logCat(LogCategory cat, const String &msg) {
    if (!debugMode) return;
    if (!isCategoryActive(cat)) return;

    logToFile(String(getCategoryPrefix(cat)) + msg);
}

void logCatf(LogCategory cat, const char *fmt, ...) {
    if (!debugMode) return;
    if (!isCategoryActive(cat)) return;

    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    logCat(cat, String(buf));
}

// ============================================================
// === DİNAMİK YÖNETİM VE AYAR HIZALAMA ===
// ============================================================

bool setCategoryState(String catName, bool enable) {
    catName.toLowerCase();
    catName.trim();

    if (catName == "eyuscript" || catName == "script") logEyuscriptActive = enable;
    else if (catName == "bluetooth" || catName == "bt") logBtActive = enable;
    else if (catName == "wifi") logWifiActive = enable;
    else if (catName == "sd" || catName == "sdcard") logSdActive = enable;
    else if (catName == "vga") logVgaActive = enable;
    else if (catName == "boot") logBootActive = enable;
    else if (catName == "gui") logGuiActive = enable;
    else if (catName == "ftp") logFtpActive = enable;
    else if (catName == "net" || catName == "udp" || catName == "tcp") logNetActive = enable;
    else if (catName == "doom") logDoomActive = enable;
    else if (catName == "audio" || catName == "sound") logAudioActive = enable;
    else if (catName == "video" || catName == "mjpeg") logVideoActive = enable;
    else if (catName == "ch375" || catName == "usbhost") logCh375Active = enable;
    else if (catName == "mutex") logMutexActive = enable;
    else if (catName == "input" || catName == "inp") logInputActive = enable;
    else if (catName == "system" || catName == "sys") {
        logSystemActive = enable;
        if (enable) {
            SysProfiler::logAllToLogcat();
        }
    }
    else if (catName == "master" || catName == "all") setAllCategories(enable);
    else return false;

    return true;
}

bool getCategoryState(String catName) {
    catName.toLowerCase();
    catName.trim();

    if (catName == "eyuscript" || catName == "script") return logEyuscriptActive;
    if (catName == "bluetooth" || catName == "bt") return logBtActive;
    if (catName == "wifi") return logWifiActive;
    if (catName == "sd" || catName == "sdcard") return logSdActive;
    if (catName == "vga") return logVgaActive;
    if (catName == "boot") return logBootActive;
    if (catName == "gui") return logGuiActive;
    if (catName == "ftp") return logFtpActive;
    if (catName == "net" || catName == "udp" || catName == "tcp") return logNetActive;
    if (catName == "doom") return logDoomActive;
    if (catName == "audio" || catName == "sound") return logAudioActive;
    if (catName == "video" || catName == "mjpeg") return logVideoActive;
    if (catName == "ch375" || catName == "usbhost") return logCh375Active;
    if (catName == "mutex") return logMutexActive;
    if (catName == "input" || catName == "inp") return logInputActive;
    if (catName == "system" || catName == "sys") return logSystemActive;
    return false;
}

void setAllCategories(bool enable) {
    debugMode          = enable;
    logEyuscriptActive = enable;
    logBtActive        = enable;
    logWifiActive      = enable;
    logSdActive        = enable;
    logVgaActive       = enable;
    logBootActive      = enable;
    logGuiActive       = enable;
    logFtpActive       = enable;
    logNetActive       = enable;
    logDoomActive      = enable;
    logAudioActive     = enable;
    logVideoActive     = enable;
    logCh375Active     = enable;
    logMutexActive     = enable;
    logInputActive     = enable;
    logSystemActive    = enable;
}

String getLogCategoriesStatus(int page) {
    String res = "=== LOGCAT SERVIS DURUMU (Master: ";
    res += debugMode ? "ACIK) " : "KAPALI) ";

    if (page == 1) {
        res += "[SAYFA 1/2: Donanim & Ag] ===\n";
        res += "  boot      : " + String(logBootActive ? "ON" : "OFF") + "\n";
        res += "  sd        : " + String(logSdActive ? "ON" : "OFF") + "\n";
        res += "  vga       : " + String(logVgaActive ? "ON" : "OFF") + "\n";
        res += "  ch375     : " + String(logCh375Active ? "ON" : "OFF") + "\n";
        res += "  wifi      : " + String(logWifiActive ? "ON" : "OFF") + "\n";
        res += "  net       : " + String(logNetActive ? "ON" : "OFF") + "\n";
        res += "  bluetooth : " + String(logBtActive ? "ON" : "OFF") + "\n";
        res += "  input     : " + String(logInputActive ? "ON" : "OFF") + "\n";
        res += "Diger sayfa icin: logcat 2 veya logcat status 2";
    } else if (page == 2) {
        res += "[SAYFA 2/2: Uygulama & Medya] ===\n";
        res += "  eyuscript : " + String(logEyuscriptActive ? "ON" : "OFF") + "\n";
        res += "  doom      : " + String(logDoomActive ? "ON" : "OFF") + "\n";
        res += "  audio     : " + String(logAudioActive ? "ON" : "OFF") + "\n";
        res += "  video     : " + String(logVideoActive ? "ON" : "OFF") + "\n";
        res += "  gui       : " + String(logGuiActive ? "ON" : "OFF") + "\n";
        res += "  ftp       : " + String(logFtpActive ? "ON" : "OFF") + "\n";
        res += "  mutex     : " + String(logMutexActive ? "ON" : "OFF") + "\n";
        res += "  system    : " + String(logSystemActive ? "ON" : "OFF") + "\n";
        res += "1. sayfa icin: logcat 1 veya logcat status 1";
    } else {
        res += "[2 SUTUNLU GORUNUM] ===\n";
        res += "  boot     : " + String(logBootActive ? "ON " : "OFF") + " | eyuscript : " + String(logEyuscriptActive ? "ON" : "OFF") + "\n";
        res += "  sd       : " + String(logSdActive ? "ON " : "OFF") + " | doom      : " + String(logDoomActive ? "ON" : "OFF") + "\n";
        res += "  vga      : " + String(logVgaActive ? "ON " : "OFF") + " | audio     : " + String(logAudioActive ? "ON" : "OFF") + "\n";
        res += "  ch375    : " + String(logCh375Active ? "ON " : "OFF") + " | gui       : " + String(logGuiActive ? "ON" : "OFF") + "\n";
        res += "  wifi     : " + String(logWifiActive ? "ON " : "OFF") + " | ftp       : " + String(logFtpActive ? "ON" : "OFF") + "\n";
        res += "  net      : " + String(logNetActive ? "ON " : "OFF") + " | mutex     : " + String(logMutexActive ? "ON" : "OFF") + "\n";
        res += "  bluetooth: " + String(logBtActive ? "ON " : "OFF") + " | system    : " + String(logSystemActive ? "ON" : "OFF") + "\n";
        res += "  input    : " + String(logInputActive ? "ON " : "OFF") + " | Sayfa modu: logcat 1 / 2";
    }
    return res;
}

