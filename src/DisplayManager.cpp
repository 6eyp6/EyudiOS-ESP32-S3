#include "Globals.h"
#include "BootLogo.h"
#include <soc/lcd_cam_struct.h>
#include <esp_private/gdma.h>

// ============================================================
// === Xtensa LX7 SIMD 128-Bit Donanım Hızlandırma Rutinleri ===
// ============================================================

// 128-Bit (16-bayt) hizalı SIMD bellek kopyalama (Memcpy)
void simd_memcpy_128(void* dst, const void* src, size_t bytes) {
  uint8_t* d = (uint8_t*)dst;
  const uint8_t* s = (const uint8_t*)src;

  // 1. Hizalanmamış başlangıç baytlarını tek tek kopyala (16 bayt sınırına kadar)
  while (((uintptr_t)d & 15) != 0 && bytes > 0) {
    *d++ = *s++;
    bytes--;
  }

  // 2. Eğer her iki işaretçi de 16-bayt hizalıysa 128-bit SIMD patlaması yap!
  if (((uintptr_t)s & 15) == 0) {
    size_t blocks = bytes / 16;
    if (blocks > 0) {
      asm volatile(
        "1:\n"
        "ee.vld.128.ip q0, %1, 16\n"
        "ee.vst.128.ip q0, %0, 16\n"
        "addi %2, %2, -1\n"
        "bnez %2, 1b\n"
        : "+r"(d), "+r"(s), "+r"(blocks)
        :
        : "memory"
      );
      bytes &= 15;
    }
  }

  // 3. Kalan kuyruk baytlarını kopyala
  while (bytes > 0) {
    *d++ = *s++;
    bytes--;
  }
}

// 128-Bit (16-bayt) hizalı SIMD blok doldurma (Memset)
void simd_memset_128(void* dst, uint8_t val, size_t bytes) {
  uint8_t* d = (uint8_t*)dst;

  // 1. Hizalanmamış başlangıç baytlarını doldur
  while (((uintptr_t)d & 15) != 0 && bytes > 0) {
    *d++ = val;
    bytes--;
  }

  // 2. 128-Bit SIMD Blok Dolgusu
  size_t blocks = bytes / 16;
  if (blocks > 0) {
    uint32_t val32 = ((uint32_t)val << 24) | ((uint32_t)val << 16) | ((uint32_t)val << 8) | val;
    uint32_t block_init[4] = { val32, val32, val32, val32 };
    uint32_t* init_ptr = block_init;

    asm volatile(
      "ee.vld.128.ip q0, %2, 16\n"
      "1:\n"
      "ee.vst.128.ip q0, %0, 16\n"
      "addi %1, %1, -1\n"
      "bnez %1, 1b\n"
      : "+r"(d), "+r"(blocks)
      : "r"(init_ptr)
      : "memory"
    );
    bytes &= 15;
  }

  // 3. Kalan kuyruk baytlarını doldur
  while (bytes > 0) {
    *d++ = val;
    bytes--;
  }
}

// 8-Bit VGA (R3G3B2) için donanımsal %50 Alpha Blending (Gerçek Saydam Gölge)
void blendRectShadow50(int16_t x, int16_t y, int16_t w, int16_t h) {
  if (x >= SCREEN_WIDTH || y >= SCREEN_HEIGHT || w <= 0 || h <= 0 || !videodisplay.base.dmaBuffer) return;
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > SCREEN_WIDTH) w = SCREEN_WIDTH - x;
  if (y + h > SCREEN_HEIGHT) h = SCREEN_HEIGHT - y;
  if (w <= 0 || h <= 0) return;

  int b = videodisplay.base.backBuffer;
  const uint32_t mask32 = 0x6E6E6E6E; // R3G3B2 kanallarını yarıya bölen bit maskesi (0b01101110)

  for (int16_t row = 0; row < h; row++) {
    uint8_t *line = videodisplay.base.dmaBuffer->getLineAddr8(y + row, b);
    if (!line) continue;
    uint8_t *p = &line[x];
    int16_t rem = w;

    // 1. 4-bayt sınırına kadar hizasız başlangıcı işle
    while (((uintptr_t)p & 3) != 0 && rem > 0) {
      *p = (*p & 0x6E) >> 1;
      p++;
      rem--;
    }

    // 2. 32-bit SIMD paralel karartma (Her CPU çevriminde 4 piksel aynı anda)
    uint32_t *p32 = (uint32_t*)p;
    while (rem >= 4) {
      *p32 = (*p32 & mask32) >> 1;
      p32++;
      rem -= 4;
    }

    // 3. Kalan kuyruk pikselleri
    p = (uint8_t*)p32;
    while (rem > 0) {
      *p = (*p & 0x6E) >> 1;
      p++;
      rem--;
    }
  }
}

