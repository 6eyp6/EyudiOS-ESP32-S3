# 📘 EyudiOS ESP32-S3 Edition — Hardware & Pinout Wiring Handbook (From Minimal to Full Build)

[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](hardware_wiring.md)
[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](tr/hardware_wiring.md)
[![EyudiOS v2.5](https://img.shields.io/badge/EyudiOS-v2.5-brightgreen.svg)](changelogs/EyudiOS/v2.5.md)

> **How to use this handbook**  
> You do **not** need to solder every resistor, connector, and peripheral on day one to run EyudiOS. This guide is structured progressively in **6 stages**, starting from a **5-minute minimal build (just a MicroSD card module + a USB cable via EyuMirror)** with zero monitor or keyboard required, and scaling step by step up to **3-Bit VGA**, **8-Bit 256-Color VGA DAC**, **Native USB OTG Keyboard/Mouse**, **I2S Audio**, **Arduino Coprocessor**, and **High-Speed SDMMC 4-Bit / EyuScript Hardware Expansion**.

---

## 🧭 Build Progression Roadmap

```mermaid
flowchart LR
    L1["Stage 1: Minimal Test<br/>MicroSD Only + PC EyuMirror<br/>(6 wires, 0 resistors)"]
    L2["Stage 2: 3-Bit VGA<br/>8-Color Monitor Output<br/>(+5 pins, 3 resistors)"]
    L3["Stage 3: 8-Bit VGA DAC<br/>256-Color R3G3B2<br/>(+5 pins, 8 resistors)"]
    L4["Stage 4: Standalone Input<br/>Native USB OTG / BLE / Leonardo"]
    L5["Stage 5: Audio System<br/>Buzzer or I2S DAC (MAX98357A)"]
    L6["Stage 6: Full System<br/>SDMMC 4-Bit, CH375B, EyuScript I2C"]

    L1 --> L2 --> L3 --> L4 --> L5 --> L6
```

| Stage | Difficulty | What You Unlock | Hardware Added |
| :--- | :---: | :--- | :--- |
| **Stage 1** | ⭐ Very Easy | Full EyudiOS test with **no monitor and no keyboard** (live screen + PC keyboard/mouse via EyuMirror) | 1× MicroSD Module, 6 jumper wires |
| **Stage 2** | ⭐⭐ Easy | Crisp 8-color desktop on a real VGA monitor | 1× VGA Connector, 3× `270 Ω` / `330 Ω` resistors |
| **Stage 3** | ⭐⭐⭐ Medium | Full 256-color (R3G3B2) desktop, Web Browser, DOOM, Game Boy & wallpapers | +5 resistors (8-resistor weighted DAC) |
| **Stage 4** | ⭐⭐–⭐⭐⭐⭐ | Fully PC-independent computer (Keyboard, Mouse, Gamepad) | USB-C OTG adapter (or BLE / Arduino Leonardo) |
| **Stage 5** | ⭐⭐ Easy | MP3 music, Web Radio, DOOM & Game Boy audio | Passive Buzzer or MAX98357A / PCM5102 I2S DAC |
| **Stage 6** | ⭐⭐⭐⭐ Advanced | High-speed SDMMC 4-Bit, USB Flash Drive (CH375B), EyuScript I2C/GPIO sensors | CH375B module, I2C sensors, `/settings.json` |

---

## 🛠️ Before You Start: Board Requirements & Golden Rules

### Recommended Development Board
- **MCU:** `ESP32-S3` Dual-Core Xtensa LX7 @ 240 MHz
- **Example Boards:** **YD-ESP32-S3** or **ESP32-S3-DevKitC-1** (`N16R8` — 16 MB Flash + 8 MB **OPI PSRAM**, or `N8R8`)
- **Dual USB-C Advantage:** On YD-ESP32-S3 boards, the **`UART` (COM)** port handles flashing, serial logging, and **EyuMirror**, while the **`USB` (OTG)** port plugs directly into a USB keyboard/mouse/hub in **Stage 4**.

> [!CAUTION]
> **DO NOT USE THESE RESERVED PINS (OPI PSRAM & FLASH):**
> - **GPIO 26 – 32:** Internal SPI Flash bus. Connecting anything here prevents booting.
> - **GPIO 33 – 37:** Reserved for **Octal-SPI (OPI) PSRAM** on `N8R8` / `N16R8` modules. Wiring to these pins corrupts PSRAM and causes immediate `Guru Meditation` panics.
> - **GPIO 45 & GPIO 46:** Strapping pins. Never pull them `HIGH` (3.3V) during power-on/reset.
> - **3.3V Logic Only:** ESP32-S3 GPIOs are **NOT 5V tolerant**. Always step down 5V TX signals (such as Arduino Leonardo TX1) with a voltage divider or logic level shifter.

---

# 📗 Chapter 1 (Stage 1): Minimal Test Setup — MicroSD Card Only + EyuMirror

You don't need a VGA monitor, resistors, or a separate keyboard to test EyudiOS for the first time. Using **EyuMirror**, EyudiOS streams its framebuffer directly to your PC over the USB serial port (`2,000,000 baud`, ~30 FPS) or over Wi-Fi TCP (`Port 8092`), and forwards your PC's keyboard and mouse directly into the OS.

## 1.1 Parts Needed
- 1× **ESP32-S3** board (`N16R8` or `N8R8` with OPI PSRAM)
- 1× **MicroSD Card Module** (with a FAT32-formatted MicroSD card)
- 6× Jumper wires
- 1× Data-capable USB-C cable (PC ↔ ESP32-S3 `UART` port)

## 1.2 MicroSD Card Wiring Table (Shared Pins for SPI & SDMMC 1-Bit)

EyudiOS's storage driver (`src/EyuFS.cpp` & `src/main.cpp`) cleverly reuses the **exact same 4 signal wires** for both **SDMMC 1-Bit** and **SPI** modes. At boot, EyudiOS automatically tries `SDMMC 1-Bit` (20 MHz) first and transparently falls back to `SPI` (40 → 16 MHz) if the module only supports SPI.

| MicroSD Module Pin (SPI Label) | SDMMC 1-Bit Function | ESP32-S3 GPIO | Description |
| :--- | :--- | :---: | :--- |
| **CS** | `DAT3` (D3) | **GPIO 10** | Chip Select / SDMMC D3 |
| **MOSI** (DI) | `CMD` | **GPIO 11** | Data In / SDMMC Command |
| **SCK** (CLK) | `CLK` | **GPIO 12** | Clock Signal |
| **MISO** (DO) | `DAT0` (D0) | **GPIO 13** | Data Out / SDMMC Data 0 |
| **VCC** | Power | **3.3V** *(or 5V\*)* | See module warning below! |
| **GND** | Ground | **GND** | Common Ground |

```text
  ESP32-S3                         MicroSD Module
 ┌──────────────────┐             ┌───────────────┐
 │          GPIO 10 ├────────────►│ CS   (D3)     │
 │          GPIO 11 ├────────────►│ MOSI (CMD)    │
 │          GPIO 12 ├────────────►│ SCK  (CLK)    │
 │          GPIO 13 ├◄────────────│ MISO (D0)     │
 │             3.3V ├────────────►│ VCC (*)       │
 │              GND ├────────────►│ GND           │
 └──────────────────┘             └───────────────┘
```

> [!WARNING]
> **Watch Your MicroSD Module Type (`VCC` & `SDMMC`):**
> - **Passive 3.3V MicroSD breakout (no regulator):** Connect **strictly to `3.3V`**. Supplying `5V` will destroy the SD card! Passive breakouts work smoothly in both **SDMMC 1-Bit** and **SPI** modes.
> - **5V SPI MicroSD module (with onboard `AMS1117 3.3V` regulator + `74LVC125A` level shifter):** Connect to **`5V` (VBUS/VIN)** (powering it from `3.3V` causes voltage brownout and mount failures). The unidirectional level shifter blocks bidirectional SDMMC `CMD` traffic; EyudiOS automatically falls back to **SPI** (for faster boot, set `"sd_mode": "spi"` in `/settings.json`).

## 1.3 Headless First Boot — Method A: USB Cable (EyuMirror UART)

1. **Flash Firmware:** Plug the ESP32-S3 **`UART`** port into your PC and flash via PlatformIO **Upload** (or [EyudiOS Flasher](https://github.com/6eyp6/EyudiOS-Flasher)).
2. **Create `/settings.json` on the MicroSD Card:** Format the MicroSD card as `FAT32` and place this `/settings.json` in the root directory:
   ```json
   {
     "storage": {
       "sd_mode": "sdmmc1"
     },
     "vga": {
       "bit_mode": 8,
       "resolution_index": 2
     },
     "mirror": {
       "auto_start": true,
       "auto_start_uart": true,
       "auto_start_tcp": false,
       "tcp_port": 8092
     }
   }
   ```
3. **Boot the Board:** Insert the MicroSD card and press `RST`. The onboard NeoPixel LED (**GPIO 48**) turns **Red** at power-on, **Green** when the SD card mounts, and **Yellow** once the desktop initializes.
4. **Launch EyuMirror on PC:** Double-click `eyu_mirror_app.bat` in the project root (it automatically detects Python and installs `PyQt5` & `pyserial` if missing; or run `python eyu_mirror.py` manually).
5. **Connect:** Select **`🔌 USB Seri Port`** from the connection type dropdown, pick your ESP32-S3 `COM` port, and click **`🚀 Bağlan`** (Connect, `2,000,000 baud`).
6. **Done!** You now have a live EyudiOS desktop on your PC monitor controlled by your PC's mouse and keyboard — with zero VGA wiring!

## 1.4 Headless & Wireless Test — Method B: Wi-Fi + EyuMirror TCP (`Port 8092`)

You can also run EyudiOS completely untethered from your PC (powered from any 5V USB charger or power bank!) and stream the live screen + keyboard/mouse input over your local Wi-Fi network via TCP.

### Step 1 — Pre-Configure Wi-Fi & TCP in `/settings.json` on MicroSD
If you have no monitor at all, add your 2.4 GHz Wi-Fi credentials and `auto_start_tcp: true` to `/settings.json`:

```json
{
  "wifi": {
    "ssid": "Home_WiFi_2.4GHz",
    "password": "YourWiFiPassword",
    "auto_connect": true
  },
  "storage": {
    "sd_mode": "sdmmc1"
  },
  "vga": {
    "bit_mode": 8,
    "resolution_index": 2
  },
  "mirror": {
    "auto_start": true,
    "auto_start_uart": false,
    "auto_start_tcp": true,
    "tcp_port": 8092
  }
}
```

> [!TIP]
> **How to Find Your ESP32-S3's IP Address:**
> - Keeping `auto_start_uart: false` leaves USB Serial at standard `115200 baud` debug logging. Open PlatformIO Serial Monitor (`115200`) during boot and you will see `WiFi Baglandi! (192.168.x.x)` and `EyuMirror TCP sunucusu baslatildi (Port 8092)`.
> - Alternatively, check your router's DHCP client list for the `esp32s3` IP address.
> - **Important:** ESP32-S3 supports **2.4 GHz Wi-Fi only** (5 GHz networks are not supported).

### Step 2 — (Alternative) Enable Wi-Fi & TCP Inside EyudiOS via EsDOS
If you are already connected over USB Serial (`Method A`) or VGA, run these commands in the EsDOS terminal:

```text
wifi Home_WiFi_2.4GHz YourWiFiPassword  # Connect & save Wi-Fi (or use 'wifi scan')
wifi status                             # Display assigned IP address (e.g. 192.168.1.50)
mirror tcp on                           # Start EyuMirror TCP server immediately (Port 8092)
mirror auto tcp on                      # Save auto-start for every future boot
mirror status                           # Verify IP, Port, and listening status
```
*(You can also toggle Wi-Fi TCP and view your live IP/port directly from the desktop **EyuMirror** app window.)*

### Step 3 — Connect from PC Using EyuMirror
1. Make sure your PC is on the **same local Wi-Fi network** as the ESP32-S3.
2. Launch `eyu_mirror_app.bat` (or `python eyu_mirror.py`).
3. Choose **`🌐 Wi-Fi (TCP)`** from the connection type dropdown.
4. Enter the ESP32-S3 **IP** (e.g., `192.168.1.50`) and **Port** (**`8092`**).
5. Click **`🚀 Bağlan`** (Connect) — the live desktop streams over `TCP_NODELAY` with full wireless mouse and keyboard control!

---

# 📘 Chapter 2 (Stage 2): 3-Bit VGA Monitor Output (8 Colors — Simplest Display)

The quickest way to get direct video output on a physical VGA monitor is **3-Bit VGA** mode, requiring only **5 GPIO pins** and **3 identical resistors**.

## 2.1 Additional Parts Needed
- 1× **VGA DB15 Female Connector** (or stripped VGA cable)
- 3× **`270 Ω` or `330 Ω`** resistors (¼ W, 1% or 5%; `470 Ω` also works, slightly dimmer)
- *(Optional)* 2× `68 Ω – 100 Ω` series protection resistors for `H-Sync` and `V-Sync`

## 2.2 VGA DB15 Connector Pinout (Female Front View)

```text
   _____________________________________________
  \   (5)   (4)   (3)   (2)   (1)               /   Top Row   : 1=RED, 2=GREEN, 3=BLUE, 5=GND
   \     (10)  (9)   (8)   (7)   (6)           /    Middle Row: 6=R-GND, 7=G-GND, 8=B-GND, 10=SYNC-GND
    \ (15)  (14)  (13)  (12)  (11)            /     Bottom Row: 13=H-SYNC, 14=V-SYNC
     \_______________________________________/
```

> [!TIP]
> **Common Ground Rule:** Tie VGA Pins **5, 6, 7, 8, and 10** together and connect them directly to ESP32-S3 **GND**. Connecting only a single ground pin often causes wavy lines or ghosting.

## 2.3 Why Are Resistors Needed? (Quick Electrical Math)
VGA monitors terminate their Red, Green, and Blue inputs internally with **`75 Ω`** to ground and expect a maximum analog signal of **`0.7 V`**. Since ESP32-S3 GPIOs output **`3.3 V`**:

$$R = 75 \times \frac{3.3 - 0.7}{0.7} \approx 278.6\ \Omega$$

- **`270 Ω`** → `~0.72 V` (full brightness, vivid image)
- **`330 Ω`** → `~0.61 V` (very safe, widely available, crisp image)

## 2.4 3-Bit VGA Wiring Table

| VGA DB15 Pin | Signal | Series Resistor | ESP32-S3 GPIO |
| :---: | :--- | :---: | :---: |
| **Pin 1** | Red | `270 Ω` (or `330 Ω`) | **GPIO 4** |
| **Pin 2** | Green | `270 Ω` (or `330 Ω`) | **GPIO 5** |
| **Pin 3** | Blue | `270 Ω` (or `330 Ω`) | **GPIO 6** |
| **Pin 13** | H-Sync (Horizontal Sync) | Direct *(or `68 Ω`)* | **GPIO 7** |
| **Pin 14** | V-Sync (Vertical Sync) | Direct *(or `68 Ω`)* | **GPIO 15** |
| **Pins 5, 6, 7, 8, 10** | GND | Direct | **GND** |

```text
  ESP32-S3                              VGA DB15 (Female)
 ┌──────────┐                          ┌───────────────┐
 │  GPIO 4  ├───[ 270Ω / 330Ω ]───────►│ Pin 1  (RED)  │
 │  GPIO 5  ├───[ 270Ω / 330Ω ]───────►│ Pin 2  (GRN)  │
 │  GPIO 6  ├───[ 270Ω / 330Ω ]───────►│ Pin 3  (BLU)  │
 │  GPIO 7  ├─────────────────────────►│ Pin 13 (HSYNC)│
 │  GPIO 15 ├─────────────────────────►│ Pin 14 (VSYNC)│
 │  GND     ├─────────────────────────►│ Pin 5,6,7,8,10│
 └──────────┘                          └───────────────┘
```

## 2.5 Enabling 3-Bit Mode in Software
Run the following in the EsDOS terminal (or set `"vga": { "bit_mode": 3 }` in `/settings.json`):
```text
vgamode 3
reboot
```
> EyudiOS **File Manager v2** and UI components automatically switch to a high-contrast 3-bit adaptive color palette whenever `vgaBitMode == 3`.

---

# 📙 Chapter 3 (Stage 3): 8-Bit VGA DAC Output (256 Colors R3G3B2 — Standard Full Color)

EyudiOS's default and recommended video mode is **8-Bit R3G3B2 (256 Colors)**: **3 bits Red (8 levels)**, **3 bits Green (8 levels)**, and **2 bits Blue (4 levels)** (`8 × 8 × 4 = 256` colors). Hardware 50% alpha window shadows, wallpapers, Web Browser TinyCSS colors, DOOM, and Game Boy look their best here.

## 3.1 How the Binary-Weighted Resistor DAC Works
On each color channel, the Most Significant Bit (**MSB**) gets the **smallest** resistor (contributing the largest current) and the Least Significant Bit (**LSB**) gets the **largest** resistor. All resistor outputs on a channel join at one node feeding the VGA pin:

- **Red & Green (3-Bit — `R`, `2R`, `4R`):**
  - `470 Ω` (MSB) || `1 kΩ` (Mid) || `2 kΩ` (LSB) → Parallel equivalent **$R_{\text{eq}} \approx 275.6\ \Omega$** → When all 3 bits are HIGH, voltage at the monitor's `75 Ω` input is **$0.706\ \text{V}$** (spot-on VGA spec!).
  - *(Can't find `2 kΩ`? **`2.2 kΩ`** gives `R_eq ≈ 279 Ω` and `0.70 V` — virtually identical!)*
- **Blue (2-Bit — `R`, `2R`):**
  - `470 Ω` (MSB) || `1 kΩ` (LSB) → `R_eq ≈ 320 Ω` (`~0.63 V`, super convenient because your whole DAC uses just 3 resistor values!)
  - *(Optional max brightness: `390 Ω` (MSB) || `820 Ω` (LSB) → `R_eq ≈ 264 Ω`, `~0.73 V`.)*

## 3.2 Parts Needed (Only 3 Resistor Values!)
- **3× `470 Ω`** resistors (`R2`, `G2`, `B1` — MSB lines)
- **3× `1 kΩ`** resistors (`R1`, `G1`, `B0` — Mid / Blue-LSB lines)
- **2× `2 kΩ`** *(or **`2.2 kΩ`**)* resistors (`R0`, `G0` — Red/Green LSB lines)
- 1× VGA DB15 Female Connector

## 3.3 Complete 8-Bit VGA Pin & Resistor Table (`Globals.cpp` & `DisplayManager.cpp`)

> [!IMPORTANT]
> **Double-Check LSB vs MSB Order!**  
> In `src/Globals.cpp`, the pin arrays are `vgaRedPins = {4, 38, 39}`, `vgaGreenPins = {5, 40, 41}`, and `vgaBluePins = {6, 42}`. In `DisplayManager.cpp`, index `[0]` is wired to the **LSB (highest resistor)** and the last index to the **MSB (lowest resistor)**. Swapping MSB and LSB produces banded/inverted color gradients!

| Channel | Bit Weight | Firmware Array | ESP32-S3 GPIO | Series Resistor | VGA DB15 Pin |
| :--- | :--- | :--- | :---: | :---: | :---: |
| **Red (R)** | Bit 0 (**LSB**) | `vgaRedPins[0]` | **GPIO 4** | **`2 kΩ`** *(or `2.2 kΩ`)* | **Pin 1** (joined) |
| **Red (R)** | Bit 1 (**Mid**) | `vgaRedPins[1]` | **GPIO 38** | **`1 kΩ`** | **Pin 1** (joined) |
| **Red (R)** | Bit 2 (**MSB**) | `vgaRedPins[2]` | **GPIO 39** | **`470 Ω`** | **Pin 1** (joined) |
| **Green (G)** | Bit 0 (**LSB**) | `vgaGreenPins[0]` | **GPIO 5** | **`2 kΩ`** *(or `2.2 kΩ`)* | **Pin 2** (joined) |
| **Green (G)** | Bit 1 (**Mid**) | `vgaGreenPins[1]` | **GPIO 40** | **`1 kΩ`** | **Pin 2** (joined) |
| **Green (G)** | Bit 2 (**MSB**) | `vgaGreenPins[2]` | **GPIO 41** | **`470 Ω`** | **Pin 2** (joined) |
| **Blue (B)** | Bit 0 (**LSB**) | `vgaBluePins[0]` | **GPIO 6** | **`1 kΩ`** *(or `820 Ω`)* | **Pin 3** (joined) |
| **Blue (B)** | Bit 1 (**MSB**) | `vgaBluePins[1]` | **GPIO 42** | **`470 Ω`** *(or `390 Ω`)* | **Pin 3** (joined) |
| **Sync** | H-Sync | `vgaHSyncPin` | **GPIO 7** | Direct *(or `68 Ω`)* | **Pin 13** |
| **Sync** | V-Sync | `vgaVSyncPin` | **GPIO 15** | Direct *(or `68 Ω`)* | **Pin 14** |
| **Ground** | GND | — | **GND** | Direct | **Pins 5, 6, 7, 8, 10** |

## 3.4 8-Bit VGA DAC Schematic

```text
  ESP32-S3                                         VGA DB15 (Female)
 ┌──────────┐
 │  GPIO 4  ├───[ 2.0k / 2.2k ]───┐
 │  GPIO 38 ├───[ 1.0k ]──────────┼───► Pin 1  (RED)
 │  GPIO 39 ├───[ 470Ω ]──────────┘
 │
 │  GPIO 5  ├───[ 2.0k / 2.2k ]───┐
 │  GPIO 40 ├───[ 1.0k ]──────────┼───► Pin 2  (GREEN)
 │  GPIO 41 ├───[ 470Ω ]──────────┘
 │
 │  GPIO 6  ├───[ 1.0k ]──────────┐
 │  GPIO 42 ├───[ 470Ω ]──────────┴───► Pin 3  (BLUE)
 │
 │  GPIO 7  ├─────────────────────────► Pin 13 (H-SYNC)
 │  GPIO 15 ├─────────────────────────► Pin 14 (V-SYNC)
 │  GND     ├─────────────────────────► Pins 5, 6, 7, 8, 10 (GND)
 └──────────┘
```

## 3.5 Software Configuration & Supported Resolutions
8-Bit mode is active by default (`vgamode 8` + `reboot`). Switch between 5 live resolutions from the desktop **Display** app or `/settings.json` (`resolution_index`):

| `resolution_index` | Resolution & Refresh | Best For |
| :---: | :--- | :--- |
| `0` | `320 × 200 @ 70 Hz` | Retro games & maximum FPS |
| `1` | `320 × 240 @ 60 Hz` | Compact monitors |
| `2` | **`400 × 300 @ 60 Hz`** | **Default & Most Balanced (Recommended)** |
| `3` | `640 × 400 @ 70 Hz` | Wide terminal & code editor |
| `4` | `640 × 480 @ 60 Hz` | Maximum workspace (Web Browser & File Manager) |

> [!TIP]
> **Signal Integrity Tip:** Long breadboard jumper wires (`>15 cm`) can introduce ringing/ghosting at 25 MHz pixel clocks. Keeping wires short — or soldering the 8 resistors directly onto the rear pins of the DB15 connector — gives razor-sharp output.

---

# 📕 Chapter 4 (Stage 4): Standalone Input — Keyboard, Mouse & Gamepads

Now that you have a real monitor connected, cut the cord to your PC. EyudiOS supports three simultaneous input hardware layers.

## 4.1 Option A (Recommended — Easiest): Native USB OTG Host (`EspUsbHost`)

ESP32-S3's built-in USB OTG peripheral (**GPIO 19** & **GPIO 20**) lets you plug USB HID Keyboards, Mice, Gamepads, and passive USB 2.0 Hubs (keyboard + mouse together!) directly into the board with zero extra microcontrollers.

### Dual USB-C Boards (YD-ESP32-S3 / DevKitC-1)
1. Power the board via the **`UART`** USB-C port (`5V 2A` power adapter recommended).
2. Plug a **USB-C → USB-A OTG adapter** into the **`USB`** (OTG) port.
3. Connect your keyboard, mouse, or a small **USB 2.0 Hub** for both simultaneously.

> [!WARNING]
> **5V VBUS Power to the USB Port (`OTG` Solder Jumper):**  
> Many ESP32-S3 DevKit clones ship with the `USB` (OTG) port's 5V VBUS rail disconnected (your keyboard LEDs won't light up). Bridge the **`USB-OTG` / `5V-IN-OUT`** jumper pad on the back of the board, or feed `5V` directly to the USB-A socket's `VBUS` pin. EyudiOS also drives **`GPIO 21` (`VBUS_ENABLE_PIN`)** `HIGH` at boot for boards or custom PCBs with a 5V load-switch MOSFET.

### Wiring a Standalone USB-A Female Breakout

| USB-A Female Pin | Standard Wire Color | ESP32-S3 Connection | Description |
| :---: | :---: | :---: | :--- |
| **Pin 1 (VBUS)** | Red | **5V** *(or GPIO 21 switched 5V)* | 5V USB Device Power |
| **Pin 2 (D-)** | White | **GPIO 19** | Native USB OTG Data (-) |
| **Pin 3 (D+)** | Green | **GPIO 20** | Native USB OTG Data (+) |
| **Pin 4 (GND)** | Black | **GND** | Common Ground |

---

## 4.2 Option B (Zero Wires): Bluetooth BLE (NimBLE)
Wireless BLE keyboards and gamepads require zero GPIO pins.  
> **Note:** To preserve ~45 KB of internal SRAM, Bluetooth starts disabled by default in EyudiOS v2.5 (`enableBluetoothHost = false` in `src/Globals.cpp`). Set it to `true` and rebuild if you want BLE input.

---

## 4.3 Option C (Advanced — Console Controllers): Arduino Leonardo Coprocessor (`Serial1`)

For PlayStation 2/3/4, Xbox controllers, or external USB Bluetooth dongles, pair an **Arduino Leonardo** (ATmega32u4) + **USB Host Shield 2.0** over hardware UART. Firmware sketches live in `leonardo_drivers/`:
- `normal_kbd_mouse_driver/` — Standard USB HID Keyboard & Mouse
- `usb psx/usb_controller_driver/` — PS2 / PS3 / PS4 & Xbox Controllers
- `bluetooth/bluetooth_dongle_driver/` — External USB Bluetooth Dongle

### Leonardo ↔ ESP32-S3 UART Wiring Table (`115200 baud`)

| Arduino Leonardo Pin | Direction | ESP32-S3 GPIO | Level Protection |
| :--- | :---: | :---: | :--- |
| **Pin 1 (`TX1`)** | ──► | **GPIO 3** (`Serial1 RX`) | **REQUIRED:** `1 kΩ` + `2 kΩ` voltage divider (5V → 3.3V)! |
| **Pin 0 (`RX1`)** | ◄── | **GPIO 46** (`Serial1 TX`) | Direct connection is safe (3.3V reads as HIGH on Leonardo) |
| **GND** | ◄─► | **GND** | Common Ground |

```text
  Arduino Leonardo (5V)                         ESP32-S3 (3.3V)
 ┌─────────────────────┐                       ┌────────────────┐
 │ Pin 1 (TX1) ────────┼──[ 1kΩ ]──┬──────────►│ GPIO 3  (RX1)  │
 │                     │           │           │                │
 │                     │        [ 2kΩ ]        │                │
 │                     │           │           │                │
 │ Pin 0 (RX1) ◄───────┼───────────┼───────────┼ GPIO 46 (TX1)  │
 │ GND         ◄───────┼───────────┴──────────►│ GND            │
 └─────────────────────┘                       └────────────────┘
```

> [!CAUTION]
> **GPIO 46 Strapping Note:** Do not pull GPIO 46 `HIGH` during reset. Leonardo's `RX1` (Pin 0) is a high-impedance input, so the wiring above is safe — just double-check that TX and RX are not swapped!

---

# 🎵 Chapter 5 (Stage 5): Audio System — Passive Buzzer to I2S DAC

EyudiOS supports both a simple **Passive Buzzer** (for Game Boy PWM audio & beeps) and a **Standard I2S DAC** (for MP3 playback, Web Radio, DOOM, and hi-fi Game Boy audio).

## 5.1 Option A (Simple): Passive Buzzer (PWM)
RetroEngine (Game Boy emulator) defaults to `retroUseI2S = false` and drives LEDC PWM audio on **GPIO 18** (`buzzerPin = 18`).

| Passive Buzzer Pin | ESP32-S3 Connection | Notes |
| :--- | :---: | :--- |
| **(+) Signal** | **GPIO 18** *(optional `100 Ω` series resistor)* | Default `buzzerPin` (configurable via EEPROM / `/settings.json`) |
| **(-) Ground** | **GND** | Common Ground |

*(Use a **passive** piezo buzzer — active buzzers only emit a single fixed tone!)*

## 5.2 Option B (Recommended — Full Quality): External I2S DAC (`MAX98357A` or `PCM5102`)

EyudiOS's audio engine (`src/AudioManager.cpp` & `src/RetroEngine.cpp`) uses Standard I2S on **`I2S_NUM_1`**. Use **MAX98357A** (built-in 3 W Class-D amp) to drive a speaker directly, or **PCM5102** for stereo 3.5 mm headphones / line-out.

### I2S DAC Wiring Table

| MAX98357A Pin | PCM5102 Pin | ESP32-S3 GPIO | Function |
| :--- | :--- | :---: | :--- |
| **BCLK** | **BCK** | **GPIO 17** | Bit Clock |
| **LRC** | **LCK** (WS) | **GPIO 16** | Left/Right Word Select |
| **DIN** | **DIN** | **GPIO 18** | I2S Data Out (`AUDIO_I2S_DOUT`) |
| **VIN** | **VIN / VCC** | **5V** *(or 3.3V)* | Use `5V` on MAX98357A for full volume |
| **GND** | **GND** | **GND** | Common Ground |
| *(Speaker +/-)* | *(3.5mm Jack)* | — | Speaker or Headphones |

*(On `PCM5102` boards, tie the module's **`SCK`** pin to **`GND`** so its internal PLL generates the master clock.)*

```text
  ESP32-S3                       MAX98357A I2S Amp
 ┌──────────┐                   ┌───────────────────┐
 │  GPIO 17 ├──────────────────►│ BCLK              │
 │  GPIO 16 ├──────────────────►│ LRC               │
 │  GPIO 18 ├──────────────────►│ DIN               │
 │  5V      ├──────────────────►│ VIN         SPK+ ─┼──► Speaker (+)
 │  GND     ├──────────────────►│ GND         SPK- ─┼──► Speaker (-)
 └──────────┘                   └───────────────────┘
```

> [!NOTE]
> **Buzzer & I2S Pin Sharing:** Default `buzzerPin` (GPIO 18) shares the same GPIO as `AUDIO_I2S_DOUT` (GPIO 18). If you only use an I2S DAC, simply enable I2S audio in RetroEngine. If you want **both** an I2S DAC and a separate buzzer connected simultaneously, move the buzzer to free **GPIO 47** via EsDOS (`setpin audio 47`).

---

# 🚀 Chapter 6 (Stage 6): Advanced Storage, Expansion & Runtime Pin Config

## 6.1 SDMMC 4-Bit High-Speed Mode (and Avoiding the VGA Pin Conflict!)

Running your MicroSD card in **SDMMC 4-Bit** mode dramatically boosts WAD loading and MJPEG video throughput. Watch out for one important pin overlap:

- Default `SystemConfig.h` defines `SD_D1 = GPIO 4` and `SD_D2 = GPIO 5`.
- **GPIO 4** and **GPIO 5** are also **VGA Red0** and **VGA Green0**!

**Solution:** When using **VGA + SDMMC 4-Bit** together, wire `DAT1` and `DAT2` to the free pins **GPIO 8** and **GPIO 9**, and configure them in `/settings.json`:

| SDMMC 4-Bit Line | Conflict-Free GPIO with VGA |
| :--- | :---: |
| `CLK` (`pin_sck`) | **GPIO 12** |
| `CMD` (`pin_mosi`) | **GPIO 11** |
| `DAT0` (`pin_miso`) | **GPIO 13** |
| `DAT1` (`pin_d1`) | **GPIO 8** *(zero VGA conflict!)* |
| `DAT2` (`pin_d2`) | **GPIO 9** *(zero VGA conflict!)* |
| `DAT3` (`pin_cs`) | **GPIO 10** |

*(Adding external `10 kΩ` pull-up resistors to `3.3V` on `CMD` and `DAT0–DAT3` significantly improves SDMMC 4-bit reliability.)*

---

## 6.2 CH375B USB Flash Drive Module (UART2)

EyudiOS can mount a FAT32 USB flash drive (`/usb/...`) alongside the MicroSD card via a **CH375B** UART module.

> [!WARNING]
> **Pin Separation with Arduino Leonardo:**  
> Default `include/SystemConfig.h` maps `CH375_RX` (`3`) and `CH375_TX` (`46`) to the same GPIOs as Arduino Leonardo (`Serial1`).
> - **CH375B only (no Leonardo):** Wire CH375B `TX → GPIO 3`, `RX ← GPIO 46`.
> - **Both Leonardo AND CH375B:** Change `#define CH375_RX 1` and `#define CH375_TX 2` in `include/SystemConfig.h` and wire CH375B to free **GPIO 1** & **GPIO 2** (add a `1 kΩ / 2 kΩ` voltage divider on `TX → GPIO 1` if your CH375B runs at 5V).

---

## 6.3 Free GPIO Pins for EyuScript Hardware Bridge (I2C, Sensors, Buttons)

Even in a fully loaded EyudiOS build (MicroSD + 8-Bit VGA + Native USB OTG + I2S Audio + Leonardo), **6 completely free, safe GPIOs** remain available for EyuScript `I2C_INIT`, `GPIO_WRITE`, `GPIO_READ`, and `INT_ATTACH`:

| Free GPIO | Capabilities | Recommended Use |
| :---: | :--- | :--- |
| **GPIO 1** | ADC1_CH0, RTC, GPIO | EyuScript **I2C SDA** / Analog Sensor / Dedicated CH375B RX |
| **GPIO 2** | ADC1_CH1, RTC, GPIO | EyuScript **I2C SCL** / Analog Sensor / Dedicated CH375B TX |
| **GPIO 8** | ADC1_CH7, GPIO | Alternate I2C SDA / SDMMC 4-Bit `DAT1` / General I/O |
| **GPIO 9** | ADC1_CH8, GPIO | Alternate I2C SCL / SDMMC 4-Bit `DAT2` / General I/O |
| **GPIO 14** | ADC2_CH3, GPIO | Hardware Interrupt Button (`INT_ATTACH`) / Relay / LED |
| **GPIO 47** | Digital GPIO | Dedicated Buzzer Pin / General Digital I/O |

---

## 6.4 Changing Pins & Modes Without Recompiling (EsDOS & `/settings.json`)

### EsDOS Commands
```text
sdmode spi          # Switch SD mode (sdmmc1 | sdmmc4 | spi)
vgamode 3           # Switch VGA bit depth (3 = 8-color, 8 = 256-color)
setpin cs 10        # Remap SD CS pin
setpin sck 12       # Remap SD SCK pin
setpin mosi 11      # Remap SD MOSI pin
setpin miso 13      # Remap SD MISO pin
setpin audio 18     # Remap Buzzer / Audio pin
mirror uart on      # Start EyuMirror USB Serial streaming immediately
mirror tcp on       # Start EyuMirror Wi-Fi TCP server (Port 8092)
mirror auto uart on # Auto-start EyuMirror UART on every boot
mirror auto tcp on  # Auto-start EyuMirror Wi-Fi TCP on every boot
wifi <ssid> <pass>  # Connect to a 2.4 GHz Wi-Fi network
wifi status         # Display connected SSID and ESP32-S3 IP address
reboot              # Reboot to apply hardware changes
```

### Complete Hardware Section for `/settings.json`
```json
{
  "storage": {
    "sd_mode": "sdmmc1",
    "frequency_khz": 20000,
    "pin_cs": 10,
    "pin_mosi": 11,
    "pin_sck": 12,
    "pin_miso": 13,
    "pin_d1": 8,
    "pin_d2": 9
  },
  "vga": {
    "bit_mode": 8,
    "resolution_index": 2,
    "hsync_pin": 7,
    "vsync_pin": 15,
    "red_pins": [4, 38, 39],
    "green_pins": [5, 40, 41],
    "blue_pins": [6, 42]
  },
  "audio": {
    "pin": 18
  },
  "mirror": {
    "auto_start": false,
    "auto_start_uart": false,
    "auto_start_tcp": false,
    "tcp_port": 8092
  }
}
```

---

# 📋 Appendix A: Complete ESP32-S3 GPIO Allocation Map (GPIO 0 – 48)

| GPIO | Default EyudiOS Assignment | Stage | Notes / Warnings |
| :---: | :--- | :--- | :--- |
| **0** | `BOOT` Button | System | Strapping pin — leave unconnected |
| **1** | *Free (Expansion)* | Stage 6 | EyuScript I2C SDA / ADC / CH375B RX |
| **2** | *Free (Expansion)* | Stage 6 | EyuScript I2C SCL / ADC / CH375B TX |
| **3** | `Serial1 RX` (Leonardo TX1) | Stage 4 / 6 | Strapping pin; use 5V→3.3V divider |
| **4** | VGA Red Bit 0 (`R0` LSB / 3-Bit R) | Stage 2 & 3 | `2 kΩ` (8-bit) or `270 Ω` (3-bit) |
| **5** | VGA Green Bit 0 (`G0` LSB / 3-Bit G) | Stage 2 & 3 | `2 kΩ` (8-bit) or `270 Ω` (3-bit) |
| **6** | VGA Blue Bit 0 (`B0` LSB / 3-Bit B) | Stage 2 & 3 | `1 kΩ` (8-bit) or `270 Ω` (3-bit) |
| **7** | VGA `H-Sync` (Pin 13) | Stage 2 & 3 | Direct or `68 Ω` |
| **8** | *Free (Expansion)* | Stage 6 | Recommended for SDMMC 4-Bit `DAT1` |
| **9** | *Free (Expansion)* | Stage 6 | Recommended for SDMMC 4-Bit `DAT2` |
| **10** | MicroSD `CS` / `DAT3` | **Stage 1** | Core storage pin |
| **11** | MicroSD `MOSI` / `CMD` | **Stage 1** | Core storage pin |
| **12** | MicroSD `SCK` / `CLK` | **Stage 1** | Core storage pin |
| **13** | MicroSD `MISO` / `DAT0` | **Stage 1** | Core storage pin |
| **14** | *Free (Expansion)* | Stage 6 | EyuScript GPIO / Interrupt |
| **15** | VGA `V-Sync` (Pin 14) | Stage 2 & 3 | Direct or `68 Ω` |
| **16** | Audio I2S `LRC` / `WS` | Stage 5 | MAX98357A / PCM5102 |
| **17** | Audio I2S `BCLK` | Stage 5 | MAX98357A / PCM5102 |
| **18** | Audio I2S `DOUT` / Buzzer PWM | Stage 5 | I2S data out or passive buzzer |
| **19** | Native USB OTG `D-` | Stage 4 | Wired to onboard `USB` (OTG) port |
| **20** | Native USB OTG `D+` | Stage 4 | Wired to onboard `USB` (OTG) port |
| **21** | `VBUS_ENABLE_PIN` | Stage 4 | Driven `HIGH` at boot (5V USB power) |
| **26–32** | ⛔ **RESERVED** | Internal | SPI Flash — NEVER USE |
| **33–37** | ⛔ **RESERVED** | Internal | Octal-SPI (OPI) PSRAM — NEVER USE |
| **38** | VGA Red Bit 1 (`R1` Mid) | Stage 3 | `1 kΩ` resistor |
| **39** | VGA Red Bit 2 (`R2` MSB) | Stage 3 | `470 Ω` resistor |
| **40** | VGA Green Bit 1 (`G1` Mid) | Stage 3 | `1 kΩ` resistor |
| **41** | VGA Green Bit 2 (`G2` MSB) | Stage 3 | `470 Ω` resistor |
| **42** | VGA Blue Bit 1 (`B1` MSB) | Stage 3 | `470 Ω` resistor |
| **43** | `UART0 TX` (USB-Serial) | **Stage 1** | PC Debug & EyuMirror 2 Mbps |
| **44** | `UART0 RX` (USB-Serial) | **Stage 1** | PC Debug & EyuMirror 2 Mbps |
| **45** | ⚠️ Strapping Pin | System | Do not pull `HIGH` at boot |
| **46** | `Serial1 TX` (Leonardo RX1) | Stage 4 / 6 | Strapping pin — do not pull `HIGH` at boot |
| **47** | *Free (Expansion)* | Stage 6 | Dedicated Buzzer / EyuScript GPIO |
| **48** | Onboard WS2812 RGB LED | System | Status Indicator (`NEOPIXEL_PIN`) |

---

# 🩺 Appendix B: NeoPixel Status Light (GPIO 48 — WS2812B) & Troubleshooting

EyudiOS drives an addressable **WS2812B RGB NeoPixel** status LED on **GPIO 48** (`NEOPIXEL_PIN`, `NEO_GRB + NEO_KHZ800`, brightness `50/255`) so you can diagnose boot progress, network activity, storage status, and input connections at a glance — even with no monitor attached.

## Hardware & Wiring Notes
- **Onboard RGB LED (YD-ESP32-S3 / DevKitC-1):** Most ESP32-S3 development boards already include a built-in WS2812 LED on **GPIO 48** — no extra wiring needed.
  > [!TIP]
  > **LED Never Lights Up? (`RGB` Solder Jumper):** Many YD-ESP32-S3 boards ship with the onboard RGB LED disconnected by default. Bridge the tiny two-pad **`RGB`** jumper on the PCB with a drop of solder to enable it.
- **Wiring an External WS2812B LED:**
  ```text
  ESP32-S3                 External WS2812B NeoPixel
  ┌──────────┐            ┌─────────────────────────┐
  │  GPIO 48 ├──[ 330Ω ]─►│ DIN (Data In)           │
  │  5V      ├───────────►│ VCC (5V / 3.3V)         │
  │  GND     ├───────────►│ GND                     │
  └──────────┘            └─────────────────────────┘
  ```

## Complete NeoPixel Color & Blink Codes

| LED Color / Pattern | Hex Code | Meaning / Active State |
| :--- | :---: | :--- |
| 🔴 **Solid Red** | `#FF0000` | Initial boot (`setup()`), storage mount failed, or **EyuScript VM Error (GSOD)** |
| 🟢 **Solid Green** | `#00FF00` | **MicroSD card** mounted successfully (`SDMMC`/`SPI`) **or** foreground **EyuScript** running |
| 🟢 **2× Green Blink** *(100 ms)* | `#00FF00` | **Wi-Fi connected** successfully (IP address obtained) |
| 🩵 **Solid Cyan** | `#00FFFF` | No MicroSD card, but **CH375B USB Flash Drive** mounted |
| 🟡 **Solid Yellow** | `#FFFF00` | Hardware initialized — Desktop launching **or** **Web Browser v2** actively fetching a page |
| 🔵 **Solid Blue** | `#0000FF` | **FTP Server** actively transferring a file (`RETR` download / `STOR` upload) |
| 🔵 **3× Blue Blink** *(150 ms)* | `#0000FF` | **Bluetooth BLE** device (wireless keyboard / gamepad) connected |
| 🩷 **1× Pink Blink** *(150 ms)* | `#FF1493` | **USB Keyboard** connected via Arduino Leonardo coprocessor |
| 🩷 **2× Pink Blink** *(150 ms)* | `#FF1493` | **USB Mouse** connected via Arduino Leonardo coprocessor |
| ⚫ **Off** | `#000000` | Idle after EyuScript exit, Web Browser fetch completion, or FTP transfer finish |

## Common Issues & Fixes

| Symptom | Likely Cause | Fix |
| :--- | :--- | :--- |
| **SD card not detected** | 5V regulator module powered from `3.3V`, or `MOSI`/`MISO` swapped | Use `5V` on regulator modules, `3.3V` on passive breakouts; format card as `FAT32`; try `sdmode spi`. |
| **EyuMirror connects but stays black** | `auto_start_uart: true` not enabled in `/settings.json` or wrong COM port | Verify `/settings.json`, close any Serial Monitor holding the COM port, restart `eyu_mirror.py`. |
| **EyuMirror Wi-Fi TCP cannot connect** | 5 GHz Wi-Fi used, different subnet, or firewall blocking port `8092` | Use 2.4 GHz Wi-Fi only, verify IP & listening state via `wifi status` / `mirror status`, ensure PC and ESP32 are on the same LAN. |
| **VGA monitor shows "No Signal"** | `H-Sync (7)` and `V-Sync (15)` swapped, or missing common `GND` | Verify Pin 13 (`GPIO 7`), Pin 14 (`GPIO 15`), and tie all VGA ground pins (`5,6,7,8,10`) to ESP32-S3 `GND`. |
| **8-Bit VGA colors look banded/inverted** | MSB/LSB resistors swapped, or still in `vgamode 3` | Confirm `470 Ω` is on GPIOs `39, 41, 42` and `2 kΩ` is on `4, 5`; run `vgamode 8` + `reboot`. |
| **USB OTG keyboard/mouse has no power** | `USB` (OTG) port lacks 5V VBUS supply | Bridge the `OTG / 5V` solder jumper on the board's underside and use a `5V 2A` supply. |
| **No sound from I2S DAC** | `SCK` left floating on `PCM5102`, or `BCLK`/`LRC` swapped | Verify `BCLK=17`, `LRC=16`, `DOUT=18`; tie `SCK` to `GND` on `PCM5102`. |
