#include "Globals.h"

// ============================================================
// === MODERN DESKTOP — EyudiOS S3 Edition (400x300) ===
// ============================================================

// ---- Renk Paleti (Yeşil Tema) ----
#define D_BG        videodisplay.RGB(4,   12,  4)    // Koyu yeşilimsi siyah zemin
#define D_PANEL     videodisplay.RGB(8,   24,  10)   // Status bar zemini
#define D_ACCENT    videodisplay.RGB(0,   220, 80)   // Parlak yeşil vurgu
#define D_ACCENT2   videodisplay.RGB(0,   140, 50)   // Koyu yeşil
#define D_SEL_RING  videodisplay.RGB(80,  255, 120)  // Seçim halkası (açık yeşil)
#define D_HOV       videodisplay.RGB(15,  40,  18)   // Hover zemini
#define D_WHITE     videodisplay.RGB(220, 240, 220)  // Yeşilimsi beyaz metin
#define D_GREY      videodisplay.RGB(80,  110, 85)   // Soluk yeşil metin
#define D_SHADOW    videodisplay.RGB(2,   6,   2)    // Gölge

// ---- İkon renkleri (her uygulama için benzersiz) ----
static uint16_t iconColors[] = {
  /* 0 System  */ EYU_RGB565(40,  180, 80),
  /* 1 Eyudio  */ EYU_RGB565(0,   240, 200),
  /* 2 Tasks   */ EYU_RGB565(255, 140, 0),
  /* 3 Setup   */ EYU_RGB565(200, 180, 40),
  /* 4 Files   */ EYU_RGB565(40,  160, 200),
  /* 5 WiFi    */ EYU_RGB565(60,  200, 255),
  /* 6 Info    */ EYU_RGB565(160, 220, 80),
  /* 7 Term    */ EYU_RGB565(0,   220, 100),
  /* 8 Code    */ EYU_RGB565(0,   255, 140),
  /* 9 Blue    */ EYU_RGB565(80,  140, 255),
  /* 10 Logs   */ EYU_RGB565(220, 80,  80),
  /* 11 Browser*/ EYU_RGB565(255, 160, 40),
  /* 12 FTP    */ EYU_RGB565(120, 80,  255),
  /* 13 Disp   */ EYU_RGB565(255, 100, 150),
  /* 14 Serv   */ EYU_RGB565(255, 150, 40),
  /* 15 Doom   */ EYU_RGB565(255, 0,   0),
  /* 16 Retro  */ EYU_RGB565(140, 80,  220),
  /* 17 Market */ EYU_RGB565(255, 0,   255),
  /* 18 Mirror */ EYU_RGB565(0,   200, 255),
};
static const int numIconColors = sizeof(iconColors) / sizeof(iconColors[0]);

// ---- İkon Sembolleri (2 karakter, büyük harf) ----
static const char* iconSymbols[] = {
  "SY", "EY", "TS", "CF",
  "FL", "NW", "IN", ">>",
  "<>", "BT", "LG", "WW",
  "FT", "DP", "SR", "DM",
  "GB", "MK", "MR"
};
static const int numIconSymbols = sizeof(iconSymbols) / sizeof(iconSymbols[0]);

static uint16_t getDesktopItemColor(int i) {
  int id = desktopItems[i].appId;
  if (id >= 0 && id < numIconColors) return iconColors[id];
  return D_ACCENT;
}

static String getDesktopItemSymbol(int i) {
  int id = desktopItems[i].appId;
  if (id >= 0 && id < numIconSymbols) return String(iconSymbols[id]);
  String nm = desktopItems[i].name;
  String sym = (nm.length() >= 2) ? nm.substring(0, 2) : (nm + " ");
  sym.toUpperCase();
  return sym;
}




struct IconBoundsCache {
  int16_t bx, by;
  uint16_t bw, bh;
  int16_t lx, ly;
  uint16_t lw, lh;
  bool valid;
};
static IconBoundsCache iconMetricsCache[36];

int desktopPage = 0;

static int getGridCols() {
  if (desktopGridMode == 1) {
    if (SCREEN_WIDTH <= 360) return 3;
    if (SCREEN_WIDTH <= 480) return 4;
    return max(4, min(10, (SCREEN_WIDTH - 24) / 94));
  } else {
    if (SCREEN_WIDTH <= 360) return 4;
    if (SCREEN_WIDTH <= 480) return 5;
    return max(5, min(14, (SCREEN_WIDTH - 20) / ICON_CELL));
  }
}

static int getGridRows() {
  if (desktopGridMode == 1) {
    if (SCREEN_HEIGHT <= 260) return 3;
    if (SCREEN_HEIGHT <= 360) return 4;
    return max(3, min(8, (SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 20) / 66));
  } else {
    if (SCREEN_HEIGHT <= 260) return 3;
    if (SCREEN_HEIGHT <= 360) return 4;
    return max(4, min(10, (SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 24) / (ICON_CELL + 14)));
  }
}

int getItemsPerPage() {
  if (desktopGridMode == 1 || desktopGridMode == 0) {
    return getGridCols() * getGridRows();
  }
  return desktopItemCount;
}

int getTotalDesktopPages() {
  int ipp = getItemsPerPage();
  return (desktopItemCount + ipp - 1) / ipp;
}

