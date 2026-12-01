#include "Globals.h"
#include "EyuMirrorService.h"
#include "SysProfiler.h"
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>


void drawSplashScreen() {
  videodisplay.clear(COLOR_BACKGROUND);
  int logoX = (SCREEN_WIDTH - 100) / 2;
  int logoY = max(8, SCREEN_HEIGHT / 2 - 78);
  drawEmbeddedBootLogo(logoX, logoY);
  videodisplay.setCursor(SCREEN_WIDTH / 2 - 36, logoY + 112);
  videodisplay.setTextColor(COLOR_TITLE); videodisplay.print(EYUDIOS_SHORT_NAME);
  videodisplay.setCursor(max(10, SCREEN_WIDTH / 2 - (int)splashMessage.length() * 3), logoY + 128);
  videodisplay.setTextColor(COLOR_TEXT); videodisplay.print(splashMessage.c_str());
  videodisplay.show();
}

void showSystemError(String title, String message) {
  // Serial Log
  Serial.println("\n\n!!! EYUDIOS SISTEM HATASI (GSOD) !!!");
  Serial.println("Hata Basligi: " + title);
  Serial.println("Hata Mesaji:  " + message);
  Serial.println("-------------------------------------\n");

  // State Management
  gsodTitle = title;
  gsodMessage = message;
  systemInErrorState = true;
  runningScript = false;
  bmpPreviewActive = false;
  showEyuditor = false;
  showFileManager = false;

  // Tuş takılmasını önlemek için tüm basılı tuş durumlarını ve HID tamponlarını temizle
  lastKeyDownHID = 0;
  lastKeyUpHID = 0;
  keyEventAvailable = false;
  scriptKeyAvailable = false;
  scriptKeyBuffer = "";
  memset((void*)heldKeys, 0, sizeof(heldKeys));

  // Deadlock Recovery: Force release mutex several times if we were holding it
  if (systemMutex) {
    for (int i = 0; i < 5; i++) xSemaphoreGiveRecursive(systemMutex);
    
    // Now take it properly for drawing
    if (xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
      uint16_t green = videodisplay.RGB(0, 100, 0);
      uint16_t darkgreen = videodisplay.RGB(0, 60, 0);
      uint16_t white = videodisplay.RGB(255, 255, 255);
      uint16_t cyan = videodisplay.RGB(0, 255, 255);
      uint16_t brightRed = videodisplay.RGB(255, 60, 60);
      uint16_t darkRed = videodisplay.RGB(80, 0, 0);
      
      videodisplay.fillScreen(green);
      videodisplay.fillRect(0, 0, SCREEN_WIDTH, 30, darkgreen);
      
      videodisplay.setTextSize(2);
      videodisplay.setTextColor(white);
      videodisplay.setCursor(10, 8);
      videodisplay.print(title.c_str());
      
      videodisplay.setTextSize(1);
      videodisplay.setCursor(10, 42);
      videodisplay.println("EyudiOS bir sorunla karsilasti ve durduruldu.");
      videodisplay.println("Eger bu hata ekranini ilk kez goruyorsaniz, cihazinizi resetleyin.");
      videodisplay.println("");
      videodisplay.println("Teknik Bilgi:");
      videodisplay.setTextColor(cyan);
      videodisplay.println(message.c_str());
      if (gsodErrorLineNum > 0) {
        videodisplay.printf("Hatali Satir Numarasi: %d\n", gsodErrorLineNum);
      }
      videodisplay.println("");

      // 🛑 HATALI KOD SATIRINI KIRMIZI KUTU İÇERİSİNDE VURGULA
      if (gsodCodeLine.length() > 0) {
        videodisplay.setTextColor(white);
        videodisplay.println("Hatali Kodu Iceren Satir:");
        int curY = videodisplay.getCursorY() + 2;
        videodisplay.fillRect(10, curY, SCREEN_WIDTH - 20, 22, darkRed);
        videodisplay.drawRect(10, curY, SCREEN_WIDTH - 20, 22, brightRed);
        videodisplay.setCursor(16, curY + 6);
        videodisplay.setTextColor(brightRed);
        videodisplay.printf("L%d: %s", gsodErrorLineNum, gsodCodeLine.c_str());
        videodisplay.setCursor(10, curY + 28);
      }

      videodisplay.setTextColor(white);
      videodisplay.println("-----------------------------------------------------");
      videodisplay.println("Reboot: [R]  |  EsDOS: [ESC]");
      const char* modeNames[] = {"SPI", "SDMMC 1-Bit", "SDMMC 4-Bit"};
      videodisplay.printf("SD Modu Degistir [M]: Su anki mod -> %s\n", modeNames[sdMode]);
      
      videodisplay.show();
      xSemaphoreGiveRecursive(systemMutex);
    }
  }

  // Wait with WDT reset loop - AGGRESSIVE KEYBOARD LISTEN
  while(systemInErrorState) {
    esp_task_wdt_reset();
    
    // USB Host Klavyeyi Dinle
    processUSBInput();
    
    // Arduino Leonardo (Serial1: GPIO 3/46) UART Portunu Dinle
    static String s1Buffer = "";
    while (Serial1.available()) {
      char c = Serial1.read();
      if (c == '\n') {
        s1Buffer.trim();
        if (s1Buffer.length() > 0) {
          processSerialInput(s1Buffer);
        }
        s1Buffer = "";
      } else if (c != '\r') {
        s1Buffer += c;
        if (s1Buffer.length() > 256) s1Buffer = "";
      }
    }

    // Klavye Tamponunu İşle (GSOD ekranındayken de tuşları yakalamak için)
    if (usb_keyboard_data_available) {
      String buf = "";
      if (systemMutex && xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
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
    
    // Seri Port (UART Debug) Klavyeyi Dinle - TAMPONSUZ ACİL DURUM KONTROLÜ
    if (Serial.available()) {
      int c = Serial.read();
      if (c == 'r' || c == 'R') {
        logToFile("[SYS] Emergency Restarting...");
        delay(100);
        ESP.restart();
      }
      if (c == 'm' || c == 'M') {
        sdMode = (sdMode + 1) % 3;
        saveSettings();
        const char* modeNames[] = {"SPI", "SDMMC 1-Bit", "SDMMC 4-Bit"};
        char gBuf[128];
        snprintf(gBuf, sizeof(gBuf), "[GSOD] SD Mode changed to: %s. Retrying...", modeNames[sdMode]);
        logToFile(String(gBuf));
        retrySDCard();
        // Redraw GSOD Screen
        showSystemError(title, message);
        return;
      }
      if (c == 27) { // ESC - EsDOS'a Acil Dönüş
        systemInErrorState = false;
        showEsdos = true;
        currentApp = "EsDOS";
        break;
      }
      // Diğer karakterler için normal süreci işlet (Buffer üzerinden)
      if (c != -1) {
          String sLine = String((char)c);
          if (Serial.available()) sLine += Serial.readStringUntil('\n');
          processSerialInput(sLine);
      }
    }
    
    vTaskDelay(pdMS_TO_TICKS(10)); // Daha hızlı tepki için 10ms
  }
  systemInErrorState = false;
}

void drawBootMenu() {
  videodisplay.clear(COLOR_BACKGROUND);
  if (SCREEN_WIDTH >= 400) {
    drawEmbeddedBootLogo(SCREEN_WIDTH - 112, 36);
  }
  videodisplay.setCursor(40, 40); videodisplay.setTextColor(COLOR_TITLE); videodisplay.print("Boot Menu");
  for (int i = 0; i < bootMenuCount; i++) {
    int y = 70 + i * 20; if (i == bootMenuSelection) { videodisplay.fillRect(35, y - 2, 250, 18, COLOR_ICON_BG); drawRect(35, y - 2, 250, 18, COLOR_ICON_SELECTED_BORDER); }
    videodisplay.setCursor(40, y); videodisplay.setTextColor(COLOR_TEXT); videodisplay.print(bootMenuItems[i].c_str());
  }
}

// Menu geometry taken from SystemConfig.h macros

void drawMenu() {
  // Background panel
  videodisplay.fillRoundRect(MENU_X, MENU_Y, MENU_W, MENU_H, 8, videodisplay.RGB(12,15,28));
  videodisplay.drawRoundRect(MENU_X, MENU_Y, MENU_W, MENU_H, 8, videodisplay.RGB(0,150,220));
  // Header bar
  videodisplay.fillRoundRect(MENU_X+1, MENU_Y+1, MENU_W-2, 26, 8, videodisplay.RGB(15,22,50));
  videodisplay.line(MENU_X, MENU_Y+27, MENU_X+MENU_W-1, MENU_Y+27, videodisplay.RGB(0,120,180));
  // Title
  videodisplay.setFont(NULL);
  videodisplay.setTextSize(1);
  videodisplay.setTextColor(videodisplay.RGB(0,200,255));
  videodisplay.setCursor(MENU_X + 12, MENU_Y + 9);
  videodisplay.print(sysCurrentMenu.c_str());
  // Close hint (top-right)
  videodisplay.setTextColor(videodisplay.RGB(100,110,140));
  videodisplay.setCursor(MENU_X + MENU_W - 38, MENU_Y + 9);
  videodisplay.print("[Mid=Back]");

  // Items
  for (int i = 0; i < menuItemCount; i++) {
    int iy = MENU_ITEM_Y0 + i * MENU_ITEM_H;
    bool sel = (i == menuSelection);
    bool hov = (mouseX >= MENU_X+4 && mouseX <= MENU_X+MENU_W-4 &&
                mouseY >= iy-4 && mouseY <= iy+14);
    if (sel) {
      videodisplay.fillRoundRect(MENU_X+4, iy-4, MENU_W-8, 20, 4, videodisplay.RGB(0,100,180));
      videodisplay.setTextColor(videodisplay.RGB(255,255,255));
    } else if (hov) {
      videodisplay.fillRoundRect(MENU_X+4, iy-4, MENU_W-8, 20, 4, videodisplay.RGB(20,30,55));
      videodisplay.setTextColor(videodisplay.RGB(0,200,255));
    } else {
      videodisplay.fillRoundRect(MENU_X+4, iy-4, MENU_W-8, 20, 4, videodisplay.RGB(8,10,18));
      videodisplay.setTextColor(videodisplay.RGB(180,190,220));
    }
    // Arrow indicator for selected
    if (sel) {
      videodisplay.setCursor(MENU_X+8, iy);
      videodisplay.print(">");
    }
    videodisplay.setCursor(MENU_X + 22, iy);
    videodisplay.print(menuItems[i].c_str());
  }
}


void drawVirtualKeyboard() {
  int kw = min(300, SCREEN_WIDTH - 10);
  int kh = 130;
  int kx = (SCREEN_WIDTH - kw) / 2;
  int ky = SCREEN_HEIGHT - kh - 10;
  videodisplay.fillRect(kx, ky, kw, kh, COLOR_STATUS_BAR); drawRect(kx, ky, kw, kh, COLOR_ICON_BORDER);
  videodisplay.setCursor(kx + 5, ky + 5); videodisplay.setTextColor(COLOR_TITLE); videodisplay.print(vkbTitle.c_str());
  videodisplay.fillRect(kx + 5, ky + 20, kw - 10, 20, COLOR_BACKGROUND); videodisplay.setCursor(kx + 10, ky + 25); videodisplay.setTextColor(COLOR_TEXT); videodisplay.print(keyboardInput.c_str());
  for (int r = 0; r < 5; r++) {
    for (int c = 0; c < keyboardRowLengths[r]; c++) {
      int x = kx + 5 + c * 25, y = ky + 45 + r * 15;
      if (r == keyboardSelectedRow && c == keyboardSelectedCol) videodisplay.setTextColor(COLOR_ICON_HOVER); else videodisplay.setTextColor(COLOR_TEXT);
      if (r < 4) { char ch = keyboardKeyRows[r][c]; if (keyboardShift) ch = toupper(ch); videodisplay.setCursor(x, y); char s[2] = {ch, 0}; videodisplay.print(s); }
      else {
        videodisplay.setCursor(x, y);
        if (c == 0) videodisplay.print("SH"); else if (c == 1) videodisplay.print("BS"); else if (c == 2) videodisplay.print("SP"); else if (c == 3) videodisplay.print("OK"); else if (c == 4) videodisplay.print("EX");
      }
    }
  }
}

void drawFileManager() {
  extern void processAppRepeatingKeys();
  processAppRepeatingKeys();

  uint16_t acc = videodisplay.RGB(0, 180, 255);

  // Arkaplan
  videodisplay.fillRect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, videodisplay.RGB(3, 6, 10));

  // Baslik bari
  videodisplay.fillRect(0, 0, SCREEN_WIDTH, 22, videodisplay.RGB(6, 14, 28));
  videodisplay.line(0, 22, SCREEN_WIDTH - 1, 22, acc);
  videodisplay.setTextColor(acc);
  videodisplay.setCursor(4, 5);
  videodisplay.print("[FM]");
  videodisplay.setTextColor(videodisplay.RGB(180, 210, 240));
  videodisplay.setCursor(36, 5);
  String pathDisp = currentFilePath;
  if ((int)pathDisp.length() > 36) pathDisp = ".." + pathDisp.substring(pathDisp.length() - 34);
  videodisplay.print(pathDisp.c_str());

  // Kisayol ipuclari
  videodisplay.setTextColor(videodisplay.RGB(40, 90, 130));
  videodisplay.setCursor(SCREEN_WIDTH - 148, 4);
  videodisplay.print("ENT=Ac  N=Yeni  E=Edit");
  videodisplay.setCursor(SCREEN_WIDTH - 148, 14);
  videodisplay.print("D=Sil R=Ren C=Kop M=Tas");

  // Dosya listesi
  const int LIST_Y0 = 28, LINE_H = 10;
  const int MAX_VIS = (SCREEN_HEIGHT - LIST_Y0 - 22) / LINE_H;
  int startIdx = max(0, selectedFile - MAX_VIS + 1);
  if (selectedFile < startIdx) startIdx = selectedFile;

  for (int i = 0; i < MAX_VIS && (startIdx + i) < fileCount; i++) {
    int li = startIdx + i;
    int yPos = LIST_Y0 + i * LINE_H;
    bool isSel = (li == selectedFile);
    bool isHov = (li == fmHoverIndex && !isSel);
    bool isDir = fileList[li].startsWith("[");

    if (isSel) {
      videodisplay.fillRect(0, yPos - 1, SCREEN_WIDTH, LINE_H + 1, videodisplay.RGB(0, 55, 115));
      videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    } else if (isHov) {
      // Hover highlight for ALL items (files and folders)
      videodisplay.fillRect(0, yPos - 1, SCREEN_WIDTH, LINE_H + 1, videodisplay.RGB(0, 30, 65));
      videodisplay.setTextColor(isDir ? videodisplay.RGB(120, 195, 255) : videodisplay.RGB(200, 230, 200));
    } else {
      videodisplay.setTextColor(isDir ? videodisplay.RGB(80, 160, 255) : videodisplay.RGB(150, 195, 170));
    }
    videodisplay.setCursor(4, yPos);
    videodisplay.print(isDir ? "/" : " ");
    String nm = fileList[li];
    if (isDir) nm = nm.substring(1, nm.length() - 1);
    if ((int)nm.length() > 42) nm = nm.substring(0, 39) + "..";
    videodisplay.setCursor(14, yPos);
    videodisplay.print(nm.c_str());
    if (isSel && !isDir) {
      videodisplay.setTextColor(videodisplay.RGB(30, 70, 110));
      videodisplay.setCursor(SCREEN_WIDTH - 30, yPos);
      videodisplay.print("I=?");
    }
  }


  // Alt bilgi bari
  int sbY = SCREEN_HEIGHT - 12;
  videodisplay.fillRect(0, sbY, SCREEN_WIDTH, 12, videodisplay.RGB(5, 12, 22));
  videodisplay.line(0, sbY, SCREEN_WIDTH - 1, sbY, videodisplay.RGB(0, 80, 130));
  videodisplay.setTextColor(videodisplay.RGB(60, 120, 160));
  videodisplay.setCursor(4, sbY + 2);
  if (desktopMessage.length() > 0) {
    String msg = desktopMessage;
    if ((int)msg.length() > 54) msg = msg.substring(0, 51) + "..";
    videodisplay.print(msg.c_str());
  } else {
    char sbuf[56];
    snprintf(sbuf, sizeof(sbuf), "Dosyalar:%d  Sec:%d  ESC=Ust/Cik  I=Bilgi", fileCount, selectedFile + 1);
    videodisplay.print(sbuf);
  }

  // Giris diyalogu (rename / yeni dosya / copy-hedef / move-hedef)
  bool dlgActive = renamingActive || (fileMenuAction == "copy_dest") || (fileMenuAction == "move_dest");
  if (dlgActive) {
    videodisplay.fillRect(20, 108, 280, 48, videodisplay.RGB(6, 16, 36));
    drawRect(20, 108, 280, 48, acc);
    videodisplay.setTextColor(acc);
    videodisplay.setCursor(26, 114);
    if (fileMenuAction == "rename")     videodisplay.print("Yeni ad giriniz:");
    else if (fileMenuAction == "copy_dest") videodisplay.print("Kopyala hedef yol:");
    else if (fileMenuAction == "move_dest") videodisplay.print("Tasi hedef yol:");
    else                                    videodisplay.print("Yeni dosya adi:");
    videodisplay.setTextColor(videodisplay.RGB(220, 240, 255));
    videodisplay.setCursor(26, 128);
    String disp = renamingInput;
    if ((int)disp.length() > 36) disp = ".." + disp.substring(disp.length() - 34);
    disp += ((millis() / 400) % 2 == 0) ? "_" : " ";
    videodisplay.print(disp.c_str());
    videodisplay.setTextColor(videodisplay.RGB(40, 80, 120));
    videodisplay.setCursor(26, 142);
    videodisplay.print("Enter=Onayla  ESC=Iptal");
  }

  // ── Sağ Tık Menüsü (Bağlam Menüsü) ──
  if (showFileMenu) {
    uint16_t acc = videodisplay.RGB(0, 180, 255);
    const int MW = 120, MH = 68;
    int mx = fmMenuX, my = fmMenuY;
    if (mx + MW > SCREEN_WIDTH) mx = SCREEN_WIDTH - MW;
    if (my + MH > SCREEN_HEIGHT) my = SCREEN_HEIGHT - MH;
    
    videodisplay.fillRect(mx, my, MW, MH, videodisplay.RGB(10, 20, 35));
    drawRect(mx, my, MW, MH, acc);
    
    const char* items[] = {"Ac (Enter)", "Duzenle (E)", "Adlandir (R)", "Kopyala (C)", "Ozellikler (I)", "Sil (D)"};
    for (int i = 0; i < 6; i++) {
      int y = my + 2 + i * 11;
      if (i == fmMenuSelection) {
        videodisplay.fillRect(mx + 2, y, MW - 4, 11, videodisplay.RGB(0, 100, 200));
        videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
      } else {
        videodisplay.setTextColor(videodisplay.RGB(150, 200, 240));
      }
      videodisplay.setCursor(mx + 6, y);
      videodisplay.print(items[i]);
    }
  }
}

void drawFileMenu() {
  // FM ana çiziminde hallediliyor
}





// ──────────────────────────────────────────────────
// ESDOS — Pencere stili terminal + Script Modu
// ──────────────────────────────────────────────────
void drawEsdos() {
  extern void processAppRepeatingKeys();
  processAppRepeatingKeys();

  if (runningScript) {
    // ── Script Modu: temiz tam ekran ──
    // (ScriptEngine kendi çizimini yapıyor, burası sadece overlay)
    // Üst bilgi şerit göster:
    videodisplay.clear();
    videodisplay.show();
    return;
  }

  const int TITLE_H  = 24;
  const int CMD_H    = 20;
  const int LINE_H   = 10;
  const int CHAR_W   = 6;
  const int OUT_LINES = max(1, (SCREEN_HEIGHT - TITLE_H - CMD_H) / LINE_H);
  const int MAX_CHARS_PER_LINE = max(10, (SCREEN_WIDTH - 8) / CHAR_W);

  // ── Arka plan ──
  videodisplay.fillRect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, videodisplay.RGB(3, 5, 3));

  // ── Başlık barı ──
  uint16_t acc = videodisplay.RGB(0, 200, 70);
  videodisplay.fillRect(0, 0, SCREEN_WIDTH, TITLE_H, videodisplay.RGB(6, 20, 8));
  videodisplay.line(0, TITLE_H - 1, SCREEN_WIDTH - 1, TITLE_H - 1, acc);

  videodisplay.setTextColor(acc);
  videodisplay.setCursor(4, 4);
  videodisplay.print("[S] EsDOS Shell");

  videodisplay.setTextColor(videodisplay.RGB(50, 100, 60));
  videodisplay.setCursor(max(10, SCREEN_WIDTH - 80), 4);
  videodisplay.print("ESC=Exit");

  videodisplay.setTextColor(videodisplay.RGB(40, 90, 50));
  videodisplay.setCursor(4, 15);
  String pathDisp = esdosCurrentPath;
  if ((int)pathDisp.length() > MAX_CHARS_PER_LINE) pathDisp = pathDisp.substring(0, MAX_CHARS_PER_LINE - 1) + ">";
  videodisplay.print(pathDisp.c_str());

  // ── Çıktı satırları (Dinamik Responsive Satır Sayısı) ──
  int startOutput = max(0, esdosOutputCount - OUT_LINES);
  for (int i = 0; i < OUT_LINES && (startOutput + i) < esdosOutputCount; i++) {
    int lineIdx = startOutput + i;
    int yPos = TITLE_H + i * LINE_H + 1;
    String line = esdosOutput[lineIdx];

    // Renk: > ile başlayan prompt=yeşil, [ERROR]=kırmızı, [DIR]=cyan, normal=gri
    String lineLower = line;
    lineLower.toLowerCase();
    uint16_t lc;
    if (line.indexOf("> ") >= 0 && line.indexOf("> ") < 5)
      lc = videodisplay.RGB(0, 220, 80);          // komut satırı
    else if (line.startsWith("[DIR]"))
      lc = videodisplay.RGB(80, 160, 255);         // dizin
    else if (line.startsWith("[FILE]"))
      lc = videodisplay.RGB(180, 220, 185);        // dosya
    else if (lineLower.indexOf("error") >= 0 || lineLower.indexOf("not found") >= 0)
      lc = videodisplay.RGB(255, 80, 80);          // hata
    else if (line.startsWith("---") || line.startsWith("==="))
      lc = videodisplay.RGB(0, 140, 50);           // ayraç
    else
      lc = videodisplay.RGB(140, 180, 145);        // normal

    videodisplay.setTextColor(lc);
    String disp = line;
    if ((int)disp.length() > MAX_CHARS_PER_LINE) disp = disp.substring(0, MAX_CHARS_PER_LINE - 1) + ">";
    videodisplay.setCursor(4, yPos);
    videodisplay.print(disp.c_str());
  }

  // ── Komut giriş satırı ──
  int cmdY = SCREEN_HEIGHT - CMD_H;
  videodisplay.fillRect(0, cmdY, SCREEN_WIDTH, CMD_H, videodisplay.RGB(5, 18, 7));
  videodisplay.line(0, cmdY, SCREEN_WIDTH - 1, cmdY, acc);

  String prompt = esdosCurrentPath + "> ";
  videodisplay.setTextColor(acc);
  videodisplay.setCursor(4, cmdY + 5);
  String promptDisp = prompt;
  int promptMaxLen = max(5, MAX_CHARS_PER_LINE / 2);
  if ((int)promptDisp.length() > promptMaxLen) promptDisp = "..." + promptDisp.substring(promptDisp.length() - (promptMaxLen - 3));
  videodisplay.print(promptDisp.c_str());

  String cmd = esdosCommand;
  int maxLen = max(5, (SCREEN_WIDTH - 8 - (int)promptDisp.length() * CHAR_W) / CHAR_W);
  int startIdx = 0;
  if ((int)cmd.length() > maxLen) {
    // Scroll to keep cursor visible
    if (esdosCursorPos < maxLen) startIdx = 0;
    else if (esdosCursorPos >= (int)cmd.length()) startIdx = cmd.length() - maxLen;
    else startIdx = esdosCursorPos - maxLen + 5; // keep some context
    
    if (startIdx < 0) startIdx = 0;
    if (startIdx > (int)cmd.length() - maxLen) startIdx = cmd.length() - maxLen;
    cmd = cmd.substring(startIdx, startIdx + maxLen);
  }

  videodisplay.setTextColor(videodisplay.RGB(220, 240, 220));
  videodisplay.setCursor(4 + promptDisp.length() * CHAR_W, cmdY + 5);
  videodisplay.print(cmd.c_str());

  // Komut imleci blink
  if ((millis() / 400) % 2 == 0) {
    int curRelPos = esdosCursorPos - startIdx;
    if (curRelPos >= 0 && curRelPos <= maxLen) {
      int curX = 4 + (promptDisp.length() + curRelPos) * CHAR_W;
      if (curX < SCREEN_WIDTH - 8)
        videodisplay.fillRect(curX, cmdY + 4, 5, 9, videodisplay.RGB(0, 220, 70));
    }
  }

  // Alt ipucu
  videodisplay.setTextColor(videodisplay.RGB(35, 70, 40));
  videodisplay.setCursor(max(10, SCREEN_WIDTH - 80), cmdY + 12);
  videodisplay.print("help=komutlar");
}

