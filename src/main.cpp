#include "Globals.h"
#include "RetroEngine.h"
#include <esp_task_wdt.h>
#include <esp_bt.h>

#include <Fonts/Audiowide_TR_12pt.h>
#include "CH375Driver.h"
#include "EyuMirrorService.h"
#include "SysProfiler.h"


// Boot screen state
bool bootComplete = false;
#define MAX_BOOT_LOGS 10
String bootLogs[MAX_BOOT_LOGS] = {"", "", "", "", "", "", "", "", "", ""};

void drawDoomLoadingScreen() {
  if (!doomLoadingActive) return;
  
  static uint32_t lastFrame = 0;
  static int spinnerFrame = 0;
  static bool showLoading = true;
  uint32_t now = millis();
  
  if (now - lastFrame > 300) {
    lastFrame = now;
    spinnerFrame = (spinnerFrame + 1) % 4;
    showLoading = !showLoading;
  }
  
  videodisplay.fillScreen(videodisplay.RGB(10, 10, 30));
  
  if (showLoading) {
    videodisplay.setTextSize(2);
    videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
    videodisplay.setCursor(100, 80);
    videodisplay.print("DOOM");
    
    videodisplay.setTextSize(1);
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(90, 110);
    
    const char* dots[] = {".", "..", "...", "...."};
    videodisplay.print("Loading");
    videodisplay.print(dots[spinnerFrame]);
  }
  
  videodisplay.setTextColor(videodisplay.RGB(200, 200, 200));
  videodisplay.setCursor(80, 130);
  videodisplay.print(doomLoadingText);
  
  int barW = 240;
  int barH = 12;
  int barX = 80;
  int barY = 150;
  
  videodisplay.drawRect(barX, barY, barW, barH, videodisplay.RGB(100, 100, 100));
  int fillW = (barW - 2) * doomLoadingProgress / 100;
  if (fillW > 0) {
    videodisplay.fillRect(barX + 1, barY + 1, fillW, barH - 2, videodisplay.RGB(0, 200, 100));
  }
  
  videodisplay.setTextColor(videodisplay.RGB(180, 180, 180));
  videodisplay.setCursor(180, 170);
  videodisplay.printf("%d%%", doomLoadingProgress);
  
  videodisplay.show();
}

extern void renderBMP(const char* filename, int x, int y, bool internalCall);

static int bootSpinnerStep = 0;

static void drawBootSpinner(int cx, int cy, int step) {
  // Clear spinner background area dynamically
  videodisplay.fillRect(cx - 20, cy - 10, 40, 20, COLOR_BACKGROUND);
  
  // Dynamic 8-dot rotating loading ring
  for (int i = 0; i < 8; i++) {
    int angleIdx = (step + i) % 8;
    float rad = angleIdx * (3.14159265f / 4.0f);
    int dx = (int)(cosf(rad) * 7.5f);
    int dy = (int)(sinf(rad) * 7.5f);
    
    uint16_t dotColor;
    if (i == 7) {
      dotColor = videodisplay.RGB(0, 255, 230); // Leading active bright dot
    } else if (i == 6) {
      dotColor = videodisplay.RGB(0, 180, 210);
    } else if (i == 5) {
      dotColor = videodisplay.RGB(0, 110, 150);
    } else {
      dotColor = videodisplay.RGB(35, 50, 70);  // Dim trail
    }
    
    if (i >= 6) {
      videodisplay.fillRect(cx + dx - 1, cy + dy - 1, 2, 2, dotColor);
    } else {
      videodisplay.drawPixel(cx + dx, cy + dy, dotColor);
    }
  }
}

static void drawBootLogo100x100(int x, int y) {
  drawEmbeddedBootLogo(x, y);
}

// ─────────────────────────────────────────────────────────────
// Dynamic Screen & Resolution Layout Computations
// ─────────────────────────────────────────────────────────────
static void getBootLayout(int sw, int sh, int& bmpX, int& bmpY, int& spinCx, int& spinCy, int& boxX, int& boxY, int& boxW, int& boxH, int& maxLines) {
  int bmpW = 100, bmpH = 100;
  bmpX = (sw - bmpW) / 2;
  bmpY = max(4, (int)(sh * 0.035f));
  
  spinCx = sw / 2;
  spinCy = bmpY + bmpH + max(10, (int)(sh * 0.045f));
  
  int marginH = max(10, (int)(sw * 0.04f));
  int marginB = max(8, (int)(sh * 0.035f));
  
  boxX = marginH;
  boxW = sw - (marginH * 2);
  boxY = spinCy + 13;
  boxH = (sh - marginB) - boxY;
  if (boxH < 25) boxH = 25;
  
  int lineH = 13;
  maxLines = (boxH - 10) / lineH;
  if (maxLines < 1) maxLines = 1;
  if (maxLines > MAX_BOOT_LOGS) maxLines = MAX_BOOT_LOGS;
}