// --- S3VGAWrapper tanımlaması ---
bool S3VGAWrapper::init(const Mode &m, int rPin, int gPin, int bPin, int hsPin, int vsPin) {
  PinConfig pins(-1, -1, -1, -1, rPin, -1, -1, -1, -1, -1, gPin, -1, -1, -1, -1, bPin, hsPin, vsPin);
  
  base.bufferCount = useDoubleBuffering ? 2 : 1;
  base.usePsram    = true; 
  
  bool ok = base.init(pins, m, 8);
  if (ok) base.start();
  
  SCREEN_WIDTH = m.hRes;
  SCREEN_HEIGHT = m.vRes;
  _width = m.hRes;
  _height = m.vRes;
  WIDTH = m.hRes;
  HEIGHT = m.vRes;
  
  return ok;
}

bool S3VGAWrapper::init8Bit(const Mode &m, const int rPins[3], const int gPins[3], const int bPins[2], int hsPin, int vsPin) {
  PinConfig pins(
    -1, -1, rPins[0], rPins[1], rPins[2],
    -1, -1, -1, gPins[0], gPins[1], gPins[2],
    -1, -1, -1, bPins[0], bPins[1],
    hsPin, vsPin
  );
  
  base.bufferCount = useDoubleBuffering ? 2 : 1;
  base.usePsram    = true; 
  
  bool ok = base.init(pins, m, 8);
  if (ok) base.start();
  
  SCREEN_WIDTH = m.hRes;
  SCREEN_HEIGHT = m.vRes;
  _width = m.hRes;
  _height = m.vRes;
  WIDTH = m.hRes;
  HEIGHT = m.vRes;
  
  return ok;
}

