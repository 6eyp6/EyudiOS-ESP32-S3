#ifndef APP_API_H
#define APP_API_H

#include <Arduino.h>

struct Window;
struct ParsedKey;

// ============================================================
// EyudiOS ESP32-S3 Edition — External App / Plugin Hook API
// ============================================================
// Weak default implementations live in src/Desktop.cpp so the
// core OS builds and runs cleanly with zero external modules.
// Optional external modules override these symbols to register
// desktop apps, input handlers, and background services.

struct AppDescriptor {
    const char* id;          // Unique application identifier (e.g. "FileManager")
    const char* title;       // Display title in Window titlebar / Desktop
    const char* symbol;      // 2-character icon display symbol (e.g. "FL")
    uint16_t color;          // Icon theme color (RGB565 format)
    bool enabled;            // Enabled status
    void (*launchFunc)();    // Application launcher callback function
};

// Desktop & Window Lifecycle Hooks
void registerExternalApps();
bool launchExternalApp(const String &appName);
bool renderExternalApp(Window &win);
void onExternalAppClose(const char *appName);

// Input & UI Interaction Hooks
bool handleExternalAppEscape(const String &appName);
bool handleExternalAppInputKey(const String &appName, ParsedKey pk);
bool externalAppNeedsRedrawOnMouseMove();

// System Service & Resource Hooks
bool isExternalAppBlockingBluetooth();
void startExternalAppServices();

#endif // APP_API_H
