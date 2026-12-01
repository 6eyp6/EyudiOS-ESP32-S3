#include "Globals.h"
#include "DoomEngine.h"
#include "EyuMirrorService.h"
#include "VideoPlayer.h"


extern "C" {
    typedef enum { ev_keydown_m, ev_keyup_m } evtype_m_t;
    typedef struct { evtype_m_t type; int data1; int data2; int data3; } event_m_t;
    void D_PostEvent(const event_m_t* ev);
}

// Protototipler
void handleMouseClick();
void handleRightClick();

// ===== PENCERE SÜRÜKLEME DURUMU =====
static int  wm_drag_idx    = -1;   // Sürüklenen pencere indisi (-1 = yok)
static int  wm_drag_ox     = 0;    // Fare - pencere x farkı
static int  wm_drag_oy     = 0;
static bool wm_click_used  = false; // Bu frame'de tıklama kullanıldı mı?

// ── USB Host Native (EspUsbHost Architecture) ──────────────────────────
#include "EspUsbHost.h"

// ── Çoklu Kaynak Girdi Durumu (Coprocessor + Dahili USB Host + BLE) ──
static volatile uint8_t native_mouse_buttons = 0; // bit 0 Sol, bit 1 Sağ, bit 2 Orta
static volatile uint8_t coproc_mouse_buttons = 0; // bit 0 Sol, bit 1 Sağ, bit 2 Orta
static volatile uint8_t ble_mouse_buttons    = 0; // bit 0 Sol, bit 1 Sağ, bit 2 Orta
volatile int doom_mouse_dx = 0;
volatile int doom_mouse_dy = 0;
volatile uint8_t doom_mouse_buttons = 0;

static bool native_keyboard_connected = false;
static bool native_mouse_connected    = false;
static bool coproc_keyboard_connected = false;
static bool coproc_mouse_connected    = false;

static inline void syncInputConnections() {
    keyboard_connected = (native_keyboard_connected || coproc_keyboard_connected || ble_connected);
    mouse_connected    = (native_mouse_connected || coproc_mouse_connected || ble_connected);
}

void initUSBHost() {
    logToFile("[USB] Native USB Host (EspUsbHost Engine) initializing (Pins 19/20, VBUS 21)...");

    // 1. Keyboard Callback
    usbHost.onKeyboard([](const EspUsbHostKeyboardEvent &ev) {
        if (ev.pressed) {
            heldKeys[ev.keycode] = true;
            lastKeyDownHID = ev.keycode;
            keyEventAvailable = true;
            native_keyboard_connected = true;
            syncInputConnections();
            lastKeyboardActivity = millis();
            onKeyboardEvent(ev.modifiers, ev.keycode);
        } else if (ev.released) {
            heldKeys[ev.keycode] = false;
            lastKeyUpHID = ev.keycode;
            keyEventAvailable = true;
        }
    });

    // 2. Mouse Callback
    usbHost.onMouse([](const EspUsbHostMouseEvent &ev) {
        onMouseEvent(ev.buttons, (int8_t)ev.x, (int8_t)ev.y, (int8_t)ev.wheel, (int8_t)ev.pan);
    });

    // 3. Gamepad Callback
    usbHost.onGamepad([](const EspUsbHostGamepadEvent &ev) {
        // Player 1 gamepad buttons
        gamepadButtons[0][0] = ev.dpadUp;
        gamepadButtons[0][1] = ev.dpadDown;
        gamepadButtons[0][2] = ev.dpadLeft;
        gamepadButtons[0][3] = ev.dpadRight;
        gamepadButtons[0][4] = ev.buttonA;       // X
        gamepadButtons[0][5] = ev.buttonY;       // TRIANGLE
        gamepadButtons[0][6] = ev.buttonB;       // CIRCLE
        gamepadButtons[0][7] = ev.buttonX;       // SQUARE
        gamepadButtons[0][8] = ev.buttonL1;
        gamepadButtons[0][9] = ev.buttonR1;
        gamepadButtons[0][10] = ev.buttonL2;
        gamepadButtons[0][11] = ev.buttonR2;
        gamepadButtons[0][12] = ev.buttonSelect;
        gamepadButtons[0][13] = ev.buttonStart;

        // Player 1 analog sticks (-128..127)
        gamepadAnalog[0][0] = ev.leftX;
        gamepadAnalog[0][1] = ev.leftY;
        gamepadAnalog[0][2] = ev.rightX;
        gamepadAnalog[0][3] = ev.rightY;

        // Map D-pad to heldKeys (Arrows)
        heldKeys[0x52] = ev.dpadUp;    // Up arrow
        heldKeys[0x51] = ev.dpadDown;  // Down arrow
        heldKeys[0x50] = ev.dpadLeft;  // Left arrow
        heldKeys[0x4F] = ev.dpadRight; // Right arrow

        // Action buttons to keys
        heldKeys[0x28] = (ev.buttonA || ev.buttonStart);  // Enter
        heldKeys[0x29] = ev.buttonY;                      // Escape
        heldKeys[0x2A] = ev.buttonB;                      // Backspace
        heldKeys[0x2C] = ev.buttonX;                      // Space
        heldKeys[0xE0] = (ev.buttonR1 || ev.buttonR2);    // Left Ctrl (Doom shoot)
        if (ev.buttonL1 || ev.buttonL2) heldKeys[0x2C] = true; // Space (Doom door open)

        if (ev.buttonA || ev.buttonB || ev.buttonX || ev.buttonY || ev.dpadUp || ev.dpadDown || ev.dpadLeft || ev.dpadRight) {
            keyEventAvailable = true;
        }

        // Analog stick navigation for desktop
        if (!showDoom) {
            int deadzone = 25;
            if (abs(ev.leftX) > deadzone || abs(ev.leftY) > deadzone) {
                int dx = (ev.leftX > 0) ? (ev.leftX - deadzone) : (ev.leftX + deadzone);
                int dy = (ev.leftY > 0) ? (ev.leftY - deadzone) : (ev.leftY + deadzone);
                usb_mouse_dx += dx / 16;
                usb_mouse_dy += dy / 16;
                lastMouseActivity = millis();
                mouse_connected = true;
            }
        }
    });

    // 4. Consumer / Media Keys Callback
    usbHost.onConsumerControl([](const EspUsbHostConsumerControlEvent &ev) {
        if (!ev.pressed) return;
        if (ev.usage == ESP_USB_HOST_CONSUMER_VOLUME_UP) {
            audioSetVolume(audioVolume + 5);
            desktopMessage = "Ses: %" + String(audioVolume);
            desktopNeedsRedraw = true;
        } else if (ev.usage == ESP_USB_HOST_CONSUMER_VOLUME_DOWN) {
            audioSetVolume(audioVolume - 5);
            desktopMessage = "Ses: %" + String(audioVolume);
            desktopNeedsRedraw = true;
        } else if (ev.usage == ESP_USB_HOST_CONSUMER_PLAY_PAUSE) {
            audioPause();
        }
    });

    // 5. Device Connection & Disconnection Notifications
    usbHost.onDeviceConnected([](const EspUsbHostDeviceInfo &info) {
        char buf[64];
        snprintf(buf, sizeof(buf), "[USB] Device connected (Addr %d, VID 0x%04X, PID 0x%04X)", info.address, info.vid, info.pid);
        logCat(LOG_INPUT, String(buf));
        logToFile(String(buf));
        desktopMessage = "USB Aygiti Baglandi";
        desktopNeedsRedraw = true;
    });

    usbHost.onDeviceDisconnected([](const EspUsbHostDeviceInfo &info) {
        logCat(LOG_INPUT, "[USB] Device disconnected.");
        logToFile("[USB] Device disconnected.");
        desktopMessage = "USB Aygiti Ayrildi";
        desktopNeedsRedraw = true;
        for (int i = 0; i < 256; i++) heldKeys[i] = false;
        native_mouse_buttons = 0;
        native_mouse_connected = false;
        native_keyboard_connected = false;
        syncInputConnections();
        uint8_t combined = coproc_mouse_buttons | ble_mouse_buttons;
        usb_left_button   = (combined & 0x01);
        usb_right_button  = (combined & 0x02);
        usb_middle_button = (combined & 0x04);
    });

    // 6. Launch EspUsbHost
    EspUsbHostConfig cfg;
    cfg.taskCore = 0;
    cfg.taskPriority = 5;
    cfg.taskStackSize = 6144;
#ifdef VBUS_ENABLE_PIN
    cfg.vbusPin = VBUS_ENABLE_PIN;
#else
    cfg.vbusPin = 21;
#endif
    cfg.enableVbus = true;

    if (usbHost.begin(cfg)) {
        logCat(LOG_INPUT, "[USB] Native EspUsbHost initialized successfully!");
        logToFile("[USB] Native EspUsbHost initialized successfully!");
    } else {
        logCat(LOG_INPUT, "[USB] Native EspUsbHost initialization FAILED.");
        logToFile("[USB] Native EspUsbHost initialization FAILED.");
    }
}


// ============================================================
// processUSBInput — Her loop iterasyonunda çağrılır
// ============================================================
// pumpBlockingViewerInputs — Bloklayıcı BMP / Video döngülerinde
// EyuMirror (UART+TCP), Leonardo Serial1, Native USB ve BLE
// girdilerini canlı tutar ve EyuMirror ekran karesini aktarır.
// ============================================================
void pumpBlockingViewerInputs(bool sendMirrorFrame) {
  // 1. EyuMirror gelen klavye/fare paketlerini oku (USB Serial + Wi-Fi TCP)
  eyuMirrorProcessIncoming();

  // 2. Arduino Leonardo Coprocessor UART paketlerini oku (Serial1: GPIO 3/46)
  static String viewerSerial1Buf = "";
  while (Serial1.available()) {
    char c = (char)Serial1.read();
    if (c == '\n') {
      viewerSerial1Buf.trim();
      if (viewerSerial1Buf.length() > 0) {
        if (viewerSerial1Buf.startsWith("UR,")) {
          lastUsbResponse = viewerSerial1Buf;
          usbResponseReady = true;
        } else {
          processSerialInput(viewerSerial1Buf);
        }
      }
      viewerSerial1Buf = "";
    } else if (c != '\r') {
      viewerSerial1Buf += c;
      if (viewerSerial1Buf.length() > 256) viewerSerial1Buf = "";
    }
  }

  // 3. Native USB OTG, BLE ve kuyruktaki tüm tuş/fare olaylarını işle
  processUSBInput();

  // 4. EyuMirror aktifse güncel BMP / Video karesini PC'ye gönder
  if (sendMirrorFrame && isEyuMirrorActive()) {
    eyuMirrorSendFrame();
  }
}

