<div align="center">

# 🚀 EyudiOS ESP32-S3 Edition

### A Dual-Core Desktop Operating System, 256-Color VGA Engine & Bytecode Scripting Environment for ESP32-S3

[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](README.md)
[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](README_TR.md)
[![Web Flasher](https://img.shields.io/badge/Web%20Flasher-EyudiOS%20Flasher-purple.svg)](https://github.com/6eyp6/EyudiOS-Flasher)
[![License: GPL v3 with Linking Exception](https://img.shields.io/badge/License-GPLv3%20with%20Linking%20Exception-teal.svg)](LICENSE)

*Turn an ESP32-S3 board into a standalone 256-color VGA computer — or explore the entire desktop in 5 minutes using just a MicroSD module and your PC via **EyuMirror**!*

</div>

---

## ✨ What Is EyudiOS?

**EyudiOS** is an open-source, dual-core FreeRTOS operating system built for the ESP32-S3 microcontroller by **Eyüp SAĞLAM (Eyudio)**. Instead of a single-purpose firmware demo, it boots into a complete graphical desktop with movable windows, a hardware-accelerated VGA renderer, a dual-core bytecode scripting engine, built-in retro gaming, web browsing, multimedia playback, and wireless/USB PC screen mirroring.

> [!TIP]
> **No VGA Monitor or Resistors Yet? Try Everything in 5 Minutes!**  
> All you need is an ESP32-S3 (`N8R8` or `N16R8`) and **1× MicroSD card module (6 wires, 0 resistors)**. Flash the firmware, double-click [`eyu_mirror_app.bat`](eyu_mirror_app.bat) on Windows (auto-installs `PyQt5` & `pyserial`), and control the live EyudiOS desktop from your PC screen using your own mouse and keyboard over **USB Serial (2 Mbps)** or **Wi-Fi TCP (`Port 8092`)**.  
> 👉 See **[Step-by-Step Hardware & Wiring Handbook — Stage 1](docs/hardware_wiring.md)**.

---

## 📸 Screenshots

| Desktop & Windowing UI | File Manager & Preview |
| :---: | :---: |
| ![EyudiOS Desktop](docs/photos/EyudiOS%20Main.png) | ![EyudiOS File Manager](docs/photos/EyudiOS%20FileManager.png) |

| EsDOS Terminal Shell | RetroEngine (Game Boy) |
| :---: | :---: |
| ![EyudiOS EsDOS](docs/photos/EyudiOS%20EsDos.png) | ![EyudiOS Game Boy](docs/photos/EyudiOS%20GameBoy.png) |

---

## 🌟 System Capabilities & Built-In Experience

### 🖥️ Desktop, Window Manager & VGA Graphics
- **3-Bit (8 Colors) & 8-Bit `R3G3B2` (256 Colors) VGA Output:** Drives real VGA monitors directly from the ESP32-S3 with live resolution switching (`320×200`, `320×240`, `400×300`, `640×400`, `640×480`) and PSRAM double-buffering.
- **128-Bit Hardware SIMD Acceleration:** Uses Xtensa LX7 vector instructions for fast memory blitting, fills, and real **50% translucent window drop shadows**.
- **Interactive Windowing GUI:** Movable windows, focus management, keyboard window snapping (`Cmd + Arrow`), custom BMP wallpapers, themes, and an on-screen virtual keyboard.

### 🎮 Applications, Games & Multimedia
- **🕹️ RetroEngine (Game Boy Emulator):** Plays `.gb` and `.gbc` ROMs straight from storage at 60 FPS with `.sav` save-game persistence and audio via Buzzer PWM or I2S DAC.
- **🔥 EyeDoom:** Integrated DOOM engine (`.wad`) supporting keyboard, mouse, and console gamepads.
- **🌐 Web Browser:** Streams HTTP/HTTPS pages in PSRAM with **TinyCSS** box/color/border styling, clickable links, browsing history, and full keyboard navigation.
- **📁 File Manager:** Movable file explorer with PSRAM file & clipboard buffers, `Ctrl+A` / `Ctrl+Click` / `Shift` multi-selection, right-click & keyboard (`F10`/`M`) context menu, live text/BMP preview pane, `.zip` extraction, and adaptive 3-bit/8-bit colors.
- **🎬 VideoPlayer & 🎵 Audio Engine:** Plays hardware-decoded MJPEG and RAW RGB332 videos (from SD or HTTP streams) plus MP3 files and Internet Web Radio via **I2S DAC (`MAX98357A` / `PCM5102`)**.
- **📡 EyuMirror (PC Screen & Input Bridge):** Streams the live EyudiOS screen (`~30 FPS`) to your PC and forwards your PC's keyboard and mouse back into the OS over USB Serial or Wi-Fi TCP.
- **🐚 EsDOS Shell & 📝 Eyuditor IDE:** UNIX/DOS-style terminal (`ls`, `cd`, `cat`, `run`, `runbg`, `ps`, `wifi`, `httpget`, `sdmode`, `vgamode`, `setpin`, `logcat`, `sysinfo`) paired with a built-in graphical code editor.
- **🛒 EyuMarket & 📤 FTP Server:** Browse and install community scripts & libraries over Wi-Fi, or manage your SD card wirelessly from Windows Explorer / FileZilla on Port 21.

### ⚡ EyuScript Programmable Engine
- **Two-Pass 32-Bit Bytecode Virtual Machine:** Compiles BASIC-style `.eyu` scripts into compact bytecode with 1,024 registers, a deduplicated PSRAM string pool, and pre-indexed jump tables (`GOTO`, `GOSUB`, `FOR`, `WHILE`, `FUNCTION`).
- **Graphics, Math & Hardware Control:** Draw shapes, sprites, and text; compute trig/vector SIMD math (`SIN`, `COS`, `SQRT`, `SIMD_ADD/MUL/DOT`); and control real hardware via `GPIO`, `PWM`, `ADC`, `I2C`, `SPI`, and hardware interrupts.
- **Dual-Core Background Execution:** Run up to 3 background scripts on Core 0 while exchanging data safely with foreground apps on Core 1 via FreeRTOS IPC queues.
- **Included Examples:** Explore ready-to-run apps (`benchmark.eyu`, `vgamark.eyu`, `clock.eyu`, `oled_hello.eyu`, `mpu_demo.eyu`) and I2C sensor libraries (`ssd1306.eyu`, `mpu6050.eyu`) in [`eyufiles/`](eyufiles/).

### 🔌 Input, Storage & System Services
- **Multi-Layer Input:** Plug keyboards, mice, and hubs directly into the native **USB OTG** port; connect wireless **Bluetooth BLE** peripherals; or attach PS2/PS3/PS4, Xbox controllers, and USB dongles via an **Arduino Leonardo** coprocessor.
- **Flexible Storage:** Automatic **SDMMC 1-Bit / 4-Bit** and **SPI** MicroSD support, plus simultaneous **CH375B USB Flash Drive** mounting (`/usb/`).
- **Live Telemetry & Diagnostics:** Built-in System Dashboard, Task Manager, categorized `logcat` ring logger, UDP remote logging, and runtime hardware pin remapping without recompiling.
- **Modular Plugin API:** Add custom C++ applications cleanly through [`app_api.h`](include/app_api.h) without modifying core OS internals.

---

## 🚀 Getting Started

### Option 1: Flash in Seconds Without Compiling
1. Open **[EyudiOS Flasher](https://github.com/6eyp6/EyudiOS-Flasher)** and connect your ESP32-S3 via its **`UART`** USB-C port.
2. Flash the pre-built firmware binary directly.
3. Follow **[Hardware & Wiring Handbook — Stage 1](docs/hardware_wiring.md)** to boot right away with a MicroSD card and EyuMirror.

### Option 2: Build from Source with PlatformIO
```bash
git clone https://github.com/6eyp6/EyudiOS-ESP32-S3.git
cd "EyudiOS ESP32-S3 Edition"
pio run -t upload
```
> **Target Hardware:** ESP32-S3 (`16MB Flash`, `QIO + OPI PSRAM` — configured in `platformio.ini`).

---

## 📚 Documentation & Release History (`docs/`)

Language Selection: 🇬🇧 **English** | 🇹🇷 [Türkçe](README_TR.md)

### 📖 Guides & Technical References
| Document | English | Türkçe | Description |
| :--- | :---: | :---: | :--- |
| **📘 Hardware & Wiring Handbook** | [hardware_wiring.md](docs/hardware_wiring.md) | [tr/hardware_wiring.md](docs/tr/hardware_wiring.md) | Progressive 6-stage wiring book: MicroSD + EyuMirror (USB & Wi-Fi TCP) → 3-Bit VGA → 8-Bit VGA DAC → USB OTG / Leonardo → I2S Audio → SDMMC 4-Bit, full GPIO table & NeoPixel LED codes. |
| **🏛️ System Architecture** | [architecture.md](docs/architecture.md) | [tr/architecture.md](docs/tr/architecture.md) | Dual-core FreeRTOS task scheduling, PSRAM memory layout, input layers, storage drivers, and plugin architecture. |
| **🐚 EsDOS Shell Reference** | [esdos_reference.md](docs/esdos_reference.md) | [tr/esdos_reference.md](docs/tr/esdos_reference.md) | Complete command-line reference (`ls`, `run`, `wifi`, `mirror`, `sdmode`, `vgamode`, `setpin`, `logcat`, `sysinfo`, `wad`, etc.). |
| **📜 EyuScript Manual** | [eyuscript_reference.md](docs/eyuscript_reference.md) | [tr/eyuscript_reference.md](docs/tr/eyuscript_reference.md) | Language syntax, drawing commands, math functions, file I/O, GPIO/I2C/SPI, and code samples. |
| **⚡ EyuScript Turbo VM** | [eyuscript_turbo_v3.md](docs/eyuscript_turbo_v3.md) | [tr/eyuscript_turbo_v3.md](docs/tr/eyuscript_turbo_v3.md) | Two-pass bytecode VM internals, PSRAM registers, SIMD operations, and background IPC queues. |

### 📜 Release Notes ([CHANGELOG.md](CHANGELOG.md))
- 🚀 **[EyudiOS Release Notes](docs/changelogs/EyudiOS/v2.5.md)** ([TR](docs/tr/changelogs/EyudiOS/v2.5.md)) · [Initial Baseline](docs/changelogs/EyudiOS/v2.0.md) ([TR](docs/tr/changelogs/EyudiOS/v2.0.md))
- ⚡ **[EyuScript TURBO Release Notes](docs/changelogs/EyuScript/v3.5.md)** ([TR](docs/tr/changelogs/EyuScript/v3.5.md)) · [Architecture Baseline](docs/changelogs/EyuScript/v3.0.md) ([TR](docs/tr/changelogs/EyuScript/v3.0.md))

---

## 📄 License & Copyright

**EyudiOS ESP32-S3 Edition** is Copyright © 2026 **Eyüp SAĞLAM (Eyudio)** (<https://github.com/6eyp6>).  
Licensed under the **GNU General Public License v3.0 with Additional Linking Exception** (`GPL-3.0 with Linking Exception`). See [LICENSE](LICENSE) for details.