// ──────────────────────────────────────────────────
// EYUDITOR — Tam Ekran Pencere Editörü
// ──────────────────────────────────────────────────
void drawEyuditor() {
  extern void processAppRepeatingKeys();
  processAppRepeatingKeys();

  const int TITLE_H   = 24;  // başlık barı yüksekliği
  const int STATUS_H  = 12;  // alt durum çubuğu
  const int LNUM_W    = 28;  // satır numarası genişliği
  const int LINE_H    = 10;  // satır yüksekliği (px)
  const int CHAR_W    =  6;  // yaklaşık karakter genişliği
  const int visLines  = (SCREEN_HEIGHT - TITLE_H - STATUS_H) / LINE_H;

  // Scroll: imleç görünür alanda mı?
  if (eyuditorCursorRow < eyuditorFirstVisibleRow)
    eyuditorFirstVisibleRow = eyuditorCursorRow;
  if (eyuditorCursorRow >= eyuditorFirstVisibleRow + visLines)
    eyuditorFirstVisibleRow = eyuditorCursorRow - visLines + 1;

  // ── Arka plan ──
  videodisplay.fillRect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, videodisplay.RGB(4, 8, 5));

  // ── Başlık barı ──
  uint16_t hdrBg  = videodisplay.RGB(8, 28, 12);
  uint16_t hdrAcc = videodisplay.RGB(0, 200, 70);
  videodisplay.fillRect(0, 0, SCREEN_WIDTH, TITLE_H, hdrBg);
  videodisplay.line(0, TITLE_H - 1, SCREEN_WIDTH - 1, TITLE_H - 1, hdrAcc);

  // İkon (editör sembolü)
  videodisplay.setTextColor(hdrAcc);
  videodisplay.setCursor(4, 7);
  videodisplay.print("[E]");

  // Dosya adı (kıs)
  String fname = eyuditorPath;
  int slash = fname.lastIndexOf('/');
  if (slash >= 0) fname = fname.substring(slash + 1);
  if (fname.length() > 22) fname = fname.substring(0, 19) + "..";
  videodisplay.setTextColor(videodisplay.RGB(210, 240, 215));
  videodisplay.setCursor(30, 7);
  videodisplay.print(fname.c_str());

  // Satır:sütun
  char pos[16];
  snprintf(pos, sizeof(pos), "L%d C%d", eyuditorCursorRow + 1, eyuditorCursorCol + 1);
  videodisplay.setTextColor(videodisplay.RGB(100, 170, 110));
  videodisplay.setCursor(SCREEN_WIDTH - 70, 7);
  videodisplay.print(pos);

  // Kısayol ipuçları
  videodisplay.setTextColor(videodisplay.RGB(60, 110, 70));
  videodisplay.setCursor(SCREEN_WIDTH - 145, 16);
  videodisplay.printf("^S:Save ^W:Wrap(%s) ESC:Exit", eyuditorWordWrap ? "ON" : "OFF");

  // ── Satır numarası kolonu ──
  videodisplay.fillRect(0, TITLE_H, LNUM_W - 2, SCREEN_HEIGHT - TITLE_H - STATUS_H,
                        videodisplay.RGB(6, 16, 8));
  videodisplay.line(LNUM_W - 2, TITLE_H, LNUM_W - 2,
                   SCREEN_HEIGHT - STATUS_H - 1, videodisplay.RGB(20, 60, 25));

  const int maxCharsPerLine = (SCREEN_WIDTH - LNUM_W) / CHAR_W; // ~62 chars

  // ── Satırları ve imleci çiz ──
  int screenRow = 0;
  int cursorScreenX = -1, cursorScreenY = -1;

  for (int lineIdx = eyuditorFirstVisibleRow; lineIdx < eyuditorLineCount && screenRow < visLines; lineIdx++) {
    bool isCurrentLine = (lineIdx == eyuditorCursorRow);
    String lineStr = String(eyuLines[lineIdx]);

    // Syntax renklendirme
    uint16_t lineColor;
    if (lineStr.startsWith("#") || lineStr.startsWith("//"))
      lineColor = videodisplay.RGB(70, 100, 75);   // yorum → koyu gri-yeşil
    else if (lineStr.startsWith(":"))
      lineColor = videodisplay.RGB(80, 180, 255);  // label → mavi
    else if (lineStr.startsWith("set") || lineStr.startsWith("SET"))
      lineColor = videodisplay.RGB(120, 230, 130); // set komutu → açık yeşil
    else if (lineStr.startsWith("if") || lineStr.startsWith("IF") ||
             lineStr.startsWith("goto") || lineStr.startsWith("for") ||
             lineStr.startsWith("while") || lineStr.startsWith("next") ||
             lineStr.startsWith("wend"))
      lineColor = videodisplay.RGB(255, 190, 80);  // kontrol akışı → turuncu
    else if (lineStr.startsWith("print") || lineStr.startsWith("println"))
      lineColor = videodisplay.RGB(200, 210, 255); // print → açık mavi
    else
      lineColor = videodisplay.RGB(180, 220, 185); // normal metin

    int lineLen = lineStr.length();
    int subCount = 0;

    if (!eyuditorWordWrap || lineLen == 0) {
      subCount = 1;
    } else {
      subCount = (lineLen + maxCharsPerLine - 1) / maxCharsPerLine;
    }

    for (int sub = 0; sub < subCount && screenRow < visLines; sub++) {
      int yPos = TITLE_H + screenRow * LINE_H + 1;

      // Aktif satır arka planı
      if (isCurrentLine)
        videodisplay.fillRect(LNUM_W, yPos - 1, SCREEN_WIDTH - LNUM_W, LINE_H + 1,
                              videodisplay.RGB(10, 28, 14));

      // Satır numarası sadece ilk alt satırda yazılır
      if (sub == 0) {
        char lnum[6];
        snprintf(lnum, sizeof(lnum), "%4d", lineIdx + 1);
        videodisplay.setCursor(1, yPos);
        videodisplay.setTextColor(isCurrentLine ? videodisplay.RGB(0, 200, 70)
                                                : videodisplay.RGB(40, 80, 45));
        videodisplay.print(lnum);
      } else {
        videodisplay.setCursor(1, yPos);
        videodisplay.setTextColor(videodisplay.RGB(30, 60, 35));
        videodisplay.print("   .");
      }

      // Parça metin
      String chunk = "";
      int chunkStart = sub * maxCharsPerLine;
      if (!eyuditorWordWrap) {
        chunk = lineStr;
        if ((int)chunk.length() > maxCharsPerLine) {
          chunk = chunk.substring(0, maxCharsPerLine - 1) + ">";
        }
      } else {
        chunk = lineStr.substring(chunkStart, min(lineLen, chunkStart + maxCharsPerLine));
      }

      videodisplay.setTextColor(lineColor);
      videodisplay.setCursor(LNUM_W + 1, yPos);
      videodisplay.print(chunk.c_str());

      // İmleç konumu hesaplama
      if (isCurrentLine) {
        if (!eyuditorWordWrap) {
          if (sub == 0) {
            cursorScreenX = LNUM_W + 1 + eyuditorCursorCol * CHAR_W;
            cursorScreenY = yPos;
          }
        } else {
          int colStart = sub * maxCharsPerLine;
          int colEnd = colStart + maxCharsPerLine;
          if ((eyuditorCursorCol >= colStart && eyuditorCursorCol < colEnd) ||
              (eyuditorCursorCol == lineLen && eyuditorCursorCol == colEnd)) {
            cursorScreenX = LNUM_W + 1 + (eyuditorCursorCol - colStart) * CHAR_W;
            cursorScreenY = yPos;
          }
        }
      }

      screenRow++;
    }
  }

  // ── İmleç çiz (blink) ──
  bool cursorVisible = ((millis() / 400) % 2 == 0);
  if (cursorVisible && cursorScreenX >= 0 && cursorScreenY >= 0) {
    if (cursorScreenX < SCREEN_WIDTH)
      videodisplay.fillRect(cursorScreenX, cursorScreenY, 2, LINE_H - 1, videodisplay.RGB(0, 230, 80));
  }

  // ── Alt durum çubuğu ──
  int sbY = SCREEN_HEIGHT - STATUS_H;
  videodisplay.fillRect(0, sbY, SCREEN_WIDTH, STATUS_H, videodisplay.RGB(6, 20, 8));
  videodisplay.line(0, sbY, SCREEN_WIDTH - 1, sbY, videodisplay.RGB(0, 120, 40));
  videodisplay.setTextColor(videodisplay.RGB(80, 150, 90));
  videodisplay.setCursor(4, sbY + 2);
  char sbuf[64];
  snprintf(sbuf, sizeof(sbuf), "Lines:%d  Ctrl+S:Save  Ctrl+W:Wrap  ESC:Exit",
           eyuditorLineCount);
  videodisplay.print(sbuf);

  // ── Scroll bar (sağ kenar) ──
  if (eyuditorLineCount > visLines) {
    int sbH   = SCREEN_HEIGHT - TITLE_H - STATUS_H;
    int thH   = max(4, sbH * visLines / eyuditorLineCount);
    int thY   = TITLE_H + (sbH - thH) * eyuditorFirstVisibleRow / max(1, eyuditorLineCount - visLines);
    videodisplay.fillRect(SCREEN_WIDTH - 3, TITLE_H, 3, sbH, videodisplay.RGB(10, 25, 12));
    videodisplay.fillRect(SCREEN_WIDTH - 3, thY, 3, thH, videodisplay.RGB(0, 180, 60));
  }
}

