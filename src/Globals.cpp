#include "Globals.h"
#include <SD.h>
#include <ArduinoJson.h>
#include <esp_task_wdt.h>

int SCREEN_WIDTH = DEFAULT_SCREEN_WIDTH;
int SCREEN_HEIGHT = DEFAULT_SCREEN_HEIGHT;
int currentResolutionIndex = 2; // 400x300 default
bool useDoubleBuffering = true;
bool wifiServiceActive = true;
bool btServiceActive = true;

VGA vga;
S3VGAWrapper videodisplay(vga);
Adafruit_NeoPixel statusLED(NEOPIXEL_COUNT, NEOPIXEL_PIN, NEO_GRB + NEO_KHZ800);
SemaphoreHandle_t systemMutex = NULL;
SemaphoreHandle_t sdMutex     = NULL;  // SD kart ve HTTP binary semaphore

volatile int usb_mouse_dx = 0, usb_mouse_dy = 0, usb_mouse_wheel = 0;
volatile bool usb_left_button = false, usb_right_button = false, usb_middle_button = false;
volatile bool usb_keyboard_data_available = false;
String usb_keyboard_buffer = "";

Window windows[MAX_WINDOWS];
int windowCount = 0;
int focusedWindowIndex = -1;

DesktopItem desktopItems[36];
int desktopItemCount = 0;
int selectedDesktopIndex = 0;
int firstDisplayedIndex = 0;
int firstDisplayedRow = 0;
bool desktopNeedsRedraw = true;
bool firstEntryToDesktop = true;
String desktopMessage = "";
bool scrollbarDragging = false;
int scrollbarDragStartY = 0;


int mouseX = 160, mouseY = 120;
int prevMouseX = -1, prevMouseY = -1;
int oldMouseX = 0, oldMouseY = 0;
bool leftButton = false, rightButton = false, middleButton = false;
bool prevLeftButton = false, prevRightButton = false, prevMiddleButton = false;
unsigned long lastMouseActivity = 0;
String keyboardBuffer = "";
unsigned long lastKeyboardActivity = 0;
bool keyboardActive = false;

bool mouse_connected = false, keyboard_connected = false, ble_connected = false;
bool staticBackgroundDrawn = false;
unsigned long lastFrameTime = 0;
unsigned long lastUpdateTime = 0;
int hoveredItemIndex = -1;
bool showAppMenu = false;
int menuX = 0, menuY = 0;
bool sdCardPresent = false;
bool usbPresent = false;
String lastUsbResponse = "";
volatile bool usbResponseReady = false;
String currentApp = "";
bool vgaInitialized = false;
bool showSplash = false;
String splashMessage = "";

bool showBootMenu = false;
int bootMenuSelection = 0;
String bootMenuItems[] = { "Continue", "Skip SD Card", "Reset WiFi", "Factory Reset", "Retry SD Card", "Test WiFi" };
int bootMenuCount = 6;
bool bootMenuNeedsRedraw = false;

bool inMenu = false;
String sysCurrentMenu = "";
int menuSelection = 0;
String menuItems[10];
int menuItemCount = 0;
bool menuNeedsRedraw = false;

String systemLogs[MAX_SYSTEM_LOGS];
int systemLogCount = 0;
bool showSystemLogs = false;
bool systemLogsNeedsRedraw = false;

uint8_t knownBleMacs[3][6];
int knownBleMacCount = 0;
bool wifiConnected = false;
bool ftpDebugMode = false; // Log modu kapali baslar
int logMode = 0;           // 0: Serial (Seri Ekran), 1: SD, 2: BOTH (Serial + SD)

#include "UdpLogService.h"

static void writeLogToSdFile(const char* str) {
    if (!sdCardPresent || !bootComplete) return;
    if (!sdMutex || xSemaphoreTake(sdMutex, pdMS_TO_TICKS(50)) != pdTRUE) return;
    File lf = SD.open("/system_logs.txt", FILE_APPEND);
    if (lf) {
        lf.print(str);
        lf.close();
    }
    xSemaphoreGive(sdMutex);
}

// ============================================================
// === SİSTEM VE DONANIM BAŞLATMA KONTROL BAYRAKLARI ===
// ============================================================
bool enableSDCardInit       = true;  // SD Kart sürücüsünü açılışta otomatik başlatır
bool enableWiFiAutoConnect  = true;  // Kayıtlı WiFi ağına açılışta otomatik bağlanır
bool enableBluetoothHost    = false; // Bluetooth stack ve arkaplan görevlerini devre dışı bırakır (Varsayılan: false -> 45KB Dahili SRAM Tasarrufu!)
bool btMemoryReleased       = false; // Bluetooth SRAM'den serbest bırakıldı mı
bool enableGSODOnNoStorage  = false; // SD/USB yoksa GSOD mavi ekran uyarısı verir
bool enableSramReports      = true; // SRAM bellek haritası döküm raporlama seçeneği

