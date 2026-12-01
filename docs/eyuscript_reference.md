# EyuScript Comprehensive Language Reference Guide (v3.0 TURBO)

[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](eyuscript_reference.md)
[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](tr/eyuscript_reference.md)

> **Eyudio OS ESP32-S3 Edition v3.0** — Hardware-Accelerated Bytecode Virtual Machine (VM) & High-Performance Scripting Language  
> Powered by Xtensa® Dual-Core LX7 @ 240 MHz, 8 MB External PSRAM, 128-bit SIMD Vector Instructions, Direct DMA Double-Buffered VGA Architecture, and FreeRTOS Multitasking.

---

## 📖 Table of Contents
1. [Introduction: What is EyuScript and How It Works](#1-introduction-what-is-eyuscript-and-how-it-works)
2. [Execution Models: Foreground vs Background](#2-execution-models-foreground-vs-background)
3. [Master Quick Command Specification Table](#3-master-quick-command-specification-table)
4. [Display and VGA Graphics Engine](#4-display-and-vga-graphics-engine)
5. [Color System and Palettes](#5-color-system-and-palettes)
6. [Console, Text, and Font Operations](#6-console-text-and-font-operations)
7. [Variables, Expressions, and Arithmetic](#7-variables-expressions-and-arithmetic)
8. [Math, Trigonometry, and 2D Vector Engine](#8-math-trigonometry-and-2d-vector-engine)
9. [TURBO Hardware Registers and Pointer Indirection (R0..R1023)](#9-turbo-hardware-registers-and-pointer-indirection-r0r1023)
10. [String Pool and Text Manipulation](#10-string-pool-and-text-manipulation)
11. [Dynamic Memory and PSRAM Arrays (1D & 2D Matrices)](#11-dynamic-memory-and-psram-arrays-1d--2d-matrices)
12. [Control Flow, Conditions, and Loops](#12-control-flow-conditions-and-loops)
13. [Modular Functions, Local Scope, and Libraries](#13-modular-functions-local-scope-and-libraries)
14. [Structured Exception Handling (TRY / THROW / CATCH)](#14-structured-exception-handling-try--throw--catch)
15. [Hardware GPIO & Analog ADC Interfacing](#15-hardware-gpio--analog-adc-interfacing)
16. [Universal I2C and SPI Hardware Bus Protocols](#16-universal-i2c-and-spi-hardware-bus-protocols)
17. [User Input (Mouse, Keyboard, Gamepad)](#17-user-input-mouse-keyboard-gamepad)
18. [Audio and Sound Engine (Buzzer, DAC, & I2S Audio)](#18-audio-and-sound-engine-buzzer-dac--i2s-audio)
19. [Networking, Internet, and IoT (WiFi, HTTP, WebSockets, UDP)](#19-networking-internet-and-iot-wifi-http-websockets-udp)
20. [SD Card and File System Operations](#20-sd-card-and-file-system-operations)
21. [Pre-built Graphical UI Components](#21-pre-built-graphical-ui-components)
22. [Inter-Process Communication (IPC) and Background Services](#22-inter-process-communication-ipc-and-background-services)
23. [Hands-On Real-World Example Projects](#23-hands-on-real-world-example-projects)

---

## 1. Introduction: What is EyuScript and How It Works

**EyuScript** is a custom language and bytecode virtual machine written in C++ specifically for Eyudio OS and the ESP32-S3 microcontroller. It combines **the simplicity of BASIC with the execution performance of C**.

### Core Architecture Pillars:
1. **Two-Pass Bytecode Compiler:**  
   Scripts are never interpreted as raw strings line-by-line during runtime. When loaded, a program undergoes two compiler passes to resolve labels (`:label`), functions (`FUNC`), variables, and `INCLUDE/IMPORT` dependencies directly into fixed 32-bit `Instruction` structures.
2. **Xtensa 128-Bit SIMD Acceleration:**  
   VGA clearing and bulk graphics rendering exploit the ESP32-S3 PIE (Processor Instruction Extension) vector instructions, processing 16 bytes simultaneously per clock cycle.
3. **Direct DMA Scanline Memory Access:**  
   While an EyuScript app is active, FreeRTOS kernel mutex locks per pixel/scanline are bypassed; pixels stream straight into the DMA scanline pointers.
4. **Hybrid Memory Architecture:**  
   The critical first 64 registers (`R0..R63`) reside in ultra-fast internal SRAM, while large arrays, sprite pools, and dynamic variables scale across 8 MB of external PSRAM.

---

## 2. Execution Models: Foreground vs Background

EyuScript provides two distinct operating modes:

| Feature | Foreground App (`run`) | Background Service (`runbg`) |
| :--- | :--- | :--- |
| **Launch Command** | `run app.eyu` (Esdos CLI or GUI) | `runbg service.eyu` |
| **Target CPU Core** | Core 1 (Parallel with UI/Display engine) | Core 0 (Shared with Network/Kernel) |
| **VGA Graphics** | **Full Access** (`CLS`, `LINE`, `SHOW`, etc.) | **Headless** (No direct framebuffer writes) |
| **Display Swapping** | Direct double buffering | Communicates via `IPC` variables |
| **Primary Use Cases** | Games, interactive GUI tools, visual apps | Sensor pollers, IoT daemons, background web APIs |

---

## 3. Master Quick Command Specification Table

Below is the complete reference table for all **80+ instructions and keywords** supported by EyuScript:

| Category | Command | Syntax | Parameters & Return | Description |
|:---|:---|:---|:---|:---|
| **Graphics** | `CLS` / `CLEAR` | `CLS [color]` | Background color (optional) | 128-bit SIMD instant screen clear (~30µs). |
| **Graphics** | `SHOW` | `SHOW` | None | Flips the backbuffer to frontbuffer (VGA Page Flip). |
| **Graphics** | `FASTFILL` / `RECT` | `FASTFILL x y w h [c]` | `x, y, w, h, color` | Draws a filled colored rectangle. |
| **Graphics** | `DRAWRECT` | `DRAWRECT x y w h [c]` | `x, y, w, h, color` | Draws a wireframe rectangle border. |
| **Graphics** | `SQUARE` | `SQUARE x y size` | `x, y, size` | Draws a square. |
| **Graphics** | `CIRCLE` | `CIRCLE x y r [c]` | `x, y, radius, color` | Draws a wireframe circle. |
| **Graphics** | `FILLCIRCLE` | `FILLCIRCLE x y r [c]` | `x, y, radius, color` | Draws a solid filled circle. |
| **Graphics** | `LINE` | `LINE x1 y1 x2 y2 [c]` | `x1, y1, x2, y2, color` | Draws a line via Bresenham's algorithm. |
| **Graphics** | `PIXEL` | `PIXEL x y [c]` | `x, y, color` | Plots a single pixel at coordinates. |
| **Graphics** | `SHADOW` | `SHADOW x y w h` | `x, y, w, h` | Hardware 50% alpha-blended frosted glass/shadow. |
| **Graphics** | `DRAWBMP` | `DRAWBMP path x y` | `file_path, x, y` | Renders an SD card BMP bitmap directly. |
| **Graphics** | `LOADSPRITE` | `LOADSPRITE id path` | `id (0..15), file_path` | Loads an 8-bit BMP sprite into hardware memory. |
| **Graphics** | `DRAWSPRITE` | `DRAWSPRITE id x y` | `id, x, y` | Blits a hardware sprite directly via DMA scanlines. |
| **Display** | `SETCOLOR` | `SETCOLOR r g b` / `<hex>` | Accent color | Sets active primary drawing color. |
| **Display** | `SETBGCOLOR` | `SETBGCOLOR r g b` | Background color | Sets default canvas background color. |
| **Display** | `SETTEXTCOLOR` | `SETTEXTCOLOR r g b` | Text color | Sets font foreground color for `PRINT`. |
| **Display** | `GETSCREEN` | `GETSCREEN [wVar] [hVar]` | Screen width & height | Stores active resolution into variables (e.g. 400x300). |
| **Display** | `CURSOR` | `CURSOR 0` or `1` | `0` (Hide) / `1` (Show) | Enables or disables mouse cursor rendering on `SHOW`. |
| **Console** | `PRINT` | `PRINT <expr>` | String, number, or variable | Prints text without advancing to a new line. |
| **Console** | `PRINTLN` | `PRINTLN <expr>` | String, number, or variable | Prints text and advances cursor to the next line. |
| **Console** | `SETCURSOR` | `SETCURSOR col row` | `col (0..49), row (0..24)` | Positions character cursor (8x12 grid). |
| **Console** | `SETTEXT` | `SETTEXT size [font]` | `size (1..4), font` | Adjusts text rendering scale. |
| **Console** | `LOG` | `LOG <msg>` | String | Outputs message to serial and OS system logs. |
| **Console** | `PROFILE` | `PROFILE "tag"` | String | Starts or measures microsecond execution profile. |
| **Variables** | `SET` | `SET var = val` or `var = x` | Variable name & value | Declares or assigns a variable. |
| **Arithmetic** | `ADD` / `SUB` | `ADD var val` | `var` updated in-place | Adds or subtracts value from variable. |
| **Arithmetic** | `MUL` / `DIV` | `MUL var val` | `var` updated in-place | Multiplies or divides variable. |
| **Arithmetic** | `MOD` / `INC` / `DEC` | `INC var` | `var` updated in-place | Modulo, increment (+1), or decrement (-1). |
| **Arithmetic** | `TOINT` | `TOINT var` | `var` converted to int | Rounds a floating-point variable to integer. |
| **Math** | `RANDOM` | `RANDOM min max` | `math_result` | Generates a random integer within range. |
| **Math** | `SEED` | `SEED num` | Random seed | Initializes pseudo-random number generator. |
| **Math** | `SIN` / `COS` / `TAN` | `SIN rad` | `math_result` | Computes trigonometric sine, cosine, or tangent. |
| **Math** | `ATAN2` | `ATAN2 y x` | `math_result` | Computes 2-argument arctangent in radians. |
| **Math** | `SQRT` / `POW` / `ABS` | `SQRT val` | `math_result` | Square root, power exponent, or absolute value. |
| **Math** | `ROUND` / `FLOOR` / `CEIL`| `FLOOR var val` | Target variable | Rounds to nearest, floor, or ceiling. |
| **Math** | `MIN` / `MAX` | `MIN varA varB` | `math_result` | Evaluates minimum or maximum of two values. |
| **Vector** | `VEC2_ADD` / `SUB` | `VEC2_ADD vRes v1 v2` | `vRes_x, vRes_y` | 2D vector addition and subtraction. |
| **Vector** | `VEC2_MUL` | `VEC2_MUL vRes v1 scalar` | `vRes_x, vRes_y` | Multiplies 2D vector by scalar factor. |
| **Vector** | `VEC2_DOT` | `VEC2_DOT scalar v1 v2` | `scalar` variable | Computes 2D vector scalar dot product. |
| **Register** | `RLOAD` / `RMOV` | `RLOAD R0 100` / `RMOV R1 R0` | `R0..R1023` | High-speed register load & copy. |
| **Register** | `RSAVE` | `RSAVE var R0` | `var` variable | Copies register value to standard variable. |
| **Register** | `RADD` / `RSUB` | `RADD R0 R1 R2` | `R0 = R1 + R2` | Fast register addition & subtraction. |
| **Register** | `RMUL` / `RDIV` | `RMUL R0 R1 R2` | `R0 = R1 * R2` | Fast register multiplication & division. |
| **Register** | `RPIXEL` / `RLINE` | `RLINE R0 R1 R2 R3 [c]` | Register coordinates | Draws primitives directly from register values. |
| **Register** | `RGET_IND` / `RSET_IND`| `RGET_IND R0 R1` | Pointer indirection | `R0 = R[R[1]]` (Register pointer read & write). |
| **String** | `STRLEN` | `STRLEN str` | `strlen_result` | Measures string length in characters. |
| **String** | `SUBSTRING` | `SUBSTRING str start len` | `substr_result` | Extracts a substring slice. |
| **String** | `TOUPPER` / `TOLOWER` | `TOUPPER str` | `toupper_result` | Converts string to uppercase or lowercase. |
| **String** | `CONCAT` | `CONCAT dest s1 s2` | `dest` variable | Concatenates two strings together. |
| **Array** | `ARRAY` | `ARRAY name size [cols]` | 1D or 2D Array | Allocates 1D array or 2D matrix in PSRAM. |
| **Array** | `ASET` / `AGET` | `ASET arr idx val` | Target variable | Sets or gets element in 1D array. |
| **Array** | `ASET2D` / `AGET2D` | `ASET2D mat row col val`| Target variable | Sets or gets element in 2D matrix. |
| **Array** | `ALEN` | `ALEN arr destVar` | `destVar` | Returns total capacity of array. |
| **Flow** | `IF` / `ELSE` / `ENDIF` | `IF cond ... ENDIF` | Logical block | Conditional branch (Single-line `IF cond THEN act`). |
| **Flow** | `FOR` / `NEXT` | `FOR i = 1 TO 10 [STEP 1]` | Counter variable | Counted repetition loop. |
| **Flow** | `WHILE` / `WEND` | `WHILE cond ... WEND` | Logical loop | Loops while condition remains true. |
| **Flow** | `GOTO` / `GOSUB` | `GOTO :label` / `GOSUB :label` | Flow jump | Unconditional jump or subroutine call (`RETURN`). |
| **Flow** | `WAIT` / `YIELD` | `WAIT ms` | Delay duration | Delays execution and yields time to FreeRTOS. |
| **Flow** | `EXIT` | `EXIT` | Program end | Terminates script and returns to desktop. |
| **Module** | `IMPORT` / `INCLUDE` | `IMPORT "lib.eyu"` | `#pragma once` | Includes external script with duplicate guard. |
| **Module** | `FUNC` / `ENDFUNC` | `FUNC name ... ENDFUNC` | Function definition | Declares user function with argument support. |
| **Module** | `CALL` | `CALL name [WITH a,b] [RET res]`| Return variable | Executes function with arguments & return binding. |
| **Module** | `LOCAL` | `LOCAL x, y, z` | Local stack | Protects variables during recursive calls. |
| **Exception**| `TRY` / `THROW` / `CATCH` | `TRY ... THROW "Err" ... CATCH` | Exception block | Structured exception handling. |
| **Input** | `GETMOUSE` | `GETMOUSE x y btnL [btnR] [w]` | Variables | Reads mouse coordinates and button states. |
| **Input** | `GETKEY` / `LASTKEY` | `GETKEY var` | Character variable | Reads last pressed keyboard character. |
| **Input** | `ISKEYDOWN` | `ISKEYDOWN hidCode var` | `1` or `0` | Tests whether specific keyboard key is pressed. |
| **Input** | `GAMEPAD` / `ANALOG` | `GAMEPAD padId btn var` | `1` or `0` | Reads gamepad digital buttons and analog sticks. |
| **Hardware** | `PINMODE` | `PINMODE pin OUTPUT/INPUT` | Pin mode | Configures GPIO direction. |
| **Hardware** | `DIGITALWRITE` / `READ` | `DIGITALWRITE pin 1/0` | `lastread` (read) | Writes or reads digital logic level on GPIO. |
| **Hardware** | `ANALOGREAD` | `ANALOGREAD pin` | `lastread` (0..4095) | Reads 12-bit analog voltage via internal ADC. |
| **I2C** | `I2C_BEGIN` / `SCAN` | `I2C_BEGIN [sda] [scl] [hz]` | `i2c_devices` | Initializes I2C master and scans for devices. |
| **I2C** | `I2C_WRITE` / `WRITE16`| `I2C_WRITE addr reg val` | `i2c_status` | Writes 8-bit or 16-bit value to device register. |
| **I2C** | `I2C_READ_S16` / `S16LE`| `I2C_READ_S16 addr reg [var]` | Signed 16-bit | Reads MPU6050 (BE) or BMP280 (LE) sensor data. |
| **SPI** | `SPI_BEGIN` / `TRANSFER`| `SPI_TRANSFER byte [var]` | `spi_result` | Transfers byte bidirectionally on SPI bus. |
| **Audio** | `TONE` / `BEEP` | `TONE freq duration_ms` | Buzzer/DAC | Generates pure frequency audio tone. |
| **Audio** | `PLAY` / `AUDIO` | `PLAY "/file.wav"` | I2S Audio | Streams WAV/MP3 audio files from SD card. |
| **Network** | `WIFIBEGIN` / `STATUS` | `WIFIBEGIN "SSID" "PASS"` | `wifistatus` | Connects to Wi-Fi and queries status. |
| **Network** | `HTTPGET` / `HTTPPOST` | `HTTPGET "http://api.io/data"`| `http_result` | Sends HTTP GET or POST request to web API. |
| **Network** | `JSONPARSE` / `JSONGET` | `JSONGET "temp" var` | Target variable | Parses JSON response and extracts keys. |
| **Files** | `FILEREAD` / `FILEWRITE`| `FILEWRITE "/log.txt" data` | SD Card | Reads or writes text file on SD card. |
| **Files** | `FILEAPPEND` / `FILESIZE`| `FILEAPPEND "/log.txt" data` | SD Card / Size | Appends data to file or inspects byte size. |
| **UI** | `BUTTON` | `BUTTON x y w h "Label"` | `button_click` (1/0) | Renders clickable interactive button control. |
| **UI** | `PROGRESSBAR` | `PROGRESSBAR x y w percent` | Framebuffer | Renders a styled graphical progress bar. |
| **IPC** | `IPC` | `IPC "key" "val"` | Global state | Shares variable with background tasks or OS apps. |

---

## 4. Display and VGA Graphics Engine

Eyudio OS operates at 400x300 resolution with 8-bit R3G3B2 or 16-bit RGB color depth, backed by a **hardware double-buffered DMA architecture**.

> [!IMPORTANT]
> **Double Buffering Rule:**  
> Nothing drawn is shown on screen until `SHOW` is called! Every drawing command renders into an invisible backbuffer. Calling `SHOW` flips the backbuffer and frontbuffer instantaneously, eliminating screen tearing and flicker.

### `CLS` / `CLEAR`
* **Purpose:** Instantly clears the screen buffer in ~30 microseconds via 128-bit SIMD vector instructions.
* **Syntax:** `CLS` or `CLS <color>` or `CLEAR <color>`
* **Example:**
  ```basic
  CLS            # Clears canvas with default background color
  CLEAR 0x0000   # Clears screen to pure black
  CLS 0x0810     # Clears canvas with dark navy blue
  ```

### `SHOW`
* **Purpose:** Flips the backbuffer to the physical VGA output.
* **Syntax:** `SHOW`
* **Example:**
  ```basic
  FASTFILL 10 10 100 100 0x07E0   # Render green square (invisible in backbuffer)
  SHOW                             # Presented on screen instantly!
  ```

### `FASTFILL` / `RECT` & `DRAWRECT`
* **Purpose:** `FASTFILL` (or `RECT`) renders solid filled rectangles; `DRAWRECT` renders hollow wireframe rectangles.
* **Syntax:**  
  `FASTFILL x y width height [color]`  
  `DRAWRECT x y width height [color]`
* **Example:**
  ```basic
  FASTFILL 50 50 200 100 0xF800   # Solid red card
  DRAWRECT 50 50 200 100 0xFFFF   # White 1px border
  SHOW
  ```

### `SHADOW` (Hardware 50% Acrylic Alpha Blend)
* **Purpose:** Darkens underlying pixels across the specified rectangle by 50% using parallel 32-bit channel division mask (`0x6E6E6E6E`). Produces frosted glass and modern drop shadow effects with zero CPU floating-point overhead.
* **Syntax:** `SHADOW x y width height`
* **Example:**
  ```basic
  LINE 0 0 400 300 0x07FF
  SHADOW 40 40 320 220       # Frosted glass drop shadow over background
  DRAWRECT 40 40 320 220 0xFFFF
  SHOW
  ```

### `CIRCLE` & `FILLCIRCLE`
* **Purpose:** Draws hollow circles (`CIRCLE`) or solid disks (`FILLCIRCLE`).
* **Syntax:**  
  `CIRCLE x y radius [color]`  
  `FILLCIRCLE x y radius [color]`
* **Example:**
  ```basic
  FILLCIRCLE 200 150 40 0xFDE0   # Solid yellow sun
  CIRCLE 200 150 45 0xFFE0       # Bright halo ring
  SHOW
  ```

### `LINE` & `PIXEL`
* **Purpose:** Renders straight lines (`LINE`) using Bresenham's algorithm or sets individual pixels (`PIXEL`).
* **Syntax:**  
  `LINE x1 y1 x2 y2 [color]`  
  `PIXEL x y [color]`

### `LOADSPRITE` & `DRAWSPRITE` / `FASTSPRITE`
* **Purpose:** Loads an 8-bit BMP sprite from the SD card into one of 16 hardware slots (0..15) and blits it directly into VGA DMA scanlines at 60+ FPS.
* **Syntax:**  
  `LOADSPRITE id "path.bmp"`  
  `DRAWSPRITE id x y`
* **Example:**
  ```basic
  LOADSPRITE 0 "/sprites/player.bmp"
  DRAWSPRITE 0 120 80
  SHOW
  ```

### `CURSOR` / `SHOWCURSOR` / `HIDECURSOR`
* **Purpose:** Controls whether the hardware mouse cursor is drawn automatically during `SHOW`.
* **Syntax:** `CURSOR 0` (Hide) or `CURSOR 1` (Show)

---

## 5. Color System and Palettes

EyuScript accepts colors in two standard formats:
1. **RGB Decimal:** `r g b` (Three integer values from 0 to 255).
2. **16-Bit HEX:** `0xRRGGBB` or `0xRGB` (e.g. `0xF800` Red, `0x07E0` Green, `0x001F` Blue).

```basic
SETCOLOR 0 255 120      # Bright neon green accent
SETBGCOLOR 10 15 25     # Deep space blue background
SETTEXTCOLOR 255 255 0  # Yellow console text
```

---

## 6. Console, Text, and Font Operations

EyuScript formats character output across a 50-column by 25-row grid (8x12 pixel GLCD font matrix).

### `PRINT` and `PRINTLN`
* **Purpose:** Renders text at the character cursor. `PRINTLN` appends a carriage return and newline.
* **Example:**
  ```basic
  SETCURSOR 2 4
  PRINT "User Name: "
  SETCOLOR 0 255 220
  PRINTLN "Admin"
  SHOW
  ```

### String Variable Interpolation (`"{var}"`):
Embed any variable name inside double quotes using `{var_name}`:
```basic
score = 4500
PRINTLN "Congratulations! Final Score: {score}"
```

### `SETCURSOR col row`
* **Purpose:** Sets the text cursor position on the 50x25 character grid (`col`: 0..49, `row`: 0..24).

---

## 7. Variables, Expressions, and Arithmetic

EyuScript includes a full **Shunting-Yard operator precedence parser** supporting parenthesized expressions, multiplication, division, addition, subtraction, and modulo.

### Variable Assignment:
```basic
# Both syntax variants are supported:
SET speed = 120
distance = (speed * 2.5) + 15
integer_val = 45
float_val = 3.14159
title = "Hello Eyudio!"
```

### In-Place Arithmetic:
```basic
score = 100
ADD score 50     # score = 150
SUB score 20     # score = 130
MUL score 2      # score = 260
DIV score 4      # score = 65
MOD score 10     # score = 5
INC score        # score = 6 (+1)
DEC score        # score = 5 (-1)
TOINT float_val  # 3.14159 -> 3
```

---

## 8. Math, Trigonometry, and 2D Vector Engine

High-performance mathematical and vector routines designed for physics simulations, game mechanics, and particle systems:

### Functions and Trigonometry:
```basic
rad = 1.57079      # 90 degrees in radians
SIN rad            # Writes result to math_result
sine_val = math_result

COS rad
cos_val = math_result

RANDOM 1 100       # Generates random integer 1..100
rand_val = math_result

SQRT 144           # math_result = 12
POW 2 8            # math_result = 256
ABS -50            # math_result = 50
```

### 2D Vector Engine:
Every vector is represented in memory by two fields: `<name>_x` and `<name>_y`.
```basic
# Define vector va and vb
va_x = 10.0
va_y = 20.0
vb_x = 5.0
vb_y = 2.0

# 1. Vector Addition: vc = va + vb (vc_x=15, vc_y=22)
VEC2_ADD vc va vb

# 2. Vector Scalar Multiplication: vd = va * 1.5
VEC2_MUL vd va 1.5

# 3. Vector Dot Product: dot = (10*5) + (20*2) = 90
VEC2_DOT vdot va vb
```

---

## 9. TURBO Hardware Registers and Pointer Indirection (R0..R1023)

For performance-critical loops requiring thousands of operations per second with zero string lookup latency, EyuScript provides **hardware VM registers**:
* `R0 .. R63`: Reside in internal high-speed SRAM.
* `R64 .. R1023`: Reside in fast external PSRAM.

```basic
RLOAD R0 100        # R0 = 100
RLOAD R1 25         # R1 = 25
RADD R2 R0 R1       # R2 = R0 + R1 = 125 (~0.01 microseconds!)
RMUL R3 R2 R1       # R3 = 125 * 25

# Direct register-based graphic rendering:
RLOAD R10 50        # X1
RLOAD R11 60        # Y1
RLOAD R12 200       # X2
RLOAD R13 180       # Y2
RLINE R10 R11 R12 R13 0x07E0   # Renders line directly from registers!

# Pointer Indirection (Register pointer access):
RLOAD R50 70        # R50 = 70 (Pointer target)
RLOAD R51 999       # Value to write
RSET_IND R51 R50    # R[70] = 999 (Writes R51 into address stored in R50)
RGET_IND R52 R50    # R52 = R[70] (Reads address stored in R50 -> 999)
```

---

## 10. String Pool and Text Manipulation

```basic
first = "Eyudio"
last = "OS"

# 1. String Concatenation
CONCAT full_name first last     # full_name = "EyudioOS"

# 2. String Length
STRLEN full_name                # strlen_result = 8

# 3. Substring Extraction (source, start, length)
SUBSTRING full_name 0 3         # substr_result = "Eyu"

# 4. Case Conversion
TOUPPER full_name               # toupper_result = "EYUDIOOS"
TOLOWER full_name               # tolower_result = "eyudioos"
```

---

## 11. Dynamic Memory and PSRAM Arrays (1D & 2D Matrices)

Leverage the ESP32-S3's 8 MB PSRAM to allocate massive 1-dimensional lists or 2-dimensional grid matrices:

```basic
# 1-Dimensional Array (1024 Elements)
ARRAY scores 1024
ASET scores 0 9500          # scores[0] = 9500
ASET scores 1 8200          # scores[1] = 8200
AGET top_score scores 0     # top_score = 9500
ALEN scores array_len       # array_len = 1024

# 2-Dimensional Matrix (256 Rows, 16 Columns)
ARRAY gameMap 256 16
ASET2D gameMap 10 5 42      # gameMap[10][5] = 42
AGET2D tile gameMap 10 5    # tile = 42
```

---

## 12. Control Flow, Conditions, and Loops

### `IF` / `ELSEIF` / `ELSE` / `ENDIF`
```basic
IF health > 50
  PRINTLN "Status: Healthy"
ELSEIF health > 20
  PRINTLN "Status: Wounded"
ELSE
  PRINTLN "Status: Critical!"
ENDIF

# Single-line IF:
IF mLeft == 1 THEN GOTO :clicked
```

### `FOR` / `NEXT` Loop
```basic
FOR i = 1 TO 10 STEP 2
  PRINTLN "Step: {i}"
NEXT i
```

### `WHILE` / `WEND` Loop
```basic
counter = 0
WHILE counter < 100
  INC counter
  WAIT 10
WEND
```

### `GOTO`, `GOSUB`, and `RETURN`
```basic
GOSUB :play_sfx
GOTO :main_menu

:play_sfx
TONE 880 50
RETURN
```

---

## 13. Modular Functions, Local Scope, and Libraries

EyuScript provides a complete library and function ecosystem through `IMPORT`, `FUNC`, `CALL`, `LOCAL`, and `RETURN`.

### Importing External Libraries (`IMPORT` / `INCLUDE`):
```basic
# Automatically searches current working directory, then falls back to /libs/.
# #pragma once protection prevents redundant inclusions.
IMPORT "ssd1306.eyu"
IMPORT "vgamark.eyu"
```

### Declaring Functions with Arguments and Return Values:
Arguments are delivered inside the function as `arg0`, `arg1`, `arg2`, etc.
```basic
FUNC calculate_volume
  LOCAL w, h, d, result
  w = arg0
  h = arg1
  d = arg2
  result = w * h * d
  RETURN result
ENDFUNC

# Calling the function:
CALL calculate_volume WITH 10, 20, 5 RET volume
PRINTLN "Calculated Volume: {volume}"   # Output: 1000
```

> [!TIP]
> **Why `LOCAL` is Vital:**  
> The `LOCAL var1, var2` command pushes existing variable states to a call-depth stack. When the function returns, previous states are restored automatically (`unwind`), fully supporting recursive function calls.

---

## 14. Structured Exception Handling (TRY / THROW / CATCH)

Prevents script termination during recoverable hardware or file faults:

```basic
TRY
  file = "/missing_data.bin"
  FILEREAD file
  IF fileread_result == ""
    THROW "FILE_NOT_FOUND"
  ENDIF
CATCH
  PRINTLN "Error caught safely! System continues execution."
ENDTRY
```

---

## 15. Hardware GPIO & Analog ADC Interfacing

Directly inspect and control physical ESP32-S3 pins:

```basic
# Digital Output
PINMODE 2 OUTPUT
DIGITALWRITE 2 1     # Pull pin HIGH (Turn ON LED)
WAIT 500
DIGITALWRITE 2 0     # Pull pin LOW (Turn OFF LED)

# Digital Input
PINMODE 4 INPUT
DIGITALREAD 4
btn_state = lastread # 1 or 0

# Analog ADC Reading (12-bit ADC on GPIO 1)
ANALOGREAD 1
pot_val = lastread   # Value between 0 and 4095
```

---

## 16. Universal I2C and SPI Hardware Bus Protocols

Hardware-level serial bus communication for OLED displays, IMUs, environmental sensors, and external memory chips:

### I2C Bus Operations (e.g. MPU-6050 & SSD1306):
```basic
# 1. Initialize Bus (SDA: GPIO 8, SCL: GPIO 9 @ 400kHz Fast Mode)
I2C_BEGIN 8 9 400000

# 2. Scan Connected Devices
I2C_SCAN dev_list
PRINTLN "Detected I2C Addresses: {dev_list}"

# 3. Write 8-bit Byte to Register (Wake MPU-6050: Addr 0x68, Reg 0x6B, Val 0)
I2C_WRITE 0x68 0x6B 0

# 4. Read Signed 16-bit Big-Endian Data (Accel X: Reg 0x3B)
I2C_READ_S16 0x68 0x3B accel_x
PRINTLN "Accelerometer X: {accel_x}"
```

### SPI Bus Operations (Isolated HSPI):
```basic
SPI_BEGIN 12 13 11 10000000   # SCK, MISO, MOSI @ 10MHz
SPI_SELECT 10                 # CS pin LOW (Transaction active)
SPI_TRANSFER 0x9F chip_id     # Read JEDEC SPI flash ID
SPI_DESELECT 10               # CS pin HIGH (Transaction closed)
```

---

## 17. User Input (Mouse, Keyboard, Gamepad)

### USB and Bluetooth Mouse (`GETMOUSE`):
```basic
WHILE 1
  GETMOUSE mx my mLeft mRight mWheel
  IF mLeft == 1
    # Plot dot where left mouse clicked
    FILLCIRCLE mx my 5 0x07E0
    SHOW
  ENDIF
  WAIT 20
WEND
```

### Keyboard Reading:
```basic
GETKEY key
IF key != ""
  PRINTLN "Key Pressed: {key}"
ENDIF

# Check specific key state (e.g. 'W' key / HID 26)
ISKEYDOWN 26 is_w_down
IF is_w_down == 1
  PRINTLN "Moving Forward (W is pressed)!"
ENDIF
```

---

## 18. Audio and Sound Engine (Buzzer, DAC, & I2S Audio)

```basic
# Frequency and Duration (Hz, milliseconds):
TONE 440 100    # Note A4
WAIT 120
TONE 880 150    # Note A5

# Background WAV/MP3 Streaming via I2S DAC:
AUDIO VOLUME 85
PLAY "/music/chiptune.mp3"
```

---

## 19. Networking, Internet, and IoT (WiFi, HTTP, WebSockets, UDP)

```basic
# 1. Connect to Wi-Fi
WIFIBEGIN "My_Home_SSID" "password123"
WHILE wifistatus != "connected"
  WAIT 500
WEND
GETIP local_ip
PRINTLN "Connected! Local IP: {local_ip}"

# 2. REST API / HTTP GET Request
HTTPGET "http://worldtimeapi.org/api/timezone/Europe/Istanbul.json"
JSONPARSE http_result
JSONGET "datetime" current_time
PRINTLN "Current Time: {current_time}"

# 3. Real-time UDP Telemetry / IoT Datagram
UDPBEGIN 8888
UDPSEND "192.168.1.100" 8888 "TEMP:24.5C"
```

---

## 20. SD Card and File System Operations

```basic
# Overwrite / Create File
FILEWRITE "/savegame.dat" "SCORE=4500\nLEVEL=3\n"

# Append Data to Existing File
FILEAPPEND "/savegame.dat" "DATE=2026-11-30\n"

# Read File Content
FILEREAD "/savegame.dat"
content = fileread_result
PRINTLN "Saved Data:\n{content}"

# Inspect File Size in Bytes
FILESIZE "/savegame.dat"
byte_count = filesize_result
```

---

## 21. Pre-built Graphical UI Components

### `BUTTON` (Interactive Mouse Button):
```basic
# X, Y, Width, Height, Caption
BUTTON 100 80 120 30 "START"
IF button_click == 1
  TONE 1000 50
  PRINTLN "START Button Clicked!"
ENDIF
```

### `PROGRESSBAR` (Visual Progress Bar):
```basic
# X, Y, Width, Percentage (0..100)
FOR p = 0 TO 100
  PROGRESSBAR 50 200 300 p
  SHOW
  WAIT 25
NEXT p
```

---

## 22. Inter-Process Communication (IPC) and Background Services

Launch a background task from the Esdos shell using `runbg service.eyu`. The foreground script interacts with the service seamlessly through `IPC`:

```basic
# Foreground App:
IPC "robot_speed" "250"
IPC "headlight" "1"

# Background Service (service.eyu):
WHILE 1
  speed = {robot_speed}
  IF speed > 200
    DIGITALWRITE 5 1   # Trigger speed warning LED
  ENDIF
  WAIT 100
WEND
```

---

## 23. Hands-On Real-World Example Projects

### Example 1: Flicker-Free VGA Bouncing Ball (Double Buffer 60 FPS)
```basic
# ============================================================
# Bouncing Ball Animation Demo
# ============================================================
CURSOR 0
GETSCREEN sw sh

x = 200.0
y = 150.0
vx = 3.5
vy = 2.5
radius = 15

WHILE 1
  # 1. Update Physics
  x = x + vx
  y = y + vy

  # 2. Screen Boundary Collisions
  IF x <= radius THEN vx = -vx
  IF x >= sw - radius THEN vx = -vx
  IF y <= radius THEN vy = -vy
  IF y >= sh - radius THEN vy = -vy

  # 3. Render into Backbuffer
  CLS 0x0810                          # Deep blue background
  SHADOW 0 0 sw 30                    # Acrylic header shadow
  SETCURSOR 2 1
  SETCOLOR 0 255 220
  PRINTLN "EYUDIO OS - 60 FPS DOUBLE BUFFER DEMO"

  FILLCIRCLE x y radius 0xFDE0        # Glowing yellow ball
  CIRCLE x y radius 0xFFFF            # White outline

  # 4. Flip Buffers
  SHOW
  WAIT 16                             # Target ~60 FPS
WEND
```

### Example 2: Live Hardware I2C Sensor Plotter
```basic
# ============================================================
# Real-Time Telemetry Graph
# ============================================================
CLS 0x0000
I2C_BEGIN 8 9 400000
I2C_WRITE 0x68 0x6B 0                 # Wake MPU-6050

prevY = 150
x = 0

WHILE 1
  I2C_READ_S16 0x68 0x3B raw_ax       # Read X axis accelerometer
  curY = 150 + (raw_ax / 250)         # Scale to screen height

  IF x > 0
    LINE (x - 2) prevY x curY 0x07E0  # Bright green oscilloscope trace
  ENDIF

  prevY = curY
  x = x + 2

  IF x >= 400
    x = 0                             # Wrap around screen edge
    CLS 0x0000
  ENDIF

  SHOW
  WAIT 20
WEND
```

---
*Crafted with passion by the Eyudio OS Core Engineering Team.* 🚀
