#include "EyuFS.h"
#include "LogService.h"

extern bool sdCardPresent;
extern bool usbPresent;

// Define the global instance
EyuFSClass EyuFS;

// EyuFile Implementation
EyuFile::EyuFile() : _isUsb(false) {}

EyuFile::EyuFile(fs::File sdFile) : _sdFile(sdFile), _isUsb(false) {}

EyuFile::EyuFile(CH375::CH375FileImpl usbFile) : _usbFile(usbFile), _isUsb(true) {}

int EyuFile::read() {
    if (_isUsb) return _usbFile.read();
    int res = _sdFile.read();
    if (res == -1 && _sdFile.available()) {
        // Okuma hatası aldık - 3 defa micro-retry yap
        for (int retry = 0; retry < 3; retry++) {
            vTaskDelay(pdMS_TO_TICKS(2));
            res = _sdFile.read();
            if (res != -1) break;
        }
    }
    return res;
}

int EyuFile::read(uint8_t* buf, size_t size) {
    if (_isUsb) return _usbFile.read(buf, size);
    int readBytes = _sdFile.read(buf, size);
    if (readBytes <= 0 && size > 0 && _sdFile.available()) {
        // Okuma hatası aldık - 3 defa retry yap
        for (int retry = 0; retry < 3; retry++) {
            vTaskDelay(pdMS_TO_TICKS(2));
            readBytes = _sdFile.read(buf, size);
            if (readBytes > 0) break;
        }
    }
    return readBytes;
}

size_t EyuFile::write(uint8_t val) {
    if (_isUsb) return _usbFile.write(val);
    size_t written = _sdFile.write(val);
    if (written == 0) {
        // Yazma hatası / timeout - 3 defa retry yap
        for (int retry = 0; retry < 3; retry++) {
            vTaskDelay(pdMS_TO_TICKS(5));
            written = _sdFile.write(val);
            if (written > 0) break;
        }
    }
    return written;
}

size_t EyuFile::write(const uint8_t* buf, size_t size) {
    if (_isUsb) return _usbFile.write(buf, size);
    size_t written = _sdFile.write(buf, size);
    if (written < size && size > 0) {
        // Eksik / hatalı blok yazma - kalan kısmı yeniden dene (max 3 kere)
        for (int retry = 0; retry < 3; retry++) {
            vTaskDelay(pdMS_TO_TICKS(5));
            size_t extra = _sdFile.write(buf + written, size - written);
            written += extra;
            if (written >= size) break;
        }
    }
    return written;
}

int EyuFile::available() {
    if (_isUsb) return _usbFile.available();
    return _sdFile.available();
}

int EyuFile::peek() {
    if (_isUsb) return _usbFile.peek();
    return _sdFile.peek();
}

void EyuFile::flush() {
    if (!_isUsb) _sdFile.flush();
}

bool EyuFile::seek(uint32_t pos, SeekMode mode) {
    if (_isUsb) {
        uint32_t target = pos;
        if (mode == SeekEnd) {
            target = _usbFile.size() - pos;
        } else if (mode == SeekCur) {
            target = _usbFile.position() + pos;
        }
        return _usbFile.seek(target);
    }
    return _sdFile.seek(pos, mode);
}

uint32_t EyuFile::position() const {
    if (_isUsb) return _usbFile.position();
    return _sdFile.position();
}

uint32_t EyuFile::size() const {
    if (_isUsb) return _usbFile.size();
    return _sdFile.size();
}

void EyuFile::close() {
    if (_isUsb) {
        _usbFile.close();
    } else {
        _sdFile.close();
    }
}

bool EyuFile::isDirectory() {
    if (_isUsb) return _usbFile.isDirectory();
    return _sdFile.isDirectory();
}

EyuFile EyuFile::openNextFile(const char* mode) {
    if (_isUsb) {
        CH375::FileInfo info;
        if (_usbFile.openNextFile(info)) {
            String fullPath = _usbFile.path();
            if (!fullPath.endsWith("/")) fullPath += "/";
            fullPath += String(info.name);
            CH375::CH375FileImpl entry(fullPath, info.isDir, info.size);
            return EyuFile(entry);
        }
        return EyuFile();
    }
    return EyuFile(_sdFile.openNextFile(mode));
}

