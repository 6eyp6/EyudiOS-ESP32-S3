#include "RetroEngine.h"
#include "Globals.h"
#include "EyuFS.h"
#include <esp_heap_caps.h>
#include <esp_attr.h>

#ifndef EXT_RAM_BSS_ATTR
#define EXT_RAM_BSS_ATTR EXT_RAM_ATTR
#endif

#define ENABLE_LCD 1
#define ENABLE_SOUND 1
#define PEANUT_GB_12_COLOUR 1
#define MINIGB_APU_AUDIO_FORMAT_S16SYS 1

#define RETRO_LEDC_CH   7
#define RETRO_LEDC_RES  8

#ifdef __cplusplus
extern "C" {
#endif

#include "minigb_apu.h"

static struct minigb_apu_ctx *apuCtx = nullptr;

// Forward declare callbacks needed by peanut_gb.h
uint8_t audio_read(const uint_fast16_t addr) {
    if (!apuCtx) return 0xFF;
    return minigb_apu_audio_read(apuCtx, addr);
}

void audio_write(const uint_fast16_t addr, const uint8_t val) {
    if (apuCtx) minigb_apu_audio_write(apuCtx, addr, val);
}

#include "peanut_gb.h"

#ifdef __cplusplus
}
#endif

#include "driver/i2s.h"

#define AUDIO_I2S_BCLK  17
#define AUDIO_I2S_LRC   16
#define AUDIO_I2S_DOUT  18

RetroEngine retroEngine;
volatile bool showRetro = false;
bool retroUseI2S = false; // Varsayilan: false (Buzzer PWM aktif)

static bool retroI2SInstalled = false;

static void initRetroI2S() {
    if (retroI2SInstalled) return;
    i2s_config_t i2s_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = AUDIO_SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 4,
        .dma_buf_len = 256,
        .use_apll = false,
        .tx_desc_auto_clear = true
    };
    i2s_pin_config_t pin_config = {
        .bck_io_num = AUDIO_I2S_BCLK,
        .ws_io_num = AUDIO_I2S_LRC,
        .data_out_num = AUDIO_I2S_DOUT,
        .data_in_num = I2S_PIN_NO_CHANGE
    };
    if (i2s_driver_install(I2S_NUM_1, &i2s_config, 0, NULL) == ESP_OK) {
        i2s_set_pin(I2S_NUM_1, &pin_config);
        retroI2SInstalled = true;
        logToFile("[RETRO-AUDIO] I2S DAC basariyla baslatildi (32768 Hz Stereo).");
    }
}

static void deinitRetroI2S() {
    if (retroI2SInstalled) {
        i2s_driver_uninstall(I2S_NUM_1);
        retroI2SInstalled = false;
    }
}

// ── Static Emulation State ──────────────────────────────────
static uint8_t* romData = nullptr;
static size_t romSize = 0;
static uint8_t* cartRam = nullptr;
static size_t cartRamSize = 0;
static struct gb_s *gbCtx = nullptr;
static String currentSavePath = "";
static bool bezelDrawn = false;
static bool buzzerAttached = false;

// 4-shade classic Game Boy DMG Palette (RGB332 native values)
static uint8_t vga_dmg_palette[4];

// Callbacks for Peanut-GB
static uint8_t gb_rom_read_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    if (addr < romSize && romData) {
        return romData[addr];
    }
    return 0xFF;
}

static uint8_t gb_cart_ram_read_cb(struct gb_s *gb, const uint_fast32_t addr) {
    (void)gb;
    if (cartRam && addr < cartRamSize) {
        return cartRam[addr];
    }
    return 0xFF;
}

static void gb_cart_ram_write_cb(struct gb_s *gb, const uint_fast32_t addr, const uint8_t val) {
    (void)gb;
    if (cartRam && addr < cartRamSize) {
        cartRam[addr] = val;
    }
}

static void gb_error_cb(struct gb_s *gb, const enum gb_error_e err, const uint16_t addr) {
    (void)gb;
    logToFile("[RETRO-ERR] Peanut-GB error: " + String((int)err) + " at addr 0x" + String(addr, HEX));
}