void drawSystemMonitor() {
  int w = 340, h = 220;
  int x = (SCREEN_WIDTH - w)/2, y = (SCREEN_HEIGHT - h)/2;
  videodisplay.fillRect(x, y, w, h, COLOR_ICON_BG);
  drawRect(x, y, w, h, COLOR_ICON_BORDER);

  videodisplay.setCursor(x+10, y+10); videodisplay.setTextColor(COLOR_TITLE);
  videodisplay.print("System Monitor");

  videodisplay.setCursor(x+10, y+30); videodisplay.setTextColor(COLOR_TEXT);
  videodisplay.print("Free Heap:  "); videodisplay.print(ESP.getFreeHeap() / 1024); videodisplay.print(" KB");
  videodisplay.setCursor(x+10, y+42); videodisplay.print("Min Heap:   "); videodisplay.print(ESP.getMinFreeHeap() / 1024); videodisplay.print(" KB");
  videodisplay.setCursor(x+10, y+54); videodisplay.print("Max Alloc:  "); videodisplay.print(ESP.getMaxAllocHeap() / 1024); videodisplay.print(" KB");
  videodisplay.setCursor(x+10, y+66); videodisplay.print("Free PSRAM: "); videodisplay.print(ESP.getFreePsram() / 1024); videodisplay.print(" KB / "); videodisplay.print(ESP.getPsramSize()/1024); videodisplay.print(" KB");
  
  videodisplay.setCursor(x+10, y+85); videodisplay.print("Uptime: "); videodisplay.print(millis() / 1000); videodisplay.print(" s");
  videodisplay.setCursor(x+10, y+97); videodisplay.print("CPU Freq: "); videodisplay.print(ESP.getCpuFreqMHz()); videodisplay.print(" MHz");
  videodisplay.setCursor(x+10, y+109); videodisplay.print("WiFi: "); videodisplay.print(wifiConnected ? "CONNECTED" : "OFF");

  int used = ((totalHeap - freeHeap) * (w - 40)) / totalHeap;
  videodisplay.fillRect(x+20, y+140, w - 40, 12, COLOR_ICON_BG);
  drawRect(x+20, y+140, w - 40, 12, COLOR_ICON_BORDER);
  videodisplay.fillRect(x+20, y+140, used, 12, COLOR_ICON_HOVER);
  videodisplay.setCursor(x+20, y+155); videodisplay.print("RAM Usage Graph");

  videodisplay.setCursor(x+20, y+190); videodisplay.setTextColor(videodisplay.RGB(255, 100, 100));
  videodisplay.print("Press ESC to close");
}

// ── Task Manager tab state ─────────────────────────────────
static int taskManagerTab = 0; // 0=Tasks & CPU, 1=SRAM 512KB, 2=PSRAM & Mod, 3=BG Scripts
int taskManagerTabGlobal = 0;
int taskManagerScrollOffset = 0;

void drawTaskManager() {
  int ox = 4, oy = 4, w = 392, h = 292;
  if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Tasks") == 0) {
    ox = windows[focusedWindowIndex].x + 2;
    oy = windows[focusedWindowIndex].y + 24;
    w  = windows[focusedWindowIndex].w - 4;
    h  = windows[focusedWindowIndex].h - 26;
  }

  taskManagerTab = taskManagerTabGlobal;

  // ── Tab Bar (4 Tabs) ──────────────────────────────────────
  const int TAB_H = 18;
  const int TAB_W = w / 4;
  const char* tabNames[] = { "Tasks & CPU", "SRAM 512KB", "PSRAM & Mod", "BG Scripts" };
  uint16_t tabActiveBg[] = {
    videodisplay.RGB(0, 75, 140),
    videodisplay.RGB(0, 110, 100),
    videodisplay.RGB(110, 45, 140),
    videodisplay.RGB(0, 110, 50)
  };

  videodisplay.setFont(NULL);
  videodisplay.setTextSize(1);

  for (int i = 0; i < 4; i++) {
    int tx = ox + i * TAB_W;
    int tw = (i == 3) ? (w - 3 * TAB_W) : TAB_W;
    bool active = (taskManagerTab == i);
    uint16_t bg = active ? tabActiveBg[i] : videodisplay.RGB(14, 18, 28);
    videodisplay.fillRect(tx, oy, tw, TAB_H, bg);
    videodisplay.drawRect(tx, oy, tw, TAB_H, active ? videodisplay.RGB(0, 180, 255) : videodisplay.RGB(35, 45, 65));
    videodisplay.setTextColor(active ? videodisplay.RGB(255, 255, 255) : videodisplay.RGB(130, 150, 180));
    int textX = tx + (tw - (int)strlen(tabNames[i]) * 6) / 2;
    videodisplay.setCursor(max(tx + 2, textX), oy + 5);
    videodisplay.print(tabNames[i]);
  }

  int cy = oy + TAB_H + 4;
  int footerY = oy + h - 14;

  if (taskManagerTab == 0) {
    // ══════════════════════════════════════════════════════════
    // TAB 0: TASKS & CPU PROFILER
    // ══════════════════════════════════════════════════════════
    float c0 = 0, c1 = 0;
    SysProfiler::getCpuLoadPercent(c0, c1);

    // CPU Summary Card (Header)
    videodisplay.fillRect(ox + 4, cy, w - 8, 24, videodisplay.RGB(12, 16, 26));
    videodisplay.drawRect(ox + 4, cy, w - 8, 24, videodisplay.RGB(30, 45, 75));

    // Core 0 Bar
    int halfW = (w - 20) / 2;
    videodisplay.setTextColor(videodisplay.RGB(0, 220, 255));
    videodisplay.setCursor(ox + 8, cy + 3);
    char c0Buf[32]; snprintf(c0Buf, sizeof(c0Buf), "Core 0 (Sys): %4.1f%%", c0);
    videodisplay.print(c0Buf);

    int barW = halfW - 10;
    videodisplay.fillRect(ox + 8, cy + 13, barW, 6, videodisplay.RGB(20, 30, 45));
    int fill0 = (int)(barW * (c0 / 100.0f));
    if (fill0 > 0) {
      uint16_t b0Col = (c0 > 85.0f) ? videodisplay.RGB(255, 60, 60) : ((c0 > 60.0f) ? videodisplay.RGB(255, 180, 0) : videodisplay.RGB(0, 220, 140));
      videodisplay.fillRect(ox + 8, cy + 13, fill0, 6, b0Col);
    }

    // Core 1 Bar
    int c1X = ox + 8 + halfW;
    videodisplay.setTextColor(videodisplay.RGB(180, 140, 255));
    videodisplay.setCursor(c1X, cy + 3);
    char c1Buf[32]; snprintf(c1Buf, sizeof(c1Buf), "Core 1 (App): %4.1f%%", c1);
    videodisplay.print(c1Buf);

    videodisplay.fillRect(c1X, cy + 13, barW, 6, videodisplay.RGB(20, 30, 45));
    int fill1 = (int)(barW * (c1 / 100.0f));
    if (fill1 > 0) {
      uint16_t b1Col = (c1 > 85.0f) ? videodisplay.RGB(255, 60, 60) : ((c1 > 60.0f) ? videodisplay.RGB(255, 180, 0) : videodisplay.RGB(180, 120, 255));
      videodisplay.fillRect(c1X, cy + 13, fill1, 6, b1Col);
    }

    cy += 28;

    // Table Header
    videodisplay.fillRect(ox + 2, cy, w - 4, 13, videodisplay.RGB(20, 26, 40));
    videodisplay.setTextColor(videodisplay.RGB(255, 200, 0));
    videodisplay.setCursor(ox + 6, cy + 3);   videodisplay.print("GOREV");
    videodisplay.setCursor(ox + 100, cy + 3); videodisplay.print("DURUM");
    videodisplay.setCursor(ox + 148, cy + 3); videodisplay.print("CORE");
    videodisplay.setCursor(ox + 185, cy + 3); videodisplay.print("PRIO");
    videodisplay.setCursor(ox + 220, cy + 3); videodisplay.print("MIN STACK");
    videodisplay.setCursor(ox + 295, cy + 3); videodisplay.print("CPU (%)");
    videodisplay.drawLine(ox + 2, cy + 13, ox + w - 2, cy + 13, videodisplay.RGB(40, 60, 95));
    cy += 15;

    // Task Rows
    auto tasks = SysProfiler::getTasksSnapshot();
    int visibleRows = (footerY - cy) / 14;
    int maxScroll = max(0, (int)tasks.size() - visibleRows);
    if (taskManagerScrollOffset > maxScroll) taskManagerScrollOffset = maxScroll;
    if (taskManagerScrollOffset < 0) taskManagerScrollOffset = 0;

    for (int i = 0; i < visibleRows && (i + taskManagerScrollOffset) < (int)tasks.size(); i++) {
      const auto &t = tasks[i + taskManagerScrollOffset];
      int ry = cy + i * 14;
      uint16_t rowBg = (i % 2 == 0) ? videodisplay.RGB(10, 14, 22) : videodisplay.RGB(14, 20, 30);
      videodisplay.fillRect(ox + 2, ry, w - 4, 13, rowBg);

      // Task Name
      videodisplay.setTextColor(videodisplay.RGB(220, 230, 255));
      videodisplay.setCursor(ox + 6, ry + 3);
      String tName = t.name;
      if (tName.length() > 14) tName = tName.substring(0, 14);
      videodisplay.print(tName);

      // State Badge
      uint16_t stateColor = (t.state == "RUNNING") ? videodisplay.RGB(0, 240, 120) :
                            ((t.state == "READY")   ? videodisplay.RGB(0, 180, 255) :
                            ((t.state == "BLOCKED") ? videodisplay.RGB(140, 160, 180) : videodisplay.RGB(255, 120, 60)));
      videodisplay.setTextColor(stateColor);
      videodisplay.setCursor(ox + 100, ry + 3);
      videodisplay.print(t.state.substring(0, 6));

      // Core
      videodisplay.setTextColor(videodisplay.RGB(160, 190, 220));
      videodisplay.setCursor(ox + 148, ry + 3);
      videodisplay.print((t.coreId == 0) ? "C0" : ((t.coreId == 1) ? "C1" : "Any"));

      // Priority
      videodisplay.setCursor(ox + 188, ry + 3);
      videodisplay.print(t.priority);

      // Stack High Water Mark
      uint16_t stackColor = (t.stackHighWaterMark > 2048) ? videodisplay.RGB(0, 220, 120) :
                            ((t.stackHighWaterMark > 1024) ? videodisplay.RGB(255, 200, 0) : videodisplay.RGB(255, 70, 70));
      videodisplay.setTextColor(stackColor);
      videodisplay.setCursor(ox + 220, ry + 3);
      char sBuf[16]; snprintf(sBuf, sizeof(sBuf), "%u B", (unsigned)t.stackHighWaterMark);
      videodisplay.print(sBuf);

      // CPU % and mini bar
      videodisplay.setTextColor(videodisplay.RGB(240, 240, 240));
      videodisplay.setCursor(ox + 295, ry + 3);
      char cpuBuf[16]; snprintf(cpuBuf, sizeof(cpuBuf), "%4.1f%%", t.cpuPercent);
      videodisplay.print(cpuBuf);

      int miniBarW = 30;
      int mFill = (int)(miniBarW * (t.cpuPercent / 100.0f));
      videodisplay.fillRect(ox + 338, ry + 4, miniBarW, 5, videodisplay.RGB(25, 35, 50));
      if (mFill > 0) {
        videodisplay.fillRect(ox + 338, ry + 4, mFill, 5, videodisplay.RGB(0, 200, 255));
      }
    }
  }
  else if (taskManagerTab == 1) {
    // ══════════════════════════════════════════════════════════
    // TAB 1: SRAM 512KB HARITASI & LINKER STATIK BILANCO
    // ══════════════════════════════════════════════════════════
    extern int _data_start, _data_end, _bss_start, _bss_end, _iram_start, _iram_end;
    uint32_t dataBytes = (uint32_t)&_data_end - (uint32_t)&_data_start;
    uint32_t bssBytes  = (uint32_t)&_bss_end  - (uint32_t)&_bss_start;
    uint32_t iramCode  = (uint32_t)&_iram_end - (uint32_t)&_iram_start;
    uint32_t staticTotal = dataBytes + bssBytes;

    uint32_t internalTotal = heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint32_t internalFree  = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint32_t internalUsed  = (internalTotal > internalFree) ? (internalTotal - internalFree) : 0;
    uint32_t dmaFree       = heap_caps_get_free_size(MALLOC_CAP_DMA);

    uint32_t softwareTotal = staticTotal + iramCode + internalTotal;
    const uint32_t PHYSICAL_SRAM = 512 * 1024;
    uint32_t hwReserve = (PHYSICAL_SRAM > softwareTotal) ? (PHYSICAL_SRAM - softwareTotal) : 0;

    // Header Title
    videodisplay.setTextColor(videodisplay.RGB(0, 220, 200));
    videodisplay.setCursor(ox + 10, cy);
    videodisplay.print("ESP32-S3 Physical 512 KB SRAM Map");
    videodisplay.drawLine(ox + 8, cy + 10, ox + w - 8, cy + 10, videodisplay.RGB(0, 100, 90));
    cy += 14;

    // Visual Segment Bar (512 KB Total)
    int segBarW = w - 24;
    int segBarH = 12;
    int segX = ox + 12;
    videodisplay.drawRect(segX - 1, cy - 1, segBarW + 2, segBarH + 2, videodisplay.RGB(50, 70, 90));

    int wStatic = (int)((float)segBarW * ((float)staticTotal / (float)PHYSICAL_SRAM));
    int wIram   = (int)((float)segBarW * ((float)iramCode / (float)PHYSICAL_SRAM));
    int wUsed   = (int)((float)segBarW * ((float)internalUsed / (float)PHYSICAL_SRAM));
    int wFree   = (int)((float)segBarW * ((float)internalFree / (float)PHYSICAL_SRAM));
    int wRes    = segBarW - (wStatic + wIram + wUsed + wFree);
    if (wRes < 0) wRes = 0;

    int curX = segX;
    videodisplay.fillRect(curX, cy, wStatic, segBarH, videodisplay.RGB(220, 60, 60));   curX += wStatic; // Static
    videodisplay.fillRect(curX, cy, wIram,   segBarH, videodisplay.RGB(240, 150, 0));  curX += wIram;   // IRAM
    videodisplay.fillRect(curX, cy, wUsed,   segBarH, videodisplay.RGB(180, 180, 0));  curX += wUsed;   // DRAM Used
    videodisplay.fillRect(curX, cy, wFree,   segBarH, videodisplay.RGB(0, 200, 100));  curX += wFree;   // DRAM Free
    videodisplay.fillRect(curX, cy, wRes,    segBarH, videodisplay.RGB(60, 100, 200));                  // Hardware/ROM

    cy += segBarH + 8;

    auto printMemRow = [&](const char* tag, const char* label, uint32_t bytes, uint16_t col, const char* note) {
      videodisplay.setTextColor(col);
      videodisplay.setCursor(ox + 12, cy); videodisplay.print(tag);
      videodisplay.setTextColor(videodisplay.RGB(210, 215, 230));
      videodisplay.setCursor(ox + 36, cy); videodisplay.print(label);
      char valBuf[32]; snprintf(valBuf, sizeof(valBuf), "%7u B (%3u KB)", bytes, bytes / 1024);
      videodisplay.setCursor(ox + 160, cy); videodisplay.print(valBuf);
      videodisplay.setTextColor(videodisplay.RGB(120, 140, 160));
      videodisplay.setCursor(ox + 265, cy); videodisplay.print(note);
      cy += 14;
    };

    printMemRow("[1]", ".data (Init Globals)", dataBytes, videodisplay.RGB(220, 60, 60), "Statik RAM");
    printMemRow("[2]", ".bss  (Zero Buffers)", bssBytes,  videodisplay.RGB(220, 100, 100), "Statik Tamponlar");
    printMemRow("[3]", "IRAM  (Code in SRAM)", iramCode,  videodisplay.RGB(240, 150, 0), "Fast Exec Code");
    printMemRow("[4]", "DRAM Used (Heap)", internalUsed, videodisplay.RGB(200, 180, 0), "Stack + malloc");
    printMemRow("[5]", "DRAM Free (Avail)", internalFree, videodisplay.RGB(0, 220, 120), "Bosta Serbest");
    printMemRow("[6]", "DMA Capable Free",  dmaFree,      videodisplay.RGB(0, 200, 255), "DMA Aktarimlari");
    printMemRow("[7]", "HW/ROM/BT Reserve", hwReserve,    videodisplay.RGB(100, 140, 240), "Baseband / WiFi");

    cy += 6;
    videodisplay.fillRect(ox + 10, cy, w - 20, 20, videodisplay.RGB(15, 30, 45));
    videodisplay.drawRect(ox + 10, cy, w - 20, 20, videodisplay.RGB(0, 180, 220));
    videodisplay.setTextColor(videodisplay.RGB(0, 255, 200));
    videodisplay.setCursor(ox + 16, cy + 6);
    char totBuf[64]; snprintf(totBuf, sizeof(totBuf), "512 KB Kontrol: %u B = 524,288 B (TAM DENK!)", softwareTotal + hwReserve);
    videodisplay.print(totBuf);
  }
  else if (taskManagerTab == 2) {
    // ══════════════════════════════════════════════════════════
    // TAB 2: PSRAM (8MB) & SUBSYSTEM MODULLERI
    // ══════════════════════════════════════════════════════════
    uint32_t psTotal   = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    uint32_t psFree    = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    uint32_t psMin     = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
    uint32_t psMaxBlk  = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    uint32_t psUsed    = (psTotal > psFree) ? (psTotal - psFree) : 0;
    float frag = (psFree > 0 && psMaxBlk > 0) ? ((1.0f - ((float)psMaxBlk / (float)psFree)) * 100.0f) : 0.0f;

    // PSRAM Card
    videodisplay.fillRect(ox + 8, cy, w - 16, 38, videodisplay.RGB(20, 14, 30));
    videodisplay.drawRect(ox + 8, cy, w - 16, 38, videodisplay.RGB(100, 50, 140));

    videodisplay.setTextColor(videodisplay.RGB(210, 140, 255));
    videodisplay.setCursor(ox + 14, cy + 4);
    char psBuf[64]; snprintf(psBuf, sizeof(psBuf), "8 MB PSRAM: %u KB Free / %u KB Total (Used: %u KB)", psFree/1024, psTotal/1024, psUsed/1024);
    videodisplay.print(psBuf);

    int pBarW = w - 36;
    videodisplay.fillRect(ox + 14, cy + 16, pBarW, 7, videodisplay.RGB(35, 25, 45));
    int pFill = (int)(pBarW * ((float)psUsed / (float)psTotal));
    if (pFill > 0) videodisplay.fillRect(ox + 14, cy + 16, pFill, 7, videodisplay.RGB(190, 80, 255));

    videodisplay.setTextColor(videodisplay.RGB(180, 190, 210));
    videodisplay.setCursor(ox + 14, cy + 26);
    char psDetail[64]; snprintf(psDetail, sizeof(psDetail), "Max Blok: %u KB | MinFree: %u KB | Frag: %.1f%%", psMaxBlk/1024, psMin/1024, frag);
    videodisplay.print(psDetail);

    cy += 44;

    // Subsystem Header
    videodisplay.setTextColor(videodisplay.RGB(255, 180, 60));
    videodisplay.setCursor(ox + 8, cy); videodisplay.print("Alt Sistem Modulleri RAM Bilancosu");
    videodisplay.drawLine(ox + 8, cy + 10, ox + w - 8, cy + 10, videodisplay.RGB(90, 60, 20));
    cy += 14;

    auto subsys = SysProfiler::getSubsystemDetails();
    for (size_t i = 0; i < subsys.size() && cy < footerY - 14; i++) {
      const auto &s = subsys[i];
      videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
      videodisplay.setCursor(ox + 12, cy);
      videodisplay.print(s.name);

      videodisplay.setTextColor(videodisplay.RGB(140, 160, 190));
      videodisplay.setCursor(ox + 175, cy);
      videodisplay.print(s.location);

      videodisplay.setTextColor(videodisplay.RGB(0, 240, 160));
      videodisplay.setCursor(ox + 270, cy);
      char szBuf[16]; snprintf(szBuf, sizeof(szBuf), "%5u KB", s.bytesUsed / 1024);
      videodisplay.print(szBuf);

      cy += 14;
    }
  }
  else {
    // ══════════════════════════════════════════════════════════
    // TAB 3: BG SCRIPTS (EyuScript Multi-Tasking)
    // ══════════════════════════════════════════════════════════
    videodisplay.fillRect(ox + 2, cy, w - 4, 13, videodisplay.RGB(10, 24, 16));
    videodisplay.setTextColor(videodisplay.RGB(0, 220, 140));
    videodisplay.setCursor(ox + 6, cy + 3);   videodisplay.print("#");
    videodisplay.setCursor(ox + 22, cy + 3);  videodisplay.print("Dosya Yolu");
    videodisplay.setCursor(ox + 190, cy + 3); videodisplay.print("Handle");
    videodisplay.setCursor(ox + 245, cy + 3); videodisplay.print("IPC");
    videodisplay.setCursor(ox + 288, cy + 3); videodisplay.print("Durum");
    videodisplay.drawLine(ox + 2, cy + 13, ox + w - 2, cy + 13, videodisplay.RGB(0, 80, 50));
    cy += 15;

    for (int i = 0; i < MAX_BG_TASKS && cy < footerY - 22; i++) {
      int ry = cy + i * 22;
      videodisplay.fillRect(ox + 2, ry, w - 4, 21, (i % 2) ? videodisplay.RGB(6, 14, 10) : videodisplay.RGB(10, 20, 14));

      if (bgTasks[i].active) {
        videodisplay.setTextColor(videodisplay.RGB(0, 240, 140));
        videodisplay.setCursor(ox + 6, ry + 4); videodisplay.print(i);

        videodisplay.setTextColor(videodisplay.RGB(190, 240, 210));
        String fp = bgTasks[i].filePath;
        if (fp.length() > 24) fp = fp.substring(fp.length() - 24);
        videodisplay.setCursor(ox + 22, ry + 4); videodisplay.print(fp);

        char hbuf[12]; snprintf(hbuf, sizeof(hbuf), "0x%06X", (unsigned)(uintptr_t)bgTasks[i].handle & 0xFFFFFF);
        videodisplay.setTextColor(videodisplay.RGB(100, 180, 255));
        videodisplay.setCursor(ox + 190, ry + 4); videodisplay.print(hbuf);

        videodisplay.setTextColor(bgTasks[i].msgPending ? videodisplay.RGB(255, 210, 0) : videodisplay.RGB(90, 110, 100));
        videodisplay.setCursor(ox + 245, ry + 4); videodisplay.print(bgTasks[i].msgPending ? "PEND" : "---");

        bool alive = (bgTasks[i].handle != NULL);
        videodisplay.fillRoundRect(ox + 285, ry + 3, 48, 13, 3, alive ? videodisplay.RGB(0, 70, 30) : videodisplay.RGB(60, 15, 15));
        videodisplay.setTextColor(alive ? videodisplay.RGB(0, 240, 120) : videodisplay.RGB(240, 80, 80));
        videodisplay.setCursor(ox + 292, ry + 5); videodisplay.print(alive ? "RUN" : "STOP");
      } else {
        videodisplay.setTextColor(videodisplay.RGB(60, 80, 70));
        videodisplay.setCursor(ox + 6, ry + 4);  videodisplay.print(i);
        videodisplay.setCursor(ox + 22, ry + 4); videodisplay.print("-- Bos Slot --");
      }
    }
  }

  // ── Footer: Navigation & Info ─────────────────────────────
  videodisplay.drawLine(ox, footerY, ox + w - 1, footerY, videodisplay.RGB(40, 60, 85));
  videodisplay.setTextColor(videodisplay.RGB(0, 180, 240));
  videodisplay.setCursor(ox + 6, footerY + 3);
  char ftr[64];
  snprintf(ftr, sizeof(ftr), "TAB/Oklar: Sekme | Scroll: Kaydir | Up: %lu s", millis() / 1000);
  videodisplay.print(ftr);
}



