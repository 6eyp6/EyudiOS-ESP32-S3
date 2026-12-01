#include "EyuMirrorService.h"
#include "Globals.h"
#include "SystemConfig.h"
#include "LogService.h"
#include <WiFi.h>
#include <WiFiServer.h>
#include <WiFiClient.h>

static bool eyuMirrorSerialActive = false;
static bool eyuMirrorTcpEnabled = false;
static bool eyuMirrorTcpActive = false;
static bool tcpServerStarted = false;
static WiFiServer mirrorTcpServer(EYU_MIRROR_TCP_PORT);
static WiFiClient mirrorTcpClient;

static unsigned long lastMirrorFrameTime = 0;
static uint16_t frameCounter = 0;
static const unsigned long FRAME_INTERVAL_MS = 33; // ~30 FPS yüksek hız

void initEyuMirror() {
    eyuMirrorSerialActive = false;
    eyuMirrorTcpEnabled = false;
    eyuMirrorTcpActive = false;
    tcpServerStarted = false;
    lastMirrorFrameTime = 0;
    frameCounter = 0;
}

void startEyuMirror() {
    if (eyuMirrorSerialActive) return;
    eyuMirrorSerialActive = true;
    lastMirrorFrameTime = millis();
    Serial.setTxBufferSize(16384);
    Serial.setRxBufferSize(4096);
    Serial.flush();
    Serial.updateBaudRate(2000000);
    delay(30);
    logCat(LOG_SYS, "EyuMirror Seri servisi baslatildi (2000000 Baud).");
}

void stopEyuMirror() {
    if (!eyuMirrorSerialActive) return;
    eyuMirrorSerialActive = false;
    Serial.flush();
    Serial.updateBaudRate(115200);
    delay(30);
    logCat(LOG_SYS, "EyuMirror Seri servisi durduruldu (115200 Baud).");
}

void startEyuMirrorTcp() {
    eyuMirrorTcpEnabled = true;
    eyuMirrorTcpActive = true;
    if (WiFi.status() == WL_CONNECTED && !tcpServerStarted) {
        mirrorTcpServer.begin(mirrorTcpPort);
        mirrorTcpServer.setNoDelay(true);
        tcpServerStarted = true;
        logCat(LOG_SYS, "EyuMirror TCP sunucusu baslatildi (Port " + String(mirrorTcpPort) + ").");
    }
}

void stopEyuMirrorTcp() {
    eyuMirrorTcpEnabled = false;
    eyuMirrorTcpActive = false;
    if (mirrorTcpClient) {
        mirrorTcpClient.stop();
    }
    if (tcpServerStarted) {
        mirrorTcpServer.stop();
        tcpServerStarted = false;
    }
    logCat(LOG_SYS, "EyuMirror TCP sunucusu durduruldu.");
}

bool isEyuMirrorSerialActive() {
    return eyuMirrorSerialActive;
}

bool isEyuMirrorTcpActive() {
    return eyuMirrorTcpActive && mirrorTcpClient && mirrorTcpClient.connected();
}

bool isEyuMirrorTcpServerRunning() {
    return tcpServerStarted;
}

bool isEyuMirrorActive() {
    return eyuMirrorSerialActive || isEyuMirrorTcpActive();
}

