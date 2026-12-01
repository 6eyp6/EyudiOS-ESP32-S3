#include "VideoPlayer.h"
#include <esp_task_wdt.h>
#include <esp_rom_tjpgd.h>

typedef esp_rom_tjpgd_dec_t JDEC;
typedef esp_rom_tjpgd_rect_t JRECT;
typedef esp_rom_tjpgd_result_t JRESULT;

typedef uint32_t UINT;
typedef uint8_t BYTE;

#ifndef JDR_OK
  #define JDR_OK 0
#endif
#define jd_prepare esp_rom_tjpgd_prepare
#define jd_decomp esp_rom_tjpgd_decomp

bool videoPlaying = false;
bool videoPaused = false;
static String currentVideoPath = "";
static int currentVideoFps = 25;

extern String esdosFullPath(String p);

#include <HTTPClient.h>

// TJPGD Callback Data Struct
struct JpegDecodeContext {
  File* file;
  WiFiClient* stream;
  uint8_t* buffer;
  size_t bufSize;
  size_t bufPos;
  size_t bufLen;
  uint8_t* frameBuffer;
};

// TJPGD Input Stream Callback (RAM Buffer Zero-Copy Mode)
static UINT tjpgdInFunc(JDEC* jd, BYTE* buff, UINT nbyte) {
  JpegDecodeContext* ctx = (JpegDecodeContext*)jd->device;
  if (!ctx || ctx->bufPos >= ctx->bufLen) return 0;

  if (!buff) {
    // If buff is NULL, TJPGD wants to skip 'nbyte' bytes in the stream
    UINT avail = ctx->bufLen - ctx->bufPos;
    UINT skip = min((UINT)nbyte, avail);
    ctx->bufPos += skip;
    return skip;
  }

  UINT avail = ctx->bufLen - ctx->bufPos;
  UINT toCopy = min((UINT)nbyte, avail);
  memcpy(buff, ctx->buffer + ctx->bufPos, toCopy);
  ctx->bufPos += toCopy;
  return toCopy;
}

// TJPGD Output Render Callback (Direct Hardware DMA Backbuffer Fast Copy)
static UINT tjpgdOutFunc(JDEC* jd, void* bitmap, JRECT* rect) {
  JpegDecodeContext* ctx = (JpegDecodeContext*)jd->device;
  if (!ctx || !ctx->frameBuffer) return 1;

  uint8_t* rgb24 = (uint8_t*)bitmap;
  int width = rect->right - rect->left + 1;
  int height = rect->bottom - rect->top + 1;

  uint32_t imgW = jd->width;
  uint32_t imgH = jd->height;

  // 1:1 Ölçekleme (Video çözünürlüğü == Ekran çözünürlüğü) için ultra hızlı render
  if (imgW == (uint32_t)SCREEN_WIDTH && imgH == (uint32_t)SCREEN_HEIGHT) {
    for (int y = 0; y < height; y++) {
      int dstY = rect->top + y;
      uint8_t* lineDest = ctx->frameBuffer + (dstY * SCREEN_WIDTH) + rect->left;
      uint8_t* srcPtr = rgb24 + (y * width * 3);
      for (int x = 0; x < width; x++) {
        uint8_t r3 = srcPtr[0] >> 5;
        uint8_t g3 = srcPtr[1] >> 5;
        uint8_t b2 = srcPtr[2] >> 6;
        lineDest[x] = (r3 & 0x07) | ((g3 & 0x07) << 3) | ((b2 & 0x03) << 6);
        srcPtr += 3;
      }
    }
    return 1;
  }

  // Farklı çözünürlükler için ölçeklemeli render
  for (int y = 0; y < height; y++) {
    int srcY = rect->top + y;
    int dstY = (srcY * SCREEN_HEIGHT) / imgH;
    if (dstY < 0 || dstY >= SCREEN_HEIGHT) continue;

    uint8_t* lineDest = ctx->frameBuffer + (dstY * SCREEN_WIDTH);

    for (int x = 0; x < width; x++) {
      int srcX = rect->left + x;
      int dstX = (srcX * SCREEN_WIDTH) / imgW;
      if (dstX < 0 || dstX >= SCREEN_WIDTH) continue;

      uint8_t r = rgb24[(y * width + x) * 3 + 0];
      uint8_t g = rgb24[(y * width + x) * 3 + 1];
      uint8_t b = rgb24[(y * width + x) * 3 + 2];

      uint8_t r3 = r >> 5;
      uint8_t g3 = g >> 5;
      uint8_t b2 = b >> 6;
      lineDest[dstX] = (r3 & 0x07) | ((g3 & 0x07) << 3) | ((b2 & 0x03) << 6);
    }
  }
  return 1;
}