void EyuFile::rewindDirectory() {
    if (_isUsb) {
        _usbFile.rewindDirectory();
    } else {
        _sdFile.rewindDirectory();
    }
}

String EyuFile::name() const {
    if (_isUsb) return _usbFile.path();
    return _sdFile.name();
}


// EyuFSClass Implementation
extern bool sdCardPresent;
extern bool usbPresent;

bool EyuFSClass::begin(int csPin, SPIClass &spi, uint32_t frequency) {
    isSDMMC = false;
    activeFreq = frequency;
    if (SD.begin(csPin, spi, frequency)) {
        sdCardPresent = true;
        return true;
    }
    sdCardPresent = false;
    return false;
}

bool EyuFSClass::beginSDMMC(bool mode1bit, int clkPin, int cmdPin, int d0Pin, int d1Pin, int d2Pin, int d3Pin, uint32_t frequency) {
    isSDMMC = true;
    activeFreq = frequency;

    if (mode1bit) {
        // SDMMC 1-Bit Modunda Dahili Pull-Up Dirençlerini Aktifleştir
        if (clkPin >= 0) pinMode(clkPin, INPUT_PULLUP);
        if (cmdPin >= 0) pinMode(cmdPin, INPUT_PULLUP);
        if (d0Pin >= 0)  pinMode(d0Pin,  INPUT_PULLUP);
        if (d3Pin >= 0)  pinMode(d3Pin,  INPUT_PULLUP);

        if (!SD_MMC.setPins(clkPin, cmdPin, d0Pin)) {
            logCat(LOG_SD, "1-Bit pin ayarlama basarisiz!");
        }
        if (SD_MMC.begin("/sdcard", true, false, frequency / 1000, 5)) {
            sdCardPresent = true;
            return true;
        }
    } else {
        if (!SD_MMC.setPins(clkPin, cmdPin, d0Pin, d1Pin, d2Pin, d3Pin)) {
            logCat(LOG_SD, "4-Bit pin ayarlama basarisiz!");
        }
        if (SD_MMC.begin("/sdcard", false, false, frequency / 1000, 5)) {
            sdCardPresent = true;
            return true;
        }
    }
    
    sdCardPresent = false;
    return false;
}

static bool isUsbTarget(const String& path) {
    return path.startsWith("usb:/") || path.startsWith("usb:") || 
           path.startsWith("u:/")   || path.startsWith("u:");
}

static String toUsbPath(const String& path) {
    String p = path;
    if (p.startsWith("usb:/")) p = p.substring(4);
    else if (p.startsWith("usb:")) p = "/" + p.substring(4);
    else if (p.startsWith("u:/")) p = p.substring(2);
    else if (p.startsWith("u:")) p = "/" + p.substring(2);
    if (!p.startsWith("/")) p = "/" + p;
    return p;
}

EyuFile EyuFSClass::open(const String& path, const char* mode) {
    if (isUsbTarget(path) && usbPresent) {
        bool forWrite = (strchr(mode, 'w') != nullptr || strchr(mode, 'a') != nullptr);
        CH375::OpenMode om = forWrite ? CH375::WRITE_ONLY : CH375::READ_ONLY;
        CH375::CH375FileImpl file = CH375FS.open(toUsbPath(path), om);
        return EyuFile(file);
    }
    if (sdCardPresent) {
        if (isSDMMC) return EyuFile(SD_MMC.open(path, mode));
        return EyuFile(SD.open(path, mode));
    }
    if (usbPresent) {
        bool forWrite = (strchr(mode, 'w') != nullptr || strchr(mode, 'a') != nullptr);
        CH375::OpenMode om = CH375::READ_ONLY;
        if (forWrite) {
            om = CH375::WRITE_ONLY;
        }
        CH375::CH375FileImpl file = CH375FS.open(path, om);
        return EyuFile(file);
    }
    return EyuFile();
}

EyuFile EyuFSClass::open(const char* path, const char* mode) {
    return open(String(path), mode);
}

