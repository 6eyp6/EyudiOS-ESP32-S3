#ifndef SYS_PROFILER_H
#define SYS_PROFILER_H

#include <Arduino.h>
#include <vector>

// ==============================================================================
// EyudiOS - Kapsamlı Sistem, SRAM, PSRAM, FreeRTOS ve CPU Profiler Servisi
// ==============================================================================

struct TaskProfileInfo {
    String name;
    uint32_t taskNumber;
    String state;
    uint32_t priority;
    int coreId;              // 0, 1, veya -1 (Any / No Affinity)
    uint32_t stackHighWaterMark; // Bayt cinsinden kalan emniyet payı (azaldıkça tehlike)
    uint32_t runTimeCounter;
    float cpuPercent;
};

struct SubsystemMemoryInfo {
    const char *name;
    const char *location;   // "IRAM", "DRAM (Internal)", "PSRAM (External)"
    uint32_t bytesUsed;
    bool isActive;
    const char *description;
};

class SysProfiler {
public:
    // --- 1. SRAM Bilançosu & Donanım Haritası ---
    static void printSramBalanceSheet(Print &out = Serial);
    static std::vector<String> getSramReportLines();

    // --- 2. Çalışan Görevler (FreeRTOS Task Monitor) ---
    static void printTaskMonitor(Print &out = Serial);
    static std::vector<String> getTaskMonitorLines();
    static std::vector<TaskProfileInfo> getTasksSnapshot();

    // --- 3. İşlemci Yoğunluğu & CPU Yükü (Core 0 & Core 1) ---
    static void printCpuLoad(Print &out = Serial);
    static std::vector<String> getCpuLoadLines();
    static void getCpuLoadPercent(float &core0Load, float &core1Load);

    // --- 4. PSRAM Detaylı Analizi & Fragmentasyon Haritası ---
    static void printPsramDetails(Print &out = Serial);
    static std::vector<String> getPsramReportLines();

    // --- 5. Alt Sistem / Kod Parçacığı Bellek Tüketim Dökümü ---
    static void printSubsystemMemory(Print &out = Serial);
    static std::vector<String> getSubsystemMemoryLines();
    static std::vector<SubsystemMemoryInfo> getSubsystemDetails();

    // --- 6. Eksiksiz Tümleşik Sistem Raporu ---
    static void printFullSystemReport(Print &out = Serial);

    // --- 7. Logcat Servisi Entegrasyonu (LOG_SYS ile tek tek akış) ---
    static void logAllToLogcat();
};

#endif // SYS_PROFILER_H
