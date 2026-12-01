# EyuScript Kapsamlı Dil ve Geliştirici Kılavuzu (v3.0 TURBO)

[![Lang English](https://img.shields.io/badge/Lang-English-blue.svg)](../eyuscript_reference.md)
[![Lang Türkçe](https://img.shields.io/badge/Lang-T%C3%BCrk%C3%A7e-red.svg)](eyuscript_reference.md)

> **Eyudio OS ESP32-S3 Edition v3.0** — Donanım Hızlandırmalı Bytecode Sanal Makinesi (VM) ve Gelişmiş Betik Dili  
> Xtensa® Çift Çekirdekli LX7 @ 240 MHz, 8 MB Harici PSRAM, 128-bit SIMD Vektör İşlemleri, Doğrudan DMA Çift Tamponlu VGA Grafik Mimarisi ve FreeRTOS Çok Görevlilik Altyapısı.

---

## 📖 İçindekiler
1. [Giriş: EyuScript Nedir ve Nasıl Çalışır?](#1-giriş-eyuscript-nedir-ve-nasıl-çalışır)
2. [Çalışma Modelleri: Ön Plan (Foreground) ve Arka Plan (Background)](#2-çalışma-modelleri-ön-plan-ve-arka-plan)
3. [Tüm Komutların Hızlı Başvuru Tablosu](#3-tüm-komutların-hızlı-başvuru-tablosu)
4. [Ekran ve VGA Grafik Komutları](#4-ekran-ve-vga-grafik-komutları)
5. [Renk Sistemi ve Paletler](#5-renk-sistemi-ve-paletler)
6. [Konsol, Metin ve Font İşlemleri](#6-konsol-metin-ve-font-işlemleri)
7. [Değişkenler, İfadeler ve Aritmetik](#7-değişkenler-ifadeler-ve-aritmetik)
8. [Matematik, Trigonometri ve 2D Vektör Motoru](#8-matematik-trigonometri-ve-2d-vektör-motoru)
9. [TURBO Donanım Register'ları ve Pointer İndirection (R0..R1023)](#9-turbo-donanım-registerları-ve-pointer-indirection-r0r1023)
10. [Metin (String) Havuzu ve Karakter Analizi](#10-metin-string-havuzu-ve-karakter-analizi)
11. [Dinamik Bellek ve PSRAM Dizileri (1D & 2D Matrisler)](#11-dinamik-bellek-ve-psram-dizileri-1d--2d-matrisler)
12. [Akış Kontrolü, Koşullar ve Döngüler](#12-akış-kontrolü-koşullar-ve-döngüler)
13. [Modüler Fonksiyonlar, Yerel Kapsam ve Kütüphaneler](#13-modüler-fonksiyonlar-yerel-kapsam-ve-kütüphaneler)
14. [Yapılandırılmış Hata Yakalama (TRY / THROW / CATCH)](#14-yapılandırılmış-hata-yakalama-try--throw--catch)
15. [Donanım Giriş/Çıkış (GPIO & Analog ADC)](#15-donanım-girişçıkış-gpio--analog-adc)
16. [Evrensel I2C ve SPI Veriyolu İletişimi](#16-evrensel-i2c-ve-spi-veriyolu-iletişimi)
17. [Kullanıcı Girişleri (Fare, Klavye, Oyun Kolu)](#17-kullanıcı-girişleri-fare-klavye-oyun-kolu)
18. [Ses ve Müzik Motoru (Buzzer, DAC & I2S Audio)](#18-ses-ve-müzik-motoru-buzzer-dac--i2s-audio)
19. [Ağ, İnternet ve IoT (WiFi, HTTP, WebSockets, UDP)](#19-ağ-i̇nternet-ve-iot-wifi-http-websockets-udp)
20. [SD Kart ve Dosya Sistemi](#20-sd-kart-ve-dosya-sistemi)
21. [Hazır Grafik Arayüz (UI) Bileşenleri](#21-hazır-grafik-arayüz-ui-bileşenleri)
22. [Süreçler Arası İletişim (IPC) ve Arka Plan Servisleri](#22-süreçler-arası-i̇letişim-ipc-ve-arka-plan-servisleri)
23. [Uygulamalı Örnek Projeler](#23-uygulamalı-örnek-projeler)

---

## 1. Giriş: EyuScript Nedir ve Nasıl Çalışır?

**EyuScript**, Eyudio OS ve ESP32-S3 mikrodenetleyicisi için sıfırdan C++ ile geliştirilmiş, **BASIC sadeliğinde fakat C hızında çalışan** hibrit bir programlama dilidir.

### Temel Mimari Prensipleri:
1. **İki Geçişli Derleyici (Two-Pass Bytecode Compiler):**  
   Bir `.eyu` dosyası açıldığında satır satır yorumlanmaz; önce tamamen taranır, tüm etiketler (`:label`), fonksiyonlar (`FUNC`), değişkenler ve `INCLUDE/IMPORT` bağımlılıkları çözülür ve doğrudan 32-bit `Instruction` bytecode dizisine dönüştürülür.
2. **Xtensa 128-Bit SIMD Desteği:**  
   Grafik temizleme ve blok çizimlerinde ESP32-S3'ün PIE (Processor Instruction Extension) vektör komutları kullanılarak her saat vuruşunda 16 bayt aynı anda işlenir.
3. **Doğrudan DMA Framebuffer Erişimi:**  
   VGA ekranına çizim yapılırken işletim sistemi kilitleri (FreeRTOS mutex) atlanır; pikseller doğrudan ekran kartı DMA bellek işaretçilerine basılır.
4. **Hibrit Bellek Yönetimi:**  
   Kritik ilk 64 register (`R0..R63`) dahili ultra hızlı SRAM'de, büyük diziler ve değişkenler ise 8 MB harici PSRAM'de tutulur.

---

## 2. Çalışma Modelleri: Ön Plan ve Arka Plan

EyuScript iki farklı yürütme modunu destekler:

| Özellik | Ön Plan (Foreground - `run`) | Arka Plan (Background - `runbg`) |
| :--- | :--- | :--- |
| **Başlatma Komutu** | `run dosya.eyu` (Esdos veya Masaüstü) | `runbg servis.eyu` |
| **İşlemci Çekirdeği** | Core 1 (UI & Ekran Motoru ile eşzamanlı) | Core 0 (Ağ & Sistem Çekirdeği) |
| **VGA Grafik Erişimi** | **Var** (`CLS`, `LINE`, `SHOW`, vb.) | **Yok** (Headless / Sessiz Arka Plan) |
| **Ekran Çift Tamponu** | Tam donanım denetimi (Double Buffering) | Sadece `IPC` üzerinden veri aktarımı |
| **Kullanım Amacı** | Oyunlar, GUI uygulamaları, animasyonlar | Sensör okuma, web sunucusu, zamanlayıcılar |

---

## 3. Tüm Komutların Hızlı Başvuru Tablosu

Aşağıdaki tablo, EyuScript motorundaki **tüm 80+ komutu** alfabetik ve kategorik olarak özetler:

| Kategori | Komut | Sözdizimi | Parametreler & Dönüş | Açıklama |
|:---|:---|:---|:---|:---|
| **Grafik** | `CLS` / `CLEAR` | `CLS [renk]` | Arka plan rengi (isteğe bağlı) | 128-bit SIMD ile ekranı anında temizler (~30µs). |
| **Grafik** | `SHOW` | `SHOW` | Yok | Arka tamponu ön tamponla takas eder (VGA Page Flip). |
| **Grafik** | `FASTFILL` / `RECT` | `FASTFILL x y w h [c]` | `x, y, w, h, renk` | İçi dolu renkli dikdörtgen çizer. |
| **Grafik** | `DRAWRECT` | `DRAWRECT x y w h [c]` | `x, y, w, h, renk` | İçi boş çerçeve dikdörtgen çizer. |
| **Grafik** | `SQUARE` | `SQUARE x y boyut` | `x, y, kenar_uzunlugu` | Kare çizer. |
| **Grafik** | `CIRCLE` | `CIRCLE x y r [c]` | `x, y, yaricap, renk` | İçi boş çember çizer. |
| **Grafik** | `FILLCIRCLE` | `FILLCIRCLE x y r [c]` | `x, y, yaricap, renk` | İçi dolu daire çizer. |
| **Grafik** | `LINE` | `LINE x1 y1 x2 y2 [c]` | `x1, y1, x2, y2, renk` | Bresenham algoritmasıyla çizgi çizer. |
| **Grafik** | `PIXEL` | `PIXEL x y [c]` | `x, y, renk` | Belirtilen koordinata tek bir piksel çizer. |
| **Grafik** | `SHADOW` | `SHADOW x y w h` | `x, y, w, h` | Donanımsal %50 gerçek saydam cam/gölge efekti. |
| **Grafik** | `DRAWBMP` | `DRAWBMP yol x y` | `dosya_yolu, x, y` | SD karttaki BMP görselini ekrana basar. |
| **Grafik** | `LOADSPRITE` | `LOADSPRITE id yol` | `id (0..15), dosya_yolu` | SD karttan donanımsal sprite yükler. |
| **Grafik** | `DRAWSPRITE` | `DRAWSPRITE id x y` | `id, x, y` | Sprite'ı doğrudan DMA bliti ile ekrana çizer. |
| **Ekran** | `SETCOLOR` | `SETCOLOR r g b` / `<hex>` | Çizim rengi | Aktif çizim (accent/ön plan) rengini belirler. |
| **Ekran** | `SETBGCOLOR` | `SETBGCOLOR r g b` | Arka plan rengi | Varsayılan zemin rengini ayarlar. |
| **Ekran** | `SETTEXTCOLOR` | `SETTEXTCOLOR r g b` | Metin rengi | `PRINT` çıktılarının metin rengini ayarlar. |
| **Ekran** | `GETSCREEN` | `GETSCREEN [wVar] [hVar]` | Ekran genişliği & yüksekliği | Çözünürlüğü değişkenlere yazar (örn. 400x300). |
| **Ekran** | `CURSOR` | `CURSOR 0` veya `1` | `0` (Gizle) / `1` (Göster) | Donanım fare imlecinin çizilmesini açar/kapatır. |
| **Konsol** | `PRINT` | `PRINT <ifade>` | Metin, sayı veya değişken | İmleçten itibaren metin basar (satır atlamaz). |
| **Konsol** | `PRINTLN` | `PRINTLN <ifade>` | Metin, sayı veya değişken | Metin basar ve imleci bir alt satıra indirir. |
| **Konsol** | `SETCURSOR` | `SETCURSOR sutun satir` | `sutun (0..49), satir (0..24)` | Karakter imleç konumunu ayarlar (8x12 grid). |
| **Konsol** | `SETTEXT` | `SETTEXT boyut [font]` | `boyut (1..4), font` | Metin yazı tipi boyutunu ayarlar. |
| **Konsol** | `LOG` | `LOG <mesaj>` | Metin | Esdos ve Serial konsoluna sistem günlüğü yazar. |
| **Konsol** | `PROFILE` | `PROFILE "etiket"` | Metin | Mikro-saniye hassasiyetli profil süresi başlatır/ölçer. |
| **Değişken** | `SET` | `SET var = ifade` veya `var = x` | Değişken adı ve değeri | Değişken oluşturur veya değer atar. |
| **Aritmetik** | `ADD` / `SUB` | `ADD var deger` | `var` doğrudan güncellenir | Değişkene değer ekler veya çıkarır. |
| **Aritmetik** | `MUL` / `DIV` | `MUL var deger` | `var` doğrudan güncellenir | Değişkeni çarpar veya böler. |
| **Aritmetik** | `MOD` / `INC` / `DEC` | `INC var` | `var` doğrudan güncellenir | Mod alır, 1 artırır veya 1 azaltır. |
| **Aritmetik** | `TOINT` | `TOINT var` | `var` tam sayıya çevrilir | Küsüratlı sayıyı tam sayıya (integer) yuvarlar. |
| **Matematik** | `RANDOM` | `RANDOM min max` | `math_result` | İki sınır arasında rastgele tam sayı üretir. |
| **Matematik** | `SEED` | `SEED sayi` | Rastgelelik tohumu | Rastgele sayı üretecini başlatır. |
| **Matematik** | `SIN` / `COS` / `TAN` | `SIN radyan` | `math_result` | Trigonometrik hesaplama yapar. |
| **Matematik** | `ATAN2` | `ATAN2 y x` | `math_result` | İki nokta arasındaki açıyı radyan olarak döndürür. |
| **Matematik** | `SQRT` / `POW` / `ABS` | `SQRT deger` | `math_result` | Karekök, üs alma ve mutlak değer işlemleri. |
| **Matematik** | `ROUND` / `FLOOR` / `CEIL`| `FLOOR var deger` | Belirtilen değişken | Aşağı, yukarı veya en yakın sayıya yuvarlama. |
| **Matematik** | `MIN` / `MAX` | `MIN varA varB` | `math_result` | İki değerden küçük veya büyük olanı seçer. |
| **Vektör** | `VEC2_ADD` / `SUB` | `VEC2_ADD vSonuc v1 v2` | `vSonuc_x, vSonuc_y` | İki boyutlu vektör toplama ve çıkarma. |
| **Vektör** | `VEC2_MUL` | `VEC2_MUL vSonuc v1 skalar` | `vSonuc_x, vSonuc_y` | Vektörü skalar sayı ile çarpar (büyütme/küçültme). |
| **Vektör** | `VEC2_DOT` | `VEC2_DOT skalar v1 v2` | `skalar` değişkeni | İki vektörün skalar noktasal çarpımını (Dot) alır. |
| **Register** | `RLOAD` / `RMOV` | `RLOAD R0 100` / `RMOV R1 R0` | `R0..R1023` | Sıfır bellek maliyetli donanımsal register işlemleri. |
| **Register** | `RSAVE` | `RSAVE var R0` | `var` değişkeni | Register değerini normal değişkene aktarır. |
| **Register** | `RADD` / `RSUB` | `RADD R0 R1 R2` | `R0 = R1 + R2` | Register seviyesinde hızlı toplama ve çıkarma. |
| **Register** | `RMUL` / `RDIV` | `RMUL R0 R1 R2` | `R0 = R1 * R2` | Register seviyesinde hızlı çarpma ve bölme. |
| **Register** | `RPIXEL` / `RLINE` | `RLINE R0 R1 R2 R3 [c]` | Register koordinatları | Değişken çözmeden doğrudan register'dan çizim. |
| **Register** | `RGET_IND` / `RSET_IND`| `RGET_IND R0 R1` | Pointer indirection | `R0 = R[R[1]]` (Register pointer ve matris erişimi). |
| **Metin** | `STRLEN` | `STRLEN metin` | `strlen_result` | Metnin karakter uzunluğunu hesaplar. |
| **Metin** | `SUBSTRING` | `SUBSTRING metin basla uzunluk` | `substr_result` | Metnin belirli bir kısmını kesip alır. |
| **Metin** | `TOUPPER` / `TOLOWER` | `TOUPPER metin` | `toupper_result` | Metni büyük veya küçük harfe dönüştürür. |
| **Metin** | `CONCAT` | `CONCAT hedef s1 s2` | `hedef` değişkeni | İki metni birbirine ekler. |
| **Dizi** | `ARRAY` | `ARRAY diziAdi boyut [sutun]` | 1D veya 2D Dizi | PSRAM üzerinde dinamik dizi veya 2D matris tahsis eder. |
| **Dizi** | `ASET` / `AGET` | `ASET dizi index deger` | Hedef değişken | 1D dizide eleman yazar veya okur. |
| **Dizi** | `ASET2D` / `AGET2D` | `ASET2D matris sat sut val`| Hedef değişken | 2D matriste satır ve sütuna eleman yazar/okur. |
| **Dizi** | `ALEN` | `ALEN dizi hedefVar` | `hedefVar` | Dizinin toplam eleman sayısını döndürür. |
| **Akış** | `IF` / `ELSE` / `ENDIF` | `IF kosul ... ENDIF` | Mantıksal blok | Koşullu çalıştırma (Tek satır `IF cond THEN act`). |
| **Akış** | `FOR` / `NEXT` | `FOR i = 1 TO 10 [STEP 1]` | Sayaç değişkeni | Belirli sayıda tekrarlayan döngü bloğu. |
| **Akış** | `WHILE` / `WEND` | `WHILE kosul ... WEND` | Mantıksal döngü | Koşul doğru olduğu sürece dönen döngü. |
| **Akış** | `GOTO` / `GOSUB` | `GOTO :etiket` / `GOSUB :etiket`| Program akışı | Etikete koşulsuz atlar veya alt rutin çağırır (`RETURN`). |
| **Akış** | `WAIT` / `YIELD` | `WAIT milisaniye` | Zaman gecikmesi | Betiği bekletir ve FreeRTOS çekirdeğine nefes aldırır. |
| **Akış** | `EXIT` | `EXIT` | Program sonu | Betiği anında durdurur ve masaüstüne döner. |
| **Modül** | `IMPORT` / `INCLUDE` | `IMPORT "kutuphane.eyu"` | `#pragma once` | Dış betik dosyasını ana koda dahil eder (`/libs/`). |
| **Modül** | `FUNC` / `ENDFUNC` | `FUNC ad ... ENDFUNC` | Fonksiyon bloğu | Parametre alabilen ve değer döndüren fonksiyon. |
| **Modül** | `CALL` | `CALL ad [WITH a,b] [RET res]` | Dönüş değişkeni | Fonksiyonu argümanlarla çağırır ve sonucu alır. |
| **Modül** | `LOCAL` | `LOCAL x, y, z` | Yerel kapsam yığını | Fonksiyon içi değişkenleri özyinelemede (recursion) korur. |
| **Hata** | `TRY` / `THROW` / `CATCH` | `TRY ... THROW "Hata" ... CATCH` | İstisna yönetimi | Çökmeyi engelleyen yapılandırılmış hata yakalama. |
| **Giriş** | `GETMOUSE` | `GETMOUSE x y sol [sag] [teker]`| Değişkenler | Fare imleç koordinatlarını ve buton durumunu okur. |
| **Giriş** | `GETKEY` / `LASTKEY` | `GETKEY var` | Karakter değişkeni | Klavyeden basılan karakteri okur. |
| **Giriş** | `ISKEYDOWN` | `ISKEYDOWN tusKodu var` | `1` veya `0` | Belirli bir klavye tuşunun anlık basılı olma durumu. |
| **Giriş** | `GAMEPAD` / `ANALOG` | `GAMEPAD kolId buton var` | `1` veya `0` | USB/Bluetooth oyun kolu tuşlarını ve analog kollarını okur. |
| **Donanım** | `PINMODE` | `PINMODE pin OUTPUT/INPUT` | Donanım pini | GPIO pininin yönünü belirler. |
| **Donanım** | `DIGITALWRITE` / `READ` | `DIGITALWRITE pin 1/0` | `lastread` (okuma) | Dijital pini HIGH/LOW yapar veya okur. |
| **Donanım** | `ANALOGREAD` | `ANALOGREAD pin` | `lastread` (0..4095) | 12-bit dahili ADC üzerinden analog voltaj ölçer. |
| **I2C** | `I2C_BEGIN` / `SCAN` | `I2C_BEGIN [sda] [scl] [hz]` | `i2c_devices` | I2C veriyolunu başlatır ve bağlı cihazları tarar. |
| **I2C** | `I2C_WRITE` / `WRITE16`| `I2C_WRITE addr reg val` | `i2c_status` | I2C cihaz register'ına 8-bit veya 16-bit veri yazar. |
| **I2C** | `I2C_READ_S16` / `S16LE`| `I2C_READ_S16 addr reg [var]` | İşaretli 16-bit | MPU6050 (BE) ve BMP280 (LE) sensör verilerini okur. |
| **SPI** | `SPI_BEGIN` / `TRANSFER`| `SPI_TRANSFER bayt [var]` | `spi_result` | Donanımsal SPI veriyolunda veri gönderir/alır. |
| **Ses** | `TONE` / `BEEP` | `TONE frekans sure_ms` | Ses donanımı | Buzzer veya hoparlörden saf sinüs/kare ses üretir. |
| **Ses** | `PLAY` / `AUDIO` | `PLAY "/dosya.wav"` | I2S Ses Çipi | SD karttaki WAV/MP3 müzik dosyalarını çalar. |
| **Ağ** | `WIFIBEGIN` / `STATUS` | `WIFIBEGIN "SSID" "SIFRE"` | `wifistatus` | Wi-Fi ağına bağlanır ve bağlantı durumunu sorgular. |
| **Ağ** | `HTTPGET` / `HTTPPOST` | `HTTPGET "http://api.io/data"`| `http_result` | Web servislerine GET veya POST istekleri atar. |
| **Ağ** | `JSONPARSE` / `JSONGET` | `JSONGET "sicaklik" var` | Hedef değişken | JSON yanıtlarını ayrıştırır ve verileri çeker. |
| **Dosya** | `FILEREAD` / `FILEWRITE`| `FILEWRITE "/log.txt" veri` | SD Kart Dosyası | SD karta dosya yazar veya okur. |
| **Dosya** | `FILEAPPEND` / `FILESIZE`| `FILEAPPEND "/log.txt" veri` | SD Kart / Boyut | Dosyanın sonuna ekleme yapar veya boyutunu alır. |
| **UI** | `BUTTON` | `BUTTON x y w h "Metin"` | `button_click` (1/0) | Tıklanabilir buton çizer ve fare etkileşimini dinler. |
| **UI** | `PROGRESSBAR` | `PROGRESSBAR x y w yuzde` | Ekran çıktısı | Grafiksel ilerleme çubuğu çizer. |
| **IPC** | `IPC` | `IPC "anahtar" "deger"` | Küresel durum | Arka plan betikleri veya diğer süreçlerle veri paylaşır. |

---

## 4. Ekran ve VGA Grafik Komutları

Eyudio OS, 400x300 çözünürlükte, 8-bit (R3G3B2) veya 16-bit renk derinliğinde, donanım DMA destekli çift tamponlu (double buffering) bir ekran mimarisine sahiptir.

> [!IMPORTANT]
> **Çift Tampon Prensibi (Double Buffering):**  
> Ekrana çizdiğiniz hiçbir şey `SHOW` komutunu çağırmadığınız sürece ekranda görünmez! Tüm çizimler önce görünmeyen arka tampona (backbuffer) yapılır. Hazır olduğunda tek bir `SHOW` komutuyla görüntü ön tampona (frontbuffer) aktarılır. Bu sayede ekranda asla titreme (flicker) veya yırtılma olmaz.

### `CLS` / `CLEAR`
* **Ne İşe Yarar:** Tüm ekranı mikrosaniyeler içinde temizler.
* **Sözdizimi:** `CLS` veya `CLS <renk>` veya `CLEAR <renk>`
* **Örnek:**
  ```basic
  CLS            # Varsayılan arka plan rengiyle temizler
  CLEAR 0x0000   # Ekranı tamamen siyah yapar
  CLS 0x0810     # Koyu lacivert ile temizler
  ```

### `SHOW`
* **Ne İşe Yarar:** Arka tamponda hazırlanan kareyi ekrana basar.
* **Sözdizimi:** `SHOW`
* **Örnek:**
  ```basic
  FASTFILL 10 10 100 100 0x07E0   # Yeşil kare çiz (henüz görünmez)
  SHOW                             # Şimdi ekranda parlar!
  ```

### `FASTFILL` / `RECT` ve `DRAWRECT`
* **Ne İşe Yarar:** `FASTFILL` (veya `RECT`) içi dolu dikdörtgen çizer; `DRAWRECT` ise içi boş çerçeve çizer.
* **Sözdizimi:**  
  `FASTFILL x y genislik yukseklik [renk]`  
  `DRAWRECT x y genislik yukseklik [renk]`
* **Örnek:**
  ```basic
  # 50,50 noktasında 200x100 boyutunda içi kırmızı, çerçevesi beyaz kutu:
  FASTFILL 50 50 200 100 0xF800
  DRAWRECT 50 50 200 100 0xFFFF
  SHOW
  ```

### `SHADOW` (Donanımsal %50 Saydam Gölge)
* **Ne İşe Yarar:** Belirtilen alanın arkasında kalan tüm piksellerin parlaklığını donanımsal SIMD bit maskelemesiyle yarı yarıya düşürür. Gerçek bir füme akrilik cam veya damla gölge efekti üretir.
* **Sözdizimi:** `SHADOW x y genislik yukseklik`
* **Örnek:**
  ```basic
  # Renkli arka plan üzerine cam pencere:
  LINE 0 0 400 300 0x07FF
  SHADOW 40 40 320 220       # Çizgilerin üzerine yarı saydam cam iner
  DRAWRECT 40 40 320 220 0xFFFF
  SHOW
  ```

### `CIRCLE` ve `FILLCIRCLE`
* **Ne İşe Yarar:** İçi boş çember (`CIRCLE`) veya içi dolu daire (`FILLCIRCLE`) çizer.
* **Sözdizimi:**  
  `CIRCLE x y yaricap [renk]`  
  `FILLCIRCLE x y yaricap [renk]`
* **Örnek:**
  ```basic
  FILLCIRCLE 200 150 40 0xFDE0   # Sarı dolu güneş
  CIRCLE 200 150 45 0xFFE0       # Güneşin etrafına parlak halka
  SHOW
  ```

### `LINE` ve `PIXEL`
* **Ne İşe Yarar:** İki nokta arasına çizgi (`LINE`) veya tek bir noktaya piksel (`PIXEL`) çizer.
* **Sözdizimi:**  
  `LINE x1 y1 x2 y2 [renk]`  
  `PIXEL x y [renk]`

### `LOADSPRITE` ve `DRAWSPRITE` / `FASTSPRITE`
* **Ne İşe Yarar:** SD karttaki 8-bit BMP görselini bellek havuzuna (0..15 ID) yükler ve doğrudan DMA transferiyle saniyede 60+ kare hızında ekrana basar.
* **Sözdizimi:**  
  `LOADSPRITE id "dosya_yolu.bmp"`  
  `DRAWSPRITE id x y`
* **Örnek:**
  ```basic
  LOADSPRITE 0 "/sprites/player.bmp"
  DRAWSPRITE 0 120 80
  SHOW
  ```

### `CURSOR` / `SHOWCURSOR` / `HIDECURSOR`
* **Ne İşe Yarar:** `SHOW` çağrıldığında farenin donanımsal imlecinin çizilip çizilmeyeceğini belirler.
* **Sözdizimi:** `CURSOR 0` (Gizle) veya `CURSOR 1` (Göster)

---

## 5. Renk Sistemi ve Paletler

EyuScript renkleri iki farklı formatta kabul eder:
1. **RGB Desimal Formatı:** `r g b` (0..255 arası üç değer).
2. **16-Bit HEX / Sayısal Formatı:** `0xRRGGBB` veya `0xRGB` (Örn: `0xF800` Kırmızı, `0x07E0` Yeşil, `0x001F` Mavi).

```basic
SETCOLOR 0 255 120      # Canlı neon yeşili
SETBGCOLOR 10 15 25     # Koyu uzay mavisi arka plan
SETTEXTCOLOR 255 255 0  # Sarı yazı rengi
```

---

## 6. Konsol, Metin ve Font İşlemleri

EyuScript, ekranı 50 sütun ve 25 satırlık bir karakter terminali olarak da kullanabilir (8x12 piksel GLCD gridi).

### `PRINT` ve `PRINTLN`
* **Ne İşe Yarar:** Ekrana metin basar. `PRINTLN` bitiminde alt satıra geçer.
* **Örnek:**
  ```basic
  SETCURSOR 2 4
  PRINT "Kullanici Adi: "
  SETCOLOR 0 255 220
  PRINTLN "Admin"
  SHOW
  ```

### Metin İçi Değişken Genişletme (`"{var}"`):
Çift tırnak içinde `{degisken_adi}` yazarak değişkenin değerini doğrudan cümlenin içine gömebilirsiniz:
```basic
skor = 4500
PRINTLN "Tebrikler! Toplam Puaniniz: {skor}"
```

### `SETCURSOR sutun satir`
* **Ne İşe Yarar:** Karakter gridinde yazının başlayacağı sütun (0..49) ve satırı (0..24) ayarlar.

---

## 7. Değişkenler, İfadeler ve Aritmetik

EyuScript, gelişmiş **Shunting-Yard** algoritması sayesinde parantezli, işlem öncelikli (`*`, `/`, `+`, `-`, `%`) matematiksel ifadeleri doğrudan çözer.

### Değişken Tanımlama ve Atama:
```basic
# İki yazım şekli de tamamen geçerlidir:
SET hiz = 120
mesafe = (hiz * 2.5) + 15
tam_sayi = 45
ondalikli = 3.14159
mesaj = "Merhaba Eyudio!"
```

### Yerinde Aritmetik (In-Place Hızlı İşlemler):
```basic
puan = 100
ADD puan 50     # puan = 150
SUB puan 20     # puan = 130
MUL puan 2      # puan = 260
DIV puan 4      # puan = 65
MOD puan 10     # puan = 5
INC puan        # puan = 6 (1 artırır)
DEC puan        # puan = 5 (1 azaltır)
TOINT ondalikli # 3.14159 -> 3 yapar
```

---

## 8. Matematik, Trigonometri ve 2D Vektör Motoru

Oyun fiziği, parçacık efektleri ve 3D projeksiyonlar için tam teşekküllü matematik ve vektör komutları mevcuttur:

### Trigonometri ve Fonksiyonlar:
```basic
rad = 1.57079      # 90 derece
SIN rad            # Sonuç math_result içine yazılır
sin_degeri = math_result

COS rad
cos_degeri = math_result

RANDOM 1 100       # 1 ile 100 arasında rastgele sayı üretir
rastgele = math_result

SQRT 144           # math_result = 12
POW 2 8            # math_result = 256
ABS -50            # math_result = 50
```

### 2D Vektör Motoru:
Her vektör bellekte `<ad>_x` ve `<ad>_y` olarak iki bileşenden oluşur:
```basic
# v1 ve v2 vektörlerini tanımla
va_x = 10.0
va_y = 20.0
vb_x = 5.0
vb_y = 2.0

# 1. Vektör Toplama: vc = va + vb (vc_x=15, vc_y=22)
VEC2_ADD vc va vb

# 2. Vektör Çarpma (Büyütme): vd = va * 1.5
VEC2_MUL vd va 1.5

# 3. Noktasal Çarpım (Dot Product): dot = (10*5) + (20*2) = 90
VEC2_DOT vdot va vb
```

---

## 9. TURBO Donanım Register'ları ve Pointer İndirection (R0..R1023)

Büyük döngülerde veya saniyede yüz binlerce işlem gerektiren durumlarda string değişken arama maliyetini sıfıra indirmek için **256 Adet Donanım Register'ı** sunulur:
* `R0 .. R63`: Dahili ultra hızlı SRAM üzerindedir.
* `R64 .. R1023`: Harici PSRAM üzerindedir.

```basic
RLOAD R0 100        # R0 = 100
RLOAD R1 25         # R1 = 25
RADD R2 R0 R1       # R2 = R0 + R1 = 125 (0.01 mikro-saniye!)
RMUL R3 R2 R1       # R3 = 125 * 25

# Register üzerinden doğrudan donanım çizimi:
RLOAD R10 50        # X1
RLOAD R11 60        # Y1
RLOAD R12 200       # X2
RLOAD R13 180       # Y2
RLINE R10 R11 R12 R13 0x07E0   # Doğrudan register koordinatlarıyla çizgi çizer!

# Pointer Indirection (İşaretçi Mantığı):
RLOAD R50 70        # R50 = 70 (İşaret edilen adres)
RLOAD R51 999       # Yazılacak değer
RSET_IND R51 R50    # R[70] = 999 (R50'nin gösterdiği register'a yazar!)
RGET_IND R52 R50    # R52 = R[70] (R50'nin gösterdiği register'ı okur -> 999)
```

---

## 10. Metin (String) Havuzu ve Karakter Analizi

```basic
ad = "Eyudio"
soyad = "OS"

# 1. Metin Birleştirme
CONCAT tam_ad ad soyad     # tam_ad = "EyudioOS"

# 2. Uzunluk Bulma
STRLEN tam_ad              # strlen_result = 8

# 3. Parça Kesme (Substring: başlangıç_indeksi, uzunluk)
SUBSTRING tam_ad 0 3       # substr_result = "Eyu"

# 4. Büyük/Küçük Harfe Çevirme
TOUPPER tam_ad             # toupper_result = "EYUDIOOS"
TOLOWER tam_ad             # tolower_result = "eyudioos"
```

---

## 11. Dinamik Bellek ve PSRAM Dizileri (1D & 2D Matrisler)

ESP32-S3'ün 8 MB PSRAM'ini kullanarak binlerce elemandan oluşan 1 boyutlu listeler ve 2 boyutlu harita/tablo matrisleri oluşturabilirsiniz.

```basic
# 1 Boyutlu 1024 Elemanlı Dizi
ARRAY skorlar 1024
ASET skorlar 0 9500        # skorlar[0] = 9500
ASET skorlar 1 8200        # skorlar[1] = 8200
AGET ilk_skor skorlar 0    # ilk_skor = 9500
ALEN skorlar toplam_boyut  # toplam_boyut = 1024

# 2 Boyutlu Matris (256 Satır, 16 Sütun)
ARRAY oyunHaritasi 256 16
ASET2D oyunHaritasi 10 5 42      # oyunHaritasi[10][5] = 42
AGET2D karo oyunHaritasi 10 5     # karo = 42
```

---

## 12. Akış Kontrolü, Koşullar ve Döngüler

### `IF` / `ELSEIF` / `ELSE` / `ENDIF`
```basic
IF can > 50
  PRINTLN "Durum: Saglikli"
ELSEIF can > 20
  PRINTLN "Durum: Yarali"
ELSE
  PRINTLN "Durum: Kritik!"
ENDIF

# Tek Satırlık Hızlı IF (Single-Line):
IF mLeft == 1 THEN GOTO :tiklandi
```

### `FOR` / `NEXT` Döngüsü
```basic
FOR i = 1 TO 10 STEP 2
  PRINTLN "Adim: {i}"
NEXT i
```

### `WHILE` / `WEND` Döngüsü
```basic
sayac = 0
WHILE sayac < 100
  INC sayac
  WAIT 10
WEND
```

### `GOTO`, `GOSUB` ve `RETURN`
```basic
GOSUB :ses_cal
GOTO :anamenu

:ses_cal
TONE 880 50
RETURN
```

---

## 13. Modüler Fonksiyonlar, Yerel Kapsam ve Kütüphaneler

EyuScript, profesyonel kütüphane geliştirme için `IMPORT`, `FUNC`, `CALL`, `LOCAL` ve `RETURN` mekanizmalarını tam olarak destekler.

### Kütüphane Dahil Etme (`IMPORT` / `INCLUDE`):
```basic
# Dosya çalışma dizininde yoksa otomatik olarak /libs/ klasörünü tarar.
# #pragma once çift dahil etme koruması aktiftir.
IMPORT "ssd1306.eyu"
IMPORT "vgamark.eyu"
```

### Parametreli ve Dönüş Değerli Fonksiyon Tanımlama:
Argümanlar fonksiyon içinde sırasıyla `arg0`, `arg1`, `arg2`... olarak alınır.
```basic
FUNC topla_ve_carp
  LOCAL a, b, c, sonuc
  a = arg0
  b = arg1
  c = arg2
  sonuc = (a + b) * c
  RETURN sonuc
ENDFUNC

# Fonksiyonu Çağırma:
CALL topla_ve_carp WITH 5, 10, 2 RET hesap
PRINTLN "Hesaplanan: {hesap}"   # Çıktı: 30
```

> [!TIP]
> **`LOCAL` Neden Önemlidir?**  
> `LOCAL x, y` komutu, o fonksiyondaki `x` ve `y` değişkenlerini özel bir yığına kaydeder. Fonksiyon özyinelemeli olarak (recursive) kendisini tekrar çağırsa dahi değişkenlerin önceki karedeki değerleri bozulmaz (`unwind` edilir).

---

## 14. Yapılandırılmış Hata Yakalama (TRY / THROW / CATCH)

Sanal makinenin çökmesini engelleyen modern `TRY / CATCH` bloğu:

```basic
TRY
  dosya = "/olmayan_dosya.dat"
  FILEREAD dosya
  IF fileread_result == ""
    THROW "DOSYA_BULUNAMADI"
  ENDIF
CATCH
  PRINTLN "Bir hata yakalandi, sistem calismaya devam ediyor!"
ENDTRY
```

---

## 15. Donanım Giriş/Çıkış (GPIO & Analog ADC)

ESP32-S3'ün fiziki pinlerini doğrudan kontrol edin:

```basic
# LED Yakıp Söndürme
PINMODE 2 OUTPUT
DIGITALWRITE 2 1     # Pini HIGH yap (LED Yandı)
WAIT 500
DIGITALWRITE 2 0     # Pini LOW yap (LED Söndü)

# Buton Okuma
PINMODE 4 INPUT
DIGITALREAD 4
buton_durumu = lastread   # 1 veya 0

# Potansiyometre / Analog Sensör Okuma
ANALOGREAD 1         # GPIO 1 üzerindeki 12-bit ADC'yi oku
voltaj = lastread    # 0 ile 4095 arası değer döner
```

---

## 16. Evrensel I2C ve SPI Veriyolu İletişimi

OLED ekranlar, jiroskoplar, ivmeölçerler ve sensörlerle iletişim kurmak için donanımsal I2C ve SPI desteği:

### I2C Veriyolu (Örn: MPU-6050 & SSD1306):
```basic
# 1. Veriyolunu Başlat (SDA: GPIO 8, SCL: GPIO 9 @ 400kHz Fast Mode)
I2C_BEGIN 8 9 400000

# 2. Bağlı Cihazları Tara
I2C_SCAN cihaz_listesi
PRINTLN "Bulunan Cihazlar: {cihaz_listesi}"

# 3. Register'a Byte Yaz (MPU-6050 Uyandırma: Addr 0x68, Reg 0x6B, Val 0)
I2C_WRITE 0x68 0x6B 0

# 4. İşaretli 16-bit Big-Endian Oku (İvme X Ekseni: Reg 0x3B)
I2C_READ_S16 0x68 0x3B ivme_x
PRINTLN "X Ekseni: {ivme_x}"
```

### SPI Veriyolu (İzole HSPI):
```basic
SPI_BEGIN 12 13 11 10000000   # SCK, MISO, MOSI @ 10MHz
SPI_SELECT 10                 # CS pini LOW (İletim başladı)
SPI_TRANSFER 0x9F gelen_veri  # Flash ID sorgula
SPI_DESELECT 10               # CS pini HIGH (İletim bitti)
```

---

## 17. Kullanıcı Girişleri (Fare, Klavye, Oyun Kolu)

### USB ve Bluetooth Fare (`GETMOUSE`):
```basic
WHILE 1
  GETMOUSE mx my mLeft mRight mWheel
  IF mLeft == 1
    # Sol tıklandığı yere daire çiz
    FILLCIRCLE mx my 5 0x07E0
    SHOW
  ENDIF
  WAIT 20
WEND
```

### Klavye Okuma:
```basic
GETKEY tus
IF tus != ""
  PRINTLN "Basilan Tus: {tus}"
ENDIF

# Belirli Bir Tuşun Basılı Olma Durumu (Örn: W tusu / HID 26)
ISKEYDOWN 26 basili_mi
IF basili_mi == 1
  PRINTLN "W tusuna basiliyor (Yukari Yurume)!"
ENDIF
```

---

## 18. Ses ve Müzik Motoru (Buzzer & I2S Audio)

```basic
# Frekans ve Süre (Hz, milisaniye) ile Melodi:
TONE 440 100    # La (A4)
WAIT 120
TONE 880 150    # La (A5)

# SD Karttan Arka Planda WAV/MP3 Müzik Çalma:
AUDIO VOLUME 85
PLAY "/music/chiptune.mp3"
```

---

## 19. Ağ, İnternet ve IoT (WiFi, HTTP, WebSockets, UDP)

```basic
# 1. Wi-Fi Bağlantısı
WIFIBEGIN "Ev_Interneti" "super_guvenli_sifre"
WHILE wifistatus != "connected"
  WAIT 500
WEND
GETIP ip_adresimiz
PRINTLN "Baglandi! IP: {ip_adresimiz}"

# 2. REST API / HTTP GET İsteği
HTTPGET "http://worldtimeapi.org/api/timezone/Europe/Istanbul.json"
JSONPARSE http_result
JSONGET "datetime" simdiki_zaman
PRINTLN "Istanbul Saati: {simdiki_zaman}"

# 3. Gerçek Zamanlı UDP Telemetri / IoT Gönderimi
UDPBEGIN 8888
UDPSEND "192.168.1.100" 8888 "SICAKLIK:24.5C"
```

---

## 20. SD Kart ve Dosya Sistemi

```basic
# Dosya Yazma (Mevcutsa Üzerine Yazar)
FILEWRITE "/oyun_kayit.dat" "SKOR=4500\nLEVEL=3\n"

# Dosya Sonuna Ekleme (Append)
FILEAPPEND "/oyun_kayit.dat" "TARIH=2026-11-30\n"

# Dosya Okuma
FILEREAD "/oyun_kayit.dat"
icerik = fileread_result
PRINTLN "Kayitli Veri:\n{icerik}"

# Boyut Öğrenme
FILESIZE "/oyun_kayit.dat"
bayt_boyutu = filesize_result
```

---

## 21. Hazır Grafik Arayüz (UI) Bileşenleri

### `BUTTON` (Otomatik Tıklanabilir Buton Kontrolü):
```basic
# X, Y, Genişlik, Yükseklik, Başlık
BUTTON 100 80 120 30 "BASLAT"
IF button_click == 1
  TONE 1000 50
  PRINTLN "BASLAT Butonuna tiklandi!"
ENDIF
```

### `PROGRESSBAR` (İlerleme Çubuğu):
```basic
# X, Y, Genişlik, Yüzde (0..100)
FOR yuzde = 0 TO 100
  PROGRESSBAR 50 200 300 yuzde
  SHOW
  WAIT 30
NEXT yuzde
```

---

## 22. Süreçler Arası İletişim (IPC) ve Arka Plan Servisleri

Bir betiği arka planda çalıştırmak için Esdos konsolunda `runbg servis.eyu` komutu verilir. Ön plandaki oyun veya uygulama arka plandaki bu servisle `IPC` üzerinden konuşur:

```basic
# Ana Betik:
IPC "robot_hiz" "250"
IPC "far_durumu" "1"

# Arka Plan Servisi (servis.eyu):
WHILE 1
  hiz = {robot_hiz}
  IF hiz > 200
    DIGITALWRITE 5 1   # Hız uyarı LED'ini yak
  ENDIF
  WAIT 100
WEND
```

---

## 23. Uygulamalı Örnek Projeler

### Örnek 1: Çift Tamponlu Zıplayan Top Animasyonu (Flicker-Free VGA)
```basic
# ============================================================
# Zıplayan Neon Top Demosu
# ============================================================
CURSOR 0
GETSCREEN sw sh

x = 200.0
y = 150.0
vx = 3.5
vy = 2.5
yaricap = 15

WHILE 1
  # 1. Pozisyonu Güncelle
  x = x + vx
  y = y + vy

  # 2. Duvarlardan Sekme Kontrolü
  IF x <= yaricap THEN vx = -vx
  IF x >= sw - yaricap THEN vx = -vx
  IF y <= yaricap THEN vy = -vy
  IF y >= sh - yaricap THEN vy = -vy

  # 3. Arka Tampona Çiz
  CLS 0x0810                          # Koyu lacivert zemin
  SHADOW 0 0 sw 30                    # Üst başlık cam efekti
  SETCURSOR 2 1
  SETCOLOR 0 255 220
  PRINTLN "EYUDIO OS - 60 FPS VGA DOUBLE BUFFER DEMO"

  FILLCIRCLE x y yaricap 0xFDE0       # Sarı parlayan top
  CIRCLE x y yaricap 0xFFFF           # Beyaz dış çerçeve

  # 4. Kareyi Göster
  SHOW
  WAIT 16                             # ~60 FPS kilidi
WEND
```

### Örnek 2: I2C Sensör Okuyucu ve Canlı Grafik Çizici
```basic
# ============================================================
# Canlı Telemetri Paneli
# ============================================================
CLS 0x0000
I2C_BEGIN 8 9 400000
I2C_WRITE 0x68 0x6B 0                 # MPU6050 Uyandır

prevY = 150
x = 0

WHILE 1
  I2C_READ_S16 0x68 0x3B ham_ax       # X ekseni ivmesi
  curY = 150 + (ham_ax / 250)         # Ekrana ölçekle

  IF x > 0
    LINE (x - 2) prevY x curY 0x07E0  # Yeşil grafik çizgisi
  ENDIF

  prevY = curY
  x = x + 2

  IF x >= 400
    x = 0                             # Ekran sonuna gelince sıfırla
    CLS 0x0000
  ENDIF

  SHOW
  WAIT 20
WEND
```

---
*Eyudio OS Geliştirici Ekibi tarafından sevgiyle hazırlanmıştır.* 🚀
