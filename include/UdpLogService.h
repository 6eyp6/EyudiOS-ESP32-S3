#ifndef UDP_LOG_SERVICE_H
#define UDP_LOG_SERVICE_H

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>

struct UdpLogMsg {
    char text[256];
};

extern uint16_t udpLogPort;
extern bool udpLogServiceRunning;
extern QueueHandle_t udpLogQueue;
extern TaskHandle_t udpLogTaskHandle;

// UDP Debug Servisi Fonksiyonları
void startUdpLogService();
void stopUdpLogService();
void sendLogOverUdp(const char* str);

#endif // UDP_LOG_SERVICE_H