// ============================================================
void processUSBInput() {
  // === BUTON DURUM GÜNCELLEMESİ (Coprocessor + Native USB + BLE Birleşimi) ===
  prevLeftButton   = leftButton;
  prevRightButton  = rightButton;
  prevMiddleButton = middleButton;

  uint8_t combined = native_mouse_buttons | coproc_mouse_buttons | ble_mouse_buttons;
  leftButton   = (combined & 0x01) || usb_left_button;
  rightButton  = (combined & 0x02) || usb_right_button;
  middleButton = (combined & 0x04) || usb_middle_button;

  // === DOOM MODU: FARE DOOM MOTORUNA AKTARILIR (MASAÜSTÜ İŞLEMLERİ ASKIYA ALINIR) ===
  if (showDoom) {
    doom_mouse_buttons = (leftButton ? 1 : 0) | (rightButton ? 2 : 0) | (middleButton ? 4 : 0);
    if (usb_mouse_dx != 0 || usb_mouse_dy != 0) {
      doom_mouse_dx += usb_mouse_dx;
      doom_mouse_dy += usb_mouse_dy;
      usb_mouse_dx = 0;
      usb_mouse_dy = 0;
    }
    // Klavye tamponunu tüket (Shift + Backspace Doom çıkış kontrolü için)
    if (usb_keyboard_data_available) {
      String buf = "";
      if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        buf = usb_keyboard_buffer;
        usb_keyboard_buffer = "";
        usb_keyboard_data_available = false;
        xSemaphoreGiveRecursive(systemMutex);
      }
      if (buf.length() > 0) {
        int start = 0, end = buf.indexOf('\n');
        while (end != -1) {
          String k = buf.substring(start, end); k.trim();
          if (k.length() > 0) processKeyboardInput(k);
          start = end + 1;
          end = buf.indexOf('\n', start);
        }
        if (start < buf.length()) {
          String k = buf.substring(start); k.trim();
          if (k.length() > 0) processKeyboardInput(k);
        }
      }
    }
    return;
  }

  // === TAM EKRAN BMP / VIDEO GÖRÜNTÜLEYİCİ OVERRIDE ===
  // Masaüstü / EsDOS / File Manager fare ve klavye olaylarını bloke et,
  // tüm tuşları yalnızca görüntüleyici/video kontrolüne yönlendir.
  if (bmpPreviewActive || videoPlaying) {
    usb_mouse_dx = 0;
    usb_mouse_dy = 0;
    usb_mouse_wheel = 0;

    // BMP görüntüleyicide fare tıklaması da temiz çıkış yapsın
    if (bmpPreviewActive && !videoPlaying) {
      if ((leftButton && !prevLeftButton) || (rightButton && !prevRightButton)) {
        viewerExitRequested = true;
      }
    }

    if (usb_keyboard_data_available) {
      String buf = "";
      if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        buf = usb_keyboard_buffer;
        usb_keyboard_buffer = "";
        usb_keyboard_data_available = false;
        xSemaphoreGiveRecursive(systemMutex);
      }
      if (buf.length() > 0) {
        int start = 0, end = buf.indexOf('\n');
        while (end != -1) {
          String k = buf.substring(start, end); k.trim();
          if (k.length() > 0) processKeyboardInput(k);
          start = end + 1;
          end = buf.indexOf('\n', start);
        }
        if (start < buf.length()) {
          String k = buf.substring(start); k.trim();
          if (k.length() > 0) processKeyboardInput(k);
        }
      }
    }
    return;
  }

  // === FARE DELTA UYGULA (Dinamik Ekran Duyarlılığı & Alt-Piksel Akümülatörü) ===
  static float mouseSubX = 0.0f;
  static float mouseSubY = 0.0f;

  bool mouseMoved = (usb_mouse_dx != 0 || usb_mouse_dy != 0);
  if (mouseMoved) {
    // Ekrana göre dinamik hassasiyet:
    // Standart optik fareler yüksek DPI değerine sahiptir.
    // Dikey eksen (SCREEN_HEIGHT = 240px) yataya göre çok dar olduğundan,
    // yukarı-aşağı hareketler ekrana oranlanarak dinamik olarak frenlenir.
    // Alt-piksel akümülatörü sayesinde mikro hareketler kaybolmaz ve pürüzsüzleşir.
    float scaleX = (SCREEN_WIDTH <= 320) ? 0.60f : 0.85f;
    float scaleY = ((float)SCREEN_HEIGHT / 480.0f) * 0.35f;

    mouseSubX += (float)usb_mouse_dx * scaleX;
    mouseSubY += (float)usb_mouse_dy * scaleY;

    int moveX = (int)mouseSubX;
    int moveY = (int)mouseSubY;

    mouseSubX -= (float)moveX;
    mouseSubY -= (float)moveY;

    if (moveX != 0 || moveY != 0) {
      mouseX = constrain(mouseX + moveX, 0, SCREEN_WIDTH  - 1);
      mouseY = constrain(mouseY + moveY, 0, SCREEN_HEIGHT - 1);
    }

    usb_mouse_dx = 0;
    usb_mouse_dy = 0;
    lastMouseActivity = millis();
    if (externalAppNeedsRedrawOnMouseMove()) {
      desktopNeedsRedraw = true;
    }
    if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Browser") == 0) {
      if (handleWebBrowserMouseMove(windows[focusedWindowIndex], mouseX, mouseY)) {
        desktopNeedsRedraw = true;
      }
    } else if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "File Manager") == 0) {
      if (handleFileManagerMouseMove(windows[focusedWindowIndex], mouseX, mouseY)) {
        desktopNeedsRedraw = true;
      }
    }
    // Desktop modunda ikon hover güncellenmesi için full redraw
    // Menüde bunu renderMenu zaten yapıyor
    // File Manager context menu hover
    if (showFileManager && showFileMenu) {
      const int MW = 120, MH = 68;
      int mx = fmMenuX, my = fmMenuY;
      if (mx + MW > SCREEN_WIDTH) mx = SCREEN_WIDTH - MW;
      if (my + MH > SCREEN_HEIGHT) my = SCREEN_HEIGHT - MH;
      if (mouseX >= mx && mouseX <= mx + MW && mouseY >= my && mouseY <= my + MH) {
        int sel = (mouseY - my - 2) / 11;
        if (sel >= 0 && sel < 6 && sel != fmMenuSelection) {
          fmMenuSelection = sel;
          fileManagerNeedsRedraw = true;
        }
      }
    }

    // File Manager list hover selection (only if menu is NOT showing)
    if (showFileManager && !showFileMenu) {
      const int LIST_Y0 = 28, LINE_H = 10;
      if (mouseY >= LIST_Y0 && mouseY < SCREEN_HEIGHT - 12) {
        int clicked = (mouseY - LIST_Y0) / LINE_H;
        int maxVis = (SCREEN_HEIGHT - LIST_Y0 - 12) / LINE_H;
        int startIdx = max(0, selectedFile - maxVis + 1);
        if (selectedFile < startIdx) startIdx = selectedFile;
        int realIdx = startIdx + clicked;
        // Allow hover on ALL items (files and folders)
        if (realIdx >= 0 && realIdx < fileCount) {
          if (realIdx != fmHoverIndex) {
            fmHoverIndex = realIdx;
            fileManagerNeedsRedraw = true;
          }
        } else if (fmHoverIndex != -1) {
          fmHoverIndex = -1;
          fileManagerNeedsRedraw = true;
        }
      } else if (fmHoverIndex != -1) {
        fmHoverIndex = -1;
        fileManagerNeedsRedraw = true;
      }
    }
  }

  // === FARE TEKERLEĞİ (WHEEL) YÖNETİMİ ===
  if (usb_mouse_wheel != 0) {
    lastMouseActivity = millis();
    if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Logs") == 0) {
      extern int logsScrollOffset;
      if (usb_mouse_wheel > 0) logsScrollOffset += 2;
      else if (logsScrollOffset >= 2) logsScrollOffset -= 2;
      else logsScrollOffset = 0;
    } else if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Tasks") == 0) {
      if (usb_mouse_wheel > 0 && taskManagerScrollOffset > 0) taskManagerScrollOffset--;
      else if (usb_mouse_wheel < 0) taskManagerScrollOffset++;
    } else if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Market") == 0) {
      if (usb_mouse_wheel > 0 && marketScrollOffset > 0) marketScrollOffset--;
      else if (usb_mouse_wheel < 0) marketScrollOffset++;
    } else if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Browser") == 0) {
      handleWebBrowserWheel(usb_mouse_wheel);
    } else if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "File Manager") == 0) {
      handleFileManagerWheel(usb_mouse_wheel);
    } else if (focusedWindowIndex == -1 || windowCount == 0) {
      extern int desktopPage, getItemsPerPage(), getTotalDesktopPages();
      int totalPages = getTotalDesktopPages();
      if (totalPages > 1 && !mouseMoved) {
        static uint32_t lastDesktopPageWheel = 0;
        if (millis() - lastDesktopPageWheel > 280) {
          if (usb_mouse_wheel > 0 && desktopPage > 0) {
            desktopPage--;
            selectedDesktopIndex = desktopPage * getItemsPerPage();
            lastDesktopPageWheel = millis();
          } else if (usb_mouse_wheel < 0 && desktopPage < totalPages - 1) {
            desktopPage++;
            selectedDesktopIndex = desktopPage * getItemsPerPage();
            lastDesktopPageWheel = millis();
          }
        }
      }
    }
    usb_mouse_wheel = 0;
    desktopNeedsRedraw = true;
  }

  // === PENCERE SÜRÜKLEME (continuous, fillScreen YOK) ===
  if (leftButton && wm_drag_idx >= 0 && wm_drag_idx < windowCount) {
    Window &dw = windows[wm_drag_idx];
    int newX = constrain(mouseX - wm_drag_ox, 0, SCREEN_WIDTH  - dw.w);
    int newY = constrain(mouseY - wm_drag_oy, STATUS_BAR_HEIGHT, SCREEN_HEIGHT - 20);

    if (newX != dw.x || newY != dw.y) {
      // Eski konumu dirty rect olarak anında PSRAM/VGA üzerinden geri yükle (Hayalet temizleme)
      restoreDesktopRect(dw.x, dw.y, dw.w, dw.h);

      dw.prevX = dw.x;  dw.prevY = dw.y;
      dw.prevW = dw.w;  dw.prevH = dw.h;
      dw.x = newX;
      dw.y = newY;
      dw.needsRedraw = true;
      dw.dirtyRect   = true;   // fillScreen olmadan sadece pencere yenile
      // desktopNeedsRedraw YOK — fillScreen tetiklenmesin!
    }
  } else if (!leftButton) {
    if (wm_drag_idx >= 0) {
      // Drag bitti: tam ekran yenile (ghost temizle)
      desktopNeedsRedraw = true;
    }
    wm_drag_idx = -1;
  }

  // === BUTON KENAR ALGILAMA ===
  wm_click_used = false; // Bu frame'de tıklama kullanıldı mı?

  if (leftButton && !prevLeftButton)    handleMouseClick();

  if (middleButton && !prevMiddleButton) {
    if (inMenu)                        exitMenu();
    else if (showVirtualKeyboard)      closeVirtualKeyboard();
    else if (showFileManager) {
      // File Manager'da bir üst dizine çık (cd ..)
      extern void executeEsdosCommand(String cmd);
      executeEsdosCommand("cd ..");
      fileManagerNeedsRedraw = true;
    } else if (showEsdos) {
      // EsDOS tam ekran modunda bir üst dizine çık (cd ..)
      extern void executeEsdosCommand(String cmd);
      executeEsdosCommand("cd ..");
      esdosNeedsRedraw = true;
    } else if (focusedWindowIndex != -1) {
      // Eğer bir pencere odaklıysa ama özel bir app değilse kapat
      closeWindow(focusedWindowIndex);
    }
    desktopNeedsRedraw = true;
  }

  if (rightButton && !prevRightButton) {
    handleRightClick();
    desktopNeedsRedraw = true;
  }

  // === KLAVYE TAMPON İŞLEME ===
  if (usb_keyboard_data_available) {
    String buf = "";
    if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      buf = usb_keyboard_buffer;
      usb_keyboard_buffer = "";
      usb_keyboard_data_available = false;
      xSemaphoreGiveRecursive(systemMutex);
    }
    if (buf.length() > 0) {
      int start = 0, end = buf.indexOf('\n');
      while (end != -1) {
        String k = buf.substring(start, end); k.trim();
        if (k.length() > 0) processKeyboardInput(k);
        start = end + 1;
        end = buf.indexOf('\n', start);
      }
      String last = buf.substring(start); last.trim();
      if (last.length() > 0) processKeyboardInput(last);
    }
  }
}

