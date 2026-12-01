<div align="center">

# 🚀 EyudiOS ESP32-S3 Edition

### ESP32-S3 İçin Çift Çekirdek Masaüstü İşletim Sistemi, 256 Renk VGA Motoru & Bytecode Betik Ortamı

[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](README_TR.md)
[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](README.md)
[![EyudiOS Flasher](https://img.shields.io/badge/Web%20Flasher-EyudiOS%20Flasher-purple.svg)](https://github.com/6eyp6/EyudiOS-Flasher)
[![Lisans: GPL v3 with Linking Exception](https://img.shields.io/badge/Lisans-GPLv3%20with%20Linking%20Exception-teal.svg)](LICENSE)

*Bir ESP32-S3 geliştirme kartını bağımsız 256 renkli VGA bilgisayara dönüştürün — ya da monitör ve klavye olmadan sadece 1 MicroSD modülü + **EyuMirror** ile 5 dakikada bilgisayarınızdan test edin!*

</div>

---

## ✨ EyudiOS Nedir?

**EyudiOS**, **Eyüp SAĞLAM (Eyudio)** tarafından ESP32-S3 mikrodenetleyicisi için geliştirilmiş açık kaynaklı, çift çekirdek FreeRTOS tabanlı bir masaüstü işletim sistemidir. Tek amaçlı bir mikrodenetleyici demosundan farklı olarak; taşınabilir pencereli masaüstü arayüzü, donanım hızlandırmalı VGA grafik motoru, çift çekirdekli bytecode betik dili, dahili oyun emülatörleri, web tarayıcısı, multimedya oynatıcı ve kablolu/kablosuz PC ekran yansıtma sistemiyle eksiksiz bir bilgisayar deneyimi sunar.

> [!TIP]
> **Henüz VGA Monitörünüz veya Dirençleriniz Yok mu? 5 Dakikada Başlayın!**  
> Sadece bir ESP32-S3 (`N8R8` veya `N16R8`) ve **1× MicroSD kart modülü (6 kablo, 0 direnç)** yeterlidir. Firmware'i yükleyin, Windows'ta [`eyu_mirror_app.bat`](eyu_mirror_app.bat) dosyasını çalıştırın (eksikse `PyQt5` ve `pyserial` otomatik kurulur) ve **USB Seri (2 Mbps)** veya **Wi-Fi TCP (`Port 8092`)** üzerinden EyudiOS masaüstünü kendi PC ekranınızdan klavye/farenizle yönetin.  
> 👉 Adım adım kurulum için **[Donanım & Pin Bağlantı Rehberi — Seviye 1](docs/tr/hardware_wiring.md)**.

---

## 📸 Ekran Görüntüleri

| Masaüstü & Pencere Arayüzü | Dosya Yöneticisi & Önizleme |
| :---: | :---: |
| ![EyudiOS Masaüstü](docs/photos/EyudiOS%20Main.png) | ![EyudiOS File Manager](docs/photos/EyudiOS%20FileManager.png) |

| EsDOS Terminal Kabuğu | RetroEngine (Game Boy) |
| :---: | :---: |
| ![EyudiOS EsDOS](docs/photos/EyudiOS%20EsDos.png) | ![EyudiOS Game Boy](docs/photos/EyudiOS%20GameBoy.png) |

---

## 🌟 Sistem Özellikleri ve Dahili Deneyim

### 🖥️ Masaüstü, Pencere Yöneticisi & VGA Grafik Motoru
- **3-Bit (8 Renk) & 8-Bit `R3G3B2` (256 Renk) VGA Çıkışı:** ESP32-S3 üzerinden doğrudan gerçek VGA monitörlere görüntü verir; canlı çözünürlük değişimi (`320×200`, `320×240`, `400×300`, `640×400`, `640×480`) ve PSRAM çift tamponlama (double-buffering) sunar.
- **128-Bit Donanımsal SIMD Hızlandırma:** Xtensa LX7 vektör komutlarıyla hızlı bellek kopyalama, blok doldurma ve gerçek **%50 saydam pencere gölgeleri** oluşturur.
- **Etkileşimli Pencere Arayüzü:** Taşınabilir pencereler, odak yönetimi, klavyeyle pencere yaslama (`Cmd + Ok`), özel BMP duvar kağıtları, temalar ve ekran üstü sanal klavye içerir.

### 🎮 Uygulamalar, Oyunlar & Multimedya
- **🕹️ RetroEngine (Game Boy Emülatörü):** `.gb` ve `.gbc` ROM'larını doğrudan depolama biriminden 60 FPS hızında çalıştırır; `.sav` kayıt desteği ve Buzzer PWM veya I2S DAC ses çıkışı sunar.
- **🔥 EyeDoom:** Klavye, fare ve oyun kolu destekli dahili DOOM (`.wad`) motoru.
- **🌐 Web Tarayıcı:** PSRAM tabanlı HTTP/HTTPS akışı, **TinyCSS** kutu/renk/kenarlık düzeni, tıklanabilir linkler, gezinme geçmişi ve tam klavye kontrolü sunar.
- **📁 Dosya Yöneticisi (File Manager):** PSRAM dosya ve pano tamponlu taşınabilir pencere, `Ctrl+A` / `Ctrl+Tık` / `Shift` çoklu seçim, sağ tık & klavye (`F10`/`M`) menüsü, canlı metin/BMP önizleme paneli, `.zip` açıcı ve 3/8-bit uyarlamalı renk paleti içerir.
- **🎬 Video Oynatıcı & 🎵 Ses Motoru:** Donanım çözücülü MJPEG ve RAW RGB332 videoları (SD kart veya HTTP akışından) oynatır; **I2S DAC (`MAX98357A` / `PCM5102`)** üzerinden MP3 müzik ve internet radyosu çalar.
- **📡 EyuMirror (PC Ekran & Kontrol Köprüsü):** EyudiOS ekranını (`~30 FPS`) canlı olarak PC'ye aktarır ve PC klavye/faresini USB Seri veya Wi-Fi TCP üzerinden doğrudan sisteme iletir.
- **🐚 EsDOS Kabuğu & 📝 Eyuditor IDE:** UNIX/DOS tarzı terminal (`ls`, `cd`, `cat`, `run`, `runbg`, `ps`, `wifi`, `httpget`, `sdmode`, `vgamode`, `setpin`, `logcat`, `sysinfo`) ve dahili grafik kod editörü sunar.
- **🛒 EyuMarket & 📤 FTP Sunucusu:** Wi-Fi üzerinden hazır betik ve kütüphaneleri tek tıkla indirin veya Windows Dosya Gezgini / FileZilla ile Port 21'den SD karta kablosuz erişin.

### ⚡ EyuScript Programlanabilir Motoru
- **İki Geçişli 32-Bit Bytecode Sanal Makinesi:** BASIC sözdizimindeki `.eyu` betiklerini 1.024 register, tekilleştirilmiş PSRAM string havuzu ve önceden indekslenmiş atlama tablolarıyla (`GOTO`, `GOSUB`, `FOR`, `WHILE`, `FUNCTION`) yüksek hızlı bytecode'a derler.
- **Grafik, Matematik & Donanım Kontrolü:** Şekiller, sprite'lar ve metinler çizer; trigonometrik ve vektörel SIMD hesaplamaları (`SIN`, `COS`, `SQRT`, `SIMD_ADD/MUL/DOT`) yapar; `GPIO`, `PWM`, `ADC`, `I2C`, `SPI` ve donanımsal kesmelerle gerçek dünyayı yönetir.
- **Çift Çekirdek Arka Plan Yürütme:** Core 0 üzerinde 3 adede kadar arka plan betiği çalıştırır ve Core 1'deki ön plan uygulamalarıyla FreeRTOS IPC kuyrukları üzerinden güvenli veri alışverişi yapar.
- **Hazır Örnekler:** [`eyufiles/`](eyufiles/) klasöründe hazır uygulamalar (`benchmark.eyu`, `vgamark.eyu`, `clock.eyu`, `oled_hello.eyu`, `mpu_demo.eyu`) ve I2C sensör kütüphaneleri (`ssd1306.eyu`, `mpu6050.eyu`) bulunur.

### 🔌 Girdi, Depolama & Sistem Servisleri
- **Çok Katmanlı Girdi:** Dahili **USB OTG** portuna doğrudan klavye, fare ve USB hub bağlayın; kablosuz **Bluetooth BLE** cihazları eşleştirin veya **Arduino Leonardo** yardımcı işlemcisi üzerinden PS2/PS3/PS4, Xbox kumandaları ve USB dongle'ları kullanın.
- **Esnek Depolama:** MicroSD kartlar için otomatik **SDMMC 1-Bit / 4-Bit** ve **SPI** desteği ile eşzamanlı **CH375B USB Flash Bellek** (`/usb/`) bağlama yeteneği.
- **Canlı Telemetri & Tanılama:** Dahili Sistem Paneli, Görev Yöneticisi, kategorize `logcat` ring log servisi, UDP uzaktan loglama ve yeniden derlemeden canlı pin/mod değiştirme imkanı.
- **Modüler Eklenti API'si:** Çekirdek koduna dokunmadan [`app_api.h`](include/app_api.h) arayüzüyle kendi C++ uygulamalarınızı sisteme entegre edebilirsiniz.

---

## 🚀 Hızlı Başlangıç

### Yöntem 1: Kod Derlemeden Saniyeler İçinde Yükleyin
1. **[EyudiOS Flasher](https://github.com/6eyp6/EyudiOS-Flasher)** aracını açın ve ESP32-S3 kartınızı **`UART`** USB-C portundan bağlayın.
2. Hazır derlenmiş firmware dosyasını doğrudan karta yazdırın.
3. Sadece bir MicroSD kart ve EyuMirror ile açmak için **[Donanım & Pin Bağlantı Rehberi — Seviye 1](docs/tr/hardware_wiring.md)** adımlarını izleyin.

### Yöntem 2: PlatformIO ile Kaynak Koddan Derleme
```bash
git clone https://github.com/6eyp6/EyudiOS-ESP32-S3.git
cd "EyudiOS ESP32-S3 Edition"
pio run -t upload
```
> **Hedef Donanım:** ESP32-S3 (`16MB Flash`, `QIO + OPI PSRAM` — `platformio.ini` içinde yapılandırılmıştır).

---

## 📚 Dokümantasyon & Sürüm Geçmişi (`docs/`)

Dil Seçimi: 🇹🇷 **Türkçe** | 🇬🇧 [English](README.md)

### 📖 Kılavuzlar & Teknik Referanslar
| Doküman | Türkçe | English | İçerik |
| :--- | :---: | :---: | :--- |
| **📘 Donanım & Pin Bağlantı Rehberi** | [tr/hardware_wiring.md](docs/tr/hardware_wiring.md) | [hardware_wiring.md](docs/hardware_wiring.md) | 6 kademeli kurulum kitabı: MicroSD + EyuMirror (USB & Wi-Fi TCP) → 3-Bit VGA → 8-Bit VGA DAC → USB OTG / Leonardo → I2S Ses → SDMMC 4-Bit, tam GPIO tablosu & NeoPixel LED kodları. |
| **🏛️ Sistem Mimarisi** | [tr/architecture.md](docs/tr/architecture.md) | [architecture.md](docs/architecture.md) | Çift çekirdek FreeRTOS görev dağılımı, PSRAM bellek düzeni, girdi katmanları, depolama sürücüleri ve eklenti mimarisi. |
| **🐚 EsDOS Kabuk Rehberi** | [tr/esdos_reference.md](docs/tr/esdos_reference.md) | [esdos_reference.md](docs/esdos_reference.md) | Tüm komut satırı referansı (`ls`, `run`, `wifi`, `mirror`, `sdmode`, `vgamode`, `setpin`, `logcat`, `sysinfo`, `wad` vb.). |
| **📜 EyuScript Dil Kılavuzu** | [tr/eyuscript_reference.md](docs/tr/eyuscript_reference.md) | [eyuscript_reference.md](docs/eyuscript_reference.md) | Dil sözdizimi, çizim komutları, matematik fonksiyonları, dosya I/O, GPIO/I2C/SPI ve örnekler. |
| **⚡ EyuScript Turbo VM** | [tr/eyuscript_turbo_v3.md](docs/tr/eyuscript_turbo_v3.md) | [eyuscript_turbo_v3.md](docs/eyuscript_turbo_v3.md) | İki geçişli bytecode VM iç yapısı, PSRAM register'ları, SIMD işlemleri ve arka plan IPC kuyrukları. |

### 📜 Sürüm Notları ([CHANGELOG.md](CHANGELOG.md))
- 🚀 **[EyudiOS Sürüm Notları](docs/tr/changelogs/EyudiOS/v2.5.md)** ([EN](docs/changelogs/EyudiOS/v2.5.md)) · [İlk Temel Sürüm](docs/tr/changelogs/EyudiOS/v2.0.md) ([EN](docs/changelogs/EyudiOS/v2.0.md))
- ⚡ **[EyuScript TURBO Sürüm Notları](docs/tr/changelogs/EyuScript/v3.5.md)** ([EN](docs/changelogs/EyuScript/v3.5.md)) · [Mimari Temeli](docs/tr/changelogs/EyuScript/v3.0.md) ([EN](docs/changelogs/EyuScript/v3.0.md))

---

## 📄 Lisans & Telif Hakkı

**EyudiOS ESP32-S3 Edition** Telif Hakkı © 2026 **Eyüp SAĞLAM (Eyudio)** (<https://github.com/6eyp6>).  
**Özel Bağlama İstisnası İçeren GNU General Public License v3.0** (`GPL-3.0 with Linking Exception`) altında lisanslanmıştır. Detaylar için [LICENSE](LICENSE) dosyasına bakabilirsiniz.