bool wifiAutoConnect = true;
bool btAutoConnect = true;
String wifiSSID = "", wifiPassword = "";
String currentSSID = "", currentPassword = "";

static const size_t LOG_BUFFER_SIZE = 64 * 1024; // 64 KB PSRAM Ring Buffer
static char* psramLogBuffer = nullptr;
static size_t logHead = 0;
static size_t logTail = 0;
static bool logBufferFull = false;

static void initPsramLogBuffer() {
    if (!psramLogBuffer) {
        psramLogBuffer = (char*)heap_caps_malloc(LOG_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!psramLogBuffer) psramLogBuffer = (char*)malloc(LOG_BUFFER_SIZE);
        logHead = 0;
        logTail = 0;
        logBufferFull = false;
    }
}

void appendToPsramLogBuffer(const char* str, size_t len) {
    initPsramLogBuffer();
    if (!psramLogBuffer || len == 0) return;

    for (size_t i = 0; i < len; i++) {
        psramLogBuffer[logHead] = str[i];
        logHead = (logHead + 1) % LOG_BUFFER_SIZE;
        if (logBufferFull) {
            logTail = (logTail + 1) % LOG_BUFFER_SIZE;
        }
        if (logHead == logTail) {
            logBufferFull = true;
        }
    }
}

String getPsramLogsFormatted() {
    initPsramLogBuffer();
    if (!psramLogBuffer) return "";
    String result = "";
    size_t count = logBufferFull ? LOG_BUFFER_SIZE : logHead;
    result.reserve(count + 1);

    if (logBufferFull) {
        for (size_t i = logTail; i < LOG_BUFFER_SIZE; i++) result += psramLogBuffer[i];
        for (size_t i = 0; i < logHead; i++) result += psramLogBuffer[i];
    } else {
        for (size_t i = 0; i < logHead; i++) result += psramLogBuffer[i];
    }
    return result;
}



void logDebug(const String &msg) {
    String logLine = msg + "\n";
    appendToPsramLogBuffer(logLine.c_str(), logLine.length());
    if (logMode == 1 || logMode == 2) writeLogToSdFile(logLine.c_str());

    if (ftpDebugMode) {
        addEsdosOutput(msg);
    }
    Serial.println(msg);
}

void logDebugf(const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (len > 0) {
        appendToPsramLogBuffer(buf, (size_t)len);
        if (logMode == 1 || logMode == 2) writeLogToSdFile(buf);

        if (ftpDebugMode) {
            String sMsg = String(buf);
            sMsg.trim();
            if (sMsg.length() > 0) addEsdosOutput(sMsg);
        }
    }

    Serial.print(buf);
}

bool showVirtualKeyboard = false;
String keyboardInput = "";
int keyboardCursor = 0;
bool keyboardShift = false, keyboardNumbers = false;
bool keyboardNeedsRedraw = false;
int keyboardSelectedRow = 0, keyboardSelectedCol = 0;
String keyboardKeyRows[5];
int keyboardRowLengths[5];

int menuFirstVisible = 0;
const int menuMaxVisible = 7;
int menuScrollOffset = 0;
int bootMenuFirstVisible = 0;
const int bootMenuMaxVisible = 7;

bool showFileManager = false;
String fileList[20];
int fileCount = 0;
int selectedFile = 0;
int fmHoverIndex = -1;
int fileManagerFirstVisible = 0;
bool fileManagerNeedsRedraw = false;
String currentFilePath = "";
bool editingFile = false;
String fileContent = "";
String editingFilePath = "";
bool showFileMenu = false;
int fmMenuX = 0, fmMenuY = 0;
int fmMenuSelection = 0;
bool showFileHelp = false;
bool fileMetadataVisible = false;
String fileMenuAction = "";
String fileSourcePath = "";
String renamingFileName = "";
String renamingInput = "";
bool renamingActive = false;
String selectedWadPath = "/sd/doom1.wad";

volatile bool runningScript = false;
ScriptValue* scriptVariables = nullptr; // ~2.5KB PSRAM'a
String* scriptVarNames = nullptr;      // ~1.5KB PSRAM'a
ScriptValue* vmPsramRegs = nullptr;
int scriptVarCount = 0;
String scriptKeyBuffer = "";
volatile bool scriptKeyAvailable = false;
volatile bool heldKeys[256] = {false};
volatile uint8_t lastKeyDownHID = 0;
volatile uint8_t lastKeyUpHID = 0;
volatile bool keyEventAvailable = false;
uint8_t* wallpaperBuffer = nullptr;
bool wallpaperBufferLoaded = false;
volatile bool bmpPreviewActive = false;
volatile bool viewerExitRequested = false;
volatile bool viewerPauseToggleRequested = false;
volatile bool systemInErrorState = false;
String gsodTitle = "";
String gsodMessage = "";
String gsodCodeLine = "";
int gsodErrorLineNum = 0;
volatile bool gsodPending = false;