// 2x Scaled LCD Scanline Renderer (160x144 -> 320x288 centered on 400x300 VGA)
static void lcd_draw_line_cb(struct gb_s *gb, const uint8_t *pixels, const uint_fast8_t line) {
    (void)gb;
    if (line >= 144) return;

    int b = videodisplay.base.backBuffer;
    if (!videodisplay.base.dmaBuffer) return;

    // Y offset = 6 (centered vertically: 6 + 144*2 = 294)
    int y1 = 6 + ((int)line << 1);
    int y2 = y1 + 1;

    uint8_t* dest1 = videodisplay.base.dmaBuffer->getLineAddr8(y1, b);
    uint8_t* dest2 = videodisplay.base.dmaBuffer->getLineAddr8(y2, b);
    if (!dest1 || !dest2) return;

    // X offset = 40 (centered horizontally: 40 + 160*2 = 360)
    for (int x = 0; x < 160; x++) {
        uint8_t c = vga_dmg_palette[pixels[x] & 0x03];
        int dx = 40 + (x << 1);
        dest1[dx]     = c;
        dest1[dx + 1] = c;
        dest2[dx]     = c;
        dest2[dx + 1] = c;
    }
}

// ── RetroEngine Implementation ──────────────────────────────
RetroEngine::RetroEngine() {
    isRunning = false;
    currentRomPath = "";
    memset(gameTitle, 0, sizeof(gameTitle));
    frameCount = 0;
    fps = 0.0f;
}

RetroEngine::~RetroEngine() {
    stop();
}