// ============================================================
// Yardımcı: İkon hücresi orta noktası hesapla (grid moduna göre)
// ============================================================
static void getIconXY(int i, int &ix, int &iy) {
  if (desktopGridMode == 1) {
    int cols = getGridCols();
    int rows = getGridRows();
    int ipp = cols * rows;
    int page = i / ipp;
    if (page != desktopPage) {
      ix = -999; iy = -999;
      return;
    }
    int rel = i % ipp;
    int col = rel % cols;
    int row = rel / cols;
    int totalGridW = cols * 92;
    int startX = max(10, (SCREEN_WIDTH - totalGridW) / 2);
    ix = startX + col * 92;
    iy = STATUS_BAR_HEIGHT + 6 + row * 66;
  } else if (desktopGridMode == 2 || desktopGridMode == 3) {
    // Minimal list mode / Vertical List: single column, top to bottom
    ix = 4;
    iy = STATUS_BAR_HEIGHT + 4 + i * 18;
  } else {
    // Normal grid
    int cols = getGridCols();
    int rows = getGridRows();
    int ipp = cols * rows;
    int page = i / ipp;
    if (page != desktopPage) {
      ix = -999; iy = -999;
      return;
    }
    int rel = i % ipp;
    int col = rel % cols;
    int row = rel / cols;
    int totalGridW = cols * ICON_CELL;
    int startX = max(10, (SCREEN_WIDTH - totalGridW) / 2);
    ix = startX + col * ICON_CELL;
    iy = STATUS_BAR_HEIGHT + 10 + row * (ICON_CELL + 14);
  }
}


// ============================================================
// Yardımcı: Tek İkon Çiz
// ============================================================
static void drawIcon(int i, bool selected, bool hovered) {
  int ix, iy;
  getIconXY(i, ix, iy);
  if (ix < -50 || iy < -50) return;

  uint16_t baseColor = getDesktopItemColor(i);

  // --- Gölge ---
  videodisplay.fillRoundRect(ix + 3, iy + 3, ICON_SIZE, ICON_SIZE, 8, D_SHADOW);

  // --- Ana ikon kutusu ---
  if (selected) {
    // Seçili: parlak dolgu + kalın halka
    videodisplay.fillRoundRect(ix, iy, ICON_SIZE, ICON_SIZE, 8, baseColor);
    // Dış parlak halka
    videodisplay.drawRoundRect(ix - 2, iy - 2, ICON_SIZE + 4, ICON_SIZE + 4, 10, D_SEL_RING);
    videodisplay.drawRoundRect(ix - 3, iy - 3, ICON_SIZE + 6, ICON_SIZE + 6, 11, D_ACCENT2);
  } else if (hovered) {
    // Hover: yarı saydam kutu
    videodisplay.fillRoundRect(ix, iy, ICON_SIZE, ICON_SIZE, 8, D_HOV);
    videodisplay.drawRoundRect(ix, iy, ICON_SIZE, ICON_SIZE, 8, baseColor);
  } else {
    // Normal: koyu dolgu + renkli çerçeve
    videodisplay.fillRoundRect(ix, iy, ICON_SIZE, ICON_SIZE, 8, D_BG);
    videodisplay.drawRoundRect(ix, iy, ICON_SIZE, ICON_SIZE, 8, baseColor);
    // Sol üst köşeye küçük renk şeridi (derinlik efekti)
    videodisplay.fillRoundRect(ix + 2, iy + 2, ICON_SIZE - 4, 6, 3, baseColor);
  }

  // --- Sembol ---
  String symStr = getDesktopItemSymbol(i);

  videodisplay.setFont(NULL);
  videodisplay.setTextSize(2);
  uint16_t symColor = selected ? D_BG : (hovered ? baseColor : D_WHITE);
  videodisplay.setTextColor(symColor);

  if (i < 36 && !iconMetricsCache[i].valid) {
    videodisplay.setFont(NULL);
    videodisplay.setTextSize(2);
    videodisplay.getTextBounds(symStr.c_str(), 0, 0, &iconMetricsCache[i].bx, &iconMetricsCache[i].by, &iconMetricsCache[i].bw, &iconMetricsCache[i].bh);
    videodisplay.setTextSize(1);
    videodisplay.getTextBounds(desktopItems[i].name.c_str(), 0, 0, &iconMetricsCache[i].lx, &iconMetricsCache[i].ly, &iconMetricsCache[i].lw, &iconMetricsCache[i].lh);
    iconMetricsCache[i].valid = true;
  }

  int16_t bx = (i < 36) ? iconMetricsCache[i].bx : 0;
  int16_t by = (i < 36) ? iconMetricsCache[i].by : 0;
  uint16_t bw = (i < 36) ? iconMetricsCache[i].bw : 24;
  uint16_t bh = (i < 36) ? iconMetricsCache[i].bh : 14;

  videodisplay.setFont(NULL);
  videodisplay.setTextSize(2);
  int symX = ix + (ICON_SIZE - bw) / 2 - bx;
  int symY = iy + (ICON_SIZE - bh) / 2 - by + 2;
  videodisplay.setCursor(symX, symY);
  videodisplay.print(symStr.c_str());

  // --- Etiket (Hover & Seçim durumunda tam isim rozeti, dot kesmesi yok) ---
  videodisplay.setFont(NULL);
  videodisplay.setTextSize(1);
  String name = desktopItems[i].name;
  int16_t lx = (i < 36) ? iconMetricsCache[i].lx : 0;
  int16_t ly = (i < 36) ? iconMetricsCache[i].ly : 0;
  uint16_t lw = (i < 36) ? iconMetricsCache[i].lw : (name.length() * 6);
  uint16_t lh = (i < 36) ? iconMetricsCache[i].lh : 8;

  int labelX = ix + (ICON_SIZE - lw) / 2 - lx;
  int labelY = iy + ICON_SIZE + 4 - ly;

  if (selected) {
    videodisplay.fillRoundRect(labelX - 3, labelY + ly - 2, lw + 6, lh + 4, 3, D_PANEL);
    videodisplay.drawRoundRect(labelX - 3, labelY + ly - 2, lw + 6, lh + 4, 3, D_SEL_RING);
    videodisplay.setTextColor(D_WHITE);
  } else if (hovered) {
    videodisplay.fillRoundRect(labelX - 3, labelY + ly - 2, lw + 6, lh + 4, 3, D_PANEL);
    videodisplay.drawRoundRect(labelX - 3, labelY + ly - 2, lw + 6, lh + 4, 3, baseColor);
    videodisplay.setTextColor(D_ACCENT);
  } else {
    videodisplay.setTextColor(D_GREY);
  }
  videodisplay.setCursor(labelX, labelY);
  videodisplay.print(name.c_str());
}