// ── Input Driver Handshake ──────────────────────────────────
int currentInputDriver = 0;             // 0: Normal, 1: Controllers, 2: BT Dongle
int analogStickPreference = 0;          // 0: Auto/Left with Right Backup, 1: Force Right, 2: Disabled
bool inputDriverVerified = false;
bool inputDriverWaitingForFlash = false;
unsigned long lastDriverStatusSend = 0;

// ── Multi-player Gamepad States ──────────────────────────────
bool gamepadButtons[2][14] = {{false}};
int16_t gamepadAnalog[2][4] = {{0}};

JsonDocument lastJson;

char (*scriptLines)[MAX_SCRIPT_LINE_LEN] = nullptr;
Instruction* scriptProgram = nullptr;
char* scriptStringPool = nullptr;
int scriptStringPoolPtr = 0;

int scriptLineCount = 0;
int scriptCurrentLine = 0;
int lineNumber = 0;
ScriptLabel* scriptLabels = nullptr; // ~0.8KB PSRAM'a
int scriptLabelCount = 0;
int scriptErrorLine = 0;

ScriptFunction* scriptFunctions = nullptr; // ~0.6KB PSRAM'a
int scriptFunctionCount = 0;
ScriptEvent scriptEvents[MAX_EVENTS];
int scriptEventCount = 0;

const char* getPooledString(int offset) {
  if (offset < 0 || offset >= scriptStringPoolPtr) return "";
  return &scriptStringPool[offset];
}

int addToStringPool(const char* s) {
  int len = strlen(s);
  if (scriptStringPoolPtr + len + 1 >= STRING_POOL_SIZE) return -1;
  
  // Check if string already exists in pool (simple deduplication)
  int p = 0;
  while (p < scriptStringPoolPtr) {
    if (strcmp(&scriptStringPool[p], s) == 0) return p;
    p += strlen(&scriptStringPool[p]) + 1;
  }

  int offset = scriptStringPoolPtr;
  strcpy(&scriptStringPool[offset], s);
  scriptStringPoolPtr += len + 1;
  return offset;
}

int gosubStack[MAX_GOSUB_DEPTH];
int gosubTop = -1;

LoopInfo loopStack[MAX_LOOP_DEPTH];
int loopStackTop = -1;

bool vmDebugActive = false; // Set true only for debugging
bool vmShowFps = false;
bool showEsdos = false;
String esdosCommand = "";
int esdosCursorPos = 0;
String esdosOutput[MAX_ESDOS_OUTPUT];
int esdosOutputCount = 0;
String esdosCurrentPath = "/";
int esdosHistoryIndex = 0;
String esdosHistory[10];
int esdosHistoryCount = 0;
bool esdosNeedsRedraw = false;
int displayAppSelection = 0;
String lastPingResult = "";

#ifdef __cplusplus
extern "C" {
#endif
volatile bool showDoom = false;
bool doomWadLoaded = false;
volatile bool doomFrameReady = false;
uint8_t* doomFrameBuffer = nullptr;
volatile int doomLoadingProgress = 0;
char doomLoadingText[64] = "";
volatile bool doomLoadingActive = false;
#ifdef __cplusplus
}
#endif
String wifiNetworks[10];
int wifiNetworkCount = 0;
int selectedNetwork = 0;
bool showNetworkList = false;

bool wifiScanning = false;
uint32_t freeHeap, minFreeHeap, maxAllocHeap, totalHeap;
uint32_t freePsram, totalPsram, cpuFreq, uptime;
uint32_t flashSize, flashSpeed, flashMode, chipModel, chipRevision, chipCores, chipFeatures;

bool showEyuditor = false;
String eyuditorPath = "";
char (*eyuLines)[EYU_MAX_COLS + 1] = nullptr;
int eyuditorLineCount = 0;
int eyuditorCursorRow = 0;
int eyuditorCursorCol = 0;
int eyuditorFirstVisibleRow = 0;
bool eyuditorNeedsRedraw = false;
bool eyuditorSaveAsActive = false;
char eyuSaveAsName[EYU_MAX_COLS + 1];
bool eyuditorWordWrap = true;

VirtualKeyboardCallback vkbCallback = NULL;
String vkbTitle = "";
String vkbInitialText = "";
bool vkbActive = false;
String vkbCallbackType = "";
String vkbCallbackParam = "";

// --- EyuMarket ---
String* marketScripts = nullptr;
String* marketDescs = nullptr;
String* marketUrls = nullptr;
String* marketFiles = nullptr;
String* marketTypes = nullptr;
int marketScriptCount = 0;
int marketHoverIdx = -1;
int marketSelection = 0;
int marketScrollOffset = 0;
int marketActiveTab = 0;

// --- Task Handles ---
TaskHandle_t scriptTaskHandle     = NULL;
TaskHandle_t systemUpdateTaskHandle = NULL;