void drawDisplaySettings() {
  int ox = 0, oy = 0, w = 280, h = 240;
  if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Display") == 0) {
    ox = windows[focusedWindowIndex].x + 2; oy = windows[focusedWindowIndex].y + 24;
    w = windows[focusedWindowIndex].w - 4; h = windows[focusedWindowIndex].h - 26;
  } else {
    ox = (SCREEN_WIDTH - w)/2; oy = (SCREEN_HEIGHT - h)/2;
    videodisplay.fillRect(ox, oy, w, h, videodisplay.RGB(15, 15, 25));
    drawRect(ox, oy, w, h, COLOR_ACCENT);
  }
  
  videodisplay.setCursor(ox+10, oy+10); videodisplay.setTextColor(COLOR_TITLE);
  videodisplay.print("Display Settings");
  videodisplay.line(ox+5, oy+22, ox+w-5, oy+22, themeColorAccent);

  const char* resolutions[] = { 
    "320x200 (70Hz)", "320x240 (60Hz)", "400x300 (60Hz)", "640x400 (70Hz)", "640x480 (60Hz)"
  };
  const int NUM_RESOLUTIONS = 5;

  for (int i = 0; i < NUM_RESOLUTIONS; i++) {
    int rx = ox + 15, ry = oy + 32 + i * 22;
    int rw = w - 30;
    
    bool isCurrent = (i == currentResolutionIndex);
    bool isSelected = (i == displayAppSelection);
    
    // Selection/Hover highlight
    if (isSelected || (mouseX >= rx && mouseX <= rx + rw && mouseY >= ry && mouseY <= ry + 20)) {
      videodisplay.fillRect(rx - 2, ry - 2, rw + 4, 20, videodisplay.RGB(40, 40, 60));
    }
    
    videodisplay.setTextColor(isCurrent ? COLOR_ICON_HOVER : (isSelected ? COLOR_TITLE : COLOR_TEXT));
    videodisplay.setCursor(rx + 22, ry + 5);
    videodisplay.print(resolutions[i]);
    
    // Radio button
    videodisplay.drawCircle(rx + 8, ry + 8, 5, isCurrent ? COLOR_ICON_HOVER : COLOR_TEXT_GREY);
    if (isCurrent) videodisplay.fillCircle(rx + 8, ry + 8, 3, COLOR_ICON_HOVER);
  }

  // Double Buffering toggle
  int tx = ox + 15, ty = oy + h - 32;
  bool isSelected = (displayAppSelection == NUM_RESOLUTIONS);
  if (isSelected) videodisplay.fillRect(tx - 4, ty - 2, w - 24, 20, videodisplay.RGB(40, 40, 60));
  
  videodisplay.setTextColor(isSelected ? COLOR_TITLE : COLOR_TEXT);
  videodisplay.setCursor(tx + 25, ty + 4);
  videodisplay.print("Double Buffering (Smooth)");
  videodisplay.drawRect(tx, ty, 14, 14, isSelected ? COLOR_TITLE : COLOR_TEXT_GREY);
  if (useDoubleBuffering) {
    videodisplay.line(tx+2, ty+7, tx+6, ty+11, COLOR_ICON_HOVER);
    videodisplay.line(tx+6, ty+11, tx+12, ty+3, COLOR_ICON_HOVER);
  }
}

void drawServices() {
  int ox = 0, oy = 0, w = 240, h = 150;
  if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "Services") == 0) {
    ox = windows[focusedWindowIndex].x + 2; oy = windows[focusedWindowIndex].y + 24;
    w = windows[focusedWindowIndex].w - 4; h = windows[focusedWindowIndex].h - 26;
  } else {
    ox = (SCREEN_WIDTH - w)/2; oy = (SCREEN_HEIGHT - h)/2;
    videodisplay.fillRect(ox, oy, w, h, videodisplay.RGB(20, 10, 10));
    drawRect(ox, oy, w, h, videodisplay.RGB(255, 150, 0));
  }

  videodisplay.setCursor(ox+10, oy+10); videodisplay.setTextColor(videodisplay.RGB(255, 200, 0));
  videodisplay.print("Services & RAM Saver");

  // WiFi Service
  int wx = ox + 20, wy = oy + 40;
  videodisplay.setTextColor(COLOR_TEXT);
  videodisplay.setCursor(wx + 34, wy + 2);
  videodisplay.print("WiFi Service");
  videodisplay.setTextColor(wifiServiceActive ? COLOR_ICON_HOVER : COLOR_TEXT_GREY);
  videodisplay.setCursor(wx + 34, wy + 13);
  videodisplay.print(wifiServiceActive ? "[RUNNING]" : "[KILLED]");

  videodisplay.drawRoundRect(wx, wy + 4, 28, 14, 7, COLOR_TEXT_GREY);
  if (wifiServiceActive) videodisplay.fillCircle(wx + 21, wy + 11, 5, COLOR_ICON_HOVER);
  else videodisplay.fillCircle(wx + 7, wy + 11, 5, videodisplay.RGB(100, 20, 20));

  // BT Service
  int bx = ox + 20, by = oy + 80;
  videodisplay.setTextColor(COLOR_TEXT);
  videodisplay.setCursor(bx + 34, by + 2);
  videodisplay.print("Bluetooth HID");
  videodisplay.setTextColor(btServiceActive ? COLOR_ICON_HOVER : COLOR_TEXT_GREY);
  videodisplay.setCursor(bx + 34, by + 13);
  videodisplay.print(btServiceActive ? "[RUNNING]" : "[KILLED]");

  videodisplay.drawRoundRect(bx, by + 4, 28, 14, 7, COLOR_TEXT_GREY);
  if (btServiceActive) videodisplay.fillCircle(bx + 21, by + 11, 5, COLOR_ICON_HOVER);
  else videodisplay.fillCircle(bx + 7, by + 11, 5, videodisplay.RGB(100, 20, 20));

  videodisplay.setTextColor(COLOR_TEXT_GREY);
  videodisplay.setCursor(ox+10, oy+h-15);
  videodisplay.print("Free Heap: "); videodisplay.print(ESP.getFreeHeap()/1024); videodisplay.print(" KB");
}