static void renderBootLogsBox(int boxX, int boxY, int boxW, int boxH, int maxLines) {
  videodisplay.fillRect(boxX + 1, boxY + 1, boxW - 2, boxH - 2, COLOR_BACKGROUND);
  videodisplay.setTextSize(1);
  
  // Calculate max characters per line based on box width
  int maxChars = (boxW - 16) / 6;
  if (maxChars < 10) maxChars = 10;
  
  // Find visible log slice
  int startIdx = MAX_BOOT_LOGS - maxLines;
  if (startIdx < 0) startIdx = 0;
  
  int lineH = 13;
  int lineCount = 0;
  for (int i = startIdx; i < MAX_BOOT_LOGS; i++) {
    if (bootLogs[i] != "") {
      String msg = bootLogs[i];
      if ((int)msg.length() > maxChars) {
        msg = msg.substring(0, maxChars - 3) + "...";
      }
      
      videodisplay.setCursor(boxX + 8, boxY + 6 + (lineCount * lineH));
      if (i == MAX_BOOT_LOGS - 1) {
        videodisplay.setTextColor(videodisplay.RGB(0, 240, 255)); // Active line highlight
      } else {
        videodisplay.setTextColor(videodisplay.RGB(150, 180, 210));
      }
      videodisplay.print(msg.c_str());
      lineCount++;
    }
  }
}

// Draw boot screen dynamically based on SCREEN_WIDTH & SCREEN_HEIGHT
void drawBootScreen() {
  int sw = SCREEN_WIDTH;
  int sh = SCREEN_HEIGHT;
  int bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines;
  getBootLayout(sw, sh, bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines);

  int passes = useDoubleBuffering ? 2 : 1;
  for (int p = 0; p < passes; p++) {
    videodisplay.fillRect(0, 0, sw, sh, COLOR_BACKGROUND);

    // 1. 100x100 embedded boot.bmp centered dynamically
    drawBootLogo100x100(bmpX, bmpY);

    // 2. Dynamic rotating spinner below logo
    drawBootSpinner(spinCx, spinCy, bootSpinnerStep);

    // 3. Dynamic Boot Log Window Box at bottom
    videodisplay.fillRect(boxX, boxY, boxW, boxH, COLOR_BACKGROUND);
    videodisplay.drawRect(boxX, boxY, boxW, boxH, videodisplay.RGB(30, 70, 110));
    renderBootLogsBox(boxX, boxY, boxW, boxH, maxLines);

    videodisplay.show();
  }
}

void updateBootStatus(String status) {
  if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    // Shift logs up in array
    for (int i = 0; i < MAX_BOOT_LOGS - 1; i++) bootLogs[i] = bootLogs[i+1];
    bootLogs[MAX_BOOT_LOGS - 1] = "> " + status;

    if (!bootComplete && vgaInitialized) {
      int sw = SCREEN_WIDTH;
      int sh = SCREEN_HEIGHT;
      int bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines;
      getBootLayout(sw, sh, bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines);

      bootSpinnerStep = (bootSpinnerStep + 1) % 8;

      // Ensure embedded boot logo & log border remain present on both double-buffers
      drawBootLogo100x100(bmpX, bmpY);
      drawBootSpinner(spinCx, spinCy, bootSpinnerStep);
      videodisplay.drawRect(boxX, boxY, boxW, boxH, videodisplay.RGB(30, 70, 110));

      // Clear inside of log box and render text
      renderBootLogsBox(boxX, boxY, boxW, boxH, maxLines);

      videodisplay.show();
    }
    xSemaphoreGiveRecursive(systemMutex);
  }
}

void updateSystemInfo() {
  freeHeap = ESP.getFreeHeap();
  minFreeHeap = ESP.getMinFreeHeap();
  maxAllocHeap = ESP.getMaxAllocHeap();
  totalHeap = ESP.getHeapSize();
  freePsram = ESP.getFreePsram();
  totalPsram = ESP.getPsramSize();
  cpuFreq = ESP.getCpuFreqMHz();
  uptime = millis() / 1000;
  
  esp_chip_info_t chip_info;
  esp_chip_info(&chip_info);
  chipModel = chip_info.model;
  chipRevision = chip_info.revision;
  chipCores = chip_info.cores;
}