// --- Donanım Kesme (Interrupt) Sistemi Globals ---
GpioInterrupt registeredInterrupts[4]; // Defined here for the linker
int gpioIntCount = 0;

// --- Background Tasks ---
BgTask bgTasks[MAX_BG_TASKS];
QueueHandle_t ipcQueue = NULL;

// --- FTP / Browser ---
// ftpRunning FtpServer.cpp'de tanimlidir (extern Globals.h'da)
String webBrowserURL = "";
String webBrowserContent = "";
String webBrowserStatus = "";
int webBrowserScrollY = 0;
bool webBrowserLoading = false;


// --- EyuScript Arrays ---
ScriptArray* scriptArrays = nullptr;
int scriptArrayCount = 0;

ScriptArray* findArray(const char* name) {
  for (int i = 0; i < scriptArrayCount; i++)
    if (strncmp(scriptArrays[i].name, name, 23) == 0) return &scriptArrays[i];
  return nullptr;
}

// --- Sprite Engine (NEW) ---
Sprite globalSprites[MAX_SPRITES];
int spriteCount = 0;

void initSprites() {
  for (int i = 0; i < MAX_SPRITES; i++) {
    globalSprites[i].data = nullptr;
    globalSprites[i].loaded = false;
  }
}

void freeSprite(int id) {
  if (id >= 0 && id < MAX_SPRITES && globalSprites[id].loaded) {
    if (globalSprites[id].data) free(globalSprites[id].data);
    globalSprites[id].data = nullptr;
    globalSprites[id].loaded = false;
  }
}

// --- Audio state (AudioManager.cpp'de tanimli: audioReady, audioPlaying vb.) ---

// --- Theme / Wallpaper ---
int currentTheme = 0;
int wallpaperMode = 0;
int desktopGridMode = 0;  // 0=normal 1=large grid 2=minimal list
unsigned long wallpaperLastUpdate = 0;
uint16_t themeColorBG = 0, themeColorPanel = 0, themeColorAccent = 0, themeColorText = 0, themeColorGrey = 0;


int buzzerPin = 18; // Default pin (Audio PDM Pin)

int sdMode = 1; // 0: SPI, 1: SDMMC 1-Bit (Varsayılan öncelik), 2: SDMMC 4-Bit
uint32_t sdFrequency = 20000000; // 20 MHz kararlı çalışma frekansı
int vgaBitMode = 8;
int audioPin = AUDIO_PDM_PIN;
bool mirrorAutoStart = false; // EyuMirror açılışta otomatik başlasın mı
bool mirrorAutoStartUart = false;
bool mirrorAutoStartTcp = false;
uint16_t mirrorTcpPort = 8092;

int sdPinCS = SD_CS;
int sdPinSCK = SD_SCK;
int sdPinMOSI = SD_MOSI;
int sdPinMISO = SD_MISO;
int sdPinD1 = SD_D1;
int sdPinD2 = SD_D2;

int vgaRedPins[3] = {4, 38, 39};
int vgaGreenPins[3] = {5, 40, 41};
int vgaBluePins[2] = {6, 42};
int vgaHSyncPin = 7;
int vgaVSyncPin = 15;