void drawSettings() {
  int sw = min(300, SCREEN_WIDTH - 20);
  int sh = min(200, SCREEN_HEIGHT - 30);
  int sx = (SCREEN_WIDTH - sw) / 2;
  int sy = (SCREEN_HEIGHT - sh) / 2;
  videodisplay.fillRect(sx, sy, sw, sh, COLOR_ICON_BG);
  drawRect(sx, sy, sw, sh, COLOR_ICON_BORDER);
  videodisplay.setCursor(sx + 10, sy + 10); videodisplay.setTextColor(COLOR_TITLE); videodisplay.print("System Settings");
  videodisplay.setCursor(sx + 10, sy + 30); videodisplay.setTextColor(COLOR_TEXT);
  videodisplay.print("Model: ESP32-S3");
  videodisplay.setCursor(sx + 10, sy + 45); videodisplay.print("Cores: "); videodisplay.print(ESP.getChipCores());
  videodisplay.setCursor(sx + 10, sy + 60); videodisplay.print("Flash: "); videodisplay.print(ESP.getFlashChipSize() / 1024 / 1024); videodisplay.print(" MB");
  videodisplay.setCursor(sx + 10, sy + 75); videodisplay.print("Frequency: "); videodisplay.print(ESP.getCpuFreqMHz()); videodisplay.print(" MHz");
  videodisplay.setCursor(sx + 10, sy + sh - 20); videodisplay.setTextColor(videodisplay.RGB(255, 0, 0)); videodisplay.print("Press ESC to close");
}

void drawAbout() {
  videodisplay.clear(COLOR_BACKGROUND);
  int ax = max(10, (SCREEN_WIDTH - 240) / 2);
  int ay = max(20, (SCREEN_HEIGHT - 120) / 2);
  videodisplay.setCursor(ax, ay); videodisplay.setTextColor(COLOR_TITLE); videodisplay.print(EYUDIOS_FULL_VERSION);
  videodisplay.setTextColor(COLOR_TEXT);
  videodisplay.setCursor(ax, ay + 20); videodisplay.print("Core: ESP32-S3");
  videodisplay.setCursor(ax, ay + 35); videodisplay.print("Dual-core 240MHz");
  videodisplay.setCursor(ax, ay + 50); videodisplay.print("By EyudiOS Team");
  videodisplay.setCursor(ax, ay + 80); videodisplay.setTextColor(COLOR_TEXT_LIGHT); videodisplay.print("Press ESC to exit");
}

void drawNetworkTools() {
  videodisplay.clear(COLOR_BACKGROUND);
  videodisplay.setCursor(20, 40); videodisplay.setTextColor(COLOR_TITLE); videodisplay.print("Network Tools");
  videodisplay.setTextColor(COLOR_TEXT);
  videodisplay.setCursor(20, 60); videodisplay.print(wifiConnected ? "Status: Connected" : "Status: Disconnected");
  videodisplay.setCursor(20, 75); videodisplay.print("IP: " + WiFi.localIP().toString());
  videodisplay.setCursor(20, 130); videodisplay.setTextColor(COLOR_TEXT_LIGHT); videodisplay.print("Press ESC to exit");
}

void drawWindowDecoration(int index) {
  Window &w = windows[index];
  bool isFoc = w.focused;
  uint16_t accentColor = isFoc ? videodisplay.RGB(0, 255, 90)   : videodisplay.RGB(25, 60, 30);
  uint16_t innerBorder = isFoc ? videodisplay.RGB(0, 180, 60)  : videodisplay.RGB(15, 35, 18);
  uint16_t headerColor = isFoc ? videodisplay.RGB(10, 38, 16)  : videodisplay.RGB(5,  16, 7);
  uint16_t bodyColor   = videodisplay.RGB(5, 14, 6);
  uint16_t shadowColor = videodisplay.RGB(1,  4,  1);

  // Drop shadow (Donanımsal %50 gerçek saydam pencere gölgesi!)
  blendRectShadow50(w.x + 4, w.y + 4, w.w, w.h);

  // Body
  videodisplay.fillRoundRect(w.x, w.y, w.w, w.h, 6, bodyColor);
  
  // Çift çerçeve (Odaklı pencere parlak ve belirgin, arkadakiler soluk kenarlı)
  videodisplay.drawRoundRect(w.x, w.y, w.w, w.h, 6, accentColor);
  if (isFoc) {
    videodisplay.drawRoundRect(w.x + 1, w.y + 1, w.w - 2, w.h - 2, 5, innerBorder);
  }

  // Header bar
  videodisplay.fillRoundRect(w.x + 2, w.y + 2, w.w - 4, 20, 4, headerColor);
  // Header bottom edge
  videodisplay.line(w.x + 2, w.y + 22, w.x + w.w - 3, w.y + 22, accentColor);
  // Top highlight
  if (isFoc) {
    videodisplay.line(w.x + 3, w.y + 2, w.x + w.w - 5, w.y + 2, videodisplay.RGB(50, 200, 100));
  }

  // Title
  videodisplay.setFont(NULL);
  videodisplay.setTextSize(1);
  if (isFoc) {
    videodisplay.setTextColor(videodisplay.RGB(0, 255, 120));
    videodisplay.setCursor(w.x + 8, w.y + 7);
    videodisplay.print("* ");
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.print(w.title);
  } else {
    videodisplay.setTextColor(videodisplay.RGB(120, 150, 130));
    videodisplay.setCursor(w.x + 10, w.y + 7);
    videodisplay.print(w.title);
  }

  // Window Buttons (Top Right)
  int bx = w.x + w.w - 14, cy = w.y + 11;

  // Close Button (Red Circle)
  uint16_t cbCol = isFoc ? videodisplay.RGB(220, 40, 50) : videodisplay.RGB(110, 30, 35);
  uint16_t cbRing = isFoc ? videodisplay.RGB(255, 90, 90) : videodisplay.RGB(140, 50, 55);
  videodisplay.fillCircle(bx, cy, 6, cbCol);
  videodisplay.drawCircle(bx, cy, 6, cbRing);
  videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
  videodisplay.setCursor(bx - 3, cy - 4);
  videodisplay.print("x");

  // Maximize Button (Green Square) - only if Doom
  if (strcmp(w.appName, "Doom") == 0) {
    int mx = bx - 18;
    videodisplay.fillRect(mx - 6, cy - 6, 12, 12, videodisplay.RGB(40, 160, 40));
    videodisplay.drawRect(mx - 6, cy - 6, 12, 12, videodisplay.RGB(80, 255, 80));
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(mx - 3, cy - 4);
    videodisplay.print("+");
  }
}