void eyuMirrorProcessIncoming() {
    // --- 1. TCP Sunucu Yönetimi & İstemci Bağlantıları ---
    if (WiFi.status() == WL_CONNECTED) {
        if (eyuMirrorTcpEnabled && !tcpServerStarted) {
            mirrorTcpServer.begin(mirrorTcpPort);
            mirrorTcpServer.setNoDelay(true);
            tcpServerStarted = true;
            logCat(LOG_SYS, "EyuMirror TCP sunucusu baslatildi (Port " + String(mirrorTcpPort) + ").");
        }
        
        if (tcpServerStarted && mirrorTcpServer.hasClient()) {
            WiFiClient newClient = mirrorTcpServer.accept();
            if (newClient) {
                if (mirrorTcpClient && mirrorTcpClient.connected()) {
                    mirrorTcpClient.stop();
                }
                mirrorTcpClient = newClient;
                mirrorTcpClient.setNoDelay(true);
                eyuMirrorTcpActive = true;
                logCat(LOG_SYS, "EyuMirror TCP istemcisi baglandi.");
            }
        }
    } else {
        if (tcpServerStarted) {
            if (mirrorTcpClient) mirrorTcpClient.stop();
            mirrorTcpServer.stop();
            tcpServerStarted = false;
            eyuMirrorTcpActive = false;
        }
    }

    // --- 2. TCP İstemciden Gelen Komutları Oku ---
    if (mirrorTcpClient && mirrorTcpClient.connected()) {
        static String tcpIncomingBuf = "";
        while (mirrorTcpClient.available()) {
            char c = (char)mirrorTcpClient.read();
            if (c == '\n') {
                tcpIncomingBuf.trim();
                if (tcpIncomingBuf.length() > 0) {
                    if (tcpIncomingBuf == "MIRROR_START" || tcpIncomingBuf == "mirror on") {
                        eyuMirrorTcpActive = true;
                    } else if (tcpIncomingBuf == "MIRROR_STOP" || tcpIncomingBuf == "mirror off") {
                        eyuMirrorTcpActive = false;
                    } else if (eyuMirrorTcpActive) {
                        processSerialInput(tcpIncomingBuf);
                    }
                }
                tcpIncomingBuf = "";
            } else if (c != '\r') {
                tcpIncomingBuf += c;
                if (tcpIncomingBuf.length() > 128) tcpIncomingBuf = "";
            }
        }
    } else if (eyuMirrorTcpActive && !eyuMirrorTcpEnabled) {
        eyuMirrorTcpActive = false;
    }

    // --- 3. USB Seri Porttan Gelen Komutları Oku ---
    static String serialIncomingBuf = "";
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n') {
            serialIncomingBuf.trim();
            if (serialIncomingBuf.length() > 0) {
                if (serialIncomingBuf == "MIRROR_START" || serialIncomingBuf == "mirror on") {
                    startEyuMirror();
                } else if (serialIncomingBuf == "MIRROR_STOP" || serialIncomingBuf == "mirror off") {
                    stopEyuMirror();
                } else if (eyuMirrorSerialActive) {
                    processSerialInput(serialIncomingBuf);
                }
            }
            serialIncomingBuf = "";
        } else if (c != '\r') {
            serialIncomingBuf += c;
            if (serialIncomingBuf.length() > 128) serialIncomingBuf = "";
        }
    }
}