void saveSettings() {
  EEPROM.write(410, buzzerPin);
  EEPROM.commit();

  JsonDocument doc;
  
  JsonObject wifi = doc["wifi"].to<JsonObject>();
  wifi["ssid"] = wifiSSID;
  wifi["password"] = wifiPassword;
  wifi["auto_connect"] = wifiAutoConnect;
  
  JsonObject bt = doc["bluetooth"].to<JsonObject>();
  bt["auto_connect"] = btAutoConnect;
  
  JsonArray btMacs = bt["known_devices"].to<JsonArray>();
  for (int i = 0; i < 3; i++) {
    bool valid = false;
    for (int j = 0; j < 6; j++) {
      if (knownBleMacs[i][j] != 0xFF && knownBleMacs[i][j] != 0x00) {
        valid = true;
        break;
      }
    }
    if (valid) {
      char macStr[18];
      snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X",
               knownBleMacs[i][0], knownBleMacs[i][1], knownBleMacs[i][2],
               knownBleMacs[i][3], knownBleMacs[i][4], knownBleMacs[i][5]);
      btMacs.add(macStr);
    }
  }
  
  JsonObject theme = doc["theme"].to<JsonObject>();
  theme["current"] = currentTheme;
  theme["wallpaper_mode"] = wallpaperMode;
  theme["grid_mode"] = desktopGridMode;
  
  JsonObject input = doc["input"].to<JsonObject>();
  input["driver"] = currentInputDriver;
  input["analog_mode"] = analogStickPreference;
  
  JsonObject sys = doc["system"].to<JsonObject>();
  sys["debug_mode"] = debugMode;
  sys["log_mode"] = logMode;

  JsonObject eyuScr = doc["eyuscript"].to<JsonObject>();
  eyuScr["verbose_debug"] = vmDebugActive;

  JsonObject eyuEdit = doc["eyuditor"].to<JsonObject>();
  eyuEdit["word_wrap"] = eyuditorWordWrap;

  JsonObject storage = doc["storage"].to<JsonObject>();
  if (sdMode == 1) storage["sd_mode"] = "sdmmc1";
  else if (sdMode == 2) storage["sd_mode"] = "sdmmc4";
  else storage["sd_mode"] = "spi";
  storage["frequency_khz"] = sdFrequency / 1000;
  storage["pin_cs"] = sdPinCS;
  storage["pin_mosi"] = sdPinMOSI;
  storage["pin_sck"] = sdPinSCK;
  storage["pin_miso"] = sdPinMISO;
  storage["pin_d1"] = sdPinD1;
  storage["pin_d2"] = sdPinD2;

  JsonObject vgaConf = doc["vga"].to<JsonObject>();
  vgaConf["bit_mode"] = vgaBitMode;
  vgaConf["resolution_index"] = currentResolutionIndex;
  vgaConf["hsync_pin"] = vgaHSyncPin;
  vgaConf["vsync_pin"] = vgaVSyncPin;
  JsonArray rArr = vgaConf["red_pins"].to<JsonArray>();
  rArr.add(vgaRedPins[0]); rArr.add(vgaRedPins[1]); rArr.add(vgaRedPins[2]);
  JsonArray gArr = vgaConf["green_pins"].to<JsonArray>();
  gArr.add(vgaGreenPins[0]); gArr.add(vgaGreenPins[1]); gArr.add(vgaGreenPins[2]);
  JsonArray bArr = vgaConf["blue_pins"].to<JsonArray>();
  bArr.add(vgaBluePins[0]); bArr.add(vgaBluePins[1]);

  JsonObject audioConf = doc["audio"].to<JsonObject>();
  audioConf["pin"] = audioPin;
  
  JsonObject mirrorConf = doc["mirror"].to<JsonObject>();
  mirrorConf["auto_start"] = mirrorAutoStartUart || mirrorAutoStartTcp;
  mirrorConf["auto_start_uart"] = mirrorAutoStartUart;
  mirrorConf["auto_start_tcp"] = mirrorAutoStartTcp;
  mirrorConf["tcp_port"] = mirrorTcpPort;
  
  JsonObject logsConf = doc["logs"].to<JsonObject>();
  logsConf["eyuscript"] = logEyuscriptActive;
  logsConf["bluetooth"] = logBtActive;
  logsConf["wifi"] = logWifiActive;
  logsConf["sd"] = logSdActive;
  logsConf["vga"] = logVgaActive;
  logsConf["boot"] = logBootActive;
  logsConf["gui"] = logGuiActive;
  logsConf["ftp"] = logFtpActive;
  logsConf["net"] = logNetActive;
  logsConf["doom"] = logDoomActive;
  logsConf["audio"] = logAudioActive;
  logsConf["ch375"] = logCh375Active;
  logsConf["mutex"] = logMutexActive;
  logsConf["input"] = logInputActive;
  logsConf["system"] = logSystemActive;

  if (sdCardPresent || SD.exists("/")) {
    File file = SD.open("/settings.json", "w");
    if (file) {
      String jsonStr;
      serializeJsonPretty(doc, jsonStr);
      file.write((const uint8_t*)jsonStr.c_str(), jsonStr.length());
      file.close();
      logCat(LOG_SYS, "[SETTINGS] JSON saved successfully.");
    } else {
      logCat(LOG_SYS, "[SETTINGS] Failed to open /settings.json for writing!");
    }
  }
}