void systemUpdateTask(void* pvParameters) {
  while(1) {
    updateSystemInfo();
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"

bool verifySDRead() {
  bool gotMutex = (sdMutex && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(1000)) == pdTRUE);
  File root = SD.open("/");
  if (!root) {
    if (gotMutex) xSemaphoreGive(sdMutex);
    return false;
  }
  File testFile = SD.open("/settings.json", FILE_READ);
  if (testFile) {
    uint8_t dummy[512];
    int r = 0;
    for (int i = 0; i < 8; i++) { // Read 4KB total to trigger DMA sector transfers
      int bytes = testFile.read(dummy, sizeof(dummy));
      if (bytes <= 0) break;
      r += bytes;
    }
    testFile.close();
    root.close();
    if (gotMutex) xSemaphoreGive(sdMutex);
    return r > 0;
  }
  root.close();
  if (gotMutex) xSemaphoreGive(sdMutex);
  return true;
}

bool initSDCardAutoFreq() {
  if (sdMode == 1) {
    logCat(LOG_SD, "SDMMC 1-Bit modu baslatiliyor...");
    uint32_t sdmmcFreqs[] = { 20000000, 15000000, 10000000, 5000000 };
    for (uint32_t f : sdmmcFreqs) {
      if (EyuFS.beginSDMMC(true, sdPinSCK, sdPinMOSI, sdPinMISO, sdPinD1, sdPinD2, sdPinCS, f)) {
        if (verifySDRead()) {
          setStatusLED(EYU_LED_GREEN);
          char sdBuf[128];
          snprintf(sdBuf, sizeof(sdBuf), "BAGLANDI! SDMMC 1-Bit Mode (Frekans: %u MHz)", f / 1000000);
          logCat(LOG_SD, String(sdBuf));
          sdCardPresent = true;
          if (vgaInitialized && !bootComplete) {
            int sw = SCREEN_WIDTH, sh = SCREEN_HEIGHT;
            int bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines;
            getBootLayout(sw, sh, bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines);
            drawBootLogo100x100(bmpX, bmpY);
            videodisplay.show();
          }
          return true;
        }
        char sdRetryBuf[128];
        snprintf(sdRetryBuf, sizeof(sdRetryBuf), "Frekans %u MHz ile 4KB okuma basarisiz oldu, alt frekans deneniyor...", f / 1000000);
        logCat(LOG_SD, String(sdRetryBuf));
      }
      SD_MMC.end();
      delay(30);
    }
    logCat(LOG_SD, "SDMMC 1-Bit basarisiz! SDMMC durdurulup SPI moduna geciliyor...");
  } else if (sdMode == 2) {
    logCat(LOG_SD, "SDMMC 4-Bit modu baslatiliyor...");
    uint32_t sdmmcFreqs[] = { 20000000, 15000000, 10000000, 5000000 };
    for (uint32_t f : sdmmcFreqs) {
      if (EyuFS.beginSDMMC(false, sdPinSCK, sdPinMOSI, sdPinMISO, sdPinD1, sdPinD2, sdPinCS, f)) {
        if (verifySDRead()) {
          setStatusLED(EYU_LED_GREEN);
          char sdBuf[128];
          snprintf(sdBuf, sizeof(sdBuf), "[SD] BAGLANDI! SDMMC 4-Bit Mode (Frekans: %u MHz)", f / 1000000);
          logToFile(String(sdBuf));
          sdCardPresent = true;
          if (vgaInitialized && !bootComplete) {
            int sw = SCREEN_WIDTH, sh = SCREEN_HEIGHT;
            int bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines;
            getBootLayout(sw, sh, bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines);
            drawBootLogo100x100(bmpX, bmpY);
            videodisplay.show();
          }
          return true;
        }
      }
      SD_MMC.end();
      delay(30);
    }
    logToFile("[SD] SDMMC 4-Bit basarisiz! SDMMC durdurulup SPI moduna geciliyor...");
  }

  // SPI Fallback (SDMMC 1-Bit/4-Bit başarısız olduğunda veya varsayılan SPI seçildiğinde)
  logToFile("[SD] SPI modu deneniyor...");
  uint32_t freqs[] = { 40000000, 30000000, 25000000, 20000000, 16000000 };
  pinMode(sdPinMISO, INPUT_PULLUP);
  pinMode(sdPinCS, OUTPUT);
  digitalWrite(sdPinCS, HIGH);

  for (uint32_t freq : freqs) {
    delay(20);
    SPI.end();
    delay(20);
    SPI.begin(sdPinSCK, sdPinMISO, sdPinMOSI, sdPinCS);
    delay(20);
    if (EyuFS.begin(sdPinCS, SPI, freq)) {
      setStatusLED(EYU_LED_GREEN);
      char spiBuf[128];
      snprintf(spiBuf, sizeof(spiBuf), "[SD] BAGLANDI! SPI Mode (Frekans: %d MHz)", freq / 1000000);
      logToFile(String(spiBuf));
      sdCardPresent = true;
      if (vgaInitialized && !bootComplete) {
        int sw = SCREEN_WIDTH, sh = SCREEN_HEIGHT;
        int bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines;
        getBootLayout(sw, sh, bmpX, bmpY, spinCx, spinCy, boxX, boxY, boxW, boxH, maxLines);
        drawBootLogo100x100(bmpX, bmpY);
        videodisplay.show();
      }
      return true;
    }
  }
  sdCardPresent = false;
  logToFile("[SD] BAGLANAMADI! Tum frekanslar basarisiz oldu.");
  return false;
}

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_additions/freertos/task_snapshot.h>

// Linker script tarafından belleğe gömülen resmi semboller
extern int _data_start;
extern int _data_end;
extern int _bss_start;
extern int _bss_end;
extern int _iram_start;
extern int _iram_end;

void printFullSramMap() {
  logCat(LOG_SYS, "================================================================================");
  logCat(LOG_SYS, "           🔥 ESP32-S3 EKSIKSIZ SRAM BILANCOSU VE HARITASI 🔥                   ");
  logCat(LOG_SYS, "================================================================================");

  // 1. STATIK DERLEME VERILERI (Derleyici tarafindan kilitlenen RAM)
  uint32_t data_bytes = (uint32_t)&_data_end - (uint32_t)&_data_start;
  uint32_t bss_bytes  = (uint32_t)&_bss_end  - (uint32_t)&_bss_start;
  uint32_t iram_code  = (uint32_t)&_iram_end - (uint32_t)&_iram_start;
  uint32_t total_static = data_bytes + bss_bytes;

  logCat(LOG_SYS, "[A] STATIK BELLEK (Derleme Zamaninda Rezerve Edilen)");
  logCatf(LOG_SYS, "  1. .data Bolumu (Ilk degerli global/static degiskenler) : %7u Bayt", data_bytes);
  logCatf(LOG_SYS, "  2. .bss Bolumu  (Sifirlanmis global tamponlar/degiskenler): %7u Bayt", bss_bytes);
  logCatf(LOG_SYS, "  -> TOPLAM STATIK VERI SRAM KULLANIMI                     : %7u Bayt", total_static);
  logCatf(LOG_SYS, "  3. IRAM Kod Alani (SRAM uzerinde calisan kritik kodlar)   : %7u Bayt", iram_code);
  logCat(LOG_SYS, "--------------------------------------------------------------------------------");

  // 2. DINAMIK HEAP VE SERBEST ALAN
  size_t internal_free   = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  size_t internal_total  = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
  size_t internal_used   = internal_total - internal_free;
  size_t dma_free        = heap_caps_get_free_size(MALLOC_CAP_DMA);
  size_t dma_total       = heap_caps_get_total_size(MALLOC_CAP_DMA);

  logCat(LOG_SYS, "[B] DINAMIK YONETILEN DAHILI HEAP (DRAM)");
  logCatf(LOG_SYS, "  Toplam Dahili Heap Kapasitesi  : %7u Bayt", (unsigned int)internal_total);
  logCatf(LOG_SYS, "  Harcanan / Ayrilan Alan (Used) : %7u Bayt (Task stackleri + malloc'lar dahil)", (unsigned int)internal_used);
  logCatf(LOG_SYS, "  Bosta Bekleyen Serbest (Free)  : %7u Bayt", (unsigned int)internal_free);
  logCatf(LOG_SYS, "  -> Bunun icindeki DMA Uyumlu   : Toplam: %u Bayt | Bos: %u Bayt", 
                (unsigned int)dma_total, (unsigned int)dma_free);
  logCat(LOG_SYS, "--------------------------------------------------------------------------------");

  // 3. CALISAN GOREVLERIN (TASKS) YIGINLARI (Hafifletilmiş hızlı tarama)
  size_t internal_free_bytes = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  logCat(LOG_SYS, "[C] BELLEK DUZEYI VE HEAP OZETI");
  logCatf(LOG_SYS, "  - Dahili SRAM Bos (Internal Heap Free): %u Bayt", (unsigned int)internal_free_bytes);
  logCatf(LOG_SYS, "  - Harici PSRAM Bos (PSRAM Heap Free)  : %u Bayt", (unsigned int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  logCat(LOG_SYS, "--------------------------------------------------------------------------------");

  // 4. DONANIM VE FIZIKSEL 512 KB MATEMATIGI
  uint32_t software_total = internal_total + iram_code + total_static;
  uint32_t hardware_sram_total = 512 * 1024; // 524288 Bayt
  uint32_t reserved_by_hw_rom = hardware_sram_total - software_total;

  logCat(LOG_SYS, "[D] GERCEK DONANIM (512 KB FIZIKSEL SRAM) BILANCOSU");
  logCatf(LOG_SYS, "  Yazilima Acik Toplam SRAM (IRAM + DRAM + Statik): %7u Bayt (~%u KB)", 
                software_total, software_total / 1024);
  logCatf(LOG_SYS, "  Donanim / ROM / Bluetooth Baseband Rezervi      : %7u Bayt (~%u KB)", 
                reserved_by_hw_rom, reserved_by_hw_rom / 1024);
  logCat(LOG_SYS, "  ===============================================================");
  logCatf(LOG_SYS, "  FIZIKSEL 512 KB SRAM KONTROL TOPLAMI            : %7u Bayt (512 KB Tam!)", 
                software_total + reserved_by_hw_rom);
  logCat(LOG_SYS, "================================================================================");
}

void dumpAllSramTasks() {
  if (!enableSramReports || !logSystemActive) return;
  SysProfiler::logAllToLogcat();
}



void setup() {
  systemMutex = xSemaphoreCreateRecursiveMutex();
  sdMutex     = xSemaphoreCreateBinary();
  xSemaphoreGive(sdMutex);   // Başlangıçta alınabilir
  ipcQueue    = xQueueCreate(16, sizeof(IpcMsg));
  // BG task slotlarını sıfırla
  for (int i = 0; i < MAX_BG_TASKS; i++) {
    bgTasks[i].active     = false;
    bgTasks[i].handle     = NULL;
    bgTasks[i].msgPending = false;
  }
  windowCount = 0;
  focusedWindowIndex = -1;
  memset(windows, 0, sizeof(windows));
  
  Serial.begin(115200);   // USB Debug Port
  initEyuMirror();
  allocatePSRAMGlobals();
  
  // Arduino UART USB Host Port (RX=3, TX=46)
  Serial1.begin(115200, SERIAL_8N1, 3, 46);
  delay(100);
  Serial1.println("SYS,RESET_HANDSHAKE"); // Leonardo'ya reset gönder
  Serial1.println("SYS,PING");            // Leonardo'yu dürt
  
  delay(100);
  EEPROM.begin(512);
  loadSettings();
  pinMode(buzzerPin, OUTPUT);
  digitalWrite(buzzerPin, LOW);

  if (audioPin >= 0) {
    pinMode(audioPin, OUTPUT);
  }

  // CRITICAL: Detach pins (10, 11, 12, 13, 14, 15) so they can be used for SD and VGA
  // USB pins (19, 20) will be managed by the USB Host driver
  for(int p : {10, 11, 12, 13, 14, 15}) {
      gpio_reset_pin((gpio_num_t)p);
  }
  
  // Initialize LED
  statusLED.begin();
  statusLED.setBrightness(50);
  setStatusLED(EYU_LED_RED);

  // 1. SD Card Init (Auto detect SPI / SDMMC 1-Bit / SDMMC 4-Bit)
  logCat(LOG_SD, "Depolama Birimi Baslatiliyor...");
  if (enableSDCardInit) {
    initSDCardAutoFreq();
  }

  // 1b. CH375 USB Flash Bellek (SD Karttan bagimsiz, her zaman eszamanli baslatilir)
  logCat(LOG_CH375, "CH375 USB Host deneniyor...");
  CH375FS.begin(CH375_RX, CH375_TX);
  
  int usbRetries = 3;
  usbPresent = false;
  while (usbRetries > 0) {
    if (CH375FS.mount()) {
      usbPresent = true;
      if (!sdCardPresent) {
        setStatusLED(EYU_LED_CYAN);
      }
      logCat(LOG_CH375, "CH375 USB Bellek Algilandi ve Monte Edildi!");
      break;
    }
    delay(200);
    usbRetries--;
  }
  if (!usbPresent) {
    logCat(LOG_CH375, "CH375 USB Bellek takili degil veya yanit vermedi.");
  }

  // 1b. Coprocessor (Leonardo) El Sıkışma Kontrolü (Her durumda çalışır)
  logCat(LOG_BOOT, "Leonardo Coprocessor (GPIO 3/46) el sikisma denetimi...");
  Serial1.println("SYS,RESET_HANDSHAKE");
  delay(50);
  
  unsigned long startWait = millis();
  while (millis() - startWait < 1500) {
    Serial1.println("SYS,DRV:NORMAL"); // Leonardo'ya sen hazır mısın sorgusu gönder
    delay(20);
    while (Serial1.available()) {
      String resp = Serial1.readStringUntil('\n');
      resp.trim();
      if (resp.length() > 0) {
        logCat(LOG_BOOT, "[UART-RAW] " + resp);
        processSerialInput(resp);
        if (inputDriverVerified) {
          logCat(LOG_BOOT, "Leonardo Coprocessor Basariyla El Sikisti (Handshake OK)!");
          break;
        }
      }
    }
    if (inputDriverVerified) break;
    delay(50);
  }

  // Load JSON settings if SD card or USB is mounted
  if (sdCardPresent || usbPresent) {
    loadSettings();
  }

  // --- 2. VGA Init ---
  char vgaBuf[64];
  snprintf(vgaBuf, sizeof(vgaBuf), "Baslatiliyor (%d-Bit Modu)...", vgaBitMode);
  logCat(LOG_VGA, String(vgaBuf));
  esp_task_wdt_deinit();
  disableLoopWDT();
  initSprites();
  
  const Mode* bootModes[] = { 
    &Mode::MODE_320x200x70, &Mode::MODE_320x240x60, 
    &Mode::MODE_400x300x60, &Mode::MODE_640x400x70,
    &Mode::MODE_640x480x60
  };
  if (currentResolutionIndex < 0 || currentResolutionIndex > 4) currentResolutionIndex = 2;
  const Mode& initMode = *bootModes[currentResolutionIndex];

  bool vgaOk = false;
  if (vgaBitMode == 8) {
    vgaOk = videodisplay.init8Bit(initMode, vgaRedPins, vgaGreenPins, vgaBluePins, vgaHSyncPin, vgaVSyncPin);
  } else {
    vgaOk = videodisplay.init(initMode, vgaRedPins[0], vgaGreenPins[0], vgaBluePins[0], vgaHSyncPin, vgaVSyncPin);
  }

  if (vgaOk) {
    vgaInitialized = true;
    videodisplay.setFont(NULL);
    videodisplay.setTextSize(1);
    drawBootScreen();
    updateBootStatus("VGA Ready");
    if(sdCardPresent) updateBootStatus("SD Card found!"); else updateBootStatus("No SD Card");
  } else {
    logToFile("[VGA] Baslatma HATASI!");
  }

  // 3b. USB VBUS Power Enable (CRITICAL for some S3 boards)
#ifdef VBUS_ENABLE_PIN
  char vbusBuf[64];
  snprintf(vbusBuf, sizeof(vbusBuf), "[USB] Enabling VBUS Power (Pin %d)...", VBUS_ENABLE_PIN);
  logToFile(String(vbusBuf));
  pinMode(VBUS_ENABLE_PIN, OUTPUT);
  digitalWrite(VBUS_ENABLE_PIN, HIGH); 
  delay(300); // Increased to 300ms for even better stability
#endif

  // 4. USB & Bluetooth Drivers (Must initialize BEFORE storage GSOD check so keyboard/input works!)
  initUSBHost();
  if (enableBluetoothHost) {
    initBluetoothHost();
  } else {
    btMemoryReleased = true;
    esp_bt_mem_release(ESP_BT_MODE_BLE);
    logCat(LOG_BOOT, "Step 4: Bluetooth devre disi. ~45 KB Dahili SRAM sisteme serbest birakildi!");
  }

  if (vgaInitialized) {
    if (enableGSODOnNoStorage && !sdCardPresent && !usbPresent) {
      gsodTitle = "Depolama Hatasi";
      gsodMessage = "Sistem SD kart veya USB bellek algilayamadi.\n[M] tusuna basarak SD modunu degistirebilirsiniz (SPI/1-Bit/4-Bit).\n[ESC] ile EsDOS'a gecebilirsiniz.";
      showSystemError(gsodTitle, gsodMessage);
    }
    if(sdCardPresent) updateBootStatus("SD Card found!"); else updateBootStatus("No SD Card");
  }
  
  setStatusLED(EYU_LED_YELLOW);
  
  logCat(LOG_BOOT, "Step 1: Initializing Desktop...");
  initializeDesktop();
  
  logCat(LOG_BOOT, "Step 2: Loading WiFi credentials...");
  loadWiFiCredentials();
  if (enableWiFiAutoConnect && wifiAutoConnect && wifiSSID.length() > 0) {
    logCat(LOG_NET, "WiFi Baglaniyor: " + wifiSSID);
    connectToWiFi();
    unsigned long wifiStart = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 5000) {
      updateBootStatus("WiFi Bekleniyor... (" + String((5000 - (millis() - wifiStart)) / 1000 + 1) + "s)");
      esp_task_wdt_reset();
      vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (WiFi.status() == WL_CONNECTED) {
      wifiConnected = true;
      currentSSID = WiFi.SSID();
      updateBootStatus("WiFi Baglandi! (" + WiFi.localIP().toString() + ")");
    } else {
      updateBootStatus("WiFi Zaman Asimi (5s)");
    }
  }
  
  // Load Theme & Wallpaper
  logCat(LOG_BOOT, "Step 3: Loading Theme Settings...");
  extern void loadThemeSettings();
  loadThemeSettings();

  lastFrameTime = millis();
  
  // Transition: Clear both buffers from boot screen artifacts (if not in GSOD error)
  if (vgaInitialized && !systemInErrorState) {
    logCat(LOG_BOOT, "Step 4: Clearing display buffers...");
    if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      videodisplay.fillScreen(themeColorBG); videodisplay.show();
      videodisplay.fillScreen(themeColorBG); videodisplay.show();
      xSemaphoreGiveRecursive(systemMutex);
    }
  }

  bootComplete = true; 
  desktopNeedsRedraw = true;
  staticBackgroundDrawn = false;
  if (vgaInitialized && !systemInErrorState) {
    logCat(LOG_BOOT, "Step 5: Rendering initial desktop...");
    if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      renderDesktop();
      drawCursor();
      videodisplay.show();
      xSemaphoreGiveRecursive(systemMutex);
    }
  }
  logCat(LOG_BOOT, "Step 6: Starting external module services...");
  startExternalAppServices();

  // ── Autorun Scripts (/autorun/ → foreground, /autorun/bg/ → background)
  logCat(LOG_BOOT, "Step 7: Checking Autorun...");
  if (sdCardPresent) {
    bool gotMutex = (sdMutex && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(1000)) == pdTRUE);
    // BG scripts: /autorun/bg/*.bgeyu or *.eyu  -- run in background
    if (SD.exists("/autorun/bg")) {
      File bgDir = SD.open("/autorun/bg");
      if (bgDir && bgDir.isDirectory()) {
        updateBootStatus("BG autorun...");
        File f = bgDir.openNextFile();
        int maxBg = 10;
        while (f && maxBg > 0) {
          String name = String(f.name());
          if (!f.isDirectory() && (name.endsWith(".eyu") || name.endsWith(".bgeyu"))) {
            String fullPath = "/autorun/bg/" + name.substring(name.lastIndexOf('/') + 1);
            int slot = runBgScript(fullPath);
            char bgBuf[128];
            snprintf(bgBuf, sizeof(bgBuf), "[AUTORUN-BG] %s -> slot %d", fullPath.c_str(), slot);
            logToFile(String(bgBuf));
          }
          f.close();
          f = bgDir.openNextFile();
          maxBg--;
        }
        bgDir.close();
      }
    }
    // FG script: /autorun/startup.eyu runs in foreground (one file)
    bool hasStartup = SD.exists("/autorun/startup.eyu");
    if (gotMutex) xSemaphoreGive(sdMutex);
    
    if (hasStartup) {
      updateBootStatus("Startup script...");
      runEyuScript("/autorun/startup.eyu");
    }
  }
  if (mirrorAutoStartUart) {
    logCat(LOG_BOOT, "EyuMirror UART otomatik baslatma aktif -> baslatiliyor...");
    startEyuMirror();
  }
  if (mirrorAutoStartTcp) {
    logCat(LOG_BOOT, "EyuMirror TCP otomatik baslatma aktif -> baslatiliyor...");
    startEyuMirrorTcp();
  }
  logCat(LOG_BOOT, "Step 8: Setup complete! Entering main loop()...");
  dumpAllSramTasks();
}