// ── Event Handlers ──
void onMouseEvent(uint8_t buttons, int8_t x, int8_t y, int8_t wheel, int8_t horiz) {
    native_mouse_buttons = (buttons & 0x07);
    uint8_t combined = native_mouse_buttons | coproc_mouse_buttons | ble_mouse_buttons;
    usb_left_button   = (combined & 0x01);
    usb_right_button  = (combined & 0x02);
    usb_middle_button = (combined & 0x04);

    if (showDoom) {
        doom_mouse_dx += x;
        doom_mouse_dy += y;
        doom_mouse_buttons = combined & 0x07;
    } else {
        usb_mouse_dx += x;
        usb_mouse_dy += y;
        usb_mouse_wheel += wheel;
        if (wheel != 0) {
            desktopNeedsRedraw = true;
        }
    }
    native_mouse_connected = true;
    syncInputConnections();
    lastMouseActivity = millis();
}

void onKeyboardEvent(uint8_t modifiers, uint8_t key_code) {
    String kStr = "";
    
    // 1. Harfler (a-z / A-Z)
    if (key_code >= 0x04 && key_code <= 0x1D) {
        char c = 'a' + (key_code - 0x04);
        if (modifiers & 0x22) c = toupper(c); // Shift
        kStr = String(c);
    } 
    // 2. Rakamlar (1-9, 0)
    else if (key_code >= 0x1E && key_code <= 0x27) {
        bool shift = (modifiers & 0x22);
        const char digits[] = "1234567890";
        const char shiftDigits[] = "!@#$%^&*()";
        int idx = (key_code == 0x27) ? 9 : (key_code - 0x1E);
        kStr = String(shift ? shiftDigits[idx] : digits[idx]);
    }
    // 3. Özel Tuşlar
    else if (key_code == 0x28) kStr = "enter";
    else if (key_code == 0x29) kStr = "escape";
    else if (key_code == 0x2A) kStr = "backspace";
    else if (key_code == 0x2B) kStr = "tab";
    else if (key_code == 0x2C) kStr = "space";
    else if (key_code == 0x2D) kStr = (modifiers & 0x22) ? "_" : "-";
    else if (key_code == 0x2E) kStr = (modifiers & 0x22) ? "+" : "=";
    else if (key_code == 0x2F) kStr = (modifiers & 0x22) ? "{" : "[";
    else if (key_code == 0x30) kStr = (modifiers & 0x22) ? "}" : "]";
    else if (key_code == 0x31) kStr = (modifiers & 0x22) ? "|" : "\\";
    else if (key_code == 0x33) kStr = (modifiers & 0x22) ? ":" : ";";
    else if (key_code == 0x34) kStr = (modifiers & 0x22) ? "\"" : "'";
    else if (key_code == 0x36) kStr = (modifiers & 0x22) ? "<" : ",";
    else if (key_code == 0x37) kStr = (modifiers & 0x22) ? ">" : ".";
    else if (key_code == 0x38) kStr = (modifiers & 0x22) ? "?" : "/";
    else if (key_code == 0x4F) kStr = "right";
    else if (key_code == 0x50) kStr = "left";
    else if (key_code == 0x51) kStr = "down";
    else if (key_code == 0x52) kStr = "up";
    // 4. F Tuşları (F1-F12)
    else if (key_code >= 0x3A && key_code <= 0x45) {
        kStr = String("f") + String(key_code - 0x39);
    }
    
    heldKeys[key_code] = true;
    lastKeyDownHID = key_code;
    keyEventAvailable = true;
    coproc_keyboard_connected = true;
    syncInputConnections();
    lastKeyboardActivity = millis();

    if (kStr.length() > 0) {
        // EyuScript VM için tamponu doldur
        scriptKeyBuffer = kStr;
        scriptKeyAvailable = true;

        String finalBuffer = "";
        if (modifiers != 0) {
            finalBuffer = "MOD:0x" + String(modifiers, HEX) + ":" + kStr;
        } else {
            finalBuffer = kStr;
        }

        if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            usb_keyboard_buffer += finalBuffer + "\n";
            usb_keyboard_data_available = true;
            xSemaphoreGiveRecursive(systemMutex);
        }
    }
}

// ============================================================
// handleMouseClick — Sol tık dispatcher
// ============================================================
// Menü geometrisi SystemConfig.h içinden alınır