void drawAppInWindow(int index) {
  Window &w = windows[index];
  drawWindowDecoration(index);
  
  int ox = w.x + 2, oy = w.y + 17;
  int innerW = w.w - 4, innerH = w.h - 19;

  if (renderExternalApp(w)) {
    // Rendered by external plugin module
  } else if (strcmp(w.appName, "Eyuditor") == 0) {


    for (int i = 0; i < min(15, eyuditorLineCount); i++) { 
      videodisplay.setCursor(ox + 5, oy + i * 10); 
      videodisplay.setTextColor(COLOR_TEXT); 
      videodisplay.print(eyuLines[i]); 
    }
  } else if (strcmp(w.appName, "File Manager") == 0) {
    renderFileManager(w);
  } else if (strcmp(w.appName, "esdos") == 0) {
    // ... ESDOS same ...
    for (int i = 0; i < min(12, esdosOutputCount); i++) { 
        videodisplay.setCursor(ox + 5, oy + i * 10); 
        videodisplay.setTextColor(COLOR_TEXT_LIGHT); 
        videodisplay.print(esdosOutput[i].c_str()); 
    }
    videodisplay.setCursor(ox + 5, oy + innerH - 10); 
    videodisplay.setTextColor(COLOR_TITLE); 
    videodisplay.print((esdosCurrentPath + "> " + esdosCommand).c_str());
  } else if (strcmp(w.appName, "Info") == 0) {
    // ── EyudiOS System Info (MODERN) ──────────────────
    int lh = 11; int y0 = oy + 4;
    auto txt = [&](int line, const char* label, String val, uint16_t vc = COLOR_TEXT) {
      videodisplay.setCursor(ox + 4, y0 + line * lh);
      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255)); videodisplay.print(label);
      videodisplay.setTextColor(vc); videodisplay.print(val.c_str());
    };
    videodisplay.fillRect(ox, oy, w.w - 2, 14, videodisplay.RGB(0, 40, 60));
    videodisplay.setCursor(ox + 4, oy + 3);
    videodisplay.setTextColor(videodisplay.RGB(0, 255, 255));
    videodisplay.print(EYUDIOS_FULL_VERSION);
    y0 = oy + 18;
    txt(0, "Chip:  ", "ESP32-S3 Dual-Core LX7");
    txt(1, "Freq:  ", "240 MHz (Xtensa 32-bit)");
    txt(2, "PSRAM: ", String(ESP.getPsramSize()/1024/1024) + " MB OPI Speed");
    txt(3, "Flash: ", String(ESP.getFlashChipSize()/1024/1024) + " MB (DIO)");
    txt(4, "WiFi:  ", wifiConnected ? WiFi.localIP().toString() : "Not Connected");
    txt(5, "Heap:  ", String(ESP.getFreeHeap()/1024) + " KB Free");
    txt(6, "VGA:   ", String(SCREEN_WIDTH) + "x" + String(SCREEN_HEIGHT) + " (" + String(vgaBitMode) + "-Bit)");
    txt(7, "OS:    ", "EyudiOS Real-time Kernel");
    txt(9, "FTP:   ", ftpRunning ? "RUNNING (Port 21)" : "IDLE");
  } else if (strcmp(w.appName, "Browser") == 0) {
    renderWebBrowser(w);
  } else if (strcmp(w.appName, "System") == 0) {
    // ── EyudiOS System Dashboard (Zengin Sistem Paneli) ─
    int curY = oy + 6;
    videodisplay.setFont(NULL);
    videodisplay.setTextSize(1);
    
    // 1. Üst Başlık Banner
    videodisplay.fillRoundRect(ox + 4, curY, innerW - 8, 18, 4, videodisplay.RGB(10, 35, 18));
    videodisplay.drawRoundRect(ox + 4, curY, innerW - 8, 18, 4, videodisplay.RGB(0, 180, 70));
    videodisplay.setTextColor(videodisplay.RGB(0, 255, 120));
    videodisplay.setCursor(ox + 10, curY + 5);
    videodisplay.print(EYUDIOS_SHORT_NAME " " EYUDIOS_VERSION " — Sistem & Donanim Paneli");
    
    uint32_t sec = millis() / 1000;
    uint32_t hr = sec / 3600;
    uint32_t mn = (sec % 3600) / 60;
    uint32_t sc = sec % 60;
    char upBuf[20];
    snprintf(upBuf, sizeof(upBuf), "Up:%02u:%02u:%02u", hr, mn, sc);
    videodisplay.setTextColor(videodisplay.RGB(180, 220, 190));
    videodisplay.setCursor(ox + innerW - 75, curY + 5);
    videodisplay.print(upBuf);
    
    curY += 23;

    // 2. RAM & CPU Kartları
    uint32_t totalHeap = ESP.getHeapSize();
    uint32_t freeHeap = ESP.getFreeHeap();
    uint32_t usedHeap = (totalHeap > freeHeap) ? (totalHeap - freeHeap) : 0;
    int heapPct = (totalHeap > 0) ? (usedHeap * 100 / totalHeap) : 0;

    uint32_t totalPsram = ESP.getPsramSize();
    uint32_t freePsram = ESP.getFreePsram();
    uint32_t usedPsram = (totalPsram > freePsram) ? (totalPsram - freePsram) : 0;
    int psramPct = (totalPsram > 0) ? (usedPsram * 100 / totalPsram) : 0;

    int cardW = (innerW - 12) / 2;
    int cardH = 68;
    
    // Sol Kart: RAM & PSRAM
    videodisplay.fillRoundRect(ox + 4, curY, cardW, cardH, 4, videodisplay.RGB(6, 18, 10));
    videodisplay.drawRoundRect(ox + 4, curY, cardW, cardH, 4, videodisplay.RGB(0, 120, 50));
    videodisplay.setTextColor(videodisplay.RGB(0, 230, 100));
    videodisplay.setCursor(ox + 8, curY + 6);
    videodisplay.print("[ BELLEK (RAM) ]");

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(ox + 8, curY + 20);
    videodisplay.print("Heap: ");
    videodisplay.setTextColor(videodisplay.RGB(200, 240, 210));
    videodisplay.print(String(usedHeap / 1024) + "/" + String(totalHeap / 1024) + "KB (" + String(heapPct) + "%)");
    
    int barW = cardW - 16;
    videodisplay.fillRect(ox + 8, curY + 31, barW, 6, videodisplay.RGB(15, 30, 20));
    int fillW = (barW * heapPct) / 100;
    uint16_t barCol = (heapPct > 85) ? videodisplay.RGB(255, 60, 60) : ((heapPct > 60) ? videodisplay.RGB(255, 180, 0) : videodisplay.RGB(0, 220, 80));
    videodisplay.fillRect(ox + 8, curY + 31, fillW, 6, barCol);
    videodisplay.drawRect(ox + 8, curY + 31, barW, 6, videodisplay.RGB(40, 90, 50));

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(ox + 8, curY + 42);
    videodisplay.print("PSRAM: ");
    if (totalPsram > 0) {
      videodisplay.setTextColor(videodisplay.RGB(200, 240, 210));
      videodisplay.print(String(usedPsram / 1024) + "/" + String(totalPsram / 1024) + "KB (" + String(psramPct) + "%)");
      int pFillW = (barW * psramPct) / 100;
      videodisplay.fillRect(ox + 8, curY + 53, barW, 6, videodisplay.RGB(15, 30, 20));
      videodisplay.fillRect(ox + 8, curY + 53, pFillW, 6, videodisplay.RGB(0, 200, 255));
      videodisplay.drawRect(ox + 8, curY + 53, barW, 6, videodisplay.RGB(0, 100, 140));
    } else {
      videodisplay.setTextColor(videodisplay.RGB(140, 140, 140));
      videodisplay.print("Yok (SRAM Yeterli)");
    }

    // Sağ Kart: İşlemci (CPU) & Sıcaklık
    int rightX = ox + 4 + cardW + 4;
    videodisplay.fillRoundRect(rightX, curY, cardW, cardH, 4, videodisplay.RGB(6, 18, 10));
    videodisplay.drawRoundRect(rightX, curY, cardW, cardH, 4, videodisplay.RGB(0, 120, 50));
    videodisplay.setTextColor(videodisplay.RGB(0, 230, 100));
    videodisplay.setCursor(rightX + 6, curY + 6);
    videodisplay.print("[ ISLEMCI (CPU) ]");

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(rightX + 6, curY + 20);
    videodisplay.print("Cip: ");
    videodisplay.setTextColor(videodisplay.RGB(220, 240, 220));
    videodisplay.print("ESP32-S3 (Dual-Core)");

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(rightX + 6, curY + 34);
    videodisplay.print("Frekans: ");
    videodisplay.setTextColor(videodisplay.RGB(0, 220, 255));
    videodisplay.print(String(ESP.getCpuFreqMHz()) + " MHz (LX7)");

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(rightX + 6, curY + 48);
    videodisplay.print("Sicaklik: ");
    float tempC = getChipTemperature();
    uint16_t tCol = (tempC > 65.0f) ? videodisplay.RGB(255, 60, 60) : ((tempC > 50.0f) ? videodisplay.RGB(255, 180, 0) : videodisplay.RGB(80, 255, 120));
    videodisplay.setTextColor(tCol);
    videodisplay.print(String(tempC, 1) + " C");

    curY += cardH + 6;

    // 3. Alt Detay Tablosu (Depolama, VGA, Ağ, FreeRTOS)
    int botH = innerH - (curY - oy) - 4;
    if (botH > 35) {
      videodisplay.fillRoundRect(ox + 4, curY, innerW - 8, botH, 4, videodisplay.RGB(4, 14, 8));
      videodisplay.drawRoundRect(ox + 4, curY, innerW - 8, botH, 4, videodisplay.RGB(0, 100, 40));

      int c1x = ox + 8;
      int c2x = ox + 8 + (innerW - 16) / 2;
      int r0 = curY + 6;
      int r1 = r0 + 13;
      int r2 = r1 + 13;
      int r3 = r2 + 13;

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c1x, r0); videodisplay.print("Flash: ");
      videodisplay.setTextColor(COLOR_TEXT);
      videodisplay.print(String(ESP.getFlashChipSize() / 1024 / 1024) + " MB @ " + String(ESP.getFlashChipSpeed() / 1000000) + "MHz");

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c1x, r1); videodisplay.print("SD Kart: ");
      videodisplay.setTextColor(COLOR_TEXT);
      if (sdCardPresent) {
        String sdModeStr = (sdMode == 2) ? "4-Bit" : ((sdMode == 1) ? "1-Bit" : "SPI");
        videodisplay.print(sdModeStr + " (" + String(sdFrequency / 1000000) + "MHz) OK");
      } else {
        videodisplay.setTextColor(videodisplay.RGB(160, 160, 160));
        videodisplay.print("Takili Degil");
      }

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c1x, r2); videodisplay.print("VGA DAC: ");
      videodisplay.setTextColor(COLOR_TEXT);
      videodisplay.print(String(SCREEN_WIDTH) + "x" + String(SCREEN_HEIGHT) + " (" + String(vgaBitMode) + "-Bit)");

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c1x, r3); videodisplay.print("Tampon: ");
      videodisplay.setTextColor(COLOR_TEXT);
      videodisplay.print(useDoubleBuffering ? "Double Buffering" : "Single Buffer");

      static String cachedSysSSID = "";
      static String cachedSysIP = "";
      static unsigned long lastSysWifiCheck = 0;
      if (lastSysWifiCheck == 0 || millis() - lastSysWifiCheck > 2000) {
        lastSysWifiCheck = millis();
        cachedSysSSID = wifiConnected ? WiFi.SSID() : "Bagli Degil";
        cachedSysIP   = wifiConnected ? WiFi.localIP().toString() : "--";
      }

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c2x, r0); videodisplay.print("Wi-Fi Agi: ");
      videodisplay.setTextColor(wifiConnected ? videodisplay.RGB(0, 255, 100) : videodisplay.RGB(255, 80, 80));
      videodisplay.print(cachedSysSSID.c_str());

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c2x, r1); videodisplay.print("IP Adresi: ");
      videodisplay.setTextColor(COLOR_TEXT);
      videodisplay.print(cachedSysIP.c_str());

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c2x, r2); videodisplay.print("Gorevler: ");
      videodisplay.setTextColor(COLOR_TEXT);
      videodisplay.print(String(uxTaskGetNumberOfTasks()) + " Aktif FreeRTOS");

      videodisplay.setTextColor(videodisplay.RGB(0, 180, 255));
      videodisplay.setCursor(c2x, r3); videodisplay.print("EyuMirror: ");
      videodisplay.setTextColor(isEyuMirrorActive() ? videodisplay.RGB(0, 255, 100) : videodisplay.RGB(140, 140, 140));
      videodisplay.print(isEyuMirrorActive() ? "AKTIF" : "PASIF");
    }

  } else if (strcmp(w.appName, "FTP") == 0) {
    // ── FTP Server Dashboard & Controller ─────────────
    int curY = oy + 6;
    videodisplay.setFont(NULL);
    videodisplay.setTextSize(1);
    
    // 1. Durum Başlığı
    uint16_t hdrBg = ftpRunning ? videodisplay.RGB(12, 45, 20) : videodisplay.RGB(40, 15, 15);
    uint16_t hdrBorder = ftpRunning ? videodisplay.RGB(0, 220, 80) : videodisplay.RGB(200, 50, 50);
    videodisplay.fillRoundRect(ox + 4, curY, innerW - 8, 22, 4, hdrBg);
    videodisplay.drawRoundRect(ox + 4, curY, innerW - 8, 22, 4, hdrBorder);
    
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(ox + 10, curY + 7);
    videodisplay.print("FTP SUNUCUSU: ");
    videodisplay.setTextColor(ftpRunning ? videodisplay.RGB(0, 255, 120) : videodisplay.RGB(255, 80, 80));
    videodisplay.print(ftpRunning ? "[ AKTIF — CALISIYOR ]" : "[ DURDURULDU ]");

    curY += 28;

    // 2. Bağlantı Bilgileri Kutusu
    videodisplay.fillRoundRect(ox + 4, curY, innerW - 8, 58, 4, videodisplay.RGB(6, 18, 10));
    videodisplay.drawRoundRect(ox + 4, curY, innerW - 8, 58, 4, videodisplay.RGB(0, 100, 45));

    videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
    videodisplay.setCursor(ox + 10, curY + 7);
    videodisplay.print("Baglanti URL: ");
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    if (wifiConnected) {
      videodisplay.print("ftp://" + WiFi.localIP().toString() + ":21/");
    } else {
      videodisplay.setTextColor(videodisplay.RGB(255, 100, 100));
      videodisplay.print("Wi-Fi Bagli Degil!");
    }

    videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
    videodisplay.setCursor(ox + 10, curY + 23);
    videodisplay.print("Kullanici: ");
    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.print("admin    ");
    videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
    videodisplay.print("Sifre: ");
    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.print("1234");

    videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
    videodisplay.setCursor(ox + 10, curY + 39);
    videodisplay.print("Kok Dizin: ");
    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.print("/ (SD Kart)    ");
    videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
    videodisplay.print("Istemci: ");
    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.print("Maks. 4");

    curY += 66;

    // 3. Etkileşimli Butonlar
    int btnW = (innerW - 16) / 2;
    int btnH = 22;

    uint16_t b1Bg = ftpRunning ? videodisplay.RGB(140, 30, 30) : videodisplay.RGB(0, 120, 50);
    uint16_t b1Border = ftpRunning ? videodisplay.RGB(255, 80, 80) : videodisplay.RGB(80, 255, 120);
    videodisplay.fillRoundRect(ox + 4, curY, btnW, btnH, 4, b1Bg);
    videodisplay.drawRoundRect(ox + 4, curY, btnW, btnH, 4, b1Border);
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(ox + 10, curY + 7);
    videodisplay.print(ftpRunning ? "[■] FTP Durdur [SPACE]" : "[▶] FTP Baslat [SPACE]");

    uint16_t b2Bg = ftpDebugMode ? videodisplay.RGB(10, 50, 60) : videodisplay.RGB(20, 25, 30);
    uint16_t b2Border = ftpDebugMode ? videodisplay.RGB(0, 220, 255) : videodisplay.RGB(60, 70, 80);
    videodisplay.fillRoundRect(ox + 4 + btnW + 8, curY, btnW, btnH, 4, b2Bg);
    videodisplay.drawRoundRect(ox + 4 + btnW + 8, curY, btnW, btnH, 4, b2Border);
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(ox + 12 + btnW + 8, curY + 7);
    videodisplay.print(ftpDebugMode ? "Debug: ACIK [D]" : "Debug: KAPALI [D]");

    curY += 28;

    // 4. Rehber
    videodisplay.setTextColor(videodisplay.RGB(80, 160, 110));
    videodisplay.setCursor(ox + 8, curY);
    videodisplay.print("Windows Dosya Gezgini veya FileZilla ile erisebilirsiniz.");

  } else if (strcmp(w.appName, "Mirror") == 0 || strcmp(w.appName, "EyuMirror") == 0) {
    // ── EyuMirror Desktop Control Panel ───────────────
    int curY = oy + 6;
    videodisplay.setFont(NULL);
    videodisplay.setTextSize(1);
    
    // Header
    bool mActive = isEyuMirrorActive();
    videodisplay.fillRoundRect(ox + 4, curY, innerW - 8, 20, 4, mActive ? videodisplay.RGB(10, 40, 25) : videodisplay.RGB(15, 20, 30));
    videodisplay.drawRoundRect(ox + 4, curY, innerW - 8, 20, 4, mActive ? videodisplay.RGB(0, 220, 100) : videodisplay.RGB(0, 150, 220));
    videodisplay.setTextColor(videodisplay.RGB(0, 255, 200));
    videodisplay.setCursor(ox + 10, curY + 6);
    videodisplay.print(EYUMIRROR_FULL_NAME " — Canli Ekran & Giris Kontrolu");
    
    curY += 26;

    // UART Kartı
    int cardW = (innerW - 12) / 2;
    int cardH = 80;
    bool uActive = isEyuMirrorSerialActive();
    videodisplay.fillRoundRect(ox + 4, curY, cardW, cardH, 4, videodisplay.RGB(8, 20, 12));
    videodisplay.drawRoundRect(ox + 4, curY, cardW, cardH, 4, uActive ? videodisplay.RGB(0, 255, 100) : videodisplay.RGB(50, 90, 60));
    videodisplay.setTextColor(videodisplay.RGB(0, 230, 120));
    videodisplay.setCursor(ox + 8, curY + 6);
    videodisplay.print("[ 1. USB SERI (UART) ]");

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(ox + 8, curY + 20);
    videodisplay.print("Durum: ");
    videodisplay.setTextColor(uActive ? videodisplay.RGB(0, 255, 100) : videodisplay.RGB(140, 140, 140));
    videodisplay.print(uActive ? "AKTIF (2M Baud)" : "PASIF");

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(ox + 8, curY + 34);
    videodisplay.print("Acilista: ");
    videodisplay.setTextColor(COLOR_TEXT_LIGHT);
    videodisplay.print(mirrorAutoStartUart ? "ON (Kayitli)" : "OFF");

    // UART Buton
    uint16_t ubBg = uActive ? videodisplay.RGB(120, 30, 30) : videodisplay.RGB(0, 100, 50);
    videodisplay.fillRoundRect(ox + 8, curY + 50, cardW - 16, 22, 3, ubBg);
    videodisplay.drawRoundRect(ox + 8, curY + 50, cardW - 16, 22, 3, uActive ? videodisplay.RGB(255, 80, 80) : videodisplay.RGB(80, 255, 120));
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(ox + 14, curY + 57);
    videodisplay.print(uActive ? "UART Kapat [U]" : "UART Baslat [U]");

    // TCP Kartı
    int rightX = ox + 4 + cardW + 4;
    bool tActive = isEyuMirrorTcpActive();
    bool tRunning = isEyuMirrorTcpServerRunning();
    videodisplay.fillRoundRect(rightX, curY, cardW, cardH, 4, videodisplay.RGB(8, 20, 12));
    videodisplay.drawRoundRect(rightX, curY, cardW, cardH, 4, tActive ? videodisplay.RGB(0, 255, 100) : (tRunning ? videodisplay.RGB(0, 200, 255) : videodisplay.RGB(50, 90, 60)));
    videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
    videodisplay.setCursor(rightX + 6, curY + 6);
    videodisplay.print("[ 2. WI-FI SOKET (TCP) ]");

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(rightX + 6, curY + 20);
    videodisplay.print("Durum: ");
    videodisplay.setTextColor(tActive ? videodisplay.RGB(0, 255, 100) : (tRunning ? videodisplay.RGB(0, 200, 255) : videodisplay.RGB(140, 140, 140)));
    videodisplay.print(tActive ? "BAGLI" : (tRunning ? "DINLIYOR" : "PASIF"));

    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.setCursor(rightX + 6, curY + 34);
    videodisplay.print("Port: ");
    videodisplay.setTextColor(COLOR_TEXT_LIGHT);
    videodisplay.print(String(mirrorTcpPort) + " | Oto:" + (mirrorAutoStartTcp ? "ON" : "OFF"));

    // TCP Buton
    uint16_t tbBg = (tActive || tRunning) ? videodisplay.RGB(120, 30, 30) : videodisplay.RGB(0, 80, 100);
    videodisplay.fillRoundRect(rightX + 6, curY + 50, cardW - 16, 22, 3, tbBg);
    videodisplay.drawRoundRect(rightX + 6, curY + 50, cardW - 16, 22, 3, (tActive || tRunning) ? videodisplay.RGB(255, 80, 80) : videodisplay.RGB(0, 200, 255));
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(rightX + 12, curY + 57);
    videodisplay.print((tActive || tRunning) ? "TCP Kapat [T]" : "TCP Baslat [T]");

    curY += cardH + 8;

    // Alt Rehber ve IP Kutusu
    videodisplay.fillRoundRect(ox + 4, curY, innerW - 8, 48, 4, videodisplay.RGB(6, 15, 22));
    videodisplay.drawRoundRect(ox + 4, curY, innerW - 8, 48, 4, videodisplay.RGB(0, 100, 140));

    videodisplay.setTextColor(videodisplay.RGB(0, 220, 255));
    videodisplay.setCursor(ox + 8, curY + 6);
    videodisplay.print("Baglanti: ");
    videodisplay.setTextColor(COLOR_TEXT);
    videodisplay.print(wifiConnected ? ("IP: " + WiFi.localIP().toString() + "  |  eyu_mirror.py") : "Wi-Fi Bagli Degil");

    videodisplay.setTextColor(videodisplay.RGB(160, 200, 180));
    videodisplay.setCursor(ox + 8, curY + 20);
    videodisplay.print("Girdi: Klavye & Fare cift yonlu aktif");

    videodisplay.setTextColor(videodisplay.RGB(100, 140, 120));
    videodisplay.setCursor(ox + 8, curY + 34);
    videodisplay.print("Kisayol: [U] UART Ac/Kapat | [T] TCP Ac/Kapat | [ESC] Kapat");
  } else if (strcmp(w.appName, "Doom") == 0) {
    // ── Doom Engine App Rendering ────────────────────
    renderDoomFrame();
  } else if (strcmp(w.appName, "Tasks") == 0) {
    drawTaskManager();
  } else if (strcmp(w.appName, "Display") == 0) {
    drawDisplaySettings();
  } else if (strcmp(w.appName, "Services") == 0) {
    drawServices();
  } else if (strcmp(w.appName, "Market") == 0) {
    drawMarket();
  } else if (strcmp(w.appName, "Retro") == 0) {
    extern void drawRetroWindow();
    drawRetroWindow();
  } else if (strcmp(w.appName, "Logs") == 0) {
    extern void drawLogsWindow(Window &w);
    drawLogsWindow(w);
  }
}

// ============================================================
// === SYSTEM LOGS WINDOW MANAGER VIEW ===
// ============================================================
int logsScrollOffset = 0;

void drawLogsWindow(Window &w) {
  int ox = w.x + 2, oy = w.y + 17;
  int innerW = w.w - 4, innerH = w.h - 19;
  videodisplay.setFont(NULL);
  videodisplay.setTextSize(1);
  
  // Üst Banner
  videodisplay.fillRoundRect(ox + 4, oy + 4, innerW - 8, 20, 3, videodisplay.RGB(10, 25, 20));
  videodisplay.drawRoundRect(ox + 4, oy + 4, innerW - 8, 20, 3, videodisplay.RGB(0, 180, 80));
  videodisplay.setTextColor(videodisplay.RGB(0, 255, 150));
  videodisplay.setCursor(ox + 10, oy + 10);
  videodisplay.print("Sistem Gunlukleri (Logs)");
  videodisplay.setTextColor(videodisplay.RGB(140, 200, 160));
  videodisplay.setCursor(ox + innerW - 145, oy + 10);
  videodisplay.print("Sayi: " + String(systemLogCount) + " | [C] Temizle");

  // Log İçerik Kutusu
  int logBoxX = ox + 4;
  int logBoxY = oy + 28;
  int logBoxW = innerW - 8;
  int logBoxH = innerH - 34;
  videodisplay.fillRoundRect(logBoxX, logBoxY, logBoxW, logBoxH, 4, videodisplay.RGB(5, 12, 8));
  videodisplay.drawRoundRect(logBoxX, logBoxY, logBoxW, logBoxH, 4, videodisplay.RGB(0, 100, 50));

  int lineHeight = 11;
  int maxVisible = (logBoxH - 8) / lineHeight;
  int total = systemLogCount;

  // Kaydırma (Scroll) sınırlandırma
  int maxScroll = max(0, total - maxVisible);
  if (logsScrollOffset > maxScroll) logsScrollOffset = maxScroll;
  if (logsScrollOffset < 0) logsScrollOffset = 0;

  int startIdx = maxScroll - logsScrollOffset;
  if (startIdx < 0) startIdx = 0;

  for (int i = 0; i < maxVisible && (startIdx + i) < total; i++) {
    int lineIdx = startIdx + i;
    String s = systemLogs[lineIdx];
    int curY = logBoxY + 5 + i * lineHeight;
    
    // Hata / Uyarı / Bilgi Renklendirmesi
    uint16_t col = COLOR_TEXT;
    if (s.indexOf("[ERR") != -1 || s.indexOf("Error") != -1 || s.indexOf("Hata") != -1 || s.startsWith("E (")) {
      col = videodisplay.RGB(255, 70, 70);
    } else if (s.indexOf("[WARN") != -1 || s.startsWith("W (")) {
      col = videodisplay.RGB(255, 200, 50);
    } else if (s.indexOf("[BOOT") != -1 || s.indexOf("[SYS") != -1) {
      col = videodisplay.RGB(0, 220, 255);
    } else if (s.indexOf("[NET") != -1 || s.indexOf("[WIFI") != -1) {
      col = videodisplay.RGB(80, 255, 120);
    }
    videodisplay.setTextColor(col);
    videodisplay.setCursor(logBoxX + 6, curY);

    int maxChars = (logBoxW - 12) / 6;
    if ((int)s.length() > maxChars) s = s.substring(0, maxChars - 1) + "~";
    videodisplay.print(s.c_str());
  }

  // Kaydırma Çubuğu (Scrollbar)
  if (total > maxVisible) {
    int barH = max(8, (logBoxH * maxVisible) / total);
    int barY = logBoxY + 2 + ((logBoxH - barH - 4) * (maxScroll - logsScrollOffset)) / (maxScroll > 0 ? maxScroll : 1);
    videodisplay.fillRect(logBoxX + logBoxW - 4, barY, 3, barH, videodisplay.RGB(0, 200, 100));
  }
}

