#include "CH375Driver.h"
#include <HardwareSerial.h>
#include "LogService.h"

#if defined(ESP32)
static HardwareSerial CH375_UART(2);
#else
#define CH375_UART Serial1
#endif

CH375::CH375FSClass CH375FS;

namespace CH375 {

    // --------------------------------------------------------------------------
    // Low-Level Protocol Helpers (0x57 0xAB Prefix)
    // --------------------------------------------------------------------------
    static void clearUart() {
        while (CH375_UART.available()) {
            CH375_UART.read();
        }
    }

    static void sendCommand(uint8_t cmd) {
        CH375_UART.write(CMD_HEADER_BYTE1);
        delayMicroseconds(5);
        CH375_UART.write(CMD_HEADER_BYTE2);
        delayMicroseconds(5);
        CH375_UART.write(cmd);
        delayMicroseconds(10);
    }

    static void sendData(uint8_t data) {
        CH375_UART.write(data);
        delayMicroseconds(5);
    }

    static int readByte(unsigned long timeoutMs = 600) {
        unsigned long start = millis();
        while (!CH375_UART.available()) {
            if (millis() - start > timeoutMs) return -1;
            delay(1);
        }
        return CH375_UART.read();
    }

    static uint8_t queryStatus(unsigned long timeoutMs = 3000) {
        unsigned long start = millis();
        while (millis() - start < timeoutMs) {
            sendCommand(CMD_GET_STATUS);
            int st = readByte(150);
            if (st >= 0) return (uint8_t)st;
            delay(15);
        }
        return 0xFF; // Timeout
    }

    static String formatFatPath(const String& path) {
        String p = path;
        p.trim();
        if (!p.startsWith("/")) p = "/" + p;
        p.toUpperCase();
        return p;
    }

    // --------------------------------------------------------------------------
    // CH375FileImpl Implementation
    // --------------------------------------------------------------------------
    CH375FileImpl::CH375FileImpl() 
        : _pos(0), _size(0), _isDir(false), _isOpen(false), _writeMode(false), _enumStarted(false) {}

    CH375FileImpl::CH375FileImpl(const String& path, bool isDir, uint32_t size, bool writeMode) 
        : _path(path), _pos(0), _size(size), _isDir(isDir), _isOpen(true), _writeMode(writeMode), _enumStarted(false) {}

    int CH375FileImpl::read() {
        uint8_t b;
        if (read(&b, 1) == 1) return b;
        return -1;
    }

    int CH375FileImpl::read(uint8_t* buf, size_t size) {
        if (!_isOpen || _isDir || buf == nullptr || size == 0) return 0;

        size_t totalRead = 0;
        while (totalRead < size) {
            size_t toRead = size - totalRead;
            if (toRead > 64) toRead = 64;

            clearUart();
            sendCommand(CMD_BYTE_READ);
            sendData((uint8_t)(toRead & 0xFF));
            sendData((uint8_t)((toRead >> 8) & 0xFF));

            uint8_t st = queryStatus(2000);
            if (st == USB_INT_DISK_READ) {
                sendCommand(CMD_RD_USB_DATA);
                int len = readByte(200);
                if (len <= 0) break;
                for (int i = 0; i < len; i++) {
                    int b = readByte(100);
                    if (b < 0) break;
                    if (totalRead < size) {
                        buf[totalRead++] = (uint8_t)b;
                    }
                }
                sendCommand(CMD_BYTE_RD_GO);
            } else if (st == USB_INT_SUCCESS) {
                // End of file reached
                break;
            } else {
                // Read error or unexpected status
                break;
            }
        }
        _pos += totalRead;
        return (int)totalRead;
    }

    size_t CH375FileImpl::write(uint8_t val) {
        return write(&val, 1);
    }

    size_t CH375FileImpl::write(const uint8_t* buf, size_t size) {
        if (!_isOpen || _isDir || buf == nullptr || size == 0) return 0;

        size_t totalWritten = 0;
        while (totalWritten < size) {
            size_t toWrite = size - totalWritten;
            if (toWrite > 64) toWrite = 64;

            clearUart();
            sendCommand(CMD_BYTE_WRITE);
            sendData((uint8_t)(toWrite & 0xFF));
            sendData((uint8_t)((toWrite >> 8) & 0xFF));

            uint8_t st = queryStatus(2000);
            if (st == USB_INT_DISK_WRITE) {
                sendCommand(CMD_WR_REQ_DATA); // 0x2D: Demand write packet size
                int reqLen = readByte(200);
                if (reqLen <= 0) reqLen = toWrite;

                for (int i = 0; i < reqLen && (totalWritten + i) < size; i++) {
                    sendData(buf[totalWritten + i]);
                }
                sendCommand(CMD_BYTE_WR_GO);
                queryStatus(2000);
                totalWritten += reqLen;
            } else {
                break;
            }
        }
        _pos += totalWritten;
        if (_pos > _size) _size = _pos;
        return totalWritten;
    }