void handleMouseClick() {
  lastMouseActivity = millis();

  // --- Tam ekran modlar önce kontrol et ---
  if (showDoom)      return;        // Doom tam ekran — desktop tıklaması yok
  if (runningScript) return;        // Script aktif — tıklamayı yutma
  if (showEyuditor)  return;        // Editör tam ekran — mouse yok say
  if (showEsdos)     return;        // Terminal tam ekran — mouse yok say
  if (showFileManager) {
    // ── Sağ Tık Menüsü Kontrolü ──
    if (showFileMenu) {
      const int MW = 120, MH = 68;
      int mx = fmMenuX, my = fmMenuY;
      if (mx + MW > SCREEN_WIDTH) mx = SCREEN_WIDTH - MW;
      if (my + MH > SCREEN_HEIGHT) my = SCREEN_HEIGHT - MH;

      if (mouseX >= mx && mouseX <= mx + MW && mouseY >= my && mouseY <= my + MH) {
        int sel = (mouseY - my - 2) / 11;
        showFileMenu = false; // Önce menüyü kapat
        fileManagerNeedsRedraw = true;
        if (sel >= 0 && sel < 6) {
          fmMenuSelection = sel;
          switch(sel) {
            case 0: { // Aç / Gir
              ParsedKey pk; pk.isEnter = true; pk.normalizedKey = "\n";
              pk.printableChar = 0; pk.isEscape = pk.isBackspace = pk.isArrow = false;
              handleFileManagerInputKey(pk);
              break;
            }
            case 1: { // Düzenle
              if (fileCount > 0 && !fileList[selectedFile].startsWith("["))
                editFile(fileList[selectedFile]);
              break;
            }
            case 2: { // Yeniden Adlandır
              if (fileCount > 0 && !fileList[selectedFile].startsWith("[")) {
                fileSourcePath = fileList[selectedFile];
                renamingInput = fileList[selectedFile];
                renamingActive = true;
                fileMenuAction = "rename";
                desktopMessage = "Yeni ad: (Enter=onayla, ESC=iptal)";
              }
              break;
            }
            case 3: { // Kopyala
              if (fileCount > 0 && !fileList[selectedFile].startsWith("[")) {
                fileSourcePath = currentFilePath + fileList[selectedFile];
                renamingInput  = fileSourcePath;
                fileMenuAction = "copy_dest";
                desktopMessage = "Kopyala hedef: (Enter=kopyala, ESC=iptal)";
              }
              break;
            }
            case 4: { // Bilgi
              showFileMetadata(fileList[selectedFile].startsWith("[")
                ? fileList[selectedFile].substring(1, fileList[selectedFile].length()-1)
                : fileList[selectedFile]);
              break;
            }
            case 5: { // Sil
              if (fileCount > 0 && !fileList[selectedFile].startsWith("["))
                deleteFile(fileList[selectedFile]);
              break;
            }
          }
        }
        return;
      } else {
        showFileMenu = false; // Dışarı tıklandı
        fileManagerNeedsRedraw = true;
        return;
      }
    }

    // FM'de liste tıklaması
    const int LIST_Y0 = 28, LINE_H = 10;
    if (mouseY >= LIST_Y0 && mouseY < SCREEN_HEIGHT - 22) {
      int clicked = (mouseY - LIST_Y0) / LINE_H;
      int maxVis = (SCREEN_HEIGHT - LIST_Y0 - 22) / LINE_H;
      int startIdx = max(0, selectedFile - maxVis + 1);
      if (selectedFile < startIdx) startIdx = selectedFile;
      int realIdx = startIdx + clicked;
      if (realIdx >= 0 && realIdx < fileCount) {
        if (realIdx == selectedFile) {
          // Çift tık simülasyonu (veya tekrar tık) -> Aç
          ParsedKey pk; pk.isEnter = true; pk.normalizedKey = "\n";
          handleFileManagerInputKey(pk);
        } else {
          selectedFile = realIdx;
        }
        fileManagerNeedsRedraw = true;
      }
    }
    return;
  }

  // --- Menü bağlamı ---
  if (inMenu) {
    for (int i = 0; i < menuItemCount; i++) {
      int iy = MENU_ITEM_Y0 + i * MENU_ITEM_H;
      if (mouseX >= MENU_X + 4 && mouseX <= MENU_X + MENU_W - 4 &&
          mouseY >= iy - 4        && mouseY <= iy + 14) {
        menuSelection = i;
        handleMenuSelection();
        menuNeedsRedraw = true;
        return;
      }
    }
    return; // menü dışı tıklama → yok say
  }

  // --- Virtual keyboard bağlamı ---
  if (showVirtualKeyboard && !vkbActive) {
    handleVirtualKeyboardClick();
    return;
  }

  // --- Pencere yönetimi (z-sırası: üstteki önce) ---
  for (int i = windowCount - 1; i >= 0; i--) {
    Window &w = windows[i];

    // Başlık çubuğu kapatma butonu (yuvarlak kırmızı daire)
    int cx = w.x + w.w - 14, cy = w.y + 11;
    if (mouseX >= cx - 8 && mouseX <= cx + 8 &&
        mouseY >= cy - 8 && mouseY <= cy + 8) {
      closeWindow(i);
      desktopNeedsRedraw = true;
      wm_click_used = true;
      return;
    }

    // Maximize Button (only for Doom)
    if (strcmp(w.appName, "Doom") == 0) {
      int mx = cx - 18, my = cy;
      if (mouseX >= mx - 8 && mouseX <= mx + 8 &&
          mouseY >= my - 8 && mouseY <= my + 8) {
        // Fullscreen toggle disabled for PrBoom port
        desktopNeedsRedraw = true;
        wm_click_used = true;
        staticBackgroundDrawn = false;
        return;
      }
    }

    // Başlık çubuğuna tıklama → drag başlat
    if (mouseX >= w.x && mouseX <= w.x + w.w &&
        mouseY >= w.y && mouseY <= w.y + 22) {
      focusWindow(i);
      wm_drag_idx = i;
      wm_drag_ox  = mouseX - w.x;
      wm_drag_oy  = mouseY - w.y;
      wm_click_used = true;
      desktopNeedsRedraw = true;
      return;
    }

    // Pencere gövdesine tıklama → odakla
    if (mouseX >= w.x && mouseX <= w.x + w.w &&
        mouseY >= w.y && mouseY <= w.y + w.h) {
      focusWindow(i);
      
      // ── Uygulama Özel Tıklamaları ──
      // Tasks: Tab bar tıklama
      if (strcmp(w.appName, "Tasks") == 0) {
        int ox = w.x + 2, oy = w.y + 24;
        int tw = w.w - 4;
        // Tab bar is 18px high at top of content area (4 tabs: Tasks, Memory, Modules, Scripts)
        if (mouseY >= oy && mouseY <= oy + 18) {
          int tabW = tw / 4;
          if (tabW > 0) {
            int clicked = (mouseX - ox) / tabW;
            if (clicked >= 0 && clicked < 4) {
              taskManagerTabGlobal = clicked;
              taskManagerScrollOffset = 0;
            }
          }
          desktopNeedsRedraw = true;
          wm_click_used = true;
          return;
        }
      }
      if (strcmp(w.appName, "Doom") == 0) {
          event_m_t ev;
          ev.type = ev_keydown_m;
          ev.data1 = 0x80+0x1d; // Ctrl (Shoot)
          ev.data2 = 0;
          ev.data3 = 0;
          D_PostEvent(&ev);
          
          ev.type = ev_keyup_m;
          D_PostEvent(&ev);
          
          wm_click_used = true;
          desktopNeedsRedraw = true;
          return;
      }
      if (strcmp(w.appName, "Display") == 0) {
        int ox = w.x + 2, oy = w.y + 24, winW = w.w - 4;
        for (int i = 0; i < 5; i++) {
          int rx = ox + 15, ry = oy + 32 + i * 22;
          if (mouseX >= rx && mouseX <= rx + winW - 30 && mouseY >= ry && mouseY <= ry + 20) {
            changeResolution(i, useDoubleBuffering);
            desktopNeedsRedraw = true; return;
          }
        }
        int tx = ox + 15, ty = oy + w.h - 26 - 32;
        if (mouseX >= tx && mouseX <= tx + winW - 24 && mouseY >= ty && mouseY <= ty + 20) {
          useDoubleBuffering = !useDoubleBuffering;
          changeResolution(currentResolutionIndex, useDoubleBuffering);
          desktopNeedsRedraw = true; return;
        }
      } else if (strcmp(w.appName, "Services") == 0) {
        int ox = w.x + 2, oy = w.y + 24;
        if (mouseX >= ox + 20 && mouseX <= ox + 80 && mouseY >= oy + 40 && mouseY <= oy + 65) {
          toggleWifiService(!wifiServiceActive);
          desktopNeedsRedraw = true; return;
        }
        if (mouseX >= ox + 20 && mouseX <= ox + 80 && mouseY >= oy + 80 && mouseY <= oy + 105) {
          toggleBluetoothService(!btServiceActive);
          desktopNeedsRedraw = true; return;
        }
      } else if (strcmp(w.appName, "FTP") == 0) {
        int ox = w.x + 2, oy = w.y + 24;
        int innerW = w.w - 4;
        int btnW = (innerW - 16) / 2;
        int btnH = 22;
        int by = oy + 6 + 28 + 66; // oy + 100
        // Sol Buton: Başlat / Durdur
        if (mouseX >= ox + 4 && mouseX <= ox + 4 + btnW && mouseY >= by && mouseY <= by + btnH) {
          if (ftpRunning) stopFtpServer(); else startFtpServer();
          desktopNeedsRedraw = true; wm_click_used = true; return;
        }
        // Sağ Buton: Debug
        if (mouseX >= ox + 4 + btnW + 8 && mouseX <= ox + 4 + btnW * 2 + 8 && mouseY >= by && mouseY <= by + btnH) {
          ftpDebugMode = !ftpDebugMode;
          desktopNeedsRedraw = true; wm_click_used = true; return;
        }
      } else if (strcmp(w.appName, "Mirror") == 0 || strcmp(w.appName, "EyuMirror") == 0) {
        int ox = w.x + 2, oy = w.y + 24;
        int innerW = w.w - 4;
        int cardW = (innerW - 12) / 2;
        int by = oy + 6 + 26 + 50; // oy + 82
        // Sol Buton: UART
        if (mouseX >= ox + 8 && mouseX <= ox + 8 + cardW - 16 && mouseY >= by && mouseY <= by + 22) {
          if (isEyuMirrorSerialActive()) stopEyuMirror(); else startEyuMirror();
          desktopNeedsRedraw = true; wm_click_used = true; return;
        }
        // Sağ Buton: TCP
        int rightX = ox + 4 + cardW + 4;
        if (mouseX >= rightX + 6 && mouseX <= rightX + 6 + cardW - 16 && mouseY >= by && mouseY <= by + 22) {
          if (isEyuMirrorTcpActive() || isEyuMirrorTcpServerRunning()) stopEyuMirrorTcp(); else startEyuMirrorTcp();
          desktopNeedsRedraw = true; wm_click_used = true; return;
        }
      } else if (strcmp(w.appName, "Market") == 0) {
        handleMarketClick(mouseX, mouseY);
        desktopNeedsRedraw = true; return;
      } else if (strcmp(w.appName, "Browser") == 0) {
        handleWebBrowserClick(w, mouseX, mouseY);
        wm_click_used = true;
        desktopNeedsRedraw = true; return;
      } else if (strcmp(w.appName, "File Manager") == 0) {
        bool ctrlHeld  = heldKeys[0xE0] || heldKeys[0xE4];
        bool shiftHeld = heldKeys[0xE1] || heldKeys[0xE5];
        handleFileManagerClick(w, mouseX, mouseY, ctrlHeld, shiftHeld);
        wm_click_used = true;
        desktopNeedsRedraw = true; return;
      } else if (strcmp(w.appName, "Retro") == 0) {
        int ox = w.x + 2, oy = w.y + 24;
        extern int retroRomCount, retroSelectedRom;
        extern String retroRomPaths[16];
        extern void openRetro(String romPath);
        for (int r = 0; r < retroRomCount; r++) {
          int ry = oy + 42 + r * 20;
          if (mouseY >= ry && mouseY <= ry + 18) {
            retroSelectedRom = r;
            closeWindow(i);
            openRetro(retroRomPaths[r]);
            desktopNeedsRedraw = true;
            return;
          }
        }
      }

      desktopNeedsRedraw = true;
      wm_click_used = true;
      return;
    }
  }

  // --- Masaüstü ikonu tıklama ---
  if (!wm_click_used) {
    handleDesktopInput(ParsedKey{});
  }
}