void loop() {
  if (gsodPending) {
    gsodPending = false;
    showSystemError(gsodTitle, gsodMessage);
  }

  if (systemInErrorState) {
    processUSBInput();
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(100));
    return;
  }
  
  unsigned long currentTime = millis();
  
  // 0a. EyuMirror PC Girdi Kontrolü (Serial: USB CDC)
  eyuMirrorProcessIncoming();

  // 0. Seri porttan gelen UART paketlerini oku (Serial1: GPIO 3/46) - Non-Blocking
  static String serialBuffer = "";
  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      serialBuffer.trim();
      if (serialBuffer.length() > 0) {
        if (serialBuffer.startsWith("UR,")) {
          lastUsbResponse = serialBuffer;
          usbResponseReady = true;
        } else {
          processSerialInput(serialBuffer);
        }
      }
      serialBuffer = "";
    } else if (c != '\r') {
      serialBuffer += c;
      if (serialBuffer.length() > 256) {
        serialBuffer = ""; // Safety reset
      }
    }
  }

  // 1. Girdileri işle (Mouse, Klavye, BLE - Core 1 UI / Input loop)
  processUSBInput();

  // Asenkron WiFi durum takibi (Bloklamasız)
  if (!wifiConnected && WiFi.status() == WL_CONNECTED) {
    wifiConnected = true;
    currentSSID = WiFi.SSID();
  }

  // Döngüye ilk girişte canlılık sinyalini 1 kez yazdır
  static bool firstHeartbeatPrinted = false;
  if (!firstHeartbeatPrinted) {
    firstHeartbeatPrinted = true;
    logCat(LOG_SYS, "Main loop active & running OK.");
  }

  // Her 15 saniyede bir Seri Terminale SRAM raporu yazdır
  static unsigned long lastSramReportTime = millis();
  if (currentTime - lastSramReportTime >= 15000) {
    lastSramReportTime = currentTime;
    dumpAllSramTasks();
  }

  // 1b. BG → Foreground IPC mesajlarını işle
  IpcMsg msg;
  while (ipcQueue && xQueueReceive(ipcQueue, &msg, 0) == pdTRUE) {
    setScriptVariableByName(String(msg.key), String(msg.val));
  }
  // Tamamlanmış BG task slotlarını temizle
  for (int i = 0; i < MAX_BG_TASKS; i++) {
    if (bgTasks[i].active && bgTasks[i].handle == NULL) {
      bgTasks[i].active = false;
    }
  }
  // Browser yükleme animasyonu ve URL çubuğu imleç yanıp sönmesi
  if (webBrowserLoading) {
    desktopNeedsRedraw = true;
  } else if (urlInputActive) {
    static unsigned long lastUrlCaretBlink = 0;
    if (currentTime - lastUrlCaretBlink >= 450) {
      lastUrlCaretBlink = currentTime;
      desktopNeedsRedraw = true;
    }
  }

  // 2. Sistemi çiz (Double Buffering için merkezi kontrol)
  if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    if (vgaInitialized) {
      videodisplay.setFont(NULL);
      videodisplay.setTextSize(1);
    }
    // Eğer script çalışıyorsa VGA tamponu tamamen scripte aittir! Masaüstü UI çizilmez.
    if (runningScript || bmpPreviewActive) {
        esp_task_wdt_reset();
        if (isEyuMirrorActive()) eyuMirrorSendFrame();
        xSemaphoreGiveRecursive(systemMutex);
        vTaskDelay(pdMS_TO_TICKS(10));
        return;
    } else if (inputDriverWaitingForFlash) {
        drawInputDriverWaitingScreen();
        videodisplay.show();
    } else if (showBootMenu) {
        renderBootMenu();
    } else if (inMenu) {
        renderMenu();
    } else if (showEyuditor) {
        drawEyuditor();
        drawCursor();
        eyuditorNeedsRedraw = false;
        videodisplay.show();
    } else if (showFileManager) {
        drawFileManager();
        drawCursor();
        videodisplay.show();
    } else if (showEsdos) {
        drawEsdos();
        drawCursor();
        videodisplay.show();
    } else if (showVirtualKeyboard) {
        renderDesktop();
        if (windowCount > 0) renderApplication();
        drawVirtualKeyboard();
        drawCursor();
        videodisplay.show();
    } else if (showDoom) {
        if (((heldKeys[0xE1] || heldKeys[0xE5]) && heldKeys[0x2A]) || (gamepadButtons[0][12] && gamepadButtons[0][13])) {
            extern void closeDoom();
            closeDoom();
        }
        static uint32_t lastVgaFPSPrint = 0;
        static int vgaFrameCount = 0;
        if (doomLoadingActive) {
            drawDoomLoadingScreen();
        } else if (doomFrameReady && doomFrameBuffer) {
            int b = videodisplay.base.backBuffer;
            if (videodisplay.base.dmaBuffer) {
                for (int y = 0; y < 300; y++) {
                    uint8_t* lineDest = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
                    if (lineDest) {
                        simd_memcpy_128(lineDest, doomFrameBuffer + y * 400, 400);
                    }
                }
                videodisplay.base.dmaBuffer->flush(b);
                videodisplay.show();
            }
            vgaFrameCount++;
            doomFrameReady = false;
        }
        
        if (millis() - lastVgaFPSPrint > 1000) {
            float fps = vgaFrameCount * 1000.0f / (millis() - lastVgaFPSPrint);
            char fpsBuf[64];
            snprintf(fpsBuf, sizeof(fpsBuf), "[DOOM-DEBUG] VGA Copy Loop FPS: %.2f", fps);
            logToFile(String(fpsBuf));
            vgaFrameCount = 0;
            lastVgaFPSPrint = millis();
        }
        renderDoomFrame();
    } else if (showRetro) {
        if (heldKeys[0x29] || (gamepadButtons[0][12] && gamepadButtons[0][13])) {
            closeRetro();
        } else {
            retroEngine.handleInput();
            retroEngine.update();
            retroEngine.render();
        }
    } else {
        renderDesktop();
        if (windowCount > 0) {
          renderApplication();
        }
        drawCursor();
        videodisplay.show();
    }
    
    // EyuMirror Canlı Kare Aktarımı (Tüm pencereler ve uygulamalar için merkezi)
    if (isEyuMirrorActive()) eyuMirrorSendFrame();

    xSemaphoreGiveRecursive(systemMutex);
  } else {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  vTaskDelay(pdMS_TO_TICKS(1));
}




void retrySDCard() {
  if (initSDCardAutoFreq()) {
    usbPresent = false;
    logToFile("SD Retry OK");
  } else {
    logToFile("SD Retry Failed, checking USB...");
    if (CH375FS.begin(CH375_RX, CH375_TX) && CH375FS.mount()) {
      usbPresent = true;
      logToFile("USB Mount Retry OK");
    } else {
      usbPresent = false;
      logToFile("USB Mount Retry Failed!");
    }
  }
}