bool EyuFSClass::exists(const String& path) {
    if (isUsbTarget(path) && usbPresent) return CH375FS.exists(toUsbPath(path));
    if (sdCardPresent) {
        if (isSDMMC) return SD_MMC.exists(path);
        return SD.exists(path);
    }
    if (usbPresent) return CH375FS.exists(path);
    return false;
}

bool EyuFSClass::remove(const String& path) {
    if (isUsbTarget(path) && usbPresent) return CH375FS.remove(toUsbPath(path));
    if (sdCardPresent) {
        if (isSDMMC) return SD_MMC.remove(path);
        return SD.remove(path);
    }
    if (usbPresent) return CH375FS.remove(path);
    return false;
}

bool EyuFSClass::rename(const String& src, const String& dst) {
    if (isUsbTarget(src) && isUsbTarget(dst) && usbPresent) {
        return CH375FS.rename(toUsbPath(src), toUsbPath(dst));
    }
    if (sdCardPresent) {
        if (isSDMMC) return SD_MMC.rename(src, dst);
        return SD.rename(src, dst);
    }
    if (usbPresent) return CH375FS.rename(src, dst);
    return false;
}

bool EyuFSClass::mkdir(const String& path) {
    if (isUsbTarget(path) && usbPresent) return CH375FS.mkdir(toUsbPath(path));
    if (sdCardPresent) {
        if (isSDMMC) return SD_MMC.mkdir(path);
        return SD.mkdir(path);
    }
    if (usbPresent) return CH375FS.mkdir(path);
    return false;
}

bool EyuFSClass::rmdir(const String& path) {
    if (isUsbTarget(path) && usbPresent) return CH375FS.rmdir(toUsbPath(path));
    if (sdCardPresent) {
        if (isSDMMC) return SD_MMC.rmdir(path);
        return SD.rmdir(path);
    }
    if (usbPresent) return CH375FS.rmdir(path);
    return false;
}

uint64_t EyuFSClass::totalBytes() {
    if (sdCardPresent) {
        if (isSDMMC) return SD_MMC.totalBytes();
        return SD.totalBytes();
    }
    if (usbPresent) return CH375FS.totalBytes();
    return 0;
}

uint64_t EyuFSClass::usedBytes() {
    if (sdCardPresent) {
        if (isSDMMC) return SD_MMC.usedBytes();
        return SD.usedBytes();
    }
    if (usbPresent) return CH375FS.usedBytes();
    return 0;
}

SDInfoStruct EyuFSClass::getSDInfo() {
    SDInfoStruct info;
    info.totalBytes = totalBytes();
    info.usedBytes = usedBytes();
    info.freeBytes = (info.totalBytes > info.usedBytes) ? (info.totalBytes - info.usedBytes) : 0;
    info.frequencyHz = activeFreq;
    info.sectorSize = 512;

    if (sdCardPresent) {
        if (isSDMMC) {
            uint8_t cType = SD_MMC.cardType();
            if (cType == CARD_SD) info.cardType = "SDSC";
            else if (cType == CARD_SDHC) info.cardType = "SDHC/SDXC";
            else if (cType == CARD_MMC) info.cardType = "MMC";
            else info.cardType = "Bilinmiyor";
            
            // Check if 1-bit or 4-bit MMC
            extern int sdMode;
            if (sdMode == 1) info.mode = "SDMMC 1-Bit";
            else if (sdMode == 2) info.mode = "SDMMC 4-Bit";
            else info.mode = "SDMMC";
        } else {
            uint8_t cType = SD.cardType();
            if (cType == CARD_SD) info.cardType = "SDSC";
            else if (cType == CARD_SDHC) info.cardType = "SDHC/SDXC";
            else if (cType == CARD_MMC) info.cardType = "MMC";
            else info.cardType = "Bilinmiyor";
            info.mode = "SPI";
        }
    } else if (usbPresent) {
        info.mode = "USB Host (CH375)";
        info.cardType = "USB Disk";
    } else {
        info.mode = "Yok";
        info.cardType = "Yok";
    }

    return info;
}