    int CH375FileImpl::available() {
        if (!_isOpen || _isDir) return 0;
        return (_size > _pos) ? (_size - _pos) : 0;
    }

    int CH375FileImpl::peek() {
        if (!_isOpen || _isDir || _pos >= _size) return -1;
        uint8_t b;
        uint32_t savedPos = _pos;
        int r = read(&b, 1);
        seek(savedPos);
        return (r == 1) ? b : -1;
    }

    bool CH375FileImpl::seek(uint32_t pos) {
        if (!_isOpen || _isDir) return false;
        clearUart();
        sendCommand(CMD_BYTE_LOCATE);
        sendData((uint8_t)(pos & 0xFF));
        sendData((uint8_t)((pos >> 8) & 0xFF));
        sendData((uint8_t)((pos >> 16) & 0xFF));
        sendData((uint8_t)((pos >> 24) & 0xFF));
        uint8_t st = queryStatus(1500);
        if (st == USB_INT_SUCCESS) {
            _pos = pos;
            return true;
        }
        return false;
    }

    void CH375FileImpl::close() {
        if (_isOpen) {
            clearUart();
            sendCommand(CMD_FILE_CLOSE);
            sendData(_writeMode ? 0x01 : 0x00); // 0x01: Update file size in FAT
            queryStatus(1000);
            _isOpen = false;
        }
    }

    bool CH375FileImpl::openNextFile(FileInfo& info) {
        if (!_isOpen || !_isDir) return false;

        if (!_enumStarted) {
            clearUart();
            sendCommand(CMD_SET_FILE_NAME);
            
            String searchPath = _path;
            if (searchPath == "/" || searchPath == "") {
                searchPath = "/*";
            } else if (searchPath.endsWith("/")) {
                searchPath += "*";
            } else if (!searchPath.endsWith("/*")) {
                searchPath += "/*";
            }
            CH375_UART.print(searchPath);
            CH375_UART.write((uint8_t)0x00);
            delay(10);

            sendCommand(CMD_FILE_OPEN);
            _enumStarted = true;
        } else {
            sendCommand(CMD_FILE_ENUM_GO);
        }

        uint8_t st = queryStatus(2000);
        if (st == USB_INT_DISK_READ || st == USB_INT_SUCCESS) {
            sendCommand(CMD_RD_USB_DATA);
            int len = readByte(200);
            if (len > 0) {
                uint8_t buf[32];
                for (int i = 0; i < len && i < 32; i++) {
                    buf[i] = (uint8_t)readByte(100);
                }
                for (int i = 32; i < len; i++) readByte(50);

                // Parse standard FAT 8.3 entry
                char name[13];
                int nIdx = 0;
                for (int i = 0; i < 8; i++) {
                    if (buf[i] != ' ') name[nIdx++] = (char)buf[i];
                }
                if (buf[8] != ' ') {
                    name[nIdx++] = '.';
                    for (int i = 8; i < 11; i++) {
                        if (buf[i] != ' ') name[nIdx++] = (char)buf[i];
                    }
                }
                name[nIdx] = '\0';

                info.isDir = (buf[11] & ATTR_DIRECTORY) != 0;
                info.size = ((uint32_t)buf[28]) |
                            (((uint32_t)buf[29]) << 8) |
                            (((uint32_t)buf[30]) << 16) |
                            (((uint32_t)buf[31]) << 24);

                strncpy(info.name, name, sizeof(info.name) - 1);
                info.name[sizeof(info.name) - 1] = '\0';
                return true;
            }
        }
        return false;
    }

    void CH375FileImpl::rewindDirectory() {
        _enumStarted = false;
    }

    // --------------------------------------------------------------------------
    // CH375FSClass Implementation
    // --------------------------------------------------------------------------
    CH375FSClass::CH375FSClass() 
        : _initialized(false), _connected(false), _currentDir("/"), 
          _rxPin(1), _txPin(2), _baud(9600), _totalBytes(0), _freeBytes(0) {}

    void CH375FSClass::clearBuffer() {
        clearUart();
    }

