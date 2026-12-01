#include "UdpLogService.h"
#include "Globals.h"

uint16_t udpLogPort = 514;
bool udpLogServiceRunning = false;
QueueHandle_t udpLogQueue = NULL;
TaskHandle_t udpLogTaskHandle = NULL;

static void udpLogTaskFunc(void* pvParameters) {
    WiFiUDP logSocket;
    bool socketBound = false;

    IPAddress lastClientIP;
    uint16_t lastClientPort = 0;
    bool clientSubscribed = false;
    UdpLogMsg msg;

    while (udpLogServiceRunning) {
        bool isWifiReady = (wifiConnected && WiFi.status() == WL_CONNECTED);

        if (isWifiReady) {
            if (!socketBound) {
                if (logSocket.begin(udpLogPort)) {
                    socketBound = true;
                    logCatf(LOG_NET, "Core %d uzerinde UDP Debug Servisi baglandi (Port: %d)", xPortGetCoreID(), udpLogPort);
                }
            }

            if (socketBound) {
                // 1. Gelen UDP istemci isteklerini işle (PING, GETLOGS, SUBSCRIBE)
                int packetSize = logSocket.parsePacket();
                if (packetSize > 0) {
                    char rxBuf[128];
                    int len = logSocket.read(rxBuf, sizeof(rxBuf) - 1);
                    if (len > 0) {
                        rxBuf[len] = '\0';
                        String rxCmd = String(rxBuf);
                        rxCmd.trim();
                        rxCmd.toUpperCase();

                        lastClientIP = logSocket.remoteIP();
                        lastClientPort = logSocket.remotePort();
                        clientSubscribed = true;

                        if (rxCmd == "PING") {
                            logSocket.beginPacket(lastClientIP, lastClientPort);
                            logSocket.write((const uint8_t*)"PONG\n", 5);
                            logSocket.endPacket();
                        } else if (rxCmd.startsWith("GET")) {
                            String fullLogs = getPsramLogsFormatted();
                            logSocket.beginPacket(lastClientIP, lastClientPort);
                            logSocket.write((const uint8_t*)fullLogs.c_str(), fullLogs.length());
                            logSocket.endPacket();
                        }
                    }
                }

                // 2. Kuyruktaki log mesajlarını paketleyip gönder
                while (udpLogQueue && xQueueReceive(udpLogQueue, &msg, 0) == pdTRUE) {
                    IPAddress localIP = WiFi.localIP();
                    if (localIP != IPAddress(0, 0, 0, 0)) {
                        IPAddress targetIP = clientSubscribed ? lastClientIP : localIP;
                        uint16_t targetPort = clientSubscribed ? lastClientPort : udpLogPort;
                        if (!clientSubscribed) targetIP[3] = 255; // Broadcast .255

                        logSocket.beginPacket(targetIP, targetPort);
                        logSocket.write((const uint8_t*)msg.text, strlen(msg.text));
                        logSocket.endPacket();
                    }
                }
            }
        } else {
            if (socketBound) {
                logSocket.stop();
                socketBound = false;
            }
            // WiFi bağlı değilken biriken log mesajlarını temizle
            while (udpLogQueue && xQueueReceive(udpLogQueue, &msg, 0) == pdTRUE) {
                // Drop messages while offline
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }

    if (socketBound) logSocket.stop();
    vTaskDelete(NULL);
}

void startUdpLogService() {
    if (udpLogServiceRunning) return;

    if (!udpLogQueue) {
        udpLogQueue = xQueueCreate(32, sizeof(UdpLogMsg));
    }
    udpLogServiceRunning = true;
    xTaskCreatePinnedToCore(udpLogTaskFunc, "udpLogTask", 4096, NULL, 1, &udpLogTaskHandle, 0); // Core 0
}

void stopUdpLogService() {
    udpLogServiceRunning = false;
    udpLogTaskHandle = NULL;
}

void sendLogOverUdp(const char* str) {
    if (udpLogServiceRunning && udpLogQueue && str && strlen(str) > 0) {
        UdpLogMsg msg;
        strncpy(msg.text, str, sizeof(msg.text) - 1);
        msg.text[sizeof(msg.text) - 1] = '\0';
        xQueueSend(udpLogQueue, &msg, 0); // Non-blocking FreeRTOS queue
    } else if (str && strlen(str) > 0) {
        Serial.print("[LOG] ");
        Serial.println(str);
    }
}