void handleLogsWindowInput(ParsedKey key) {
  if (key.isEscape) {
    for (int i = 0; i < windowCount; i++) {
      if (strcmp(windows[i].appName, "Logs") == 0) { closeWindow(i); break; }
    }
    return;
  }
  if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0)) {
    logsScrollOffset++;
    desktopNeedsRedraw = true;
  } else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1)) {
    if (logsScrollOffset > 0) logsScrollOffset--;
    desktopNeedsRedraw = true;
  } else if (key.normalizedKey == "c" || key.normalizedKey == "C") {
    systemLogCount = 0;
    logsScrollOffset = 0;
    desktopNeedsRedraw = true;
  } else if (key.normalizedKey == "PAGEUP") {
    logsScrollOffset += 5;
    desktopNeedsRedraw = true;
  } else if (key.normalizedKey == "PAGEDOWN") {
    logsScrollOffset = max(0, logsScrollOffset - 5);
    desktopNeedsRedraw = true;
  }
}

// ============================================================
// === EYUMARKET (SCRIPT LAUNCHER & LIBRARY STORE) ===
// ============================================================
static bool marketDownloaded[MAX_MARKET_ITEMS];

void updateMarketDownloadedStatus() {
  if (!sdCardPresent) {
    for (int i = 0; i < MAX_MARKET_ITEMS; i++) marketDownloaded[i] = false;
    return;
  }
  bool gotSd = (sdMutex && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(1000)) == pdTRUE);
  for (int i = 0; i < marketScriptCount; i++) {
    bool isLib = (marketTypes && marketTypes[i] == "lib");
    String localPath = isLib ? ("/libs/" + marketFiles[i]) : ("/" + marketFiles[i]);
    if (SD.exists(localPath)) {
      File f = SD.open(localPath);
      marketDownloaded[i] = (f && f.size() > 0);
      if (f) f.close();
    } else {
      marketDownloaded[i] = false;
    }
  }
  if (gotSd) xSemaphoreGive(sdMutex);
}

void scanMarketScripts() {
  marketScriptCount = 0;
  if (WiFi.status() != WL_CONNECTED) {
    logToFile("[MARKET] WiFi not connected. Scanning local files only.");
    // Fallback: Scan local SD card for existing scripts & libraries
    if (sdCardPresent) {
      bool gotSd = (sdMutex && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(1000)) == pdTRUE);
      // 1. Scan Apps in "/"
      File root = SD.open("/");
      if (root) {
        while (true) {
          File f = root.openNextFile();
          if (!f) break;
          String n = String(f.name());
          if (!f.isDirectory() && (n.endsWith(".eyu") || n.endsWith(".EYU"))) {
            marketScripts[marketScriptCount] = n.substring(0, n.length() - 4); // friendly name
            marketFiles[marketScriptCount] = n;
            marketDescs[marketScriptCount] = "Yerel Uygulama (Offline)";
            marketUrls[marketScriptCount] = "";
            marketTypes[marketScriptCount] = "app";
            marketScriptCount++;
          }
          f.close();
          if (marketScriptCount >= MAX_MARKET_ITEMS) break;
        }
        root.close();
      }

      // 2. Scan Libs in "/libs"
      if (marketScriptCount < MAX_MARKET_ITEMS && SD.exists("/libs")) {
        File libDir = SD.open("/libs");
        if (libDir) {
          while (true) {
            File f = libDir.openNextFile();
            if (!f) break;
            String n = String(f.name());
            if (!f.isDirectory() && (n.endsWith(".eyu") || n.endsWith(".EYU"))) {
              marketScripts[marketScriptCount] = n.substring(0, n.length() - 4);
              marketFiles[marketScriptCount] = n;
              marketDescs[marketScriptCount] = "Yerel Kutuphane (Offline)";
              marketUrls[marketScriptCount] = "";
              marketTypes[marketScriptCount] = "lib";
              marketScriptCount++;
            }
            f.close();
            if (marketScriptCount >= MAX_MARKET_ITEMS) break;
          }
          libDir.close();
        }
      }
      if (gotSd) xSemaphoreGive(sdMutex);
    }
    updateMarketDownloadedStatus();
    return;
  }

  WiFiClientSecure secureClient;
  secureClient.setInsecure();

  HTTPClient http;
  http.setTimeout(12000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.begin(secureClient, "https://raw.githubusercontent.com/6eyp6/EyuMarket/main/market.json");
  http.addHeader("User-Agent", EYUDIOS_USER_AGENT);
  
  int httpCode = http.GET();
  if (httpCode == 200) {
    String payload = http.getString();
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);
    if (!error) {
      JsonArray arr = doc.as<JsonArray>();
      for (JsonVariant val : arr) {
        if (marketScriptCount >= MAX_MARKET_ITEMS) break;
        // Skip comment objects or invalid entries without name/filename
        if (val["name"].isNull() || val["filename"].isNull()) continue;

        marketScripts[marketScriptCount] = val["name"].as<String>();
        marketFiles[marketScriptCount] = val["filename"].as<String>();
        marketDescs[marketScriptCount] = val["desc"].as<String>();
        String mUrl = val["url"].as<String>();
        if (mUrl.indexOf("/refs/heads/") != -1) {
          mUrl.replace("/refs/heads/", "/");
        }
        marketUrls[marketScriptCount] = mUrl;

        // Determine category: app vs lib
        String mType = "app";
        if (!val["type"].isNull()) {
          mType = val["type"].as<String>();
        } else if (!val["category"].isNull()) {
          String cat = val["category"].as<String>();
          if (cat.equalsIgnoreCase("lib") || cat.equalsIgnoreCase("libs") || cat.equalsIgnoreCase("library") || cat.equalsIgnoreCase("kutuphane")) {
            mType = "lib";
          }
        }
        if (mType.equalsIgnoreCase("lib") || mUrl.indexOf("/libs/") != -1 || marketFiles[marketScriptCount].startsWith("lib_")) {
          mType = "lib";
        } else {
          mType = "app";
        }
        marketTypes[marketScriptCount] = mType;
        marketScriptCount++;
      }
    } else {
      logToFile("[MARKET] JSON Parse Error: " + String(error.c_str()));
    }
  } else {
    logToFile("[MARKET] HTTP Error: " + String(httpCode));
  }
  http.end();
  updateMarketDownloadedStatus();
}

void drawMarket() {
  int idx = -1;
  for(int i=0; i<windowCount; i++) if(strcmp(windows[i].appName, "Market")==0) { idx = i; break; }
  if(idx == -1) return;
  Window &w = windows[idx];
  int ox = w.x + 2, oy = w.y + 24;
  int ww = w.w - 4, wh = w.h - 26;

  videodisplay.fillRect(ox, oy, ww, wh, videodisplay.RGB(14, 18, 32));

  // --- TAB BAR (TUMU / UYGULAMALAR / KUTUPHANELER) ---
  int tabH = 20;
  int tabY = oy + 2;
  int tabGap = 3;
  int tabW = (ww - 8 - 2 * tabGap) / 3;

  const char* tabTitles[3] = { "TUMU", "UYGULAMALAR", "KUTUPHANELER" };
  for (int k = 0; k < 3; k++) {
    int tx = ox + 4 + k * (tabW + tabGap);
    bool isActive = (marketActiveTab == k);

    uint16_t tBg, tBorder, tText;
    if (isActive) {
      if (k == 0)      { tBg = videodisplay.RGB(25, 80, 160);  tBorder = videodisplay.RGB(60, 150, 255); }
      else if (k == 1) { tBg = videodisplay.RGB(0, 110, 140);  tBorder = videodisplay.RGB(0, 220, 240);  }
      else             { tBg = videodisplay.RGB(110, 30, 150); tBorder = videodisplay.RGB(200, 100, 255); }
      tText = videodisplay.RGB(255, 255, 255);
    } else {
      tBg = videodisplay.RGB(22, 28, 48);
      tBorder = videodisplay.RGB(45, 55, 80);
      tText = videodisplay.RGB(140, 150, 175);
    }

    videodisplay.fillRoundRect(tx, tabY, tabW, tabH, 3, tBg);
    videodisplay.drawRoundRect(tx, tabY, tabW, tabH, 3, tBorder);

    // Center text in tab
    int textLen = strlen(tabTitles[k]);
    int tOffX = (tabW - textLen * 6) / 2;
    videodisplay.setTextColor(tText);
    videodisplay.setCursor(tx + max(2, tOffX), tabY + 6);
    videodisplay.print(tabTitles[k]);
  }

  // --- FILTER ITEMS ACCORDING TO ACTIVE TAB ---
  int filteredIndices[MAX_MARKET_ITEMS];
  int filteredCount = 0;
  for (int i = 0; i < marketScriptCount; i++) {
    if (marketActiveTab == 0) {
      filteredIndices[filteredCount++] = i;
    } else if (marketActiveTab == 1 && (marketTypes == nullptr || marketTypes[i] == "app")) {
      filteredIndices[filteredCount++] = i;
    } else if (marketActiveTab == 2 && (marketTypes != nullptr && marketTypes[i] == "lib")) {
      filteredIndices[filteredCount++] = i;
    }
  }

  if (filteredCount == 0) {
    videodisplay.setCursor(ox + 16, oy + 45);
    videodisplay.setTextColor(videodisplay.RGB(180, 190, 215));
    if (marketActiveTab == 1) videodisplay.print("Uygulama bulunamadi.");
    else if (marketActiveTab == 2) videodisplay.print("Kutuphane bulunamadi.");
    else videodisplay.print("Hicbir oge bulunamadi.");
    return;
  }

  // --- RENDER ITEMS LIST ---
  int listStartY = oy + tabH + 6;
  int cardH = 36;
  int cardGap = 4;
  int maxVisible = (wh - (tabH + 10)) / (cardH + cardGap);
  if (maxVisible < 1) maxVisible = 1;

  // Clamp selection and scroll
  if (marketSelection >= filteredCount) marketSelection = max(0, filteredCount - 1);
  if (marketSelection < 0) marketSelection = 0;
  if (marketSelection < marketScrollOffset) marketScrollOffset = marketSelection;
  if (marketSelection >= marketScrollOffset + maxVisible) marketScrollOffset = marketSelection - maxVisible + 1;
  int maxScroll = max(0, filteredCount - maxVisible);
  if (marketScrollOffset > maxScroll) marketScrollOffset = maxScroll;
  if (marketScrollOffset < 0) marketScrollOffset = 0;

  marketHoverIdx = -1;
  for (int v = 0; v < maxVisible && (v + marketScrollOffset) < filteredCount; v++) {
    int itemIdx = v + marketScrollOffset;
    int rawIdx = filteredIndices[itemIdx];
    int rx = ox + 4;
    int ry = listStartY + v * (cardH + cardGap);
    int rw = ww - 8;

    bool hov = (mouseX >= rx && mouseX <= rx + rw && mouseY >= ry && mouseY <= ry + cardH);
    bool sel = (itemIdx == marketSelection);
    if (hov) {
      marketHoverIdx = itemIdx;
      marketSelection = itemIdx;
      sel = true;
    }

    uint16_t cardBg = sel ? videodisplay.RGB(35, 48, 82) : videodisplay.RGB(19, 25, 42);
    uint16_t cardBorder = sel ? videodisplay.RGB(0, 210, 255) : videodisplay.RGB(45, 55, 82);
    videodisplay.fillRoundRect(rx, ry, rw, cardH, 4, cardBg);
    videodisplay.drawRoundRect(rx, ry, rw, cardH, 4, cardBorder);

    bool isLib = (marketTypes && marketTypes[rawIdx] == "lib");

    // Badge: [APP] (Cyan) vs [LIB] (Purple)
    int badgeW = 28, badgeH = 13;
    int badgeX = rx + 6, badgeY = ry + 5;
    uint16_t badgeBg = isLib ? videodisplay.RGB(110, 30, 160) : videodisplay.RGB(0, 110, 150);
    videodisplay.fillRoundRect(badgeX, badgeY, badgeW, badgeH, 3, badgeBg);
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(badgeX + 4, badgeY + 3);
    videodisplay.print(isLib ? "LIB" : "APP");

    // Script Name
    videodisplay.setCursor(badgeX + badgeW + 6, ry + 5);
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    String name = marketScripts[rawIdx];
    if (name.length() > 24) name = name.substring(0, 21) + "...";
    videodisplay.print(name.c_str());

    // Description
    videodisplay.setCursor(rx + 6, ry + 21);
    videodisplay.setTextColor(videodisplay.RGB(145, 160, 195));
    String desc = marketDescs[rawIdx];
    if (desc.length() > 36) desc = desc.substring(0, 33) + "...";
    videodisplay.print(desc.c_str());

    // Action button on the right
    bool isDown = (rawIdx < MAX_MARKET_ITEMS) ? marketDownloaded[rawIdx] : false;
    int btnW = 54, btnH = 20;
    int btnX = rx + rw - btnW - 6, btnY = ry + (cardH - btnH) / 2;

    if (!isDown) {
      videodisplay.fillRoundRect(btnX, btnY, btnW, btnH, 3, videodisplay.RGB(0, 80, 120));
      videodisplay.drawRoundRect(btnX, btnY, btnW, btnH, 3, videodisplay.RGB(0, 200, 255));
      videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
      videodisplay.setCursor(btnX + 11, btnY + 6);
      videodisplay.print("INDIR");
    } else {
      if (isLib) {
        videodisplay.fillRoundRect(btnX, btnY, btnW, btnH, 3, videodisplay.RGB(60, 25, 90));
        videodisplay.drawRoundRect(btnX, btnY, btnW, btnH, 3, videodisplay.RGB(180, 110, 250));
        videodisplay.setTextColor(videodisplay.RGB(230, 200, 255));
        videodisplay.setCursor(btnX + 11, btnY + 6);
        videodisplay.print("YUKLU");
      } else {
        videodisplay.fillRoundRect(btnX, btnY, btnW, btnH, 3, videodisplay.RGB(10, 90, 45));
        videodisplay.drawRoundRect(btnX, btnY, btnW, btnH, 3, videodisplay.RGB(40, 240, 110));
        videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
        videodisplay.setCursor(btnX + 9, btnY + 6);
        videodisplay.print("BASLAT");
      }
    }
  }

  // Visual scroll indicator if more items exist
  if (filteredCount > maxVisible) {
    int scrollbarH = wh - (tabH + 12);
    int thumbH = max(10, scrollbarH * maxVisible / filteredCount);
    int thumbY = listStartY + (scrollbarH - thumbH) * marketScrollOffset / maxScroll;
    videodisplay.fillRect(ox + ww - 3, listStartY, 2, scrollbarH, videodisplay.RGB(35, 45, 65));
    videodisplay.fillRect(ox + ww - 3, thumbY, 2, thumbH, videodisplay.RGB(0, 200, 255));
  }
}