void changeResolution(int modeIndex, bool doubleBuffer) {
  xSemaphoreTakeRecursive(systemMutex, portMAX_DELAY);
  
  useDoubleBuffering = doubleBuffer;
  currentResolutionIndex = modeIndex;
  
  const Mode* modes[] = { 
    &Mode::MODE_320x200x70, &Mode::MODE_320x240x60, 
    &Mode::MODE_400x300x60, &Mode::MODE_640x400x70,
    &Mode::MODE_640x480x60
  };
  if (modeIndex < 0 || modeIndex > 4) modeIndex = 2; // Varsayılan 400x300 (Maksimum 640x480)
  
  const Mode& m = *modes[modeIndex];

  vgaInitialized = false;

  // 1. Önce LCD_CAM donanımını durdur ve sıfırla
  LCD_CAM.lcd_user.lcd_start = 0;
  LCD_CAM.lcd_user.lcd_update = 1;
  LCD_CAM.lcd_user.lcd_reset = 1;
  esp_rom_delay_us(100);

  // 2. DMA tanımlayıcılarını serbest bırakmadan ÖNCE GDMA kanalını durdur, ayır ve sil
  if (videodisplay.base.dmaChannel != 0) {
    gdma_channel_handle_t ch = (gdma_channel_handle_t)videodisplay.base.dmaChannel;
    gdma_stop(ch);
    gdma_disconnect(ch);
    gdma_del_channel(ch);
    videodisplay.base.dmaChannel = 0;
  }

  vTaskDelay(pdMS_TO_TICKS(20));

  // 3. Artık GDMA tamamen durduğundan DMAVideoBuffer'ı güvenle serbest bırak
  if (videodisplay.base.dmaBuffer != nullptr) {
    uint32_t before = ESP.getFreePsram();
    delete videodisplay.base.dmaBuffer;
    videodisplay.base.dmaBuffer = nullptr;
    logToFile("[SYSTEM] PSRAM Released: " + String((ESP.getFreePsram() - before) / 1024) + " KB");
  }

  vTaskDelay(pdMS_TO_TICKS(30));

  bool ok = false;
  if (vgaBitMode == 8) {
    ok = videodisplay.init8Bit(m, vgaRedPins, vgaGreenPins, vgaBluePins, vgaHSyncPin, vgaVSyncPin);
  } else {
    ok = videodisplay.init(m, vgaRedPins[0], vgaGreenPins[0], vgaBluePins[0], vgaHSyncPin, vgaVSyncPin);
  }
  vgaInitialized = ok;

  // Fareyi ve imleç tamponunu yeni sınırlara hizala
  mouseX = constrain(mouseX, 0, SCREEN_WIDTH - 1);
  mouseY = constrain(mouseY, 0, SCREEN_HEIGHT - 1);
  invalidateCursorBackups();

  // Açık pencereleri yeni çözünürlüğe adapte et
  for (int i = 0; i < windowCount; i++) {
    if (strcmp(windows[i].appName, "Tasks") == 0) {
      windows[i].x = 2;
      windows[i].y = STATUS_BAR_HEIGHT;
      windows[i].w = SCREEN_WIDTH - 4;
      windows[i].h = SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 2;
    } else {
      if (windows[i].w > SCREEN_WIDTH - 8) windows[i].w = max(100, SCREEN_WIDTH - 8);
      if (windows[i].h > SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 6) windows[i].h = max(80, SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 6);
      windows[i].x = constrain(windows[i].x, 0, max(0, SCREEN_WIDTH - windows[i].w));
      windows[i].y = constrain(windows[i].y, STATUS_BAR_HEIGHT, max(STATUS_BAR_HEIGHT, SCREEN_HEIGHT - windows[i].h));
    }
    windows[i].needsRedraw = true;
  }

  // Duvar kağıdı ve masaüstünü yeniden çizim için işaretle
  desktopNeedsRedraw = true;
  staticBackgroundDrawn = false;
  extern void resetWallpaperClear();
  resetWallpaperClear();
  
  videodisplay.clear(COLOR_BACKGROUND);
  videodisplay.show();
  
  xSemaphoreGiveRecursive(systemMutex);
  saveSettings();
  logToFile("[SYSTEM] Resolution changed to " + String(m.hRes) + "x" + String(m.vRes) + " (DB:" + String(doubleBuffer) + ", OK:" + String(ok) + ")");
}


#include "glcdfont.c"

void S3VGAWrapper::clear(uint16_t color) {
  fillScreen(color);
}

