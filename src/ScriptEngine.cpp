// ============================================================
// ScriptEngine.cpp — EyuScript 3.0 TURBO (Bytecode VM)
// ============================================================
#include "Globals.h"
extern "C" bool xPortcheckValidStackMem(const void *ptr);
#include <esp_task_wdt.h>
#include <HTTPClient.h>
#include <math.h>
#include <map>
#include <vector>
#include <Wire.h>
#include <SPI.h>
#include <esp_heap_caps.h>  // heap_caps_malloc (MALLOC_CAP_SPIRAM / MALLOC_CAP_INTERNAL)

static String globalScriptPath;
static String lastUnknownCmd;
static uint8_t* vgaScanlineBuffer = nullptr;
static size_t vgaScanlineBufferSize = 0;
bool holdingVgaLock = false; // Tracks if script task holds systemMutex

// ── Hardware Bus & Library Systems ──
static SPIClass* userSPI = nullptr; // Isolated HSPI (SPI3_HOST) to avoid SD card (FSPI) conflict
static std::vector<String> includedFiles; // #pragma once duplicate inclusion protection
static bool i2cBusReady = false;
static void ensureI2CBegin(int sda = 8, int scl = 9, uint32_t freq = 400000) {
  if (!i2cBusReady) {
    if (sda <= 0 || scl <= 0 || sda == scl) { sda = 8; scl = 9; }
    Wire.end();
    i2cBusReady = Wire.begin(sda, scl, freq);
    Serial.printf("[I2C] Auto-Init Bus -> SDA: GPIO %d, SCL: GPIO %d @ %u Hz (Durum: %s)\n",
                  sda, scl, freq, i2cBusReady ? "BASARILI" : "HATA");
  }
}

// ── Call, Return & Local Scope Management ──
static int callRetTargetStack[MAX_GOSUB_DEPTH];
struct LocalVarBackup {
  int callDepth;
  int varId;
  ScriptValue prevVal;
};
#define MAX_LOCAL_VARS_STACK 256
static LocalVarBackup localStack[MAX_LOCAL_VARS_STACK];
static int localStackTop = -1;

// (EyuTurbo stack artık adaptif xTaskCreatePinnedToCore ile iç DRAM'da yönetilir)

// ── TURBO Hibrit Register Bankası (DRAM + PSRAM) ───────────────
// Globals.h'deki vmReg(idx) inline fonks. üzerinden erişilir.
// ⚠️ IRAM_ATTR YASAK: ScriptValue.sVal (String) byte-level erişim yapar.
//    ESP32-S3 IRAM = yalnızca 32-bit hizalı erişim → IRAM+String = LoadStoreError!
//    ÇÖZÜM: vmSramRegs → düz DRAM (attribute YOK), PSRAM'dan 5-10x hızlı ✅
ScriptValue              vmSramRegs [VM_SRAM_COUNT];   // R0-R63  : DRAM
// vmPsramRegs is now dynamically allocated in Globals.cpp

// ── Array Cache (Hot Loop Optimization) ──────────────────
static ScriptArray* lastArrayCache = nullptr;
static char lastArrayCacheName[24] = "";

ScriptArray* findArrayCached(const char* name) {
  if (!name) return nullptr;
  if (lastArrayCache && strcmp(lastArrayCache->name, name) == 0) return lastArrayCache;
  lastArrayCache = findArray(name);
  if (lastArrayCache) strncpy(lastArrayCacheName, name, 23);
  return lastArrayCache;
}

// ── TURBO Math Pool Pool (Pointer tabanlı) ───────────────────
#define VM_MATH_RECURSION 12
#define VM_MATH_STACK_SIZE 32
static ScriptValue* vmValuePool = nullptr;
static char*        vmOpPool    = nullptr;

bool isNumberLiteral(const String& s);


// Helper: Bir string'in sayı veya register (R0-R1023) olup olmadığını kontrol eder
static bool isActuallyNum(const String& s) {
  if (s.length() == 0) return false;
  String t = s; t.trim();
  if (t.length() == 0) return false;
  if (isNumberLiteral(t)) return true;
  if (t.length() >= 2 && (t[0] == 'R' || t[0] == 'r') && isdigit(t[1])) return true;
  return false;
}

// ── GSOD entegrasyonu — mevcut showSystemError'a yönlendirme ──────
void vmGSOD(const String& reason, int line) {
  gsodTitle = "EyuScript VM Hatasi";
  gsodMessage = reason;
  gsodErrorLineNum = line;
  gsodCodeLine = "";
  if (scriptLines && line > 0 && line <= scriptLineCount) {
    gsodCodeLine = String(scriptLines[line - 1]);
    gsodCodeLine.trim();
  }
  gsodPending = true;
  systemInErrorState = true;
  runningScript = false;

  // Tuş takılmasını önlemek için tüm basılı tuş durumlarını ve HID tamponlarını temizle
  lastKeyDownHID = 0;
  lastKeyUpHID = 0;
  keyEventAvailable = false;
  scriptKeyAvailable = false;
  scriptKeyBuffer = "";
  memset((void*)heldKeys, 0, sizeof(heldKeys));

  // Eyer cagiran task EyuTurbo ise hemen kendini silerek kaynaklari bosalt
  if (scriptTaskHandle && xTaskGetCurrentTaskHandle() == scriptTaskHandle) {
    setStatusLED(EYU_LED_RED);
    scriptTaskHandle = nullptr;
    vTaskDelete(NULL);
  }
}

// ── Forward declarations (resolveParam için gerekli) ─────────────────
// Bu fonksiyonlar dosyanın ilerleyen bölümlerinde tanımlanıyor;
// resolveParam onlardan önce geldiği için önceden bildirmeliyiz.
static String expandVars(const String& s);
ScriptValue evaluateValueToSV(const String& expr, int recursionDepth);

// ── resolveParam — PTAG-aware evrensel parametre çözücü ─────────────
// Bir Instruction parametresinin tag bit'ine bakarak:
//   PTAG_POOL  → string pool'dan okuyup evaluateValueToSV çağır
//   PTAG_INT   → 29-bit sign-extend int, string pool'a hiç gitme  ⚡
//   PTAG_REG   → vmRegisters[idx] doğrudan döndür            ⚡⚡
//   p == -1    → boş ("parametre yok" sentinel)
static ScriptValue resolveParam(int32_t p) {
  if (p == -1) return ScriptValue();
  uint32_t up = (uint32_t)p;
  uint32_t tag = up & 0xE0000000u;
  if (tag == PTAG_INT) {
    int32_t raw = p & 0x1FFFFFFF;
    if (raw & (1 << 28)) raw |= (int32_t)0xE0000000;
    return ScriptValue(raw);
  }
  if (tag == PTAG_REG) {
    int ridx = p & 0x3FF;
    if (ridx >= 0 && ridx < VM_REGISTER_COUNT) return vmReg(ridx);
    return ScriptValue();
  }
  
  const char* rawC = getPooledString(p);
  if (!rawC) return ScriptValue();
  
  String expStr = String(rawC);
  if (strchr(rawC, '{') != NULL) {
     expStr = expandVars(expStr);
  }

  ScriptValue res = evaluateValueToSV(expStr, 0);

  // 🔥 DAHİ MOTOR PROTOKOLÜ (Sayıya Çökme): 
  // Eğer sonuç string ise ("1124") ama aslında sayısal bir değerse, 
  // sisteme register hatası verdirtmeden önce onu sayıya zorla!
  if (res.type == VAL_STRING && isActuallyNum(res.sVal)) {
      if (isNumberLiteral(res.sVal)) {
          if (res.sVal.indexOf('.') != -1) res.setFloat(atof(res.sVal.c_str()));
          else res.setInt((int32_t)strtol(res.sVal.c_str(), nullptr, 0));
      }
  }
  return res;
}


void vgaCleanupScanline() { if(vgaScanlineBuffer) { free(vgaScanlineBuffer); vgaScanlineBuffer=nullptr; vgaScanlineBufferSize=0; } }

// --- Hardware Interrupt Bridge ---
void IRAM_ATTR gpio_isr_handler(void* arg) {
  int idx = (int)((uint32_t)arg);
  if (idx >= 0 && idx < 4) {
    registeredInterrupts[idx].triggered = true;
    if (scriptTaskHandle) vTaskNotifyGiveFromISR(scriptTaskHandle, NULL);
  }
}

// ─────────────────────────────────────────────
// Variable helpers — Optimized for Performance & Health
// ─────────────────────────────────────────────
bool isNumberLiteral(const String& s) {
  if (s.length() == 0) return false;
  int start = 0;
  if (s[0] == '-' || s[0] == '+') start = 1;
  if (start >= (int)s.length()) return false;

  // Hexadecimal literal (e.g. 0x68, 0xFF, 0x1A2B)
  if (s.length() >= (size_t)(start + 2) && s[start] == '0' && (s[start+1] == 'x' || s[start+1] == 'X')) {
    if (s.length() == (size_t)(start + 2)) return false; // Sadece "0x"
    for (int i = start + 2; i < (int)s.length(); i++) {
      if (!isxdigit(s[i])) return false;
    }
    return true;
  }

  int dotCount = 0;
  for (int i = start; i < (int)s.length(); i++) {
    if (s[i] == '.') {
      dotCount++;
      if (dotCount > 1) return false; // Birden fazla nokta varsa sayı değildir
    } else if (!isdigit(s[i])) {
      return false;
    }
  }
  return true;
}

int getVariableId(const String& name, bool createIfMissing) {
  for (int i = 0; i < scriptVarCount; i++) {
    if (scriptVarNames[i].equalsIgnoreCase(name)) return i;
  }
  if (createIfMissing && scriptVarCount < MAX_SCRIPT_VARS) {
    String n = name; n.toLowerCase();
    scriptVarNames[scriptVarCount] = n;
    scriptVariables[scriptVarCount] = ScriptValue();
    return scriptVarCount++;
  }
  return -1;
}

void setScriptVariable(int id, const ScriptValue& value) {
  if (id >= 0 && id < MAX_SCRIPT_VARS) {
    scriptVariables[id] = value;
  }
}

void setScriptVariableByName(const String& name, const String& value) {
  // Stack buf avoids heap allocation — hot path optimization
  char nBuf[32]; int ni = 0;
  const char* src = name.c_str();
  while (*src == ' ') src++;
  while (*src && ni < 31) { nBuf[ni++] = tolower((unsigned char)*src++); }
  while (ni > 0 && nBuf[ni-1] == ' ') ni--;
  nBuf[ni] = 0;
  String n(nBuf); // for getVariableId (already lowercased)
  if (vmDebugActive) Serial.printf("[VM-VAR] Set '%s' = '%s'\n", nBuf, value.c_str());
  int id = getVariableId(n, true);
  if (id != -1) {
    ScriptValue sv;
    String valStr = value; valStr.trim();
    if (isNumberLiteral(valStr)) {
      if (valStr.indexOf('.') != -1) sv.setFloat(valStr.toFloat());
      else sv.setInt(valStr.toInt());
    } else {
      sv.setString(valStr);
    }
    scriptVariables[id] = sv;
  }
}

// Script tracking variables provided via Globals.h
// Array helpers use the existing ScriptArray system from Globals.h
void releaseScriptArrays() {
    for (int i = 0; i < scriptArrayCount; i++) {
        memset(scriptArrays[i].name, 0, sizeof(scriptArrays[i].name));
        scriptArrays[i].size = 0;
        scriptArrays[i].width = 0;
        // 🛡️ Dizi Elemanlarını Temizle (Heap Leak engelleyici!)
        for (int j = 0; j < MAX_ARRAY_SIZE; j++) {
            scriptArrays[i].values[j] = ScriptValue();
        }
    }
    scriptArrayCount = 0;
}

ScriptValue getScriptVariable(int id) {
  if (id >= 0 && id < MAX_SCRIPT_VARS) return scriptVariables[id];
  return ScriptValue();
}

ScriptValue getScriptVariableByName(const String& name) {
  const char* nm = name.c_str();
  // FAST SCAN
  for (int i = 0; i < scriptVarCount; i++) {
    if (strcasecmp(scriptVarNames[i].c_str(), nm) == 0) return scriptVariables[i];
  }
  return ScriptValue();
}
void addScriptLabel(const String& name, int line) {
  String n = name; n.trim(); n.toLowerCase();
  if (scriptLabelCount < MAX_LABELS) {
    scriptLabels[scriptLabelCount].name       = n;
    scriptLabels[scriptLabelCount].lineNumber  = line;
    scriptLabelCount++;
  }
}
int findScriptLabel(const String& name) {
  String n = name; n.trim(); n.toLowerCase();
  if (n.startsWith(":")) n = n.substring(1);
  for (int i = 0; i < scriptLabelCount; i++)
    if (scriptLabels[i].name == n) return scriptLabels[i].lineNumber;
  return -1;
}


bool manualPing(const char* host) {
  WiFiClient client; client.setTimeout(1000);
  if (client.connect(host, 80)) { client.stop(); return true; }
  return false;
}

void renderBMP(const char* filename, int x, int y, bool internalCall) {
  if (!filename) return;
  if (strcasecmp(filename, "/boot.bmp") == 0 || strcasecmp(filename, "boot.bmp") == 0) {
    drawEmbeddedBootLogo(x, y);
    if (!internalCall) videodisplay.show();
    return;
  }
  if (!sdCardPresent) return;
  
  if (xSemaphoreTake(sdMutex, pdMS_TO_TICKS(2000)) != pdTRUE) return;

  File f = SD.open(filename);
  if (!f) {
    xSemaphoreGive(sdMutex);
    Serial.printf("[VM-ERR] BMP Not Found: %s\n", filename);
    return;
  }
  
  // Header Parse
  f.seek(10); int32_t offset; f.read((uint8_t*)&offset, 4);
  f.seek(14); int32_t headerSize; f.read((uint8_t*)&headerSize, 4);
  f.seek(18); int32_t w, h; f.read((uint8_t*)&w, 4); f.read((uint8_t*)&h, 4);
  f.seek(28); uint16_t bpp; f.read((uint8_t*)&bpp, 2);
  
  Serial.printf("[BMP] Loading: %s (%dx%d, %dbpp)\n", filename, w, h, bpp);

  if (bpp != 8 && bpp != 24 && bpp != 32) {
    Serial.printf("[VM-ERR] Unsupported BPP: %d\n", bpp);
    f.close(); xSemaphoreGive(sdMutex); return;
  }

  // Read 8bpp color palette if bpp == 8
  uint8_t palette[1024];
  memset(palette, 0, sizeof(palette));
  if (bpp == 8) {
    int paletteOffset = 14 + headerSize;
    f.seek(paletteOffset);
    int palBytes = offset - paletteOffset;
    if (palBytes > 1024) palBytes = 1024;
    if (palBytes > 0) f.read(palette, palBytes);
  }

  int absH = abs(h), absW = abs(w);
  size_t bytesPerPixel = (bpp == 8) ? 1 : (bpp / 8);
  size_t rowSize = (absW * bytesPerPixel + 3) & ~3;
  
  // Calculate dynamic downscaling factor if image exceeds screen resolution
  float scaleX = (absW > SCREEN_WIDTH) ? ((float)absW / (float)SCREEN_WIDTH) : 1.0f;
  float scaleY = (absH > SCREEN_HEIGHT) ? ((float)absH / (float)SCREEN_HEIGHT) : 1.0f;
  float scale = (scaleX > scaleY) ? scaleX : scaleY;
  
  int targetW = (scale > 1.0f) ? (int)((float)absW / scale) : absW;
  int targetH = (scale > 1.0f) ? (int)((float)absH / scale) : absH;
  
  int targetX = (scale > 1.0f) ? (x + (SCREEN_WIDTH - targetW) / 2) : x;
  int targetY = (scale > 1.0f) ? (y + (SCREEN_HEIGHT - targetH) / 2) : y;

  if (vgaScanlineBufferSize < rowSize || !vgaScanlineBuffer) {
    uint8_t* nb = (uint8_t*)realloc(vgaScanlineBuffer, rowSize);
    if (!nb) { f.close(); xSemaphoreGive(sdMutex); return; }
    vgaScanlineBuffer = nb; vgaScanlineBufferSize = rowSize;
  }

  if (!internalCall && systemMutex) xSemaphoreTakeRecursive(systemMutex, portMAX_DELAY);
  
  f.seek(offset); // Fast sequential streaming start
  
  auto readFullScanline = [](File& file, uint8_t* buffer, size_t len) -> bool {
    size_t readSoFar = 0;
    while (readSoFar < len && file.available()) {
      size_t r = file.read(buffer + readSoFar, len - readSoFar);
      if (r == 0) break;
      readSoFar += r;
    }
    return readSoFar == len;
  };
  
  int lastDrawnTargetRow = -1;
  for (int j = 0; j < absH; j++) {
    if (!readFullScanline(f, vgaScanlineBuffer, rowSize)) break;
    
    int ty = (scale > 1.0f) ? (int)((float)j / scale) : j;
    if (ty == lastDrawnTargetRow && scale > 1.0f) {
      continue; // Skip scanlines that downscale to the same target Y
    }
    lastDrawnTargetRow = ty;
    if (ty >= targetH) break;
    
    int py = (h > 0) ? (targetY + targetH - 1 - ty) : (targetY + ty);
    
    if (py >= 0 && py < SCREEN_HEIGHT) {
      for (int tx = 0; tx < targetW; tx++) {
        int srcI = (scale > 1.0f) ? (int)(tx * scale) : tx;
        if (srcI >= absW) srcI = absW - 1;
        
        int px = targetX + tx;
        if (px >= 0 && px < SCREEN_WIDTH) {
          uint8_t r = 0, g = 0, b = 0;
          if (bpp == 8) {
            uint8_t idx = vgaScanlineBuffer[srcI];
            b = palette[idx * 4];
            g = palette[idx * 4 + 1];
            r = palette[idx * 4 + 2];
          } else {
            b = vgaScanlineBuffer[srcI * bytesPerPixel];
            g = vgaScanlineBuffer[srcI * bytesPerPixel + 1];
            r = vgaScanlineBuffer[srcI * bytesPerPixel + 2];
          }
          videodisplay.drawPixel(px, py, videodisplay.RGB(r, g, b));
        }
      }
    }
    
    if (j % 16 == 0) {
      processUSBInput();
      esp_task_wdt_reset();
      yield();
    }
  }

  videodisplay.show(); // Push to back buffer
  videodisplay.show(); // Swap & push to front buffer for immediate display
  if (!internalCall && systemMutex) xSemaphoreGiveRecursive(systemMutex);
  f.close();
  xSemaphoreGive(sdMutex);
}

// Helper to avoid recursion for plain numbers
// isNumberLiteral moved to the top

void setScriptValue(int id, const String& val) {
  if (id < 0 || id >= MAX_SCRIPT_VARS) return;
  ScriptValue sv;
  if (isNumberLiteral(val)) {
    if (val.indexOf('.') != -1) sv.setFloat(val.toFloat());
    else sv.setInt(val.toInt());
  } else {
    sv.setString(val);
  }
  scriptVariables[id] = sv;
}

// ─────────────────────────────────────────────
// Shunting-Yard math engine
// Desteklenen: + - * / % operatörleri, parantezler,
// değişkenler, sayılar, FLOOR(), CEIL(), ABS() çağrıları
// ─────────────────────────────────────────────
static int opPrec(char op) {
  if (op == '+' || op == '-') return 1;
  if (op == '*' || op == '/' || op == '%') return 2;
  return 0;
}

// ─────────────────────────────────────────────
static bool scriptHasError = false;
static String scriptErrorMsg = "";

void reportError(const String& msg) {
  scriptHasError = true;
  scriptErrorMsg = msg;
  logToFile("[VM-FATAL] " + msg + " at L" + String(lineNumber));
  desktopMessage = "ERROR: " + msg;
}

// ─────────────────────────────────────────────
// Evaluation helpers — Native Variant Arithmetic
// ─────────────────────────────────────────────
// Forward declaration needed because evaluateValueToSV calls expandVars
static String expandVars(const String& s);

ScriptValue evaluateValueToSV(const char* nm, int len, int recursionDepth) {
    if (recursionDepth > 8 || !nm || len <= 0) return ScriptValue();
    
    // 1. FAST VARIABLE LOOKUP
    for (int k = 0; k < scriptVarCount; k++) {
        const char* vname = scriptVarNames[k].c_str();
        if ((int)strlen(vname) == len && strncasecmp(vname, nm, len) == 0) {
            return scriptVariables[k];
        }
    }

    // 2. REGISTER ACCESS (e.g., R3, r100)
    if (len >= 2 && (nm[0] == 'R' || nm[0] == 'r') && isdigit(nm[1])) {
       int ridx = atoi(nm + 1);
       if (ridx >= 0 && ridx < VM_REGISTER_COUNT) return vmReg(ridx);
    }

    // 3. SYSTEM CONSTANTS (Case-Insensitive: sw, sh, fps, mouseX, mouseY, millis)
    if (len == 2 && (nm[0] == 's' || nm[0] == 'S')) {
      if (nm[1] == 'w' || nm[1] == 'W') return ScriptValue(SCREEN_WIDTH);
      if (nm[1] == 'h' || nm[1] == 'H') return ScriptValue(SCREEN_HEIGHT);
    }
    if (len == 3 && strncasecmp(nm, "fps", 3) == 0) {
      static unsigned long lastF = 0; static int fCount = 0; static int lFps = 60;
      fCount++;
      if(millis() - lastF >= 1000) { lFps = fCount; fCount = 0; lastF = millis(); }
      return ScriptValue(lFps);
    }
    if (len == 6) {
      if (strncasecmp(nm, "mouseX", 6) == 0) return ScriptValue(mouseX);
      if (strncasecmp(nm, "mouseY", 6) == 0) return ScriptValue(mouseY);
      if (strncasecmp(nm, "millis", 6) == 0) return ScriptValue((int)millis());
    }

    // 3. LITERALS & STRING CONSTANTS
    if (isdigit(nm[0]) || ((nm[0] == '-' || nm[0] == '+') && len > 1 && (isdigit(nm[1]) || nm[1] == '.' || (nm[1] == '0' && len > 2 && (nm[2] == 'x' || nm[2] == 'X'))))) {
      char buf[64]; if (len > 63) return ScriptValue();
      strncpy(buf, nm, len); buf[len] = 0;
      if (isNumberLiteral(String(buf))) {
        if (strchr(buf, '.')) return ScriptValue(atof(buf));
        else return ScriptValue((int32_t)strtol(buf, nullptr, 0));
      }
    }
    
    // Return string literal for unquoted identifiers (e.g., 'u', 'hello')
    ScriptValue svStr;
    svStr.setString(String(nm).substring(0, len));
    return svStr;
}

ScriptValue evaluateValueToSV(const char* nm, int recursionDepth) {
  return evaluateValueToSV(nm, (int)strlen(nm), recursionDepth);
}

static String unescapeString(const String& str) {
  if (str.indexOf('\\') == -1) return str;
  String unescaped = "";
  unescaped.reserve(str.length());
  for (int k = 0; k < (int)str.length(); k++) {
    if (str[k] == '\\' && k + 1 < (int)str.length()) {
      char nxt = str[k+1];
      if (nxt == 'n') { unescaped += '\n'; k++; }
      else if (nxt == 'r') { unescaped += '\r'; k++; }
      else if (nxt == 't') { unescaped += '\t'; k++; }
      else if (nxt == '\\') { unescaped += '\\'; k++; }
      else if (nxt == '"') { unescaped += '"'; k++; }
      else { unescaped += str[k]; }
    } else {
      unescaped += str[k];
    }
  }
  return unescaped;
}