// High-Performance Stream & Playback Engine for ESP32S3 VGA
bool playVideo(const String& path, int targetFps, const String& audioPath) {
  String fullPath = path;
  bool isHttp = fullPath.startsWith("http://") || fullPath.startsWith("https://");

  if (!isHttp && !sdCardPresent && !usbPresent) {
    addEsdosOutput("HATA: Depolama birimi bulunamadi!");
    return false;
  }

  if (!isHttp && !fullPath.startsWith("/")) {
    fullPath = "/" + fullPath;
  }

  // Support for video playlist / config files (.txt)
  String audioUrl = "";
  bool enableAudio = (fullPath.indexOf("-audio") != -1) || (audioPath.length() > 0);
  fullPath.replace("-audio", "");
  fullPath.trim();

  if (audioPath.length() > 0 && audioPath != "auto") {
    audioUrl = audioPath;
  }

  if (!isHttp && fullPath.endsWith(".txt")) {
    File playlistFile = SD.open(fullPath);
    if (playlistFile) {
      addEsdosOutput("Video konfigürasyonu okunuyor: " + fullPath);
      String streamUrl = "";
      while (playlistFile.available()) {
        String line = playlistFile.readStringUntil('\n');
        line.trim();
        if (line.startsWith("audio=") || line.startsWith("sound=")) {
          int eq = line.indexOf('=');
          if (eq != -1) audioUrl = line.substring(eq + 1);
          audioUrl.trim();
        } else if (line.startsWith("http://") || line.startsWith("https://") || line.startsWith("url=") || line.startsWith("stream=")) {
          int eq = line.indexOf('=');
          if (eq != -1) streamUrl = line.substring(eq + 1);
          else streamUrl = line;
          streamUrl.trim();
        }
      }
      playlistFile.close();

      if (streamUrl.length() > 0) {
        addEsdosOutput("Akiş adresi bulundu: " + streamUrl);
        fullPath = streamUrl;
        isHttp = fullPath.startsWith("http://") || fullPath.startsWith("https://");
      } else {
        addEsdosOutput("HATA: " + fullPath + " içerisinde geçerli video bağlantısı bulunamadı!");
        return false;
      }
    }
  }

  // Audio stream start (when -audio flag is passed, audioPath is given, or audio= is specified in .txt)
  if (enableAudio || audioUrl.length() > 0) {
    if (audioUrl.length() == 0 && isHttp) {
      int slashIdx = fullPath.lastIndexOf('/');
      if (slashIdx != -1) {
        audioUrl = fullPath.substring(0, slashIdx) + "/audio";
      }
    }
    if (audioUrl.length() > 0) {
      if (!audioUrl.startsWith("http://") && !audioUrl.startsWith("https://")) {
        audioUrl = esdosFullPath(audioUrl);
      }
      addEsdosOutput("Eşzamanlı ses başlatılıyor: " + audioUrl);
      extern bool audioPlay(String path);
      audioPlay(audioUrl);
    }
  }

  if (isHttp && !wifiConnected) {
    addEsdosOutput("HATA: Web video akisi icin WiFi baglantisi gerekli!");
    return false;
  }

  File f;
  WiFiClient tcpClient;
  WiFiClient* httpStream = nullptr;

  if (isHttp) {
    logCatf(LOG_VIDEO, "Web Akisi Baglaniyor: %s", fullPath.c_str());
    addEsdosOutput("Web Akisi Baglaniyor: " + fullPath);

    // Parse host, port, path from URL
    String host = "";
    int port = 80;
    String uri = "/";

    int protocolEnd = fullPath.indexOf("://");
    String urlNoProtocol = (protocolEnd != -1) ? fullPath.substring(protocolEnd + 3) : fullPath;

    int slashPos = urlNoProtocol.indexOf('/');
    if (slashPos != -1) {
      host = urlNoProtocol.substring(0, slashPos);
      uri = urlNoProtocol.substring(slashPos);
    } else {
      host = urlNoProtocol;
    }

    int colonPos = host.indexOf(':');
    if (colonPos != -1) {
      port = host.substring(colonPos + 1).toInt();
      host = host.substring(0, colonPos);
    }

    logCatf(LOG_VIDEO, "TCP Socket Baglantisi: Host=%s, Port=%d, URI=%s", host.c_str(), port, uri.c_str());
    if (!tcpClient.connect(host.c_str(), port)) {
      logCat(LOG_VIDEO, "HATA: TCP Soket baglantisi kurulamadi!");
      addEsdosOutput("HATA: HTTP Soket baglantisi kurulamadi!");
      return false;
    }

    // Send HTTP GET request
    tcpClient.printf("GET %s HTTP/1.1\r\nHost: %s:%d\r\nUser-Agent: " EYUDIOS_USER_AGENT_SHORT "\r\nConnection: keep-alive\r\n\r\n", uri.c_str(), host.c_str(), port);

    // Skip HTTP Response Headers (read until \r\n\r\n)
    unsigned long headerStart = millis();
    bool headersPassed = false;
    String headerBuf = "";
    while (tcpClient.connected() && millis() - headerStart < 5000) {
      if (tcpClient.available()) {
        char c = tcpClient.read();
        headerBuf += c;
        if (headerBuf.endsWith("\r\n\r\n")) {
          headersPassed = true;
          break;
        }
      } else {
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    }

    if (!headersPassed) {
      logCat(LOG_VIDEO, "HATA: HTTP Yanit basliklari okunamadi veya zaman asimi!");
      addEsdosOutput("HATA: HTTP Yanit zaman asimi!");
      tcpClient.stop();
      return false;
    }

    httpStream = &tcpClient;
    logCat(LOG_VIDEO, "HTTP Soket Akisi Basariyla Acildi!");
  } else {
    f = SD.open(fullPath);
    if (!f) {
      logCatf(LOG_VIDEO, "HATA: Video dosyasi acilamadi: %s", fullPath.c_str());
      addEsdosOutput("HATA: Video dosyasi acilamadi: " + fullPath);
      return false;
    }
  }

  String lowerPath = fullPath;
  lowerPath.toLowerCase();
  bool isMjpeg = lowerPath.endsWith(".mjpeg") || lowerPath.endsWith(".jpg") || lowerPath.endsWith(".avi") || isHttp;

  uint32_t fileSize = isHttp ? 0 : f.size();
  addEsdosOutput("Video baslatiliyor (" + String(isMjpeg ? "MJPEG Hardware Dec" : "RAW RGB332") + "): " + fullPath);
  addEsdosOutput("[ESC: Cikis | BOŞLUK: Duraklat/Devam]");

  // Frame Buffer allocation
  size_t frameBufSize = SCREEN_WIDTH * SCREEN_HEIGHT;
  uint8_t* rawFrameBuffer = (uint8_t*)heap_caps_malloc(frameBufSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!rawFrameBuffer) rawFrameBuffer = (uint8_t*)malloc(frameBufSize);

  if (!rawFrameBuffer) {
    f.close();
    addEsdosOutput("HATA: Yetersiz RAM/PSRAM! Frame buffer ayrilamadi.");
    return false;
  }

  uint8_t* jpegPool = nullptr;
  uint8_t* jpegWorkBuf = nullptr;
  uint8_t* readChunk = nullptr;

  if (isMjpeg) {
    jpegPool = (uint8_t*)heap_caps_malloc(65536, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!jpegPool) jpegPool = (uint8_t*)malloc(65536);
    
    // Allocate 4KB work buffer in high-speed internal DRAM
    jpegWorkBuf = (uint8_t*)heap_caps_malloc(4096, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!jpegWorkBuf) jpegWorkBuf = (uint8_t*)malloc(4096);

    readChunk = (uint8_t*)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!readChunk) readChunk = (uint8_t*)malloc(4096);
  }

  videoPlaying = true;
  videoPaused = false;
  currentVideoPath = fullPath;
  currentVideoFps = (targetFps > 0 && targetFps <= 60) ? targetFps : 25;

  bool oldShowEsdos = showEsdos;
  viewerExitRequested = false;
  viewerPauseToggleRequested = false;
  bmpPreviewActive = true;

  // Drain launch Enter/click bounce & clear key states before starting video loop
  unsigned long drainStart = millis();
  while (millis() - drainStart < 150) {
    pumpBlockingViewerInputs(false);
    viewerExitRequested = false;
    viewerPauseToggleRequested = false;
    heldKeys[0x28] = false;
    heldKeys[0x29] = false;
    heldKeys[0x2C] = false;
    lastKeyDownHID = 0;
    keyEventAvailable = false;
    scriptKeyAvailable = false;
    scriptKeyBuffer = "";
    vTaskDelay(pdMS_TO_TICKS(10));
  }

  uint32_t frameDelayMs = 1000 / currentVideoFps;
  uint32_t frameCount = 0;
  unsigned long videoStartTime = millis();

  // Dynamic FPS Counter Variables
  uint32_t realTimeFps = 0;
  uint32_t fpsFrameCounter = 0;
  unsigned long fpsTimer = millis();

  // Primary High-Speed Video Stream Loop
  auto streamAvailable = [&]() -> bool {
    if (isHttp) return httpStream && (httpStream->connected() || httpStream->available());
    return f.available();
  };

  auto readStreamBytes = [&](uint8_t* dest, size_t len) -> size_t {
    if (isHttp && httpStream) {
      return httpStream->readBytes((char*)dest, len);
    }
    return f.read(dest, len);
  };

  while (streamAvailable() && videoPlaying) {
    pumpBlockingViewerInputs(true);

    // Check keyboard input for controls (ESC/Q/Backspace = Exit, Space/P/Enter = Pause/Resume)
    if (viewerExitRequested || heldKeys[0x29] || lastKeyDownHID == 0x29 ||
        (scriptKeyAvailable && (scriptKeyBuffer == "escape" || scriptKeyBuffer == "\x1b"))) {
      viewerExitRequested = false;
      viewerPauseToggleRequested = false;
      heldKeys[0x29] = false;
      lastKeyDownHID = 0;
      scriptKeyAvailable = false;
      break;
    }
    if (viewerPauseToggleRequested || heldKeys[0x2C] || lastKeyDownHID == 0x2C) {
      videoPaused = !videoPaused;
      viewerPauseToggleRequested = false;
      heldKeys[0x2C] = false;
      lastKeyDownHID = 0;
      if (videoPaused) {
        if (systemMutex) xSemaphoreTakeRecursive(systemMutex, pdMS_TO_TICKS(100));
        videodisplay.fillRect(SCREEN_WIDTH / 2 - 78, SCREEN_HEIGHT / 2 - 14, 156, 28, videodisplay.RGB(10, 15, 25));
        videodisplay.drawRect(SCREEN_WIDTH / 2 - 78, SCREEN_HEIGHT / 2 - 14, 156, 28, videodisplay.RGB(0, 220, 255));
        videodisplay.setTextSize(1);
        videodisplay.setTextColor(videodisplay.RGB(255, 220, 40));
        videodisplay.setCursor(SCREEN_WIDTH / 2 - 66, SCREEN_HEIGHT / 2 - 8);
        videodisplay.print("DURAKLATILDI (PAUSE)");
        videodisplay.setTextColor(videodisplay.RGB(180, 220, 255));
        videodisplay.setCursor(SCREEN_WIDTH / 2 - 66, SCREEN_HEIGHT / 2 + 3);
        videodisplay.print("SPACE: Devam | ESC: Cik");
        videodisplay.show();
        if (systemMutex) xSemaphoreGiveRecursive(systemMutex);
      }
      vTaskDelay(pdMS_TO_TICKS(120));
    }

    if (videoPaused) {
      esp_task_wdt_reset();
      vTaskDelay(pdMS_TO_TICKS(25));
      continue;
    }

    unsigned long frameStart = millis();
    bool frameValid = false;
    memset(rawFrameBuffer, 0, frameBufSize);

    if (isMjpeg && jpegPool && jpegWorkBuf && readChunk) {
      int soi = -1;
      size_t jpegLen = 0;
      
      if (isHttp && httpStream) {
        // High-speed HTTP Multipart Header Stripper & Robust SOI/EOI Scanner
        unsigned long readStart = millis();
        bool foundSoi = false;

        while (httpStream->connected() && millis() - readStart < 3000 && jpegLen < 64000) {
          int avail = httpStream->available();
          if (avail > 0) {
            int toRead = min(avail, 2048);
            int rd = httpStream->readBytes((char*)readChunk, toRead);
            for (int i = 0; i < rd; i++) {
              uint8_t b = readChunk[i];

              if (!foundSoi) {
                if (jpegLen == 0 && b == 0xFF) {
                  jpegPool[0] = 0xFF;
                  jpegLen = 1;
                } else if (jpegLen == 1 && b == 0xD8) {
                  jpegPool[1] = 0xD8;
                  jpegLen = 2;
                  soi = 0;
                  foundSoi = true;
                } else if (jpegLen == 1 && b == 0xFF) {
                  jpegPool[0] = 0xFF;
                  jpegLen = 1;
                } else {
                  jpegLen = 0;
                }
              } else {
                if (jpegLen < 64000) {
                  jpegPool[jpegLen++] = b;
                  // JPEG karesinin erken kesilmesini önlemek için minimum 1000 bayt uzunluk şartı
                  if (jpegLen >= 1000 && jpegPool[jpegLen - 2] == 0xFF && jpegPool[jpegLen - 1] == 0xD9) {
                    goto jpeg_frame_ready;
                  }
                }
              }
            }
          } else {
            pumpBlockingViewerInputs(false);
            if (viewerExitRequested || heldKeys[0x29] || lastKeyDownHID == 0x29) {
              videoPlaying = false;
              break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
          }
        }
      } else {
        // SD File MJPEG chunk parsing
        while (f.available() && jpegLen < 32000) {
          size_t toRead = f.read(readChunk, 4096);
          if (toRead == 0) break;

          for (size_t i = 0; i < toRead; i++) {
            if (jpegLen < 32000) {
              jpegPool[jpegLen++] = readChunk[i];
              if (jpegLen >= 2 && jpegPool[jpegLen - 2] == 0xFF && jpegPool[jpegLen - 1] == 0xD8) {
                soi = jpegLen - 2;
              }
              if (soi >= 0 && jpegLen >= 4 && jpegPool[jpegLen - 2] == 0xFF && jpegPool[jpegLen - 1] == 0xD9) {
                size_t unusedBytes = toRead - (i + 1);
                if (unusedBytes > 0) {
                  f.seek(f.position() - unusedBytes);
                }
                goto jpeg_frame_ready;
              }
            }
          }
        }
      }

jpeg_frame_ready:
      if (soi >= 0 && jpegLen > 4) {
        if (systemMutex) xSemaphoreTakeRecursive(systemMutex, portMAX_DELAY);

        // 🛑 TJPGD DEKODERİ KESİNLİKLE CANLI DMA TAMPONUNA YAZMAYACAK!
        // Çözüm işlemi tamamen ekran dışındaki off-screen 'rawFrameBuffer' RAM alanına yapılır.
        JpegDecodeContext ctx;
        ctx.file = nullptr;
        ctx.stream = nullptr;
        ctx.buffer = jpegPool;
        ctx.bufSize = jpegLen;
        ctx.bufPos = 0;
        ctx.bufLen = jpegLen;
        ctx.frameBuffer = rawFrameBuffer; // Pure off-screen RAM buffer

        static uint32_t lastLogMs = 0;
        bool shouldLog = (millis() - lastLogMs > 2000);

        JDEC jdec;
        JRESULT res = jd_prepare(&jdec, tjpgdInFunc, jpegWorkBuf, 4096, &ctx);
        if (res == JDR_OK) {
          size_t headerOffset = ctx.bufPos;
          if (shouldLog) {
            logCatf(LOG_VIDEO, "JPEG Ok: %d B, Boyut: %ux%u, Head: %02X %02X %02X %02X, Tail: %02X %02X, HeaderOffset: %u",
                    jpegLen, jdec.width, jdec.height,
                    jpegPool[0], jpegPool[1], jpegPool[2], jpegPool[3],
                    jpegPool[jpegLen - 2], jpegPool[jpegLen - 1], headerOffset);
          }

          ctx.bufPos = headerOffset;
          res = jd_decomp(&jdec, tjpgdOutFunc, 0);
          if (res == JDR_OK) {
            frameValid = true;

            // 🚀 TEK ATOMİK AKTARIM (Atomic Off-Screen Frame Copy):
            // Kare çözümü + OSD çizimi tamamen bittikten sonra tek bir hızlı döngüyle DMA tamponuna kopyalanır.
            int backIdx = videodisplay.base.backBuffer;
            if (videodisplay.base.dmaBuffer) {
              for (int y = 0; y < SCREEN_HEIGHT; y++) {
                uint8_t* lineDest = videodisplay.base.dmaBuffer->getLineAddr8(y, backIdx);
                if (lineDest) {
                  memcpy(lineDest, rawFrameBuffer + (y * SCREEN_WIDTH), SCREEN_WIDTH);
                }
              }

              // OSD Katmanı (Canlı Saniye & Dinamik Gerçek Zamanlı FPS Göstergesi)
              uint32_t sec = (millis() - videoStartTime) / 1000;
              uint32_t mm = sec / 60;
              uint32_t ss = sec % 60;
              char osdStr[32];
              snprintf(osdStr, sizeof(osdStr), "%02u:%02u | %uFPS", mm, ss, realTimeFps);

              videodisplay.fillRect(SCREEN_WIDTH - 95, 4, 90, 16, videodisplay.RGB(10, 15, 25));
              videodisplay.drawRect(SCREEN_WIDTH - 95, 4, 90, 16, videodisplay.RGB(0, 180, 255));
              videodisplay.setTextSize(1);
              videodisplay.setTextColor(videodisplay.RGB(0, 240, 255));
              videodisplay.setCursor(SCREEN_WIDTH - 90, 8);
              videodisplay.print(osdStr);

              videodisplay.base.dmaBuffer->flush(backIdx);
            }
            videodisplay.show();
          } else {
            logCatf(LOG_VIDEO, "JPEG Decomp Hatasi: %d (Len: %d B, Dim: %ux%u, PosAfterDecomp: %u, HeaderOffset: %u)", 
                    res, jpegLen, jdec.width, jdec.height, ctx.bufPos, headerOffset);
          }
        } else {
          logCatf(LOG_VIDEO, "JPEG Prepare Hatasi: %d (Len: %d B, Head: %02X %02X %02X %02X)",
                  res, jpegLen, jpegPool[0], jpegPool[1], jpegPool[2], jpegPool[3]);
        }

        if (shouldLog) lastLogMs = millis();
        if (systemMutex) xSemaphoreGiveRecursive(systemMutex);
      }
    } else {
      // High-speed RAW RGB332 scanline stream
      size_t bytesRead = readStreamBytes(rawFrameBuffer, frameBufSize);
      if (bytesRead > 0) frameValid = true;
    }

    if (!isMjpeg && frameValid && rawFrameBuffer) {
      // Direct Doom Engine Style High-Speed Memory Copy for RAW Streams
      if (systemMutex) xSemaphoreTakeRecursive(systemMutex, portMAX_DELAY);
      int backIdx = videodisplay.base.backBuffer;
      if (videodisplay.base.dmaBuffer) {
        for (int y = 0; y < SCREEN_HEIGHT; y++) {
          uint8_t* lineDest = videodisplay.base.dmaBuffer->getLineAddr8(y, backIdx);
          if (lineDest) {
            memcpy(lineDest, rawFrameBuffer + (y * SCREEN_WIDTH), SCREEN_WIDTH);
          }
        }

        // Render OSD directly onto backBuffer BEFORE page flip
        uint32_t sec = (millis() - videoStartTime) / 1000;
        uint32_t mm = sec / 60;
        uint32_t ss = sec % 60;
        char osdStr[32];
        snprintf(osdStr, sizeof(osdStr), "%02u:%02u | %uFPS", mm, ss, realTimeFps);

        videodisplay.fillRect(SCREEN_WIDTH - 95, 4, 90, 16, videodisplay.RGB(10, 15, 25));
        videodisplay.drawRect(SCREEN_WIDTH - 95, 4, 90, 16, videodisplay.RGB(0, 180, 255));
        videodisplay.setTextSize(1);
        videodisplay.setTextColor(videodisplay.RGB(0, 240, 255));
        videodisplay.setCursor(SCREEN_WIDTH - 90, 8);
        videodisplay.print(osdStr);

        videodisplay.base.dmaBuffer->flush(backIdx);
      }
      videodisplay.show();
      if (systemMutex) xSemaphoreGiveRecursive(systemMutex);
    }

    frameCount++;
    fpsFrameCounter++;
    if (millis() - fpsTimer >= 1000) {
      realTimeFps = fpsFrameCounter;
      fpsFrameCounter = 0;
      fpsTimer = millis();
    }
    esp_task_wdt_reset();

    // Dynamic Frame Rate Control & Pacing
    unsigned long elapsed = millis() - frameStart;
    if (elapsed < frameDelayMs) {
      vTaskDelay(pdMS_TO_TICKS(frameDelayMs - elapsed));
    } else {
      taskYIELD();
    }
  }

  // Cleanup & Exit
  extern void audioStop();
  audioStop();

  if (rawFrameBuffer) free(rawFrameBuffer);
  if (jpegPool) free(jpegPool);
  if (jpegWorkBuf) free(jpegWorkBuf);
  if (readChunk) free(readChunk);
  if (isHttp) {
    tcpClient.stop();
  } else {
    f.close();
  }

  videoPlaying = false;
  videoPaused = false;
  viewerExitRequested = false;
  viewerPauseToggleRequested = false;
  bmpPreviewActive = false;
  showEsdos = oldShowEsdos;
  esdosNeedsRedraw = true;
  desktopNeedsRedraw = true;
  staticBackgroundDrawn = false;

  unsigned long totalTime = (millis() - videoStartTime) / 1000;
  if (totalTime == 0) totalTime = 1;
  float avgFps = (float)frameCount / (float)totalTime;

  char summary[128];
  snprintf(summary, sizeof(summary), "Video tamamlandi: %u kare (Ort. %.1f FPS)", frameCount, avgFps);
  addEsdosOutput(String(summary));

  return true;
}

void stopVideo() {
  videoPlaying = false;
  videoPaused = false;
}

void pauseVideo() {
  if (videoPlaying) videoPaused = true;
}

void resumeVideo() {
  if (videoPlaying) videoPaused = false;
}

String videoStatus() {
  if (!videoPlaying) return "Durum: Video Oynatılmıyor.";
  return "Oynatılıyor: " + currentVideoPath + " (" + String(currentVideoFps) + " FPS) " + (videoPaused ? "[DURAKLATILDI]" : "[AKTİF]");
}