uint16_t S3VGAWrapper::RGB(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

void S3VGAWrapper::drawChar(int16_t x, int16_t y, unsigned char c,
                            uint16_t color, uint16_t bg, uint8_t size_x,
                            uint8_t size_y) {
  if (!base.dmaBuffer) return;

  if (!gfxFont) { // Standart 6x8 GLCD fontu
    if ((x >= _width) || (y >= _height) ||
        ((x + 6 * size_x - 1) < 0) || ((y + 8 * size_y - 1) < 0))
      return;

    if (!_cp437 && (c >= 176)) c++; // CP437 uyumluluk kuralı

    bool transparent = (bg == color);

    if (base.bits == 8) {
      uint8_t c8 = colorTo8Bit(color);
      uint8_t bg8 = transparent ? 0 : colorTo8Bit(bg);

      if (size_x == 1 && size_y == 1) {
        // Doğrudan DMA satır adresine satır satır yazma (0 sanal çağrı!)
        uint8_t colData[5];
        for (int i = 0; i < 5; i++) {
          colData[i] = pgm_read_byte(&font[c * 5 + i]);
        }

        for (int8_t j = 0; j < 8; j++) {
          int16_t py = y + j;
          if (py < 0 || py >= _height) continue;
          uint8_t *line = base.dmaBuffer->getLineAddr8(py, base.backBuffer);
          if (!line) continue;

          for (int8_t i = 0; i < 5; i++) {
            int16_t px = x + i;
            if (px < 0 || px >= _width) continue;
            if ((colData[i] >> j) & 1) {
              line[px] = c8;
            } else if (!transparent) {
              line[px] = bg8;
            }
          }
          // 6. sütun: karakter boşluğu
          int16_t px = x + 5;
          if (!transparent && px >= 0 && px < _width) {
            line[px] = bg8;
          }
        }
      } else {
        // Ölçeklenmiş klasik font için donanım hızlandırmalı fillRect
        for (int8_t i = 0; i < 5; i++) {
          uint8_t colByte = pgm_read_byte(&font[c * 5 + i]);
          for (int8_t j = 0; j < 8; j++, colByte >>= 1) {
            if (colByte & 1) {
              fillRect(x + i * size_x, y + j * size_y, size_x, size_y, color);
            } else if (!transparent) {
              fillRect(x + i * size_x, y + j * size_y, size_x, size_y, bg);
            }
          }
        }
        if (!transparent) {
          fillRect(x + 5 * size_x, y, size_x, 8 * size_y, bg);
        }
      }
    } else {
      Adafruit_GFX::drawChar(x, y, c, color, bg, size_x, size_y);
    }
  } else {
    // Özel GFXfont (Audiowide vb.) için doğrudan satır yazımı
    c -= (uint8_t)pgm_read_byte(&gfxFont->first);
    GFXglyph *glyph = gfxFont->glyph + c;
    uint8_t *bitmap = (uint8_t *)gfxFont->bitmap;

    uint16_t bo = pgm_read_word(&glyph->bitmapOffset);
    uint8_t w = pgm_read_byte(&glyph->width), h = pgm_read_byte(&glyph->height);
    int8_t xo = pgm_read_byte(&glyph->xOffset), yo = pgm_read_byte(&glyph->yOffset);
    uint8_t xx, yy, bits = 0, bit = 0;

    if (base.bits == 8 && size_x == 1 && size_y == 1) {
      uint8_t c8 = colorTo8Bit(color);
      for (yy = 0; yy < h; yy++) {
        int16_t py = y + yo + yy;
        uint8_t *line = (py >= 0 && py < _height) ? base.dmaBuffer->getLineAddr8(py, base.backBuffer) : nullptr;
        for (xx = 0; xx < w; xx++) {
          if (!(bit++ & 7)) bits = pgm_read_byte(&bitmap[bo++]);
          if (bits & 0x80) {
            int16_t px = x + xo + xx;
            if (line && px >= 0 && px < _width) {
              line[px] = c8;
            }
          }
          bits <<= 1;
        }
      }
    } else {
      Adafruit_GFX::drawChar(x, y, c + (uint8_t)pgm_read_byte(&gfxFont->first), color, bg, size_x, size_y);
    }
  }
}

void restoreDesktopRect(int16_t rx, int16_t ry, int16_t rw, int16_t rh) {
  if (rx < 0) { rw += rx; rx = 0; }
  if (ry < 0) { rh += ry; ry = 0; }
  if (rx + rw > SCREEN_WIDTH) rw = SCREEN_WIDTH - rx;
  if (ry + rh > SCREEN_HEIGHT) rh = SCREEN_HEIGHT - ry;
  if (rw <= 0 || rh <= 0 || !videodisplay.base.dmaBuffer) return;

  int b = videodisplay.base.backBuffer;
  if (wallpaperBuffer && wallpaperBufferLoaded && SCREEN_WIDTH == 400 && SCREEN_HEIGHT == 300) {
    for (int16_t y = ry; y < ry + rh; y++) {
      uint8_t *dest = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
      if (dest) {
        memcpy(dest + rx, wallpaperBuffer + y * 400 + rx, rw);
      }
    }
  } else {
    // Katı tema zemin rengi ile doldur
    uint8_t bgCol = S3VGAWrapper::colorTo8Bit(themeColorBG);
    for (int16_t y = ry; y < ry + rh; y++) {
      uint8_t *dest = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
      if (dest) {
        memset(dest + rx, bgCol, rw);
      }
    }
  }
}

// --- Gömülü Boot Logosu (Flash PROGMEM - 100x100 boot.bmp) ---
void drawEmbeddedBootLogo(int x, int y) {
  for (int row = 0; row < BOOT_LOGO_HEIGHT; row++) {
    int py = y + row;
    if (py < 0 || py >= SCREEN_HEIGHT) continue;
    int rowOff = row * BOOT_LOGO_WIDTH;
    for (int col = 0; col < BOOT_LOGO_WIDTH; col++) {
      int px = x + col;
      if (px < 0 || px >= SCREEN_WIDTH) continue;
      uint8_t idx = pgm_read_byte(&BOOT_LOGO_PIXELS[rowOff + col]);
      uint16_t c565 = pgm_read_word(&BOOT_LOGO_PALETTE[idx]);
      videodisplay.drawPixel(px, py, c565);
    }
  }
}

// --- Durum LED Fonksiyonları ---
void setStatusLED(uint32_t color) {
  statusLED.setPixelColor(0, color);
  statusLED.show();
}

void turnOffStatusLED() {
  setStatusLED(EYU_LED_OFF);
}

void blinkStatusLED(uint32_t color, int times, int delayMs) {
  for (int i = 0; i < times; i++) {
    setStatusLED(color);
    delay(delayMs);
    turnOffStatusLED();
    delay(delayMs);
  }
}

void showStartupPhase(const char* phaseName, uint32_t color) {
  setStatusLED(color);
  logToFile(String("[STARTUP] ") + phaseName);
}

// --- Ortak UI Çizimi - Kare ---
void drawRect(int x, int y, int width, int height, uint16_t color) {
  videodisplay.line(x, y, x + width - 1, y, color);
  videodisplay.line(x, y + height - 1, x + width - 1, y + height - 1, color);
  videodisplay.line(x, y, x, y + height - 1, color);
  videodisplay.line(x + width - 1, y, x + width - 1, y + height - 1, color);
}

static const int8_t cursorOffsets[19][2] = {
  {0,0},
  {0,1}, {1,1},
  {0,2}, {1,2}, {2,2},
  {0,3}, {1,3}, {2,3}, {3,3},
  {0,4}, {1,4}, {2,4},
  {0,5}, {2,5}, {3,5},
  {0,6}, {3,6}, {4,6}
};

struct CursorBufferBackup {
  int x = -1;
  int y = -1;
  bool active = false;
  uint8_t pixels[19];
};
static CursorBufferBackup cursorBackups[4] = {};

void invalidateCursorBackups() {
  for (int i = 0; i < 4; i++) {
    cursorBackups[i].active = false;
  }
}

void clearCursorArea() {
  int b = videodisplay.base.backBuffer;
  if (b >= 0 && b < 4 && cursorBackups[b].active) {
    for (int i = 0; i < 19; i++) {
      int px = cursorBackups[b].x + cursorOffsets[i][0];
      int py = cursorBackups[b].y + cursorOffsets[i][1];
      if (px >= 0 && px < SCREEN_WIDTH && py >= 0 && py < SCREEN_HEIGHT) {
        uint8_t *line = videodisplay.base.dmaBuffer->getLineAddr8(py, b);
        if (line) line[px] = cursorBackups[b].pixels[i];
      }
    }
    cursorBackups[b].active = false;
  }
}

void drawCursor() {
  if (lastMouseActivity == 0 && !mouse_connected) return;
  if (!mouse_connected && (millis() - lastMouseActivity > 15000)) return;
  if (mouse_connected && (millis() - lastMouseActivity > 30000)) return;

  int b = videodisplay.base.backBuffer;
  if (b < 0 || b >= 4) return;

  // 1. Önce bu backBuffer'da önceden çizilmiş imleci orijinal arka planıyla geri yükle (Hayalet izi sil)
  if (cursorBackups[b].active) {
    for (int i = 0; i < 19; i++) {
      int px = cursorBackups[b].x + cursorOffsets[i][0];
      int py = cursorBackups[b].y + cursorOffsets[i][1];
      if (px >= 0 && px < SCREEN_WIDTH && py >= 0 && py < SCREEN_HEIGHT) {
        uint8_t *line = videodisplay.base.dmaBuffer->getLineAddr8(py, b);
        if (line) line[px] = cursorBackups[b].pixels[i];
      }
    }
    cursorBackups[b].active = false;
  }

  int x = mouseX, y = mouseY;

  // 2. Yeni konumdaki pikselleri yedekle
  cursorBackups[b].x = x;
  cursorBackups[b].y = y;
  for (int i = 0; i < 19; i++) {
    int px = x + cursorOffsets[i][0];
    int py = y + cursorOffsets[i][1];
    if (px >= 0 && px < SCREEN_WIDTH && py >= 0 && py < SCREEN_HEIGHT) {
      uint8_t *line = videodisplay.base.dmaBuffer->getLineAddr8(py, b);
      cursorBackups[b].pixels[i] = line ? line[px] : 0;
    } else {
      cursorBackups[b].pixels[i] = 0;
    }
  }
  cursorBackups[b].active = true;

  // 3. İmleç renklerini belirle ve çiz
  uint16_t tip, body;
  if      (leftButton)   { tip = videodisplay.RGB(255, 255, 255); body = videodisplay.RGB(220, 80, 80); }
  else if (middleButton) { tip = videodisplay.RGB(255, 255, 255); body = videodisplay.RGB(220, 200, 60); }
  else if (rightButton)  { tip = videodisplay.RGB(255, 255, 255); body = videodisplay.RGB(80, 220, 100); }
  else                   { tip = videodisplay.RGB(255, 255, 255); body = videodisplay.RGB(40, 220, 100); }

  videodisplay.drawPixel(x,   y,   tip);
  videodisplay.drawPixel(x,   y+1, body); videodisplay.drawPixel(x+1, y+1, tip);
  videodisplay.drawPixel(x,   y+2, body); videodisplay.drawPixel(x+1, y+2, body); videodisplay.drawPixel(x+2, y+2, tip);
  videodisplay.drawPixel(x,   y+3, body); videodisplay.drawPixel(x+1, y+3, body); videodisplay.drawPixel(x+2, y+3, body); videodisplay.drawPixel(x+3, y+3, tip);
  videodisplay.drawPixel(x,   y+4, body); videodisplay.drawPixel(x+1, y+4, body); videodisplay.drawPixel(x+2, y+4, tip);
  videodisplay.drawPixel(x,   y+5, body); videodisplay.drawPixel(x+2, y+5, tip); videodisplay.drawPixel(x+3, y+5, tip);
  videodisplay.drawPixel(x,   y+6, body); videodisplay.drawPixel(x+3, y+6, tip); videodisplay.drawPixel(x+4, y+6, tip);

  oldMouseX = x; oldMouseY = y;
}