    void CH375FSClass::sendCmd(uint8_t cmd) {
        sendCommand(cmd);
    }

    void CH375FSClass::sendDataByte(uint8_t data) {
        sendData(data);
    }

    int CH375FSClass::readByteWithTimeout(unsigned long timeoutMs) {
        return readByte(timeoutMs);
    }

    uint8_t CH375FSClass::queryStatusInterrupt(unsigned long timeoutMs) {
        return queryStatus(timeoutMs);
    }

    bool CH375FSClass::checkExistTest(uint8_t testByte) {
        clearUart();
        sendCommand(CMD_CHECK_EXIST);
        sendData(testByte);
        int resp = readByte(300);
        uint8_t expected = ~testByte;
        return (resp >= 0 && (uint8_t)resp == expected);
    }

    bool CH375FSClass::setHostMode() {
        clearUart();
        sendCommand(CMD_SET_USB_MODE);
        sendData(USB_MODE_HOST); // 0x06: Internal SOF USB Host mode
        delay(30);
        int resp = readByte(800);
        return (resp == ANS_RET_SUCCESS);
    }

    bool CH375FSClass::queryDiskCapacity() {
        clearUart();
        sendCommand(CMD_DISK_QUERY);
        uint8_t st = queryStatus(2000);
        if (st == USB_INT_SUCCESS) {
            sendCommand(CMD_RD_USB_DATA);
            int len = readByte(200);
            if (len >= 8) {
                uint32_t totalSectors = ((uint32_t)readByte(100)) |
                                        (((uint32_t)readByte(100)) << 8) |
                                        (((uint32_t)readByte(100)) << 16) |
                                        (((uint32_t)readByte(100)) << 24);
                uint32_t freeSectors  = ((uint32_t)readByte(100)) |
                                        (((uint32_t)readByte(100)) << 8) |
                                        (((uint32_t)readByte(100)) << 16) |
                                        (((uint32_t)readByte(100)) << 24);
                _totalBytes = (uint64_t)totalSectors * 512ULL;
                _freeBytes  = (uint64_t)freeSectors * 512ULL;
                return true;
            }
        }
        return false;
    }

    bool CH375FSClass::begin(int rxPin, int txPin, uint32_t baud) {
        _rxPin = rxPin;
        _txPin = txPin;
        _baud = baud;

        #if defined(ESP32)
        CH375_UART.end();
        delay(20);
        CH375_UART.begin(_baud, SERIAL_8N1, _rxPin, _txPin);
        #else
        CH375_UART.begin(_baud);
        #endif
        delay(50);

        _initialized = true;
        return true;
    }

    bool CH375FSClass::mount() {
        if (!_initialized) return false;
        _connected = false;

        // 1. Reset chip
        sendCommand(CMD_RESET_ALL);
        delay(250);

        // 2. Communication ping-pong test
        if (!checkExistTest(0x55) || !checkExistTest(0xA5)) {
            logCat(LOG_CH375, "CH375 iletisim testi basarisiz!");
            return false;
        }

        // 3. Set USB Host Mode (0x06)
        if (!setHostMode()) {
            logCat(LOG_CH375, "CH375 Host modu ayarlanamadi!");
            return false;
        }
        delay(100);

        // 4. Check device status
        sendCommand(CMD_GET_STATUS);
        int st = readByte(300);
        if (st == USB_INT_DISCONNECT) {
            logCat(LOG_CH375, "USB portunda takili aygit yok!");
            return false;
        }

        // 5. Disk Init (0x51)
        clearUart();
        sendCommand(CMD_DISK_INIT);
        queryStatus(3000);
        delay(50);

        // 6. Disk Mount (0x31)
        clearUart();
        sendCommand(CMD_DISK_MOUNT);
        uint8_t mountSt = queryStatus(4000);
        if (mountSt == USB_INT_SUCCESS) {
            _connected = true;
            queryDiskCapacity();
            return true;
        }

        logCat(LOG_CH375, "CH375 Disk Mount basarisiz (st=0x" + String(mountSt, HEX) + ")");
        return false;
    }

    void CH375FSClass::unmount() {
        _connected = false;
        _totalBytes = 0;
        _freeBytes = 0;
    }