// ============================================================
// Status Bar  (400px genişlik, 20px yükseklik)
// Sol:  [EyudiOS S3]          boşluk 8px
// Orta: boş (yer ayrılmış)
// Sağ:  [uptime] [WiFi/NoWF] [BT/--]   her biri sabit genişlik
// ============================================================
static void drawStatusBar() {
  videodisplay.setFont(NULL);
  videodisplay.setTextSize(1);

  // Zemin
  videodisplay.fillRect(0, 0, SCREEN_WIDTH, STATUS_BAR_HEIGHT, D_PANEL);
  // Alt çizgi — line() kullanıyoruz (drawFastHLine VGA wrapper'da yok)
  videodisplay.line(0, STATUS_BAR_HEIGHT - 1, SCREEN_WIDTH - 1, STATUS_BAR_HEIGHT - 1, D_ACCENT2);

  // === SOL: Logo ===
  // "EyudiOS" = 7karakter × 6px = 42px
  videodisplay.setTextColor(D_ACCENT);
  videodisplay.setCursor(6, 6);
  videodisplay.print("EyudiOS");
  // " S3" (ayraç)
  videodisplay.setTextColor(D_GREY);
  videodisplay.setCursor(50, 6);
  videodisplay.print("S3");
  // Dikey ayraç çizgisi
  videodisplay.line(68, 3, 68, STATUS_BAR_HEIGHT - 3, D_ACCENT2);

  // === SAĞ: Durum elemanları (sabit piksel pozisyon) ====
  // Her eleman için sağdan sola: BT | WiFi | Uptime
  // BT: 2 veya 2 karakter = ~12px, sağdan 6px pay
  int x = SCREEN_WIDTH - 7;

  // BLE göstergesi ("MS", "BT" veya "--"), 12px genişlik
  videodisplay.setTextColor((ble_connected || mouse_connected) ? videodisplay.RGB(80,200,255) : D_GREY);
  x -= 12;
  videodisplay.setCursor(x, 6);
  videodisplay.print((ble_connected || mouse_connected) ? (mouse_connected ? "MS" : "BT") : "--");


  // Ayraç
  x -= 7;
  videodisplay.setTextColor(D_ACCENT2);
  videodisplay.setCursor(x, 6);
  videodisplay.print("|");

  // WiFi göstergesi ("Wi-Fi" veya "NoWF"), ~30px genişlik
  x -= 30;
  videodisplay.setTextColor(wifiConnected ? D_ACCENT : D_GREY);
  videodisplay.setCursor(x, 6);
  videodisplay.print(wifiConnected ? "Wi-Fi" : " NoWF");

  // Ayraç
  x -= 7;
  videodisplay.setTextColor(D_ACCENT2);
  videodisplay.setCursor(x, 6);
  videodisplay.print("|");

  // Uptime: max "9999s" = 5 karakter = 30px
  char uptimeBuf[8];
  uint32_t s = millis() / 1000;
  snprintf(uptimeBuf, sizeof(uptimeBuf), "%4us", s < 9999u ? s : 9999u);
  x -= 30;
  videodisplay.setTextColor(D_ACCENT2);
  videodisplay.setCursor(x, 6);
  videodisplay.print(uptimeBuf);
}

// ============================================================
// External Plugin Application Hooks (Weak symbols for clean extension)
// ============================================================
__attribute__((weak)) void registerExternalApps() {}
__attribute__((weak)) bool launchExternalApp(const String &appName) { (void)appName; return false; }
__attribute__((weak)) bool renderExternalApp(Window &win) { (void)win; return false; }
__attribute__((weak)) void onExternalAppClose(const char *appName) { (void)appName; }
__attribute__((weak)) bool handleExternalAppEscape(const String &appName) { (void)appName; return false; }
__attribute__((weak)) bool handleExternalAppInputKey(const String &appName, ParsedKey pk) { (void)appName; (void)pk; return false; }
__attribute__((weak)) bool externalAppNeedsRedrawOnMouseMove() { return false; }
__attribute__((weak)) bool isExternalAppBlockingBluetooth() { return false; }
__attribute__((weak)) void startExternalAppServices() {}