void loadSettings() {
  uint8_t val = EEPROM.read(410);
  if (val != 0xFF && val < 49) buzzerPin = val;

  if (sdCardPresent || usbPresent) {
    bool gotMutex = (sdMutex && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(1000)) == pdTRUE);
    if (SD.exists("/settings.json")) {
      File file = SD.open("/settings.json", "r");
      if (file) {
        size_t size = file.size();
        std::unique_ptr<char[]> buf(new char[size + 1]);
        file.read((uint8_t*)buf.get(), size);
        buf[size] = '\0';
        file.close();
        if (gotMutex) xSemaphoreGive(sdMutex);
        
        JsonDocument doc;
        DeserializationError error = deserializeJson(doc, buf.get());
        if (!error) {
          if (doc["wifi"]) {
            wifiSSID = doc["wifi"]["ssid"].as<String>();
            wifiPassword = doc["wifi"]["password"].as<String>();
            wifiAutoConnect = doc["wifi"]["auto_connect"].as<bool>();
          }
          
          if (doc["bluetooth"]) {
            btAutoConnect = doc["bluetooth"]["auto_connect"].as<bool>();
            
            memset(knownBleMacs, 0xFF, sizeof(knownBleMacs));
            knownBleMacCount = 0;
            
            if (doc["bluetooth"]["known_devices"]) {
              JsonArray btMacs = doc["bluetooth"]["known_devices"].as<JsonArray>();
              int idx = 0;
              for (JsonVariant v : btMacs) {
                if (idx >= 3) break;
                String macStr = v.as<String>();
                int macVal[6];
                if (sscanf(macStr.c_str(), "%02X:%02X:%02X:%02X:%02X:%02X",
                           &macVal[0], &macVal[1], &macVal[2],
                           &macVal[3], &macVal[4], &macVal[5]) == 6) {
                  for (int j = 0; j < 6; j++) {
                    knownBleMacs[idx][j] = (uint8_t)macVal[j];
                  }
                  idx++;
                }
              }
              knownBleMacCount = idx;
            }
          }
          
          if (doc["theme"]) {
            currentTheme = doc["theme"]["current"].as<int>();
            wallpaperMode = doc["theme"]["wallpaper_mode"].as<int>();
            desktopGridMode = doc["theme"]["grid_mode"].as<int>();
            applyTheme(currentTheme);
          }
          
          if (doc["input"]) {
            currentInputDriver = doc["input"]["driver"].as<int>();
            analogStickPreference = doc["input"]["analog_mode"].as<int>();
          }

          if (doc["system"]) {
            if (doc["system"]["debug_mode"]) {
              debugMode = doc["system"]["debug_mode"].as<bool>();
            }
            if (doc["system"]["log_mode"]) {
              logMode = 0; // Force Serial only to prevent SD file lockup during UI rendering
            }
          }

          if (doc["eyuscript"]) {
            if (doc["eyuscript"]["verbose_debug"]) {
              vmDebugActive = doc["eyuscript"]["verbose_debug"].as<bool>();
            }
          }

          if (doc["eyuditor"]) {
            if (doc["eyuditor"]["word_wrap"]) {
              eyuditorWordWrap = doc["eyuditor"]["word_wrap"].as<bool>();
            }
          }

          if (doc["logs"]) {
            JsonObject logsObj = doc["logs"].as<JsonObject>();
            if (logsObj["eyuscript"].is<bool>()) logEyuscriptActive = logsObj["eyuscript"].as<bool>();
            if (logsObj["bluetooth"].is<bool>()) logBtActive = logsObj["bluetooth"].as<bool>();
            if (logsObj["wifi"].is<bool>()) logWifiActive = logsObj["wifi"].as<bool>();
            if (logsObj["sd"].is<bool>()) logSdActive = logsObj["sd"].as<bool>();
            if (logsObj["vga"].is<bool>()) logVgaActive = logsObj["vga"].as<bool>();
            if (logsObj["boot"].is<bool>()) logBootActive = logsObj["boot"].as<bool>();
            if (logsObj["gui"].is<bool>()) logGuiActive = logsObj["gui"].as<bool>();
            if (logsObj["ftp"].is<bool>()) logFtpActive = logsObj["ftp"].as<bool>();
            if (logsObj["net"].is<bool>()) logNetActive = logsObj["net"].as<bool>();
            if (logsObj["doom"].is<bool>()) logDoomActive = logsObj["doom"].as<bool>();
            if (logsObj["audio"].is<bool>()) logAudioActive = logsObj["audio"].as<bool>();
            if (logsObj["ch375"].is<bool>()) logCh375Active = logsObj["ch375"].as<bool>();
            if (logsObj["mutex"].is<bool>()) logMutexActive = logsObj["mutex"].as<bool>();
            if (logsObj["input"].is<bool>()) logInputActive = logsObj["input"].as<bool>();
            if (logsObj["system"].is<bool>()) logSystemActive = logsObj["system"].as<bool>();
          }

          if (doc["storage"]) {
            String modeStr = doc["storage"]["sd_mode"].as<String>();
            if (modeStr == "sdmmc1") sdMode = 1;
            else if (modeStr == "sdmmc4") sdMode = 2;
            else sdMode = 0;

            if (doc["storage"]["frequency_khz"]) {
              uint32_t fKhz = doc["storage"]["frequency_khz"].as<uint32_t>();
              if (fKhz > 0) sdFrequency = fKhz * 1000;
            }
            if (doc["storage"]["pin_cs"]) sdPinCS = doc["storage"]["pin_cs"].as<int>();
            if (doc["storage"]["pin_mosi"]) sdPinMOSI = doc["storage"]["pin_mosi"].as<int>();
            if (doc["storage"]["pin_sck"]) sdPinSCK = doc["storage"]["pin_sck"].as<int>();
            if (doc["storage"]["pin_miso"]) sdPinMISO = doc["storage"]["pin_miso"].as<int>();
            if (doc["storage"]["pin_d1"]) sdPinD1 = doc["storage"]["pin_d1"].as<int>();
            if (doc["storage"]["pin_d2"]) sdPinD2 = doc["storage"]["pin_d2"].as<int>();
          }

          if (doc["vga"]) {
            if (doc["vga"]["bit_mode"]) vgaBitMode = doc["vga"]["bit_mode"].as<int>();
            if (doc["vga"]["resolution_index"]) currentResolutionIndex = doc["vga"]["resolution_index"].as<int>();
            if (doc["vga"]["hsync_pin"]) vgaHSyncPin = doc["vga"]["hsync_pin"].as<int>();
            if (doc["vga"]["vsync_pin"]) vgaVSyncPin = doc["vga"]["vsync_pin"].as<int>();
            
            if (doc["vga"]["red_pins"]) {
              JsonArray rArr = doc["vga"]["red_pins"].as<JsonArray>();
              if (rArr.size() >= 3) {
                vgaRedPins[0] = rArr[0].as<int>();
                vgaRedPins[1] = rArr[1].as<int>();
                vgaRedPins[2] = rArr[2].as<int>();
              }
            }
            if (doc["vga"]["green_pins"]) {
              JsonArray gArr = doc["vga"]["green_pins"].as<JsonArray>();
              if (gArr.size() >= 3) {
                vgaGreenPins[0] = gArr[0].as<int>();
                vgaGreenPins[1] = gArr[1].as<int>();
                vgaGreenPins[2] = gArr[2].as<int>();
              }
            }
            if (doc["vga"]["blue_pins"]) {
              JsonArray bArr = doc["vga"]["blue_pins"].as<JsonArray>();
              if (bArr.size() >= 2) {
                vgaBluePins[0] = bArr[0].as<int>();
                vgaBluePins[1] = bArr[1].as<int>();
              }
            }
          }

          if (doc["audio"]) {
            if (doc["audio"]["pin"]) audioPin = doc["audio"]["pin"].as<int>();
          }

          if (doc["mirror"]) {
            if (doc["mirror"]["auto_start"].is<bool>()) {
              mirrorAutoStart = doc["mirror"]["auto_start"].as<bool>();
              mirrorAutoStartUart = mirrorAutoStart;
            }
            if (doc["mirror"]["auto_start_uart"].is<bool>()) {
              mirrorAutoStartUart = doc["mirror"]["auto_start_uart"].as<bool>();
            }
            if (doc["mirror"]["auto_start_tcp"].is<bool>()) {
              mirrorAutoStartTcp = doc["mirror"]["auto_start_tcp"].as<bool>();
            }
            if (doc["mirror"]["tcp_port"].is<uint16_t>()) {
              mirrorTcpPort = doc["mirror"]["tcp_port"].as<uint16_t>();
            }
            mirrorAutoStart = mirrorAutoStartUart || mirrorAutoStartTcp;
          }

          static bool settingsLogged = false;
          if (!settingsLogged) {
            logCat(LOG_SYS, "[SETTINGS] JSON loaded successfully.");
            settingsLogged = true;
          }
        } else {
          logCat(LOG_SYS, "[SETTINGS] JSON parse error, using defaults.");
        }
      }
    } else {
      logCat(LOG_SYS, "[SETTINGS] /settings.json not found. Creating default.");
      saveSettings();
    }
  }
}