// ============================================================
// parseKey — Ham girişi ParsedKey'e dönüştür
// ============================================================
ParsedKey parseKey(String rawKey) {
  ParsedKey pk;
  pk.normalizedKey = rawKey;
  pk.isCmd = false; pk.isCtrl = false; pk.isAlt = false; pk.isShift = false;

  String actualKey = rawKey;
  if (rawKey.startsWith("MOD:")) {
    int fc = rawKey.indexOf(':');
    int sc = rawKey.indexOf(':', fc + 1);
    if (fc != -1 && sc != -1) {
      String modStr = rawKey.substring(fc + 1, sc);
      uint8_t mods = (uint8_t)strtol(modStr.c_str(), NULL, 16);
      pk.isCtrl  = (mods & 0x11);
      pk.isShift = (mods & 0x22);
      pk.isAlt   = (mods & 0x44);
      pk.isCmd   = (mods & 0x88);
      actualKey  = rawKey.substring(sc + 1);
      pk.normalizedKey = actualKey;
    }
  }

  pk.isEnter     = (actualKey == "\n" || actualKey == "\r" || actualKey == "ENTER" || actualKey == "enter" || actualKey == "0x28");
  pk.isEscape    = (actualKey == "\e" || actualKey == "\033"|| actualKey == "ESCAPE" || actualKey == "escape" || actualKey == "0x29");
  pk.isBackspace = (actualKey == "\b" || actualKey == "BACKSPACE" || actualKey == "backspace" || actualKey == "0x2A" || actualKey == "0x2a");
  pk.isArrow     = false;
  pk.arrowDirection = -1;
  pk.printableChar  = 0;

  String checkKey = actualKey;
  checkKey.toLowerCase();

  // Özel Tuş Eşleşmeleri (HID Scan Codes + İsimler)
  if      (actualKey == "0x2B" || checkKey == "tab") { pk.normalizedKey = "\t"; }
  else if (checkKey == "up"   || actualKey == "0x52") { pk.isArrow = true; pk.arrowDirection = 0; pk.normalizedKey = "UP"; }
  else if (checkKey == "down" || actualKey == "0x51") { pk.isArrow = true; pk.arrowDirection = 1; pk.normalizedKey = "DOWN"; }
  else if (checkKey == "left" || actualKey == "0x50") { pk.isArrow = true; pk.arrowDirection = 2; pk.normalizedKey = "LEFT"; }
  else if (checkKey == "right"|| actualKey == "0x4F") { pk.isArrow = true; pk.arrowDirection = 3; pk.normalizedKey = "RIGHT"; }
  else if (checkKey == "home" || actualKey == "0x4A") { pk.normalizedKey = "HOME"; }
  else if (checkKey == "pgup" || checkKey == "pageup"   || actualKey == "0x4B") { pk.normalizedKey = "PGUP"; }
  else if (checkKey == "end"  || actualKey == "0x4D") { pk.normalizedKey = "END"; }
  else if (checkKey == "pgdn" || checkKey == "pagedown" || actualKey == "0x4E") { pk.normalizedKey = "PGDN"; }
  else if (checkKey == "del"  || checkKey == "delete"   || actualKey == "0x4C") { pk.normalizedKey = "DEL"; }
  else if (checkKey == "menu" || checkKey == "apps"     || actualKey == "0x65") { pk.normalizedKey = "MENU"; }
  else if (actualKey == "0x3A") { pk.normalizedKey = "F1"; }
  else if (actualKey == "0x3B") { pk.normalizedKey = "F2"; }
  else if (actualKey == "0x3C") { pk.normalizedKey = "F3"; }
  else if (actualKey == "0x3D") { pk.normalizedKey = "F4"; }
  else if (actualKey == "0x3E") { pk.normalizedKey = "F5"; }
  else if (actualKey == "0x3F") { pk.normalizedKey = "F6"; }
  else if (actualKey == "0x40") { pk.normalizedKey = "F7"; }
  else if (actualKey == "0x41") { pk.normalizedKey = "F8"; }
  else if (actualKey == "0x42") { pk.normalizedKey = "F9"; }
  else if (actualKey == "0x43") { pk.normalizedKey = "F10"; }
  else if (actualKey == "0x44") { pk.normalizedKey = "F11"; }
  else if (actualKey == "0x45") { pk.normalizedKey = "F12"; }
  else if (actualKey == "0x2C" || checkKey == "space" || actualKey == " ") { pk.normalizedKey = " "; pk.printableChar = ' '; }
  else if (actualKey == "\b")   { pk.normalizedKey = "BACKSPACE"; }
  else if (checkKey.startsWith("f") && checkKey.length() > 1 && isdigit(checkKey[1])) { pk.normalizedKey = actualKey; pk.normalizedKey.toUpperCase(); }
  else if (actualKey.length() == 1 && (uint8_t)actualKey[0] >= 32 && (uint8_t)actualKey[0] <= 126) {
    pk.printableChar = actualKey[0];
  }

  return pk;
}