// ============================================================
// Market / SD Script Registration Helpers
// ============================================================
void addDesktopScript(const String &appName, const String &filePath) {
  for (int i = 0; i < desktopItemCount; i++) {
    if (desktopItems[i].name.equalsIgnoreCase(appName)) return;
  }
  if (desktopItemCount < 36) {
    desktopItems[desktopItemCount].name = appName;
    desktopItems[desktopItemCount].icon = "[EYU]";
    desktopItems[desktopItemCount].isApp = false;
    desktopItems[desktopItemCount].appId = 100 + desktopItemCount;
    desktopItemCount++;
    desktopNeedsRedraw = true;
  }
}

void refreshDesktopScripts() {
  if (!sdCardPresent) return;
  bool gotSd = (sdMutex && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(1000)) == pdTRUE);
  File root = SD.open("/");
  if (!root) {
    if (gotSd) xSemaphoreGive(sdMutex);
    return;
  }
  while (true) {
    File f = root.openNextFile();
    if (!f) break;
    String fn = String(f.name());
    if (!f.isDirectory() && (fn.endsWith(".eyu") || fn.endsWith(".EYU"))) {
      if (!fn.startsWith("startup") && !fn.startsWith("autorun")) {
        String cleanName = fn;
        if (cleanName.startsWith("/")) cleanName = cleanName.substring(1);
        cleanName = cleanName.substring(0, cleanName.length() - 4);
        if (cleanName.length() > 0 && cleanName[0] >= 'a' && cleanName[0] <= 'z') {
          cleanName[0] = cleanName[0] - 32;
        }
        addDesktopScript(cleanName, "/" + fn);
      }
    }
    f.close();
    if (desktopItemCount >= 34) break;
  }
  root.close();
  if (gotSd) xSemaphoreGive(sdMutex);
}

// ============================================================
// initializeDesktop
// ============================================================
void initializeDesktop() {
  DesktopItem items[] = {
    { "System",   "[SYS]", true, 0 },
    { "Tasks",    "[TSK]", true, 2 },
    { "Settings", "[CFG]", true, 3 },
    { "Files",    "[DIR]", true, 4 },
    { "WiFi",     "[NET]", true, 5 },
    { "Info",     "[INF]", true, 6 },
    { "Term",     "[CMD]", true, 7 },
    { "Code",     "[IDE]", true, 8 },
    { "Blue",     "[BT]",  true, 9 },
    { "Logs",     "[LOG]", true, 10 },
    { "Browser",  "[WEB]", true, 11 },
    { "FTP",      "[FTP]", true, 12 },
    { "Display",  "[DSP]", true, 13 },
    { "Services", "[SRV]", true, 14 },
    { "Doom",     "[DM]",  true, 15 },
    { "Retro",    "[GB]",  true, 16 },
    { "Market",   "[MK]",  true, 17 },
    { "Mirror",   "[MR]",  true, 18 },
  };
  int totalItems = sizeof(items) / sizeof(items[0]);
  desktopItemCount = min(totalItems, 36);
  for (int i = 0; i < desktopItemCount; i++) {
    desktopItems[i] = items[i];
  }
  for (int c = 0; c < 36; c++) iconMetricsCache[c].valid = false;
  registerExternalApps();
  refreshDesktopScripts();
}



