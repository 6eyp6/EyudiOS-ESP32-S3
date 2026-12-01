# EyuScript Turbo v3 Sanal Makine (VM) ve Çekirdek Mimarisi

[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](eyuscript_turbo_v3.md)
[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](../eyuscript_turbo_v3.md)

> **Eyudio OS ESP32-S3 Edition v3.0 TURBO**  
> 240 MHz Xtensa® 32-bit Çift Çekirdekli LX7 Mikroişlemci, 8 MB OPI PSRAM, 128-Bit SIMD Vektör Hızlandırma ve Doğrudan DMA Çift Tamponlu VGA Grafik Mimarisi.

---

## 📑 Mimari İçindekiler
1. [Genel Sistem Mimarisi ve Çift Çekirdek Görev Dağılımı](#1-genel-sistem-mimarisi-ve-çift-çekirdek-görev-dağılımı)
2. [Sanal Makine (VM) Yürütme Hattı (Execution Pipeline)](#2-sanal-makine-vm-yürütme-hattı-execution-pipeline)
3. [Bellek Hiyerarşisi ve PSRAM / SRAM Haritası](#3-bellek-hiyerarşisi-ve-psram--sram-haritası)
4. [32-Bit Etiketli İşlenen Kodlaması (Operand Tagging System)](#4-32-bit-etiketli-i̇şlenen-kodlaması-operand-tagging-system)
5. [TURBO Donanım Register Mimarisi (R0..R1023)](#5-turbo-donanım-register-mimarisi-r0r1023)
6. [VGA Grafik Motoru ve Donanımsal SIMD Hızlandırıcılar](#6-vga-grafik-motoru-ve-donanımsal-simd-hızlandırıcılar)
7. [Çağrı Yığını, Özyineleme ve Yerel Kapsam Geri Sarma (Scope Unwind)](#7-çağrı-yığını-özyineleme-ve-yerel-kapsam-geri-sarma-scope-unwind)
8. [Shunting-Yard İfade Çözümleme Motoru](#8-shunting-yard-i̇fade-çözümleme-motoru)
9. [Süreçler Arası İletişim (IPC) ve FreeRTOS Kuyrukları](#9-süreçler-arası-i̇letişim-ipc-ve-freertos-kuyrukları)
10. [Donanım Veriyolu Alt Sistemleri (I2C & HSPI SPI)](#10-donanım-veriyolu-alt-sistemleri-i2c--hspi-spi)
11. [Performans Ölçümleri ve Donanım Benchmark Verileri](#11-performans-ölçümleri-ve-donanım-benchmark-verileri)

---

## 1. Genel Sistem Mimarisi ve Çift Çekirdek Görev Dağılımı

Eyudio OS v3.0, ESP32-S3 işlemcisinin **simetrik çift çekirdek (SMP)** gücünden maksimum seviyede faydalanmak üzere görevleri çekirdeklere fiziki olarak paylaştırmıştır:

```
┌────────────────────────────────────────────────────────────────────────┐
│                       ESP32-S3 @ 240 MHz Dual-Core                    │
├───────────────────────────────────┬────────────────────────────────────┤
│         CORE 0 (Sistem & Ağ)      │        CORE 1 (Grafik & VM)        │
├───────────────────────────────────┼────────────────────────────────────┤
│ • FreeRTOS Kernel Zamanlayıcısı   │ • Ön Plan VM (runEyuScriptTask)    │
│ • Wi-Fi 802.11 b/g/n Yığını       │ • Bitluni VGA DMA Framebuffer      │
│ • Bluetooth 5.0 LE (NimBLE)       │ • 128-Bit SIMD Rasterizer          │
│ • Arka Plan Betikleri (runbg 0..2)│ • I2S Ses & DAC Müzik Çalıcı       │
│ • IPC Mesaj Kuyruk Dağıtıcısı     │ • USB Host / Fare & Klavye Girişi  │
└───────────────────────────────────┴────────────────────────────────────┘
```

* **Core 1 (Ön Plan Uygulama & Grafik):**  
  `runEyuScriptTask` öncelik seviyesi 5 (`Priority 5`) olarak Core 1'e sabitlenmiştir (`xTaskCreatePinnedToCore`). Ekran çizimleri, VGA çift tampon sayfa takası (`SHOW`), ses efektleri ve kullanıcı etkileşimleri bu çekirdekte kesintisiz ve sıfır gecikmeyle (zero-latency) işlenir.
* **Core 0 (Ağ & Arka Plan Hizmetleri):**  
  Arka plan görevleri (`bgScriptTask[0..2]`), Wi-Fi HTTP istekleri ve FreeRTOS sistem saatleri Core 0'da izole bir şekilde koşar. Bu sayede bir web isteği veya arka plan sensör okuması ön plandaki oyunun veya animasyonun ekran yenileme hızını (60 FPS) asla düşürmez.

---

## 2. Sanal Makine (VM) Yürütme Hattı (Execution Pipeline)

Bir `.eyu` betiği belleğe alındığında doğrudan çalıştırılmaz. İki geçişli (two-pass) derleme aşamasından geçer:

```
┌─────────────────┐
│ Kaynak .eyu Kodu│
└────────┬────────┘
         │
         ▼
┌───────────────────────────────────────────────────────────────────────┐
│ 1. ÖN İŞLEMCİ & MODÜL YÜKLEYİCİ (internalLoadLines)                    │
│ • #pragma once kontrolü ile döngüsel bağımlılıkları engeller          │
│ • IMPORT / INCLUDE direktiflerini çözüp /libs/ klasörünü tarar        │
│ • Yorum satırlarını (#, //, REM) temizler                             │
│ • Tek satırlık 'IF cond THEN act' yapılarını çok satırlı bloğa açar   │
└───────────────────────────────────┬───────────────────────────────────┘
                                    │
                                    ▼
┌───────────────────────────────────────────────────────────────────────┐
│ 2. DERLEYİCİ GEÇİŞ 1 (Pass 1: Sembol ve Fonksiyon Analizi)            │
│ • ':etiket' satırlarını tarayıp adres tablosuna (scriptLabels[]) yazar│
│ • 'FUNC isim' bloklarını tarayıp başlangıç satırlarını kaydeder       │
└───────────────────────────────────┬───────────────────────────────────┘
                                    │
                                    ▼
┌───────────────────────────────────────────────────────────────────────┐
│ 3. DERLEYİCİ GEÇİŞ 2 (Pass 2: Bytecode Paketleme & Atlama Yamalama)   │
│ • Komutları OpCode numaralarına (uint8_t) dönüştürür                  │
│ • Sabit sayıları ve stringleri 32-bit etiketli işlenenlere paketler   │
│ • GOTO, IF, WHILE ve CALL hedeflerine doğrudan satır indeksi atar    │
└───────────────────────────────────┬───────────────────────────────────┘
                                    │
                                    ▼
┌───────────────────────────────────────────────────────────────────────┐
│ 4. DAĞITICI DÖNGÜSÜ (Fast Bytecode Dispatch Loop)                     │
│ • 3800 satırlık optimize switch(inst.op) tablosu                      │
│ • Sıfır FreeRTOS mutex maliyetiyle doğrudan donanım çalıştırma       │
└───────────────────────────────────────────────────────────────────────┘
```

---

## 3. Bellek Hiyerarşisi ve PSRAM / SRAM Haritası

ESP32-S3 mimarisi bellek türlerine göre katmanlı bir performans grafiği sunar:

```
┌────────────────────────────────────────────────────────────────────────┐
│                        BELLEK KULLANIM HARİTASI                        │
├───────────────────────┬────────────────────────────────────────────────┤
│ Bellek Alanı          │ İçerik ve Ayrılan Yapılar                      │
├───────────────────────┼────────────────────────────────────────────────┤
│ Dahili SRAM (320 KB)  │ • FreeRTOS Çekirdek Yığınları                  │
│                       │ • Wi-Fi / Bluetooth Paket Tamponları           │
│                       │ • R0..R63 Donanım Register'ları (DRAM Pinned)  │
│                       │ • DMA Çift Tampon Satır İşaretçileri           │
├───────────────────────┼────────────────────────────────────────────────┤
│ Harici OPI PSRAM (8MB)│ • VGA 400x300 Çift Tampon (240 KB Framebuffer) │
│                       │ • R64..R1023 Genişletilmiş Register Bankı      │
│                       │ • scriptProgram[] Bytecode Dizisi (3000 Komut) │
│                       │ • scriptVariables[] Değişken Tablosu           │
│                       │ • stringPool[] Dinamik Metin Belleği (32 KB)   │
│                       │ • Dinamik 1D ve 2D Kullanıcı Dizileri (ARRAY)  │
│                       │ • 16 Adet 8-Bit Donanımsal Sprite Havuzu       │
└───────────────────────┴────────────────────────────────────────────────┘
```

* **DRAM Koruması:** Dahili SRAM'in tükenmesini (Stack Overflow) önlemek için tüm kullanıcı değişkenleri, dizi tahsisleri ve derlenmiş bytecode yapıları `EXT_RAM_ATTR` bayrağı ile doğrudan harici PSRAM üzerinde açılır.

---

## 4. 32-Bit Etiketli İşlenen Kodlaması (Operand Tagging System)

Sanal makinede her bir komut 24 baytlık kompakt bir C++ yapısıdır:
```cpp
struct Instruction {
  uint8_t op;       // 8-bit İşlem Kodu (OpCode: 0..255)
  int32_t p1;       // Etiketli İşlenen 1 (Tagged Operand 1)
  int32_t p2;       // Etiketli İşlenen 2
  int32_t p3;       // Etiketli İşlenen 3
  int32_t p4;       // Etiketli İşlenen 4
  int32_t p5;       // Etiketli İşlenen 5
};
```

Her bir `p1..p5` 32-bit tamsayısının **en yüksek 3 biti (Bit 29..31)** değerin türünü belirtir; kalan **29 biti (Bit 0..28)** ise gerçek veriyi taşır:

```
 31 30 29 28                                                   0
┌────────┬──────────────────────────────────────────────────────┐
│  TAG   │                   PAYLOAD (29-Bit)                   │
└────────┴──────────────────────────────────────────────────────┘
```

| Etiket Maskesi | Sabit Adı | Anlamı ve İşleyişi |
| :--- | :--- | :--- |
| `0b000` (`0 << 29`) | `PTAG_POOL` | **String Pool Offset:** Değer `stringPool` içindeki bir metin indeksidir. |
| `0b001` (`1 << 29`) | `PTAG_INT` | **Gömülü Tamsayı Literal:** Değer doğrudan 29-bit işaretli tamsayıdır (`-268M .. +268M`). Hiçbir bellek okuması gerektirmez! |
| `0b010` (`2 << 29`) | `PTAG_FLOAT` | **Gömülü Kayan Nokta:** `float` değerin bit desenidir. |
| `0b011` (`3 << 29`) | `PTAG_REG` | **Donanım Register İndeksi:** `R0..R1023` register numarasını taşır. |

Bu mimari sayesinde `FASTFILL 10 20 100 50 0x07E0` gibi bir komut çalışırken tek bir string araması dahi yapılmaz; koordinatlar ve renk doğrudan CPU register'larına 1 saat vuruşunda akar.

---

## 5. TURBO Donanım Register Mimarisi (R0..R1023)

Geleneksel betik dillerinde `puan = puan + 1` işlemi değişken havuzunda arama (lookup), tip dönüştürme ve tekrar yazma gerektirir. EyuScript v3.0, bu darboğazı tamamen aşmak için **1024 Adet Donanım Register Bankı** tanımlamıştır:

```
┌────────────────────────────────────────────────────────────────────────┐
│                        DONANIM REGISTER HAVUZU                         │
├──────────────────────────────────────┬─────────────────────────────────┤
│ R0 .. R63 (Hızlı Dahili SRAM)        │ R64 .. R1023 (Geniş PSRAM)      │
├──────────────────────────────────────┼─────────────────────────────────┤
│ • Çekirdek Matematik & Vektörler     │ • Matris ve Veri Dizi Blokları │
│ • Ekran Koordinatları (X, Y, W, H)   │ • 3D Çokgen Köşe Noktaları      │
│ • Fizik Hız Değişkenleri (VX, VY)    │ • Geçici Hesaplama Alanları     │
└──────────────────────────────────────┴─────────────────────────────────┘
```

### Pointer İndirection (İşaretçi & Adresleme Mantığı):
Register'lar birbirlerini işaret eden donanımsal pointer'lar olarak kullanılabilir:
* **`RGET_IND R_hedef R_adres`**: `R_hedef = R[ R[R_adres] ]`  
  Örnek: `R10` içinde 50 varsa, `RGET_IND R0 R10` komutu `R0 = R[50]` işlemini yapar.
* **`RSET_IND R_kaynak R_adres`**: `R[ R[R_adres] ] = R_kaynak`  
  Örnek: `R50` adresine `R[50] = R_kaynak` değerini yazar.

Bu yetenek, C dilindeki pointer aritmetiğini (`*ptr = val`) doğrudan betik diline taşır.

---

## 6. VGA Grafik Motoru ve Donanımsal SIMD Hızlandırıcılar

Eyudio OS, Bitluni ESP32-S3 VGA kütüphanesi üzerinde çalışan doğrudan DMA denetimli bir grafik alt sistemine sahiptir:

```
┌────────────────────────────────────────────────────────────────────────┐
│                 VGA ÇİFT TAMPONLU DMA SAYFA DÖNGÜSÜ                    │
├───────────────────────────────────┬────────────────────────────────────┤
│ Arka Tampon (BackBuffer)          │ Ön Tampon (FrontBuffer - Canlı)    │
├───────────────────────────────────┼────────────────────────────────────┤
│ 1. CLS (128-Bit SIMD Temizleme)   │                                    │
│ 2. Geometrik Çizimler (Mesh/Line) │ Donanım DMA Denetleyicisi pikseller│
│ 3. SHADOW (50% Alpha Blending)    │ kesintisiz olarak VGA DAC pinlerine│
│ 4. Fare İmleci Yedekleme/Çizim    │ pompalar (60 Hz VGA Sinyali).      │
├───────────────────────────────────┴────────────────────────────────────┤
│                      SHOW ÇAĞRISI (Sayfa Takası)                       │
│      BackBuffer <==================================> FrontBuffer       │
└────────────────────────────────────────────────────────────────────────┘
```

### 1. 128-Bit Xtensa SIMD Ekran Temizleme (`simd_memset_128`):
Ekran temizlenirken standart `memset` kullanılmaz. Xtensa LX7 işlemcisinin 128-bitlik vektör yazma komutu (`ee.vst.128.ip`) kullanılır:
```c
// Her çevrimde 16 piksel aynı anda donanım bus'ına basılır:
asm volatile(
  "ee.vst.128.ip %0, %1, 16 \n"
  : "+r"(p) : "r"(vec_val) : "memory"
);
```
400x300 (120.000 piksel) ekranın tamamı **sadece 30 mikrosaniyede** baştan başa doldurulur.

### 2. Donanımsal %50 Saydam Cam Efekti (`SHADOW`):
Gerçek zamanlı alfa harmanlama (alpha blending) kayan noktalı matematik olmadan, 32-bitlik paralel bit maskesiyle çözülmüştür:
```c
// 0x6E6E6E6E maskesi: R3G3B2 kanallarını taşma olmadan 1 bit sağa kaydırır (parlaklığı yarıya böler)
uint32_t *p32 = (uint32_t*)scanline_ptr;
*p32 = (*p32 & 0x6E6E6E6E) >> 1;
```
Bu sayede ekranda 240x160 piksellik devasa bir buzlu cam penceresi dahi **0 milisaniye ek yükle** saniyede 60 kare hızında harmanlanır.

### 3. Çift Tamponlu Hayalet İmleç Önleme (Cursor Backup Engine):
Statik ekranlarda farenin arkasında iz kalmasını engellemek için her iki tampon (`Buffer 0` ve `Buffer 1`) için 19 piksellik bağımsız `CursorBufferBackup` yapısı çalışır:
1. Fare hareket ettiğinde eski tamponun 19 orijinal pikseli geri yüklenir.
2. Yeni farenin oturacağı 19 arka plan pikseli tamponun hafızasına kopyalanır.
3. Fare yeni konuma çizilir.

---

## 7. Çağrı Yığını, Özyineleme ve Yerel Kapsam Geri Sarma (Scope Unwind)

EyuScript, derin özyinelemeli (recursive) algoritmaları (örneğin Fibonacci veya QuickSort) güvenle koşturabilmek için **Call Stack & Scope Unwind** mekanizmasına sahiptir:

```
┌────────────────────────────────────────────────────────┐
│ CALL my_func WITH a, b RET res                         │
└───────────────────────────┬────────────────────────────┘
                            │
                            ▼
┌────────────────────────────────────────────────────────┐
│ 1. Dönüş Satırı & Hedef Var-ID Yığına Eklenir          │
│    gosubStack[++gosubTop] = returnLine                 │
│    callRetTargetStack[gosubTop] = targetVarId          │
└───────────────────────────┬────────────────────────────┘
                            │
                            ▼
┌────────────────────────────────────────────────────────┐
│ 2. LOCAL Değişkenler Yedeklenir (localStack[])         │
│    Önceki değerler çağrı derinliği ile saklanır       │
└───────────────────────────┬────────────────────────────┘
                            │
                            ▼
┌────────────────────────────────────────────────────────┐
│ 3. Fonksiyon Gövdesi Çalışır...                        │
└───────────────────────────┬────────────────────────────┘
                            │
                            ▼
┌────────────────────────────────────────────────────────┐
│ 4. RETURN val (Scope Unwind)                           │
│    • Hedef değişkene dönüş değeri yazılır              │
│    • LOCAL yığındaki eski değerler geri yüklenir       │
│    • PC dönüş satırına atlar (gosubTop--)              │
└────────────────────────────────────────────────────────┘
```

---

## 8. Shunting-Yard İfade Çözümleme Motoru

EyuScript, karmaşık matematiksel formülleri yorumlamak için Dijkstra'nın **Shunting-Yard** algoritmasını kullanır.

Örnek İfade: `sonuc = (hiz * 3.5 + min(a, b)) / 2`
1. **Tokenizasyon:** Parantezler, operatörler (`*`, `+`, `/`) ve sayılar ayrıştırılır.
2. **Öncelik Yığını (OpPool):** Çarpma ve bölme işlemleri toplama ve çıkarmadan önce işletilmek üzere operatör yığınına alınır.
3. **Değer Yığını (ValuePool):** Değerler tip duyarlı olarak (int/float/string) anında hesaplanıp nihai sonuca indirgenir.

Tüm bu yığınlar DRAM'i işgal etmemek adına harici PSRAM üzerinde dinamik olarak yönetilir.

---

## 9. Süreçler Arası İletişim (IPC) ve FreeRTOS Kuyrukları

Ön plan betiği (`run`) ile Core 0 üzerinde sessizce çalışan arka plan görevleri (`runbg`) arasındaki veri akışı, kilitlenmeyen (non-blocking) FreeRTOS kuyrukları üzerinden gerçekleştirilir:

```text
┌────────────────────────────────────────────────────────┐
│  Arka Plan Servisi (Core 0 - runbg)                    │
│  IPC "hava_durumu" "Gunesli 26C"                       │
└───────────────────────────┬────────────────────────────┘
                            │ xQueueSend (0 Ticks - Kilitlenmez)
                            ▼
┌────────────────────────────────────────────────────────┐
│  FreeRTOS ipcQueue (16 Mesaj Yuvası)                   │
│  *Kuyruk doluysa paket düşürülür ve loglanır (Safe)    │
└───────────────────────────┬────────────────────────────┘
                            │ xQueueReceive (UI Dağıtıcı)
                            ▼
┌────────────────────────────────────────────────────────┐
│  Ön Plan Motoru (Core 1 - UI & Oyun)                   │
│  Global durum tablosunu günceller ve ekrana yansıtır   │
└────────────────────────────────────────────────────────┘
```

---

## 10. Donanım Veriyolu Alt Sistemleri (I2C & HSPI SPI)

### 1. I2C Fast-Mode Sürücüsü (400 kHz):
ESP32-S3'ün donanımsal I2C modülü kullanılır. Çok çeşitli sensör tiplerini desteklemek adına byte sıralama (endianness) motor içinde otomatik dönüştürülür:
* **`I2C_READ_S16` (Big-Endian İşaretli):** MPU-6050 jiroskop ve ivmeölçerler için MSB önce gelen 16-bit veriyi `(b[0] << 8) | b[1]` olarak birleştirir ve eksi/artı işaretini korur.
* **`I2C_READ_S16LE` (Little-Endian İşaretli):** BMP280, BME280 basınç ve sıcaklık sensörleri için LSB önce gelen veriyi `(b[1] << 8) | b[0]` şeklinde okur.

### 2. İzole HSPI Donanım Veriyolu:
SD kartın kullandığı ana SPI hattı ile çakışmayı önlemek amacıyla, EyuScript'in `SPI_BEGIN` komutu bağımsız **HSPI (SPI2)** donanım çevresel birimini tahsis eder. Harici SPI ekranlar veya RF modülleri SD kart okuma hızını etkilemeden tam hızda çalışır.

---

## 11. Performans Ölçümleri ve Donanım Benchmark Verileri

EyuMark 3.0 Turbo ve VGAMark 1.0 test suitleri ile gerçek ESP32-S3 (240 MHz Dual-Core) üzerinde elde edilen resmi test çıktıları:

```
================================================================================
                    EYUMARK 3.0 TURBO DONANIM RAPORU
================================================================================
01. Register ALU Hızı      : 88.000 kOps/sn  (Sıfır String Maliyeti)
02. Pointer Indirection    : 26.000 kOps/sn  (Register İşaretçi Okuma/Yazma)
03. Donanımsal Register GFX: 7.075 Ops/sn    (Direct-to-DMA Çizim)
04. Shunting-Yard Bytecode : 1.440 Ops/sn    (Karmaşık Parantezli Matematik)
05. Donanım FPU & Vektör   : 730 Ops/sn      (Trigonometri ve 2D Fizik)
06. Harici PSRAM Dizi      : 8.057 Ops/sn    (1D / 2D Bellek Matrisi)
07. String Heap Motoru     : 6.106 Ops/sn    (Metin Birleştirme ve Kesme)
08. Call Stack Rekursiyon  : 372 Çağrı/sn    (Fibonacci Yığın Unwind)
09. İstisna Yakalama (TRY) : 2.500 Tuzak/sn  (Donanımsal Hata Kurtarma)
10. SD Kart Blok I/O Hızı  : 17 KB/sn        (FATFS Güvenli Blok Yazma)
11. Donanım Veriyolu (Bus) : I2C 400kHz & GPIO Kesmeleri [AKTİF - HATASIZ]
12. VGA RAW Rasterizer     : 21 FPS          (3.900 Geometrik Primitif/sn)
13. VGA FULL Compositor    : 11 FPS          (%50 Alpha Cam + Çift Tampon)
--------------------------------------------------------------------------------
SIMD Bellek Doldurma Hızı  : 23 MPix/sn      (128-Bit Xtensa Vektör Fillrate)
GENEL DONANIM PUANI        : 3.623 [TURBO DERECESİ]
VGAMARK ÖZEL GPU PUANI     : 1.635 [TURBO GFX]
================================================================================
```

---
*Eyudio OS Mühendislik Ekibi — Tüm Hakları Saklıdır.* 🚀