void addSystemLog(String msg) {
  if (systemLogCount < MAX_SYSTEM_LOGS) {
    systemLogs[systemLogCount++] = msg;
  } else {
    for (int i = 1; i < MAX_SYSTEM_LOGS; i++) {
      systemLogs[i - 1] = systemLogs[i];
    }
    systemLogs[MAX_SYSTEM_LOGS - 1] = msg;
  }
  systemLogsNeedsRedraw = true;
}

void toggleSystemLogs() {
  showSystemLogs = !showSystemLogs;
  if (showSystemLogs) {
    currentApp = "System Logs";
  } else {
    if (currentApp == "System Logs") currentApp = "";
  }
  desktopNeedsRedraw = true;
}

void drawSystemLogs() {
  if (!showSystemLogs) return;

  int winX = 30;
  int winY = 30;
  int winW = 340;
  int winH = 220;

  // Header & Shadow
  videodisplay.fillRect(winX + 4, winY + 4, winW, winH, EYU_RGB565(10, 10, 10));
  videodisplay.fillRect(winX, winY, winW, winH, themeColorPanel);
  videodisplay.drawRect(winX, winY, winW, winH, themeColorAccent);

  // Title Bar
  videodisplay.fillRect(winX, winY, winW, 22, themeColorAccent);
  videodisplay.setTextSize(1);
  videodisplay.setTextColor(EYU_RGB565(0, 0, 0));
  videodisplay.setCursor(winX + 8, winY + 6);
  videodisplay.print("System Log Viewer");

  // Close button (X)
  videodisplay.fillRect(winX + winW - 20, winY + 2, 18, 18, EYU_RGB565(200, 40, 40));
  videodisplay.setTextColor(EYU_RGB565(255, 255, 255));
  videodisplay.setCursor(winX + winW - 14, winY + 6);
  videodisplay.print("X");

  // Log Content Box
  int logBoxX = winX + 8;
  int logBoxY = winY + 28;
  int logBoxW = winW - 16;
  int logBoxH = winH - 36;
  videodisplay.fillRect(logBoxX, logBoxY, logBoxW, logBoxH, EYU_RGB565(15, 20, 25));
  videodisplay.drawRect(logBoxX, logBoxY, logBoxW, logBoxH, themeColorGrey);

  // Display logs
  videodisplay.setTextColor(EYU_RGB565(0, 255, 150));
  int startY = logBoxY + 6;
  int maxVisibleLines = 10;
  int startIdx = (systemLogCount > maxVisibleLines) ? (systemLogCount - maxVisibleLines) : 0;

  for (int i = startIdx; i < systemLogCount; i++) {
    videodisplay.setCursor(logBoxX + 6, startY);
    String line = systemLogs[i];
    if (line.length() > 42) line = line.substring(0, 42);
    videodisplay.print(line.c_str());
    startY += 18;
  }
}