void renderDesktop() {
  if (showBootMenu) return;

  // Akıllı temizleme: Desktop redraw istendiğinde (app çıkışları dahil) 
  // live wallpaper sistemini 1 kez tam temizliğe zorla.
  if (desktopNeedsRedraw && wallpaperMode != 0) {
    extern void resetWallpaperClear();
    resetWallpaperClear();
  }

  // Hangi ikona hover yapıldığını hesapla
  int newHover = -1;
  for (int i = 0; i < desktopItemCount; i++) {
    int ix, iy;
    getIconXY(i, ix, iy);
    if (ix < -50 || iy < -50) continue;
    int w = (desktopGridMode == 1) ? 88 : ICON_SIZE;
    int h = (desktopGridMode == 1) ? 58 : ICON_SIZE;
    if (mouseX >= ix - 2 && mouseX <= ix + w + 2 &&
        mouseY >= iy - 2 && mouseY <= iy + h + 12) {
      newHover = i;
      break;
    }
  }

  // Double buffering'de flicker'ı önlemek için her frame çizim yapılmalı
  hoveredItemIndex = newHover;

  // Arka planı ve status bar'ı çiz
  if (wallpaperMode == 0) {
    videodisplay.fillScreen(D_BG);
  } else {
    extern void renderWallpaper();
    extern void resetWallpaperClear(); // New helper
    renderWallpaper();
  }

  drawStatusBar();

  // İkonlar / Layout modu
  videodisplay.setFont(NULL);
  if (desktopGridMode == 2 || desktopGridMode == 3) {
    // ── Minimal / Vertical List Mode (Top-to-Bottom Sequential List) ──
    const int ROW_H = 18;
    const int MAX_VIS = max(1, (SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 12) / ROW_H);
    
    // Dynamic scroll window based on selectedDesktopIndex
    int firstVisible = 0;
    if (selectedDesktopIndex >= MAX_VIS) {
      firstVisible = selectedDesktopIndex - MAX_VIS + 1;
    }

    for (int visIdx = 0; visIdx < MAX_VIS && (firstVisible + visIdx) < desktopItemCount; visIdx++) {
      int i = firstVisible + visIdx;
      int iy = STATUS_BAR_HEIGHT + 4 + visIdx * ROW_H;
      int ix = 4;
      bool sel = (i == selectedDesktopIndex);
      uint16_t col = getDesktopItemColor(i);

      // Row background
      if (sel) {
        videodisplay.fillRect(0, iy - 2, SCREEN_WIDTH, ROW_H - 1, videodisplay.RGB(0, 60, 25));
        videodisplay.drawRect(0, iy - 2, SCREEN_WIDTH, ROW_H - 1, D_ACCENT);
        videodisplay.setTextColor(D_WHITE);
      } else if (i == hoveredItemIndex) {
        videodisplay.fillRect(0, iy - 2, SCREEN_WIDTH, ROW_H - 1, videodisplay.RGB(0, 25, 10));
        videodisplay.setTextColor(col);
      } else {
        videodisplay.setTextColor(D_GREY);
      }

      // Icon symbol / Tag box
      String symStr = getDesktopItemSymbol(i);
      videodisplay.fillRoundRect(ix + 2, iy - 1, 24, 14, 3, sel ? col : D_BG);
      videodisplay.drawRoundRect(ix + 2, iy - 1, 24, 14, 3, col);
      videodisplay.setTextSize(1);
      videodisplay.setTextColor(sel ? D_BG : col);
      videodisplay.setCursor(ix + 5, iy + 2);
      videodisplay.print(symStr.c_str());

      // Arrow indicator & App Name
      if (sel) {
        videodisplay.setCursor(ix + 32, iy + 2);
        videodisplay.setTextColor(D_ACCENT);
        videodisplay.print(">");
      }
      
      videodisplay.setCursor(ix + 44, iy + 2);
      videodisplay.setTextColor(sel ? D_WHITE : (i == hoveredItemIndex ? col : D_GREY));
      videodisplay.print(desktopItems[i].name.c_str());
    }
  } else {
    // ── Normal / Large Grid Mode ───────────────────────
    for (int i = 0; i < desktopItemCount; i++) {
      bool selected = (i == selectedDesktopIndex);
      bool hovered = (i == hoveredItemIndex);
      if (desktopGridMode == 1) {
        // Large grid: draw big tiles (88x58px cells, perfectly within 400x300)
        int ix, iy;
        getIconXY(i, ix, iy);
        if (ix < -50 || iy < STATUS_BAR_HEIGHT || iy > SCREEN_HEIGHT - 30) continue; // Viewport clipping
        uint16_t baseColor = getDesktopItemColor(i);
        bool sel = selected, hov = hovered;
        videodisplay.fillRoundRect(ix, iy, 88, 58, 6, sel ? baseColor : (hov ? D_HOV : D_BG));
        videodisplay.drawRoundRect(ix, iy, 88, 58, 6, sel ? D_SEL_RING : (hov ? baseColor : D_ACCENT2));
        if (sel) videodisplay.drawRoundRect(ix - 1, iy - 1, 90, 60, 7, D_ACCENT);
        
        // Symbol (large)
        String symStr = getDesktopItemSymbol(i);
        videodisplay.setFont(NULL);
        videodisplay.setTextSize(2);
        videodisplay.setTextColor(sel ? D_BG : (hov ? baseColor : D_WHITE));
        int16_t sbx, sby; uint16_t sbw, sbh;
        videodisplay.getTextBounds(symStr.c_str(), 0, 0, &sbx, &sby, &sbw, &sbh);
        videodisplay.setCursor(ix + (88 - sbw) / 2 - sbx, iy + 16 - sby);
        videodisplay.print(symStr.c_str());
        
        // Label (full name, cleanly centered)
        videodisplay.setFont(NULL);
        videodisplay.setTextSize(1);
        String nm = desktopItems[i].name;
        int16_t lbx, lby; uint16_t lbw, lbh;
        videodisplay.getTextBounds(nm.c_str(), 0, 0, &lbx, &lby, &lbw, &lbh);
        videodisplay.setTextColor(sel ? D_BG : (hov ? D_WHITE : D_GREY));
        videodisplay.setCursor(ix + (88 - lbw) / 2 - lbx, iy + 42 - lby);
        videodisplay.print(nm.c_str());
      } else {
        drawIcon(i, selected, hovered);
      }
    }

    // ── Grid Sayfalama Okları (Left < / Right >) ──
    int totalPages = getTotalDesktopPages();
    if (totalPages > 1) {
      int lbW = 16, lbH = 48;
      int lbX = 2, lbY = (SCREEN_HEIGHT - lbH) / 2;
      int rbX = SCREEN_WIDTH - lbW - 2, rbY = lbY, rbW = lbW, rbH = lbH;
      bool leftHov = (mouseX >= lbX && mouseX <= lbX + lbW && mouseY >= lbY && mouseY <= lbY + lbH);
      bool rightHov = (mouseX >= rbX && mouseX <= rbX + rbW && mouseY >= rbY && mouseY <= rbY + rbH);
      bool leftActive = (desktopPage > 0);
      bool rightActive = (desktopPage < totalPages - 1);

      // Sol Ok Butonu (<)
      if (leftActive) {
        videodisplay.fillRoundRect(lbX, lbY, lbW, lbH, 4, leftHov ? D_HOV : D_BG);
        videodisplay.drawRoundRect(lbX, lbY, lbW, lbH, 4, leftHov ? D_SEL_RING : D_ACCENT);
        videodisplay.setTextColor(leftHov ? D_SEL_RING : D_WHITE);
      } else {
        videodisplay.fillRoundRect(lbX, lbY, lbW, lbH, 4, D_BG);
        videodisplay.drawRoundRect(lbX, lbY, lbW, lbH, 4, D_SHADOW);
        videodisplay.setTextColor(D_GREY);
      }
      videodisplay.setFont(NULL);
      videodisplay.setTextSize(2);
      videodisplay.setCursor(lbX + 2, lbY + 16);
      videodisplay.print("<");

      // Sağ Ok Butonu (>)
      if (rightActive) {
        videodisplay.fillRoundRect(rbX, rbY, rbW, rbH, 4, rightHov ? D_HOV : D_BG);
        videodisplay.drawRoundRect(rbX, rbY, rbW, rbH, 4, rightHov ? D_SEL_RING : D_ACCENT);
        videodisplay.setTextColor(rightHov ? D_SEL_RING : D_WHITE);
      } else {
        videodisplay.fillRoundRect(rbX, rbY, rbW, rbH, 4, D_BG);
        videodisplay.drawRoundRect(rbX, rbY, rbW, rbH, 4, D_SHADOW);
        videodisplay.setTextColor(D_GREY);
      }
      videodisplay.setFont(NULL);
      videodisplay.setTextSize(2);
      videodisplay.setCursor(rbX + 3, rbY + 16);
      videodisplay.print(">");

      // Sayfa Göstergesi (Alt orta, örn: "1 / 2")
      char pageBuf[16];
      snprintf(pageBuf, sizeof(pageBuf), "%d / %d", desktopPage + 1, totalPages);
      videodisplay.setFont(NULL);
      videodisplay.setTextSize(1);
      videodisplay.setTextColor(D_ACCENT2);
      videodisplay.setCursor((SCREEN_WIDTH - strlen(pageBuf) * 6) / 2, SCREEN_HEIGHT - 10);
      videodisplay.print(pageBuf);
    }
  }

  if (showSplash) drawSplashScreen();
  
  desktopNeedsRedraw = false;
}