// ============================================================
// processKeyboardInput — Aktif context'e klavye girdisi gönder
// ============================================================
void processKeyboardInput(String line) {
  ParsedKey pk = parseKey(line);
  lastKeyboardActivity = millis();

  // Abort waiting for driver flash
  if (inputDriverWaitingForFlash) {
    if (pk.isEscape) {
      inputDriverWaitingForFlash = false;
      inputDriverVerified = true; // Stop waiting
      desktopNeedsRedraw = true;
      return;
    }
  }

  // Shift + Backspace emergency exit for Doom
  if (showDoom) {
    bool isShiftPressed = (heldKeys[0xE1] || heldKeys[0xE5] || pk.isShift);
    bool isBackspacePressed = (heldKeys[0x2A] || pk.isBackspace);
    if (isShiftPressed && isBackspacePressed) {
      extern void closeDoom();
      closeDoom();
      return;
    }
    // Discard all OS-level shortcuts and window inputs when Doom is running.
    // Doom reads heldKeys directly on Core 0.
    return;
  }

  // Retro Game Boy engine bypass
  if (showRetro) {
    if (pk.isEscape || heldKeys[0x29]) {
      extern void closeRetro();
      closeRetro();
      return;
    }
    return;
  }

  // GSOD (Global Green Screen of Death) kontrolü
  if (systemInErrorState) {
    if (pk.normalizedKey == "m" || pk.normalizedKey == "M" || pk.printableChar == 'm' || pk.printableChar == 'M') {
      sdMode = (sdMode + 1) % 3;
      saveSettings();
      const char* modeNames[] = {"SPI", "SDMMC 1-Bit", "SDMMC 4-Bit"};
      char gBuf[128];
      snprintf(gBuf, sizeof(gBuf), "[GSOD-USB] SD Mode changed to: %s. Retrying...", modeNames[sdMode]);
      logToFile(String(gBuf));
      extern void retrySDCard();
      retrySDCard();
      showSystemError(gsodTitle, gsodMessage);
      return;
    }
    if (pk.normalizedKey == "r" || pk.normalizedKey == "R" || pk.normalizedKey == "0x15" || pk.printableChar == 'r' || pk.printableChar == 'R' || heldKeys[0x15]) {
      logToFile("[SYS] Restarting via R key...");
      delay(50);
      ESP.restart();
    }
    if (pk.isEscape || pk.normalizedKey == "escape" || heldKeys[0x29]) {
      showEsdos = true;
      currentApp = "EsDOS";
      extern bool esdosNeedsRedraw, desktopNeedsRedraw;
      esdosNeedsRedraw = true;
      desktopNeedsRedraw = true;
      systemInErrorState = false;
      return;
    }
  }

  if (pk.normalizedKey == "F12") { toggleSystemLogs(); return; }

  // Pencere yöneticisi kısayolları (Cmd+...)
  if (pk.isCmd) {
    if (pk.isArrow && focusedWindowIndex != -1) {
      Window &w = windows[focusedWindowIndex];
      if      (pk.arrowDirection == 2) { // Sol → sol yarıya yapıştır
        w.x = 0; w.y = STATUS_BAR_HEIGHT;
        w.w = SCREEN_WIDTH / 2; w.h = DESKTOP_HEIGHT;
      } else if (pk.arrowDirection == 3) { // Sağ → sağ yarıya yapıştır
        w.x = SCREEN_WIDTH / 2; w.y = STATUS_BAR_HEIGHT;
        w.w = SCREEN_WIDTH / 2; w.h = DESKTOP_HEIGHT;
      } else if (pk.arrowDirection == 0) { // Yukarı → tam ekran
        w.x = 0; w.y = STATUS_BAR_HEIGHT;
        w.w = SCREEN_WIDTH; w.h = DESKTOP_HEIGHT;
      } else { // Aşağı → ortala
        w.w = 280; w.h = 180;
        w.x = (SCREEN_WIDTH  - w.w) / 2;
        w.y = (SCREEN_HEIGHT - w.h) / 2;
      }
      w.needsRedraw = true;
      desktopNeedsRedraw = true;
      return;
    }
    if (pk.normalizedKey == "\t" || pk.normalizedKey == "0x2B") { cycleFocus(); return; }
    if (pk.normalizedKey == "w"  || pk.normalizedKey == "W") {
      if (focusedWindowIndex != -1) closeWindow(focusedWindowIndex);
      return;
    }
  }

  // Tam ekran Video / BMP Görüntüleyici tuş override (tüm kaynaklar: USB, EyuMirror, Leonardo, BLE)
  if (bmpPreviewActive || videoPlaying) {
    bool isEscOrQuit = pk.isEscape || pk.isBackspace ||
                       pk.normalizedKey == "escape" || pk.normalizedKey == "ESCAPE" ||
                       pk.normalizedKey == "0x29" ||
                       pk.normalizedKey == "q" || pk.normalizedKey == "Q" ||
                       pk.printableChar == 'q' || pk.printableChar == 'Q' ||
                       heldKeys[0x29];
    bool isPauseKey = pk.isEnter ||
                      pk.normalizedKey == " " || pk.normalizedKey == "space" ||
                      pk.normalizedKey == "SPACE" || pk.normalizedKey == "0x2C" ||
                      pk.normalizedKey == "p" || pk.normalizedKey == "P" ||
                      pk.printableChar == ' ' || pk.printableChar == 'p' || pk.printableChar == 'P' ||
                      heldKeys[0x2C];

    if (videoPlaying) {
      if (isEscOrQuit) {
        viewerExitRequested = true;
      } else if (isPauseKey) {
        viewerPauseToggleRequested = true;
      }
    } else {
      // BMP Görüntüleyici: ESC / Q / Backspace / Enter / Space ile çıkış
      if (isEscOrQuit || isPauseKey) {
        viewerExitRequested = true;
      }
    }
    return;
  }

  // EyuScript tam ekran modu çıkış kontrolü
  if (runningScript) {
    if (pk.isEscape || pk.normalizedKey == "escape" || heldKeys[0x29]) {
      runningScript = false;
      addEsdosOutput("--- Script durduruldu (ESC) ---");
      esdosNeedsRedraw = true;
      desktopNeedsRedraw = true;
    } else {
      if (pk.normalizedKey.length() > 0) {
        scriptKeyBuffer = pk.normalizedKey;
        scriptKeyAvailable = true;
      }
    }
    return;
  }

  // Bağlama göre dispatch
  if (showVirtualKeyboard) {
    handleVirtualKeyboardInput(pk);
  } else if (showEyuditor) {
    if (pk.isCtrl && (pk.normalizedKey == "s" || pk.normalizedKey == "S")) saveEyuditor();
    else if (pk.isCtrl && (pk.normalizedKey == "w" || pk.normalizedKey == "W")) {
      eyuditorWordWrap = !eyuditorWordWrap;
      saveSettings();
      eyuditorNeedsRedraw = true;
    }
    else handleEyuditorInputKey(pk);
  } else if (showFileManager) {
    handleFileManagerInputKey(pk);
  } else if (showEsdos) {
    handleEsdosInputKey(pk);
  } else if (focusedWindowIndex != -1) {
    String app = windows[focusedWindowIndex].appName;
    if (pk.isEscape) {
      if (handleExternalAppEscape(app)) return;
      if (app == "Browser" && handleWebBrowserEscape()) return;
      if (app == "File Manager" && handleFileManagerEscape()) return;
      closeWindow(focusedWindowIndex);
      return;
    }
    if      (handleExternalAppInputKey(app, pk)) { /* handled by external plugin */ }
    else if (app == "Eyuditor")     handleEyuditorInputKey(pk);

    else if (app == "esdos")        handleEsdosInputKey(pk);

    else if (app == "File Manager") handleFileManagerInputKey(pk);
    else if (app == "System Logs")  handleSystemLogsInput(pk);
    else if (app == "Display")      handleDisplayInputKey(pk);
    else if (app == "Tasks") {
      if (pk.normalizedKey == "\t" || pk.normalizedKey == "TAB" ||
          pk.normalizedKey == "RIGHT" || (pk.isArrow && pk.arrowDirection == 3)) {
        taskManagerTabGlobal = (taskManagerTabGlobal + 1) % 4;
        taskManagerScrollOffset = 0;
        desktopNeedsRedraw = true;
      } else if (pk.normalizedKey == "LEFT" || (pk.isArrow && pk.arrowDirection == 2)) {
        taskManagerTabGlobal = (taskManagerTabGlobal + 3) % 4;
        taskManagerScrollOffset = 0;
        desktopNeedsRedraw = true;
      } else if (pk.normalizedKey == "UP" || (pk.isArrow && pk.arrowDirection == 0)) {
        if (taskManagerScrollOffset > 0) taskManagerScrollOffset--;
        desktopNeedsRedraw = true;
      } else if (pk.normalizedKey == "DOWN" || (pk.isArrow && pk.arrowDirection == 1)) {
        taskManagerScrollOffset++;
        desktopNeedsRedraw = true;
      }
    }
    else if (app == "Doom")         handleDoomInput(pk);
    else if (app == "Market")       handleMarketInput(pk);
    else if (app == "Logs") {
      extern void handleLogsWindowInput(ParsedKey key);
      handleLogsWindowInput(pk);
    }
    else if (app == "Retro") {
      extern void handleRetroWindowInput(ParsedKey key);
      handleRetroWindowInput(pk);
    }
    else if (app == "Browser") {
      handleWebBrowserInputKey(pk);
    }
    else if (app == "FTP") {
      if (pk.normalizedKey == " " || pk.normalizedKey == "SPACE" || pk.normalizedKey == "ENTER") {
        if (ftpRunning) stopFtpServer(); else startFtpServer();
        desktopNeedsRedraw = true;
      } else if (pk.normalizedKey == "d" || pk.normalizedKey == "D") {
        ftpDebugMode = !ftpDebugMode;
        desktopNeedsRedraw = true;
      }
    }
    else if (app == "Mirror" || app == "EyuMirror") {
      if (pk.normalizedKey == "u" || pk.normalizedKey == "U") {
        if (isEyuMirrorSerialActive()) stopEyuMirror(); else startEyuMirror();
        desktopNeedsRedraw = true;
      } else if (pk.normalizedKey == "t" || pk.normalizedKey == "T") {
        if (isEyuMirrorTcpActive() || isEyuMirrorTcpServerRunning()) stopEyuMirrorTcp(); else startEyuMirrorTcp();
        desktopNeedsRedraw = true;
      } else if (pk.normalizedKey == " " || pk.normalizedKey == "SPACE" || pk.normalizedKey == "ENTER") {
        if (isEyuMirrorActive()) { stopEyuMirror(); stopEyuMirrorTcp(); }
        else { startEyuMirror(); startEyuMirrorTcp(); }
        desktopNeedsRedraw = true;
      }
    }
  } else if (inMenu) {
    handleMenuInput(pk, line);
  } else if (showBootMenu) {
    handleBootMenuInput(pk);
  } else {
    handleDesktopInput(pk);
  }
}