ScriptValue evaluateValueToSV(const String& expr, int recursionDepth) {
  if (recursionDepth > 10) return ScriptValue();
  String ex = expr; ex.trim();
  if (ex.length() == 0) return ScriptValue();

  if (ex.indexOf('{') != -1) {
    String expanded = expandVars(ex);
    return evaluateValueToSV(expanded, recursionDepth + 1);
  }

  if (ex.length() >= 2 && ex.startsWith("\"") && ex.endsWith("\"")) {
    ScriptValue sv; sv.setString(unescapeString(ex.substring(1, ex.length() - 1)));
    return sv;
  }

  // Dosya yolları ('/' ile başlayanlar) asla matematik bölünme işlemi değildir!
  if (ex.startsWith("/") || ex.startsWith("./") || ex.startsWith("../")) {
    ScriptValue sv; sv.setString(ex);
    return sv;
  }

  bool hasOp = false;
  int depthChk = 0;
  bool inQuote = false;
  for (int k = 0; k < (int)ex.length(); k++) {
    char c = ex[k];
    if (c == '"' && (k == 0 || ex[k-1] != '\\')) inQuote = !inQuote;
    else if (!inQuote) {
      if (c == '(') depthChk++;
      else if (c == ')') depthChk--;
      else if (depthChk == 0 && (c == '+' || c == '-' || c == '*' || c == '/' || c == '%')) { hasOp = true; break; }
    }
  }

  if (!hasOp) return evaluateValueToSV(ex.c_str(), recursionDepth);

  // PSRAM Pool Access: Stack yerine PSRAM kullan — DRAM tasarrufu + Derinlik ✅
  int stackOffset = recursionDepth * VM_MATH_STACK_SIZE;
  ScriptValue* numStack = &vmValuePool[stackOffset];
  char*        opStack  = &vmOpPool[stackOffset];
  int numTop = -1;
  int opTop  = -1;

  // Cleanup strings from previous usage if any (RAII wouldn't work on PSRAM raw buffer)
  for (int k = 0; k < VM_MATH_STACK_SIZE; k++) {
    numStack[k] = ScriptValue(); // Clear string refs
    opStack[k] = 0;
  }

  auto applyOp = [&]() {
    if (numTop < 0 || opTop < 0) {
      if (opTop >= 0) opTop--;
      return;
    }
    ScriptValue emptyStr; emptyStr.setString("");
    ScriptValue b = numStack[numTop--];
    ScriptValue a = (numTop >= 0) ? numStack[numTop--] : emptyStr;
    char  o = opStack[opTop--];
    ScriptValue r;

    if (o == '+') {
      bool aIsPureString = (a.type == VAL_STRING && !isNumberLiteral(a.sVal));
      bool bIsPureString = (b.type == VAL_STRING && !isNumberLiteral(b.sVal));
      if (aIsPureString || bIsPureString) {
        r.setString(a.toString() + b.toString());
      } else if (a.type == VAL_INT && b.type == VAL_INT) {
        r.setInt(a.data.iVal + b.data.iVal);
      } else {
        r.setFloat(a.toFloat() + b.toFloat());
      }
    } else if (o == '-') {
      if (a.type == VAL_INT && b.type == VAL_INT) r.setInt(a.data.iVal - b.data.iVal);
      else r.setFloat(a.toFloat() - b.toFloat());
    } else if (o == '*') {
      if (a.type == VAL_INT && b.type == VAL_INT) r.setInt(a.data.iVal * b.data.iVal);
      else r.setFloat(a.toFloat() * b.toFloat());
    } else if (o == '/') {
      float f2 = b.toFloat();
      r.setFloat(f2 != 0 ? a.toFloat() / f2 : 0);
    } else if (o == '%') {
      int i2 = b.toInt();
      r.setInt((int)i2 != 0 ? a.toInt() % i2 : 0);
    }

    if (numTop < VM_MATH_STACK_SIZE - 1) numStack[++numTop] = r;
    else reportError("Math Stack Overflow");
  };

  const char* base = ex.c_str();
  int len = ex.length();
  int i = 0;
  while (i < len) {
    char c = base[i];
    if (isspace(c)) { i++; continue; }

    if (c == '"') {
      int j = i + 1;
      while (j < len && base[j] != '"') {
        if (base[j] == '\\' && j + 1 < len) j++;
        j++;
      }
      if (j < len && base[j] == '"') j++;
      ScriptValue v = evaluateValueToSV(ex.substring(i, j), recursionDepth+1);
      if (numTop < VM_MATH_STACK_SIZE - 1) numStack[++numTop] = v;
      else reportError("Math Stack Overflow");
      i = j; continue;
    }

    if (c == '(') {
      int d2 = 1; int j = i + 1;
      bool q = false;
      while (j < len && d2 > 0) {
        if (base[j] == '"' && (j == 0 || base[j-1] != '\\')) q = !q;
        else if (!q) {
          if (base[j] == '(') d2++; else if (base[j] == ')') d2--;
        }
        j++;
      }
      ScriptValue v = evaluateValueToSV(ex.substring(i+1, j-1), recursionDepth+1);
      if (numTop < VM_MATH_STACK_SIZE - 1) numStack[++numTop] = v;
      else reportError("Math Stack Overflow");
      i = j; continue;
    }

    if ((c == '+' || c == '-' || c == '*' || c == '/' || c == '%') &&
        !(c == '-' && numTop < 0)) {
      while (opTop >= 0 && opStack[opTop] != '(' && opPrec(opStack[opTop]) >= opPrec(c))
        applyOp();
      if (opTop < VM_MATH_STACK_SIZE - 1) opStack[++opTop] = c;
      i++; continue;
    }

    if (c == '-' && numTop < 0) {
      i++; int j = i;
      while (j < len && !isspace(base[j]) && !strchr("+-*/%()", base[j])) j++;
      ScriptValue v = evaluateValueToSV(base + i, j - i, recursionDepth+1);
      ScriptValue rv;
      if (v.type == VAL_FLOAT) rv.setFloat(-v.data.fVal);
      else rv.setInt(-v.data.iVal);
      if (numTop < VM_MATH_STACK_SIZE - 1) numStack[++numTop] = rv;
      else reportError("Math Stack Overflow");
      i = j; continue;
    }

    int j = i;
    while (j < len && !isspace(base[j]) && !strchr("+-*/%()", base[j])) j++;
    if (j == i) { i++; continue; }
    ScriptValue v = evaluateValueToSV(base + i, j - i, recursionDepth+1);
    if (numTop < VM_MATH_STACK_SIZE - 1) numStack[++numTop] = v;
    else reportError("Math Stack Overflow");
    i = j;
  }

  while (opTop >= 0) applyOp();
  ScriptValue finalRes = (numTop >= 0) ? numStack[numTop] : ScriptValue();
  
  // Cleanup strings before exit to prevent leaks in shared PSRAM buffer
  for (int k = 0; k < VM_MATH_STACK_SIZE; k++) numStack[k] = ScriptValue();
  
  return finalRes;
}

String evaluateValue(const String& expr) { return evaluateValueToSV(expr, 0).toString(); }

static String expandVars(const String& s) {
  String ex = s;
  if (ex.indexOf('{') == -1) return unescapeString(ex);
  String result; result.reserve(ex.length() + 64);
  int lastPos = 0, open;
  while ((open = ex.indexOf('{', lastPos)) != -1) {
    result += unescapeString(ex.substring(lastPos, open));
    int close = ex.indexOf('}', open);
    if (close == -1) { lastPos = open; break; }
    String content = ex.substring(open + 1, close);
    content.trim();
    result += evaluateValue(content);
    lastPos = close + 1;
  }
  result += unescapeString(ex.substring(lastPos));
  return result;
}

bool compareValues(const String& left, const String& op, const String& right) {
  ScriptValue lSV = evaluateValueToSV(expandVars(left), 0);
  ScriptValue rSV = evaluateValueToSV(expandVars(right), 0);
  
  bool isNum = (lSV.type != VAL_STRING && rSV.type != VAL_STRING) || 
               (isNumberLiteral(lSV.toString()) && isNumberLiteral(rSV.toString()));
               
  bool res = false;
  if (isNum) {
    float lf = lSV.toFloat(), rf = rSV.toFloat();
    // Smart coordinate landing: If both are within 0.1 of an integer, round them
    if (fabs(lf - round(lf)) < 0.1f) lf = round(lf);
    if (fabs(rf - round(rf)) < 0.1f) rf = round(rf);

    if      (op == "==") res = (fabs(lf - rf) < 0.1f);
    else if (op == "!=") res = (fabs(lf - rf) >= 0.1f);
    else if (op == ">")  res = (lf >  rf + 0.1f);
    else if (op == "<")  res = (lf <  rf - 0.1f);
    else if (op == ">=") res = (lf >= rf - 0.1f);
    else if (op == "<=") res = (lf <= rf + 0.1f);
  } else {
    String ls = lSV.toString(), rs = rSV.toString();
    if      (op == "==") res = ls.equalsIgnoreCase(rs);
    else if (op == "!=") res = !ls.equalsIgnoreCase(rs);
    else if (op == ">")  res = (ls >  rs);
    else if (op == "<")  res = (ls <  rs);
    else if (op == ">=") res = (ls >= rs);
    else if (op == "<=") res = (ls <= rs);
  }
  /*
  if (vmDebugActive) {
    Serial.printf("  [COMP] %s %s %s -> %s\n", lSV.toString().c_str(), op.c_str(), rSV.toString().c_str(), res?"TRUE":"FALSE");
  }
  */
  return res;
}

static bool evalSingleCond(const String& cond) {
  String ec = cond;
  if (ec.indexOf('{') != -1) ec = expandVars(ec);
  
  String op;
  int opIdx = -1, opLen = 2;
  if      (ec.indexOf("==") != -1) { op = "=="; opIdx = ec.indexOf("=="); }
  else if (ec.indexOf("!=") != -1) { op = "!="; opIdx = ec.indexOf("!="); }
  else if (ec.indexOf(">=") != -1) { op = ">="; opIdx = ec.indexOf(">="); }
  else if (ec.indexOf("<=") != -1) { op = "<="; opIdx = ec.indexOf("<="); }
  else if (ec.indexOf(">")  != -1) { op = ">";  opIdx = ec.indexOf(">"); opLen = 1; }
  else if (ec.indexOf("<")  != -1) { op = "<";  opIdx = ec.indexOf("<"); opLen = 1; }
  if (opIdx != -1) {
    String left = ec.substring(0, opIdx); left.trim();
    String right = ec.substring(opIdx + opLen); right.trim();
    return compareValues(left, op, right);
  }
  // Koşulsuz: değer 0 değilse true
  return evaluateValue(ec).toFloat() != 0;
}

bool evalCondition(const String& cond) {
  String c = cond; c.trim();

  // Dıştaki süslü parantezleri veya normal parantezleri soy: {cond} -> cond
  while ((c.startsWith("{") && c.endsWith("}")) || (c.startsWith("(") && c.endsWith(")"))) {
    c = c.substring(1, c.length() - 1);
    c.trim();
  }

  // and / or kelimelerini standart && / || operatörlerine çevir
  c.replace(" and ", " && ");
  c.replace(" AND ", " && ");
  c.replace(" or ", " || ");
  c.replace(" OR ", " || ");

  // || operatörü — en düşük öncelik, soldan sağa tara
  // Parantez içini atla
  int depth = 0;
  for (int i = 0; i < (int)c.length() - 1; i++) {
    if (c[i] == '(' || c[i] == '{') depth++;
    else if (c[i] == ')' || c[i] == '}') depth--;
    else if (depth == 0 && c[i] == '|' && c[i+1] == '|') {
      bool left = evalCondition(c.substring(0, i));
      if (left) return true;  // Short-circuit OR
      return evalCondition(c.substring(i + 2));
    }
  }

  // && operatörü — || 'den yüksek öncelik
  depth = 0;
  for (int i = 0; i < (int)c.length() - 1; i++) {
    if (c[i] == '(' || c[i] == '{') depth++;
    else if (c[i] == ')' || c[i] == '}') depth--;
    else if (depth == 0 && c[i] == '&' && c[i+1] == '&') {
      bool left = evalCondition(c.substring(0, i));
      if (!left) return false; // Short-circuit AND
      return evalCondition(c.substring(i + 2));
    }
  }

  // Tekil koşul
  return evalSingleCond(c);
}

// ─────────────────────────────────────────────
// JSON helpers
// ─────────────────────────────────────────────
void parseJsonDynamic(JsonVariant val, const String& prefix) {
  if (val.is<JsonObject>()) {
    for (JsonPair p : val.as<JsonObject>()) {
      String np = prefix.length() > 0 ? prefix + "." + p.key().c_str() : p.key().c_str();
      parseJsonDynamic(p.value(), np);
    }
  } else if (val.is<JsonArray>()) {
    JsonArray arr = val.as<JsonArray>();
    for (size_t i = 0; i < arr.size(); i++)
      parseJsonDynamic(arr[i], prefix + "[" + String(i) + "]");
  } else {
    String k = prefix; k.toLowerCase(); // Keep dots for struct support
    String v;
    if (val.is<float>()) v = String(val.as<float>(), 2);
    else if (val.is<int>()) v = String(val.as<int>());
    else if (val.is<bool>()) v = val.as<bool>() ? "1" : "0";
    else v = val.as<String>();
    if (k.length() > 0 && v.length() > 0) setScriptVariableByName(k, v);
  }
}