// ============================================================
// handleDesktopInput
// ============================================================
void handleDesktopInput(ParsedKey key) {
  if (desktopGridMode == 2 || desktopGridMode == 3) {
    // ── Liste Modlarında (Grid Mode 2 & 3): Yukarı/Aşağı & Sol/Sağ Sıralı İlerleme ──
    if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0) ||
        key.normalizedKey == "LEFT" || (key.isArrow && key.arrowDirection == 2)) {
      if (selectedDesktopIndex > 0) {
        selectedDesktopIndex--;
        desktopNeedsRedraw = true;
      }
    }
    else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1) ||
             key.normalizedKey == "RIGHT" || (key.isArrow && key.arrowDirection == 3)) {
      if (selectedDesktopIndex < desktopItemCount - 1) {
        selectedDesktopIndex++;
        desktopNeedsRedraw = true;
      }
    }
  } else {
    // ── Normal / Large Grid Modlarında Matris İlerleme ──
    int cols = getGridCols();
    int ipp = getItemsPerPage();
    if (key.normalizedKey == "LEFT" || (key.isArrow && key.arrowDirection == 2)) {
      if (selectedDesktopIndex > 0) {
        selectedDesktopIndex--;
        desktopPage = selectedDesktopIndex / ipp;
        desktopNeedsRedraw = true;
      } else if (desktopPage > 0) {
        desktopPage--;
        selectedDesktopIndex = min(desktopItemCount - 1, (desktopPage + 1) * ipp - 1);
        desktopNeedsRedraw = true;
      }
    }
    else if (key.normalizedKey == "RIGHT" || (key.isArrow && key.arrowDirection == 3)) {
      if (selectedDesktopIndex < desktopItemCount - 1) {
        selectedDesktopIndex++;
        desktopPage = selectedDesktopIndex / ipp;
        desktopNeedsRedraw = true;
      }
    }
    else if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0)) {
      if (selectedDesktopIndex >= cols) {
        selectedDesktopIndex -= cols;
        desktopPage = selectedDesktopIndex / ipp;
        desktopNeedsRedraw = true;
      } else if (desktopPage > 0) {
        desktopPage--;
        int rel = selectedDesktopIndex % ipp;
        selectedDesktopIndex = max(0, (desktopPage * ipp) + min(rel, ipp - 1));
        desktopNeedsRedraw = true;
      }
    }
    else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1)) {
      if (selectedDesktopIndex + cols < desktopItemCount) {
        selectedDesktopIndex += cols;
        desktopPage = selectedDesktopIndex / ipp;
        desktopNeedsRedraw = true;
      }
    }
  }

  // TAB tuşu ile sayfalar arası direkt geçiş (1. tab <-> 2. tab)
  if (key.normalizedKey == "\t" || key.normalizedKey == "TAB") {
    int totalPages = getTotalDesktopPages();
    if (totalPages > 1) {
      desktopPage = (desktopPage + 1) % totalPages;
      selectedDesktopIndex = desktopPage * getItemsPerPage();
      desktopNeedsRedraw = true;
      return;
    }
  }

  if (key.isEnter) {
    openApplication(desktopItems[selectedDesktopIndex].name);
    desktopNeedsRedraw = true;
  }

  if (key.isEscape) {
    if (showVirtualKeyboard && !vkbActive) closeVirtualKeyboard();
    else if (focusedWindowIndex != -1) closeWindow(focusedWindowIndex);
    desktopNeedsRedraw = true;
  }

  if (leftButton && !prevLeftButton) {
    if (showVirtualKeyboard && !vkbActive) handleVirtualKeyboardClick();

    // ── Sayfalama Ok Butonları Tıklama Kontrolü (< ve >) ──
    int totalPages = getTotalDesktopPages();
    if ((desktopGridMode == 0 || desktopGridMode == 1) && totalPages > 1) {
      int lbW = 16, lbH = 48;
      int lbX = 2, lbY = (SCREEN_HEIGHT - lbH) / 2;
      int rbX = SCREEN_WIDTH - lbW - 2, rbY = lbY, rbW = lbW, rbH = lbH;
      if (mouseX >= 0 && mouseX <= lbX + lbW + 4 && mouseY >= lbY - 8 && mouseY <= lbY + lbH + 8) {
        if (desktopPage > 0) {
          desktopPage--;
          selectedDesktopIndex = desktopPage * getItemsPerPage();
          desktopNeedsRedraw = true;
          return;
        }
      }
      if (mouseX >= rbX - 4 && mouseX <= SCREEN_WIDTH && mouseY >= rbY - 8 && mouseY <= rbY + rbH + 8) {
        if (desktopPage < totalPages - 1) {
          desktopPage++;
          selectedDesktopIndex = desktopPage * getItemsPerPage();
          desktopNeedsRedraw = true;
          return;
        }
      }
    }

    // ── Masaüstü İkonları Tıklama Kontrolü ──
    for (int i = 0; i < desktopItemCount; i++) {
      int ix, iy;
      getIconXY(i, ix, iy);
      if (ix < -50 || iy < -50) continue;
      int w = (desktopGridMode == 1) ? 88 : ICON_SIZE;
      int h = (desktopGridMode == 1) ? 58 : ICON_SIZE;
      if (mouseX >= ix - 4 && mouseX <= ix + w + 4 &&
          mouseY >= iy - 4 && mouseY <= iy + h + 14) {
        selectedDesktopIndex = i;
        openApplication(desktopItems[i].name);
        desktopNeedsRedraw = true;
        return;
      }
    }
  }

  // Note: window dragging and focus are handled in processUSBInput (InputManager.cpp)
}