// ============================================================
// processSerialInput — UART'tan gelen Arduino Driver v4.7 protokolünü işle
//
//  Yeni Protokol (arduino_uart_keyboard.ino v4.7):
//    M,dx,dy          — Fare hareketi (birikmiş, 20ms'de bir gönderilir)
//    MB,N,S           — Mouse button  N=1(sol) 2(sağ) 4(orta), S=1(basıldı) 0(bırakıldı)
//    KD,mod,key,ascii — Tuş basıldı   (mod & key HEX, ascii decimal)
//    KU,mod,key,ascii — Tuş bırakıldı (şimdi sadece loglama; ileride key-up olayı için)
//    ST,CON,1/0       — Cihaz bağlandı/ayrıldı
//    SYS,BOOT_OK      — Arduino hazır
//    SYS,USB_ERR      — USB init hatası
// ============================================================
void processSerialInput(String line) {
  if (line.length() == 0) return;

  // ── Mutlak fare konumu: MA,x,y (EyuMirror) ──────────────────
  if (line.startsWith("MA,")) {
    int c1 = line.indexOf(',');
    int c2 = line.indexOf(',', c1 + 1);
    if (c1 != -1 && c2 != -1) {
      int mx = line.substring(c1 + 1, c2).toInt();
      int my = line.substring(c2 + 1).toInt();
      if (mx >= 0 && mx < SCREEN_WIDTH) mouseX = mx;
      if (my >= 0 && my < SCREEN_HEIGHT) mouseY = my;
      lastMouseActivity = millis();
      mouse_connected = true;
    }
    return;
  }

  // ── Fare hareketi: M,dx,dy veya M,dx,dy,wheel ─────────────────
  if (line.startsWith("M,")) {
    int c1 = line.indexOf(',');
    int c2 = line.indexOf(',', c1 + 1);
    if (c1 != -1 && c2 != -1) {
      int dx = line.substring(c1 + 1, c2).toInt();
      int c3 = line.indexOf(',', c2 + 1);
      int dy = (c3 != -1) ? line.substring(c2 + 1, c3).toInt() : line.substring(c2 + 1).toInt();
      if (c3 != -1) {
        int wheel = line.substring(c3 + 1).toInt();
        usb_mouse_wheel += wheel;
      }
      if (showDoom) {
        doom_mouse_dx += dx;
        doom_mouse_dy += dy;
      } else {
        usb_mouse_dx += dx;
        usb_mouse_dy += dy;
      }
      coproc_mouse_connected = true;
      syncInputConnections();
      lastMouseActivity = millis();
    }
    return;
  }

  // ── Fare tekerleği: MW,wheel ─────────────────────────────────
  if (line.startsWith("MW,")) {
    int c1 = line.indexOf(',');
    if (c1 != -1) {
      int wheel = line.substring(c1 + 1).toInt();
      usb_mouse_wheel += wheel;
      coproc_mouse_connected = true;
      syncInputConnections();
      lastMouseActivity = millis();
    }
    return;
  }

  // ── Fare butonu: MB,N,S  (N=1|2|4, S=0|1) ─────────────────
  // Yeni driver sayısal buton kodu kullanıyor (L/R/M yerine)
  if (line.startsWith("MB,")) {
    int c1 = line.indexOf(',');
    int c2 = line.indexOf(',', c1 + 1);
    if (c1 != -1 && c2 != -1) {
      int  btn   = line.substring(c1 + 1, c2).toInt(); // 1=sol 2=sağ 4=orta
      bool state = (line.substring(c2 + 1).toInt() == 1);

      if (state) {
        coproc_mouse_buttons |= (uint8_t)btn;
      } else {
        coproc_mouse_buttons &= ~((uint8_t)btn);
      }

      uint8_t combined = native_mouse_buttons | coproc_mouse_buttons | ble_mouse_buttons;
      usb_left_button   = (combined & 0x01);
      usb_right_button  = (combined & 0x02);
      usb_middle_button = (combined & 0x04);

      if (showDoom) {
        doom_mouse_buttons = combined & 0x07;
      }

      coproc_mouse_connected = true;
      syncInputConnections();
      lastMouseActivity = millis();
    }
    return;
  }

  // ── Tuş basıldı: KD,mod_hex,key_hex,ascii ─────────────────
  if (line.startsWith("KD,")) {
    // Format: KD,<mod_hex>,<key_hex>,<ascii_dec>
    // Örn:   KD,0,28,13   (mod=0, key=Enter 0x28, ascii=13)
    //        KD,22,4,65   (Shift+A: mod=0x22, key=0x04, ascii=65='A')
    int c1 = line.indexOf(',');         // KD|
    int c2 = line.indexOf(',', c1+1);   // mod|
    int c3 = line.indexOf(',', c2+1);   // key|
    if (c1 == -1 || c2 == -1 || c3 == -1) return;

    uint8_t mod   = (uint8_t)strtol(line.substring(c1+1, c2).c_str(), NULL, 16);
    uint8_t hid   = (uint8_t)strtol(line.substring(c2+1, c3).c_str(), NULL, 16);
    uint8_t ascii = (uint8_t)line.substring(c3+1).toInt();

    coproc_keyboard_connected = true;
    syncInputConnections();
    lastKeyboardActivity = millis();

    // Held-Keys Takibi
    heldKeys[hid] = true;
    lastKeyDownHID = hid;
    keyEventAvailable = true;

    // ASCII'yi ya da HID kodunu ParsedKey imzasına çevir
    // Yeni driver bize hem HID hem ASCII veriyor — ikisini kullan.
    String keyStr = "";

    // Öncelik 1: Özel tuşlar (HID kodu ile tespit)
    switch (hid) {
      case 0x28: keyStr = "enter"; break; // Enter
      case 0x29: keyStr = "escape"; break; // Escape
      case 0x2A: keyStr = "backspace"; break; // Backspace
      case 0x2B: keyStr = "tab"; break; // Tab
      case 0x4F: keyStr = "right"; break; // Sağ ok
      case 0x50: keyStr = "left"; break; // Sol ok
      case 0x51: keyStr = "down"; break; // Aşağı ok
      case 0x52: keyStr = "up"; break; // Yukarı ok
      case 0x3A: keyStr = "f1"; break; // F1
      case 0x3B: keyStr = "f2"; break; // F2
      case 0x3C: keyStr = "f3"; break; // F3
      case 0x3D: keyStr = "f4"; break; // F4
      case 0x3E: keyStr = "f5"; break; // F5
      case 0x3F: keyStr = "f6"; break; // F6
      case 0x40: keyStr = "f7"; break; // F7
      case 0x41: keyStr = "f8"; break; // F8
      case 0x42: keyStr = "f9"; break; // F9
      case 0x43: keyStr = "f10"; break; // F10
      case 0x44: keyStr = "f11"; break; // F11
      case 0x45: keyStr = "f12"; break; // F12
      case 0x49: keyStr = "insert"; break; // Insert
      case 0x4A: keyStr = "home"; break; // Home
      case 0x4B: keyStr = "pageup"; break; // Page Up
      case 0x4C: keyStr = "delete"; break; // Delete
      case 0x4D: keyStr = "end"; break; // End
      case 0x4E: keyStr = "pagedown"; break; // Page Down
      case 0x2C: keyStr = "space"; break; // Space
      default: break;
    }

    // Öncelik 2: ASCII yazdırılabilir karakter (32–126)
    if (keyStr.isEmpty() && ascii >= 32 && ascii <= 126) {
      keyStr = String((char)ascii);
    }

    if (keyStr.isEmpty()) return; // Tanınmayan tuş — yok say

    // GSOD (Hata Ekranı) Acil Tuş Kontrolü (Buffer beklemeden anında müdahale)
    if (systemInErrorState) {
      if (ascii == 'm' || ascii == 'M' || hid == 0x10) { // 'm' veya HID 0x10 (M key)
        sdMode = (sdMode + 1) % 3;
        saveSettings();
        const char* modeNames[] = {"SPI", "SDMMC 1-Bit", "SDMMC 4-Bit"};
        char gBuf[128];
        snprintf(gBuf, sizeof(gBuf), "[GSOD-UART] SD Mode changed to: %s. Retrying...", modeNames[sdMode]);
        logToFile(String(gBuf));
        extern void retrySDCard();
        retrySDCard();
        showSystemError(gsodTitle, gsodMessage);
        return;
      }
      if (ascii == 'r' || ascii == 'R' || hid == 0x15) { // 'r' veya HID 0x15 (R key)
        logToFile("[SYS] Emergency Restart via Leonardo R key...");
        delay(50);
        ESP.restart();
      }
      if (hid == 0x29 || ascii == 27) { // ESC key
        systemInErrorState = false;
        showEsdos = true;
        currentApp = "EsDOS";
        extern bool esdosNeedsRedraw, desktopNeedsRedraw;
        esdosNeedsRedraw = true;
        desktopNeedsRedraw = true;
        return;
      }
    }

    // Modifier öneki ekle (mevcut parseKey sistemi ile uyumlu)
    String finalLine = "";
    if (mod != 0) {
      finalLine = "MOD:0x";
      if (mod < 16) finalLine += "0";
      finalLine += String(mod, HEX) + ":" + keyStr;
    } else {
      finalLine = keyStr;
    }

    // Klavye tamponuna gönder (thread-safe)
    if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
      usb_keyboard_buffer += finalLine + "\n";
      usb_keyboard_data_available = true;
      xSemaphoreGiveRecursive(systemMutex);
    }
    return;
  }

  // ── Tuş bırakıldı: KU,mod,key,ascii ───────────────────────
  if (line.startsWith("KU,")) {
    int c1 = line.indexOf(',');
    int c2 = line.indexOf(',', c1+1);
    int c3 = line.indexOf(',', c2+1);
    if (c1 != -1 && c2 != -1 && c3 != -1) {
      uint8_t hid = (uint8_t)strtol(line.substring(c2+1, c3).c_str(), NULL, 16);
      heldKeys[hid] = false;
      lastKeyUpHID = hid;
      keyEventAvailable = true;
    }
    return;
  }

  // ── Gamepad butonu: GP,player,buttonName,state (state=0|1) ─────────────────
  if (line.startsWith("GP,")) {
    int c1 = line.indexOf(',');
    int c2 = line.indexOf(',', c1 + 1);
    int c3 = line.indexOf(',', c2 + 1);
    if (c1 != -1 && c2 != -1 && c3 != -1) {
      int player = line.substring(c1 + 1, c2).toInt();
      String btn = line.substring(c2 + 1, c3);
      bool state = (line.substring(c3 + 1).toInt() == 1);
      
      int playerIdx = player - 1;
      if (playerIdx >= 0 && playerIdx < 2) {
        int btnIdx = -1;
        if      (btn == "UP")       btnIdx = 0;
        else if (btn == "DOWN")     btnIdx = 1;
        else if (btn == "LEFT")     btnIdx = 2;
        else if (btn == "RIGHT")    btnIdx = 3;
        else if (btn == "X")        btnIdx = 4;
        else if (btn == "TRIANGLE") btnIdx = 5;
        else if (btn == "CIRCLE")   btnIdx = 6;
        else if (btn == "SQUARE")   btnIdx = 7;
        else if (btn == "L1")       btnIdx = 8;
        else if (btn == "R1")       btnIdx = 9;
        else if (btn == "L2")       btnIdx = 10;
        else if (btn == "R2")       btnIdx = 11;
        else if (btn == "SELECT")   btnIdx = 12;
        else if (btn == "START")    btnIdx = 13;
        
        if (btnIdx >= 0 && btnIdx < 14) {
          gamepadButtons[playerIdx][btnIdx] = state;
        }
      }
      
      if (player == 1) {
        uint8_t hid = 0;
        String keyStr = "";
        
        if (btn == "UP")         { hid = 0x52; keyStr = "UP"; }
        else if (btn == "DOWN")  { hid = 0x51; keyStr = "DOWN"; }
        else if (btn == "LEFT")  { hid = 0x50; keyStr = "LEFT"; }
        else if (btn == "RIGHT") { hid = 0x4F; keyStr = "RIGHT"; }
        else if (btn == "X")     { hid = 0x28; keyStr = "0x28"; } // Enter
        else if (btn == "TRIANGLE"){ hid = 0x29; keyStr = "0x29"; } // Escape
        else if (btn == "CIRCLE") { hid = 0x2A; keyStr = "0x2A"; } // Backspace
        else if (btn == "SQUARE") { hid = 0x2C; keyStr = "0x2C"; } // Space
        else if (btn == "SELECT") { hid = 0x2B; keyStr = "0x2B"; } // Tab
        else if (btn == "START")  { hid = 0x28; keyStr = "0x28"; } // Enter
        else if (btn == "R1" || btn == "R2") { hid = 0xE0; keyStr = ""; } // Left Ctrl (Shoot in Doom)
        else if (btn == "L1" || btn == "L2") { hid = 0x2C; keyStr = " "; } // Space (Open doors / Use)
        
        if (hid != 0) {
          heldKeys[hid] = state;
          if (state) {
            lastKeyDownHID = hid;
          } else {
            lastKeyUpHID = hid;
          }
          keyEventAvailable = true;
          
          if (state && keyStr.length() > 0) {
            processKeyboardInput(keyStr);
          }
        }
      }
    }
    return;
  }

  // ── Gamepad analog çubukları: GPA,player,LX,LY,RX,RY ─────────────────
  if (line.startsWith("GPA,")) {
    int c1 = line.indexOf(',');
    int c2 = line.indexOf(',', c1 + 1);
    int c3 = line.indexOf(',', c2 + 1);
    int c4 = line.indexOf(',', c3 + 1);
    int c5 = line.indexOf(',', c4 + 1);
    if (c1 != -1 && c2 != -1 && c3 != -1 && c4 != -1 && c5 != -1) {
      int player = line.substring(c1 + 1, c2).toInt();
      int lx = line.substring(c2 + 1, c3).toInt();
      int ly = line.substring(c3 + 1, c4).toInt();
      int rx = line.substring(c4 + 1, c5).toInt();
      int ry = line.substring(c5 + 1).toInt();
      
      int playerIdx = player - 1;
      if (playerIdx >= 0 && playerIdx < 2) {
        gamepadAnalog[playerIdx][0] = lx;
        gamepadAnalog[playerIdx][1] = ly;
        gamepadAnalog[playerIdx][2] = rx;
        gamepadAnalog[playerIdx][3] = ry;
      }
      
      if (player == 1) {
        int activeLX = 0;
        int activeLY = 0;
        
        if (analogStickPreference == 0) { // Auto/Left with Right Backup
          activeLX = lx;
          activeLY = ly;
          int deadzone = 25;
          if (abs(rx) > deadzone || abs(ry) > deadzone) {
            activeLX = rx;
            activeLY = ry;
          }
        } 
        else if (analogStickPreference == 1) { // Force Right Stick
          activeLX = rx;
          activeLY = ry;
        } 
        // if analogStickPreference == 2 (Disabled), activeLX and activeLY remain 0

        if (showDoom) {
          int moveY = activeLY;
          int moveX = activeLX;

          // Walk forward/backward
          if (moveY < -40) {
            if (!heldKeys[0x52]) { heldKeys[0x52] = true; keyEventAvailable = true; }
            heldKeys[0x51] = false;
          } else if (moveY > 40) {
            if (!heldKeys[0x51]) { heldKeys[0x51] = true; keyEventAvailable = true; }
            heldKeys[0x52] = false;
          } else {
            if (heldKeys[0x52]) { heldKeys[0x52] = false; keyEventAvailable = true; }
            if (heldKeys[0x51]) { heldKeys[0x51] = false; keyEventAvailable = true; }
          }
          
          // Turn left/right
          if (moveX < -40) {
            if (!heldKeys[0x50]) { heldKeys[0x50] = true; keyEventAvailable = true; }
            heldKeys[0x4F] = false;
          } else if (moveX > 40) {
            if (!heldKeys[0x4F]) { heldKeys[0x4F] = true; keyEventAvailable = true; }
            heldKeys[0x50] = false;
          } else {
            if (heldKeys[0x50]) { heldKeys[0x50] = false; keyEventAvailable = true; }
            if (heldKeys[0x4F]) { heldKeys[0x4F] = false; keyEventAvailable = true; }
          }
        } else {
          // Desktop/Menu navigation
          int deadzone = 25;
          if (abs(activeLX) > deadzone || abs(activeLY) > deadzone) {
            int dx = (activeLX > 0) ? (activeLX - deadzone) : (activeLX + deadzone);
            int dy = (activeLY > 0) ? (activeLY - deadzone) : (activeLY + deadzone);
            usb_mouse_dx += dx / 16;
            usb_mouse_dy += dy / 16;
            lastMouseActivity = millis();
            mouse_connected = true;
          }
        }
      }
    }
    return;
  }

  // ── Cihaz bağlantı durumu: ST,CON, ST,KBD, ST,MSE ────────
  if (line.startsWith("ST,KBD,")) {
    bool connected = line.endsWith("1");
    coproc_keyboard_connected = connected;
    syncInputConnections();
    logToFile(connected ? "[Coprocessor] Klavye Baglandi" : "[Coprocessor] Klavye Ayrildi");
    if (connected) {
      uint32_t pink = statusLED.Color(255, 20, 147); // Pink/Pembe
      blinkStatusLED(pink, 1, 150); // 1 kere Pembe Blink
    }
    return;
  }

  if (line.startsWith("ST,MSE,")) {
    bool connected = line.endsWith("1");
    coproc_mouse_connected = connected;
    if (!connected) {
      coproc_mouse_buttons = 0;
      uint8_t combined = native_mouse_buttons | ble_mouse_buttons;
      usb_left_button   = (combined & 0x01);
      usb_right_button  = (combined & 0x02);
      usb_middle_button = (combined & 0x04);
    }
    syncInputConnections();
    logToFile(connected ? "[Coprocessor] Mouse Baglandi" : "[Coprocessor] Mouse Ayrildi");
    if (connected) {
      uint32_t pink = statusLED.Color(255, 20, 147); // Pink/Pembe
      blinkStatusLED(pink, 2, 150); // 2 kere Pembe Blink
    }
    return;
  }

  if (line.startsWith("ST,CON,")) {
    bool connected = (line.endsWith("1"));
    coproc_mouse_connected    = connected;
    coproc_keyboard_connected = connected;
    if (!connected) {
      coproc_mouse_buttons = 0;
      uint8_t combined = native_mouse_buttons | ble_mouse_buttons;
      usb_left_button   = (combined & 0x01);
      usb_right_button  = (combined & 0x02);
      usb_middle_button = (combined & 0x04);
    }
    syncInputConnections();
    logToFile(connected ? "[Coprocessor] HID Cihaz Baglandi" : "[Coprocessor] HID Cihaz Ayrildi");
    return;
  }

  // ── Sistem mesajları: SYS,* ───────────────────────────────
  if (line.startsWith("SYS,")) {
    String msg = line.substring(4);
    if (msg.startsWith("DRV:")) {
      String drv = msg.substring(4);
      if (drv == "NORMAL") currentInputDriver = 0;
      else if (drv == "CONTROLLER") currentInputDriver = 1;
      else if (drv == "BTDONGLE") currentInputDriver = 2;
      
      Serial1.println("SYS,ACK");
      if (!inputDriverVerified) {
        inputDriverVerified = true;
        inputDriverWaitingForFlash = false;
        logToFile("[USB] Handshake OK: " + drv);
      }
    }

    else if (msg == "PONG") {
      // Kalp atışı cevabı alındı
    } else if (msg == "BOOT_OK") {
      logToFile("[USB] Arduino Driver hazir (" USB_DRIVER_VERSION ")");
      mouse_connected    = false; // Henüz cihaz yok, ST,CON bekle
      keyboard_connected = false;
    } else if (msg == "USB_ERR") {
      logToFile("[USB] Arduino USB Init Hatasi!");
    } else {
      logToFile("[USB] SYS: " + msg);
    }
    return;
  }

  // ── Bilinmeyen paket — debug loguna yaz ──────────────────
  // logToFile("[UART?] " + line);
}