// ─────────────────────────────────────────────
// Compiler (Tokenizer 3.0)
// ─────────────────────────────────────────────
// ── splitToInst ─────────────────────────────────────────────────
// Parametreleri boşluk/virgül'e göre bölüyor.
// Önemli: Köşeli parantezli ifadeler ({nx + 1}) tek token olarak alınıyor.
// Eksik parametreler -1 ile işaretleniyor (0 gerçek bir pool offset olabilir).
static void splitToInst(Instruction& inst, String p, int count, int startIdx = 0) {
  int start = 0, found = startIdx;
  int32_t* outputs[] = { &inst.p1, &inst.p2, &inst.p3, &inst.p4, &inst.p5 };
  for (int j = startIdx; j < 5; j++) *outputs[j] = -1;

  while (found < 5 && found < count + startIdx && start < (int)p.length()) {
    while (start < (int)p.length() && (p[start] == ' ' || p[start] == ',')) start++;
    if (start >= (int)p.length()) break;

    int end = start;
    int braceDepth = 0;
    bool inQuote = false;
    while (end < (int)p.length()) {
      char c = p[end];
      if (c == '"') inQuote = !inQuote;
      else if (!inQuote && c == '{') braceDepth++;
      else if (!inQuote && c == '}') { braceDepth--; if(braceDepth<0) braceDepth=0; }
      else if (!inQuote && braceDepth == 0 && (c == ' ' || c == ',')) break;
      end++;
    }

    String token = p.substring(start, end);
    token.trim();
    
    // --- TURBO AKILLI AYRISTIRICI ---
    // 1. REGISTER Tespiti: R0, R1... R255
    if (!inQuote && token.length() >= 2 && (token[0] == 'R' || token[0] == 'r') && isdigit(token[1])) {
      int regIdx = token.substring(1).toInt();
      if (regIdx >= 0 && regIdx < VM_REGISTER_COUNT) {
        *outputs[found++] = (int32_t)(PTAG_REG | (regIdx & 0x3FF));
        start = end; continue;
      }
    }

    // 2. TAM SAYI Tespiti: "123", "-45", "0x68" (Formul icermeyen saf sayilar)
    if (!inQuote && isNumberLiteral(token) && token.indexOf('.') == -1) {
      long val = strtol(token.c_str(), nullptr, 0);
      // 29-bit sinirina sığmalı (-268M ile +268M)
      if (val >= -268435456 && val <= 268435455) {
        *outputs[found++] = (int32_t)(PTAG_INT | (val & 0x1FFFFFFF));
        start = end; continue;
      }
    }

    // 3. Fallback: Pool + Evaluate (Degiskenler {x}, formuller, stringler)
    *outputs[found++] = addToStringPool(token.c_str());
    start = end;
  }
}
bool compileProgram() {
  int unknown_ops = 0;
  scriptStringPoolPtr = 0;
  scriptVarCount = 0; // Reset vars for new script
  memset(scriptProgram, 0, sizeof(scriptProgram));
  for (int i = 0; i < scriptLineCount; i++) {
    if (i % 20 == 0) { yield(); esp_task_wdt_reset(); }
    String line = String(scriptLines[i]);
    line.trim();
    // 1. Strip comments
    int hashIdx = line.indexOf('#');
    if (hashIdx != -1) { line = line.substring(0, hashIdx); line.trim(); }
    int slashIdx = line.indexOf("//");
    if (slashIdx != -1) {
      String prefix = line.substring(0, slashIdx);
      prefix.trim();
      if (!prefix.endsWith("http:") && !prefix.endsWith("https:")) {
        line = line.substring(0, slashIdx); 
        line.trim();
      }
    }

    if (line.length() == 0 || line.startsWith(":")) {
      scriptProgram[i].op = OP_NOP; continue;
    }
    
    String lineLower = line;
    lineLower.toLowerCase();
    if (lineLower.startsWith("label ")) {
      scriptProgram[i].op = OP_NOP; continue;
    }

    int spIdx = line.indexOf(' ');
    String cmd = (spIdx == -1) ? line : line.substring(0, spIdx);
    String params = (spIdx == -1) ? "" : line.substring(spIdx + 1);
    cmd.toLowerCase(); cmd.trim(); params.trim();
    Instruction& inst = scriptProgram[i]; inst.op = OP_UNKNOWN;

    // Command Mapping Debug
    if (vmDebugActive && cmd.length() > 0) Serial.printf("[COMP] L%d: %s (params: %s)\n", i+1, cmd.c_str(), params.c_str());

    auto parseMathArg = [](Instruction& instIn, String pStr) {
      pStr.trim();
      if (isNumberLiteral(pStr) && pStr.indexOf('.') == -1) {
        long v = pStr.toInt();
        if (v >= -(1L<<28) && v < (1L<<28)) instIn.p1 = (int32_t)(PTAG_INT | (v & 0x1FFFFFFF));
        else instIn.p1 = addToStringPool(pStr.c_str());
      } else {
        instIn.p1 = addToStringPool(pStr.c_str());
      }
    };

    if      (cmd == "print")    { inst.op = OP_PRINT; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "println")  { inst.op = OP_PRINTLN; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "clear" || cmd == "cls" || cmd == "fastcls")    { inst.op = OP_CLEAR; }
    else if (cmd == "show")     { inst.op = OP_SHOW; }
    else if (cmd == "getscreen") { 
      inst.op = OP_GETSCREEN; 
      String p = params; p.trim();
      if (p.startsWith("(") && p.endsWith(")")) p = p.substring(1, p.length()-1);
      p.replace(',', ' ');
      p.trim();
      int sp = p.indexOf(' ');
      if(sp != -1) {
        inst.p1 = getVariableId(p.substring(0, sp), true);
        inst.p2 = getVariableId(p.substring(sp+1), true);
      }
    }
    else if (cmd == "setcursor") { inst.op = OP_SETCURSOR; splitToInst(inst, params, 2); }
    else if (cmd == "setcolor")     { inst.op = OP_SETCOLOR;     splitToInst(inst, params, 3); }
    else if (cmd == "setbgcolor")   { inst.op = OP_SETBGCOLOR;   splitToInst(inst, params, 3); }
    else if (cmd == "settextcolor") { inst.op = OP_SETTEXTCOLOR; splitToInst(inst, params, 3); }
    else if (cmd == "func" || cmd == "fdef")    {
      inst.op = OP_FUNC;
      String fn = params;
      int sp = fn.indexOf(' ');
      if (sp != -1) fn = fn.substring(0, sp);
      int paren = fn.indexOf('(');
      if (paren != -1) fn = fn.substring(0, paren);
      fn.trim();
      inst.p1 = addToStringPool(fn.c_str());
    }
    else if (cmd == "endfunc" || cmd == "fend") { inst.op = OP_ENDFUNC; }
    else if (cmd == "call") {
      inst.op = OP_CALL;
      // CALL func WITH arg RET retVar  veya  CALL func
      int withIdx = params.indexOf("with ");
      int retIdx = params.indexOf("ret ");
      if (withIdx == -1) withIdx = params.indexOf("WITH ");
      if (retIdx == -1) retIdx = params.indexOf("RET ");

      String fn = params;
      String argVal = "";
      String retVar = "";

      if (withIdx != -1) {
        fn = params.substring(0, withIdx);
        if (retIdx != -1 && retIdx > withIdx) {
          argVal = params.substring(withIdx + 5, retIdx);
          retVar = params.substring(retIdx + 4);
        } else {
          argVal = params.substring(withIdx + 5);
        }
      } else if (retIdx != -1) {
        fn = params.substring(0, retIdx);
        retVar = params.substring(retIdx + 4);
      }

      fn.trim(); argVal.trim(); retVar.trim(); retVar.toLowerCase();
      inst.p1 = addToStringPool(fn.c_str());
      inst.p2 = (argVal.length() > 0) ? addToStringPool(argVal.c_str()) : -1;
      inst.p3 = (retVar.length() > 0) ? getVariableId(retVar, true) : -1;
    }
    
    else if (cmd == "onclick") { params.trim(); inst.op = OP_ONCLICK; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "ontimer") { 
      int sp = params.indexOf(' ');
      if (sp != -1) {
        inst.op = OP_ONTIMER;
        String p1 = params.substring(0, sp); p1.trim();
        inst.p1 = addToStringPool(p1.c_str()); // ms
        String p2 = params.substring(sp + 1); p2.trim();
        inst.p2 = addToStringPool(p2.c_str()); // label
      }
    }
    else if (cmd == "ongpio")  {
      int sp = params.indexOf(' ');
      if (sp != -1) {
        inst.op = OP_ONGPIO;
        String p1 = params.substring(0, sp); p1.trim();
        inst.p1 = addToStringPool(p1.c_str()); // pin
        String p2 = params.substring(sp + 1); p2.trim();
        inst.p2 = addToStringPool(p2.c_str()); // label
      }
    }
    else if (cmd == "event_exit") { inst.op = OP_EVENT_EXIT; }

    else if (cmd == "circle")       { inst.op = OP_CIRCLE; splitToInst(inst, params, 4); }
    else if (cmd == "fillcircle" || cmd == "fcircle")   { inst.op = OP_FILLCIRCLE; splitToInst(inst, params, 4); }
    else if (cmd == "rect" || cmd == "fillrect" || cmd == "fastfill") { inst.op = OP_RECT; splitToInst(inst, params, 5); }
    else if (cmd == "drawrect" || cmd == "drect")     { inst.op = OP_DRAWRECT; splitToInst(inst, params, 5); }
    else if (cmd == "shadow")       { inst.op = OP_SHADOW; splitToInst(inst, params, 4); }
    else if (cmd == "cursor")       { inst.op = OP_CURSOR; splitToInst(inst, params, 1); }
    else if (cmd == "showcursor")   { inst.op = OP_CURSOR; inst.p1 = addToStringPool("1"); }
    else if (cmd == "hidecursor")   { inst.op = OP_CURSOR; inst.p1 = addToStringPool("0"); }
    else if (cmd == "square")       { inst.op = OP_SQUARE; splitToInst(inst, params, 3); }
    else if (cmd == "line")         { inst.op = OP_LINE; splitToInst(inst, params, 5); }
    else if (cmd == "pixel")        { inst.op = OP_PIXEL; splitToInst(inst, params, 3); }
    else if (cmd == "drawbmp")      { inst.op = OP_DRAWBMP; splitToInst(inst, params, 3); }
    else if (cmd == "settext")      { inst.op = OP_SETTEXT; splitToInst(inst, params, 4); }
    else if (cmd == "progressbar")  { inst.op = OP_PROGRESSBAR; splitToInst(inst, params, 4); }
    else if (cmd == "button")       { inst.op = OP_BUTTON; inst.p1 = addToStringPool(params.c_str()); }
    
    else if (cmd == "goto")         { inst.op = OP_GOTO; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "gosub")        { inst.op = OP_GOSUB; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "return" || cmd == "ret") { 
      inst.op = OP_RETURN; 
      params.trim();
      inst.p1 = (params.length() > 0) ? addToStringPool(params.c_str()) : -1;
    }
    
    else if (cmd == "if") { 
      inst.op = OP_IF; 
      String p = params;
      String pL = p; pL.toLowerCase();
      int thenIdx = pL.indexOf("then");
      if (thenIdx != -1) {
          String cond = p.substring(0, thenIdx); cond.trim();
          String action = p.substring(thenIdx + 4); action.trim();
          inst.p1 = addToStringPool(cond.c_str());
          if (action.length() > 0) {
            inst.p2 = -2; // Marker for single-line IF
            inst.p3 = addToStringPool(action.c_str());
          }
      } else {
          inst.p1 = addToStringPool(p.c_str()); 
      }
    }
    else if (cmd == "else")         { inst.op = OP_ELSE; }
    else if (cmd == "elseif" || cmd == "elif") { inst.op = OP_ELSEIF; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "endif")        { inst.op = OP_ENDIF; }
    else if (cmd == "while")        { inst.op = OP_WHILE; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "wend" || cmd == "endwhile") { inst.op = OP_WEND; }
    else if (cmd == "for") {
      inst.op = OP_FOR; 
      String p = params; p.trim();

      // Parantezleri temizle: FOR (i, 0, 350, 10) -> FOR i, 0, 350, 10
      if (p.startsWith("(") && p.endsWith(")")) {
        p = p.substring(1, p.length() - 1);
        p.trim();
      }

      // Tab'ları boşluğa çevir ve çift boşlukları yok et! 🛡️
      p.replace('\t', ' ');
      while (p.indexOf("  ") != -1) p.replace("  ", " ");

      auto parseVal = [](String s) -> int32_t {
        s.trim();
        if (isNumberLiteral(s) && s.indexOf('.') == -1) {
          long v = s.toInt();
          if (v >= -(1L<<28) && v < (1L<<28)) return (int32_t)(PTAG_INT | (v & 0x1FFFFFFF));
        }
        return addToStringPool(s.c_str());
      };

      String pU = p; pU.toUpperCase();
      int eq = p.indexOf('='); 
      int to = pU.indexOf(" TO ");
      
      if (eq != -1 && to != -1) {
        String vn = p.substring(0, eq); vn.trim();
        inst.p1 = getVariableId(vn, true);
        inst.p2 = parseVal(p.substring(eq + 1, to));

        int stepIdx = pU.indexOf(" STEP ");
        if (stepIdx != -1) {
          String endStr = p.substring(to + 4, stepIdx); endStr.trim();
          String stepStr = p.substring(stepIdx + 6); stepStr.trim();
          inst.p3 = parseVal(endStr);   // end
          inst.p4 = parseVal(stepStr);  // step
        } else {
          String endStr = p.substring(to + 4); endStr.trim();
          String endValStr = endStr;
          inst.p3 = parseVal(endValStr); // end
          inst.p4 = (int32_t)(PTAG_INT | 1); // Default step = 1
        }
      } else {
        // Space / comma separated syntax: FOR var start end [step]
        p.replace(',', ' ');
        while (p.indexOf("  ") != -1) p.replace("  ", " ");
        char vn[32], s1[32], s2[32], s3[32];
        vn[0] = s1[0] = s2[0] = s3[0] = '\0';
        int n = sscanf(p.c_str(), "%31s %31s %31s %31s", vn, s1, s2, s3);
        if (n >= 3) {
          inst.p1 = getVariableId(vn, true);
          inst.p2 = parseVal(s1);
          inst.p3 = parseVal(s2);
          inst.p4 = (n >= 4) ? parseVal(s3) : (int32_t)(PTAG_INT | 1);
        }
      }
    }
    else if (cmd == "next")         { inst.op = OP_NEXT; }

    else if (cmd == "set" || cmd == "math") {
      // Hem 'set x = 10' hem de 'set x 10' formatlarını destekle
      int eq = params.indexOf('=');
      String vn, valStr;
      if (eq != -1) {
        vn = params.substring(0, eq); vn.trim();
        valStr = params.substring(eq + 1); valStr.trim();
      } else {
        int sp = params.indexOf(' ');
        if (sp != -1) {
          vn = params.substring(0, sp); vn.trim();
          valStr = params.substring(sp + 1); valStr.trim();
        }
      }
      if (vn.length() > 0) {
        inst.op = (cmd == "set") ? OP_SET : OP_MATH;
        inst.p1 = getVariableId(vn, true);
        // Eğer değer R0..R1023 gibi bir Register ise PTAG_REG ile etiketle ⚡
        if (valStr.length() >= 2 && (valStr[0] == 'R' || valStr[0] == 'r') && isdigit(valStr[1])) {
          int ridx = valStr.substring(1).toInt();
          if (ridx >= 0 && ridx < VM_REGISTER_COUNT) {
            inst.p2 = (int32_t)(PTAG_REG | (ridx & 0x3FF));
          } else inst.p2 = addToStringPool(valStr.c_str());
        }
        // Değer bir sayı ise PTAG_INT olarak göm, değilse Pool'a at
        else if (isNumberLiteral(valStr) && valStr.indexOf('.') == -1) {
           long v = valStr.toInt();
           if (v >= -268435456 && v <= 268435455) {
             inst.p2 = (int32_t)(PTAG_INT | (v & 0x1FFFFFFF));
           } else inst.p2 = addToStringPool(valStr.c_str());
        } else {
           inst.p2 = addToStringPool(valStr.c_str());
        }
      }
    }
    else if (cmd == "add" || cmd == "sub" || cmd == "mul" || cmd == "div" || cmd == "mod") {
      int s1 = params.indexOf(' ');
      if (s1 != -1) {
        String vn = params.substring(0, s1); vn.trim();
        inst.p1 = getVariableId(vn, true);
        String amtStr = params.substring(s1+1); amtStr.trim();
        inst.p2 = addToStringPool(amtStr.c_str()); // amt
        uint8_t op=OP_ADD;
        if(cmd=="sub")op=OP_SUB;else if(cmd=="mul")op=OP_MUL;else if(cmd=="div")op=OP_DIV;else if(cmd=="mod")op=OP_MOD;
        inst.op=op;
      }
    }
    else if (cmd == "inc") { inst.p1 = getVariableId(params, true); inst.op = OP_INC; }
    else if (cmd == "dec") { inst.p1 = getVariableId(params, true); inst.op = OP_DEC; }
    
    else if (cmd == "seed") { inst.op = OP_SEED; parseMathArg(inst, params); }
    else if (cmd == "sqrt") { inst.op = OP_SQRT; parseMathArg(inst, params); }
    else if (cmd == "pow")  { inst.op = OP_POW;  splitToInst(inst, params, 2); }
    else if (cmd == "sin")  { inst.op = OP_SIN;  parseMathArg(inst, params); }
    else if (cmd == "cos")  { inst.op = OP_COS;  parseMathArg(inst, params); }
    else if (cmd == "tan")  { inst.op = OP_TAN;  parseMathArg(inst, params); }
    else if (cmd == "atan2"){ inst.op = OP_ATAN2;splitToInst(inst, params, 2); }
    
    else if (cmd == "vec2_add") { inst.op = OP_VEC2_ADD; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "vec2_sub") { inst.op = OP_VEC2_SUB; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "vec2_mul") { inst.op = OP_VEC2_MUL; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "vec2_dot") { inst.op = OP_VEC2_DOT; inst.p1 = addToStringPool(params.c_str()); }

    else if (cmd == "try")   { inst.op = OP_TRY; }
    else if (cmd == "catch") { inst.op = OP_CATCH; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "endtry") { inst.op = OP_ENDTRY; }
    else if (cmd == "throw") { inst.op = OP_THROW; inst.p1 = addToStringPool(params.c_str()); }

    else if (cmd == "wss_connect") { inst.op = OP_WSS_CONNECT; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "wss_send")    { inst.op = OP_WSS_SEND;    inst.p1 = addToStringPool(params.c_str()); }
    

    else if (cmd == "random") { inst.op = OP_RANDOM; splitToInst(inst, params, 2); }
    else if (cmd == "abs")    { inst.op = OP_ABS;    inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "round")  { inst.op = OP_ROUND;  inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "min")    { inst.op = OP_MIN;    inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "max")    { inst.op = OP_MAX;    inst.p1 = addToStringPool(params.c_str()); }
    
    else if (cmd == "concat")    { inst.op = OP_CONCAT;    inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "strlen")    { inst.op = OP_STRLEN;    inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "substring") { inst.op = OP_SUBSTRING; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "toint")     { inst.op = OP_TOINT;     inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "toupper")   { inst.op = OP_TOUPPER;   inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "tolower")   { inst.op = OP_TOLOWER;   inst.p1 = addToStringPool(params.c_str()); }

    else if (cmd == "wait")  { inst.op = OP_WAIT; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "yield") { inst.op = OP_YIELD; }
    else if (cmd == "log")   { inst.op = OP_LOG; inst.p1 = addToStringPool(params.c_str()); }

    else if (cmd == "httpget")   { inst.op = OP_HTTPGET;   inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "httppost")  { inst.op = OP_HTTPPOST;  inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "jsonparse") { inst.op = OP_JSONPARSE; }
    else if (cmd == "jsonget")   { inst.op = OP_JSONGET;   inst.p1 = addToStringPool(params.c_str()); }

    else if (cmd == "play")  { inst.op = OP_PLAY;  inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "audio") { inst.op = OP_AUDIO; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "tone" || cmd == "beep") { inst.op = OP_TONE; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "getmouse") { 
      inst.op = OP_GETMOUSE; 
      String p = params; p.replace(",", " "); p.trim();
      char v1[32], v2[32], v3[32], v4[32], v5[32];
      int n = sscanf(p.c_str(), "%31s %31s %31s %31s %31s", v1, v2, v3, v4, v5);
      if (n >= 1) inst.p1 = getVariableId(v1, true);
      if (n >= 2) inst.p2 = getVariableId(v2, true);
      if (n >= 3) inst.p3 = getVariableId(v3, true);
      if (n >= 4) inst.p4 = getVariableId(v4, true);
      if (n >= 5) inst.p5 = getVariableId(v5, true);
    }
    else if (cmd == "getkey")   { inst.op = OP_GETKEY;   inst.p1 = getVariableId(params, true); }
    else if (cmd == "iskeydown") { 
      inst.op = OP_ISKEYDOWN; 
      int sp = params.indexOf(' ');
      if (sp != -1) {
        String hidStr = params.substring(0, sp); hidStr.trim();
        String varStr = params.substring(sp+1); varStr.trim();
        // First param can be number or expr (pool)
        if (isNumberLiteral(hidStr)) inst.p1 = (int32_t)(PTAG_INT | (hidStr.toInt() & 0x1FFFFFFF));
        else inst.p1 = addToStringPool(hidStr.c_str());
        // Second param MUST be variable ID
        inst.p2 = getVariableId(varStr, true);
      }
    }
    else if (cmd == "lastkeydown") { inst.op = OP_LASTKEY; inst.p1 = getVariableId(params, true); }
    else if (cmd == "getkeyevent") { 
       inst.op = OP_GETKEYEVENT; 
       int sp = params.indexOf(' ');
       if (sp != -1) {
         inst.p1 = getVariableId(params.substring(0, sp), true);
         inst.p2 = getVariableId(params.substring(sp+1), true);
       }
    }
    else if (cmd == "gamepad") {
      inst.op = OP_GETGAMEPAD;
      int sp = params.indexOf(' ');
      if (sp != -1) {
        String pStr = params.substring(0, sp); pStr.trim();
        String rem = params.substring(sp+1); rem.trim();
        int sp2 = rem.indexOf(' ');
        if (sp2 != -1) {
          String btnStr = rem.substring(0, sp2); btnStr.trim();
          String varStr = rem.substring(sp2+1); varStr.trim();
          if (isNumberLiteral(pStr)) inst.p1 = (int32_t)(PTAG_INT | (pStr.toInt() & 0x1FFFFFFF));
          else inst.p1 = addToStringPool(pStr.c_str());
          inst.p2 = addToStringPool(btnStr.c_str());
          inst.p3 = getVariableId(varStr, true);
        }
      }
    }
    else if (cmd == "gamepadanalog" || cmd == "gameadanalog") {
      inst.op = OP_GETGAMEPADANALOG;
      int sp = params.indexOf(' ');
      if (sp != -1) {
        String pStr = params.substring(0, sp); pStr.trim();
        String rem = params.substring(sp+1); rem.trim();
        int sp2 = rem.indexOf(' ');
        if (sp2 != -1) {
          String axStr = rem.substring(0, sp2); axStr.trim();
          String varStr = rem.substring(sp2+1); varStr.trim();
          if (isNumberLiteral(pStr)) inst.p1 = (int32_t)(PTAG_INT | (pStr.toInt() & 0x1FFFFFFF));
          else inst.p1 = addToStringPool(pStr.c_str());
          inst.p2 = addToStringPool(axStr.c_str());
          inst.p3 = getVariableId(varStr, true);
        }
      }
    }


    else if (cmd == "wifibegin")     { inst.op = OP_WIFIBEGIN;     inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "wifidisconnect") { inst.op = OP_WIFIDISCONNECT; }
    else if (cmd == "wifistatus")    { inst.op = OP_WIFISTATUS; }
    else if (cmd == "getip")         { inst.op = OP_GETIP; }
    else if (cmd == "getmac")        { inst.op = OP_GETMAC; }
    else if (cmd == "getgateway" || cmd == "getgw") { inst.op = OP_GETGW; }
    else if (cmd == "ping")          { inst.op = OP_PING; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "udpsend")       { inst.op = OP_UDPSEND; splitToInst(inst, params, 3); }
    else if (cmd == "udplog")        { inst.op = OP_UDPLOG;  inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "udpbegin")      { inst.op = OP_UDPBEGIN; inst.p1 = addToStringPool(params.c_str()); }

    else if (cmd == "fileread")   { inst.op = OP_FILEREAD;   inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "filewrite")  { inst.op = OP_FILEWRITE;  splitToInst(inst, params, 2); }
    else if (cmd == "fileappend") { inst.op = OP_FILEAPPEND; splitToInst(inst, params, 2); }
    else if (cmd == "pinmode")    { inst.op = OP_PINMODE;    inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "digitalwrite"){ inst.op = OP_DIGITALWRITE; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "digitalread") { inst.op = OP_DIGITALREAD; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "analogread")  { inst.op = OP_ANALOGREAD;  inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "filesize")   { inst.op = OP_FILESIZE;   inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "filecopy")   { inst.op = OP_FILECOPY;   inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "filefind")   { inst.op = OP_FILEFIND;   inst.p1 = addToStringPool(params.c_str()); }

    else if (cmd == "array")   { inst.op = OP_ARRAY;   inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "aset")    { inst.op = OP_ASET;    splitToInst(inst, params, 3); }
    else if (cmd == "aget")    { inst.op = OP_AGET;    splitToInst(inst, params, 3); }
    else if (cmd == "alen")    { inst.op = OP_ALEN;    inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "aset2d")  { inst.op = OP_ASET2D;  splitToInst(inst, params, 4); }
    else if (cmd == "aget2d")  { inst.op = OP_AGET2D;  splitToInst(inst, params, 4); }
    else if (cmd == "floor")   { inst.op = OP_FLOOR;   inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "ceil")    { inst.op = OP_CEIL;    inst.p1 = addToStringPool(params.c_str()); }
    
    else if (cmd == "ipc")   { inst.op = OP_IPC; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "settext") { inst.op = OP_SETTEXT; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "loadsprite") { inst.op = OP_LOADSPRITE; splitToInst(inst, params, 2); }
    else if (cmd == "drawsprite" || cmd == "fastsprite") { inst.op = OP_DRAWSPRITE; splitToInst(inst, params, 3); }
    else if (cmd == "profile") { inst.op = OP_PROFILE; inst.p1 = addToStringPool(params.c_str()); }

    // ── TURBO Register Komutları ────────────────────────────────
    // Sözdizimi:
    //   rload  RD <expr>        — R[d] = expr değeri
    //   rsave  <var> RD         — var = R[d]
    //   radd   RD RA RB         — R[d] = R[a] + R[b]
    //   rsub   RD RA RB         — R[d] = R[a] - R[b]
    //   rmul   RD RA RB         — R[d] = R[a] * R[b]
    //   rdiv   RD RA RB         — R[d] = R[a] / R[b]
    //   rmov   RD RS            — R[d] = R[s]
    //
    else if (cmd == "rload") {
      // rload RD <expr>  — R[d] = expr
      int sp = params.indexOf(' ');
      if (sp != -1) {
        inst.op = OP_RMOV; // p3=-1: rload path
        String rd = params.substring(0, sp); rd.trim();
        int ridx = (rd.length() > 1 && (rd[0]=='R'||rd[0]=='r')) ? rd.substring(1).toInt() : rd.toInt();
        inst.p1 = (int32_t)(PTAG_REG | (ridx & 0x3FF));
        inst.p3 = -1; // rload sentinel
        String exprStr = params.substring(sp+1); exprStr.trim();
        if (isNumberLiteral(exprStr)) {
          if (exprStr.indexOf('.') == -1) {
            long ival = strtol(exprStr.c_str(), nullptr, 0);
            if (ival >= -(1L << 28) && ival < (1L << 28)) {
              inst.p2 = (int32_t)(PTAG_INT | ((int32_t)ival & 0x1FFFFFFF));
            } else inst.p2 = addToStringPool(exprStr.c_str());
          } else {
            inst.p2 = addToStringPool(exprStr.c_str());
          }
        } else {
          inst.p2 = addToStringPool(exprStr.c_str());
        }
      }
    }
    else if (cmd == "rsave") {
      // rsave <var> RD  veya  rsave RD <var>  ->  SET <var> R[d]
      int sp = params.indexOf(' ');
      if (sp != -1) {
        inst.op = OP_SET;
        String p1Str = params.substring(0, sp); p1Str.trim();
        String p2Str = params.substring(sp+1);  p2Str.trim();
        
        // Eğer p1Str bir Register ise ("R5", "r12") -> rsave RD <var>
        if (p1Str.length() >= 2 && (p1Str[0]=='R'||p1Str[0]=='r') && isdigit(p1Str[1])) {
          int ridx = p1Str.substring(1).toInt();
          p2Str.toLowerCase();
          inst.p1 = getVariableId(p2Str, true);
          inst.p2 = (int32_t)(PTAG_REG | (ridx & 0x3FF));
        } else {
          // rsave <var> RD
          int ridx = (p2Str.length() > 1 && (p2Str[0]=='R'||p2Str[0]=='r')) ? p2Str.substring(1).toInt() : p2Str.toInt();
          p1Str.toLowerCase();
          inst.p1 = getVariableId(p1Str, true);
          inst.p2 = (int32_t)(PTAG_REG | (ridx & 0x3FF));
        }
      }
    }
    else if (cmd == "rmov") {
      // rmov RD RS
      inst.op = OP_RMOV;
      int sp = params.indexOf(' ');
      if (sp != -1) {
        String rd = params.substring(0, sp); rd.trim();
        String rs = params.substring(sp+1);  rs.trim();
        int rdid = (rd.length()>1&&(rd[0]=='R'||rd[0]=='r')) ? rd.substring(1).toInt() : rd.toInt();
        int rsid = (rs.length()>1&&(rs[0]=='R'||rs[0]=='r')) ? rs.substring(1).toInt() : rs.toInt();
        inst.p1 = (int32_t)(PTAG_REG | (rdid & 0x3FF));
        inst.p2 = (int32_t)(PTAG_REG | (rsid & 0x3FF));
        inst.p3 = 0; // sentinel: "load from register, not expr"
      }
    }
    else if (cmd == "radd" || cmd == "rsub" || cmd == "rmul" || cmd == "rdiv") {
      // radd RD RA RB
      inst.op = (cmd=="radd")?OP_RADD:(cmd=="rsub")?OP_RSUB:(cmd=="rmul")?OP_RMUL:OP_RDIV;
      char rd[8],ra[8],rb[8];
      if (sscanf(params.c_str(), "%s %s %s", rd, ra, rb) >= 3) {
        auto parseReg = [](const char* s) -> int32_t {
          int ridx = (strlen(s)>1 && (s[0]=='R'||s[0]=='r')) ? atoi(s+1) : atoi(s);
          return (int32_t)(PTAG_REG | (ridx & 0x3FF));
        };
        inst.p1 = parseReg(rd);
        inst.p2 = parseReg(ra);
        inst.p3 = parseReg(rb);
      }
    }
    // ── TURBO Grafik Register Komutları ────────────────────────────────
    // rpixel  RX RY [RC]           — piksel çiz, renk opsiyonel
    // rline   RX1 RY1 RX2 RY2 [RC] — çizgi çiz, renk opsiyonel
    // rsetcolor RR RG RB           — themeAccent'i register'lardan ayarla
    else if (cmd == "rpixel") {
      inst.op = OP_RPIXEL;
      char ra[8], rb[8], rc[8];
      int n = sscanf(params.c_str(), "%s %s %s", ra, rb, rc);
      auto pr = [](const char* s) -> int {
        return (strlen(s)>1 && (s[0]=='R'||s[0]=='r')) ? atoi(s+1) : atoi(s);
      };
      inst.p1 = (n >= 1) ? pr(ra) : -1; // X reg
      inst.p2 = (n >= 2) ? pr(rb) : -1; // Y reg
      inst.p3 = (n >= 3) ? pr(rc) : -1; // Color reg (-1 = themeAccent kullan)
    }
    else if (cmd == "rline") {
      inst.op = OP_RLINE;
      char r1[8],r2[8],r3[8],r4[8],r5[8];
      int n = sscanf(params.c_str(), "%s %s %s %s %s", r1,r2,r3,r4,r5);
      auto pr = [](const char* s) -> int {
        return (strlen(s)>1 && (s[0]=='R'||s[0]=='r')) ? atoi(s+1) : atoi(s);
      };
      inst.p1 = (n>=1)?pr(r1):-1; // X1
      inst.p2 = (n>=2)?pr(r2):-1; // Y1
      inst.p3 = (n>=3)?pr(r3):-1; // X2
      inst.p4 = (n>=4)?pr(r4):-1; // Y2
      inst.p5 = (n>=5)?pr(r5):-1; // Color (-1 = themeAccent)
    }
    else if (cmd == "rsetcolor") {
      inst.op = OP_RSETCOLOR;
      char rr[8],rg[8],rb[8];
      int n = sscanf(params.c_str(), "%s %s %s", rr,rg,rb);
      auto pr = [](const char* s) -> int {
        return (strlen(s)>1 && (s[0]=='R'||s[0]=='r')) ? atoi(s+1) : atoi(s);
      };
      inst.p1 = (n>=1)?pr(rr):-1;
      inst.p2 = (n>=2)?pr(rg):-1;
      inst.p3 = (n>=3)?pr(rb):-1;
    }
    else if (cmd == "rget_ind" || cmd == "rset_ind") {
      inst.op = (cmd == "rget_ind") ? OP_RGET_IND : OP_RSET_IND;
      char r1[8], r2[8];
      if (sscanf(params.c_str(), "%s %s", r1, r2) >= 2) {
        auto pr = [](const char* s) -> int {
          return (strlen(s)>1 && (s[0]=='R'||s[0]=='r')) ? atoi(s+1) : atoi(s);
        };
        inst.p1 = pr(r1);
        inst.p2 = pr(r2);
      }
    }
    // ── Evrensel Donanim Protokolleri (I2C & SPI) ──
    else if (cmd == "i2c_begin")      { inst.op = OP_I2C_BEGIN; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_write")      { inst.op = OP_I2C_WRITE; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_write16")    { inst.op = OP_I2C_WRITE16; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_read")       { inst.op = OP_I2C_READ; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_read_s16")   { inst.op = OP_I2C_READ_S16; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_read_s16le") { inst.op = OP_I2C_READ_S16LE; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_read_u16")   { inst.op = OP_I2C_READ_U16; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_read_u16le") { inst.op = OP_I2C_READ_U16LE; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_read_u8")    { inst.op = OP_I2C_READ_U8; splitToInst(inst, params, 3); }
    else if (cmd == "i2c_scan")       { inst.op = OP_I2C_SCAN; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "spi_begin")      { inst.op = OP_SPI_BEGIN; splitToInst(inst, params, 4); }
    else if (cmd == "spi_select")     { inst.op = OP_SPI_SELECT; splitToInst(inst, params, 1); }
    else if (cmd == "spi_deselect")   { inst.op = OP_SPI_DESELECT; splitToInst(inst, params, 1); }
    else if (cmd == "spi_transfer")   { inst.op = OP_SPI_TRANSFER; splitToInst(inst, params, 2); }
    else if (cmd == "spi_write")      { inst.op = OP_SPI_WRITE; splitToInst(inst, params, 1); }
    else if (cmd == "spi_read")       { inst.op = OP_SPI_READ; splitToInst(inst, params, 1); }
    else if (cmd == "local")          { inst.op = OP_LOCAL; inst.p1 = addToStringPool(params.c_str()); }
    else if (cmd == "exit" || cmd == "end") { inst.op = OP_EXIT; }
    else if (cmd == "nop")    { inst.op = OP_NOP; }

    // Fallback: If unknown but has '=', assume SET
    // Fallback: If unknown but has '=', assume SET
    // Assignment: x = 5 (Immediate execution)
    if (inst.op == OP_UNKNOWN && line.indexOf('=') != -1) {
      int eq = line.indexOf('=');
      String vn = line.substring(0, eq); vn.trim();
      String p2 = line.substring(eq + 1); p2.trim();
      
      // If it's a known variable or looks like one, treat as SET
      inst.op = OP_SET; 
      inst.p1 = getVariableId(vn, true);
      inst.p2 = addToStringPool(p2.c_str());
    }

    if (inst.op == OP_UNKNOWN) {
      String errStr = "Hata L" + String(i+1) + ": Tanimsiz komut '" + cmd + "'";
      logToFile("[VM-ERR] " + errStr);
      Serial.printf("[VM-ERR] %s\n", errStr.c_str());
      addEsdosOutput("[VM-ERR] " + errStr);
      if (lastUnknownCmd.length() == 0) lastUnknownCmd = cmd;
      scriptErrorLine = i + 1;
      unknown_ops++;
    }
  }
  // --- PASS 2: Labels & Control Flow Fixes ---
  int ifStack[16]; int ifStackTop = -1;
  int whileStack[16]; int whileStackTop = -1;
  int forStack[16]; int forStackTop = -1;

  for (int i = 0; i < scriptLineCount; i++) {
    uint8_t op = scriptProgram[i].op;
    
   // Label resolution for jumps
    if (op == OP_GOTO || op == OP_GOSUB || op == OP_ONCLICK) {
      const char* lblName = getPooledString(scriptProgram[i].p1);
      int tgt = findScriptLabel(lblName);
      if (tgt != -1) {
        scriptProgram[i].p1 = tgt; // Etiket bulundu, satır indeksine dönüştür
      } else {
        String errStr = "Satir " + String(i+1) + ": Bulunamayan etiket '" + String(lblName) + "'";
        logToFile("[VM-ERR] " + errStr);
        Serial.printf("[VM-ERR] %s\n", errStr.c_str());
        addEsdosOutput("[VM-ERR] " + errStr);
        if (lastUnknownCmd.length() == 0) {
          lastUnknownCmd = "Etiket bulunamadi: " + String(lblName);
          scriptErrorLine = i + 1;
        }
        unknown_ops++;
      }
    }
    else if (op == OP_ONTIMER || op == OP_ONGPIO) {
      const char* lblName = getPooledString(scriptProgram[i].p2);
      int tgt = findScriptLabel(lblName);
      if (tgt != -1) {
        scriptProgram[i].p2 = tgt;
      } else {
        String errStr = "Satir " + String(i+1) + ": Bulunamayan etiket '" + String(lblName) + "'";
        logToFile("[VM-ERR] " + errStr);
        Serial.printf("[VM-ERR] %s\n", errStr.c_str());
        addEsdosOutput("[VM-ERR] " + errStr);
        if (lastUnknownCmd.length() == 0) {
          lastUnknownCmd = "Etiket bulunamadi: " + String(lblName);
          scriptErrorLine = i + 1;
        }
        unknown_ops++;
      }
    }

    else if (op == OP_FUNC) {
      const char* fnName = getPooledString(scriptProgram[i].p1);
      if (fnName && scriptFunctionCount < MAX_FUNCTIONS) {
        scriptFunctions[scriptFunctionCount].name = String(fnName);
        scriptFunctions[scriptFunctionCount].startLine = i + 1;
        scriptFunctionCount++;
      }
    }

    // Control Flow Pre-calculation (JUMP Targets)
    else if (op == OP_IF) {
       if (ifStackTop < 15) ifStack[++ifStackTop] = i;
    }
    else if (op == OP_ELSE || op == OP_ELSEIF) {
       if (ifStackTop >= 0) {
          scriptProgram[ifStack[ifStackTop]].p2 = i; // IF/ELSEIF jumps here if false
          ifStack[ifStackTop] = i; // New anchor
       } else {
          String errStr = "Satir " + String(i+1) + ": Eslesmeyen ELSE/ELSEIF";
          logToFile("[VM-ERR] " + errStr);
          if (lastUnknownCmd.length() == 0) { lastUnknownCmd = "Eslesmeyen ELSE"; scriptErrorLine = i + 1; }
          unknown_ops++;
       }
    }
    else if (op == OP_ENDIF) {
       if (ifStackTop >= 0) {
          scriptProgram[ifStack[ifStackTop]].p2 = i; // IF/ELSEIF jumps to ENDIF index if false
          ifStackTop--;
       } else {
          String errStr = "Satir " + String(i+1) + ": Eslesmeyen ENDIF";
          logToFile("[VM-ERR] " + errStr);
          if (lastUnknownCmd.length() == 0) { lastUnknownCmd = "Eslesmeyen ENDIF"; scriptErrorLine = i + 1; }
          unknown_ops++;
       }
    }
    else if (op == OP_WHILE) {
       if (whileStackTop < 15) whileStack[++whileStackTop] = i;
    }
    else if (op == OP_WEND) {
       if (whileStackTop >= 0) {
          int start = whileStack[whileStackTop];
          scriptProgram[i].p1 = start; // WEND/ENDWHILE jumps to WHILE
          scriptProgram[start].p2 = i; // WHILE jumps to WEND+1 if false
          whileStackTop--;
       } else {
          String errStr = "Satir " + String(i+1) + ": Eslesmeyen WEND/ENDWHILE";
          logToFile("[VM-ERR] " + errStr);
          if (lastUnknownCmd.length() == 0) { lastUnknownCmd = "Eslesmeyen WEND"; scriptErrorLine = i + 1; }
          unknown_ops++;
       }
    }
    else if (op == OP_FOR) {
       if (forStackTop < 15) forStack[++forStackTop] = i;
    }
    else if (op == OP_NEXT) {
       if (forStackTop >= 0) {
          int start = forStack[forStackTop];
          scriptProgram[i].p1 = start; // NEXT jumps to FOR
          scriptProgram[start].p5 = i; // FOR jumps to NEXT+1 if false (p5 used because p1-p4 occupied)
          forStackTop--;
       } else {
          String errStr = "Satir " + String(i+1) + ": Eslesmeyen NEXT";
          logToFile("[VM-ERR] " + errStr);
          if (lastUnknownCmd.length() == 0) { lastUnknownCmd = "Eslesmeyen NEXT"; scriptErrorLine = i + 1; }
          unknown_ops++;
       }
    }
  }

  // Unclosed blocks check
  if (ifStackTop >= 0) {
    int line = ifStack[ifStackTop] + 1;
    String errStr = "Satir " + String(line) + ": Kapatilmamis IF blogu (ENDIF eksik)";
    logToFile("[VM-ERR] " + errStr);
    if (lastUnknownCmd.length() == 0) { lastUnknownCmd = "Kapatilmamis IF (ENDIF eksik)"; scriptErrorLine = line; }
    unknown_ops++;
  }
  if (whileStackTop >= 0) {
    int line = whileStack[whileStackTop] + 1;
    String errStr = "Satir " + String(line) + ": Kapatilmamis WHILE blogu (WEND eksik)";
    logToFile("[VM-ERR] " + errStr);
    if (lastUnknownCmd.length() == 0) { lastUnknownCmd = "Kapatilmamis WHILE (WEND eksik)"; scriptErrorLine = line; }
    unknown_ops++;
  }
  if (forStackTop >= 0) {
    int line = forStack[forStackTop] + 1;
    String errStr = "Satir " + String(line) + ": Kapatilmamis FOR blogu (NEXT eksik)";
    logToFile("[VM-ERR] " + errStr);
    if (lastUnknownCmd.length() == 0) { lastUnknownCmd = "Kapatilmamis FOR (NEXT eksik)"; scriptErrorLine = line; }
    unknown_ops++;
  }
  
  if (unknown_ops > 0) {
    String failMsg = "[VM] Derleme Basarisiz (" + String(unknown_ops) + " Hata). Ilk Hata Satir " + String(scriptErrorLine) + ": " + lastUnknownCmd;
    Serial.println(failMsg);
    logToFile(failMsg);
    addEsdosOutput(failMsg);
    return false;
  }
  Serial.printf("[VM] Script Compiled: %d lines, %d labels. Memory Pool: %d bytes.\n", scriptLineCount, scriptLabelCount, scriptStringPoolPtr);
  return true;
}