// ============================================================
// openApplication
// ============================================================
void openApplication(String appName) {
  if (appName == "Blue") {
    enterMenu("Bluetooth");
  } else if (appName == "Settings") {
    enterMenu("Settings");
  } else if (appName == "WiFi") {
    showEsdos = true;
    currentApp = "esdos";
    esdosCommand = "";
    esdosNeedsRedraw = true;
    staticBackgroundDrawn = false;
    executeEsdosCommand("wifi scan");
  } else if (appName == "Logs") {
    int ww = min(560, SCREEN_WIDTH - 20);
    int wh = min(400, SCREEN_HEIGHT - 35);
    createWindow("Logs", "System Logs", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "Term") {
    // EsDOS tam ekran
    showEsdos = true;
    currentApp = "esdos";
    esdosOutputCount = 0;
    addEsdosOutput(ESDOS_SHELL_BANNER);
    addEsdosOutput("Merhaba! EyuScript icin 'run <dosya.eyu>' yazin.");
    addEsdosOutput("Komutlar: ls, cd, run, open, httpget, help, exit");
    addEsdosOutput("---");
    esdosCommand = "";
    esdosNeedsRedraw = true;
    staticBackgroundDrawn = false;
  } else if (launchExternalApp(appName)) {
    // App launched by external plugin module
  } else if (appName == "Code") {
    // Eyuditor tam ekran — dosya seç (şimdilik yeni boş dosya)
    openEyuditor("/untitled.eyu");
  } else if (appName == "Files") {
    // Dosya yöneticisi tam ekran
    openFileManager();
  } else if (appName == "Info") {
    int ww = min(520, SCREEN_WIDTH - 20);
    int wh = min(360, SCREEN_HEIGHT - 35);
    createWindow("Info", "System Info", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "System") {
    int ww = min(600, SCREEN_WIDTH - 20);
    int wh = min(420, SCREEN_HEIGHT - 35);
    createWindow("System", "System Information", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "Mirror" || appName == "EyuMirror") {
    int ww = min(560, SCREEN_WIDTH - 20);
    int wh = min(400, SCREEN_HEIGHT - 35);
    createWindow("Mirror", "EyuMirror", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "Browser") {
    openWebBrowser();
  } else if (appName == "FTP") {
    int ww = min(400, SCREEN_WIDTH - 20);
    int wh = min(220, SCREEN_HEIGHT - 35);
    createWindow("FTP", "FTP Server", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "Display") {
    int ww = min(360, SCREEN_WIDTH - 20);
    int wh = min(240, SCREEN_HEIGHT - 35);
    createWindow("Display", "Display Settings", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "Tasks") {
    taskManagerTabGlobal = 0;  // Always start on FreeRTOS tab
    createWindow("Tasks", "Task Manager", 2, 20, SCREEN_WIDTH - 4, SCREEN_HEIGHT - 22);
  } else if (appName == "Market") {
    extern void scanMarketScripts() __attribute__((weak));
    if (scanMarketScripts) scanMarketScripts();
    int ww = min(540, SCREEN_WIDTH - 20);
    int wh = min(380, SCREEN_HEIGHT - 35);
    createWindow("Market", "EyuMarket", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "Services") {
    int ww = min(340, SCREEN_WIDTH - 20);
    int wh = min(200, SCREEN_HEIGHT - 35);
    createWindow("Services", "Services Management", (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  } else if (appName == "Doom") {
    createWindow("Doom", EYEDOOM_FULL_NAME, max(2, (SCREEN_WIDTH - 330) / 2), max(STATUS_BAR_HEIGHT + 2, (SCREEN_HEIGHT - 240) / 2), 330, 240);
    extern void openDoom(String wadPath);
    openDoom(""); // Start engine
  } else if (appName == "Retro") {
    extern void openRetro(String romPath);
    openRetro(""); // Start Retro Game Boy engine
  } else {
    // SD kart üzerindeki .eyu betiği mi kontrol et
    String sPath1 = "/" + appName + ".eyu";
    String sPath2 = "/" + appName;
    sPath2.toLowerCase();
    sPath2 += ".eyu";
    if (sdCardPresent && SD.exists(sPath1)) {
      extern void runEyuScript(String fullPath);
      runEyuScript(sPath1);
      return;
    } else if (sdCardPresent && SD.exists(sPath2)) {
      extern void runEyuScript(String fullPath);
      runEyuScript(sPath2);
      return;
    }
    // Diğer uygulamalar pencere olarak açılır
    int ww = min(360, SCREEN_WIDTH - 20);
    int wh = min(240, SCREEN_HEIGHT - 35);
    createWindow(appName, appName, (SCREEN_WIDTH - ww)/2, (SCREEN_HEIGHT - wh)/2, ww, wh);
  }
  
  // App açılırken wallpaper temizlik bayrağını resetle ki dönüşte temizlesin
  extern void resetWallpaperClear();
  resetWallpaperClear();
}


// ============================================================
// Window Manager
// ============================================================
void createWindow(String appName, String title, int x, int y, int w, int h) {
  if (windowCount >= MAX_WINDOWS) return;
  for (int i = 0; i < windowCount; i++) {
    if (strcmp(windows[i].appName, appName.c_str()) == 0) { focusWindow(i); return; }
  }

  // Ekran sınırlarına güvenle sığdır
  if (w > SCREEN_WIDTH - 4) w = max(100, SCREEN_WIDTH - 4);
  if (h > SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 4) h = max(80, SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 4);
  x = constrain(x, 0, max(0, SCREEN_WIDTH - w));
  y = constrain(y, STATUS_BAR_HEIGHT, max(STATUS_BAR_HEIGHT, SCREEN_HEIGHT - h));

  strncpy(windows[windowCount].appName, appName.c_str(), 31);
  windows[windowCount].appName[31] = '\0';
  strncpy(windows[windowCount].title, title.c_str(), 31);
  windows[windowCount].title[31] = '\0';
  windows[windowCount].x = x; windows[windowCount].y = y;
  windows[windowCount].w = w; windows[windowCount].h = h;
  windows[windowCount].prevX = x; windows[windowCount].prevY = y;
  windows[windowCount].prevW = w; windows[windowCount].prevH = h;
  windows[windowCount].dirtyRect = false;
  windows[windowCount].focused = true; windows[windowCount].minimized = false; windows[windowCount].needsRedraw = true;

  int newIdx = windowCount;
  windowCount++;
  focusWindow(newIdx);
  desktopNeedsRedraw = true;
}

void closeWindow(int index) {
  if (index < 0 || index >= windowCount) return;
  if (strcmp(windows[index].appName, "Browser") == 0) {
    closeWebBrowser();
  } else if (strcmp(windows[index].appName, "File Manager") == 0) {
    closeFileManager();
  }
  onExternalAppClose(windows[index].appName);
  for (int i = index; i < windowCount - 1; i++) windows[i] = windows[i+1];
  windowCount--;
  if (windowCount > 0) focusWindow(windowCount - 1);
  else focusedWindowIndex = -1;
  desktopNeedsRedraw = true;
}

void focusWindow(int index) {
  if (index < 0 || index >= windowCount) return;
  for (int i = 0; i < windowCount; i++) windows[i].focused = false;
  windows[index].focused = true;
  focusedWindowIndex = index;
  windows[index].needsRedraw = true;
  desktopNeedsRedraw = true;
}

void moveWindow(int index, int dx, int dy) {
  if (index < 0 || index >= windowCount) return;
  windows[index].x = constrain(windows[index].x + dx, 0, SCREEN_WIDTH - 20);
  windows[index].y = constrain(windows[index].y + dy, STATUS_BAR_HEIGHT, SCREEN_HEIGHT - 20);
  windows[index].needsRedraw = true;
  desktopNeedsRedraw = true;
}

void cycleFocus() {
  if (windowCount <= 1) return;
  focusWindow((focusedWindowIndex + 1) % windowCount);
}

int getWindowAt(int x, int y) {
  for (int i = windowCount - 1; i >= 0; i--) {
    if (x >= windows[i].x && x <= windows[i].x + windows[i].w &&
        y >= windows[i].y && y <= windows[i].y + windows[i].h) return i;
  }
  return -1;
}

void calculateDesktopIndices() {}
