# 📘 EyudiOS ESP32-S3 Edition — Donanım ve Pin Bağlantı Rehberi (En Basitten En Kapsamlıya)

[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](hardware_wiring.md)
[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](../hardware_wiring.md)
[![EyudiOS v2.5](https://img.shields.io/badge/EyudiOS-v2.5-brightgreen.svg)](changelogs/EyudiOS/v2.5.md)

> **Bu kitapçık nasıl okunmalı?**  
> EyudiOS'u çalıştırmak için ilk günden tüm kabloları, dirençleri ve modülleri tek seferde bağlamanıza **gerek yoktur**. Bu rehber, sıfırdan başlayan bir geliştiricinin **sadece 1 adet MicroSD kart modülü ve USB kablo** ile sistemi 5 dakikada ayağa kaldırmasını (EyuMirror ile monitörsüz/klavyesiz test), ardından adım adım **3-Bit VGA**, **8-Bit 256 Renk VGA**, **USB OTG Klavye/Fare**, **I2S Ses**, **Arduino Coprocessor** ve **İleri Depolama** seviyelerine yükselmesini sağlayacak şekilde **6 kademeli** olarak hazırlanmıştır.

---

## 🧭 Kurulum Seviyeleri Yol Haritası

```mermaid
flowchart LR
    L1["Seviye 1: Minimal Test<br/>Sadece MicroSD + PC EyuMirror<br/>(6 kablo, 0 direnç)"]
    L2["Seviye 2: 3-Bit VGA<br/>8 Renk Monitör Çıkışı<br/>(+5 pin, 3 direnç)"]
    L3["Seviye 3: 8-Bit VGA DAC<br/>256 Renk R3G3B2<br/>(+5 pin, 8 direnç)"]
    L4["Seviye 4: Bağımsız Giriş<br/>Native USB OTG / BLE / Leonardo"]
    L5["Seviye 5: Ses Sistemi<br/>Buzzer veya I2S DAC (MAX98357A)"]
    L6["Seviye 6: Tam Sistem<br/>SDMMC 4-Bit, CH375B, EyuScript I2C"]

    L1 --> L2 --> L3 --> L4 --> L5 --> L6
```

| Seviye | Zorluk | Ne Kazanırsınız? | Eklenen Parçalar |
| :--- | :---: | :--- | :--- |
| **Seviye 1** | ⭐ Çok Kolay | Monitörsüz ve klavyesiz tam EyudiOS testi (PC ekranında canlı görüntü + PC klavye/faresi) | 1× MicroSD Modülü, 6 jumper kablo |
| **Seviye 2** | ⭐⭐ Kolay | Gerçek VGA monitörde 8 renkli net masaüstü | 1× VGA Konnektör, 3× `270 Ω` / `330 Ω` direnç |
| **Seviye 3** | ⭐⭐⭐ Orta | 256 renkli (R3G3B2) tam masaüstü, Web Browser, DOOM, Game Boy ve duvar kağıtları | +5 direnç (toplam 8 dirençlik DAC) |
| **Seviye 4** | ⭐⭐–⭐⭐⭐⭐ | PC'den tamamen bağımsız bilgisayar (Klavye, Fare, Gamepad) | USB-C OTG adaptör (veya BLE / Arduino Leonardo) |
| **Seviye 5** | ⭐⭐ Kolay | MP3 müzik, Web Radyo, DOOM ve Game Boy ses efektleri | Pasif Buzzer veya MAX98357A / PCM5102 I2S DAC |
| **Seviye 6** | ⭐⭐⭐⭐ İleri | Yüksek hızlı SDMMC 4-Bit, USB Flash Bellek (CH375B), EyuScript sensör/I2C köprüsü | CH375B modülü, I2C sensörler, `/settings.json` |

---

## 🛠️ Başlamadan Önce: Temel Kart Gereksinimleri ve Altın Kurallar

### Önerilen Geliştirme Kartı
- **MCU:** `ESP32-S3` Çift Çekirdek Xtensa LX7 @ 240 MHz
- **Kart Örneği:** **YD-ESP32-S3** veya **ESP32-S3-DevKitC-1** (`N16R8` — 16 MB Flash + 8 MB **OPI PSRAM**, veya `N8R8`)
- **Çift USB-C Avantajı:** YD-ESP32-S3 üzerindeki **`UART` (COM)** portu firmware yükleme, seri log ve **EyuMirror** için; **`USB` (OTG)** portu ise **Seviye 4'te** doğrudan klavye/fare takmak için kullanılır.

> [!CAUTION]
> **ASLA KULLANILMAMASI GEREKEN PİNLER (OPI PSRAM & FLASH):**
> - **GPIO 26 – 32:** Dahili SPI Flash hattıdır. Dokunulursa kart açılmaz.
> - **GPIO 33 – 37:** `N8R8` / `N16R8` kartlarda **Octal-SPI (OPI) PSRAM** için ayrılmıştır. Bu pinlere kablo bağlarsanız PSRAM çöker ve sistem `Guru Meditation` hatası verir.
> - **GPIO 45 & GPIO 46:** Strapping (açılış modu) pinleridir. Açılış anında harici devre tarafından `HIGH` (3.3V) seviyesine çekilmemelidir.
> - **3.3V Mantık Seviyesi:** ESP32-S3 pinleri **5V toleranslı DEĞİLDİR**. Harici 5V cihazların (ör. Arduino Leonardo TX) sinyalleri mutlaka gerilim bölücü veya seviye dönüştürücü ile 3.3V'a indirilmelidir.

---

# 📗 Bölüm 1 (Seviye 1): Minimal Test Kurulumu — Sadece MicroSD Kart + EyuMirror

EyudiOS'u ilk kez test ederken VGA kablosu lehimlemenize, direnç dizmenize veya harici klavye bağlamanıza gerek yoktur. **EyuMirror** sayesinde ESP32-S3'ün görüntü tamponu USB seri port üzerinden (`2.000.000 baud`, ~30 FPS) veya Wi-Fi TCP (`Port 8092`) üzerinden doğrudan bilgisayarınıza aktarılır; bilgisayarınızın klavyesi ve faresi EyudiOS'u kontrol eder.

## 1.1 Gerekli Malzemeler
- 1× **ESP32-S3** kartı (`N16R8` veya `N8R8` OPI PSRAM)
- 1× **MicroSD Kart Modülü** (FAT32 biçimlendirilmiş MicroSD kart ile)
- 6× Dişi-Dişi (veya breadboard için Erkek-Dişi) jumper kablo
- 1× Veri destekli USB-C kablo (PC ↔ ESP32-S3 `UART` portu)

## 1.2 MicroSD Kart Bağlantı Tablosu (SPI & SDMMC 1-Bit Ortak Pinler)

EyudiOS'un depolama sürücüsü (`src/EyuFS.cpp` & `src/main.cpp`), **aynı 4 veri pinini** hem **SDMMC 1-Bit** hem de **SPI** modunda kullanacak şekilde tasarlanmıştır. Sistem açılışta önce `SDMMC 1-Bit` (20 MHz) modunu dener; modül desteklemiyorsa otomatik olarak `SPI` (40→16 MHz) moduna geçer.

| MicroSD Modül Pini (SPI Etiketi) | SDMMC 1-Bit İşlevi | ESP32-S3 GPIO | Açıklama |
| :--- | :--- | :---: | :--- |
| **CS** | `DAT3` (D3) | **GPIO 10** | Kart Seçim / SDMMC D3 |
| **MOSI** (DI) | `CMD` | **GPIO 11** | Veri Girişi / SDMMC Komut |
| **SCK** (CLK) | `CLK` | **GPIO 12** | Saat Sinyali |
| **MISO** (DO) | `DAT0` (D0) | **GPIO 13** | Veri Çıkışı / SDMMC Veri 0 |
| **VCC** | Güç | **3.3V** *(veya 5V\*)* | Aşağıdaki modül uyarısına bakın! |
| **GND** | Toprak | **GND** | Ortak Toprak |

```text
  ESP32-S3                         MicroSD Modülü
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
> **MicroSD Modül Tipine Dikkat (`VCC` ve `SDMMC`):**
> - **Pasif (regülatörsüz) 3.3V MicroSD kırılım kartı:** Mutlaka **`3.3V`** pinine bağlayın. `5V` verirseniz SD kart yanar! Bu tip kartlar hem **SDMMC 1-Bit** hem **SPI** modunda kusursuz çalışır.
> - **Üzerinde `AMS1117 3.3V` regülatör ve `74LVC125A` seviye dönüştürücü bulunan 5V SPI modülü:** **`5V` (VBUS/VIN)** pinine bağlayın (`3.3V` verirseniz voltaj düşüşünden dolayı kart okunmaz). Bu modüllerdeki tek yönlü seviye dönüştürücü `CMD` hattında çift yönlü SDMMC iletişimini engelleyebilir; EyudiOS bunu algılayıp otomatik **SPI** moduna düşer (daha hızlı açılış için `/settings.json` içinde `"sd_mode": "spi"` yapabilirsiniz).

## 1.3 Monitörsüz İlk Test Adımları — Yöntem A: USB Kablo ile (EyuMirror UART)

1. **Firmware Yükleyin:** ESP32-S3'ün **`UART`** portunu PC'ye bağlayın ve PlatformIO ile `Upload` yapın (veya [EyudiOS Flasher](https://github.com/6eyp6/EyudiOS-Flasher) kullanın).
2. **MicroSD Karta Hazır `/settings.json` Koyun:** MicroSD kartı PC'ye takıp `FAT32` biçimlendirin ve kök dizine (`/settings.json`) şu dosyayı kaydedin:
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
3. **Kartı Başlatın:** MicroSD kartı modüle takın, ESP32-S3'ü `RST` tuşuyla yeniden başlatın. Kart üzerindeki NeoPixel LED (**GPIO 48**) önce **Kırmızı**, SD kart okununca **Yeşil**, masaüstü açılırken **Sarı** yanacaktır.
4. **PC'de EyuMirror'ı Çalıştırın:** Proje kök klasöründeki `eyu_mirror_app.bat` dosyasına çift tıklayın (eksikse `PyQt5` ve `pyserial` kütüphanelerini otomatik kurar; manuel çalıştırma için `python eyu_mirror.py`).
5. **Bağlanın:** Üstteki bağlantı türünden **`🔌 USB Seri Port`** seçin, ESP32-S3'ün `COM` portunu seçip **`🚀 Bağlan`** butonuna basın (`2.000.000 baud`).
6. **Tebrikler!** Artık tek bir direnç veya monitör bağlamadan EyudiOS masaüstünü PC ekranınızda canlı görebilir, PC fareniz ve klavyenizle EsDOS, File Manager, Web Browser ve EyuScript'i test edebilirsiniz!

## 1.4 Monitörsüz ve Kablosuz Test — Yöntem B: Wi-Fi + EyuMirror TCP (`Port 8092`)

ESP32-S3'ü bilgisayarınıza USB ile bağlamak zorunda kalmadan (sadece bir telefon adaptörü veya powerbank ile besleyerek!) yerel Wi-Fi ağınız üzerinden yüksek hızda ve düşük gecikmeyle kontrol edebilirsiniz.

### Adım 1 — MicroSD Karta Wi-Fi & TCP Ayarlı `/settings.json` Yazın
Monitörünüz hiç yoksa, MicroSD karttaki `/settings.json` dosyasına Wi-Fi bilgilerinizi ve `auto_start_tcp: true` ayarını ekleyin:

```json
{
  "wifi": {
    "ssid": "Ev_WiFi_2.4GHz",
    "password": "WiFi_Sifreniz",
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
> **ESP32-S3'ün IP Adresini Nasıl Öğrenirsiniz?**
> - `auto_start_uart: false` bıraktığınızda USB Seri Port standart `115200 baud` log modunda kalır. PlatformIO Serial Monitor'ü (`115200`) açtığınızda açılışta doğrudan `WiFi Baglandi! (192.168.x.x)` ve `EyuMirror TCP sunucusu baslatildi (Port 8092)` satırlarını görürsünüz.
> - Alternatif olarak modem/router arayüzünüzdeki bağlı cihazlar (DHCP) listesinden `esp32s3` cihazının IP adresine bakabilirsiniz.
> - **Önemli:** ESP32-S3 yalnızca **2.4 GHz Wi-Fi** ağlarına bağlanır (5 GHz ağları desteklemez).

### Adım 2 — (Alternatif) EyudiOS İçinden EsDOS ile Wi-Fi & TCP Açma
Sisteme USB Seri (`Yöntem A`) veya VGA üzerinden zaten erişebiliyorsanız, EsDOS terminalinden tek seferde kurulum yapabilirsiniz:

```text
wifi Ev_WiFi_2.4GHz WiFi_Sifreniz    # Wi-Fi ağına bağlanır ve kaydeder (veya 'wifi scan' ile seçin)
wifi status                          # Atanan IP adresini gösterir (örn. 192.168.1.50)
mirror tcp on                        # TCP sunucusunu anında başlatır (Port 8092)
mirror auto tcp on                   # Her açılışta Wi-Fi TCP'nin otomatik başlamasını kaydeder
mirror status                        # IP, Port ve aktif durumu doğrular
```
*(Masaüstündeki **EyuMirror** penceresinden de tek tıkla Wi-Fi TCP servisini açıp kapatabilir ve IP adresini görebilirsiniz.)*

### Adım 3 — PC'de EyuMirror ile TCP Bağlantısı Kurma
1. Bilgisayarınızın ESP32-S3 ile **aynı Wi-Fi/yerel ağda** olduğundan emin olun.
2. `eyu_mirror_app.bat` (veya `python eyu_mirror.py`) uygulamasını açın.
3. Bağlantı türü açılır menüsünden **`🌐 Wi-Fi (TCP)`** seçeneğini seçin.
4. **IP** kutusuna ESP32-S3'ün IP adresini (örn. `192.168.1.50`), **Port** kutusuna **`8092`** yazın.
5. **`🚀 Bağlan`** butonuna tıklayın — EyudiOS ekranı `TCP_NODELAY` ile canlı olarak açılır ve PC klavye/fareniz kablosuz olarak EyudiOS'u yönetir!

---

# 📘 Bölüm 2 (Seviye 2): 3-Bit VGA Monitör Bağlantısı (8 Renk — En Kolay Monitör)

Gerçek bir VGA monitörde görüntü almanın en hızlı yolu **3-Bit VGA** modudur. Her renk kanalı için sadece **1 GPIO** ve **1 direnç** gerekir.

## 2.1 Gerekli Ek Malzemeler
- 1× **VGA DB15 Dişi Konnektör** (veya uçları açılmış VGA kablosu)
- 3× **`270 Ω` veya `330 Ω`** direnç (¼ W, %1 veya %5 tolerans; `470 Ω` de çalışır ancak biraz daha koyu olur)
- *(İsteğe bağlı)* 2× `68 Ω – 100 Ω` koruma direnci (`H-Sync` ve `V-Sync` için)

## 2.2 VGA DB15 Konnektör Pin Şeması (Dişi Konnektör Önden Görünüm)

```text
   _____________________________________________
  \   (5)   (4)   (3)   (2)   (1)               /   Üst Sıra : 1=RED, 2=GREEN, 3=BLUE, 5=GND
   \     (10)  (9)   (8)   (7)   (6)           /    Orta Sıra: 6=R-GND, 7=G-GND, 8=B-GND, 10=SYNC-GND
    \ (15)  (14)  (13)  (12)  (11)            /     Alt Sıra : 13=H-SYNC, 14=V-SYNC
     \_______________________________________/
```

> [!TIP]
> **Ortak Toprak (GND) Kuralı:** VGA Pin **5, 6, 7, 8 ve 10** numaralı pinlerin tamamını birbirine birleştirip ESP32-S3'ün **GND** pinine bağlayın. Sadece tek bir GND bağlamak görüntüde dalgalanma veya gölgelenmeye yol açabilir.

## 2.3 Neden Direnç Gerekiyor? (Kısa Elektronik Matematiği)
Standart VGA monitörlerin Kırmızı (R), Yeşil (G) ve Mavi (B) girişlerinde toprağa bağlı dahili **`75 Ω`** sonlandırma direnci bulunur ve maksimum analog gerilim **`0.7 V`** olmalıdır. ESP32-S3 pinleri **`3.3 V`** verir:

$$R = 75 \times \frac{3.3 - 0.7}{0.7} \approx 278.6\ \Omega$$

- **`270 Ω`** direnç → `~0.72 V` (tam parlaklık, en canlı görüntü)
- **`330 Ω`** direnç → `~0.61 V` (çok güvenli, kolay bulunur, net görüntü)

## 2.4 3-Bit VGA Bağlantı Tablosu

| VGA DB15 Pin | Sinyal | Seri Direnç | ESP32-S3 GPIO |
| :---: | :--- | :---: | :---: |
| **Pin 1** | Red (Kırmızı) | `270 Ω` (veya `330 Ω`) | **GPIO 4** |
| **Pin 2** | Green (Yeşil) | `270 Ω` (veya `330 Ω`) | **GPIO 5** |
| **Pin 3** | Blue (Mavi) | `270 Ω` (veya `330 Ω`) | **GPIO 6** |
| **Pin 13** | H-Sync (Yatay Senkron) | Doğrudan *(veya `68 Ω`)* | **GPIO 7** |
| **Pin 14** | V-Sync (Dikey Senkron) | Doğrudan *(veya `68 Ω`)* | **GPIO 15** |
| **Pin 5, 6, 7, 8, 10** | GND (Toprak) | Doğrudan | **GND** |

```text
  ESP32-S3                              VGA DB15 (Dişi)
 ┌──────────┐                          ┌───────────────┐
 │  GPIO 4  ├───[ 270Ω / 330Ω ]───────►│ Pin 1  (RED)  │
 │  GPIO 5  ├───[ 270Ω / 330Ω ]───────►│ Pin 2  (GRN)  │
 │  GPIO 6  ├───[ 270Ω / 330Ω ]───────►│ Pin 3  (BLU)  │
 │  GPIO 7  ├─────────────────────────►│ Pin 13 (HSYNC)│
 │  GPIO 15 ├─────────────────────────►│ Pin 14 (VSYNC)│
 │  GND     ├─────────────────────────►│ Pin 5,6,7,8,10│
 └──────────┘                          └───────────────┘
```

## 2.5 Yazılımda 3-Bit Modunu Etkinleştirme
EsDOS terminaline şu komutları yazın (veya `/settings.json` içinde `"vga": { "bit_mode": 3 }` ayarlayın):
```text
vgamode 3
reboot
```
> EyudiOS **File Manager v2** ve arayüz bileşenleri, `vgaBitMode == 3` olduğunda renk paletini otomatik olarak yüksek kontrastlı 3-bit uyumlu renklere dönüştürür.

---

# 📙 Bölüm 3 (Seviye 3): 8-Bit VGA DAC Bağlantısı (256 Renk R3G3B2 — Önerilen Standart)

EyudiOS'un varsayılan ve gerçek gücünü gösteren ekran modu **8-Bit R3G3B2 (256 Renk)** modudur. Bu modda Kırmızı için **3 bit (8 ton)**, Yeşil için **3 bit (8 ton)**, Mavi için **2 bit (4 ton)** kullanılır (`8 × 8 × 4 = 256` renk). Donanımsal `%50` saydam pencere gölgeleri, duvar kağıtları, DOOM ve Game Boy bu modda gerçek renkleriyle görünür.

## 3.1 Ağırlıklı Direnç DAC (Binary-Weighted Resistor Ladder) Mantığı
Her renk kanalında en anlamlı bit (**MSB**) en küçük dirence, en az anlamlı bit (**LSB**) ise en büyük dirence bağlanır; ardından tüm bitlerin direnç çıkışları tek bir düğümde birleşerek ilgili VGA pinine gider:

- **Kırmızı ve Yeşil (3 Bit — `R`, `2R`, `4R`):**
  - `470 Ω` (MSB) || `1 kΩ` (Mid) || `2 kΩ` (LSB) → Paralel eşdeğer direnç **$R_{\text{eq}} \approx 275.6\ \Omega$** → Tüm bitler `1` iken monitör girişinde **$0.706\ \text{V}$** (tam VGA standardı!).
  - *(Not: `2 kΩ` bulamazsanız **`2.2 kΩ`** kullanabilirsiniz; `R_eq ≈ 279 Ω` olur ve yine mükemmel `0.70 V` verir.)*
- **Mavi (2 Bit — `R`, `2R`):**
  - `470 Ω` (MSB) || `1 kΩ` (LSB) → `R_eq ≈ 320 Ω` (`~0.63 V`, tek tip direnç setiyle çok pratik!)
  - *(Alternatif maksimum parlaklık: `390 Ω` (MSB) || `820 Ω` (LSB) → `R_eq ≈ 264 Ω`, `~0.73 V`.)*

## 3.2 Gerekli Malzemeler (Sadece 3 Farklı Direnç Değeri!)
- **3× `470 Ω`** direnç (R2, G2, B1 — MSB hatları)
- **3× `1 kΩ`** direnç (R1, G1, B0 — orta/düşük hatlar)
- **2× `2 kΩ`** *(veya **`2.2 kΩ`**)* direnç (R0, G0 — LSB hatları)
- 1× VGA DB15 Dişi Konnektör

## 3.3 8-Bit VGA Tam Pin ve Direnç Tablosu (`Globals.cpp` & `DisplayManager.cpp`)

> [!IMPORTANT]
> **LSB / MSB Sıralamasına Çok Dikkat Edin!**  
> EyudiOS yazılımında (`src/Globals.cpp`) `vgaRedPins = {4, 38, 39}`, `vgaGreenPins = {5, 40, 41}`, `vgaBluePins = {6, 42}` olarak tanımlıdır ve `DisplayManager.cpp` içinde **`[0]` en düşük bit (LSB)**, **son eleman en yüksek bit (MSB)** olacak şekilde Bitluni `PinConfig`'e bağlanır. Dirençleri ters bağlarsanız renk geçişleri bozuk (şeritli/ters) görünür!

| Kanal | Bit Ağırlığı | Yazılım Dizisi | ESP32-S3 GPIO | Seri Direnç | VGA DB15 Pin |
| :--- | :--- | :--- | :---: | :---: | :---: |
| **Kırmızı (R)** | Bit 0 (**LSB** — En Az) | `vgaRedPins[0]` | **GPIO 4** | **`2 kΩ`** *(veya `2.2 kΩ`)* | **Pin 1** (birleşik) |
| **Kırmızı (R)** | Bit 1 (**Mid** — Orta) | `vgaRedPins[1]` | **GPIO 38** | **`1 kΩ`** | **Pin 1** (birleşik) |
| **Kırmızı (R)** | Bit 2 (**MSB** — En Çok) | `vgaRedPins[2]` | **GPIO 39** | **`470 Ω`** | **Pin 1** (birleşik) |
| **Yeşil (G)** | Bit 0 (**LSB** — En Az) | `vgaGreenPins[0]` | **GPIO 5** | **`2 kΩ`** *(veya `2.2 kΩ`)* | **Pin 2** (birleşik) |
| **Yeşil (G)** | Bit 1 (**Mid** — Orta) | `vgaGreenPins[1]` | **GPIO 40** | **`1 kΩ`** | **Pin 2** (birleşik) |
| **Yeşil (G)** | Bit 2 (**MSB** — En Çok) | `vgaGreenPins[2]` | **GPIO 41** | **`470 Ω`** | **Pin 2** (birleşik) |
| **Mavi (B)** | Bit 0 (**LSB** — En Az) | `vgaBluePins[0]` | **GPIO 6** | **`1 kΩ`** *(veya `820 Ω`)* | **Pin 3** (birleşik) |
| **Mavi (B)** | Bit 1 (**MSB** — En Çok) | `vgaBluePins[1]` | **GPIO 42** | **`470 Ω`** *(veya `390 Ω`)* | **Pin 3** (birleşik) |
| **Senkron** | H-Sync | `vgaHSyncPin` | **GPIO 7** | Doğrudan *(veya `68 Ω`)* | **Pin 13** |
| **Senkron** | V-Sync | `vgaVSyncPin` | **GPIO 15** | Doğrudan *(veya `68 Ω`)* | **Pin 14** |
| **Toprak** | GND | — | **GND** | Doğrudan | **Pin 5, 6, 7, 8, 10** |

## 3.4 8-Bit VGA DAC Devre Şeması

```text
  ESP32-S3                                         VGA DB15 (Dişi)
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
 │  GND     ├─────────────────────────► Pin 5, 6, 7, 8, 10 (GND)
 └──────────┘
```

## 3.5 Yazılım Ayarı ve Desteklenen Çözünürlükler
8-Bit modu varsayılan olarak aktiftir (`vgamode 8` + `reboot`). Masaüstündeki **Display** uygulamasından veya `/settings.json` (`resolution_index`) üzerinden şu 5 çözünürlük arasında geçiş yapabilirsiniz:

| `resolution_index` | Çözünürlük & Yenileme | Kullanım Önerisi |
| :---: | :--- | :--- |
| `0` | `320 × 200 @ 70 Hz` | Retro oyunlar & yüksek FPS |
| `1` | `320 × 240 @ 60 Hz` | Kompakt ekranlar |
| `2` | **`400 × 300 @ 60 Hz`** | **Varsayılan & En Dengeli (Önerilen)** |
| `3` | `640 × 400 @ 70 Hz` | Geniş terminal / kod editörü |
| `4` | `640 × 480 @ 60 Hz` | Maksimum alan (Web Browser & File Manager) |

> [!TIP]
> **Görüntü Kalitesi İpucu:** Breadboard üzerinde çok uzun jumper kablolar (`>15 cm`) 25 MHz piksel saatinde gölgelenme (ghosting) yapabilir. Dirençleri doğrudan VGA konnektörün arkasına kısa bacakla lehimlemeniz görüntüyü kristal netliğine kavuşturur.

---

# 📕 Bölüm 4 (Seviye 4): Bağımsız Giriş Cihazları — Klavye, Fare ve Oyun Kolu

Monitörü bağladığınıza göre artık PC'den tamamen kurtulabilirsiniz. EyudiOS üç farklı donanımsal giriş katmanını **aynı anda** destekler.

## 4.1 Seçenek A (Önerilen — En Kolay): Dahili USB OTG Host (`EspUsbHost`)

ESP32-S3'ün dahili USB OTG donanımı (**GPIO 19** ve **GPIO 20**) sayesinde ek bir Arduino veya çip gerekmeden doğrudan USB Klavye, USB Fare, USB Gamepad ve pasif USB Hub (klavye + fare aynı anda!) takabilirsiniz.

### YD-ESP32-S3 / DevKitC-1 Çift USB-C Kartlarda Bağlantı
1. Kartın **`UART`** yazan USB-C portuna **5V güç adaptörü** (en az `5V 2A` önerilir) veya PC bağlantısı takın.
2. Kartın **`USB`** (OTG) yazan diğer USB-C portuna bir **USB-C → USB-A OTG adaptörü** takın.
3. OTG adaptörüne klavyenizi, farenizi veya her ikisini birden takmak için küçük bir **USB 2.0 Hub** bağlayın.

> [!WARNING]
> **USB Portuna 5V Güç Verme (`VBUS` / `OTG` Lehim Köprüsü):**  
> Bazı YD-ESP32-S3 / klon DevKitC-1 kartlarda `USB` (OTG) portunun 5V hattı fabrika çıkışında boştadır (klavyenin ışığı yanmaz!). Kartın arkasındaki **`USB-OTG` / `5V-IN-OUT`** jumper pad'ini lehimleyerek köprülemeniz veya USB-A soketin `5V` hattına doğrudan `5V` güç vermeniz gerekir. Ayrıca EyudiOS açılışta harici bir 5V güç anahtarını (MOSFET/load switch) tetiklemek için **`GPIO 21` (`VBUS_ENABLE_PIN`)** pinini otomatik olarak `HIGH` yapar.

### Kendiniz USB-A Dişi Soket Bağlıyorsanız Pin Tablosu

| USB-A Dişi Soket Pini | Kablo Rengi (Standart) | ESP32-S3 Bağlantısı | Açıklama |
| :---: | :---: | :---: | :--- |
| **Pin 1 (VBUS)** | Kırmızı | **5V** *(veya GPIO 21 kontrollü 5V anahtar)* | USB Cihaz Beslemesi (5V) |
| **Pin 2 (D-)** | Beyaz | **GPIO 19** | Dahili USB OTG Veri (-) |
| **Pin 3 (D+)** | Yeşil | **GPIO 20** | Dahili USB OTG Veri (+) |
| **Pin 4 (GND)** | Siyah | **GND** | Ortak Toprak |

---

## 4.2 Seçenek B (Sıfır Kablo): Bluetooth BLE (NimBLE)
Kablosuz BLE klavye veya oyun kolları hiçbir pin harcamaz.  
> **Not:** EyudiOS v2.5'te ~45 KB dahili SRAM tasarrufu için Bluetooth varsayılan olarak kapalıdır (`src/Globals.cpp` içinde `enableBluetoothHost = false`). Kullanmak için `enableBluetoothHost = true` yapıp yeniden derleyebilir veya ayarlar menüsünden yapılandırabilirsiniz.

---

## 4.3 Seçenek C (İleri Seviye — Konsol Kumandaları): Arduino Leonardo Yardımcı İşlemci (`Serial1`)

PlayStation 2/3/4, Xbox kumandaları veya harici Bluetooth USB dongle kullanmak isterseniz, üzerine **USB Host Shield 2.0** takılmış bir **Arduino Leonardo** (ATmega32u4) kartını UART üzerinden ESP32-S3'e bağlayabilirsiniz. Sürücü kodları proje içindeki `leonardo_drivers/` klasöründedir:
- `normal_kbd_mouse_driver/` — Standart USB HID Klavye & Fare
- `usb psx/usb_controller_driver/` — PS2 / PS3 / PS4 & Xbox Oyun Kumandaları
- `bluetooth/bluetooth_dongle_driver/` — Harici USB Bluetooth Dongle

### Leonardo ↔ ESP32-S3 UART Bağlantı Tablosu (`115200 baud`)

| Arduino Leonardo Pini | Yön | ESP32-S3 GPIO | Seviye Koruma |
| :--- | :---: | :---: | :--- |
| **Pin 1 (`TX1`)** | ──► | **GPIO 3** (`Serial1 RX`) | **ZORUNLU:** `1 kΩ` + `2 kΩ` gerilim bölücü (5V → 3.3V)! |
| **Pin 0 (`RX1`)** | ◄── | **GPIO 46** (`Serial1 TX`) | Doğrudan bağlanabilir (3.3V, Leonardo için HIGH okunur) |
| **GND** | ◄─► | **GND** | Ortak Toprak |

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
> **GPIO 46 Strapping Uyarısı:** GPIO 46 açılışta `HIGH` seviyesine çekilmemelidir. Leonardo'nun `RX1` (Pin 0) pini yüksek empedanslı bir giriş olduğu için güvenlidir; ancak bağlantıyı ters yaparsanız ESP32-S3 boot moduna giremeyebilir!

---

# 🎵 Bölüm 5 (Seviye 5): Ses Sistemi — Pasif Buzzer'dan I2S DAC'a

EyudiOS iki farklı ses donanımını destekler: basit testler ve Game Boy PWM sesleri için **Pasif Buzzer**, müzik (MP3 / Web Radyo) ve yüksek kaliteli oyun sesleri için **Standart I2S DAC**.

## 5.1 Seçenek A (Basit): Pasif Buzzer (PWM)
RetroEngine (Game Boy emülatörü) varsayılan olarak `retroUseI2S = false` ile başlar ve dahili LEDC PWM üzerinden **GPIO 18** (`buzzerPin = 18`) pinine ses gönderir.

| Pasif Buzzer Pini | ESP32-S3 Bağlantısı | Açıklama |
| :--- | :---: | :--- |
| **(+) Sinyal** | **GPIO 18** *(veya `100 Ω` seri dirençle)* | Varsayılan `buzzerPin` (EEPROM & `/settings.json` ile değiştirilebilir) |
| **(-) Toprak** | **GND** | Ortak Toprak |

*(Aktif buzzer yerine **pasif piezo buzzer** kullanın; aktif buzzer sadece sabit tek bir ton çıkarır!)*

## 5.2 Seçenek B (Önerilen — Tam Kalite): Harici I2S DAC (`MAX98357A` veya `PCM5102`)

EyudiOS ses motoru (`src/AudioManager.cpp` & `src/RetroEngine.cpp`) **`I2S_NUM_1`** üzerinde standart I2S protokolü kullanır. Doğrudan küçük bir hoparlör (4 Ω / 8 Ω, 3 W) sürmek için **MAX98357A** (dahili amfili, mono), kulaklık/harici hoparlör (3.5 mm jak) için **PCM5102** (stereo) önerilir.

### I2S DAC Bağlantı Tablosu

| MAX98357A Pini | PCM5102 Pini | ESP32-S3 GPIO | İşlev |
| :--- | :--- | :---: | :--- |
| **BCLK** | **BCK** | **GPIO 17** | Bit Clock (Saat) |
| **LRC** | **LCK** (WS) | **GPIO 16** | Left/Right Word Select |
| **DIN** | **DIN** | **GPIO 18** | I2S Veri Çıkışı (`AUDIO_I2S_DOUT`) |
| **VIN** | **VIN / VCC** | **5V** *(veya 3.3V)* | MAX98357A yüksek ses için `5V` ister |
| **GND** | **GND** | **GND** | Ortak Toprak |
| *(Hoparlör +/-)* | *(3.5mm Jak)* | — | Hoparlör veya Kulaklık |

*(PCM5102 kullanıyorsanız modül üzerindeki `SCK` pinini `GND`'ye bağlamayı unutmayın; aksi halde ses çıkmaz.)*

```text
  ESP32-S3                       MAX98357A I2S Amfi
 ┌──────────┐                   ┌───────────────────┐
 │  GPIO 17 ├──────────────────►│ BCLK              │
 │  GPIO 16 ├──────────────────►│ LRC               │
 │  GPIO 18 ├──────────────────►│ DIN               │
 │  5V      ├──────────────────►│ VIN         SPK+ ─┼──► Hoparlör (+)
 │  GND     ├──────────────────►│ GND         SPK- ─┼──► Hoparlör (-)
 └──────────┘                   └───────────────────┘
```

> [!NOTE]
> **Buzzer ve I2S Pin Paylaşımı:** Varsayılan `buzzerPin` (GPIO 18) ile `AUDIO_I2S_DOUT` (GPIO 18) aynı pindir. Sadece I2S DAC kullanacaksanız sorun yoktur (RetroEngine'de I2S modunu açmanız yeterlidir). Eğer hem I2S DAC hem de ayrı bir Buzzer takmak isterseniz, EsDOS'tan `setpin audio 47` yazarak buzzer'ı boş **GPIO 47** pinine taşıyabilirsiniz.

---

# 🚀 Bölüm 6 (Seviye 6): İleri Depolama, Genişletme ve Yazılımsal Pin Yönetimi

## 6.1 SDMMC 4-Bit Yüksek Hızlı Depolama (ve VGA Çakışma Uyarısı!)

MicroSD kartı 1-bit yerine 4 veri hattıyla (`SDMMC 4-Bit`) kullanarak DOOM WAD yükleme ve video oynatma hızını ciddi oranda artırabilirsiniz. Ancak **çok kritik bir pin çakışmasına** dikkat etmelisiniz:

- Varsayılan `SystemConfig.h` tanımında `SD_D1 = GPIO 4` ve `SD_D2 = GPIO 5` olarak ayarlıdır.
- **GPIO 4** ve **GPIO 5** aynı zamanda **VGA Red0** ve **VGA Green0** pinleridir!

**Çözüm:** Hem VGA hem de **SDMMC 4-Bit** kullanmak istiyorsanız, `D1` ve `D2` hatlarını boş olan **GPIO 8** ve **GPIO 9** pinlerine bağlayıp `/settings.json` dosyasında şu şekilde belirtin:

| SDMMC 4-Bit Hattı | VGA İle Çakışmasız Önerilen GPIO |
| :--- | :---: |
| `CLK` (`pin_sck`) | **GPIO 12** |
| `CMD` (`pin_mosi`) | **GPIO 11** |
| `DAT0` (`pin_miso`) | **GPIO 13** |
| `DAT1` (`pin_d1`) | **GPIO 8** *(VGA ile çakışmaz!)* |
| `DAT2` (`pin_d2`) | **GPIO 9** *(VGA ile çakışmaz!)* |
| `DAT3` (`pin_cs`) | **GPIO 10** |

*(SDMMC 4-bit için tüm veri hatlarında `10 kΩ` harici pull-up direnci `3.3V`'a bağlanması kararlılığı büyük ölçüde artırır.)*

---

## 6.2 CH375B USB Flash Bellek Modülü (UART2)

EyudiOS, SD karta ek olarak **CH375B** UART modülü üzerinden FAT32 USB flash bellekleri (`/usb/...`) eşzamanlı olarak monte edebilir.

> [!WARNING]
> **Leonardo Coprocessor ile Pin Ayrımı:**  
> Varsayılan `include/SystemConfig.h` içinde `CH375_RX` (`3`) ve `CH375_TX` (`46`) pinleri Arduino Leonardo (`Serial1`) ile aynı GPIO'lara ayarlıdır.
> - **Sadece CH375B kullanıyorsanız** (Leonardo yok): CH375B `TX → GPIO 3`, `RX ← GPIO 46` bağlayabilirsiniz.
> - **Hem Leonardo hem CH375B kullanıyorsanız:** `include/SystemConfig.h` içinde `#define CH375_RX 1` ve `#define CH375_TX 2` yapıp CH375B'yi boş olan **GPIO 1** ve **GPIO 2** pinlerine bağlayın (5V modül ise `TX → GPIO 1` arasına 1 kΩ / 2 kΩ gerilim bölücü koyun).

---

## 6.3 EyuScript Donanım Köprüsü İçin Boş GPIO Pinleri (I2C, Sensör, Buton)

Tam dolu bir EyudiOS kurulumunda (MicroSD + 8-Bit VGA + Native USB OTG + I2S Ses + Leonardo) bile geriye **6 adet tamamen boş, güvenli GPIO** kalır. Bunları EyuScript `I2C_INIT`, `GPIO_WRITE`, `GPIO_READ` veya `INT_ATTACH` komutlarıyla istediğiniz gibi kullanabilirsiniz:

| Boş GPIO | Özellikler | Önerilen Kullanım |
| :---: | :--- | :--- |
| **GPIO 1** | ADC1_CH0, RTC, GPIO | EyuScript **I2C SDA** / Analog Sensör / Harici CH375B RX |
| **GPIO 2** | ADC1_CH1, RTC, GPIO | EyuScript **I2C SCL** / Analog Sensör / Harici CH375B TX |
| **GPIO 8** | ADC1_CH7, GPIO | I2C SDA alternatifi / SDMMC 4-Bit `D1` / Genel I/O |
| **GPIO 9** | ADC1_CH8, GPIO | I2C SCL alternatifi / SDMMC 4-Bit `D2` / Genel I/O |
| **GPIO 14** | ADC2_CH3, GPIO | Donanım Kesme Butonu (`INT_ATTACH`) / Röle / LED |
| **GPIO 47** | Dijital GPIO | Bağımsız Buzzer Pini / Genel Dijital I/O |

---

## 6.4 Yazılımdan Pin ve Mod Değiştirme (EsDOS & `/settings.json`)

Kodu yeniden derlemeden SD karttaki `/settings.json` dosyasını düzenleyerek veya EsDOS komut satırından donanım pinlerini değiştirebilirsiniz:

### EsDOS Komutları
```text
sdmode spi          # SD kart modunu SPI yapar (sdmmc1 | sdmmc4 | spi)
vgamode 3           # VGA modunu 3-Bit (8 renk) veya 8-Bit (256 renk) yapar
setpin cs 10        # SD CS pinini değiştirir
setpin sck 12       # SD SCK pinini değiştirir
setpin mosi 11      # SD MOSI pinini değiştirir
setpin miso 13      # SD MISO pinini değiştirir
setpin audio 18     # Buzzer / Audio pinini değiştirir
mirror uart on      # EyuMirror USB Seri aktarımını anında başlatır
mirror tcp on       # EyuMirror Wi-Fi TCP sunucusunu başlatır (Port 8092)
mirror auto uart on # Açılışta EyuMirror UART otomatik başlar
mirror auto tcp on  # Açılışta EyuMirror Wi-Fi TCP otomatik başlar
wifi <ssid> <sifre> # 2.4 GHz Wi-Fi ağına bağlanır
wifi status         # Bağlı SSID ve ESP32-S3 IP adresini gösterir
reboot              # Değişiklikleri uygulamak için yeniden başlatır
```

### Eksiksiz Örnek `/settings.json` Donanım Bölümü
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

# 📋 Ek A: ESP32-S3 Tam GPIO Atama Haritası (GPIO 0 – 48)

| GPIO | Varsayılan EyudiOS Görevi | Modül / Seviye | Uyarı / Not |
| :---: | :--- | :--- | :--- |
| **0** | `BOOT` Düğmesi | Sistem | Strapping pini — harici devre bağlamayın |
| **1** | *Boş (Genişletme)* | Seviye 6 | EyuScript I2C SDA / ADC / CH375B RX |
| **2** | *Boş (Genişletme)* | Seviye 6 | EyuScript I2C SCL / ADC / CH375B TX |
| **3** | `Serial1 RX` (Leonardo TX1) | Seviye 4 / 6 | Strapping pini; 5V→3.3V bölücü kullanın |
| **4** | VGA Red Bit 0 (`R0` LSB / 3-Bit R) | Seviye 2 & 3 | `2 kΩ` (8-bit) veya `270 Ω` (3-bit) |
| **5** | VGA Green Bit 0 (`G0` LSB / 3-Bit G) | Seviye 2 & 3 | `2 kΩ` (8-bit) veya `270 Ω` (3-bit) |
| **6** | VGA Blue Bit 0 (`B0` LSB / 3-Bit B) | Seviye 2 & 3 | `1 kΩ` (8-bit) veya `270 Ω` (3-bit) |
| **7** | VGA `H-Sync` (Pin 13) | Seviye 2 & 3 | Doğrudan veya `68 Ω` |
| **8** | *Boş (Genişletme)* | Seviye 6 | SDMMC 4-Bit `D1` için önerilen pin |
| **9** | *Boş (Genişletme)* | Seviye 6 | SDMMC 4-Bit `D2` için önerilen pin |
| **10** | MicroSD `CS` / `DAT3` | **Seviye 1** | Zorunlu depolama pini |
| **11** | MicroSD `MOSI` / `CMD` | **Seviye 1** | Zorunlu depolama pini |
| **12** | MicroSD `SCK` / `CLK` | **Seviye 1** | Zorunlu depolama pini |
| **13** | MicroSD `MISO` / `DAT0` | **Seviye 1** | Zorunlu depolama pini |
| **14** | *Boş (Genişletme)* | Seviye 6 | EyuScript GPIO / Kesme |
| **15** | VGA `V-Sync` (Pin 14) | Seviye 2 & 3 | Doğrudan veya `68 Ω` |
| **16** | Audio I2S `LRC` / `WS` | Seviye 5 | MAX98357A / PCM5102 |
| **17** | Audio I2S `BCLK` | Seviye 5 | MAX98357A / PCM5102 |
| **18** | Audio I2S `DOUT` / Buzzer PWM | Seviye 5 | I2S veri veya pasif buzzer |
| **19** | Native USB OTG `D-` | Seviye 4 | Kartın `USB` (OTG) portuna bağlıdır |
| **20** | Native USB OTG `D+` | Seviye 4 | Kartın `USB` (OTG) portuna bağlıdır |
| **21** | `VBUS_ENABLE_PIN` | Seviye 4 | Açılışta `HIGH` (5V USB güç anahtarı) |
| **26–32** | ⛔ **KULLANILAMAZ** | Dahili | SPI Flash |
| **33–37** | ⛔ **KULLANILAMAZ** | Dahili | Octal-SPI (OPI) PSRAM |
| **38** | VGA Red Bit 1 (`R1` Mid) | Seviye 3 | `1 kΩ` direnç |
| **39** | VGA Red Bit 2 (`R2` MSB) | Seviye 3 | `470 Ω` direnç |
| **40** | VGA Green Bit 1 (`G1` Mid) | Seviye 3 | `1 kΩ` direnç |
| **41** | VGA Green Bit 2 (`G2` MSB) | Seviye 3 | `470 Ω` direnç |
| **42** | VGA Blue Bit 1 (`B1` MSB) | Seviye 3 | `470 Ω` direnç |
| **43** | `UART0 TX` (USB-Serial) | **Seviye 1** | PC Debug & EyuMirror 2 Mbps |
| **44** | `UART0 RX` (USB-Serial) | **Seviye 1** | PC Debug & EyuMirror 2 Mbps |
| **45** | ⚠️ Strapping Pini | Sistem | Açılışta `HIGH` yapmayın |
| **46** | `Serial1 TX` (Leonardo RX1) | Seviye 4 / 6 | Strapping pini — açılışta `HIGH` yapmayın |
| **47** | *Boş (Genişletme)* | Seviye 6 | Ayrı Buzzer / EyuScript GPIO |
| **48** | Dahili WS2812 RGB LED | Sistem | Durum göstergesi (`NEOPIXEL_PIN`) |

---

# 🩺 Ek B: NeoPixel Durum Işığı (GPIO 48 — WS2812B) ve Sorun Giderme

EyudiOS, kart üzerinde monitör takılı olmasa bile sistemin o an ne yaptığını tek bakışta anlayabilmeniz için **GPIO 48** (`NEOPIXEL_PIN`, `NEO_GRB + NEO_KHZ800`, parlaklık `50/255`) üzerinden adreslenebilir **WS2812B RGB NeoPixel** durum ışığını sürer.

## Donanım ve Bağlantı Notu
- **Yerleşik RGB LED (YD-ESP32-S3 / DevKitC-1):** Çoğu ESP32-S3 geliştirme kartında **GPIO 48** üzerinde dahili bir WS2812 RGB LED hazır bulunur — ekstra kablo gerekmez.
  > [!TIP]
  > **LED Hiç Yanmıyor mu? (`RGB` Lehim Köprüsü):** Bazı YD-ESP32-S3 kartlarında dahili RGB LED fabrika çıkışında bağlı değildir. Kart üzerindeki **`RGB`** etiketli iki küçük lehim pad'ini bir damla lehimle köprülemeniz gerekir.
- **Harici WS2812B LED Bağlamak İsteyenler İçin:**
  ```text
  ESP32-S3                 Harici WS2812B NeoPixel
  ┌──────────┐            ┌───────────────────────┐
  │  GPIO 48 ├──[ 330Ω ]─►│ DIN (Veri Girişi)     │
  │  5V      ├───────────►│ VCC (5V / 3.3V)       │
  │  GND     ├───────────►│ GND                   │
  └──────────┘            └───────────────────────┘
  ```

## NeoPixel LED Tam Renk ve Yanıp Sönme Kodları

| LED Rengi / Deseni | Hex Kodu | Ne Zaman Yanar? (Anlamı) |
| :--- | :---: | :--- |
| 🔴 **Sabit Kırmızı** | `#FF0000` | Sistem açılış başlangıcı (`setup()`), depolama algılanamadığında veya **EyuScript VM Hatası (GSOD)** oluştuğunda |
| 🟢 **Sabit Yeşil** | `#00FF00` | **MicroSD kart** başarıyla monte edildi (`SDMMC`/`SPI`) **veya** ön planda bir **EyuScript** betiği çalışıyor |
| 🟢 **2× Yeşil Blink** *(100 ms)* | `#00FF00` | **Wi-Fi ağına** başarıyla bağlanıldı (IP alındı) |
| 🩵 **Sabit Camgöbeği (Cyan)** | `#00FFFF` | MicroSD kart yok ancak **CH375B USB Flash Bellek** başarıyla monte edildi |
| 🟡 **Sabit Sarı** | `#FFFF00` | Donanım hazır — masaüstü başlatılıyor **veya** **Web Browser v2** internetten sayfa indiriyor |
| 🔵 **Sabit Mavi** | `#0000FF` | **FTP Sunucusu** üzerinden dosya indiriliyor (`RETR`) veya yükleniyor (`STOR`) |
| 🔵 **3× Mavi Blink** *(150 ms)* | `#0000FF` | **Bluetooth BLE** cihazı (kablosuz klavye / gamepad) bağlandı |
| 🩷 **1× Pembe Blink** *(150 ms)* | `#FF1493` | Arduino Leonardo yardımcı işlemcisine **USB Klavye** bağlandı |
| 🩷 **2× Pembe Blink** *(150 ms)* | `#FF1493` | Arduino Leonardo yardımcı işlemcisine **USB Fare** bağlandı |
| ⚫ **Sönük (Kapalı)** | `#000000` | EyuScript betiği bittiğinde, Web Browser yüklemeyi veya FTP dosya aktarımını tamamladığında |

## Sık Karşılaşılan Sorunlar ve Çözümleri

| Belirti | Olası Neden | Çözüm |
| :--- | :--- | :--- |
| **SD kart hiç algılanmıyor** | `5V` regülatörlü modüle `3.3V` verilmiş veya `MOSI`/`MISO` ters | Regülatörlü modülde `5V`, pasif modülde `3.3V` kullanın; kartı `FAT32` biçimlendirin; `sdmode spi` deneyin. |
| **EyuMirror bağlanıyor ama ekran gelmiyor** | `/settings.json` içinde `auto_start_uart: true` değil veya yanlış COM portu | `/settings.json` ayarını kontrol edin, Seri Monitör kapalıyken `eyu_mirror.py`'yi başlatın. |
| **EyuMirror Wi-Fi TCP bağlanamıyor** | 5 GHz Wi-Fi seçilmiş, farklı ağ/subnet veya port `8092` güvenlik duvarına takılıyor | 2.4 GHz Wi-Fi kullanın, `wifi status` / `mirror status` ile IP ve `DINLIYOR` durumunu doğrulayın, PC ve ESP32'nin aynı ağda olduğundan emin olun. |
| **VGA monitör "No Signal" diyor** | `H-Sync (7)` ve `V-Sync (15)` yer değiştirmiş veya ortak `GND` eksik | Pin 13 (`GPIO 7`), Pin 14 (`GPIO 15`) ve tüm VGA GND pinlerini (`5,6,7,8,10`) kontrol edin. |
| **8-Bit VGA'da renkler şeritli veya garip** | Dirençlerde LSB/MSB ters bağlanmış veya `vgamode 3` kalmış | `470 Ω` dirençlerin `39, 41, 42` pinlerinde, `2 kΩ` dirençlerin `4, 5` pinlerinde olduğunu doğrulayın; `vgamode 8` yapın. |
| **USB OTG klavye/fare ışığı yanmıyor** | Kartın `USB` (OTG) portuna `5V` gitmiyor | Kart arkasındaki `OTG / 5V` lehim köprüsünü kontrol edin ve en az `5V 2A` adaptörle besleyin. |
| **I2S hoparlörden ses çıkmıyor** | `PCM5102` üzerinde `SCK` boşta veya `BCLK/LRC` ters | `BCLK=17`, `LRC=16`, `DOUT=18` kontrol edin; PCM5102'de `SCK`'yı `GND`'ye bağlayın. |