// Helper to load files recursively for INCLUDE & IMPORT (#pragma once protected)
static void internalLoadLines(String filePath, int recursion) {
  if (recursion > 8) { logToFile("[VM-ERR] INCLUDE/IMPORT recursion limit!"); return; }
  filePath.trim();
  if (filePath.startsWith("\"") && filePath.endsWith("\"")) {
    filePath = filePath.substring(1, filePath.length() - 1);
  }

  // 🛡️ Çift Dahil Etme Koruması (Double Inclusion / #pragma once Guard)
  for (const auto& inc : includedFiles) {
    if (inc.equalsIgnoreCase(filePath)) {
      return; // Bu dosya zaten derlendi, tekrar dahil etme!
    }
  }

  if (!sdCardPresent) return;

  // Dosya bulma: Doğrudan yoksa ve /libs/ ile başlamıyorsa, /libs/ klasörünü de dene!
  if (!SD.exists(filePath)) {
    if (!filePath.startsWith("/libs/")) {
      String fallback = "/libs/" + (filePath.startsWith("/") ? filePath.substring(1) : filePath);
      if (SD.exists(fallback)) {
        filePath = fallback;
      } else {
        logToFile("[VM-ERR] File not found: " + filePath);
        return;
      }
    } else {
      logToFile("[VM-ERR] File not found: " + filePath);
      return;
    }
  }

  // Artık kesin dosya yolunu listeye kaydet
  includedFiles.push_back(filePath);
  
  File f = SD.open(filePath);
  if (!f) return;
  char lineBuf[MAX_SCRIPT_LINE_LEN + 16]; // Static buffer
  while (f.available() && scriptLineCount < MAX_SCRIPT_LINES) {
    int len = f.readBytesUntil('\n', lineBuf, MAX_SCRIPT_LINE_LEN + 15);
    lineBuf[len] = 0; if (len > 0 && lineBuf[len-1] == '\r') lineBuf[--len] = 0;
    
    char* lPtr = lineBuf;
    while (*lPtr == ' ' || *lPtr == '\t') lPtr++;
    if (*lPtr == 0 || *lPtr == '#' || (*lPtr == '/' && *(lPtr+1) == '/')) {
      // Check for #pragma once in comments
      String cmt(lPtr); cmt.trim(); cmt.toLowerCase();
      if (cmt == "#pragma once" || cmt == "// #pragma once") continue;
      continue;
    }
    if (strncasecmp(lPtr, "REM ", 4) == 0 || strcasecmp(lPtr, "REM") == 0) continue;

    // Auto-expand single-line IF THEN (v3.2 Robust)
    String rawLine(lPtr); rawLine.trim();
    String rawLineL = rawLine; rawLineL.toLowerCase();
    
    if (rawLineL == "pragma once" || rawLineL == "#pragma once") {
      continue; // Zaten includedFiles ile korunuyor
    }

    if (rawLineL.startsWith("if ")) {
      int thenPos = rawLineL.indexOf("then");
      if (thenPos != -1) {
        String cond = rawLine.substring(3, thenPos); cond.trim();
        String cmd = rawLine.substring(thenPos + 4); cmd.trim();
        
        // Single-line IF: 'if cond then cmd'
        if (cmd.length() > 0 && !cmd.equalsIgnoreCase("then")) {
           if (scriptLineCount < MAX_SCRIPT_LINES - 3) {
             String ifLine = "IF " + cond;
             strncpy(scriptLines[scriptLineCount++], ifLine.c_str(), MAX_SCRIPT_LINE_LEN-1);
             strncpy(scriptLines[scriptLineCount++], cmd.c_str(), MAX_SCRIPT_LINE_LEN-1);
             strncpy(scriptLines[scriptLineCount++], "ENDIF", MAX_SCRIPT_LINE_LEN-1);
           }
           continue;
        } else {
           // Block IF start: 'if cond then' -> just rewrite as 'if cond'
           String ifLine = "IF " + cond;
           strncpy(scriptLines[scriptLineCount++], ifLine.c_str(), MAX_SCRIPT_LINE_LEN-1);
           continue;
        }
      }
    }

    String fullLine(lPtr);
    int startPos = 0;
    while (startPos < (int)fullLine.length()) {
      int semiIdx = fullLine.indexOf(';', startPos);
      String l;
      if (semiIdx != -1) { l = fullLine.substring(startPos, semiIdx); startPos = semiIdx + 1; }
      else { l = fullLine.substring(startPos); startPos = fullLine.length(); }
      // Inline comment (// veya #) temizliği
      int inlineCommentIdx = l.indexOf("//");
      if (inlineCommentIdx != -1) l = l.substring(0, inlineCommentIdx);
      inlineCommentIdx = l.indexOf("#");
      if (inlineCommentIdx != -1) l = l.substring(0, inlineCommentIdx);
      l.trim();
      if (l.length() == 0) continue;

      // INCLUDE & IMPORT desteği
      String lLower = l; lLower.toLowerCase();
      if (lLower == "pragma once" || lLower == "#pragma once") continue;

      if (lLower.startsWith("include ") || lLower.startsWith("import ")) {
        int incOffset = lLower.startsWith("include ") ? 8 : 7;
        String incFile = l.substring(incOffset); incFile.trim();
        if (incFile.startsWith("\"") && incFile.endsWith("\"")) incFile = incFile.substring(1, incFile.length()-1);
        String fullIncPath = incFile.startsWith("/") ? incFile : (filePath.substring(0, filePath.lastIndexOf('/')+1) + incFile);
        internalLoadLines(fullIncPath, recursion + 1);
        continue;
      }

      if (scriptLineCount < MAX_SCRIPT_LINES) {
        strncpy(scriptLines[scriptLineCount], l.c_str(), MAX_SCRIPT_LINE_LEN - 1);
        if (l.startsWith(":")) { 
          String ls = l.substring(1); ls.trim(); 
          addScriptLabel(ls, scriptLineCount); 
        } else if (lLower.startsWith("label ")) { 
          String ls = l.substring(6); ls.trim(); 
          addScriptLabel(ls, scriptLineCount); 
        }
        scriptLineCount++;
      }
    }
  }
  f.close();
}

static void executeCommandInline(String line, int lineNum) {
  line.trim();
  if (line.length() == 0) return;
  int spIdx = line.indexOf(' ');
  String cmd = (spIdx == -1) ? line : line.substring(0, spIdx);
  String params = (spIdx == -1) ? "" : line.substring(spIdx + 1);
  cmd.toLowerCase(); cmd.trim(); params.trim();
  if (cmd == "set") {
      int eq = params.indexOf('=');
      if (eq != -1) {
        String vn = params.substring(0, eq); vn.trim();
        String val = params.substring(eq + 1); val.trim();
        scriptVariables[getVariableId(vn, true)] = evaluateValueToSV(val, 0);
      } else {
        int sp = params.indexOf(' ');
        if (sp != -1) {
          String vn = params.substring(0, sp); vn.trim();
          String val = params.substring(sp + 1); val.trim();
          scriptVariables[getVariableId(vn, true)] = evaluateValueToSV(val, 0);
        }
      }
  } else if (cmd == "gosub") {
      int tgt = findScriptLabel(params);
      if (tgt != -1 && gosubTop < MAX_GOSUB_DEPTH - 1) {
          gosubStack[++gosubTop] = scriptCurrentLine + 1;
          scriptCurrentLine = tgt - 1;
      }
  } else if (cmd == "goto") {
      int tgt = findScriptLabel(params);
      if (tgt != -1) scriptCurrentLine = tgt - 1;
  } else if (cmd == "exit") {
      runningScript = false;
  } else if (line.indexOf('=') != -1) {
      int eq = line.indexOf('=');
      String vn = line.substring(0, eq); vn.trim();
      String val = line.substring(eq + 1); val.trim();
      scriptVariables[getVariableId(vn, true)] = evaluateValueToSV(val, 0);
  }
}

// ─────────────────────────────────────────────
// VM Task
// ─────────────────────────────────────────────
// --- VM Debug Helper: Opcode to String ---
const char* getOpName(uint8_t op) {
    switch(op) {
        case OP_END: return "END"; case OP_PRINT: return "PRINT"; case OP_PRINTLN: return "PRINTLN";
        case OP_CLEAR: return "CLEAR"; case OP_SETCURSOR: return "SETCURSOR"; case OP_SETBGCOLOR: return "SETBGCOLOR";
        case OP_SETTEXTCOLOR: return "SETTEXTCOLOR"; case OP_WAIT: return "WAIT"; case OP_SHOW: return "SHOW";
        case OP_RMOV: return "RMOV"; case OP_RADD: return "RADD"; case OP_RSUB: return "RSUB";
        case OP_RMUL: return "RMUL"; case OP_RDIV: return "RDIV"; case OP_RPIXEL: return "RPIXEL";
        case OP_RLINE: return "RLINE"; case OP_FOR: return "FOR"; case OP_NEXT: return "NEXT";
        case OP_IF: return "IF"; case OP_GOTO: return "GOTO"; case OP_ARRAY: return "ARRAY";
        case OP_ASET: return "ASET"; case OP_AGET: return "AGET"; case OP_PROFILE: return "PROFILE";
        case OP_SET: return "SET"; case OP_RANDOM: return "RANDOM"; case OP_ISKEYDOWN: return "ISKEYDOWN";
        case OP_ADD: return "ADD"; case OP_SUB: return "SUB"; case OP_MUL: return "MUL"; case OP_DIV: return "DIV";
        case OP_ELSE: return "ELSE"; case OP_ENDIF: return "ENDIF";
        case OP_GETMOUSE: return "GETMOUSE"; case OP_RECT: return "RECT"; case OP_DRAWRECT: return "DRAWRECT";
        case OP_SQUARE: return "SQUARE"; case OP_LINE: return "LINE"; case OP_PIXEL: return "PIXEL";
        case OP_GOSUB: return "GOSUB"; case OP_RETURN: return "RETURN"; case OP_ELSEIF: return "ELSEIF";
        case OP_WHILE: return "WHILE"; case OP_WEND: return "WEND"; case OP_FUNC: return "FUNC";
        case OP_ENDFUNC: return "ENDFUNC"; case OP_CALL: return "CALL"; case OP_ONCLICK: return "ONCLICK";
        case OP_ONTIMER: return "ONTIMER"; case OP_ONGPIO: return "ONGPIO"; case OP_EVENT_EXIT: return "EVENT_EXIT";
        case OP_MATH: return "MATH"; case OP_MOD: return "MOD"; case OP_INC: return "INC";
        case OP_DEC: return "DEC"; case OP_SEED: return "SEED"; case OP_ABS: return "ABS";
        case OP_ROUND: return "ROUND"; case OP_MIN: return "MIN"; case OP_MAX: return "MAX";
        case OP_SQRT: return "SQRT"; case OP_POW: return "POW"; case OP_SIN: return "SIN";
        case OP_COS: return "COS"; case OP_TAN: return "TAN"; case OP_ATAN2: return "ATAN2";
        case OP_VEC2_ADD: return "VEC2_ADD"; case OP_VEC2_SUB: return "VEC2_SUB";
        case OP_VEC2_MUL: return "VEC2_MUL"; case OP_VEC2_DOT: return "VEC2_DOT";
        case OP_CONCAT: return "CONCAT"; case OP_STRLEN: return "STRLEN";
        case OP_SUBSTRING: return "SUBSTRING"; case OP_TOINT: return "TOINT";
        case OP_TOUPPER: return "TOUPPER"; case OP_TOLOWER: return "TOLOWER";
        case OP_YIELD: return "YIELD"; case OP_LOG: return "LOG"; case OP_TRY: return "TRY";
        case OP_CATCH: return "CATCH"; case OP_ENDTRY: return "ENDTRY"; case OP_THROW: return "THROW";
        case OP_HTTPGET: return "HTTPGET"; case OP_HTTPPOST: return "HTTPPOST";
        case OP_JSONPARSE: return "JSONPARSE"; case OP_JSONGET: return "JSONGET";
        case OP_WSS_CONNECT: return "WSS_CONNECT"; case OP_WSS_SEND: return "WSS_SEND";
        case OP_PLAY: return "PLAY"; case OP_SFX: return "SFX"; case OP_AUDIO: return "AUDIO";
        case OP_TONE: return "TONE"; case OP_DRAWBMP: return "DRAWBMP";
        case OP_BUTTON: return "BUTTON"; case OP_PROGRESSBAR: return "PROGRESSBAR";
        case OP_GETSCREEN: return "GETSCREEN"; case OP_GETKEY: return "GETKEY";
        case OP_WIFIBEGIN: return "WIFIBEGIN"; case OP_WIFIDISCONNECT: return "WIFIDISCONNECT";
        case OP_WIFISTATUS: return "WIFISTATUS"; case OP_GETIP: return "GETIP";
        case OP_GETMAC: return "GETMAC"; case OP_GETGW: return "GETGW"; case OP_PING: return "PING";
        case OP_FILEREAD: return "FILEREAD"; case OP_FILEWRITE: return "FILEWRITE";
        case OP_FILEAPPEND: return "FILEAPPEND"; case OP_FILESIZE: return "FILESIZE";
        case OP_FILECOPY: return "FILECOPY"; case OP_FILEFIND: return "FILEFIND";
        case OP_PINMODE: return "PINMODE"; case OP_DIGITALWRITE: return "DIGITALWRITE";
        case OP_DIGITALREAD: return "DIGITALREAD"; case OP_ANALOGREAD: return "ANALOGREAD";
        case OP_ASET2D: return "ASET2D"; case OP_AGET2D: return "AGET2D";
        case OP_IPC: return "IPC"; case OP_FLOOR: return "FLOOR"; case OP_CEIL: return "CEIL";
        case OP_FDEF: return "FDEF"; case OP_FEND: return "FEND"; case OP_SETTEXT: return "SETTEXT";
        case OP_EXIT: return "EXIT"; case OP_LOADSPRITE: return "LOADSPRITE";
        case OP_DRAWSPRITE: return "DRAWSPRITE"; case OP_SHADOW: return "SHADOW"; case OP_CURSOR: return "CURSOR"; case OP_LASTKEY: return "LASTKEY";
        case OP_GETKEYEVENT: return "GETKEYEVENT"; case OP_GETGAMEPAD: return "GETGAMEPAD";
        case OP_GETGAMEPADANALOG: return "GETGAMEPADANALOG";
        case OP_SETCOLOR: return "SETCOLOR";
        case OP_I2C_BEGIN: return "I2C_BEGIN"; case OP_I2C_WRITE: return "I2C_WRITE"; case OP_I2C_WRITE16: return "I2C_WRITE16";
        case OP_I2C_READ: return "I2C_READ"; case OP_I2C_READ_S16: return "I2C_READ_S16"; case OP_I2C_READ_S16LE: return "I2C_READ_S16LE";
        case OP_I2C_READ_U16: return "I2C_READ_U16"; case OP_I2C_READ_U16LE: return "I2C_READ_U16LE"; case OP_I2C_READ_U8: return "I2C_READ_U8";
        case OP_I2C_SCAN: return "I2C_SCAN";
        case OP_SPI_BEGIN: return "SPI_BEGIN"; case OP_SPI_SELECT: return "SPI_SELECT"; case OP_SPI_DESELECT: return "SPI_DESELECT";
        case OP_SPI_TRANSFER: return "SPI_TRANSFER"; case OP_SPI_WRITE: return "SPI_WRITE"; case OP_SPI_READ: return "SPI_READ";
        case OP_LOCAL: return "LOCAL";
        default: return "OP";
    }
}