    CH375FileImpl CH375FSClass::open(const String& path, OpenMode mode) {
        if (!_connected) return CH375FileImpl();

        String fatPath = formatFatPath(path);
        bool isDir = (fatPath == "/" || fatPath == "/*" || fatPath.endsWith("/"));
        if (isDir) {
            return CH375FileImpl(fatPath, true, 0, false);
        }

        clearUart();
        sendCommand(CMD_SET_FILE_NAME);
        CH375_UART.print(fatPath);
        CH375_UART.write((uint8_t)0x00);
        delay(10);

        if (mode == WRITE_ONLY) {
            sendCommand(CMD_FILE_CREATE);
            uint8_t st = queryStatus(2000);
            if (st == USB_INT_SUCCESS) {
                return CH375FileImpl(fatPath, false, 0, true);
            }
        } else {
            sendCommand(CMD_FILE_OPEN);
            uint8_t st = queryStatus(2000);
            if (st == USB_INT_SUCCESS || st == USB_INT_DISK_READ) {
                // Read file size via CMD_DIR_INFO_READ (0x37)
                uint32_t fSize = 0;
                sendCommand(CMD_DIR_INFO_READ);
                sendData(0xFF);
                uint8_t infoSt = queryStatus(1000);
                if (infoSt == USB_INT_SUCCESS) {
                    sendCommand(CMD_RD_USB_DATA);
                    int len = readByte(200);
                    if (len >= 32) {
                        uint8_t buf[32];
                        for (int i = 0; i < 32; i++) buf[i] = (uint8_t)readByte(100);
                        for (int i = 32; i < len; i++) readByte(50);
                        fSize = ((uint32_t)buf[28]) |
                                (((uint32_t)buf[29]) << 8) |
                                (((uint32_t)buf[30]) << 16) |
                                (((uint32_t)buf[31]) << 24);
                    }
                }
                return CH375FileImpl(fatPath, false, fSize, false);
            }
        }
        return CH375FileImpl();
    }

    bool CH375FSClass::exists(const String& path) {
        if (!_connected) return false;
        String fatPath = formatFatPath(path);
        if (fatPath == "/" || fatPath == "/*") return true;

        clearUart();
        sendCommand(CMD_SET_FILE_NAME);
        CH375_UART.print(fatPath);
        CH375_UART.write((uint8_t)0x00);
        delay(10);

        sendCommand(CMD_FILE_OPEN);
        uint8_t st = queryStatus(2000);
        if (st == USB_INT_SUCCESS || st == USB_INT_DISK_READ || st == ERR_FOUND_NAME) {
            sendCommand(CMD_FILE_CLOSE);
            sendData(0x00);
            queryStatus(500);
            return true;
        }
        return false;
    }

    bool CH375FSClass::remove(const String& path) {
        if (!_connected) return false;
        String fatPath = formatFatPath(path);

        clearUart();
        sendCommand(CMD_SET_FILE_NAME);
        CH375_UART.print(fatPath);
        CH375_UART.write((uint8_t)0x00);
        delay(10);

        sendCommand(CMD_FILE_ERASE);
        uint8_t st = queryStatus(2000);
        return (st == USB_INT_SUCCESS);
    }

    bool CH375FSClass::rename(const String& oldName, const String& newName) {
        if (copy(oldName, newName)) {
            return remove(oldName);
        }
        return false;
    }

    bool CH375FSClass::copy(const String& src, const String& dst) {
        CH375FileImpl s = open(src, READ_ONLY);
        CH375FileImpl d = open(dst, WRITE_ONLY);
        if (s && d) {
            uint8_t buf[64];
            while (s.available()) {
                int r = s.read(buf, sizeof(buf));
                if (r <= 0) break;
                d.write(buf, r);
            }
            s.close();
            d.close();
            return true;
        }
        if (s) s.close();
        if (d) d.close();
        return false;
    }

    bool CH375FSClass::move(const String& src, const String& dst) {
        return rename(src, dst);
    }

    bool CH375FSClass::mkdir(const String& path) {
        // CH375 simple FAT mode provides flat/standard directory creation
        return false;
    }

    bool CH375FSClass::rmdir(const String& path) {
        return remove(path);
    }

    bool CH375FSClass::changeDirectory(const String& path) {
        String p = formatFatPath(path);
        if (exists(p)) {
            _currentDir = p;
            return true;
        }
        return false;
    }

    uint64_t CH375FSClass::totalBytes() {
        if (_totalBytes == 0 && _connected) {
            queryDiskCapacity();
        }
        return _totalBytes;
    }

    uint64_t CH375FSClass::usedBytes() {
        if (_totalBytes == 0 && _connected) {
            queryDiskCapacity();
        }
        return (_totalBytes > _freeBytes) ? (_totalBytes - _freeBytes) : 0;
    }
}