void eyuMirrorSendFrame() {
    bool sendSerial = eyuMirrorSerialActive;
    bool sendTcp = eyuMirrorTcpActive && mirrorTcpClient && mirrorTcpClient.connected();

    if (!sendSerial && !sendTcp) return;
    if (!videodisplay.base.dmaBuffer) return;

    unsigned long now = millis();
    if (now - lastMirrorFrameTime < FRAME_INTERVAL_MS) return;
    lastMirrorFrameTime = now;

    // Aktif ekranda gosterilen on-tamponu (front buffer) al
    int b = (videodisplay.base.bufferCount > 1) 
            ? ((videodisplay.base.backBuffer + videodisplay.base.bufferCount - 1) % videodisplay.base.bufferCount) 
            : 0;

    int width = SCREEN_WIDTH;
    int height = SCREEN_HEIGHT;

    // --- 1. Frame Header (10 Bayt) ---
    // [0x55, 0xAA, 0x4D, 0x52] + FrameID(2B) + Width(2B) + Height(2B)
    uint8_t frameHdr[10] = {
        0x55, 0xAA, 0x4D, 0x52,
        (uint8_t)(frameCounter & 0xFF), (uint8_t)((frameCounter >> 8) & 0xFF),
        (uint8_t)(width & 0xFF), (uint8_t)((width >> 8) & 0xFF),
        (uint8_t)(height & 0xFF), (uint8_t)((height >> 8) & 0xFF)
    };

    // TCP tamponu (Soket basina yazma cagrilarini azaltmak ve paket parcalanmasini onlemek icin 4KB tampon)
    static uint8_t tcpTxBuf[4096];
    size_t tcpTxBufLen = 0;

    auto flushTcp = [&]() {
        if (tcpTxBufLen > 0 && sendTcp) {
            size_t written = mirrorTcpClient.write(tcpTxBuf, tcpTxBufLen);
            if (written == 0) {
                eyuMirrorTcpActive = false;
                mirrorTcpClient.stop();
                sendTcp = false;
            }
            tcpTxBufLen = 0;
        }
    };

    auto writeTcp = [&](const uint8_t* data, size_t len) {
        if (!sendTcp) return;
        if (tcpTxBufLen + len > sizeof(tcpTxBuf)) {
            flushTcp();
            if (!sendTcp) return;
            if (len >= sizeof(tcpTxBuf)) {
                size_t written = mirrorTcpClient.write(data, len);
                if (written == 0) {
                    eyuMirrorTcpActive = false;
                    mirrorTcpClient.stop();
                    sendTcp = false;
                }
                return;
            }
        }
        memcpy(&tcpTxBuf[tcpTxBufLen], data, len);
        tcpTxBufLen += len;
    };

    if (sendSerial) Serial.write(frameHdr, 10);
    if (sendTcp) writeTcp(frameHdr, 10);

    frameCounter++;

    // --- 2. Satır Paketleri (Sync + Y + Len + RLE + XOR CRC) ---
    uint8_t linePkt[830];

    for (int y = 0; y < height; y++) {
        uint8_t* line = videodisplay.base.dmaBuffer->getLineAddr8(y, b);
        int rleLen = 0;
        uint8_t* rleData = &linePkt[6]; // RLE verisini doğrudan paket içine yaz

        if (line) {
            int x = 0;
            while (x < width && rleLen < 816) {
                uint8_t color = line[x];
                uint8_t count = 1;
                while (x + count < width && line[x + count] == color && count < 255) {
                    count++;
                }
                rleData[rleLen++] = count;
                rleData[rleLen++] = color;
                x += count;
            }
        } else {
            // Boş satır koruması
            rleData[rleLen++] = 255;
            rleData[rleLen++] = 0;
            if (width > 255) {
                rleData[rleLen++] = (width - 255);
                rleData[rleLen++] = 0;
            }
        }

        // Checksum hesapla (LineY ^ Len ^ data bytes)
        uint8_t chk = (uint8_t)(y & 0xFF) ^ (uint8_t)((y >> 8) & 0xFF) ^
                      (uint8_t)(rleLen & 0xFF) ^ (uint8_t)((rleLen >> 8) & 0xFF);
        for (int i = 0; i < rleLen; i++) {
            chk ^= rleData[i];
        }

        // Satır Başlığı: [0xAA, 0x55] (2B Sync) + LineY(2B) + RleLen(2B)
        linePkt[0] = 0xAA;
        linePkt[1] = 0x55;
        linePkt[2] = (uint8_t)(y & 0xFF);
        linePkt[3] = (uint8_t)((y >> 8) & 0xFF);
        linePkt[4] = (uint8_t)(rleLen & 0xFF);
        linePkt[5] = (uint8_t)((rleLen >> 8) & 0xFF);
        linePkt[6 + rleLen] = chk;

        size_t pktLen = 6 + rleLen + 1;
        if (sendSerial) Serial.write(linePkt, pktLen);
        if (sendTcp) writeTcp(linePkt, pktLen);
    }

    // --- 3. Frame Footer (4 Bayt) ---
    const uint8_t footer[4] = {0x4D, 0x52, 0xAA, 0x55};
    if (sendSerial) Serial.write(footer, 4);
    if (sendTcp) {
        writeTcp(footer, 4);
        flushTcp();
    }
}