unsigned long scriptStartTime = 0;
static bool vmCursorVisible = true;
static uint32_t themeColorTextBG = 0xFFFFFFFF; // 0xFFFFFFFF = transparent text

void runEyuScriptTask(void* pvParameters) {
  scriptStartTime = millis(); // Set startup time for key protection
  vmCursorVisible = true;
  themeColorTextBG = 0xFFFFFFFF;
  if (WiFi.status() == WL_CONNECTED) {
    configTime(3 * 3600, 0, "pool.ntp.org", "time.nist.gov");
  }
  String filePath = globalScriptPath; runningScript = true;
  setStatusLED(EYU_LED_GREEN); // Green while running script
  desktopMessage = "Running Turbo Script...";
  logToFile("=== " EYUSCRIPT_FULL_NAME " Başlatıldı ===");
  // Clear keyboard states to prevent key leaks from menus/ESDOS
  lastKeyDownHID = 0;
  lastKeyUpHID = 0;
  keyEventAvailable = false;
  scriptKeyAvailable = false;
  scriptKeyBuffer = "";
  for (int i = 0; i < 256; i++) {
    heldKeys[i] = false;
  }
  
  holdingVgaLock = false;
  // Clear VGA Screen to remove EsDOS artifacts before running script
  if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
    videodisplay.fillScreen(themeColorBG);
    videodisplay.show();
    videodisplay.fillScreen(themeColorBG);
    videodisplay.show();
    xSemaphoreGiveRecursive(systemMutex);
  }

  if (!sdCardPresent || !SD.exists(filePath)) { runningScript = false; vTaskDelete(NULL); return; }
  
  if (xSemaphoreTake(sdMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
    scriptLineCount = 0; 
    scriptLabelCount = 0;
    scriptFunctionCount = 0;
    scriptErrorLine = 0;
    scriptStringPoolPtr = 0;
    includedFiles.clear();
    localStackTop = -1;
    for (int i = 0; i < MAX_GOSUB_DEPTH; i++) callRetTargetStack[i] = -1;
    internalLoadLines(filePath, 0);
    xSemaphoreGive(sdMutex);
  }

  // 🛡️ Çelik Zırh 3.1: PSRAM bölgelerini güvenli uyandır (Destructor-Safe Initialization)
  // memset yerine doğrudan C++ kurallarına göre nesne bazlı temizlik
  for(int i=0; i<VM_PSRAM_COUNT; i++) {
    vmPsramRegs[i].type = VAL_NULL;
    vmPsramRegs[i].data.iVal = 0;
    vmPsramRegs[i].sVal = "";
  }
  for(int i=0; i<MAX_SCRIPT_VARS; i++) {
    scriptVariables[i].type = VAL_NULL;
    scriptVariables[i].sVal = "";
    scriptVarNames[i] = "";
  }
  for(int i=0; i<MAX_SCRIPT_ARRAYS; i++) {
    scriptArrays[i].size = 0;
    for(int j=0; j<MAX_ARRAY_SIZE; j++) {
      scriptArrays[i].values[j].type = VAL_NULL;
      scriptArrays[i].values[j].sVal = "";
    }
  }

  // Hibrit Register Temizleme: SRAM tabanlı olanları (R0-R63) sıfırla
  for (int i = 0; i < VM_SRAM_COUNT;   i++) vmSramRegs[i]  = ScriptValue(); 

  lastUnknownCmd = "";
  if (!compileProgram()) {
    String detail = "Derleme Hatasi: Hatali komut '" + lastUnknownCmd + "' bulundu.\nDosya: " + filePath;
    vmGSOD(detail, scriptErrorLine);
  }
  scriptCurrentLine = 0;
  scriptEventCount = 0;
  unsigned long lastEventCheck = 0;
  int instrYieldCounter = 0;
  scriptHasError = false; scriptErrorMsg = "";
  
  // Reset input states for the new script
  bool prevLeftBtn = false;
  while (scriptCurrentLine < scriptLineCount && runningScript) {
    // 0. Emergency Exit & Yield (ALWAYS FIRST)
    esp_task_wdt_reset();
    
    if (instrYieldCounter % 20 == 0) {
      processUSBInput();
    }
    
    // ESC Kontrolü - Muteksten bağımsız hızlı çıkış
    // 🛡️ Çift Katmanlı Koruma: Hem scriptBuffer hem de doğrudan donanım tuş durumu
    if (scriptKeyAvailable || (heldKeys[0x29])) {
      if (scriptKeyBuffer == "0x29" || scriptKeyBuffer == "ESCAPE" || scriptKeyBuffer == "escape" || heldKeys[0x29]) {
        Serial.printf("[VM-EXIT] Emergency ESC exit triggered. scriptKeyBuffer: '%s', heldKeys[0x29]: %d\n", scriptKeyBuffer.c_str(), heldKeys[0x29]);
        runningScript = false;
        scriptKeyAvailable = false;
        if (holdingVgaLock) { xSemaphoreGiveRecursive(systemMutex); holdingVgaLock = false; }
        logToFile("[VM] User Emergency Exit via ESC (HID 0x29)");
        break;
      }
    }

    // Her döngü başında sistemin nefes almasına izin ver (Daha hafif yield)
    if (++instrYieldCounter >= 500) { 
      instrYieldCounter = 0; 
      if (holdingVgaLock) { xSemaphoreGiveRecursive(systemMutex); holdingVgaLock = false; }
      taskYIELD(); 
    }

    if (scriptHasError) {
      // Find nearest CATCH
      int catchLine = -1;
      // Simple implementation: scan forward for OP_CATCH at same level? 
      // Better: terminate for now with the error msg
      break; 
    }
    // 0. Hardware Interrupt Check (Highest Priority)
    for (int i = 0; i < gpioIntCount; i++) {
      if (registeredInterrupts[i].triggered) {
        registeredInterrupts[i].triggered = false;
        if (gosubTop < MAX_GOSUB_DEPTH - 1) {
          gosubStack[++gosubTop] = scriptCurrentLine;
          scriptCurrentLine = registeredInterrupts[i].startLine;
          logToFile("[VM] HW Interrupt Triggered Pin " + String(registeredInterrupts[i].pin));
          break; // Jump to ISR
        }
      }
    }

    unsigned long now = millis();
    if (now - lastEventCheck > 30) {
      lastEventCheck = now;
      for(int i=0; i<scriptEventCount; i++) {
        // 1. Timer Events
        if(scriptEvents[i].type == 1 && now - scriptEvents[i].lastRun >= (unsigned long)scriptEvents[i].p1) {
          scriptEvents[i].lastRun = now;
          if (gosubTop < MAX_GOSUB_DEPTH - 1) {
             gosubStack[++gosubTop] = scriptCurrentLine; scriptCurrentLine = scriptEvents[i].startLine;
          }
        }
        // 2. Click Events (Rising Edge detection)
        else if(scriptEvents[i].type == 0) {
           if (leftButton && !prevLeftBtn) {
             if (gosubTop < MAX_GOSUB_DEPTH - 1) {
               gosubStack[++gosubTop] = scriptCurrentLine; scriptCurrentLine = scriptEvents[i].startLine;
             }
           }
        }
        // 3. GPIO Events (Rising Edge logic simplified)
        else if(scriptEvents[i].type == 2) {
           if(digitalRead(scriptEvents[i].p1) == HIGH) {
              // Simplified: Only pulse on high (No static tracking for now to save complexity)
              if (gosubTop < MAX_GOSUB_DEPTH - 1) {
                gosubStack[++gosubTop] = scriptCurrentLine; scriptCurrentLine = scriptEvents[i].startLine;
              }
           }
        }
      }
      prevLeftBtn = leftButton;
    }

    // Feed WDT every instruction. Yield scheduler every 4000 instructions (no delay, no lock release).
    esp_task_wdt_reset();
    if (++instrYieldCounter >= 4000) {
      instrYieldCounter = 0;
      taskYIELD();
    }

    Instruction& inst = scriptProgram[scriptCurrentLine];
    lineNumber = scriptCurrentLine + 1;

    // Batching logic disabled to prevent systemMutex deadlocks 🛡️
    bool isGraphics = false;
    
    if (isGraphics && !holdingVgaLock) {
      if (xSemaphoreTakeRecursive(systemMutex, 0) == pdTRUE) {
        holdingVgaLock = true;
      } else {
        // Yield shortly and retry once
        taskYIELD();
        if (xSemaphoreTakeRecursive(systemMutex, 0) == pdTRUE) {
           holdingVgaLock = true;
        } else {
           continue; 
        }
      }
    } else if (inst.op == OP_WAIT || inst.op == OP_YIELD || inst.op == OP_SHOW || inst.op == OP_EXIT) {
      if (holdingVgaLock) { xSemaphoreGiveRecursive(systemMutex); holdingVgaLock = false; }
    }

    // Debug logging only when explicitly enabled (vmDebugActive=true for now)
    // Debug logging disabled (v3.3 Stable)
    bool vmLogThis = false; // Turn off for production speed
    if (vmLogThis) {
      Serial.printf("[VM] L%d (Op:%d): P1=%X P2=%X P3=%X\n",
                    lineNumber, inst.op, (uint32_t)inst.p1, (uint32_t)inst.p2, (uint32_t)inst.p3);
    }
    if(inst.op == OP_UNKNOWN) Serial.printf("[VM-WARN] Unknown OP at L%d\n", lineNumber);
 
    // 🔍 Ultra-Okunabilir Telemetri (Her Parametre Deşifre Edilir)
    // 🔍 Ultra-Okunabilir Telemetri (Her Parametre Deşifre Edilir)
    if (vmDebugActive) {
      auto resolveDbg = [](int32_t p, uint8_t op, int paramNum) -> String {
        if (p == -1) return "none";
        uint32_t up = (uint32_t)p;
        uint32_t tag = up & 0xE0000000u;
        if (tag == PTAG_INT) {
          int32_t raw = p & 0x1FFFFFFF;
          if (raw & (1 << 28)) raw |= (int32_t)0xE0000000;
          return String(raw);
        }
        if (tag == PTAG_REG) return "R" + String(p & 0x3FF);
        
        // OP_SET / OP_MATH / OP_ADD / OP_SUB / OP_MUL / OP_DIV / OP_MOD / OP_INC / OP_DEC / OP_ISKEYDOWN parameter 1 or 2 can be variable ID
        if ((op == OP_SET || op == OP_MATH || op == OP_ADD || op == OP_SUB || op == OP_MUL || op == OP_DIV || op == OP_MOD || op == OP_INC || op == OP_DEC || op == OP_FOR || op == OP_ISKEYDOWN || op == OP_LASTKEY) && (paramNum == 1 || (op == OP_ISKEYDOWN && paramNum == 2))) {
          if (p >= 0 && p < scriptVarCount) return String(scriptVarNames[p]);
          return "VarID:" + String(p);
        }

        // Eğer OP_GOTO/GOSUB/OP_NEXT ise ve Pass 2'de resolved olduysa p1 doğrudan Satır Numarasıdır!
        if ((op == OP_GOTO || op == OP_GOSUB || op == OP_NEXT) && paramNum == 1) return "L" + String(p + 1);

        if (p >= 0 && p < scriptStringPoolPtr) {
          const char* str = getPooledString(p);
          if (str) return String(str);
        }
        return "ID:" + String(p);
      };
      String s1 = resolveDbg(inst.p1, inst.op, 1), s2 = resolveDbg(inst.p2, inst.op, 2), s3 = resolveDbg(inst.p3, inst.op, 3);
      if (inst.op == OP_FOR) {
        String s4 = resolveDbg(inst.p4, inst.op, 4);
        Serial.printf("[VM-EXEC] L%d: FOR (%s, %s, %s, step:%s)\n", lineNumber, s1.c_str(), s2.c_str(), s3.c_str(), s4.c_str());
      } else {
        Serial.printf("[VM-EXEC] L%d: %s (%s, %s, %s)\n", lineNumber, getOpName(inst.op), s1.c_str(), s2.c_str(), s3.c_str());
      }
    }

    switch (inst.op) {
      case OP_END: 
      case OP_EXIT:
        Serial.printf("[VM-EXIT] Explicit EXIT or END opcode executed at L%d\n", lineNumber);
        if (holdingVgaLock) { xSemaphoreGive(systemMutex); holdingVgaLock = false; }
        runningScript = false; break;
      case OP_FUNC: { // Skip func body
        int depth = 1;
        while (scriptCurrentLine < scriptLineCount - 1 && depth > 0) {
          scriptCurrentLine++;
          if (scriptProgram[scriptCurrentLine].op == OP_FUNC) depth++;
          else if (scriptProgram[scriptCurrentLine].op == OP_ENDFUNC) depth--;
        }
        break;
      }
      case OP_CALL: {
        String fname = getPooledString(inst.p1);
        int start = -1;
        for(int i=0; i<scriptFunctionCount; i++) { if(scriptFunctions[i].name == fname) { start=scriptFunctions[i].startLine; break; } }
        if (start != -1 && gosubTop < MAX_GOSUB_DEPTH - 1) {
          // Reset arg0..arg7 and n to 0 by default so unpassed arguments never evaluate as strings
          for (int k = 0; k < 8; k++) {
            int vid = getVariableId("arg" + String(k), true);
            if (vid != -1) scriptVariables[vid] = ScriptValue(0);
          }
          int vnDef = getVariableId("n", true);
          if (vnDef != -1) scriptVariables[vnDef] = ScriptValue(0);

          // If WITH parameters passed (inst.p2), resolve and bind to arg0, arg1, ..., arg7 & n
          if (inst.p2 != -1) {
            const char* rawArg = getPooledString(inst.p2);
            if (rawArg && strlen(rawArg) > 0) {
              String sArgs = String(rawArg);
              int argIdx = 0;
              int startP = 0;
              while (startP <= (int)sArgs.length() && argIdx < 8) {
                int commaP = sArgs.indexOf(',', startP);
                String oneArg;
                if (commaP != -1) {
                  oneArg = sArgs.substring(startP, commaP);
                  startP = commaP + 1;
                } else {
                  oneArg = sArgs.substring(startP);
                  startP = sArgs.length() + 1;
                }
                oneArg.trim();
                if (oneArg.length() > 0) {
                  ScriptValue sv = evaluateValueToSV(oneArg, 0);
                  String varName = "arg" + String(argIdx);
                  int vid = getVariableId(varName, true);
                  if (vid != -1) scriptVariables[vid] = sv;
                  if (argIdx == 0) {
                    int vn = getVariableId("n", true);
                    if (vn != -1) scriptVariables[vn] = sv;
                  }
                  argIdx++;
                }
              }
            }
          }
          // Save return variable target ID (p3) on return target stack
          gosubStack[++gosubTop] = scriptCurrentLine + 1;
          callRetTargetStack[gosubTop] = inst.p3;
          scriptCurrentLine = start;
          continue;
        }
        break;
      }
      case OP_ENDFUNC:
      case OP_RETURN: {
        int targetRetVarId = (gosubTop >= 0) ? callRetTargetStack[gosubTop] : -1;
        if (inst.p1 != -1) {
          ScriptValue retSv = resolveParam(inst.p1);
          if (targetRetVarId != -1 && targetRetVarId < MAX_SCRIPT_VARS) {
            scriptVariables[targetRetVarId] = retSv;
          }
          setScriptVariableByName("return_result", retSv.toString());
          setScriptVariableByName("fibresult", retSv.toString());
        }
        // Scope unwind: bu fonksiyon çağrısında yedeklenen LOCAL değişkenleri geri yükle
        while (localStackTop >= 0 && localStack[localStackTop].callDepth == gosubTop) {
          scriptVariables[localStack[localStackTop].varId] = localStack[localStackTop].prevVal;
          localStackTop--;
        }
        if (gosubTop >= 0) {
          scriptCurrentLine = gosubStack[gosubTop--];
          continue;
        }
        break;
      }

      case OP_ONCLICK: {
        if (scriptEventCount < MAX_EVENTS) {
          scriptEvents[scriptEventCount++] = { 0, 0, inst.p1, true, 0 };
        }
        break;
      }
      case OP_ONTIMER: {
        if (scriptEventCount < MAX_EVENTS) {
          scriptEvents[scriptEventCount++] = { 1, evaluateValue(getPooledString(inst.p1)).toInt(), inst.p2, true, millis() };
        }
        break;
      }
      // case OP_ONGPIO (Polling version removed, using HW Interrupt version below)
      case OP_EVENT_EXIT: if (gosubTop >= 0) { scriptCurrentLine = gosubStack[gosubTop--]; continue; } break;

      // --- 1. Output & Console ---
      case OP_PRINT:
      case OP_PRINTLN: {
        String s = resolveParam(inst.p1).toString();
        if (themeColorTextBG == 0xFFFFFFFF) {
            videodisplay.setTextColor(themeColorText);
        } else {
            videodisplay.setTextColor(themeColorText, (uint16_t)themeColorTextBG);
        }
        if (inst.op == OP_PRINTLN) videodisplay.println(s.c_str()); 
        else videodisplay.print(s.c_str());
        break;
      }
      case OP_LOG: {
        String msg = resolveParam(inst.p1).toString();
        logCatf(LOG_EYUSCRIPT, "[EyuScript] %s", msg.c_str());
        break;
      }
      case OP_CLEAR: {
        invalidateCursorBackups();
        if (videodisplay.base.dmaBuffer && videodisplay.base.bits == 8) {
          uint8_t bgCol = S3VGAWrapper::colorTo8Bit(themeColorBG);
          int b = videodisplay.base.backBuffer;
          for (int y = 0; y < SCREEN_HEIGHT; y++) {
            uint8_t *line = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
            if (line) simd_memset_128(line, bgCol, SCREEN_WIDTH);
          }
        } else {
          videodisplay.fillScreen(themeColorBG);
        }
        break;
      }
      case OP_SHOW: {
        if (vmShowFps) {
            int hudX = SCREEN_WIDTH - 60, hudY = 5, hudW = 55, hudH = 10;
            videodisplay.fillRect(hudX, hudY, hudW, hudH, themeColorBG); 
            videodisplay.setTextColor(videodisplay.RGB(30, 255, 30), themeColorBG);
            videodisplay.setCursor(hudX, hudY);
            videodisplay.printf("FPS: %d", evaluateValueToSV("fps", 0).toInt());
        }
        if (vmCursorVisible) {
          drawCursor();
        }
        videodisplay.show(); 
        break;
      }

      // --- 2. Graphics (TURBO: Sıfır Mutex Maliyeti) ---
      case OP_SETCURSOR: {
        int x = resolveParam(inst.p1).toInt();
        int y = resolveParam(inst.p2).toInt();
        videodisplay.setCursor(x * 8, y * 12); 
        break;
      }
      case OP_SETCOLOR: {
        uint16_t color = themeColorAccent;
        if (inst.p2 != -1 && inst.p3 != -1) { // RGB modu
           int r = resolveParam(inst.p1).toInt();
           int g = resolveParam(inst.p2).toInt();
           int b = resolveParam(inst.p3).toInt();
           color = videodisplay.RGB(r, g, b);
        } else { // Tek deger (HEX/DEC)
           color = (uint16_t)resolveParam(inst.p1).toInt();
        }
        themeColorAccent = color;
        themeColorText = color;
        videodisplay.setTextColor(color);
        break;
      }
      case OP_SETBGCOLOR: {
        uint16_t color = themeColorBG;
        if (inst.p2 != -1 && inst.p3 != -1) { 
           int r = resolveParam(inst.p1).toInt();
           int g = resolveParam(inst.p2).toInt();
           int b = resolveParam(inst.p3).toInt();
           color = videodisplay.RGB(r, g, b);
        } else {
           color = (uint16_t)resolveParam(inst.p1).toInt();
        }
        themeColorBG = color;
        break;
      }
      case OP_SETTEXTCOLOR: {
        if (inst.p2 != -1 && inst.p3 != -1) { 
           int r = resolveParam(inst.p1).toInt();
           int g = resolveParam(inst.p2).toInt();
           int b = resolveParam(inst.p3).toInt();
           themeColorText = videodisplay.RGB(r, g, b);
        } else {
           themeColorText = (uint16_t)resolveParam(inst.p1).toInt();
        }
        break;
      }
      case OP_SQUARE: {
        int x = resolveParam(inst.p1).toInt();
        int y = resolveParam(inst.p2).toInt();
        int s = resolveParam(inst.p3).toInt();
        videodisplay.fillRect(x,y,s,s,themeColorAccent);
        break;
      }
      case OP_RECT:
      case OP_DRAWRECT: {
        int x = resolveParam(inst.p1).toInt();
        int y = resolveParam(inst.p2).toInt();
        int w = resolveParam(inst.p3).toInt();
        int h = resolveParam(inst.p4).toInt();
        uint16_t c = (inst.p5 != -1) ? (uint16_t)resolveParam(inst.p5).toInt() : themeColorAccent;
        if (inst.op == OP_RECT) videodisplay.fillRect(x, y, w, h, c);
        else videodisplay.drawRect(x, y, w, h, c);
        break;
      }
      case OP_SHADOW: {
        int x = resolveParam(inst.p1).toInt();
        int y = resolveParam(inst.p2).toInt();
        int w = resolveParam(inst.p3).toInt();
        int h = resolveParam(inst.p4).toInt();
        blendRectShadow50(x, y, w, h);
        break;
      }
      case OP_CURSOR: {
        int v = (inst.p1 != -1) ? resolveParam(inst.p1).toInt() : 1;
        vmCursorVisible = (v != 0);
        break;
      }
      case OP_PIXEL: {
        int x = resolveParam(inst.p1).toInt();
        int y = resolveParam(inst.p2).toInt();
        uint16_t c = (inst.p3 != -1) ? (uint16_t)resolveParam(inst.p3).toInt() : themeColorAccent;
        videodisplay.drawPixel(x, y, c);
        break;
      }
      case OP_CIRCLE:
      case OP_FILLCIRCLE: {
        int x = resolveParam(inst.p1).toInt();
        int y = resolveParam(inst.p2).toInt();
        int r = resolveParam(inst.p3).toInt();
        uint16_t c = (inst.p4 != -1) ? (uint16_t)resolveParam(inst.p4).toInt() : themeColorAccent;
        if (inst.op == OP_CIRCLE) videodisplay.drawCircle(x, y, r, c);
        else videodisplay.fillCircle(x, y, r, c);
        break;
      }
      case OP_LINE: {
        int x1 = resolveParam(inst.p1).toInt();
        int y1 = resolveParam(inst.p2).toInt();
        int x2 = resolveParam(inst.p3).toInt();
        int y2 = resolveParam(inst.p4).toInt();
        uint16_t c = (inst.p5 != -1) ? (uint16_t)resolveParam(inst.p5).toInt() : themeColorAccent;
        videodisplay.drawLine(x1, y1, x2, y2, c); 
        break;
      }
      case OP_DRAWBMP: {
        renderBMP(evaluateValueToSV(expandVars(getPooledString(inst.p1)), 0).toString().c_str(), 
                  evaluateValueToSV(expandVars(getPooledString(inst.p2)), 0).toInt(),
                  evaluateValueToSV(expandVars(getPooledString(inst.p3)), 0).toInt(), holdingVgaLock);
        break;
      }
      case OP_PROGRESSBAR: {
        int x = resolveParam(inst.p1).toInt();
        int y = resolveParam(inst.p2).toInt();
        int w = resolveParam(inst.p3).toInt();
        int pct = resolveParam(inst.p4).toInt();
        videodisplay.drawRect(x,y,w,10,themeColorText);
        videodisplay.fillRect(x+2,y+2,(w-4)*pct/100,6,themeColorAccent);
        break;
      }

      // --- 3. Variables & Maths ---
      case OP_SET: {
        // SET artik tamamen PTAG-aware. p2 bir sayi, register veya pool offset olabilir.
        ScriptValue val = resolveParam(inst.p2);
        scriptVariables[inst.p1] = val;
        break;
      }
      case OP_MATH: {
        int vid = inst.p1;
        // Eski MATH artik Turbo PTAG_INT ile cok daha hizli
        ScriptValue res = resolveParam(inst.p2);
        scriptVariables[vid] = res;
        break;
      }
      case OP_ADD:
      case OP_SUB:
      case OP_MUL:
      case OP_DIV:
      case OP_MOD: {
        int vid = inst.p1;
        ScriptValue& tgt = scriptVariables[vid];
        ScriptValue val = resolveParam(inst.p2);
        float a = tgt.toFloat(), b = val.toFloat();
        float r = 0;
        if(inst.op==OP_ADD) r=a+b; else if(inst.op==OP_SUB) r=a-b; else if(inst.op==OP_MUL) r=a*b; 
        else if(inst.op==OP_DIV) r=(b!=0?a/b:0); else if(inst.op==OP_MOD) r=fmod(a,b);
        ScriptValue sv; if(tgt.type==VAL_FLOAT||val.type==VAL_FLOAT) sv.setFloat(r); else sv.setInt((int)r);
        scriptVariables[vid] = sv;
        break;
      }
      case OP_INC: { scriptVariables[inst.p1].setInt(scriptVariables[inst.p1].toInt() + 1); break; }
      case OP_DEC: { scriptVariables[inst.p1].setInt(scriptVariables[inst.p1].toInt() - 1); break; }
      case OP_RANDOM: {
        int minv = resolveParam(inst.p1).toInt();
        int maxv = resolveParam(inst.p2).toInt();
        int res = (maxv > minv) ? (minv + (rand() % (maxv - minv + 1))) : minv;
        scriptVariables[getVariableId("math_result", true)].setInt(res);
        break;
      }
      case OP_SEED: srand(resolveParam(inst.p1).toInt()); break;
      case OP_SQRT: scriptVariables[getVariableId("math_result", true)].setFloat(sqrtf(resolveParam(inst.p1).toFloat())); break;
      case OP_POW: {
        float a = resolveParam(inst.p1).toFloat();
        float b = resolveParam(inst.p2).toFloat();
        scriptVariables[getVariableId("math_result", true)].setFloat(powf(a,b));
        break;
      }
      case OP_SIN:  scriptVariables[getVariableId("math_result", true)].setFloat(sinf(resolveParam(inst.p1).toFloat())); break;
      case OP_COS:  scriptVariables[getVariableId("math_result", true)].setFloat(cosf(resolveParam(inst.p1).toFloat())); break;
      case OP_TAN:  scriptVariables[getVariableId("math_result", true)].setFloat(tanf(resolveParam(inst.p1).toFloat())); break;
      case OP_ABS:  scriptVariables[getVariableId("math_result", true)].setFloat(fabsf(resolveParam(inst.p1).toFloat())); break;
      case OP_ROUND: {
        float v = resolveParam(inst.p1).toFloat();
        scriptVariables[getVariableId("math_result", true)].setInt((int)roundf(v));
        break;
      }
      case OP_MIN: {
        float a = resolveParam(inst.p1).toFloat();
        float b = resolveParam(inst.p2).toFloat();
        scriptVariables[getVariableId("math_result", true)].setFloat((a < b) ? a : b);
        break;
      }
      case OP_MAX: {
        float a = resolveParam(inst.p1).toFloat();
        float b = resolveParam(inst.p2).toFloat();
        scriptVariables[getVariableId("math_result", true)].setFloat((a > b) ? a : b);
        break;
      }
      case OP_ATAN2: {
        float y = resolveParam(inst.p1).toFloat();
        float x = resolveParam(inst.p2).toFloat();
        scriptVariables[getVariableId("math_result", true)].setFloat(atan2f(y,x));
        break;
      }
      case OP_VEC2_ADD:
      case OP_VEC2_SUB: {
        String p = expandVars(getPooledString(inst.p1)); char res[24], v1[24], v2[24];
        if(sscanf(p.c_str(),"%s %s %s", res, v1, v2)>=3) {
          float x1 = getScriptVariableByName(String(v1)+"_x").toFloat();
          float y1 = getScriptVariableByName(String(v1)+"_y").toFloat();
          float x2 = getScriptVariableByName(String(v2)+"_x").toFloat();
          float y2 = getScriptVariableByName(String(v2)+"_y").toFloat();
          if(inst.op==OP_VEC2_ADD) {
            setScriptVariableByName(String(res)+"_x", String(x1+x2));
            setScriptVariableByName(String(res)+"_y", String(y1+y2));
          } else {
            setScriptVariableByName(String(res)+"_x", String(x1-x2));
            setScriptVariableByName(String(res)+"_y", String(y1-y2));
          }
        }
        break;
      }
      case OP_VEC2_MUL: {
        String p = expandVars(getPooledString(inst.p1)); char res[24], v[24]; float s;
        if(sscanf(p.c_str(),"%s %s %f", res, v, &s)>=3) {
           setScriptVariableByName(String(res)+"_x", String(getScriptVariableByName(String(v)+"_x").toFloat()*s));
           setScriptVariableByName(String(res)+"_y", String(getScriptVariableByName(String(v)+"_y").toFloat()*s));
        }
        break;
      }
      case OP_VEC2_DOT: {
        String p = expandVars(getPooledString(inst.p1)); char res[24], v1[24], v2[24];
        if(sscanf(p.c_str(),"%s %s %s", res, v1, v2)>=3) {
           float x1=getScriptVariableByName(String(v1)+"_x").toFloat(), y1=getScriptVariableByName(String(v1)+"_y").toFloat();
           float x2=getScriptVariableByName(String(v2)+"_x").toFloat(), y2=getScriptVariableByName(String(v2)+"_y").toFloat();
           setScriptVariableByName(res, String(x1*x2 + y1*y2));
        }
        break;
      }

      case OP_TRY: {
         // Simply proceed inside Try. If throw occurs, it'll jump to CATCH.
         break;
      }
      case OP_CATCH: {
        // If we fall into CATCH normally (without throwing/error), skip to endtry
        int depth=1;
        while(scriptCurrentLine < scriptLineCount-1 && depth>0) {
          scriptCurrentLine++; 
          uint8_t nOp = scriptProgram[scriptCurrentLine].op;
          if(nOp==OP_TRY) depth++; 
          else if(nOp==OP_ENDTRY) depth--;
        }
        break;
      }
      case OP_ENDTRY: break;
      case OP_THROW: {
         if (vmDebugActive) logToFile("[TURBO-ERROR] " + expandVars(getPooledString(inst.p1)));
         // Find nearest CATCH
         int depth=1;
         while(scriptCurrentLine < scriptLineCount-1 && depth>0) {
            scriptCurrentLine++; uint8_t nOp = scriptProgram[scriptCurrentLine].op;
            if(nOp==OP_TRY) depth++;
            else if(nOp==OP_ENDTRY) depth--;
            else if(nOp==OP_CATCH && depth==1) break;
         }
         break;
      }
      case OP_PROFILE: {
         static std::map<String, unsigned long> profileTimers;
         String tag = expandVars(getPooledString(inst.p1));
         if (profileTimers.find(tag) == profileTimers.end()) {
           profileTimers[tag] = micros();
         } else {
           unsigned long elapsed = micros() - profileTimers[tag];
           logToFile("[PROFILE] " + tag + ": " + String(elapsed) + "us (" + String(elapsed / 1000.0f, 2) + "ms)");
           profileTimers.erase(tag);
         }
         break;
      }

      // case OP_RANDOM (Duplicate removed)
      case OP_SFX: {
         // Concurrent SFX (Simplified: just play but don't stop current BGM if possible)
         audioPlay(expandVars(getPooledString(inst.p1)));
         break;
      }
      case OP_WSS_CONNECT: {
         logToFile("[WSS] Connecting to " + expandVars(getPooledString(inst.p1)));
         setScriptVariableByName("wss_status", "connected"); // Stub
         break;
      }
      case OP_WSS_SEND: {
         logToFile("[WSS] Sending: " + expandVars(getPooledString(inst.p1)));
         break;
      }
      // --- Remaining math (ABS/ROUND/MIN/MAX handled above in optimized form, remove duplicate cases) ---

      // --- 4. String Ops ---
      case OP_CONCAT: {
        String p = getPooledString(inst.p1); int sp = p.indexOf(' ');
        if(sp != -1) {
          String vn = p.substring(0, sp);
          String appended = evaluateValue(expandVars(p.substring(sp+1)));
          ScriptValue cur = getScriptVariableByName(vn);
          setScriptVariableByName(vn, cur.toString() + appended);
        }
        break;
      }
      case OP_STRLEN: {
        String vname = getPooledString(inst.p1);
        String s = getScriptVariableByName(vname).toString();
        setScriptVariableByName("strlen_result", String(s.length()));
        break;
      }
      case OP_SUBSTRING: {
        String p = expandVars(getPooledString(inst.p1)); char vn[31]; int b, l;
        if(sscanf(p.c_str(),"%30s %d %d", vn, &b, &l) >= 3) {
          String s = getScriptVariableByName(vn).toString();
          setScriptVariableByName("substring_result", s.substring(b, b+l));
        }
        break;
      }
      case OP_TOINT: {
        String v = getPooledString(inst.p1); v.trim();
        String val = getScriptVariableByName(v).toString();
        setScriptVariableByName(v, String((int)evaluateValue(val).toFloat()));
        break;
      }
      case OP_TOUPPER: {
        String v = getPooledString(inst.p1);
        String s = getScriptVariableByName(v).toString(); s.toUpperCase();
        setScriptVariableByName(v, s); break;
      }
      case OP_TOLOWER: {
        String v = getPooledString(inst.p1);
        String s = getScriptVariableByName(v).toString(); s.toLowerCase();
        setScriptVariableByName(v, s); break;
      }

      // --- 5. Flow Control ---
      case OP_GOTO: 
        if(inst.p1 >= 0) { scriptCurrentLine = inst.p1; continue; }
        else { Serial.println("[VM-ERR] Goto undefined label"); break; }
      case OP_GOSUB:
        if (inst.p1 >= 0 && gosubTop < MAX_GOSUB_DEPTH - 1) { gosubStack[++gosubTop] = scriptCurrentLine + 1; scriptCurrentLine = inst.p1; continue; }
        else { Serial.println("[VM-ERR] Gosub undefined label or stack full"); break; }
      case OP_WAIT: {
        int ms = resolveParam(inst.p1).toInt();
        if (holdingVgaLock) { xSemaphoreGive(systemMutex); holdingVgaLock = false; }
        if (ms <= 0) { vTaskDelay(1); break; }
        vTaskDelay(pdMS_TO_TICKS(ms));
        break;
      }
      case OP_YIELD: vTaskDelay(1); break;
      case OP_IF:
      case OP_ELSEIF: {
        bool res = evalCondition(getPooledString(inst.p1));
        if(!res) {
          if (inst.p2 >= 0) {
            // Block IF: Jump directly to target (ELSE, ELSEIF, or ENDIF) line
            scriptCurrentLine = inst.p2; 
          }
        }
        break;
      }
      case OP_ELSE: {
        if (inst.p2 >= 0) scriptCurrentLine = inst.p2; // Jump to ENDIF line
        break;
      }
      case OP_ENDIF: break;

      case OP_WHILE: {
        bool res = evalCondition(getPooledString(inst.p1));
        if (res) {
           if (loopStackTop < 0 || loopStack[loopStackTop].startLine != scriptCurrentLine) {
              if (loopStackTop < MAX_LOOP_DEPTH - 1) {
                 LoopInfo li; li.startLine = scriptCurrentLine; li.endLine = inst.p2;
                 li.counterVarId = -1; li.counterStart = 0; li.counterEnd = 0; li.counterStep = 0;
                 loopStack[++loopStackTop] = li;
              }
           }
        } else {
           if (loopStackTop >= 0 && loopStack[loopStackTop].startLine == scriptCurrentLine) loopStackTop--;
           if (inst.p2 > 0) scriptCurrentLine = inst.p2;
        }
        break;
      }
      case OP_WEND: {
        if (inst.p1 >= 0) {
          scriptCurrentLine = inst.p1 - 1;
        } else if (loopStackTop >= 0) {
          scriptCurrentLine = loopStack[loopStackTop].startLine - 1;
        }
        break;
      }

      case OP_FOR: {
        int vid = inst.p1;
        float start = resolveParam(inst.p2).toFloat();
        float end   = resolveParam(inst.p3).toFloat();
        float step  = (inst.p4 != -1) ? resolveParam(inst.p4).toFloat() : 1.0f;
        if (step == 0.0f) step = 1.0f; // 0 adım sonsuz döngüsünü engelle! 🛡️

        int jumpToNext = inst.p5;
        
        // Loop yığınında bu satır var mı ara
        int existingIdx = -1;
        for (int k = loopStackTop; k >= 0; k--) {
          if (loopStack[k].startLine == scriptCurrentLine) { existingIdx = k; break; }
        }

        if (existingIdx != -1) {
          // Döngü zaten aktif! Değişkeni sıfırlama! 🛡️
        } else {
          // Yeni döngü girişi: Yığına ekle ve değişkeni başlangıç değerine ayarla!
          if (loopStackTop < MAX_LOOP_DEPTH - 1) {
            loopStack[++loopStackTop] = { scriptCurrentLine, jumpToNext, vid, start, end, step };
          }
          scriptVariables[vid].setFloat(start);
        }

        if((step > 0 && start > end) || (step < 0 && start < end)) { 
          if (jumpToNext > 0) scriptCurrentLine = jumpToNext;
          if (loopStackTop >= 0) loopStackTop--;
        }
        break;
      }
      case OP_NEXT:
        if(loopStackTop>=0 && loopStack[loopStackTop].counterVarId != -1) {
          LoopInfo& li = loopStack[loopStackTop];
          ScriptValue v = scriptVariables[li.counterVarId];
          float cur = v.toFloat() + li.counterStep;
          if (fabs(cur - roundf(cur)) < 0.001f) v.setInt((int)roundf(cur));
          else v.setFloat(cur);
          scriptVariables[li.counterVarId] = v;
          if((li.counterStep > 0 && cur <= li.counterEnd) || (li.counterStep < 0 && cur >= li.counterEnd)) {
            scriptCurrentLine = li.startLine; 
            continue;
          } else {
            loopStackTop--;
          }
        }
        break;


      // --- 6. Hardware & IO ---
      case OP_GETKEY: {
        int vid = inst.p1;
        extern unsigned long scriptStartTime;
        if (millis() - scriptStartTime < 400) {
           ScriptValue sv; sv.setString(""); scriptVariables[vid] = sv;
           scriptKeyAvailable = false;
           scriptKeyBuffer = "";
        } else {
           if (scriptKeyAvailable) {
              setScriptValue(vid, scriptKeyBuffer);
              scriptKeyAvailable = false;
              scriptKeyBuffer = "";
           } else {
              ScriptValue sv; sv.setString(""); scriptVariables[vid] = sv;
           }
        }
        break;
      }
      case OP_ISKEYDOWN: {
        int hid = resolveParam(inst.p1).toInt();
        int vid = inst.p2; // Target variable
        ScriptValue sv;
        if (hid >= 0 && hid < 256) sv.setFloat(heldKeys[hid] ? 1 : 0);
        else sv.setFloat(0);
        scriptVariables[vid] = sv;
        break;
      }
      case OP_LASTKEY: {
        int vid = inst.p1;
        extern unsigned long scriptStartTime;
        if (millis() - scriptStartTime < 400) {
          scriptVariables[vid].setFloat(0);
          lastKeyDownHID = 0;
        } else {
          ScriptValue sv; sv.setFloat((float)lastKeyDownHID);
          scriptVariables[vid] = sv;
          lastKeyDownHID = 0; // Clear after reading to prevent repeating trigger
        }
        break;
      }
      case OP_GETKEYEVENT: {
        int type_vid = inst.p1;
        int hid_vid  = inst.p2;
        extern unsigned long scriptStartTime;
        if (millis() - scriptStartTime < 400) {
          scriptVariables[type_vid].setFloat(0);
          scriptVariables[hid_vid].setFloat(0);
          keyEventAvailable = false;
        } else {
          if (keyEventAvailable) {
            // Basit varsayım: en son olay gelsin.
            // Karmaşık olsa kuyruk gerekirdi ama polling için yeterli.
            scriptVariables[type_vid].setFloat(heldKeys[lastKeyDownHID] ? 1 : 2); // 1=Down, 2=Up
            scriptVariables[hid_vid].setFloat((float)(heldKeys[lastKeyDownHID] ? lastKeyDownHID : lastKeyUpHID));
            keyEventAvailable = false;
          } else {
            scriptVariables[type_vid].setFloat(0); // 0 = olay yok
            scriptVariables[hid_vid].setFloat(0);
          }
        }
        break;
      }

      case OP_GETGAMEPAD: {
        int player = resolveParam(inst.p1).toInt();
        String btn = resolveParam(inst.p2).toString();
        int vid = inst.p3;
        int pIdx = player - 1;
        bool state = false;
        if (pIdx >= 0 && pIdx < 2) {
          int btnIdx = -1;
          if      (btn == "UP")       btnIdx = 0;
          else if (btn == "DOWN")     btnIdx = 1;
          else if (btn == "LEFT")     btnIdx = 2;
          else if (btn == "RIGHT")    btnIdx = 3;
          else if (btn == "X" || btn == "A") btnIdx = 4;
          else if (btn == "TRIANGLE" || btn == "Y") btnIdx = 5;
          else if (btn == "CIRCLE" || btn == "B")   btnIdx = 6;
          else if (btn == "SQUARE" || btn == "X_BOX")   btnIdx = 7;
          else if (btn == "L1")       btnIdx = 8;
          else if (btn == "R1")       btnIdx = 9;
          else if (btn == "L2")       btnIdx = 10;
          else if (btn == "R2")       btnIdx = 11;
          else if (btn == "SELECT")   btnIdx = 12;
          else if (btn == "START")    btnIdx = 13;
          if (btnIdx >= 0 && btnIdx < 14) {
            state = gamepadButtons[pIdx][btnIdx];
          }
        }
        ScriptValue sv; sv.setFloat(state ? 1.0f : 0.0f);
        scriptVariables[vid] = sv;
        break;
      }

      case OP_GETGAMEPADANALOG: {
        int player = resolveParam(inst.p1).toInt();
        String axis = resolveParam(inst.p2).toString();
        int vid = inst.p3;
        int pIdx = player - 1;
        int16_t val = 0;
        if (pIdx >= 0 && pIdx < 2) {
          int axIdx = -1;
          if      (axis == "LX") axIdx = 0;
          else if (axis == "LY") axIdx = 1;
          else if (axis == "RX") axIdx = 2;
          else if (axis == "RY") axIdx = 3;
          if (axIdx >= 0 && axIdx < 4) {
            val = gamepadAnalog[pIdx][axIdx];
          }
        }
        ScriptValue sv; sv.setFloat((float)val);
        scriptVariables[vid] = sv;
        break;
      }

      case OP_TONE: {
        String p=expandVars(getPooledString(inst.p1)); int fr=440, du=100;
        sscanf(p.c_str(), "%d %d", &fr, &du);
        // Non-blocking: LEDC PWM tabanlı async bip
        audioBeep(fr, du);
        break;
      }
      case OP_GETMOUSE: {
        if(inst.p1 >= 0) setScriptValue(inst.p1, String(mouseX));
        if(inst.p2 >= 0) setScriptValue(inst.p2, String(mouseY));
        if(inst.p3 >= 0) setScriptValue(inst.p3, leftButton ? "1" : "0");
        if(inst.p4 >= 0) setScriptValue(inst.p4, rightButton ? "1" : "0");
        if(inst.p5 >= 0) setScriptValue(inst.p5, middleButton ? "1" : "0");
        break;
      }

      case OP_GETSCREEN: {
        if(inst.p1 >= 0) setScriptValue(inst.p1, String(SCREEN_WIDTH));
        if(inst.p2 >= 0) setScriptValue(inst.p2, String(SCREEN_HEIGHT));
        setScriptVariableByName("millis_result", String(millis()));
        setScriptVariableByName("uptime_result", String(millis() / 1000));
        
        struct tm timeinfo;
        if (getLocalTime(&timeinfo, 10)) {
          char timeBuf[16], dateBuf[16];
          snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
          snprintf(dateBuf, sizeof(dateBuf), "%02d.%02d.%04d", timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900);
          setScriptVariableByName("time_str", String(timeBuf));
          setScriptVariableByName("date_str", String(dateBuf));
          setScriptVariableByName("hour", String(timeinfo.tm_hour));
          setScriptVariableByName("min", String(timeinfo.tm_min));
          setScriptVariableByName("sec", String(timeinfo.tm_sec));
        } else {
          // Fallback time calculation from millis if NTP not yet synced
          uint32_t totalSec = millis() / 1000;
          uint32_t s = totalSec % 60;
          uint32_t m = (totalSec / 60) % 60;
          uint32_t h = (totalSec / 3600) % 24;
          char timeBuf[16];
          snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", h, m, s);
          setScriptVariableByName("time_str", String(timeBuf));
          setScriptVariableByName("date_str", "01.01.2026");
          setScriptVariableByName("hour", String(h));
          setScriptVariableByName("min", String(m));
          setScriptVariableByName("sec", String(s));
        }

        if(vmDebugActive) Serial.printf("[VM-GFX] Screen Info: %dx%d\n", SCREEN_WIDTH, SCREEN_HEIGHT);
        break;
      }
      // --- 7. WiFi & Network ---
      case OP_WIFIBEGIN: {
        String p=expandVars(getPooledString(inst.p1)); char s[32], pw[32];
        if(sscanf(p.c_str(),"%s %s", s, pw)>=2) WiFi.begin(s, pw);
        configTime(3 * 3600, 0, "pool.ntp.org", "time.nist.gov");
        break;
      }
      case OP_WIFIDISCONNECT: WiFi.disconnect(); break;
      case OP_WIFISTATUS: {
        int st = WiFi.status(); setScriptVariableByName("wifistatus", (st==WL_CONNECTED)?"connected":"disconnected");
        break;
      }
      case OP_GETIP:  setScriptVariableByName("getip_result", WiFi.localIP().toString()); break;
      case OP_GETMAC: setScriptVariableByName("getmac_result", WiFi.macAddress()); break;
      case OP_GETGW:  setScriptVariableByName("getgw_result", WiFi.gatewayIP().toString()); break;
      case OP_PING: {
        String host = expandVars(getPooledString(inst.p1));
        bool ok = manualPing(host.c_str()); 
        setScriptVariableByName("ping_result", ok ? "1" : "0");
        break;
      }
      case OP_UDPBEGIN: {
        if (!udpLogServiceRunning) startUdpLogService();
        break;
      }
      case OP_UDPLOG: {
        String msg = resolveParam(inst.p1).toString();
        sendLogOverUdp(msg.c_str());
        break;
      }
      case OP_UDPSEND: {
        // udpsend ip port message
        String ipStr = resolveParam(inst.p1).toString();
        int port = resolveParam(inst.p2).toInt();
        String msgStr = resolveParam(inst.p3).toString();
        if (ipStr.length() > 0 && port > 0) {
          WiFiUDP udpSender;
          udpSender.beginPacket(ipStr.c_str(), port);
          udpSender.write((const uint8_t*)msgStr.c_str(), msgStr.length());
          udpSender.endPacket();
        }
        break;
      }
      case OP_HTTPGET: {
        if (WiFi.status() != WL_CONNECTED) {
          setScriptVariableByName("httpget_status", "-1");
          setScriptVariableByName("http_result", "Error: No WiFi");
          break;
        }
        HTTPClient h; h.begin(expandVars(getPooledString(inst.p1))); int c=h.GET();
        if(c==200) setScriptVariableByName("http_result", h.getString());
        setScriptVariableByName("httpget_status", String(c)); h.end();
        break;
      }
      case OP_HTTPPOST: {
        String p=getPooledString(inst.p1); int sp=p.indexOf(' ');
        if(sp!=-1) {
          HTTPClient h; 
          h.begin(expandVars(p.substring(0,sp)));
          h.addHeader("Content-Type", "application/json");
          
          // Auto-attach api_key if defined in EyuScript variables
          ScriptValue apiKeyVal = getScriptVariableByName("api_key");
          if (apiKeyVal.type != VAL_NULL && apiKeyVal.toString().length() > 0) {
              h.addHeader("Authorization", apiKeyVal.toString());
          }

          int c=h.POST(expandVars(p.substring(sp+1)));
          if(c==200) setScriptVariableByName("http_result", h.getString());
          setScriptVariableByName("httppost_status", String(c)); h.end();
        }
        break;
      }
      case OP_JSONPARSE: {
        String data = getScriptVariableByName("http_result").toString();
        DeserializationError err = deserializeJson(lastJson, data);
        setScriptVariableByName("json_status", err ? "error" : "success");
        break;
      }
      case OP_JSONGET: {
        String p=expandVars(getPooledString(inst.p1)); int sp=p.indexOf(' ');
        if(sp!=-1) {
          String path = p.substring(0,sp), var = p.substring(sp+1);
          setScriptVariableByName(var, lastJson[path].as<String>());
        }
        break;
      }

      // --- 8. File System ---
      case OP_FILEREAD: {
        String path = resolveParam(inst.p1).toString();
        path.trim();
        if (path.startsWith("\"") && path.endsWith("\"")) path = path.substring(1, path.length() - 1);
        if (path.length() > 0 && !path.startsWith("/")) path = "/" + path;
        if(path.length() > 0 && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(5000))==pdTRUE) {
          File f = SD.open(path);
          if(f) { setScriptVariableByName("fileread_result", f.readString()); f.close(); }
          xSemaphoreGive(sdMutex);
        }
        break;
      }
      case OP_FILEWRITE:
      case OP_FILEAPPEND: {
        String path = resolveParam(inst.p1).toString();
        path.trim();
        if (path.startsWith("\"") && path.endsWith("\"")) path = path.substring(1, path.length() - 1);
        if (path.length() > 0 && !path.startsWith("/")) path = "/" + path;
        String data = resolveParam(inst.p2).toString();
        if(path.length() > 0 && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(5000))==pdTRUE) {
          const char* mode = (inst.op==OP_FILEWRITE) ? FILE_WRITE : FILE_APPEND;
          File f = SD.open(path.c_str(), mode);
          if (!f && inst.op == OP_FILEAPPEND) {
            f = SD.open(path.c_str(), FILE_WRITE);
          }
          if(f) { f.print(data); f.close(); }
          xSemaphoreGive(sdMutex);
        }
        break;
      }
      case OP_FILESIZE: {
        String path = resolveParam(inst.p1).toString();
        path.trim();
        if (path.startsWith("\"") && path.endsWith("\"")) path = path.substring(1, path.length() - 1);
        if (path.length() > 0 && !path.startsWith("/")) path = "/" + path;
        if(path.length() > 0 && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(5000))==pdTRUE) {
          File f = SD.open(path);
          setScriptVariableByName("filesize_result", f ? String(f.size()) : "-1");
          if(f) f.close(); xSemaphoreGive(sdMutex);
        }
        break;
      }
      case OP_FILEFIND: {
        String pattern = resolveParam(inst.p1).toString();
        pattern.trim();
        if (pattern.startsWith("\"") && pattern.endsWith("\"")) pattern = pattern.substring(1, pattern.length() - 1);
        String result = "";
        if(xSemaphoreTake(sdMutex, pdMS_TO_TICKS(5000))==pdTRUE) {
          File root = SD.open("/");
          if (root) {
            File file = root.openNextFile();
            while(file) {
              if(String(file.name()).indexOf(pattern)!=-1) { result += String(file.name()) + "\n"; }
              file.close();
              file = root.openNextFile();
            }
            root.close();
          }
          setScriptVariableByName("filefind_result", result);
          xSemaphoreGive(sdMutex);
        }
        break;
      }

      // --- 9. GPIO ---
      case OP_PINMODE: {
        String p = expandVars(getPooledString(inst.p1)); int pin; char mode[16];
        if(sscanf(p.c_str(),"%d %15s", &pin, mode)>=2) {
          int m = INPUT; if(strcmp(mode,"OUTPUT")==0) m=OUTPUT; else if(strcmp(mode,"INPUT_PULLUP")==0) m=INPUT_PULLUP;
          pinMode(pin, m);
        }
        break;
      }
      case OP_DIGITALWRITE: {
        String p = expandVars(getPooledString(inst.p1)); int pin; char val[8];
        if(sscanf(p.c_str(),"%d %7s", &pin, val)>=2) {
          int v = (strcmp(val,"HIGH")==0 || strcmp(val,"1")==0) ? HIGH : LOW;
          digitalWrite(pin, v);
        }
        break;
      }
      case OP_DIGITALREAD: {
        int pin = evaluateValue(expandVars(getPooledString(inst.p1))).toInt();
        setScriptVariableByName("lastread", String(digitalRead(pin)));
        break;
      }
      case OP_ANALOGREAD: {
        int pin = evaluateValue(expandVars(getPooledString(inst.p1))).toInt();
        setScriptVariableByName("lastread", String(analogRead(pin)));
        break;
      }

      case OP_ONGPIO: {
        String p = expandVars(getPooledString(inst.p1)); int pin; char lbl[32];
        if(sscanf(p.c_str(), "%d %31s", &pin, lbl)>=2) {
          int line = findScriptLabel(lbl);
          if (line != -1 && gpioIntCount < 4) {
            registeredInterrupts[gpioIntCount] = {pin, line, false};
            pinMode(pin, INPUT_PULLUP);
            attachInterruptArg(pin, gpio_isr_handler, (void*)gpioIntCount, FALLING);
            logToFile("[VM] HW Interrupt Attached: Pin " + String(pin) + " -> " + lbl);
            gpioIntCount++;
          }
        }
        break;
      }

      // ── Evrensel I2C Protokolleri ──
      case OP_I2C_BEGIN: {
        int sda = (inst.p1 != -1) ? resolveParam(inst.p1).toInt() : -1;
        int scl = (inst.p2 != -1) ? resolveParam(inst.p2).toInt() : -1;
        uint32_t freq = (inst.p3 != -1) ? (uint32_t)resolveParam(inst.p3).toInt() : 400000;
        if (freq == 0) freq = 400000;
        
        // Önceki kilitlenmeleri ve tahsisleri temizle
        Wire.end();

        // Pin doğrulaması: Eğer pinler geçersiz veya aynı ise varsayılan 8 ve 9 pinlerine çek
        if (sda <= 0 || scl <= 0 || sda == scl) {
          sda = 8;
          scl = 9;
        }

        i2cBusReady = Wire.begin(sda, scl, freq);
        Serial.printf("[I2C] Bus Baslatildi -> SDA: GPIO %d, SCL: GPIO %d @ %u Hz (Durum: %s)\n",
                      sda, scl, freq, i2cBusReady ? "BASARILI" : "HATA");
        setScriptVariableByName("i2c_status", i2cBusReady ? "0" : "1");
        break;
      }
      case OP_I2C_WRITE: {
        ensureI2CBegin();
        uint8_t devAddr = (uint8_t)resolveParam(inst.p1).toInt();
        Wire.beginTransmission(devAddr);
        if (inst.p3 != -1) {
          uint8_t reg = (uint8_t)resolveParam(inst.p2).toInt();
          uint8_t val = (uint8_t)resolveParam(inst.p3).toInt();
          Wire.write(reg);
          Wire.write(val);
        } else {
          uint8_t val = (uint8_t)resolveParam(inst.p2).toInt();
          Wire.write(val);
        }
        uint8_t err = Wire.endTransmission();
        setScriptVariableByName("i2c_status", String(err));
        break;
      }
      case OP_I2C_WRITE16: {
        ensureI2CBegin();
        uint8_t devAddr = (uint8_t)resolveParam(inst.p1).toInt();
        uint8_t reg = (uint8_t)resolveParam(inst.p2).toInt();
        uint16_t val16 = (uint16_t)resolveParam(inst.p3).toInt();
        Wire.beginTransmission(devAddr);
        Wire.write(reg);
        Wire.write((uint8_t)((val16 >> 8) & 0xFF));
        Wire.write((uint8_t)(val16 & 0xFF));
        uint8_t err = Wire.endTransmission();
        setScriptVariableByName("i2c_status", String(err));
        break;
      }
      case OP_I2C_READ:
      case OP_I2C_READ_U8: {
        ensureI2CBegin();
        uint8_t devAddr = (uint8_t)resolveParam(inst.p1).toInt();
        uint8_t reg = (uint8_t)resolveParam(inst.p2).toInt();
        Wire.beginTransmission(devAddr);
        Wire.write(reg);
        uint8_t err = Wire.endTransmission(false);
        uint8_t b = 0;
        if (err == 0 && Wire.requestFrom(devAddr, (uint8_t)1) >= 1) {
          b = Wire.read();
        }
        setScriptVariableByName("i2c_status", String(err));
        setScriptVariableByName("i2c_result", String(b));
        if (inst.p3 != -1) {
          const char* targetName = getPooledString(inst.p3);
          if (targetName && strlen(targetName) > 0) {
            int vid = getVariableId(targetName, true);
            if (vid != -1) scriptVariables[vid] = ScriptValue((int32_t)b);
          }
        }
        break;
      }
      case OP_I2C_READ_S16: {
        ensureI2CBegin();
        // Big-Endian Signed 16-bit (MPU6050 ivme/gyro verileri)
        uint8_t devAddr = (uint8_t)resolveParam(inst.p1).toInt();
        uint8_t reg = (uint8_t)resolveParam(inst.p2).toInt();
        Wire.beginTransmission(devAddr);
        Wire.write(reg);
        uint8_t err = Wire.endTransmission(false);
        int16_t val = 0;
        if (err == 0 && Wire.requestFrom(devAddr, (uint8_t)2) >= 2) {
          uint8_t msb = Wire.read();
          uint8_t lsb = Wire.read();
          val = (int16_t)((msb << 8) | lsb);
        }
        setScriptVariableByName("i2c_status", String(err));
        setScriptVariableByName("i2c_result", String(val));
        if (inst.p3 != -1) {
          const char* targetName = getPooledString(inst.p3);
          if (targetName && strlen(targetName) > 0) {
            int vid = getVariableId(targetName, true);
            if (vid != -1) scriptVariables[vid] = ScriptValue((int32_t)val);
          }
        }
        break;
      }
      case OP_I2C_READ_S16LE: {
        ensureI2CBegin();
        // Little-Endian Signed 16-bit (BMP280 sensör verileri)
        uint8_t devAddr = (uint8_t)resolveParam(inst.p1).toInt();
        uint8_t reg = (uint8_t)resolveParam(inst.p2).toInt();
        Wire.beginTransmission(devAddr);
        Wire.write(reg);
        uint8_t err = Wire.endTransmission(false);
        int16_t val = 0;
        if (err == 0 && Wire.requestFrom(devAddr, (uint8_t)2) >= 2) {
          uint8_t lsb = Wire.read();
          uint8_t msb = Wire.read();
          val = (int16_t)((msb << 8) | lsb);
        }
        setScriptVariableByName("i2c_status", String(err));
        setScriptVariableByName("i2c_result", String(val));
        if (inst.p3 != -1) {
          const char* targetName = getPooledString(inst.p3);
          if (targetName && strlen(targetName) > 0) {
            int vid = getVariableId(targetName, true);
            if (vid != -1) scriptVariables[vid] = ScriptValue((int32_t)val);
          }
        }
        break;
      }
      case OP_I2C_READ_U16: {
        ensureI2CBegin();
        // Big-Endian Unsigned 16-bit
        uint8_t devAddr = (uint8_t)resolveParam(inst.p1).toInt();
        uint8_t reg = (uint8_t)resolveParam(inst.p2).toInt();
        Wire.beginTransmission(devAddr);
        Wire.write(reg);
        uint8_t err = Wire.endTransmission(false);
        uint16_t val = 0;
        if (err == 0 && Wire.requestFrom(devAddr, (uint8_t)2) >= 2) {
          uint8_t msb = Wire.read();
          uint8_t lsb = Wire.read();
          val = (uint16_t)((msb << 8) | lsb);
        }
        setScriptVariableByName("i2c_status", String(err));
        setScriptVariableByName("i2c_result", String(val));
        if (inst.p3 != -1) {
          const char* targetName = getPooledString(inst.p3);
          if (targetName && strlen(targetName) > 0) {
            int vid = getVariableId(targetName, true);
            if (vid != -1) scriptVariables[vid] = ScriptValue((int32_t)val);
          }
        }
        break;
      }
      case OP_I2C_READ_U16LE: {
        ensureI2CBegin();
        // Little-Endian Unsigned 16-bit
        uint8_t devAddr = (uint8_t)resolveParam(inst.p1).toInt();
        uint8_t reg = (uint8_t)resolveParam(inst.p2).toInt();
        Wire.beginTransmission(devAddr);
        Wire.write(reg);
        uint8_t err = Wire.endTransmission(false);
        uint16_t val = 0;
        if (err == 0 && Wire.requestFrom(devAddr, (uint8_t)2) >= 2) {
          uint8_t lsb = Wire.read();
          uint8_t msb = Wire.read();
          val = (uint16_t)((msb << 8) | lsb);
        }
        setScriptVariableByName("i2c_status", String(err));
        setScriptVariableByName("i2c_result", String(val));
        if (inst.p3 != -1) {
          const char* targetName = getPooledString(inst.p3);
          if (targetName && strlen(targetName) > 0) {
            int vid = getVariableId(targetName, true);
            if (vid != -1) scriptVariables[vid] = ScriptValue((int32_t)val);
          }
        }
        break;
      }
      case OP_I2C_SCAN: {
        ensureI2CBegin();
        String foundList = "";
        int foundCount = 0;
        for (uint8_t addr = 1; addr < 127; addr++) {
          Wire.beginTransmission(addr);
          if (Wire.endTransmission() == 0) {
            char hexBuf[8];
            snprintf(hexBuf, sizeof(hexBuf), "0x%02X", addr);
            if (foundList.length() > 0) foundList += ",";
            foundList += hexBuf;
            foundCount++;
          }
        }
        setScriptVariableByName("i2c_devices", foundList);
        setScriptVariableByName("i2c_count", String(foundCount));
        if (inst.p1 != -1) {
          const char* targetName = getPooledString(inst.p1);
          if (targetName && strlen(targetName) > 0) {
            setScriptVariableByName(targetName, foundList);
          }
        }
        break;
      }

      // ── Evrensel SPI Protokolleri (SD Kart SPI'sından Tam İzole) ──
      case OP_SPI_BEGIN: {
        int sck  = (inst.p1 != -1) ? resolveParam(inst.p1).toInt() : -1;
        int miso = (inst.p2 != -1) ? resolveParam(inst.p2).toInt() : -1;
        int mosi = (inst.p3 != -1) ? resolveParam(inst.p3).toInt() : -1;
        uint32_t freq = (inst.p4 != -1) ? (uint32_t)resolveParam(inst.p4).toInt() : 10000000;
        if (!userSPI) {
          userSPI = new SPIClass(HSPI); // HSPI / SPI3_HOST (SD kart FSPI'dan bağımsız)
        }
        userSPI->begin(sck, miso, mosi, -1);
        userSPI->setFrequency(freq);
        break;
      }
      case OP_SPI_SELECT: {
        int csPin = resolveParam(inst.p1).toInt();
        pinMode(csPin, OUTPUT);
        digitalWrite(csPin, LOW);
        break;
      }
      case OP_SPI_DESELECT: {
        int csPin = resolveParam(inst.p1).toInt();
        digitalWrite(csPin, HIGH);
        break;
      }
      case OP_SPI_TRANSFER: {
        uint8_t outVal = (uint8_t)resolveParam(inst.p1).toInt();
        uint8_t inVal = 0;
        if (userSPI) {
          inVal = userSPI->transfer(outVal);
        }
        setScriptVariableByName("spi_result", String(inVal));
        if (inst.p2 != -1) {
          const char* targetName = getPooledString(inst.p2);
          if (targetName && strlen(targetName) > 0) {
            int vid = getVariableId(targetName, true);
            if (vid != -1) scriptVariables[vid] = ScriptValue((int32_t)inVal);
          }
        }
        break;
      }
      case OP_SPI_WRITE: {
        uint8_t outVal = (uint8_t)resolveParam(inst.p1).toInt();
        if (userSPI) {
          userSPI->write(outVal);
        }
        break;
      }
      case OP_SPI_READ: {
        uint8_t inVal = 0;
        if (userSPI) {
          inVal = userSPI->transfer(0x00);
        }
        setScriptVariableByName("spi_result", String(inVal));
        if (inst.p1 != -1) {
          const char* targetName = getPooledString(inst.p1);
          if (targetName && strlen(targetName) > 0) {
            int vid = getVariableId(targetName, true);
            if (vid != -1) scriptVariables[vid] = ScriptValue((int32_t)inVal);
          }
        }
        break;
      }

      // ── LOCAL Degisken Kapsami (Scope Isolation) ──
      case OP_LOCAL: {
        if (inst.p1 != -1) {
          const char* rawP = getPooledString(inst.p1);
          if (rawP) {
            String sLocal = String(rawP);
            int startP = 0;
            while (startP <= (int)sLocal.length()) {
              int commaP = sLocal.indexOf(',', startP);
              String vName = (commaP != -1) ? sLocal.substring(startP, commaP) : sLocal.substring(startP);
              startP = (commaP != -1) ? commaP + 1 : sLocal.length() + 1;
              vName.trim();
              if (vName.length() > 0 && localStackTop < MAX_LOCAL_VARS_STACK - 1) {
                int vid = getVariableId(vName, true);
                if (vid != -1) {
                  localStack[++localStackTop] = { gosubTop, vid, scriptVariables[vid] };
                }
              }
            }
          }
        }
        break;
      }

      // --- 10. Arrays ---
      case OP_ARRAY: {
        String p = expandVars(getPooledString(inst.p1));
        char name[24]; int size=0, width=0;
        if (scriptArrayCount < MAX_SCRIPT_ARRAYS) {
          int n = sscanf(p.c_str(), "%s %d %d", name, &size, &width);
          strncpy(scriptArrays[scriptArrayCount].name, name, 23);
          scriptArrays[scriptArrayCount].size = (size > 0 && size <= MAX_ARRAY_SIZE) ? size : 0;
          scriptArrays[scriptArrayCount].width = width;
          scriptArrayCount++;
        }
        break;
      }
      case OP_ASET: {
        // p1=array_name, p2=index_expr, p3=value_expr
        const char* name = getPooledString(inst.p1);
        int idx = resolveParam(inst.p2).toInt();
        ScriptArray* a = findArrayCached(name);
        if (a && idx >= 0 && idx < MAX_ARRAY_SIZE) {
          // Sayısal literal (PTAG_INT) desteği ile çökme engellendi 🛡️
          a->values[idx] = (inst.p3 != -1 && inst.p3 != 0) ? resolveParam(inst.p3) : ScriptValue();
          if (idx >= a->size) a->size = idx + 1;
        }
        break;
      }
      case OP_AGET: {
        const char* p1Str = getPooledString(inst.p1);
        const char* p2Str = getPooledString(inst.p2);
        
        if (inst.p3 == -1 || inst.p3 == 0) {
            // 2 Parameters: aget array index -> math_result
            int idx = resolveParam(inst.p2).toInt();
            ScriptArray* a = findArrayCached(p1Str);
            if (a && idx >= 0 && idx < a->size) {
                scriptVariables[getVariableId("math_result", true)] = a->values[idx];
            }
        } else {
            // 3 Parameters: aget var array index
            int idx = resolveParam(inst.p3).toInt();
            ScriptArray* a = findArrayCached(p2Str);
            if (a && idx >= 0 && idx < a->size) {
                // 🔥 Hantal string çevirileri iptal! Doğrudan objeyi ata (Sıfır RAM Sızıntısı)
                int targetVarId = getVariableId(p1Str, true);
                if (targetVarId != -1) {
                    scriptVariables[targetVarId] = a->values[idx];
                }
            }
        }
        break;
      }
      case OP_ASET2D: {
        if (inst.p2 != -1 && inst.p3 != -1 && inst.p4 != -1) {
          const char* name = getPooledString(inst.p1);
          int x = resolveParam(inst.p2).toInt();
          int y = resolveParam(inst.p3).toInt();
          ScriptValue val = resolveParam(inst.p4);
          ScriptArray* a = findArrayCached(name);
          if (a && a->width > 0) {
            int idx = y * a->width + x;
            if (idx >= 0 && idx < MAX_ARRAY_SIZE) {
              a->values[idx] = val;
              if (idx >= a->size) a->size = idx + 1;
            }
          }
        } else {
          String p = expandVars(getPooledString(inst.p1));
          char name[24]; char valExpr[64]; int x, y;
          if(sscanf(p.c_str(), "%s %d %d %[^\n]", name, &x, &y, valExpr)>=4) {
            ScriptArray* a = findArrayCached(name);
            if(a && a->width > 0) {
              int idx = y * a->width + x;
              if(idx >= 0 && idx < MAX_ARRAY_SIZE) {
                a->values[idx] = evaluateValueToSV(valExpr, 0);
                if(idx >= a->size) a->size = idx + 1;
              }
            }
          }
        }
        break;
      }
      case OP_AGET2D: {
        if (inst.p2 != -1 && inst.p3 != -1 && inst.p4 != -1) {
          const char* name = getPooledString(inst.p1);
          int x = resolveParam(inst.p2).toInt();
          int y = resolveParam(inst.p3).toInt();
          const char* varName = getPooledString(inst.p4);
          ScriptArray* a = findArrayCached(name);
          if (a && a->width > 0 && varName) {
            int idx = y * a->width + x;
            if (idx >= 0 && idx < a->size) {
              int targetVarId = getVariableId(varName, true);
              if (targetVarId != -1) scriptVariables[targetVarId] = a->values[idx];
            } else {
              setScriptVariableByName(varName, "0");
            }
          }
        } else {
          String p = expandVars(getPooledString(inst.p1));
          char name[24], varName[24]; int x, y;
          if(sscanf(p.c_str(), "%s %d %d %s", name, &x, &y, varName)>=4) {
            ScriptArray* a = findArrayCached(name);
            if(a && a->width > 0) {
              int idx = y * a->width + x;
              if(idx >= 0 && idx < a->size) setScriptVariableByName(varName, a->values[idx].toString());
              else setScriptVariableByName(varName, "0");
            }
          }
        }
        break;
      }
      case OP_FLOOR: {
        String p = expandVars(getPooledString(inst.p1)); int spIdx = p.indexOf(' ');
        if(spIdx != -1) {
          String varN = p.substring(0, spIdx);
          float val = evaluateValue(expandVars(p.substring(spIdx+1))).toFloat();
          setScriptVariableByName(varN, String((int)floor(val)));
        } else {
          float val = getScriptVariableByName(p).toFloat();
          setScriptVariableByName(p, String((int)floor(val)));
        }
        break;
      }
      case OP_CEIL: {
        String p = expandVars(getPooledString(inst.p1)); int spIdx = p.indexOf(' ');
        if(spIdx != -1) {
          String varN = p.substring(0, spIdx);
          float val = evaluateValue(expandVars(p.substring(spIdx+1))).toFloat();
          setScriptVariableByName(varN, String((int)ceil(val)));
        } else {
          float val = getScriptVariableByName(p).toFloat();
          setScriptVariableByName(p, String((int)ceil(val)));
        }
        break;
      }

      case OP_ALEN: {
        String p = expandVars(getPooledString(inst.p1)); int sp = p.indexOf(' ');
        if(sp != -1) {
          String name = p.substring(0, sp); name.trim();
          String var  = p.substring(sp+1);  var.trim();
          ScriptArray* a = findArray(name.c_str());
          setScriptVariableByName(var, a ? String(a->size) : "0");
        }
        break;
      }
      case OP_AUDIO: {
        String p = expandVars(getPooledString(inst.p1));
        if(p=="STOP") audioStop(); else if(p=="PAUSE") audioPause();
        else if(p.startsWith("VOLUME ")) audioSetVolume(p.substring(7).toInt());
        else if(p=="STATUS") setScriptVariableByName("audio_result", audioStatus());
        break;
      }
      case OP_PLAY: audioPlay(expandVars(getPooledString(inst.p1))); break;
      
      // --- 12. IPC ---
      case OP_IPC: {
        String p = expandVars(getPooledString(inst.p1));
        int sp = p.indexOf(' ');
        if(sp != -1) {
          String key = p.substring(0, sp), val = p.substring(sp+1);
          setScriptVariableByName(key, val);
        }
        break;
      }

      // --- 13. UI Helpers ---
      case OP_BUTTON: {
        String p = expandVars(getPooledString(inst.p1)); int x,y,w,h; char label[32];
        if(sscanf(p.c_str(),"%d %d %d %d %s", &x, &y, &w, &h, label)>=5) {
          xSemaphoreTake(systemMutex, portMAX_DELAY);
          videodisplay.fillRect(x,y,w,h,themeColorAccent);
          videodisplay.setTextColor(themeColorBG); videodisplay.setCursor(x+5,y+5); videodisplay.print(label);
          xSemaphoreGive(systemMutex);
          if(leftButton && mouseX>=x && mouseX<=x+w && mouseY>=y && mouseY<=y+h) {
             setScriptVariableByName("button_click", "1"); setScriptVariableByName("button_name", String(label));
          } else setScriptVariableByName("button_click", "0");
        }
        break;
      }

      case OP_SETTEXT: {
        String p = getPooledString(inst.p1);
        int sz=1, fnt=0; 
        if(sscanf(p.c_str(), "%d %d", &sz, &fnt)>=1) {
           videodisplay.setTextSize(sz);
        }
        break;
      }
      
      case OP_LOADSPRITE: {
        int id = evaluateValueToSV(getPooledString(inst.p1), 0).toInt();
        String path = evaluateValueToSV(getPooledString(inst.p2), 0).toString();
        if (id >= 0 && id < MAX_SPRITES && sdCardPresent) {
          freeSprite(id);
          File f = SD.open(path);
          if (f) {
            f.seek(18); int32_t w, h; f.read((uint8_t*)&w, 4); f.read((uint8_t*)&h, 4);
            f.seek(10); int32_t offset; f.read((uint8_t*)&offset, 4); f.seek(offset);
            int absW = abs(w), absH = abs(h);
            uint8_t* data = (uint8_t*)heap_caps_malloc(absW * absH, MALLOC_CAP_SPIRAM);
            if (data) {
              size_t rowSize = (absW * 3 + 3) & ~3;
              uint8_t* scanline = (uint8_t*)malloc(rowSize);
              if (scanline) {
                for (int j = 0; j < absH; j++) {
                  f.read(scanline, rowSize);
                  int py = (h > 0) ? (absH - 1 - j) : j;
                  for (int i = 0; i < absW; i++) {
                    uint8_t b=scanline[i*3], g=scanline[i*3+1], r=scanline[i*3+2];
                    data[py * absW + i] = videodisplay.base.rgb(r, g, b);
                  }
                }
                free(scanline);
                globalSprites[id] = { data, (uint16_t)absW, (uint16_t)absH, true };
                logToFile("[VM] Sprite " + String(id) + " loaded: " + String(absW) + "x" + String(absH));
              } else free(data);
            }
            f.close();
          }
        }
        break;
      }
      case OP_DRAWSPRITE: {
        int id = evaluateValueToSV(getPooledString(inst.p1), 0).toInt();
        int x  = evaluateValueToSV(getPooledString(inst.p2), 0).toInt();
        int y  = evaluateValueToSV(getPooledString(inst.p3), 0).toInt();
        if (vmDebugActive) Serial.printf("[VM] DRAWSPRITE id=%d at %d,%d\n", id, x, y);
        if (id >= 0 && id < MAX_SPRITES && globalSprites[id].loaded && videodisplay.base.dmaBuffer) {
          Sprite& s = globalSprites[id];
          int b = videodisplay.base.backBuffer;

          int startY = 0, endY = s.h;
          if (y < 0) startY = -y;
          if (y + endY > SCREEN_HEIGHT) endY = SCREEN_HEIGHT - y;

          int startX = 0, endX = s.w;
          if (x < 0) startX = -x;
          if (x + endX > SCREEN_WIDTH) endX = SCREEN_WIDTH - x;

          if (startX < endX && startY < endY) {
            for (int j = startY; j < endY; j++) {
              int py = y + j;
              uint8_t *destLine = videodisplay.base.dmaBuffer->getLineAddr8(py, b);
              if (!destLine) continue;

              const uint8_t *srcRow = &s.data[j * s.w];
              uint8_t *destRow = destLine + x;

              // TURBO: Doğrudan DMA satırına şeffaflık kontrollü bellek aktarımı!
              for (int i = startX; i < endX; i++) {
                uint8_t color = srcRow[i];
                if (color != 0x00) {
                  destRow[i] = color;
                }
              }
            }
          }
        }
        break;
      }
      
      case OP_NOP: break; // Normal: bos satir, yorum veya etiket

      // ── TURBO Register Opcode Handlers ──────────────────────────────
      case OP_RMOV: {
        int rd = inst.p1 & 0x3FF; // Unpack register index
        if (rd < 0 || rd >= VM_REGISTER_COUNT) {
          vmGSOD("RMOV: Gecersiz dest register R" + String(rd), lineNumber); break;
        }
        if (inst.p3 == -1) {
          // rload path
          ScriptValue val = resolveParam(inst.p2);
          vmReg(rd) = val;
        } else {
          // rmov path
          int rs = inst.p2 & 0x3FF; 
          if (rs < 0 || rs >= VM_REGISTER_COUNT) {
            vmGSOD("RMOV: Gecersiz src register R" + String(rs), lineNumber); break;
          }
          vmReg(rd) = vmReg(rs);
        }
        break;
      }
      case OP_RADD:
      case OP_RSUB:
      case OP_RMUL:
      case OP_RDIV: {
        int rd = inst.p1 & 0x3FF; 
        int ra = inst.p2 & 0x3FF;
        int rb = inst.p3 & 0x3FF;
        
        if (rd < 0 || rd >= VM_REGISTER_COUNT ||
            ra < 0 || ra >= VM_REGISTER_COUNT ||
            rb < 0 || rb >= VM_REGISTER_COUNT) {
          vmGSOD("Register erisimi sinir disi", lineNumber);
          break;
        }
        float a = vmReg(ra).toFloat();
        float b = vmReg(rb).toFloat();
        if (inst.op == OP_RDIV && b == 0.0f) {
          vmGSOD("RDIV: Sifira bolme! R" + String(rb) + "=0", lineNumber);
          break;
        }
        float result = 0;
        switch(inst.op) {
          case OP_RADD: result = a + b; break;
          case OP_RSUB: result = a - b; break;
          case OP_RMUL: result = a * b; break;
          case OP_RDIV: result = a / b; break;
          default: break;
        }
        bool useFloat = (vmReg(ra).type == VAL_FLOAT || vmReg(rb).type == VAL_FLOAT
                         || inst.op == OP_RDIV);
        if (useFloat) {
          vmReg(rd).setFloat(result);
        } else {
          vmReg(rd).setInt((int32_t)result);
        }
        break;
      }

      // ── TURBO Grafik Register Handler'ları ─────────────────────────
      // evaluateValueToSV YOK — sadece register okuma, nano-saniye hızında
      case OP_RPIXEL: {
        // p1=X_reg, p2=Y_reg, p3=Color_reg (-1=themeAccent)
        int x = vmReg(inst.p1 & 0x3FF).toInt();
        int y = vmReg(inst.p2 & 0x3FF).toInt();

        uint16_t c = themeColorAccent;
        if (inst.p3 != -1 && inst.p3 != 0) {
          c = (uint16_t)vmReg(inst.p3 & 0x3FF).toInt();
        }

        // Güvenli GFX Çizimi (Korumalı) 🛡️
        if (holdingVgaLock || xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            videodisplay.drawPixel(x, y, c);
            if (!holdingVgaLock) xSemaphoreGiveRecursive(systemMutex);
        }
        break;
      }
      case OP_RLINE: {
        int x1r = inst.p1 & 0x3FF, y1r = inst.p2 & 0x3FF;
        int x2r = inst.p3 & 0x3FF, y2r = inst.p4 & 0x3FF;
        if (x1r>=VM_REGISTER_COUNT||y1r>=VM_REGISTER_COUNT||x2r>=VM_REGISTER_COUNT||y2r>=VM_REGISTER_COUNT) {
          vmGSOD("RLINE: Gecersiz register", lineNumber); break;
        }
        int x1 = vmReg(x1r).toInt();
        int y1 = vmReg(y1r).toInt();
        int x2 = vmReg(x2r).toInt();
        int y2 = vmReg(y2r).toInt();
        uint16_t c = themeColorAccent;
        if (inst.p5 != -1) {
           int cr = inst.p5 & 0x3FF;
           if (cr < VM_REGISTER_COUNT) c = (uint16_t)vmReg(cr).toInt();
        }
        videodisplay.drawLine(x1, y1, x2, y2, c);
        break;
      }
      case OP_RSETCOLOR: {
        int rr = inst.p1 & 0x3FF, gr = inst.p2 & 0x3FF, br = inst.p3 & 0x3FF;
        if (rr>=VM_REGISTER_COUNT||gr>=VM_REGISTER_COUNT||br>=VM_REGISTER_COUNT) {
          vmGSOD("RSETCOLOR: Gecersiz register", lineNumber); break;
        }
        int r = vmReg(rr).toInt();
        int g = vmReg(gr).toInt();
        int b = vmReg(br).toInt();
        themeColorAccent = videodisplay.RGB(r, g, b);
        break;
      }
      case OP_RGET_IND: 
      case OP_RSET_IND: {
        int rd = inst.p1 & 0x3FF; 
        int rs = inst.p2 & 0x3FF;
        ScriptValue& regVal = vmReg(rs);
        int idx;
        if (regVal.type == VAL_STRING) {
            if (isActuallyNum(regVal.sVal)) {
                idx = (int)atof(regVal.sVal.c_str());
            } else {
                idx = -1;
            }
        } else {
            idx = (int)roundf(regVal.toFloat());
        }
        if (idx < 0 || idx >= VM_REGISTER_COUNT) {
            Serial.printf("!!! 1124 ENGELLENDİ !!! Kaynak: R%d, Hatalı Index: %d, Op: %s\n", 
                          rs, idx, (inst.op == OP_RGET_IND ? "RGET" : "RSET"));
            vmGSOD("Register Index Tasmasi: " + String(idx) + " (Limit 1024)", lineNumber);
            break;
        }
        if (inst.op == OP_RGET_IND) {
            vmReg(rd) = vmReg(idx); 
        } else {
            vmReg(idx) = vmReg(rd); 
        }
        break;
      }

      default: 
        if (inst.op == OP_UNKNOWN) {
          showSystemError("Script Calisma Hatasi", "Gecersiz komut. Satir: " + String(scriptCurrentLine+1) + "\nOpCode: " + String(inst.op));
        }
        break;
    }
    scriptCurrentLine++;
    }
  if (holdingVgaLock) { xSemaphoreGiveRecursive(systemMutex); holdingVgaLock = false; }
  Serial.printf("[VM-EXIT] runEyuScriptTask exited loop. scriptCurrentLine: %d, scriptLineCount: %d, runningScript: %d\n", 
                scriptCurrentLine, scriptLineCount, runningScript);
  releaseScriptArrays(); // Clean up PSRAM arrays
  // scriptVariables + scriptVarNames String heap'ini geri ver (leak onleme)
  for (int i = 0; i < scriptVarCount; i++) {
    scriptVariables[i] = ScriptValue();
    scriptVarNames[i]  = String();
  }
  scriptVarCount = 0;
  Wire.end();
  if (userSPI) {
    userSPI->end();
    delete userSPI;
    userSPI = nullptr;
  }
  includedFiles.clear();
  localStackTop = -1;
  runningScript = false; desktopMessage = "Script finished";
  turnOffStatusLED(); vgaCleanupScanline();
  staticBackgroundDrawn = false; desktopNeedsRedraw = true;
  scriptTaskHandle = NULL; vTaskDelete(NULL);
}