#include <new>
void allocatePSRAMGlobals() {
    logCat(LOG_SYS, "Allocating EyuScript global variables in PSRAM...");
    
    // Allocate and construct scriptVariables in PSRAM
    ScriptValue* vars = (ScriptValue*)heap_caps_malloc(MAX_SCRIPT_VARS * sizeof(ScriptValue), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < MAX_SCRIPT_VARS; i++) {
        new (&vars[i]) ScriptValue();
    }
    scriptVariables = vars;
    
    // Allocate and construct scriptVarNames in PSRAM
    String* names = (String*)heap_caps_malloc(MAX_SCRIPT_VARS * sizeof(String), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < MAX_SCRIPT_VARS; i++) {
        new (&names[i]) String();
    }
    scriptVarNames = names;
    
    scriptLines = (char(*)[MAX_SCRIPT_LINE_LEN])heap_caps_malloc(MAX_SCRIPT_LINES * MAX_SCRIPT_LINE_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    scriptProgram = (Instruction*)heap_caps_malloc(MAX_SCRIPT_LINES * sizeof(Instruction), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    scriptStringPool = (char*)heap_caps_malloc(STRING_POOL_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    
    // Allocate and construct scriptLabels
    ScriptLabel* labels = (ScriptLabel*)heap_caps_malloc(MAX_LABELS * sizeof(ScriptLabel), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < MAX_LABELS; i++) {
        new (&labels[i]) ScriptLabel();
    }
    scriptLabels = labels;
    
    // Allocate and construct scriptFunctions
    ScriptFunction* funcs = (ScriptFunction*)heap_caps_malloc(MAX_FUNCTIONS * sizeof(ScriptFunction), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < MAX_FUNCTIONS; i++) {
        new (&funcs[i]) ScriptFunction();
    }
    scriptFunctions = funcs;
    
    eyuLines = (char(*)[EYU_MAX_COLS + 1])heap_caps_malloc(EYU_MAX_LINES * (EYU_MAX_COLS + 1), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    
    // Allocate and construct scriptArrays
    ScriptArray* arrays = (ScriptArray*)heap_caps_malloc(MAX_SCRIPT_ARRAYS * sizeof(ScriptArray), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < MAX_SCRIPT_ARRAYS; i++) {
        new (&arrays[i]) ScriptArray();
    }
    scriptArrays = arrays;
    
    // Allocate and construct vmPsramRegs back in PSRAM to free up internal DRAM for VGA DMA / USB
    ScriptValue* regs = (ScriptValue*)heap_caps_malloc(VM_PSRAM_COUNT * sizeof(ScriptValue), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < VM_PSRAM_COUNT; i++) {
        new (&regs[i]) ScriptValue();
    }
    vmPsramRegs = regs;

    // Allocate and construct EyuMarket String arrays in PSRAM
    String* mScripts = (String*)heap_caps_malloc(MAX_MARKET_ITEMS * sizeof(String), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    String* mDescs   = (String*)heap_caps_malloc(MAX_MARKET_ITEMS * sizeof(String), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    String* mUrls    = (String*)heap_caps_malloc(MAX_MARKET_ITEMS * sizeof(String), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    String* mFiles   = (String*)heap_caps_malloc(MAX_MARKET_ITEMS * sizeof(String), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    String* mTypes   = (String*)heap_caps_malloc(MAX_MARKET_ITEMS * sizeof(String), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < MAX_MARKET_ITEMS; i++) {
        new (&mScripts[i]) String();
        new (&mDescs[i]) String();
        new (&mUrls[i]) String();
        new (&mFiles[i]) String();
        new (&mTypes[i]) String();
    }
    marketScripts = mScripts;
    marketDescs   = mDescs;
    marketUrls    = mUrls;
    marketFiles   = mFiles;
    marketTypes   = mTypes;

    logCat(LOG_SYS, "PSRAM Globals Allocation Complete.");
}