void handleMarketClick(int x, int y) {
  int idx = -1;
  for (int i = 0; i < windowCount; i++) {
    if (strcmp(windows[i].appName, "Market") == 0) { idx = i; break; }
  }
  if (idx == -1) return;
  Window &w = windows[idx];
  int ox = w.x + 2, oy = w.y + 24;
  int ww = w.w - 4, wh = w.h - 26;

  int tabH = 20;
  int tabY = oy + 2;
  int tabGap = 3;
  int tabW = (ww - 8 - 2 * tabGap) / 3;

  // Check if click was on Tab Bar
  if (x > 0 && y > 0 && y >= tabY && y <= tabY + tabH && x >= ox + 4 && x <= ox + ww - 4) {
    int clickedX = x - (ox + 4);
    int clickedTab = clickedX / (tabW + tabGap);
    if (clickedTab >= 0 && clickedTab < 3) {
      marketActiveTab = clickedTab;
      marketSelection = 0;
      marketScrollOffset = 0;
      desktopNeedsRedraw = true;
      return;
    }
  }

  // Filter indices based on active tab
  int filteredIndices[MAX_MARKET_ITEMS];
  int filteredCount = 0;
  for (int i = 0; i < marketScriptCount; i++) {
    if (marketActiveTab == 0) {
      filteredIndices[filteredCount++] = i;
    } else if (marketActiveTab == 1 && (marketTypes == nullptr || marketTypes[i] == "app")) {
      filteredIndices[filteredCount++] = i;
    } else if (marketActiveTab == 2 && (marketTypes != nullptr && marketTypes[i] == "lib")) {
      filteredIndices[filteredCount++] = i;
    }
  }

  if (filteredCount == 0) return;

  int targetFilteredIdx = marketSelection;
  int listStartY = oy + tabH + 6;
  int cardH = 36;
  int cardGap = 4;

  // If clicked with mouse inside the cards list
  if (x > 0 && y > 0 && y >= listStartY) {
    int slot = (y - listStartY) / (cardH + cardGap);
    int candidate = marketScrollOffset + slot;
    if (candidate >= 0 && candidate < filteredCount) {
      targetFilteredIdx = candidate;
      marketSelection = candidate;
    }
  }

  if (targetFilteredIdx < 0 || targetFilteredIdx >= filteredCount) return;
  int rawIdx = filteredIndices[targetFilteredIdx];

  bool isLib = (marketTypes && marketTypes[rawIdx] == "lib");
  String localFile = isLib ? ("/libs/" + marketFiles[rawIdx]) : ("/" + marketFiles[rawIdx]);
  String downloadUrl = marketUrls[rawIdx];
  if (downloadUrl.indexOf("/refs/heads/") != -1) {
    downloadUrl.replace("/refs/heads/", "/");
  }

  bool localExists = (rawIdx < MAX_MARKET_ITEMS) ? marketDownloaded[rawIdx] : false;
  if (!localExists && SD.exists(localFile)) {
    File chk = SD.open(localFile);
    if (chk && chk.size() > 0) localExists = true;
    if (chk) chk.close();
  }

  // If not downloaded or file is empty, download it!
  if (downloadUrl.length() > 0 && !localExists) {
    logCatf(LOG_NET, "[MARKET] Downloading: %s -> %s", downloadUrl.c_str(), localFile.c_str());

    videodisplay.fillRoundRect(50, 80, 300, 90, 8, videodisplay.RGB(20, 30, 60));
    videodisplay.drawRoundRect(50, 80, 300, 90, 8, videodisplay.RGB(0, 200, 255));
    videodisplay.setTextColor(videodisplay.RGB(0, 255, 220));
    videodisplay.setCursor(65, 100);
    videodisplay.print(isLib ? "Kutuphane Indiriliyor..." : "Uygulama Indiriliyor...");
    videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
    videodisplay.setCursor(65, 120);
    videodisplay.print(marketFiles[rawIdx].c_str());
    videodisplay.setTextColor(videodisplay.RGB(180, 190, 220));
    videodisplay.setCursor(65, 140);
    videodisplay.print(isLib ? "Hedef: /libs/" : "Hedef: /");
    videodisplay.show();

    WiFiClientSecure secureClient;
    secureClient.setInsecure();

    HTTPClient http;
    http.setTimeout(20000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.begin(secureClient, downloadUrl);
    http.addHeader("User-Agent", EYUDIOS_USER_AGENT);
    int code = http.GET();

    if (code == 200) {
      bool gotSd = (sdMutex && xSemaphoreTake(sdMutex, pdMS_TO_TICKS(5000)) == pdTRUE);
      if (isLib && !SD.exists("/libs")) {
        SD.mkdir("/libs");
      }
      if (SD.exists(localFile)) {
        SD.remove(localFile);
      }
      File f = SD.open(localFile, FILE_WRITE);
      if (f) {
        int bytesWritten = http.writeToStream(&f);
        f.flush();
        f.close();
        logCatf(LOG_NET, "[MARKET] Download successful! Bytes: %d", bytesWritten);
        if (rawIdx < MAX_MARKET_ITEMS) marketDownloaded[rawIdx] = true;

        if (!isLib) {
          addDesktopScript(marketScripts[rawIdx], localFile);
        } else {
          // Visual confirmation for library download
          videodisplay.fillRoundRect(40, 75, 320, 105, 8, videodisplay.RGB(25, 15, 45));
          videodisplay.drawRoundRect(40, 75, 320, 105, 8, videodisplay.RGB(190, 90, 255));
          videodisplay.setTextColor(videodisplay.RGB(220, 150, 255));
          videodisplay.setCursor(55, 95);
          videodisplay.print("Kutuphane /libs/ Klasorune Yuklendi!");
          videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
          videodisplay.setCursor(55, 120);
          videodisplay.print("Dosya: " + localFile);
          videodisplay.setTextColor(videodisplay.RGB(100, 255, 180));
          videodisplay.setCursor(55, 145);
          videodisplay.print("Kullanim: IMPORT " + marketFiles[rawIdx]);
          videodisplay.show();
          delay(2000);
        }
        desktopNeedsRedraw = true;
      } else {
        logCat(LOG_NET, "[MARKET] Failed to open local file for writing.");
      }
      if (gotSd) xSemaphoreGive(sdMutex);
    } else {
      logCatf(LOG_NET, "[MARKET] Download failed, HTTP Code: %d for URL: %s", code, downloadUrl.c_str());
      videodisplay.fillRoundRect(30, 70, 340, 130, 8, videodisplay.RGB(35, 10, 15));
      videodisplay.drawRoundRect(30, 70, 340, 130, 8, videodisplay.RGB(255, 60, 60));
      videodisplay.setTextColor(videodisplay.RGB(255, 100, 100));
      videodisplay.setCursor(45, 85);
      videodisplay.print("EyuMarket: Indirme Hatasi!");
      videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
      videodisplay.setCursor(45, 105);
      videodisplay.print("Durum: HTTP ");
      videodisplay.print(code);
      if (code == 404) videodisplay.print(" (Dosya Bulunamadi)");
      else if (code == -1) videodisplay.print(" (Baglanti Hatasi)");
      else videodisplay.print(" (Sunucu Hatasi)");
      videodisplay.setCursor(45, 125);
      videodisplay.setTextColor(videodisplay.RGB(180, 220, 255));
      videodisplay.print("Dosya: " + marketFiles[rawIdx]);
      videodisplay.setCursor(45, 150);
      videodisplay.setTextColor(videodisplay.RGB(255, 200, 80));
      videodisplay.print("URL ve ag baglantisini kontrol edin.");
      videodisplay.show();
      delay(2500);
      desktopNeedsRedraw = true;
    }
    http.end();
  }

  updateMarketDownloadedStatus();

  // If already exists on SD card
  if (SD.exists(localFile)) {
    File fchk = SD.open(localFile);
    bool validSize = (fchk && fchk.size() > 0);
    if (fchk) fchk.close();

    if (validSize) {
      if (!isLib) {
        logCatf(LOG_NET, "[MARKET] Running: %s", localFile.c_str());
        addDesktopScript(marketScripts[rawIdx], localFile);
        desktopNeedsRedraw = true;
        extern void runEyuScript(String fullPath);
        runEyuScript(localFile);
      } else {
        videodisplay.fillRoundRect(40, 75, 320, 105, 8, videodisplay.RGB(20, 15, 35));
        videodisplay.drawRoundRect(40, 75, 320, 105, 8, videodisplay.RGB(160, 100, 255));
        videodisplay.setTextColor(videodisplay.RGB(220, 180, 255));
        videodisplay.setCursor(55, 95);
        videodisplay.print("Kutuphane Zaten Yuklu ve Hazir!");
        videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
        videodisplay.setCursor(55, 120);
        videodisplay.print("Konum: " + localFile);
        videodisplay.setTextColor(videodisplay.RGB(80, 240, 160));
        videodisplay.setCursor(55, 145);
        videodisplay.print("IMPORT " + marketFiles[rawIdx] + " ile cagirabilirsiniz.");
        videodisplay.show();
        delay(1800);
        desktopNeedsRedraw = true;
      }
    }
  }
}

void handleMarketInput(ParsedKey key) {
  if (key.isEscape) {
    for (int i = 0; i < windowCount; i++) {
      if (strcmp(windows[i].appName, "Market") == 0) { closeWindow(i); break; }
    }
    return;
  }

  // Count filtered items
  int filteredCount = 0;
  for (int i = 0; i < marketScriptCount; i++) {
    if (marketActiveTab == 0) filteredCount++;
    else if (marketActiveTab == 1 && (marketTypes == nullptr || marketTypes[i] == "app")) filteredCount++;
    else if (marketActiveTab == 2 && (marketTypes != nullptr && marketTypes[i] == "lib")) filteredCount++;
  }

  // Window metrics
  int idx = -1;
  for (int i = 0; i < windowCount; i++) {
    if (strcmp(windows[i].appName, "Market") == 0) { idx = i; break; }
  }
  int maxVisible = 4;
  if (idx != -1) {
    int wh = windows[idx].h - 26;
    maxVisible = (wh - 26) / 40;
    if (maxVisible < 1) maxVisible = 1;
  }

  if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0)) {
    if (marketSelection > 0) marketSelection--;
    if (marketSelection < marketScrollOffset) marketScrollOffset = marketSelection;
    desktopNeedsRedraw = true;
  }
  else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1)) {
    if (marketSelection < filteredCount - 1) marketSelection++;
    if (marketSelection >= marketScrollOffset + maxVisible) marketScrollOffset = marketSelection - maxVisible + 1;
    desktopNeedsRedraw = true;
  }
  else if (key.normalizedKey == "LEFT" || (key.isArrow && key.arrowDirection == 2)) {
    if (marketActiveTab > 0) {
      marketActiveTab--;
      marketSelection = 0;
      marketScrollOffset = 0;
      desktopNeedsRedraw = true;
    }
  }
  else if (key.normalizedKey == "RIGHT" || (key.isArrow && key.arrowDirection == 3)) {
    if (marketActiveTab < 2) {
      marketActiveTab++;
      marketSelection = 0;
      marketScrollOffset = 0;
      desktopNeedsRedraw = true;
    }
  }
  else if (key.normalizedKey == "TAB") {
    marketActiveTab = (marketActiveTab + 1) % 3;
    marketSelection = 0;
    marketScrollOffset = 0;
    desktopNeedsRedraw = true;
  }
  else if (key.isEnter) {
    handleMarketClick(0, 0); // Execute selected item
  }
}

// This is no longer used in the new WM system, but kept for compatibility
void drawCurrentApplication() {
  if (focusedWindowIndex != -1) drawAppInWindow(focusedWindowIndex);
}

void renderBootMenu() {
  drawBootMenu();
  drawCursor();
  videodisplay.show();
  prevMouseX = mouseX; prevMouseY = mouseY;
}

void renderMenu() {
  // Her kareyi back buffer'da çiz (Masaüstü arka planı + Menü kutusu)
  renderDesktop();
  drawMenu();
  drawCursor();
  videodisplay.show();
  prevMouseX = mouseX; prevMouseY = mouseY;
}

void renderApplication() {
  if (windowCount <= 0 || windowCount > MAX_WINDOWS) {
    windowCount = 0;
    return;
  }
  // Arka plandaki pencereleri önce çiz (kenarları ve başlıkları arkada kalsın)
  for (int i = 0; i < windowCount; i++) {
    if (i != focusedWindowIndex) {
      drawAppInWindow(i);
    }
  }
  // Aktif (odaklı) pencereyi en üstte çiz
  if (focusedWindowIndex >= 0 && focusedWindowIndex < windowCount) {
    drawAppInWindow(focusedWindowIndex);
  }
  if (showVirtualKeyboard) {
    drawVirtualKeyboard();
  }
}


void handleSystemLogsInput(ParsedKey key) {
  if (key.isEscape) {
    showSystemLogs = false;
    currentApp = "";
    desktopNeedsRedraw = true;
  }
}

void drawInputDriverWaitingScreen() {
  // Premium dark-blue/space background
  videodisplay.fillScreen(videodisplay.RGB(10, 14, 28));
  
  // Outer frame glow
  videodisplay.drawRect(5, 5, SCREEN_WIDTH - 10, SCREEN_HEIGHT - 10, videodisplay.RGB(0, 120, 180));
  videodisplay.drawRect(6, 6, SCREEN_WIDTH - 12, SCREEN_HEIGHT - 12, videodisplay.RGB(0, 80, 120));
  
  // Icon / Graphic (simple beautiful shapes)
  int cx = SCREEN_WIDTH / 2;
  int cy = 70;
  // Draw simulated gamepad
  videodisplay.fillRoundRect(cx - 30, cy - 15, 60, 30, 8, videodisplay.RGB(20, 30, 55));
  videodisplay.drawRoundRect(cx - 30, cy - 15, 60, 30, 8, videodisplay.RGB(0, 200, 255));
  videodisplay.fillCircle(cx - 15, cy, 6, videodisplay.RGB(0, 120, 200)); // Left stick
  videodisplay.fillCircle(cx + 15, cy, 6, videodisplay.RGB(0, 120, 200)); // Right stick
  
  // Title text
  videodisplay.setFont(NULL);
  videodisplay.setTextSize(2);
  videodisplay.setTextColor(videodisplay.RGB(0, 200, 255));
  const char* title = "Waiting for Driver...";
  videodisplay.setCursor(cx - 95, 110);
  videodisplay.print(title);
  
  // Status info
  videodisplay.setTextSize(1);
  videodisplay.setTextColor(videodisplay.RGB(255, 255, 255));
  videodisplay.setCursor(50, 140);
  videodisplay.print("Target Driver: ");
  videodisplay.setTextColor(videodisplay.RGB(0, 255, 128));
  if (currentInputDriver == 0) videodisplay.print("Normal (Kbd + Mouse)");
  else if (currentInputDriver == 1) videodisplay.print("Controllers (USB)");
  else if (currentInputDriver == 2) videodisplay.print("Bluetooth Dongle");
  
  // Animated loading bar
  int barWidth = 240;
  int barHeight = 8;
  int barX = cx - barWidth / 2;
  int barY = 160;
  videodisplay.drawRect(barX, barY, barWidth, barHeight, videodisplay.RGB(100, 100, 100));
  
  // Animate indicator based on millis
  int speedOffset = (millis() / 5) % (barWidth + 40);
  for (int i = 0; i < 4; i++) {
    int pulseX = barX + speedOffset - (i * 12);
    if (pulseX >= barX + 1 && pulseX < barX + barWidth - 1) {
      videodisplay.fillRect(pulseX, barY + 1, 8, barHeight - 2, videodisplay.RGB(0, 200, 255));
    }
  }
  
  // Info text box
  videodisplay.fillRect(cx - 150, 185, 300, 75, videodisplay.RGB(15, 20, 38));
  videodisplay.drawRect(cx - 150, 185, 300, 75, videodisplay.RGB(35, 45, 70));
  
  videodisplay.setTextColor(videodisplay.RGB(200, 200, 200));
  videodisplay.setCursor(cx - 140, 195);
  videodisplay.print("1. Connect Arduino Leonardo/Uno to your PC.");
  videodisplay.setCursor(cx - 140, 210);
  videodisplay.print("2. Upload new driver using Arduino IDE.");
  videodisplay.setCursor(cx - 140, 225);
  videodisplay.print("3. Screen will close automatically.");
  
  videodisplay.setCursor(cx - 140, 245);
  videodisplay.setTextColor(videodisplay.RGB(255, 100, 100));
  videodisplay.print("Press [ESC] to cancel.");
}