void stopEyuScript() {
  if (runningScript) {
    runningScript = false;
    // Script kendi kapanana kadar bekle (temiz shutdown yolu)
    int timeout = 0;
    while (scriptTaskHandle != NULL && timeout < 150) {  // max 1.5s bekle
      vTaskDelay(pdMS_TO_TICKS(10));
      timeout++;
    }
    // Task kendisi kapatmadiysa zorla sonlandir + bellek temizle
    if (scriptTaskHandle) {
      Serial.printf("[VM] Zorla kill (timeout %dms). Bellek temizleniyor...\n", timeout*10);
      vTaskDelete(scriptTaskHandle);
      scriptTaskHandle = NULL;
      // ── Zorla kill sonrasi String destructor'larını uyandir ──
      // PSRAM String sızıntılarını (leak) bu şekilde engelliyoruz ✅
      releaseScriptArrays();
      
      for (int i = 0; i < VM_PSRAM_COUNT; i++) vmPsramRegs[i] = ScriptValue();
      for (int i = 0; i < MAX_SCRIPT_VARS; i++) {
        scriptVariables[i] = ScriptValue();
        scriptVarNames[i]  = String();
      }
      Wire.end();
      if (userSPI) {
        userSPI->end();
        delete userSPI;
        userSPI = nullptr;
      }
      includedFiles.clear();
      localStackTop = -1;
      // VGA mutex'i zorla kill durumunda serbest birak
      if (holdingVgaLock && systemMutex) {
        xSemaphoreGiveRecursive(systemMutex);
        holdingVgaLock = false;
      }
      vgaCleanupScanline();
      desktopNeedsRedraw = true;
    }
  }
  logToFile("[VM] Script Stopped cleanly");
}