bool RetroEngine::init(String romPath) {
    logToFile("[RETRO] Initializing RetroEngine with ROM: " + romPath);
    stop();

    if (!sdCardPresent) {
        desktopMessage = "HATA: SD Kart takili degil!";
        return false;
    }

    if (!SD.exists(romPath)) {
        logToFile("[RETRO] ROM not found: " + romPath);
        desktopMessage = "HATA: ROM bulunamadi: " + romPath;
        return false;
    }

    File f = SD.open(romPath, FILE_READ);
    if (!f) {
        logToFile("[RETRO] Failed to open ROM file");
        desktopMessage = "HATA: ROM dosyasi acilamadi!";
        return false;
    }

    romSize = f.size();
    if (romSize == 0 || romSize > 4 * 1024 * 1024) { // Max 4MB GB ROM
        f.close();
        desktopMessage = "HATA: Gecersiz ROM boyutu: " + String(romSize);
        return false;
    }

    // Allocate ROM in PSRAM
    logToFile("[RETRO] Allocating " + String(romSize) + " B in PSRAM...");
    romData = (uint8_t*)heap_caps_malloc(romSize, MALLOC_CAP_SPIRAM);
    if (!romData) {
        f.close();
        logToFile("[RETRO] PSRAM allocation failed for ROM!");
        desktopMessage = "HATA: PSRAM yetersiz!";
        return false;
    }

    size_t bytesRead = f.read(romData, romSize);
    f.close();
    if (bytesRead != romSize) {
        logToFile("[RETRO] Failed to read full ROM data");
        heap_caps_free(romData);
        romData = nullptr;
        desktopMessage = "HATA: ROM okuma hatasi!";
        return false;
    }

    // Precompute Classic Game Boy Green DMG palette in native VGA 8-bit color
    vga_dmg_palette[0] = videodisplay.base.rgb(155, 188, 15); // Lightest green
    vga_dmg_palette[1] = videodisplay.base.rgb(139, 172, 15); // Light green
    vga_dmg_palette[2] = videodisplay.base.rgb(48,  98,  48); // Dark green
    vga_dmg_palette[3] = videodisplay.base.rgb(15,  56,  15); // Darkest green

    // Cartridge RAM (Save games)
    cartRamSize = 32 * 1024; // 32KB max for MBC3/MBC5
    cartRam = (uint8_t*)heap_caps_malloc(cartRamSize, MALLOC_CAP_SPIRAM);
    if (cartRam) {
        memset(cartRam, 0, cartRamSize);
        // Check if a .sav file exists
        int dotIdx = romPath.lastIndexOf('.');
        currentSavePath = (dotIdx != -1 ? romPath.substring(0, dotIdx) : romPath) + ".sav";
        if (SD.exists(currentSavePath)) {
            File sF = SD.open(currentSavePath, FILE_READ);
            if (sF) {
                sF.read(cartRam, min((size_t)sF.size(), cartRamSize));
                sF.close();
                logToFile("[RETRO] Loaded save file: " + currentSavePath);
            }
        }
    }

    // Init APU sound in PSRAM (Dahili SRAM tuketimi = 0)
    if (!apuCtx) {
        apuCtx = (struct minigb_apu_ctx*)heap_caps_calloc(1, sizeof(struct minigb_apu_ctx), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (apuCtx) {
        minigb_apu_audio_init(apuCtx);
    }

    // 1. I2S DAC Init (Eger secildiyse)
    if (retroUseI2S) {
        initRetroI2S();
    }

    // 2. Buzzer Init (Varsayilan - buzzerPin tanimliysa)
    if (!retroUseI2S || buzzerPin != AUDIO_I2S_DOUT) {
        if (buzzerPin >= 0) {
            ledcSetup(RETRO_LEDC_CH, 440, RETRO_LEDC_RES);
            ledcAttachPin(buzzerPin, RETRO_LEDC_CH);
            ledcWrite(RETRO_LEDC_CH, 0);
            buzzerAttached = true;
        }
    }

    // Initialize Peanut-GB in PSRAM (16.9 KB Dahili SRAM tasarrufu!)
    if (!gbCtx) {
        gbCtx = (struct gb_s*)heap_caps_calloc(1, sizeof(struct gb_s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!gbCtx) {
        logToFile("[RETRO] PSRAM allocation failed for gbCtx!");
        stop();
        desktopMessage = "HATA: Game Boy PSRAM bellek yetersiz!";
        return false;
    }
    enum gb_init_error_e err = gb_init(gbCtx, &gb_rom_read_cb, &gb_cart_ram_read_cb, &gb_cart_ram_write_cb, &gb_error_cb, NULL);
    if (err != GB_INIT_NO_ERROR) {
        logToFile("[RETRO] gb_init failed with error code: " + String((int)err));
        stop();
        desktopMessage = "HATA: Game Boy baslatilamadi (" + String((int)err) + ")";
        return false;
    }

    gb_init_lcd(gbCtx, &lcd_draw_line_cb);
    gb_get_rom_name(gbCtx, gameTitle);
    logToFile("[RETRO] Cartridge Title: " + String(gameTitle));

    currentRomPath = romPath;
    isRunning = true;
    frameCount = 0;
    bezelDrawn = false;
    return true;
}

void RetroEngine::handleInput() {
    if (!isRunning) return;

    // Peanut-GB joypad: Active LOW (0 = pressed, 1 = released)
    uint8_t pad = 0xFF;

    // D-Pad UP: Up Arrow (0x52) or 'W' (0x1A) or Gamepad UP
    if (heldKeys[0x52] || heldKeys[0x1A] || (gamepadButtons[0][0])) {
        pad &= ~JOYPAD_UP;
    }
    // D-Pad DOWN: Down Arrow (0x51) or 'S' (0x16) or Gamepad DOWN
    if (heldKeys[0x51] || heldKeys[0x16] || (gamepadButtons[0][1])) {
        pad &= ~JOYPAD_DOWN;
    }
    // D-Pad LEFT: Left Arrow (0x50) or 'A' (0x04) or Gamepad LEFT
    if (heldKeys[0x50] || heldKeys[0x04] || (gamepadButtons[0][2])) {
        pad &= ~JOYPAD_LEFT;
    }
    // D-Pad RIGHT: Right Arrow (0x4F) or 'D' (0x07) or Gamepad RIGHT
    if (heldKeys[0x4F] || heldKeys[0x07] || (gamepadButtons[0][3])) {
        pad &= ~JOYPAD_RIGHT;
    }
    // Button A: 'J' (0x0D) or 'Z' (0x1D) or Gamepad A (0x04) / X (0x07)
    if (heldKeys[0x0D] || heldKeys[0x1D] || (gamepadButtons[0][4])) {
        pad &= ~JOYPAD_A;
    }
    // Button B: 'K' (0x0E) or 'X' (0x1B) or Gamepad B (0x06) / Y (0x05)
    if (heldKeys[0x0E] || heldKeys[0x1B] || (gamepadButtons[0][6])) {
        pad &= ~JOYPAD_B;
    }
    // START: Enter (0x28) or Gamepad START (0x0D)
    if (heldKeys[0x28] || (gamepadButtons[0][13])) {
        pad &= ~JOYPAD_START;
    }
    // SELECT: Space (0x2C) or Shift (0xE1) or Gamepad SELECT (0x0C)
    if (heldKeys[0x2C] || heldKeys[0xE1] || heldKeys[0xE5] || (gamepadButtons[0][12])) {
        pad &= ~JOYPAD_SELECT;
    }

    if (gbCtx) {
        gbCtx->direct.joypad = pad;
    }
}

void RetroEngine::update() {
    if (!isRunning || !gbCtx || !apuCtx) return;

    // Run 1 full Game Boy video frame
    gb_run_frame(gbCtx);

    // Audio update: step APU and retrieve audio samples
    static int16_t audioBuf[AUDIO_SAMPLES_TOTAL];
    minigb_apu_audio_callback(apuCtx, audioBuf);

    // ── 1. I2S DAC Çıkışı (16-bit Stereo PCM) ─────────────────
    if (retroUseI2S && retroI2SInstalled) {
        size_t bytesWritten = 0;
        i2s_write(I2S_NUM_1, audioBuf, sizeof(audioBuf), &bytesWritten, 0);
    }

    // ── 2. Akıllı Çok Kanallı Buzzer Çıkışı (Varsayılan) ──────
    if ((!retroUseI2S || buzzerPin != AUDIO_I2S_DOUT) && buzzerPin >= 0 && buzzerAttached) {
        // PCM Dalga Genlik ve Sıfır Geçişi Analizi
        int maxAmp = 0;
        int zeroCrossings = 0;
        int16_t prevSample = audioBuf[0];
        for (int i = 0; i < AUDIO_SAMPLES_TOTAL; i += 2) {
            int16_t s = audioBuf[i];
            int a = abs((int)s);
            if (a > maxAmp) maxAmp = a;
            if ((prevSample < -600 && s > 600) || (prevSample > 600 && s < -600)) {
                zeroCrossings++;
                prevSample = s;
            }
        }

        int targetHz = 0;
        uint8_t targetDuty = 0;

        // APU Kanallarını İncele:
        // Öncelik 1: Kanal 2 (Kare Dalga 2 - Melodi ve Ses Efektleri)
        if (apuCtx->chans[1].enabled && apuCtx->chans[1].freq > 0 && apuCtx->chans[1].volume > 0) {
            uint16_t f = apuCtx->chans[1].freq;
            if (f < 2048) {
                targetHz = 131072 / (2048 - f);
                targetDuty = constrain(apuCtx->chans[1].volume * 8, 32, 128);
            }
        }
        // Öncelik 2: Kanal 1 (Kare Dalga 1 - Sweep / Melodi)
        else if (apuCtx->chans[0].enabled && apuCtx->chans[0].freq > 0 && apuCtx->chans[0].volume > 0) {
            uint16_t f = apuCtx->chans[0].freq;
            if (f < 2048) {
                targetHz = 131072 / (2048 - f);
                targetDuty = constrain(apuCtx->chans[0].volume * 8, 32, 128);
            }
        }
        // Öncelik 3: Kanal 3 (Özel Dalga - Bas Kanalı)
        else if (apuCtx->chans[2].enabled && apuCtx->chans[2].freq > 0) {
            uint16_t f = apuCtx->chans[2].freq;
            if (f < 2048) {
                targetHz = 65536 / (2048 - f);
                targetDuty = 64;
            }
        }
        // Öncelik 4: Kanal 4 (Gürültü / Davul / Efekt) veya dinamik arpej
        else if (maxAmp > 800 && zeroCrossings > 0) {
            int calcHz = (zeroCrossings * 32768) / (2 * (AUDIO_SAMPLES_TOTAL / 2));
            targetHz = constrain(calcHz, 60, 3500);
            targetDuty = 48;
        }

        if (targetHz >= 50 && targetHz <= 5000 && maxAmp > 300) {
            ledcSetup(RETRO_LEDC_CH, targetHz, RETRO_LEDC_RES);
            ledcWrite(RETRO_LEDC_CH, targetDuty > 0 ? targetDuty : 64);
        } else {
            ledcWrite(RETRO_LEDC_CH, 0); // Sessiz
        }
    }

    frameCount++;
}

void RetroEngine::render() {
    if (!isRunning) return;

    // Draw retro borders once or when switching backbuffers
    int b = videodisplay.base.backBuffer;
    if (videodisplay.base.dmaBuffer) {
        if (!bezelDrawn) {
            uint8_t darkBezel = videodisplay.base.rgb(18, 16, 26);
            // Top border (y: 0..5)
            for (int y = 0; y < 6; y++) {
                uint8_t* l = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
                if (l) memset(l, darkBezel, 400);
            }
            // Bottom border (y: 294..299)
            for (int y = 294; y < 300; y++) {
                uint8_t* l = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
                if (l) memset(l, darkBezel, 400);
            }
            // Left (0..39) and Right (360..399) borders for all lines
            for (int y = 6; y < 294; y++) {
                uint8_t* l = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
                if (l) {
                    memset(l, darkBezel, 40);
                    memset(l + 360, darkBezel, 40);
                }
            }
            bezelDrawn = true;
        }

        // Flush DMA cache and swap buffer
        videodisplay.base.dmaBuffer->flush(b);
        videodisplay.show();
    }
}

void RetroEngine::stop() {
    if (!isRunning && !romData) return;
    logToFile("[RETRO] Stopping RetroEngine...");

    // Silence and detach buzzer
    if (buzzerPin >= 0 && buzzerAttached) {
        ledcWrite(RETRO_LEDC_CH, 0);
        ledcDetachPin(buzzerPin);
        buzzerAttached = false;
    }

    if (retroI2SInstalled) {
        deinitRetroI2S();
    }

    // Save cartridge RAM back to SD
    if (cartRam && currentSavePath.length() > 0 && sdCardPresent) {
        File sF = SD.open(currentSavePath, FILE_WRITE);
        if (sF) {
            sF.write(cartRam, cartRamSize);
            sF.close();
            logToFile("[RETRO] Saved game data to " + currentSavePath);
        }
    }

    if (cartRam) {
        heap_caps_free(cartRam);
        cartRam = nullptr;
    }
    cartRamSize = 0;

    if (romData) {
        heap_caps_free(romData);
        romData = nullptr;
    }
    romSize = 0;

    if (gbCtx) {
        heap_caps_free(gbCtx);
        gbCtx = nullptr;
    }
    if (apuCtx) {
        heap_caps_free(apuCtx);
        apuCtx = nullptr;
    }

    isRunning = false;
    currentRomPath = "";
    showRetro = false;
    currentApp = "";
    desktopNeedsRedraw = true;
    staticBackgroundDrawn = false;
}

int retroRomCount = 0;
String retroRomPaths[16];
String retroRomNames[16];
int retroSelectedRom = 0;

void scanRetroRoms() {
    retroRomCount = 0;
    retroSelectedRom = 0;
    if (!sdCardPresent) return;

    const char* scanDirs[] = {"/roms", "/ROMS", "/games", "/"};
    for (int d = 0; d < 4; d++) {
        if (!SD.exists(scanDirs[d])) continue;
        File dir = SD.open(scanDirs[d]);
        if (!dir || !dir.isDirectory()) { if (dir) dir.close(); continue; }
        File f = dir.openNextFile();
        while (f && retroRomCount < 16) {
            if (!f.isDirectory()) {
                String fn = String(f.name());
                String lower = fn;
                lower.toLowerCase();
                if (lower.endsWith(".gb") || lower.endsWith(".gbc")) {
                    String fullPath = (String(scanDirs[d]) == "/") ? ("/" + fn) : (String(scanDirs[d]) + "/" + fn);
                    bool already = false;
                    for (int i = 0; i < retroRomCount; i++) {
                        if (retroRomPaths[i] == fullPath) { already = true; break; }
                    }
                    if (!already) {
                        retroRomPaths[retroRomCount] = fullPath;
                        retroRomNames[retroRomCount] = fn;
                        retroRomCount++;
                    }
                }
            }
            f.close();
            f = dir.openNextFile();
        }
        dir.close();
    }
}

void drawRetroWindow() {
    int idx = -1;
    for (int i = 0; i < windowCount; i++) {
        if (strcmp(windows[i].appName, "Retro") == 0) { idx = i; break; }
    }
    if (idx == -1) return;
    Window &w = windows[idx];
    int ox = w.x + 2, oy = w.y + 24;
    int ww = w.w - 4, wh = w.h - 26;

    // Background
    videodisplay.fillRect(ox, oy, ww, wh, videodisplay.RGB(8, 12, 18));
    // Header banner
    videodisplay.fillRect(ox, oy, ww, 20, videodisplay.RGB(140, 80, 220));
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setTextSize(1);
    videodisplay.setCursor(ox + 8, oy + 6);
    videodisplay.print("Retro Game Boy Emulator");

    if (retroRomCount == 0) {
        videodisplay.setTextColor(videodisplay.RGB(255, 200, 80));
        videodisplay.setCursor(ox + 12, oy + 32);
        videodisplay.print("SD KARTTA ROM BULUNAMADI!");

        videodisplay.setTextColor(videodisplay.RGB(200, 220, 240));
        videodisplay.setCursor(ox + 12, oy + 50);
        videodisplay.print("Oyun oynamak icin:");
        videodisplay.setCursor(ox + 12, oy + 66);
        videodisplay.print("1. SD kartiniza /roms/ klasoru acip");
        videodisplay.setCursor(ox + 12, oy + 80);
        videodisplay.print("   icine .gb veya .gbc ROM atin.");
        videodisplay.setCursor(ox + 12, oy + 98);
        videodisplay.print("2. Veya Files uygulamasindan oyuna");
        videodisplay.setCursor(ox + 12, oy + 112);
        videodisplay.print("   cift tiklayarak baslatin.");

        videodisplay.setTextColor(videodisplay.RGB(120, 180, 220));
        videodisplay.setCursor(ox + 12, oy + 138);
        videodisplay.print("Kontroller (PS4 / Klavye):");
        videodisplay.setCursor(ox + 12, oy + 152);
        videodisplay.print("D-Pad = Yonler | X / Enter = A | O = B");
        videodisplay.setCursor(ox + 12, oy + 166);
        videodisplay.print("Options = START | Share = SELECT");
        return;
    }

    // List ROMs
    videodisplay.setTextColor(videodisplay.RGB(160, 220, 180));
    videodisplay.setCursor(ox + 10, oy + 26);
    videodisplay.print("Bir oyun secin (Enter / X = Baslat):");

    int itemH = 20;
    for (int i = 0; i < retroRomCount; i++) {
        int ry = oy + 42 + i * itemH;
        if (ry + itemH > oy + wh) break;
        bool sel = (i == retroSelectedRom);
        videodisplay.fillRoundRect(ox + 6, ry, ww - 12, itemH - 2, 3, sel ? videodisplay.RGB(100, 50, 160) : videodisplay.RGB(16, 24, 36));
        if (sel) {
            videodisplay.drawRoundRect(ox + 6, ry, ww - 12, itemH - 2, 3, videodisplay.RGB(200, 160, 255));
        }
        videodisplay.setTextColor(sel ? videodisplay.RGB(255, 255, 255) : videodisplay.RGB(180, 190, 210));
        videodisplay.setCursor(ox + 14, ry + 5);
        videodisplay.print(sel ? "> " : "  ");
        videodisplay.print(retroRomNames[i].c_str());
    }
}

void handleRetroWindowInput(ParsedKey key) {
    if (retroRomCount == 0) return;
    if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0)) {
        if (retroSelectedRom > 0) {
            retroSelectedRom--;
            desktopNeedsRedraw = true;
        }
    } else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1)) {
        if (retroSelectedRom < retroRomCount - 1) {
            retroSelectedRom++;
            desktopNeedsRedraw = true;
        }
    } else if (key.isEnter) {
        if (retroSelectedRom >= 0 && retroSelectedRom < retroRomCount) {
            String rom = retroRomPaths[retroSelectedRom];
            for (int i = 0; i < windowCount; i++) {
                if (strcmp(windows[i].appName, "Retro") == 0) {
                    closeWindow(i);
                    break;
                }
            }
            openRetro(rom);
        }
    }
}

// Global helper functions
void openRetro(String romPath) {
    if (romPath == "") {
        scanRetroRoms();
        if (retroRomCount == 1) {
            romPath = retroRomPaths[0];
        } else {
            // Open window to let user pick or see guide
            createWindow("Retro", "Retro Game Boy", 30, 24, 340, 230);
            desktopNeedsRedraw = true;
            return;
        }
    }

    logToFile("[RETRO] Launching Game: " + romPath);
    if (!retroEngine.init(romPath)) {
        addSystemLog("[RETRO] Baslatma basarisiz: " + romPath);
        desktopNeedsRedraw = true;
        return;
    }

    showRetro = true;
    currentApp = "Retro";
    desktopNeedsRedraw = true;
}

void closeRetro() {
    retroEngine.stop();
}
