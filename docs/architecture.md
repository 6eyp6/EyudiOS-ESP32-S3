# EyudiOS ESP32-S3 Edition v2.0 — System Architecture & Concurrency Notes

[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](architecture.md)
[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](tr/architecture.md)
[![EyudiOS Flasher](https://img.shields.io/badge/Web%20Flasher-EyudiOS%20Flasher-purple.svg)](https://github.com/6eyp6/EyudiOS-Flasher)

> EyudiOS S3 Edition v2.0 — Kernel, Input Architecture, Memory (PSRAM), Task Management & Hardware Drivers

---

## 🏗️ Task and Dual-Core Allocation Map

EyudiOS v2.0 optimizes the ESP32-S3 dual-core (Xtensa LX7 @ 240MHz) hardware architecture using FreeRTOS tasks:

```text
┌─────────────────────────────────── Core 1 (UI & System) ───────────────────────┐
│                                                                                │
│   loop() — Main UI Loop                                Priority: 1             │
│   ├── processUSBInput()          → USB Keyboard & Mouse events (CH375/Native)   │
│   ├── processBLEInput()          → NimBLE Gamepad & Wireless Keyboard reading   │
│   ├── IPC Message Dispatch       → Process non-blocking Queue (16 slots)        │
│   └── Render (systemMutex protected)                                            │
│       ├── runningScript → ESC overlay and foreground ScriptEngine rendering      │
│       ├── showFileManager  → drawFileManager()                                  │
│       ├── showEyuditor     → drawEyuditor()                                     │
│       ├── showEsdos        → drawEsdos()                                        │
│       └── Desktop/Windows  → AppRegistry + renderDesktop()                      │
│                                                                                │
│   runEyuScriptTask()             Foreground Script    Priority: 1 (Core 1)    │
│   └── Framebuffer: systemMutex protected drawing                                │
│                                                                                │
└────────────────────────────────────────────────────────────────────────────────┘

┌─────────────────────────────────── Core 0 (Background Tasks) ──────────────────┐
│                                                                                │
│   bgScriptTask[0]               BG Script Slot 0      Priority: 0 (Background) │
│   bgScriptTask[1]               BG Script Slot 1      Priority: 0              │
│   bgScriptTask[2]               BG Script Slot 2      Priority: 0              │
│                                                                                │
│   ✓ All BG tasks perform cooperative yield via vTaskDelay(1)                     │
│   ✓ NO direct access to Framebuffer / Display                                    │
│   ✓ SD Card access protected via sdMutex                                         │
│   ✓ Data transferred to UI via FreeRTOS Queue using IPC command                  │
│                                                                                │
└────────────────────────────────────────────────────────────────────────────────┘
```

---

## ⌨️ Multi-Source Input Driver Architecture

1. **Native ESP32-S3 USB OTG Host:** Direct USB HID Keyboard & Mouse support via USB D+/D- pins.
2. **CH375 / Coprocessor USB Host (UART):** Hardware Keyboard, Mouse, PS2/3/4 & Xbox controller support via Arduino coprocessor (GPIO 3/46).
3. **NimBLE Bluetooth (BLE):** Wireless BT Gamepad and keyboard input support.
4. **Graphical Virtual Keyboard (VKB):** On-screen mouse/touch driven keyboard.
5. **GPIO ISR Bridge:** `vTaskNotifyGiveFromISR` supported hardware button interrupt handling.

### 🕹️ Arduino Leonardo Coprocessor Setup & Protocol

EyudiOS v2.0 utilizes an Arduino Leonardo (ATmega32u4) as a secondary coprocessor to offload USB Host Shield operations for external gamepads (PS2/PS3/PS4/Xbox) and Bluetooth dongles:

* **Driver Sketches:**
  - `leonardo_drivers/usb psx/usb_controller_driver/usb_controller_driver.ino` (Wired USB & PS2 controllers)
  - `leonardo_drivers/bluetooth/bluetooth_dongle_driver.ino` (Wireless controllers via USB Bluetooth Dongle)
* **Memory Optimization:** Due to Leonardo's 28KB flash limit, toggle compile flags `#define SUPPORT_PS4` or `#define SUPPORT_PS2` in the `.ino` file to enable only active controllers.
* **Handshake & UART Protocol:** Upon startup, Leonardo sends `SYS,DRV:...` over UART. Once ESP32-S3 returns `SYS,ACK`, onboard LED turns ON and 2-player button (`P1,PRESS:X`) / analog (`P1,ANALOG:...`) events stream at 115200 Baud.
* **Pin Connections:** Leonardo RX:0 (RX1) $\leftarrow$ ESP32-S3 GPIO 46 (TX), Leonardo TX:1 (TX1) $\rightarrow$ ESP32-S3 GPIO 3 (RX). Common GND required.

---

## 🧠 Memory & RAM Management (OPI PSRAM Integration)

EyudiOS v2.0 utilizes 8MB / 16MB OPI PSRAM to eliminate RAM constraints:

1. **PSRAM Framebuffer & Double Buffering:**
   - VGA driver (`ESP32-S3-VGA`) allocates the 400x300 display buffer in PSRAM (protected via `systemMutex`).
2. **EyuScript Turbo Stack Pool:**
   - Deep mathematical calculation stacks (Shunting-Yard Stack) run in a dedicated PSRAM pool (`vmValuePool`, `vmOpPool`) instead of DRAM.
3. **SpiRamJsonDocument:**
   - JSON parsing and HTTP payloads use `SpiRamAllocator` directly in PSRAM.

---

## 🔒 Mutex & Synchronization Matrix

| Resource / Structure | Protection | Type | Description |
|:---|:---|:---|:---|
| **Framebuffer / Display** | `systemMutex` | Recursive Mutex | Serializes display rendering between UI loop and foreground scripts. |
| **SD Card (EyuFS)** | `sdMutex` | Binary Semaphore | Protects file access between foreground script, background task, and EsDOS. |
| **USB Host Buffer** | `systemMutex` | Mutex | CH375 and Native USB driver keyboard/mouse buffer protection. |
| **IPC Message Queue** | `ipcQueue` | FreeRTOS Queue (16 slots) | Non-blocking one-way `xQueueSend` communication from background to UI. |

---

## 🧩 Clean Plugin Architecture (`AppDescriptor` & `AppRegistry`)

EyudiOS v2.0 uses a modular `AppDescriptor` structure for application registration without `#ifdef` code pollution:

```cpp
typedef struct {
    const char* id;          // Application ID (e.g. "FileManager")
    const char* title;       // Display title
    const char* symbol;      // 2-character icon symbol
    uint16_t color;          // Icon theme color (RGB565)
    bool enabled;            // Enabled status
    void (*launch)(void);    // Launcher callback function
} AppDescriptor;
```

This clean structure allows external/private modules to be injected into the system via the `registerExternalApps()` weak symbol hook.

---

## ⚡ Web Flasher Tool ([EyudiOS Flasher](https://github.com/6eyp6/EyudiOS-Flasher))

Official web/GUI flasher tool designed for flashing pre-compiled EyudiOS firmware binaries directly to ESP32-S3 boards without compiling code.

---

## ⚖️ License Protection (GPL-3.0 with Linking Exception)

The EyudiOS v2.0 kernel is licensed under **GNU General Public License v3.0 with Additional Linking Exception**.
This exception allows custom proprietary application modules built on top of EyudiOS to be executed without requiring their source code to be disclosed.