// Static TCB and Stack for PSRAM-backed EyuTurbo task
static StaticTask_t scriptTaskTCB;
static StackType_t* scriptTaskStackPSRAM = nullptr;
static const size_t PSRAM_VM_STACK_SIZE = 16384;

void runEyuScript(String filePath) {
  stopEyuScript(); 
  vTaskDelay(pdMS_TO_TICKS(50)); // Reclaim heap

  // Math Pool allocation: Öncelikli olarak PSRAM'de tahsis et (iç SRAM'daki baskıyı tamamen kaldırır)
  if (!vmValuePool) {
    vmValuePool = (ScriptValue*)heap_caps_malloc(VM_MATH_RECURSION * VM_MATH_STACK_SIZE * sizeof(ScriptValue), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!vmValuePool) {
      vmValuePool = (ScriptValue*)heap_caps_malloc(VM_MATH_RECURSION * VM_MATH_STACK_SIZE * sizeof(ScriptValue), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (vmValuePool) {
      for(int i = 0; i < VM_MATH_RECURSION * VM_MATH_STACK_SIZE; i++) new(&vmValuePool[i]) ScriptValue();
    }
  }
  if (!vmOpPool) {
    vmOpPool = (char*)heap_caps_malloc(VM_MATH_RECURSION * VM_MATH_STACK_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!vmOpPool) {
      vmOpPool = (char*)heap_caps_malloc(VM_MATH_RECURSION * VM_MATH_STACK_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
  }

  // Komut Havuzunu Kesin Olarak Temizle
  if (scriptProgram) {
    for (int i = 0; i < MAX_SCRIPT_LINES; i++) {
        scriptProgram[i].op = OP_UNKNOWN;
        scriptProgram[i].p1 = -1; scriptProgram[i].p2 = -1; scriptProgram[i].p3 = -1;
        scriptProgram[i].p4 = -1; scriptProgram[i].p5 = -1;
    }
  }

  uint32_t freeH = ESP.getFreeHeap();
  uint32_t maxBlock = ESP.getMaxAllocHeap();
  uint32_t freePsram = ESP.getFreePsram();
  
  globalScriptPath = filePath;
  runningScript = true;

  BaseType_t res = pdFAIL;

  // 1. ÖNCELİK: FreeRTOS portu harici PSRAM yığınına izin veriyorsa 16KB Statik Stack kullan
  if (freePsram > 65536) {
    if (!scriptTaskStackPSRAM) {
      StackType_t *candidate = (StackType_t*)heap_caps_malloc(PSRAM_VM_STACK_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (candidate && xPortcheckValidStackMem(candidate)) {
        scriptTaskStackPSRAM = candidate;
      } else if (candidate) {
        heap_caps_free(candidate);
      }
    }
    if (scriptTaskStackPSRAM && xPortcheckValidStackMem(scriptTaskStackPSRAM)) {
      scriptTaskHandle = xTaskCreateStaticPinnedToCore(
          runEyuScriptTask, "EyuTurbo", PSRAM_VM_STACK_SIZE, NULL, 5,
          scriptTaskStackPSRAM, &scriptTaskTCB, 1
      );
      if (scriptTaskHandle) {
        res = pdPASS;
        logDebugf("[VM] EyuTurbo baslatildi. PSRAM Statik Stack: %u B ✅\n", (unsigned)PSRAM_VM_STACK_SIZE);
      }
    }
  }

  // 2. YEDEK: SDK PSRAM stack desteklemiyorsa, iç DRAM üzerinde güvenli adaptif stack
  if (res != pdPASS) {
    size_t stackSize = 4096;
    if (maxBlock >= 12288) stackSize = 8192;
    else if (maxBlock >= 8192) stackSize = 6144;
    else if (maxBlock > 5000) stackSize = 4096;
    else stackSize = 3072;

    res = xTaskCreatePinnedToCore(
        runEyuScriptTask, "EyuTurbo", stackSize, NULL, 5, &scriptTaskHandle, 1
    );
    if (res == pdPASS) {
      logDebugf("[VM] EyuTurbo baslatildi. iDRAM Stack: %u B (Yedek) ✅\n", (unsigned)stackSize);
    }
  }

  if (res == pdPASS) {
    // Başarıyla başlatıldı
  } else {
    runningScript = false;
    logDebugf("[VM-ERR] Task hatasi: %d (FreeHeap: %u, MaxBlock: %u, FreePSRAM: %u)\n", res, freeH, maxBlock, freePsram);
    addEsdosOutput("Hata: Script baslatilamadi!");
  }
}