// handleRightClick — Sağ tık dispatcher
void handleRightClick() {
  lastMouseActivity = millis();
  if (showDoom) return;

  // Pencere içi sağ tık (ör. taşınabilir File Manager)
  for (int i = windowCount - 1; i >= 0; i--) {
    Window &w = windows[i];
    if (w.minimized) continue;
    if (mouseX >= w.x && mouseX <= w.x + w.w && mouseY >= w.y && mouseY <= w.y + w.h) {
      focusWindow(i);
      if (strcmp(w.appName, "File Manager") == 0) {
        handleFileManagerRightClick(w, mouseX, mouseY);
        desktopNeedsRedraw = true;
        return;
      }
      return;
    }
  }

  if (showFileManager) {
    const int LIST_Y0 = 28, LINE_H = 10;
    if (mouseY >= LIST_Y0 && mouseY < SCREEN_HEIGHT - 22) {
      int clicked = (mouseY - LIST_Y0) / LINE_H;
      int maxVis = (SCREEN_HEIGHT - LIST_Y0 - 22) / LINE_H;
      int startIdx = max(0, selectedFile - maxVis + 1);
      if (selectedFile < startIdx) startIdx = selectedFile;
      int realIdx = startIdx + clicked;
      
      if (realIdx >= 0 && realIdx < fileCount) {
        selectedFile = realIdx; // Sağ tıkladığında seç
        fmHoverIndex = realIdx;
        fmMenuX = mouseX;
        fmMenuY = mouseY;
        fmMenuSelection = 0; 
        showFileMenu = true;
        fileManagerNeedsRedraw = true;
      }
    } else {
      // Liste dışına sağ tık: menüyü kapat
      if (showFileMenu) { showFileMenu = false; fileManagerNeedsRedraw = true; }
    }
  }
  
  // Desktop sağ tık menüsü
  else if (!inMenu) {
    enterMenu("Main");
    desktopNeedsRedraw = true;
  }
}

// updateCursorArea — Ghost temizlemek için eski fare konumunu saklar
void updateCursorArea() {
  prevMouseX = mouseX;
  prevMouseY = mouseY;
}
