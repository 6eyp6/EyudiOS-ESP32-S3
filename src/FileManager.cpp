#include "FileManager.h"
#include "Globals.h"
#include "VideoPlayer.h"
#include <SD.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <string.h>
#include <ctype.h>

// External OS subsystem hooks
extern bool audioPlay(String path);
extern void audioStop();
extern void audioPause();
extern bool unzipFile(String zipPath, String destDir, String &errMsg);

// ============================================================
// === PSRAM LIMITS & ARENAS ===
// ============================================================
static constexpr int    FM_MAX_ENTRIES   = 512;
static constexpr int    FM_MAX_CLIP      = 128;
static constexpr size_t FM_COPY_BUF_SIZE = 4096;
static constexpr size_t FM_PREV_BUF_SIZE = 2048;

static FmEntry    *fmEntries     = nullptr;
static int16_t    *fmVisibleIdx  = nullptr;
static FmClipItem *fmClipItems   = nullptr;
static uint8_t    *fmCopyBuf     = nullptr;
static char       *fmPreviewBuf  = nullptr;
static bool        fmBuffersInit = false;

static int        fmTotalCount   = 0;
static int        fmVisibleCount = 0;
static int        fmCursor       = 0;
static int        fmAnchor       = 0;
static int        fmScrollTop    = 0;
static int        fmHoverRow     = -1;
static int        fmHoverBtn     = -1;
static FmSortMode fmSortMode     = FM_SORT_NAME;
static bool       fmShowPreview  = true;
static String     fmFilterText   = "";

// Clipboard state
static int  fmClipCount = 0;
static bool fmClipIsCut = false;

// Live preview cache
static int      fmPreviewCachedEntry = -1;
static char     fmPreviewHeader[64]  = "";
static int      fmPreviewBmpW        = 0;
static int      fmPreviewBmpH        = 0;
static int      fmPreviewBmpBpp      = 0;
static int      fmPreviewDirChildren = 0;

// Quick-Preview full-window modal
static bool   fmModalPreviewActive = false;
static bool   fmModalPreviewIsBmp  = false;
static String fmModalPreviewPath   = "";
static int    fmModalPreviewScroll = 0;

// Context menu (both mouse right-click and keyboard)
enum FmCtxAction : uint8_t {
    CTX_OPEN = 0,
    CTX_RUN,
    CTX_PREVIEW,
    CTX_EDIT,
    CTX_COPY,
    CTX_CUT,
    CTX_PASTE,
    CTX_RENAME,
    CTX_INFO,
    CTX_DELETE
};

struct FmCtxItem {
    FmCtxAction action;
    char        label[24];
};

static bool      fmCtxOpen     = false;
static int       fmCtxX        = 0;
static int       fmCtxY        = 0;
static int       fmCtxSel      = 0;
static FmCtxItem fmCtxItems[10];
static int       fmCtxCount    = 0;

// Inline dialog modal
enum FmDialogMode : uint8_t {
    DLG_NONE = 0,
    DLG_NEW_FILE,
    DLG_NEW_DIR,
    DLG_RENAME,
    DLG_FILTER,
    DLG_CONFIRM_DELETE
};

static FmDialogMode fmDialogMode  = DLG_NONE;
static String       fmDialogInput = "";
static String       fmStatusToast = "";
static uint32_t     fmToastUntil  = 0;

// Double-click tracking
static int      fmLastClickRow = -1;
static uint32_t fmLastClickMs  = 0;

// ============================================================
// === ADAPTIVE 3-BIT / 8-BIT VGA COLOR THEME ===
// ============================================================
struct FmTheme {
    uint16_t bg;
    uint16_t toolbarBg;
    uint16_t border;
    uint16_t accent;
    uint16_t btnBg;
    uint16_t btnHoverBg;
    uint16_t btnBorder;
    uint16_t btnText;
    uint16_t btnDisabled;
    uint16_t selBg;
    uint16_t selText;
    uint16_t multiBg;
    uint16_t multiText;
    uint16_t hoverBg;
    uint16_t hoverBorder;
    uint16_t textPrimary;
    uint16_t textMuted;
    uint16_t previewBg;
    uint16_t statusBg;
    uint16_t modalBg;
    uint16_t modalBorder;
    uint16_t danger;
    uint16_t okColor;
    uint16_t kindDir;
    uint16_t kindScript;
    uint16_t kindText;
    uint16_t kindAudio;
    uint16_t kindVideo;
    uint16_t kindImage;
    uint16_t kindArchive;
    uint16_t kindGame;
    uint16_t kindOther;
};

static FmTheme getFmTheme() {
    FmTheme t;
    if (vgaBitMode == 3) {
        // Pure 8-color high-contrast palette for 3-bit VGA (zero invisible dark-on-black!)
        t.bg          = 0x0000; // Black
        t.toolbarBg   = 0x0000; // Black
        t.border      = 0x07FF; // Cyan
        t.accent      = 0x07FF; // Cyan
        t.btnBg       = 0x0000; // Black
        t.btnHoverBg  = 0x001F; // Blue
        t.btnBorder   = 0x07FF; // Cyan
        t.btnText     = 0xFFFF; // White
        t.btnDisabled = 0x001F; // Blue (distinct from black)
        t.selBg       = 0x07FF; // Cyan fill
        t.selText     = 0x0000; // Black inverted text
        t.multiBg     = 0x001F; // Blue fill
        t.multiText   = 0xFFE0; // Yellow text
        t.hoverBg     = 0x0000; // Black fill + bright outline
        t.hoverBorder = 0xFFFF; // White outline
        t.textPrimary = 0xFFFF; // White
        t.textMuted   = 0x07FF; // Cyan
        t.previewBg   = 0x0000; // Black
        t.statusBg    = 0x0000; // Black
        t.modalBg     = 0x0000; // Black
        t.modalBorder = 0xFFE0; // Yellow
        t.danger      = 0xF800; // Red
        t.okColor     = 0x07E0; // Green
        t.kindDir     = 0x07FF; // Cyan
        t.kindScript  = 0x07E0; // Green
        t.kindText    = 0xFFFF; // White
        t.kindAudio   = 0xF81F; // Magenta
        t.kindVideo   = 0xFFE0; // Yellow
        t.kindImage   = 0xFFE0; // Yellow
        t.kindArchive = 0xF81F; // Magenta
        t.kindGame    = 0xF800; // Red
        t.kindOther   = 0xFFFF; // White
    } else {
        // Rich 8-bit VGA modern dark palette
        t.bg          = videodisplay.RGB(8, 13, 22);
        t.toolbarBg   = videodisplay.RGB(12, 22, 36);
        t.border      = videodisplay.RGB(38, 74, 112);
        t.accent      = videodisplay.RGB(0, 205, 255);
        t.btnBg       = videodisplay.RGB(16, 30, 48);
        t.btnHoverBg  = videodisplay.RGB(24, 62, 98);
        t.btnBorder   = videodisplay.RGB(48, 86, 124);
        t.btnText     = videodisplay.RGB(210, 232, 250);
        t.btnDisabled = videodisplay.RGB(68, 82, 98);
        t.selBg       = videodisplay.RGB(0, 78, 140);
        t.selText     = videodisplay.RGB(255, 255, 255);
        t.multiBg     = videodisplay.RGB(14, 62, 74);
        t.multiText   = videodisplay.RGB(140, 248, 220);
        t.hoverBg     = videodisplay.RGB(16, 36, 58);
        t.hoverBorder = videodisplay.RGB(55, 135, 195);
        t.textPrimary = videodisplay.RGB(212, 228, 240);
        t.textMuted   = videodisplay.RGB(110, 148, 178);
        t.previewBg   = videodisplay.RGB(10, 17, 28);
        t.statusBg    = videodisplay.RGB(9, 17, 28);
        t.modalBg     = videodisplay.RGB(11, 22, 38);
        t.modalBorder = videodisplay.RGB(0, 210, 255);
        t.danger      = videodisplay.RGB(245, 85, 85);
        t.okColor     = videodisplay.RGB(60, 230, 130);
        t.kindDir     = videodisplay.RGB(85, 185, 255);
        t.kindScript  = videodisplay.RGB(60, 240, 145);
        t.kindText    = videodisplay.RGB(205, 230, 215);
        t.kindAudio   = videodisplay.RGB(240, 120, 215);
        t.kindVideo   = videodisplay.RGB(255, 170, 65);
        t.kindImage   = videodisplay.RGB(255, 225, 85);
        t.kindArchive = videodisplay.RGB(190, 135, 255);
        t.kindGame    = videodisplay.RGB(255, 95, 95);
        t.kindOther   = videodisplay.RGB(165, 185, 200);
    }
    return t;
}

// ============================================================
// === BUFFER & PATH HELPERS ===
// ============================================================
static void *fmPsramAlloc(size_t bytes) {
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
    return p;
}

static bool ensureFmBuffers() {
    if (fmBuffersInit) return true;
    fmEntries    = (FmEntry*)   fmPsramAlloc(FM_MAX_ENTRIES * sizeof(FmEntry));
    fmVisibleIdx = (int16_t*)   fmPsramAlloc(FM_MAX_ENTRIES * sizeof(int16_t));
    fmClipItems  = (FmClipItem*)fmPsramAlloc(FM_MAX_CLIP    * sizeof(FmClipItem));
    fmCopyBuf    = (uint8_t*)   fmPsramAlloc(FM_COPY_BUF_SIZE);
    fmPreviewBuf = (char*)      fmPsramAlloc(FM_PREV_BUF_SIZE);
    if (!fmEntries || !fmVisibleIdx || !fmClipItems || !fmCopyBuf || !fmPreviewBuf) {
        return false;
    }
    fmPreviewBuf[0] = '\0';
    fmBuffersInit = true;
    return true;
}

static void fmSetToast(const String &msg, uint32_t durationMs = 3000) {
    fmStatusToast = msg;
    desktopMessage = msg;
    fmToastUntil  = millis() + durationMs;
    desktopNeedsRedraw = true;
}

static String fmJoinPath(const String &dir, const char *name) {
    String p = dir;
    if (p.length() == 0) p = "/";
    if (!p.endsWith("/")) p += "/";
    p += name;
    return p;
}

static FmFileKind classifyFile(const char *name, bool isDir) {
    if (isDir) return FM_KIND_DIR;
    const char *dot = strrchr(name, '.');
    if (!dot) return FM_KIND_OTHER;
    String ext = String(dot + 1);
    ext.toLowerCase();
    if (ext == "eyu" || ext == "bgeyu") return FM_KIND_SCRIPT;
    if (ext == "mp3" || ext == "wav" || ext == "aac" || ext == "ogg") return FM_KIND_AUDIO;
    if (ext == "mjpeg" || ext == "mjpg") return FM_KIND_VIDEO;
    if (ext == "bmp") return FM_KIND_IMAGE;
    if (ext == "zip") return FM_KIND_ARCHIVE;
    if (ext == "gb" || ext == "gbc" || ext == "wad") return FM_KIND_GAME;
    if (ext == "txt" || ext == "md" || ext == "json" || ext == "log" || ext == "ini" ||
        ext == "cfg" || ext == "html" || ext == "htm" || ext == "css" || ext == "js" ||
        ext == "c" || ext == "h" || ext == "cpp" || ext == "py" || ext == "csv" || ext == "xml") {
        return FM_KIND_TEXT;
    }
    return FM_KIND_OTHER;
}

static const char *kindBadge(FmFileKind k) {
    switch (k) {
        case FM_KIND_DIR:     return "DIR";
        case FM_KIND_SCRIPT:  return "EYU";
        case FM_KIND_TEXT:    return "TXT";
        case FM_KIND_AUDIO:   return "AUD";
        case FM_KIND_VIDEO:   return "VID";
        case FM_KIND_IMAGE:   return "BMP";
        case FM_KIND_ARCHIVE: return "ZIP";
        case FM_KIND_GAME:    return "ROM";
        default:              return "FIL";
    }
}

static uint16_t kindColor(const FmTheme &t, FmFileKind k) {
    switch (k) {
        case FM_KIND_DIR:     return t.kindDir;
        case FM_KIND_SCRIPT:  return t.kindScript;
        case FM_KIND_TEXT:    return t.kindText;
        case FM_KIND_AUDIO:   return t.kindAudio;
        case FM_KIND_VIDEO:   return t.kindVideo;
        case FM_KIND_IMAGE:   return t.kindImage;
        case FM_KIND_ARCHIVE: return t.kindArchive;
        case FM_KIND_GAME:    return t.kindGame;
        default:              return t.kindOther;
    }
}

static void formatSizeCompact(uint32_t sz, char *out, size_t outSz) {
    if (sz < 1024) snprintf(out, outSz, "%uB", (unsigned)sz);
    else if (sz < 1024u * 1024u) snprintf(out, outSz, "%uK", (unsigned)((sz + 511) / 1024));
    else snprintf(out, outSz, "%.1fM", (float)sz / (1024.0f * 1024.0f));
}

static bool takeSdLock(uint32_t ms = 800) {
    if (!sdMutex) return true;
    return xSemaphoreTake(sdMutex, pdMS_TO_TICKS(ms)) == pdTRUE;
}

static void giveSdLock() {
    if (sdMutex) xSemaphoreGive(sdMutex);
}

// ============================================================
// === SORTING, FILTERING & SELECTION HELPERS ===
// ============================================================
static void sortEntries() {
    if (!fmEntries || fmTotalCount <= 1) return;
    std::sort(fmEntries, fmEntries + fmTotalCount, [](const FmEntry &a, const FmEntry &b) {
        // Folders always first
        if (a.isDir != b.isDir) return a.isDir > b.isDir;
        if (fmSortMode == FM_SORT_SIZE) {
            if (a.size != b.size) return a.size > b.size;
        } else if (fmSortMode == FM_SORT_TYPE) {
            if (a.kind != b.kind) return a.kind < b.kind;
        }
        return strcasecmp(a.name, b.name) < 0;
    });
}

static void rebuildFilteredList() {
    fmVisibleCount = 0;
    if (!fmEntries || !fmVisibleIdx) return;

    String fLow = fmFilterText;
    fLow.toLowerCase();
    fLow.trim();

    for (int i = 0; i < fmTotalCount; i++) {
        if (fLow.length() > 0) {
            String nLow = String(fmEntries[i].name);
            nLow.toLowerCase();
            if (nLow.indexOf(fLow) == -1) continue;
        }
        fmVisibleIdx[fmVisibleCount++] = (int16_t)i;
    }

    if (fmVisibleCount == 0) {
        fmCursor = 0;
        fmAnchor = 0;
        fmScrollTop = 0;
    } else {
        if (fmCursor >= fmVisibleCount) fmCursor = fmVisibleCount - 1;
        if (fmCursor < 0) fmCursor = 0;
        if (fmAnchor >= fmVisibleCount) fmAnchor = fmCursor;
    }
    fmPreviewCachedEntry = -1;
}

static int countSelectedEntries() {
    int c = 0;
    for (int i = 0; i < fmVisibleCount; i++) {
        if (fmEntries[fmVisibleIdx[i]].selected) c++;
    }
    return c;
}

static void clearAllSelection() {
    for (int i = 0; i < fmTotalCount; i++) fmEntries[i].selected = false;
}

static void selectRange(int fromRow, int toRow) {
    if (fmVisibleCount == 0) return;
    int a = constrain(min(fromRow, toRow), 0, fmVisibleCount - 1);
    int b = constrain(max(fromRow, toRow), 0, fmVisibleCount - 1);
    clearAllSelection();
    for (int r = a; r <= b; r++) {
        fmEntries[fmVisibleIdx[r]].selected = true;
    }
}

static FmEntry *getFocusedEntry() {
    if (!fmEntries || !fmVisibleIdx || fmVisibleCount == 0) return nullptr;
    if (fmCursor < 0 || fmCursor >= fmVisibleCount) return nullptr;
    return &fmEntries[fmVisibleIdx[fmCursor]];
}

// ============================================================
// === DIRECTORY SCANNING & LIVE PREVIEW LOADER ===
// ============================================================
void scanFiles() {
    if (!ensureFmBuffers()) return;
    fmTotalCount = 0;
    fileCount    = 0;

    if (!sdCardPresent && !usbPresent) {
        rebuildFilteredList();
        return;
    }

    if (currentFilePath.length() == 0) currentFilePath = "/";
    if (!currentFilePath.endsWith("/")) currentFilePath += "/";

    // SD.open("/dir/") sometimes prefers "/dir" (without trailing slash except root "/")
    String openPath = currentFilePath;
    if (openPath.length() > 1 && openPath.endsWith("/")) {
        openPath.remove(openPath.length() - 1);
    }

    bool locked = takeSdLock();
    File root = SD.open(openPath);
    if (root && root.isDirectory()) {
        while (fmTotalCount < FM_MAX_ENTRIES) {
            File entry = root.openNextFile();
            if (!entry) break;
            String rawName = String(entry.name());
            int ls = rawName.lastIndexOf('/');
            if (ls >= 0) rawName = rawName.substring(ls + 1);
            if (rawName.length() > 0 && rawName != "." && rawName != "..") {
                FmEntry &fe = fmEntries[fmTotalCount++];
                memset(&fe, 0, sizeof(fe));
                strncpy(fe.name, rawName.c_str(), sizeof(fe.name) - 1);
                fe.isDir    = entry.isDirectory();
                fe.size     = fe.isDir ? 0 : (uint32_t)entry.size();
                fe.selected = false;
                fe.kind     = classifyFile(fe.name, fe.isDir);
            }
            entry.close();
        }
        root.close();
    }
    if (locked) giveSdLock();

    sortEntries();
    rebuildFilteredList();

    // Sync legacy globals for any external callers
    fileCount = min(fmTotalCount, 20);
    for (int i = 0; i < fileCount; i++) {
        fileList[i] = fmEntries[i].isDir ? ("[" + String(fmEntries[i].name) + "]") : String(fmEntries[i].name);
    }
    selectedFile = fmCursor;
    fmHoverRow   = -1;
    fmPreviewCachedEntry = -1;
    desktopNeedsRedraw   = true;
    fileManagerNeedsRedraw = true;
}

static void loadPreviewForEntry(int entryIdx) {
    if (!fmBuffersInit || entryIdx == fmPreviewCachedEntry) return;
    fmPreviewCachedEntry = entryIdx;
    fmPreviewBuf[0]      = '\0';
    fmPreviewHeader[0]   = '\0';
    fmPreviewBmpW        = 0;
    fmPreviewBmpH        = 0;
    fmPreviewBmpBpp      = 0;
    fmPreviewDirChildren = 0;

    if (entryIdx < 0 || entryIdx >= fmTotalCount) return;
    const FmEntry &e = fmEntries[entryIdx];
    String fullPath = fmJoinPath(currentFilePath, e.name);

    bool locked = takeSdLock(200);
    if (!locked) return;

    if (e.isDir) {
        String p = fullPath;
        if (p.length() > 1 && p.endsWith("/")) p.remove(p.length() - 1);
        File d = SD.open(p);
        if (d && d.isDirectory()) {
            int cnt = 0;
            while (cnt < 999) {
                File c = d.openNextFile();
                if (!c) break;
                cnt++;
                c.close();
            }
            d.close();
            fmPreviewDirChildren = cnt;
            snprintf(fmPreviewHeader, sizeof(fmPreviewHeader), "Klasor (%d oge)", cnt);
        }
    } else if (e.kind == FM_KIND_IMAGE) {
        File f = SD.open(fullPath, FILE_READ);
        if (f) {
            uint8_t hdr[30];
            if (f.read(hdr, sizeof(hdr)) == sizeof(hdr) && hdr[0] == 'B' && hdr[1] == 'M') {
                fmPreviewBmpW   = (int)(hdr[18] | (hdr[19] << 8) | (hdr[20] << 16) | (hdr[21] << 24));
                fmPreviewBmpH   = abs((int)(hdr[22] | (hdr[23] << 8) | (hdr[24] << 16) | (hdr[25] << 24)));
                fmPreviewBmpBpp = (int)(hdr[28] | (hdr[29] << 8));
                snprintf(fmPreviewHeader, sizeof(fmPreviewHeader), "BMP %dx%d (%d-bit)", fmPreviewBmpW, fmPreviewBmpH, fmPreviewBmpBpp);
            } else {
                strcpy(fmPreviewHeader, "BMP Gorsel");
            }
            f.close();
        }
    } else if (e.kind == FM_KIND_TEXT || e.kind == FM_KIND_SCRIPT) {
        File f = SD.open(fullPath, FILE_READ);
        if (f) {
            size_t toRead = min((size_t)f.size(), FM_PREV_BUF_SIZE - 1);
            size_t got = f.read((uint8_t*)fmPreviewBuf, toRead);
            fmPreviewBuf[got] = '\0';
            f.close();
            // Sanitize control bytes for clean display
            for (size_t i = 0; i < got; i++) {
                uint8_t c = (uint8_t)fmPreviewBuf[i];
                if (c == '\r' || c == '\t') fmPreviewBuf[i] = ' ';
                else if (c != '\n' && (c < 32 || c > 126)) fmPreviewBuf[i] = '.';
            }
        }
    }
    giveSdLock();
}

// ============================================================
// === SAFE FILESYSTEM OPERATIONS (4KB BUFFER + RECURSIVE) ===
// ============================================================
static bool copyFileStreamLocked(const String &src, const String &dst) {
    if (src == dst) return false;
    File s = SD.open(src, FILE_READ);
    if (!s || s.isDirectory()) { if (s) s.close(); return false; }
    File d = SD.open(dst, FILE_WRITE);
    if (!d) { s.close(); return false; }

    bool ok = true;
    while (s.available()) {
        size_t n = s.read(fmCopyBuf, FM_COPY_BUF_SIZE);
        if (n == 0) break;
        if (d.write(fmCopyBuf, n) != n) { ok = false; break; }
    }
    s.close();
    d.close();
    return ok;
}

static bool copyRecursiveLocked(const String &src, const String &dst, int depth = 0) {
    if (depth > 8) return false;
    File f = SD.open(src);
    if (!f) return false;
    bool isDir = f.isDirectory();
    f.close();

    if (!isDir) {
        return copyFileStreamLocked(src, dst);
    }
    SD.mkdir(dst);
    File dir = SD.open(src);
    if (!dir) return false;
    bool ok = true;
    while (true) {
        File entry = dir.openNextFile();
        if (!entry) break;
        String nm = String(entry.name());
        int ls = nm.lastIndexOf('/');
        if (ls >= 0) nm = nm.substring(ls + 1);
        entry.close();
        if (nm.length() == 0 || nm == "." || nm == "..") continue;
        String childSrc = src + "/" + nm;
        String childDst = dst + "/" + nm;
        if (!copyRecursiveLocked(childSrc, childDst, depth + 1)) ok = false;
    }
    dir.close();
    return ok;
}

static bool deleteRecursiveLocked(const String &path, int depth = 0) {
    if (depth > 8) return false;
    File f = SD.open(path);
    if (!f) return false;
    bool isDir = f.isDirectory();
    f.close();

    if (!isDir) {
        return SD.remove(path);
    }

    File dir = SD.open(path);
    if (!dir) return false;
    while (true) {
        File entry = dir.openNextFile();
        if (!entry) break;
        String nm = String(entry.name());
        int ls = nm.lastIndexOf('/');
        if (ls >= 0) nm = nm.substring(ls + 1);
        entry.close();
        if (nm.length() == 0 || nm == "." || nm == "..") continue;
        deleteRecursiveLocked(path + "/" + nm, depth + 1);
    }
    dir.close();
    return SD.rmdir(path);
}

void editFile(String fileName) {
    String fullPath = fileName.startsWith("/") ? fileName : fmJoinPath(currentFilePath, fileName.c_str());
    openEyuditor(fullPath);
}

void showFileMetadata(String fileName) {
    String fullPath = fmJoinPath(currentFilePath, fileName.c_str());
    if (!sdCardPresent && !usbPresent) return;
    bool locked = takeSdLock();
    File f = SD.open(fullPath);
    if (!f) {
        if (locked) giveSdLock();
        fmSetToast("Dosya bulunamadi!");
        return;
    }
    size_t sz = f.size();
    bool isDir = f.isDirectory();
    f.close();
    if (locked) giveSdLock();

    char buf[96];
    if (isDir) snprintf(buf, sizeof(buf), "[DIZIN] %s", fullPath.c_str());
    else       snprintf(buf, sizeof(buf), "%s | %u Bayt (%.1f KB)", fileName.c_str(), (unsigned)sz, sz / 1024.0f);
    fmSetToast(String(buf), 5000);
}

void deleteFile(String fileName) {
    if (!sdCardPresent && !usbPresent) return;
    String path = fileName.startsWith("/") ? fileName : fmJoinPath(currentFilePath, fileName.c_str());
    bool locked = takeSdLock();
    bool ok = deleteRecursiveLocked(path);
    if (locked) giveSdLock();
    fmSetToast(ok ? ("Silindi: " + fileName) : "Silme hatasi!");
    if (ok) scanFiles();
}

void renameFile(String oldName, String newName) {
    if (!sdCardPresent && !usbPresent) return;
    String src = fmJoinPath(currentFilePath, oldName.c_str());
    String dst = fmJoinPath(currentFilePath, newName.c_str());
    bool locked = takeSdLock();
    bool ok = SD.rename(src, dst);
    if (locked) giveSdLock();
    fmSetToast(ok ? ("Adlandirildi: " + newName) : "Adlandirma hatasi!");
    if (ok) scanFiles();
}

void copyFile(String srcPath, String dstPath) {
    if (!ensureFmBuffers() || (!sdCardPresent && !usbPresent)) return;
    bool locked = takeSdLock();
    bool ok = copyRecursiveLocked(srcPath, dstPath);
    if (locked) giveSdLock();
    fmSetToast(ok ? "Kopyalandi." : "Kopyalama hatasi!");
    if (ok) scanFiles();
}

void moveFile(String srcPath, String dstPath) {
    if (!ensureFmBuffers() || (!sdCardPresent && !usbPresent)) return;
    bool locked = takeSdLock();
    bool ok = SD.rename(srcPath, dstPath);
    if (!ok) {
        if (copyRecursiveLocked(srcPath, dstPath)) {
            ok = deleteRecursiveLocked(srcPath);
        }
    }
    if (locked) giveSdLock();
    fmSetToast(ok ? "Tasindi." : "Tasima hatasi!");
    if (ok) scanFiles();
}

// ============================================================
// === CLIPBOARD (COPY / CUT / PASTE) & SMART OPEN / RUN ===
// ============================================================
static void fmCopyOrCutSelection(bool isCut) {
    if (!ensureFmBuffers()) return;
    fmClipCount = 0;
    fmClipIsCut = isCut;

    int selCnt = countSelectedEntries();
    if (selCnt > 0) {
        for (int i = 0; i < fmVisibleCount && fmClipCount < FM_MAX_CLIP; i++) {
            const FmEntry &e = fmEntries[fmVisibleIdx[i]];
            if (!e.selected) continue;
            FmClipItem &ci = fmClipItems[fmClipCount++];
            String fp = fmJoinPath(currentFilePath, e.name);
            strncpy(ci.path, fp.c_str(), sizeof(ci.path) - 1);
            ci.path[sizeof(ci.path) - 1] = '\0';
            strncpy(ci.name, e.name, sizeof(ci.name) - 1);
            ci.name[sizeof(ci.name) - 1] = '\0';
            ci.isDir = e.isDir;
        }
    } else if (FmEntry *fe = getFocusedEntry()) {
        FmClipItem &ci = fmClipItems[fmClipCount++];
        String fp = fmJoinPath(currentFilePath, fe->name);
        strncpy(ci.path, fp.c_str(), sizeof(ci.path) - 1);
        ci.path[sizeof(ci.path) - 1] = '\0';
        strncpy(ci.name, fe->name, sizeof(ci.name) - 1);
        ci.name[sizeof(ci.name) - 1] = '\0';
        ci.isDir = fe->isDir;
    }

    if (fmClipCount > 0) {
        fmSetToast(String(fmClipCount) + (isCut ? " oge kesildi (V:Yapistir)" : " oge kopyalandi (V:Yapistir)"));
    }
}

static void fmPasteClipboard() {
    if (fmClipCount == 0 || (!sdCardPresent && !usbPresent)) return;
    int okCount = 0;
    bool locked = takeSdLock();
    for (int i = 0; i < fmClipCount; i++) {
        const FmClipItem &ci = fmClipItems[i];
        String dst = fmJoinPath(currentFilePath, ci.name);
        // Avoid overwriting self when copying into same directory -> prefix "copy_"
        if (!fmClipIsCut && dst == String(ci.path)) {
            dst = fmJoinPath(currentFilePath, ("copy_" + String(ci.name)).c_str());
        }
        bool ok = false;
        if (fmClipIsCut) {
            ok = SD.rename(ci.path, dst);
            if (!ok && copyRecursiveLocked(ci.path, dst)) {
                ok = deleteRecursiveLocked(ci.path);
            }
        } else {
            ok = copyRecursiveLocked(ci.path, dst);
        }
        if (ok) okCount++;
    }
    if (locked) giveSdLock();
    if (fmClipIsCut) fmClipCount = 0;
    scanFiles();
    fmSetToast(String(okCount) + " oge yapistirildi.");
}

static void fmExecuteDeleteConfirmed() {
    if (!sdCardPresent && !usbPresent) return;
    int selCnt = countSelectedEntries();
    int delOk  = 0;

    bool locked = takeSdLock();
    if (selCnt > 0) {
        for (int i = 0; i < fmVisibleCount; i++) {
            const FmEntry &e = fmEntries[fmVisibleIdx[i]];
            if (!e.selected) continue;
            if (deleteRecursiveLocked(fmJoinPath(currentFilePath, e.name))) delOk++;
        }
    } else if (FmEntry *fe = getFocusedEntry()) {
        if (deleteRecursiveLocked(fmJoinPath(currentFilePath, fe->name))) delOk++;
    }
    if (locked) giveSdLock();

    scanFiles();
    fmSetToast(String(delOk) + " oge silindi.");
}

static void fmGoParentDir() {
    if (currentFilePath == "/" || currentFilePath.length() <= 1) return;
    int ls = currentFilePath.lastIndexOf('/', currentFilePath.length() - 2);
    currentFilePath = (ls >= 0) ? currentFilePath.substring(0, ls + 1) : "/";
    fmCursor = 0;
    fmAnchor = 0;
    fmScrollTop = 0;
    fmFilterText = "";
    scanFiles();
}

static void fmOpenModalPreview(const FmEntry &e) {
    String fullPath = fmJoinPath(currentFilePath, e.name);
    if (e.isDir) {
        showFileMetadata(e.name);
        return;
    }
    loadPreviewForEntry(fmVisibleIdx[fmCursor]);
    fmModalPreviewActive = true;
    fmModalPreviewIsBmp  = (e.kind == FM_KIND_IMAGE);
    fmModalPreviewPath   = fullPath;
    fmModalPreviewScroll = 0;
    desktopNeedsRedraw   = true;
}

static void fmRunOrExecuteEntry(const FmEntry &e) {
    String fullPath = fmJoinPath(currentFilePath, e.name);
    switch (e.kind) {
        case FM_KIND_DIR:
            currentFilePath = fullPath + "/";
            fmCursor = 0; fmAnchor = 0; fmScrollTop = 0; fmFilterText = "";
            scanFiles();
            break;
        case FM_KIND_SCRIPT:
            if (String(e.name).endsWith(".bgeyu") || String(e.name).endsWith(".BGEYU")) {
                int slot = runBgScript(fullPath);
                fmSetToast(slot >= 0 ? ("BG Script slot " + String(slot)) : "BG Script hatasi!");
            } else {
                runEyuScript(fullPath);
            }
            break;
        case FM_KIND_AUDIO:
            if (audioPlay(fullPath)) fmSetToast("Caliniyor: " + String(e.name));
            else fmSetToast("Ses oynatma hatasi!");
            break;
        case FM_KIND_VIDEO:
            if (playVideo(fullPath)) fmSetToast("Video: " + String(e.name));
            else fmSetToast("Video acilamadi!");
            break;
        case FM_KIND_IMAGE:
            fmOpenModalPreview(e);
            break;
        case FM_KIND_ARCHIVE: {
            String err;
            String dest = currentFilePath;
            if (dest.length() > 1 && dest.endsWith("/")) dest.remove(dest.length() - 1);
            fmSetToast("ZIP aciliyor...", 4000);
            if (unzipFile(fullPath, dest, err)) {
                scanFiles();
                fmSetToast("ZIP cikarildi: " + String(e.name));
            } else {
                fmSetToast("ZIP hatasi: " + err);
            }
            break;
        }
        case FM_KIND_GAME: {
            String low = String(e.name); low.toLowerCase();
            if (low.endsWith(".wad")) {
                createWindow("Doom", EYEDOOM_FULL_NAME, max(2, (SCREEN_WIDTH - 330) / 2), max(STATUS_BAR_HEIGHT + 2, (SCREEN_HEIGHT - 240) / 2), 330, 240);
                openDoom(fullPath);
            } else {
                openRetro(fullPath);
            }
            break;
        }
        default:
            openEyuditor(fullPath);
            break;
    }
}

static bool isRunnableKind(FmFileKind k) {
    return k == FM_KIND_SCRIPT || k == FM_KIND_AUDIO || k == FM_KIND_VIDEO ||
           k == FM_KIND_ARCHIVE || k == FM_KIND_GAME;
}

// ============================================================
// === DYNAMIC CONTEXT MENU BUILDER & EXECUTOR ===
// ============================================================
static void fmBuildContextMenu(int x, int y) {
    fmCtxCount = 0;
    fmCtxSel   = 0;
    fmCtxX     = x;
    fmCtxY     = y;

    FmEntry *fe = getFocusedEntry();
    auto addItem = [](FmCtxAction act, const char *lbl) {
        if (fmCtxCount >= 10) return;
        fmCtxItems[fmCtxCount].action = act;
        strncpy(fmCtxItems[fmCtxCount].label, lbl, sizeof(fmCtxItems[fmCtxCount].label) - 1);
        fmCtxItems[fmCtxCount].label[sizeof(fmCtxItems[fmCtxCount].label) - 1] = '\0';
        fmCtxCount++;
    };

    if (fe) {
        addItem(CTX_OPEN, fe->isDir ? "Ac (Enter)" : "Ac (Enter)");
        if (!fe->isDir && isRunnableKind(fe->kind)) {
            if (fe->kind == FM_KIND_AUDIO)        addItem(CTX_RUN, "Cal (Audio)");
            else if (fe->kind == FM_KIND_VIDEO)   addItem(CTX_RUN, "Oynat (Video)");
            else if (fe->kind == FM_KIND_ARCHIVE) addItem(CTX_RUN, "ZIP Cikar");
            else                                  addItem(CTX_RUN, "Calistir");
        }
        if (!fe->isDir) {
            addItem(CTX_PREVIEW, "Onizle (P)");
            addItem(CTX_EDIT,    "Duzenle (E)");
        }
        addItem(CTX_COPY, "Kopyala (Ctrl+C)");
        addItem(CTX_CUT,  "Kes (Ctrl+X)");
    }
    if (fmClipCount > 0) {
        addItem(CTX_PASTE, "Yapistir (Ctrl+V)");
    }
    if (fe) {
        addItem(CTX_RENAME, "Adlandir (R)");
        addItem(CTX_INFO,   "Ozellikler (I)");
        addItem(CTX_DELETE, "Sil (Del)");
    }

    fmCtxOpen = (fmCtxCount > 0);
    desktopNeedsRedraw = true;
}

static void fmExecuteContextAction(FmCtxAction act) {
    fmCtxOpen = false;
    FmEntry *fe = getFocusedEntry();
    switch (act) {
        case CTX_OPEN:
        case CTX_RUN:
            if (fe) fmRunOrExecuteEntry(*fe);
            break;
        case CTX_PREVIEW:
            if (fe) fmOpenModalPreview(*fe);
            break;
        case CTX_EDIT:
            if (fe && !fe->isDir) editFile(fe->name);
            break;
        case CTX_COPY:
            fmCopyOrCutSelection(false);
            break;
        case CTX_CUT:
            fmCopyOrCutSelection(true);
            break;
        case CTX_PASTE:
            fmPasteClipboard();
            break;
        case CTX_RENAME:
            if (fe) {
                fmDialogMode  = DLG_RENAME;
                fmDialogInput = String(fe->name);
                desktopNeedsRedraw = true;
            }
            break;
        case CTX_INFO:
            if (fe) showFileMetadata(fe->name);
            break;
        case CTX_DELETE:
            if (fe || countSelectedEntries() > 0) {
                fmDialogMode = DLG_CONFIRM_DELETE;
                desktopNeedsRedraw = true;
            }
            break;
    }
}

// ============================================================
// === WINDOW GEOMETRY ===
// ============================================================
struct FmGeom {
    int ox, oy, innerW, innerH;
    int tbY, tbH;
    int bUpX, bNewFX, bNewDX, bPasteX, bSortX, bPrevX;
    int pathY, pathH;
    int listX, listY, listW, listH, lineH, maxVis;
    int sbX, sbW;
    int prevX, prevW;
    bool hasPreviewPane;
    int statusY, statusH;
};

static FmGeom computeFmGeom(const Window &w) {
    FmGeom g;
    g.ox       = w.x + 2;
    g.oy       = w.y + 17;
    g.innerW   = w.w - 4;
    g.innerH   = w.h - 19;
    g.tbY      = g.oy;
    g.tbH      = 17;
    g.bUpX     = g.ox + 2;          // 16px "[<]"
    g.bNewFX   = g.bUpX + 18;       // 24px "+F"
    g.bNewDX   = g.bNewFX + 26;     // 24px "+D"
    g.bPasteX  = g.bNewDX + 26;     // 28px "Pst"
    g.bSortX   = g.bPasteX + 30;    // 32px "Ad/By"
    g.bPrevX   = g.bSortX + 34;     // 28px "Prv"

    g.pathY    = g.tbY + g.tbH + 1;
    g.pathH    = 13;
    g.statusH  = 12;
    g.statusY  = g.oy + g.innerH - g.statusH;
    g.listY    = g.pathY + g.pathH + 1;
    g.listH    = max(20, g.statusY - g.listY);
    g.lineH    = 11;
    g.maxVis   = max(1, g.listH / g.lineH);

    g.hasPreviewPane = fmShowPreview && (g.innerW >= 290);
    g.prevW          = g.hasPreviewPane ? min(150, g.innerW / 3) : 0;
    g.sbW            = 6;
    g.listX          = g.ox;
    g.listW          = max(80, g.innerW - g.prevW - g.sbW);
    g.sbX            = g.listX + g.listW;
    g.prevX          = g.sbX + g.sbW;
    return g;
}

static void ensureCursorVisible(int maxVis) {
    if (fmCursor < fmScrollTop) fmScrollTop = fmCursor;
    if (fmCursor >= fmScrollTop + maxVis) fmScrollTop = fmCursor - maxVis + 1;
    if (fmScrollTop < 0) fmScrollTop = 0;
    int maxTop = max(0, fmVisibleCount - maxVis);
    if (fmScrollTop > maxTop) fmScrollTop = maxTop;
}

// ============================================================
// === RENDERER (ADAPTIVE 3-BIT & 8-BIT VGA) ===
// ============================================================
static void drawFmBtn(const FmTheme &t, int x, int y, int w, int h, const char *txt, bool enabled, bool hovered, bool active = false) {
    uint16_t bg  = active ? t.selBg : (hovered && enabled ? t.btnHoverBg : t.btnBg);
    uint16_t bdr = active ? t.accent : (hovered && enabled ? t.accent : (enabled ? t.btnBorder : t.btnDisabled));
    uint16_t fg  = active ? t.selText : (enabled ? t.btnText : t.btnDisabled);
    videodisplay.fillRoundRect(x, y, w, h, 2, bg);
    videodisplay.drawRoundRect(x, y, w, h, 2, bdr);
    videodisplay.setTextColor(fg);
    videodisplay.setCursor(x + max(2, (w - (int)strlen(txt) * 6) / 2), y + (h - 8) / 2);
    videodisplay.print(txt);
}

void renderFileManager(Window &w) {
    if (!ensureFmBuffers()) return;
    FmTheme t = getFmTheme();
    FmGeom  g = computeFmGeom(w);

    videodisplay.setFont(NULL);
    videodisplay.setTextSize(1);

    // 1. Window Body Background
    videodisplay.fillRect(g.ox, g.oy, g.innerW, g.innerH, t.bg);

    // 2. Top Toolbar
    videodisplay.fillRect(g.ox, g.tbY, g.innerW, g.tbH, t.toolbarBg);
    videodisplay.drawFastHLine(g.ox, g.tbY + g.tbH, g.innerW, t.border);

    const char *sortLbl = (fmSortMode == FM_SORT_NAME) ? "Ad" : ((fmSortMode == FM_SORT_SIZE) ? "Boy" : "Tur");
    drawFmBtn(t, g.bUpX,    g.tbY + 2, 16, 13, "<",   currentFilePath != "/", fmHoverBtn == 0);
    drawFmBtn(t, g.bNewFX,  g.tbY + 2, 24, 13, "+F",  true,                   fmHoverBtn == 1);
    drawFmBtn(t, g.bNewDX,  g.tbY + 2, 24, 13, "+D",  true,                   fmHoverBtn == 2);
    drawFmBtn(t, g.bPasteX, g.tbY + 2, 28, 13, "Pst", fmClipCount > 0,        fmHoverBtn == 3);
    drawFmBtn(t, g.bSortX,  g.tbY + 2, 32, 13, sortLbl, true,                 fmHoverBtn == 4);
    drawFmBtn(t, g.bPrevX,  g.tbY + 2, 28, 13, "Prv", true,                   fmHoverBtn == 5, fmShowPreview);

    // Right side of toolbar: Storage & bit-mode pill
    int pillX = g.bPrevX + 34;
    if (pillX + 42 < g.ox + g.innerW) {
        char storBuf[32];
        snprintf(storBuf, sizeof(storBuf), "%s %db", sdCardPresent ? "SD" : "USB", vgaBitMode);
        videodisplay.setTextColor(t.textMuted);
        videodisplay.setCursor(g.ox + g.innerW - (int)strlen(storBuf) * 6 - 4, g.tbY + 5);
        videodisplay.print(storBuf);
    }

    // 3. Path & Filter Breadcrumb Strip
    videodisplay.fillRect(g.ox, g.pathY, g.innerW, g.pathH, t.previewBg);
    videodisplay.drawFastHLine(g.ox, g.pathY + g.pathH, g.innerW, t.border);
    videodisplay.setTextColor(t.accent);
    videodisplay.setCursor(g.ox + 3, g.pathY + 3);
    String pathStr = currentFilePath;
    if (fmFilterText.length() > 0) pathStr += " [Ara:" + fmFilterText + "]";
    int maxPathChars = max(10, (g.innerW - 8) / 6);
    if ((int)pathStr.length() > maxPathChars) pathStr = ".." + pathStr.substring(pathStr.length() - maxPathChars + 2);
    videodisplay.print(pathStr.c_str());

    // 4. Quick-Preview Modal (replaces list+preview cleanly while active)
    if (fmModalPreviewActive) {
        videodisplay.fillRect(g.ox, g.listY, g.innerW, g.listH, t.previewBg);
        videodisplay.drawRect(g.ox + 2, g.listY + 2, g.innerW - 4, g.listH - 4, t.modalBorder);
        videodisplay.setTextColor(t.accent);
        videodisplay.setCursor(g.ox + 6, g.listY + 5);
        String hdr = "ONIZLEME: " + fmModalPreviewPath;
        int maxH = max(10, (g.innerW - 14) / 6);
        if ((int)hdr.length() > maxH) hdr = hdr.substring(0, maxH - 2) + "..";
        videodisplay.print(hdr.c_str());
        videodisplay.drawFastHLine(g.ox + 3, g.listY + 15, g.innerW - 6, t.border);

        if (fmModalPreviewIsBmp) {
            int cx = g.ox + max(6, (g.innerW - min(fmPreviewBmpW > 0 ? fmPreviewBmpW : 100, g.innerW - 12)) / 2);
            int cy = g.listY + 18;
            renderBMP(fmModalPreviewPath.c_str(), cx, cy, true);
        } else if (fmPreviewBuf) {
            int y = g.listY + 18;
            int maxCols = max(12, (g.innerW - 14) / 6);
            int maxRows = max(1, (g.listH - 22) / 10);
            int curLine = 0;
            const char *p = fmPreviewBuf;
            char lineBuf[112];
            while (*p && curLine < fmModalPreviewScroll + maxRows) {
                int k = 0;
                while (*p && *p != '\n' && k < maxCols && k < (int)sizeof(lineBuf) - 1) {
                    lineBuf[k++] = *p++;
                }
                if (*p == '\n') p++;
                lineBuf[k] = '\0';
                if (curLine >= fmModalPreviewScroll) {
                    videodisplay.setTextColor(t.textPrimary);
                    videodisplay.setCursor(g.ox + 6, y);
                    videodisplay.print(lineBuf);
                    y += 10;
                }
                curLine++;
            }
        }
    } else {
        // 5. File List Pane
        ensureCursorVisible(g.maxVis);

        if (fmVisibleCount == 0) {
            videodisplay.setTextColor(t.textMuted);
            videodisplay.setCursor(g.listX + 8, g.listY + 12);
            videodisplay.print(fmFilterText.length() > 0 ? "(Eslesen dosya yok)" : "(Klasor bos)");
        } else {
            for (int r = 0; r < g.maxVis && (fmScrollTop + r) < fmVisibleCount; r++) {
                int rowIdx = fmScrollTop + r;
                const FmEntry &e = fmEntries[fmVisibleIdx[rowIdx]];
                int ry = g.listY + r * g.lineH;

                bool isCur = (rowIdx == fmCursor);
                bool isMul = e.selected;
                bool isHov = (rowIdx == fmHoverRow && !isCur);

                uint16_t fg;
                if (isCur) {
                    videodisplay.fillRect(g.listX, ry, g.listW, g.lineH, t.selBg);
                    fg = t.selText;
                } else if (isMul) {
                    videodisplay.fillRect(g.listX, ry, g.listW, g.lineH, t.multiBg);
                    fg = t.multiText;
                } else if (isHov) {
                    videodisplay.fillRect(g.listX, ry, g.listW, g.lineH, t.hoverBg);
                    if (vgaBitMode == 3) videodisplay.drawRect(g.listX, ry, g.listW, g.lineH, t.hoverBorder);
                    fg = t.textPrimary;
                } else {
                    fg = kindColor(t, e.kind);
                }

                // Multi-select checkbox mark or cursor arrow
                videodisplay.setCursor(g.listX + 2, ry + 2);
                videodisplay.setTextColor(isCur ? t.selText : (isMul ? t.okColor : t.textMuted));
                if (isMul) videodisplay.print("*");
                else if (isCur) videodisplay.print(">");
                else videodisplay.print(" ");

                // Type badge [DIR]/[EYU]/...
                videodisplay.setCursor(g.listX + 10, ry + 2);
                videodisplay.setTextColor(isCur ? t.selText : kindColor(t, e.kind));
                videodisplay.print(kindBadge(e.kind));

                // Size column on right of list pane
                char szBuf[10] = "";
                int szW = 0;
                if (!e.isDir) {
                    formatSizeCompact(e.size, szBuf, sizeof(szBuf));
                    szW = (int)strlen(szBuf) * 6 + 4;
                    videodisplay.setTextColor(isCur ? t.selText : t.textMuted);
                    videodisplay.setCursor(g.listX + g.listW - szW + 2, ry + 2);
                    videodisplay.print(szBuf);
                }

                // Filename (truncated cleanly before size column)
                int nameX = g.listX + 32;
                int maxNameChars = max(4, (g.listW - 34 - szW) / 6);
                String nm = String(e.name);
                if ((int)nm.length() > maxNameChars) nm = nm.substring(0, maxNameChars - 2) + "..";
                videodisplay.setTextColor(fg);
                videodisplay.setCursor(nameX, ry + 2);
                videodisplay.print(nm.c_str());
            }
        }

        // Scrollbar
        videodisplay.fillRect(g.sbX, g.listY, g.sbW, g.listH, t.toolbarBg);
        if (fmVisibleCount > g.maxVis) {
            int thumbH = max(12, (g.listH * g.maxVis) / fmVisibleCount);
            int maxTop = max(1, fmVisibleCount - g.maxVis);
            int thumbY = g.listY + ((g.listH - thumbH) * fmScrollTop) / maxTop;
            videodisplay.fillRect(g.sbX + 1, thumbY, g.sbW - 2, thumbH, t.accent);
        }

        // 6. Right Live Preview Split Pane
        if (g.hasPreviewPane) {
            videodisplay.fillRect(g.prevX, g.listY, g.prevW, g.listH, t.previewBg);
            videodisplay.drawFastVLine(g.prevX, g.listY, g.listH, t.border);

            FmEntry *fe = getFocusedEntry();
            if (fe) {
                loadPreviewForEntry(fmVisibleIdx[fmCursor]);
                int px = g.prevX + 4;
                int py = g.listY + 4;
                int maxPCols = max(6, (g.prevW - 8) / 6);

                // Badge + Name
                videodisplay.setTextColor(kindColor(t, fe->kind));
                videodisplay.setCursor(px, py);
                videodisplay.print("["); videodisplay.print(kindBadge(fe->kind)); videodisplay.print("]");
                py += 11;

                String nm = String(fe->name);
                if ((int)nm.length() > maxPCols) nm = nm.substring(0, maxPCols - 2) + "..";
                videodisplay.setTextColor(t.textPrimary);
                videodisplay.setCursor(px, py);
                videodisplay.print(nm.c_str());
                py += 11;

                // Size / Header info
                char meta[32];
                if (fe->isDir) {
                    snprintf(meta, sizeof(meta), "%d oge", fmPreviewDirChildren);
                } else if (fe->kind == FM_KIND_IMAGE && fmPreviewHeader[0]) {
                    strncpy(meta, fmPreviewHeader, sizeof(meta) - 1);
                    meta[sizeof(meta) - 1] = '\0';
                } else {
                    formatSizeCompact(fe->size, meta, sizeof(meta));
                }
                videodisplay.setTextColor(t.textMuted);
                videodisplay.setCursor(px, py);
                videodisplay.print(meta);
                py += 10;
                videodisplay.drawFastHLine(g.prevX + 2, py, g.prevW - 4, t.border);
                py += 4;

                // Text / Script live snippet
                if ((fe->kind == FM_KIND_TEXT || fe->kind == FM_KIND_SCRIPT) && fmPreviewBuf && fmPreviewBuf[0]) {
                    const char *p = fmPreviewBuf;
                    char lb[48];
                    while (*p && py + 9 < g.listY + g.listH) {
                        int k = 0;
                        while (*p && *p != '\n' && k < maxPCols && k < (int)sizeof(lb) - 1) lb[k++] = *p++;
                        if (*p == '\n') p++;
                        lb[k] = '\0';
                        videodisplay.setTextColor(t.textPrimary);
                        videodisplay.setCursor(px, py);
                        videodisplay.print(lb);
                        py += 9;
                    }
                } else if (fe->kind == FM_KIND_IMAGE) {
                    videodisplay.setTextColor(t.kindImage);
                    videodisplay.setCursor(px, py + 4);
                    videodisplay.print("BMP Gorsel");
                    videodisplay.setTextColor(t.textMuted);
                    videodisplay.setCursor(px, py + 16);
                    videodisplay.print("Onizle: M->Onizle");
                } else if (isRunnableKind(fe->kind)) {
                    videodisplay.setTextColor(t.okColor);
                    videodisplay.setCursor(px, py + 4);
                    videodisplay.print("Enter: Calistir");
                    videodisplay.setTextColor(t.textMuted);
                    videodisplay.setCursor(px, py + 16);
                    videodisplay.print("M: Sag Tik Menu");
                }
            }
        }
    }

    // 7. Bottom Status Bar
    videodisplay.fillRect(g.ox, g.statusY, g.innerW, g.statusH, t.statusBg);
    videodisplay.drawFastHLine(g.ox, g.statusY, g.innerW, t.border);

    String statusLine;
    uint16_t statusCol = t.textMuted;
    if (fmStatusToast.length() > 0 && millis() < fmToastUntil) {
        statusLine = fmStatusToast;
        statusCol  = t.accent;
    } else if (fmModalPreviewActive) {
        statusLine = "ONIZLEME: Yukari/Asagi=Kaydir | E=Duzenle | Esc=Kapat";
        statusCol  = t.accent;
    } else if (audioPlaying) {
        statusLine = "[SES] " + audioCurrentFile + " | Q:Durdur | M:Menu";
        statusCol  = t.kindAudio;
    } else {
        int selCnt = countSelectedEntries();
        char sb[96];
        if (selCnt > 0) {
            snprintf(sb, sizeof(sb), "Secili:%d/%d | C:Kop X:Kes V:Yap Del:Sil M:Menu", selCnt, fmVisibleCount);
            statusCol = t.okColor;
        } else if (fmClipCount > 0) {
            snprintf(sb, sizeof(sb), "%d oge | Pano:%d(%s) V:Yapistir | M:Menu /:Ara",
                     fmVisibleCount, fmClipCount, fmClipIsCut ? "KES" : "KOP");
            statusCol = t.accent;
        } else {
            snprintf(sb, sizeof(sb), "%d oge | M:Menu Ctrl+A:Tumu P:Onizle /:Ara", fmVisibleCount);
        }
        statusLine = String(sb);
    }
    int maxStat = max(10, (g.innerW - 6) / 6);
    if ((int)statusLine.length() > maxStat) statusLine = statusLine.substring(0, maxStat - 2) + "..";
    videodisplay.setTextColor(statusCol);
    videodisplay.setCursor(g.ox + 3, g.statusY + 2);
    videodisplay.print(statusLine.c_str());

    // 8. Context Menu Overlay (Mouse Right-Click or Keyboard M/Menu/F10)
    if (fmCtxOpen && fmCtxCount > 0) {
        const int MW = 122;
        const int MH = fmCtxCount * 11 + 4;
        int mx = constrain(fmCtxX, g.ox + 2, max(g.ox + 2, g.ox + g.innerW - MW - 2));
        int my = constrain(fmCtxY, g.listY + 2, max(g.listY + 2, g.statusY - MH - 2));

        videodisplay.fillRect(mx, my, MW, MH, t.modalBg);
        videodisplay.drawRect(mx, my, MW, MH, t.modalBorder);

        for (int i = 0; i < fmCtxCount; i++) {
            int iy = my + 2 + i * 11;
            bool isS = (i == fmCtxSel);
            if (isS) {
                videodisplay.fillRect(mx + 2, iy, MW - 4, 11, t.selBg);
                videodisplay.setTextColor(t.selText);
            } else {
                videodisplay.setTextColor(fmCtxItems[i].action == CTX_DELETE ? t.danger : t.textPrimary);
            }
            videodisplay.setCursor(mx + 6, iy + 2);
            videodisplay.print(fmCtxItems[i].label);
        }
    }

    // 9. Inline Modal Dialog (New File / New Folder / Rename / Filter / Confirm Delete)
    if (fmDialogMode != DLG_NONE) {
        int dw = min(250, g.innerW - 16);
        int dh = 48;
        int dx = g.ox + (g.innerW - dw) / 2;
        int dy = g.listY + max(6, (g.listH - dh) / 2);

        videodisplay.fillRect(dx, dy, dw, dh, t.modalBg);
        videodisplay.drawRect(dx, dy, dw, dh, fmDialogMode == DLG_CONFIRM_DELETE ? t.danger : t.modalBorder);

        videodisplay.setTextColor(fmDialogMode == DLG_CONFIRM_DELETE ? t.danger : t.accent);
        videodisplay.setCursor(dx + 6, dy + 6);
        if (fmDialogMode == DLG_NEW_FILE)            videodisplay.print("Yeni dosya adi:");
        else if (fmDialogMode == DLG_NEW_DIR)        videodisplay.print("Yeni klasor adi:");
        else if (fmDialogMode == DLG_RENAME)         videodisplay.print("Yeni ad giriniz:");
        else if (fmDialogMode == DLG_FILTER)         videodisplay.print("Dosya ara / filtrele:");
        else if (fmDialogMode == DLG_CONFIRM_DELETE) {
            int cnt = max(1, countSelectedEntries());
            char cb[40];
            snprintf(cb, sizeof(cb), "%d oge kalici silinsin mi?", cnt);
            videodisplay.print(cb);
        }

        if (fmDialogMode == DLG_CONFIRM_DELETE) {
            videodisplay.setTextColor(t.textPrimary);
            videodisplay.setCursor(dx + 6, dy + 22);
            FmEntry *fe = getFocusedEntry();
            if (countSelectedEntries() <= 1 && fe) {
                String nm = String(fe->name);
                int mc = (dw - 12) / 6;
                if ((int)nm.length() > mc) nm = nm.substring(0, mc - 2) + "..";
                videodisplay.print(nm.c_str());
            } else {
                videodisplay.print("(Secili tum ogeler ve alt klasorler)");
            }
            videodisplay.setTextColor(t.okColor);
            videodisplay.setCursor(dx + 6, dy + 36);
            videodisplay.print("Enter/Y=Evet   Esc/N=Hayir");
        } else {
            videodisplay.fillRect(dx + 5, dy + 18, dw - 10, 14, t.bg);
            videodisplay.drawRect(dx + 5, dy + 18, dw - 10, 14, t.border);
            String disp = fmDialogInput;
            int maxIn = max(6, (dw - 18) / 6);
            if ((int)disp.length() > maxIn - 1) disp = ".." + disp.substring(disp.length() - maxIn + 3);
            if ((millis() / 420) % 2 == 0) disp += "_";
            videodisplay.setTextColor(t.textPrimary);
            videodisplay.setCursor(dx + 8, dy + 21);
            videodisplay.print(disp.c_str());
            videodisplay.setTextColor(t.textMuted);
            videodisplay.setCursor(dx + 6, dy + 36);
            videodisplay.print("Enter=Onayla   Esc=Iptal");
        }
    }
}

// ============================================================
// === LIFECYCLE ===
// ============================================================
void openFileManager(const String &startPath) {
    if (!sdCardPresent && !usbPresent) {
        desktopMessage = "Hafiza (SD/USB) bulunamadi!";
        desktopNeedsRedraw = true;
        return;
    }
    ensureFmBuffers();
    showFileManager      = false; // Movable window mode (no longer hijacks fullscreen!)
    fmCtxOpen            = false;
    fmDialogMode         = DLG_NONE;
    fmModalPreviewActive = false;
    fmFilterText         = "";
    fmCursor             = 0;
    fmAnchor             = 0;
    fmScrollTop          = 0;
    if (startPath.length() > 0) currentFilePath = startPath;
    else if (currentFilePath.length() == 0) currentFilePath = "/";

    int ww = min(560, SCREEN_WIDTH - 14);
    int wh = min(380, SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 10);
    createWindow("File Manager", FILEMANAGER_FULL_NAME,
                 (SCREEN_WIDTH - ww) / 2,
                 STATUS_BAR_HEIGHT + max(2, (SCREEN_HEIGHT - STATUS_BAR_HEIGHT - wh) / 2),
                 ww, wh);
    scanFiles();
    desktopNeedsRedraw = true;
}

void closeFileManager() {
    fmCtxOpen            = false;
    fmDialogMode         = DLG_NONE;
    fmModalPreviewActive = false;
    showFileManager      = false;
}

// ============================================================
// === MOUSE & KEYBOARD INPUT HANDLERS ===
// ============================================================
static int hitTestToolbarBtn(const FmGeom &g, int mx, int my) {
    if (my < g.tbY + 1 || my > g.tbY + g.tbH - 1) return -1;
    if (mx >= g.bUpX    && mx <= g.bUpX + 16)    return 0;
    if (mx >= g.bNewFX  && mx <= g.bNewFX + 24)  return 1;
    if (mx >= g.bNewDX  && mx <= g.bNewDX + 24)  return 2;
    if (mx >= g.bPasteX && mx <= g.bPasteX + 28) return 3;
    if (mx >= g.bSortX  && mx <= g.bSortX + 32)  return 4;
    if (mx >= g.bPrevX  && mx <= g.bPrevX + 28)  return 5;
    return -1;
}

static int hitTestListRow(const FmGeom &g, int mx, int my) {
    if (mx < g.listX || mx >= g.listX + g.listW) return -1;
    if (my < g.listY || my >= g.listY + g.listH) return -1;
    int r = (my - g.listY) / g.lineH;
    int real = fmScrollTop + r;
    if (real >= 0 && real < fmVisibleCount) return real;
    return -1;
}

bool handleFileManagerMouseMove(Window &w, int mx, int my) {
    if (!fmBuffersInit) return false;
    FmGeom g = computeFmGeom(w);

    // Context menu hover
    if (fmCtxOpen && fmCtxCount > 0) {
        const int MW = 122;
        const int MH = fmCtxCount * 11 + 4;
        int cmx = constrain(fmCtxX, g.ox + 2, max(g.ox + 2, g.ox + g.innerW - MW - 2));
        int cmy = constrain(fmCtxY, g.listY + 2, max(g.listY + 2, g.statusY - MH - 2));
        if (mx >= cmx && mx <= cmx + MW && my >= cmy && my <= cmy + MH) {
            int sel = (my - cmy - 2) / 11;
            if (sel >= 0 && sel < fmCtxCount && sel != fmCtxSel) {
                fmCtxSel = sel;
                return true;
            }
        }
        return false;
    }

    int newBtn = hitTestToolbarBtn(g, mx, my);
    int newRow = (fmDialogMode == DLG_NONE && !fmModalPreviewActive) ? hitTestListRow(g, mx, my) : -1;
    bool changed = (newBtn != fmHoverBtn) || (newRow != fmHoverRow);
    fmHoverBtn = newBtn;
    fmHoverRow = newRow;
    return changed;
}

bool handleFileManagerClick(Window &w, int mx, int my, bool ctrlHeld, bool shiftHeld) {
    if (!ensureFmBuffers()) return false;
    FmGeom g = computeFmGeom(w);

    // 1. Context Menu Click
    if (fmCtxOpen && fmCtxCount > 0) {
        const int MW = 122;
        const int MH = fmCtxCount * 11 + 4;
        int cmx = constrain(fmCtxX, g.ox + 2, max(g.ox + 2, g.ox + g.innerW - MW - 2));
        int cmy = constrain(fmCtxY, g.listY + 2, max(g.listY + 2, g.statusY - MH - 2));
        if (mx >= cmx && mx <= cmx + MW && my >= cmy && my <= cmy + MH) {
            int sel = (my - cmy - 2) / 11;
            if (sel >= 0 && sel < fmCtxCount) {
                fmExecuteContextAction(fmCtxItems[sel].action);
                return true;
            }
        }
        fmCtxOpen = false;
        desktopNeedsRedraw = true;
        return true;
    }

    // 2. Preview Modal Click (click outside closes or ignores)
    if (fmModalPreviewActive) {
        fmModalPreviewActive = false;
        desktopNeedsRedraw = true;
        return true;
    }

    // 3. Toolbar Button Clicks
    int btn = hitTestToolbarBtn(g, mx, my);
    if (btn == 0) { fmGoParentDir(); return true; }
    if (btn == 1) { fmDialogMode = DLG_NEW_FILE; fmDialogInput = ""; desktopNeedsRedraw = true; return true; }
    if (btn == 2) { fmDialogMode = DLG_NEW_DIR;  fmDialogInput = ""; desktopNeedsRedraw = true; return true; }
    if (btn == 3) { fmPasteClipboard(); return true; }
    if (btn == 4) {
        fmSortMode = (FmSortMode)((fmSortMode + 1) % 3);
        sortEntries();
        rebuildFilteredList();
        desktopNeedsRedraw = true;
        return true;
    }
    if (btn == 5) {
        fmShowPreview = !fmShowPreview;
        desktopNeedsRedraw = true;
        return true;
    }

    // 4. Scrollbar jump
    if (mx >= g.sbX && mx <= g.sbX + g.sbW && my >= g.listY && my <= g.listY + g.listH && fmVisibleCount > g.maxVis) {
        float ratio = (float)(my - g.listY) / (float)max(1, g.listH);
        fmScrollTop = constrain((int)(ratio * (fmVisibleCount - g.maxVis)), 0, fmVisibleCount - g.maxVis);
        desktopNeedsRedraw = true;
        return true;
    }

    // 5. File List Click (Ctrl+Click toggle, Shift+Click range, Double-Click open)
    int row = hitTestListRow(g, mx, my);
    if (row >= 0) {
        uint32_t now = millis();
        if (shiftHeld) {
            fmCursor = row;
            selectRange(fmAnchor, fmCursor);
        } else if (ctrlHeld) {
            fmCursor = row;
            fmAnchor = row;
            FmEntry &e = fmEntries[fmVisibleIdx[row]];
            e.selected = !e.selected;
        } else {
            bool isDouble = (row == fmLastClickRow && (now - fmLastClickMs) < 420);
            fmLastClickRow = row;
            fmLastClickMs  = now;
            clearAllSelection();
            fmCursor = row;
            fmAnchor = row;
            selectedFile = fmCursor;
            if (isDouble) {
                FmEntry *fe = getFocusedEntry();
                if (fe) fmRunOrExecuteEntry(*fe);
            }
        }
        fmPreviewCachedEntry = -1;
        desktopNeedsRedraw   = true;
        return true;
    }
    return true;
}

bool handleFileManagerRightClick(Window &w, int mx, int my) {
    if (!ensureFmBuffers()) return false;
    if (fmDialogMode != DLG_NONE || fmModalPreviewActive) return true;

    FmGeom g = computeFmGeom(w);
    int row = hitTestListRow(g, mx, my);
    if (row >= 0) {
        // Preserve multi-selection if right-clicking an already-selected item!
        if (!fmEntries[fmVisibleIdx[row]].selected) {
            clearAllSelection();
        }
        fmCursor = row;
        fmAnchor = row;
        selectedFile = fmCursor;
        fmBuildContextMenu(mx, my);
        return true;
    }
    // Right-click in empty area: still allow Paste if clipboard has items
    if (fmClipCount > 0) {
        fmBuildContextMenu(mx, my);
        return true;
    }
    fmCtxOpen = false;
    desktopNeedsRedraw = true;
    return true;
}

void handleFileManagerWheel(int delta) {
    if (!fmBuffersInit) return;
    if (fmModalPreviewActive) {
        fmModalPreviewScroll = max(0, fmModalPreviewScroll - delta * 3);
        desktopNeedsRedraw = true;
        return;
    }
    fmScrollTop -= delta * 3;
    int maxVis = 14;
    if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "File Manager") == 0) {
        maxVis = computeFmGeom(windows[focusedWindowIndex]).maxVis;
    }
    fmScrollTop = constrain(fmScrollTop, 0, max(0, fmVisibleCount - maxVis));
    desktopNeedsRedraw = true;
}

bool handleFileManagerEscape() {
    if (fmCtxOpen) {
        fmCtxOpen = false;
        desktopNeedsRedraw = true;
        return true;
    }
    if (fmDialogMode != DLG_NONE) {
        fmDialogMode = DLG_NONE;
        fmDialogInput = "";
        desktopNeedsRedraw = true;
        return true;
    }
    if (fmModalPreviewActive) {
        fmModalPreviewActive = false;
        desktopNeedsRedraw = true;
        return true;
    }
    if (fmFilterText.length() > 0) {
        fmFilterText = "";
        rebuildFilteredList();
        desktopNeedsRedraw = true;
        return true;
    }
    if (countSelectedEntries() > 0) {
        clearAllSelection();
        desktopNeedsRedraw = true;
        return true;
    }
    if (currentFilePath != "/") {
        fmGoParentDir();
        return true;
    }
    return false; // At root with no modals -> allow Window Manager to close window
}

void handleFileManagerInputKey(ParsedKey key) {
    if (!ensureFmBuffers()) return;

    // 1. Inline Modal Dialog Mode
    if (fmDialogMode != DLG_NONE) {
        if (fmDialogMode == DLG_CONFIRM_DELETE) {
            if (key.isEnter || key.printableChar == 'y' || key.printableChar == 'Y' || key.printableChar == 'e' || key.printableChar == 'E') {
                fmDialogMode = DLG_NONE;
                fmExecuteDeleteConfirmed();
            } else if (key.isEscape || key.printableChar == 'n' || key.printableChar == 'N' || key.printableChar == 'h' || key.printableChar == 'H') {
                fmDialogMode = DLG_NONE;
                desktopNeedsRedraw = true;
            }
            return;
        }
        if (key.isEnter) {
            String val = fmDialogInput;
            val.trim();
            FmDialogMode mode = fmDialogMode;
            fmDialogMode  = DLG_NONE;
            fmDialogInput = "";
            if (mode == DLG_FILTER) {
                fmFilterText = val;
                rebuildFilteredList();
                desktopNeedsRedraw = true;
                return;
            }
            if (val.length() > 0) {
                if (mode == DLG_NEW_FILE) {
                    if (val.indexOf('.') == -1) val += ".txt";
                    String fp = fmJoinPath(currentFilePath, val.c_str());
                    bool locked = takeSdLock();
                    File f = SD.open(fp, FILE_WRITE);
                    if (f) f.close();
                    if (locked) giveSdLock();
                    scanFiles();
                    fmSetToast("Olusturuldu: " + val);
                } else if (mode == DLG_NEW_DIR) {
                    String fp = fmJoinPath(currentFilePath, val.c_str());
                    bool locked = takeSdLock();
                    bool ok = SD.mkdir(fp);
                    if (locked) giveSdLock();
                    scanFiles();
                    fmSetToast(ok ? ("Klasor: " + val) : "Klasor olusturulamadi!");
                } else if (mode == DLG_RENAME) {
                    if (FmEntry *fe = getFocusedEntry()) {
                        renameFile(fe->name, val);
                    }
                }
            }
            desktopNeedsRedraw = true;
            return;
        }
        if (key.isBackspace) {
            if (fmDialogInput.length() > 0) {
                fmDialogInput.remove(fmDialogInput.length() - 1);
                if (fmDialogMode == DLG_FILTER) {
                    fmFilterText = fmDialogInput;
                    rebuildFilteredList();
                }
                desktopNeedsRedraw = true;
            }
            return;
        }
        if (key.printableChar >= 32 && key.printableChar <= 126 && fmDialogInput.length() < 80) {
            fmDialogInput += key.printableChar;
            if (fmDialogMode == DLG_FILTER) {
                fmFilterText = fmDialogInput;
                rebuildFilteredList();
            }
            desktopNeedsRedraw = true;
        }
        return;
    }

    // 2. Context Menu Keyboard Navigation
    if (fmCtxOpen) {
        if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0)) {
            fmCtxSel = (fmCtxSel > 0) ? (fmCtxSel - 1) : (fmCtxCount - 1);
            desktopNeedsRedraw = true;
        } else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1)) {
            fmCtxSel = (fmCtxSel + 1) % fmCtxCount;
            desktopNeedsRedraw = true;
        } else if (key.isEnter) {
            if (fmCtxSel >= 0 && fmCtxSel < fmCtxCount) {
                fmExecuteContextAction(fmCtxItems[fmCtxSel].action);
            }
        }
        return;
    }

    // 3. Quick-Preview Modal Navigation
    if (fmModalPreviewActive) {
        if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0)) {
            if (fmModalPreviewScroll > 0) fmModalPreviewScroll--;
            desktopNeedsRedraw = true;
        } else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1)) {
            fmModalPreviewScroll++;
            desktopNeedsRedraw = true;
        } else if (key.normalizedKey == "PGUP") {
            fmModalPreviewScroll = max(0, fmModalPreviewScroll - 10);
            desktopNeedsRedraw = true;
        } else if (key.normalizedKey == "PGDN") {
            fmModalPreviewScroll += 10;
            desktopNeedsRedraw = true;
        } else if (key.printableChar == 'e' || key.printableChar == 'E') {
            fmModalPreviewActive = false;
            editFile(fmModalPreviewPath);
        }
        return;
    }

    // 4. Normal File Manager Navigation & Shortcuts
    bool shiftHeld = key.isShift || heldKeys[0xE1] || heldKeys[0xE5];
    bool ctrlHeld  = key.isCtrl  || heldKeys[0xE0] || heldKeys[0xE4];
    int maxVis = 14;
    Window *fmWin = nullptr;
    if (focusedWindowIndex != -1 && strcmp(windows[focusedWindowIndex].appName, "File Manager") == 0) {
        fmWin  = &windows[focusedWindowIndex];
        maxVis = computeFmGeom(*fmWin).maxVis;
    }

    // Ctrl+A: Select All (or clear if all already selected)
    if (ctrlHeld && (key.printableChar == 'a' || key.printableChar == 'A')) {
        bool allSel = (fmVisibleCount > 0 && countSelectedEntries() == fmVisibleCount);
        for (int i = 0; i < fmVisibleCount; i++) {
            fmEntries[fmVisibleIdx[i]].selected = !allSel;
        }
        desktopNeedsRedraw = true;
        return;
    }

    // Ctrl+C / C: Copy
    if ((ctrlHeld && (key.printableChar == 'c' || key.printableChar == 'C')) || (!ctrlHeld && (key.printableChar == 'c' || key.printableChar == 'C'))) {
        fmCopyOrCutSelection(false);
        return;
    }

    // Ctrl+X / X: Cut
    if ((ctrlHeld && (key.printableChar == 'x' || key.printableChar == 'X')) || (!ctrlHeld && (key.printableChar == 'x' || key.printableChar == 'X'))) {
        fmCopyOrCutSelection(true);
        return;
    }

    // Ctrl+V / V: Paste
    if ((ctrlHeld && (key.printableChar == 'v' || key.printableChar == 'V')) || (!ctrlHeld && (key.printableChar == 'v' || key.printableChar == 'V'))) {
        fmPasteClipboard();
        return;
    }

    // Ctrl+F / '/': Search/Filter
    if ((ctrlHeld && (key.printableChar == 'f' || key.printableChar == 'F')) || key.printableChar == '/') {
        fmDialogMode  = DLG_FILTER;
        fmDialogInput = fmFilterText;
        desktopNeedsRedraw = true;
        return;
    }

    // Open Context Menu via Keyboard: M, Menu/Apps key, F10, Shift+F10
    if (key.normalizedKey == "MENU" || key.normalizedKey == "F10" ||
        key.printableChar == 'm' || key.printableChar == 'M') {
        int cx = 60, cy = 80;
        if (fmWin) {
            FmGeom g = computeFmGeom(*fmWin);
            cx = g.listX + 36;
            cy = g.listY + (fmCursor - fmScrollTop) * g.lineH + 6;
        }
        fmBuildContextMenu(cx, cy);
        return;
    }

    // Space: Toggle selection on focused item
    if (key.printableChar == ' ') {
        if (FmEntry *fe = getFocusedEntry()) {
            fe->selected = !fe->selected;
            fmAnchor = fmCursor;
            desktopNeedsRedraw = true;
        }
        return;
    }

    // Movement with optional Shift range-select
    auto moveCursor = [&](int target) {
        if (fmVisibleCount == 0) return;
        fmCursor = constrain(target, 0, fmVisibleCount - 1);
        if (shiftHeld) {
            selectRange(fmAnchor, fmCursor);
        } else {
            fmAnchor = fmCursor;
        }
        selectedFile = fmCursor;
        ensureCursorVisible(maxVis);
        fmPreviewCachedEntry = -1;
        desktopNeedsRedraw = true;
    };

    if (key.normalizedKey == "UP" || (key.isArrow && key.arrowDirection == 0)) {
        moveCursor(fmCursor - 1);
    } else if (key.normalizedKey == "DOWN" || (key.isArrow && key.arrowDirection == 1)) {
        moveCursor(fmCursor + 1);
    } else if (key.normalizedKey == "PGUP") {
        moveCursor(fmCursor - maxVis);
    } else if (key.normalizedKey == "PGDN") {
        moveCursor(fmCursor + maxVis);
    } else if (key.normalizedKey == "HOME") {
        moveCursor(0);
    } else if (key.normalizedKey == "END") {
        moveCursor(fmVisibleCount - 1);
    } else if (key.isEnter) {
        if (FmEntry *fe = getFocusedEntry()) fmRunOrExecuteEntry(*fe);
    } else if (key.isBackspace || (key.isArrow && key.arrowDirection == 2)) {
        fmGoParentDir();
    } else if (key.printableChar == 'e' || key.printableChar == 'E') {
        if (FmEntry *fe = getFocusedEntry()) {
            if (!fe->isDir) editFile(fe->name);
        }
    } else if (key.printableChar == 'p' || key.printableChar == 'P') {
        if (FmEntry *fe = getFocusedEntry()) {
            if (!fe->isDir) fmOpenModalPreview(*fe);
            else { fmShowPreview = !fmShowPreview; desktopNeedsRedraw = true; }
        } else {
            fmShowPreview = !fmShowPreview;
            desktopNeedsRedraw = true;
        }
    } else if (key.normalizedKey == "F3") {
        if (FmEntry *fe = getFocusedEntry()) fmOpenModalPreview(*fe);
    } else if (key.printableChar == 'n' || key.printableChar == 'N') {
        fmDialogMode = DLG_NEW_FILE; fmDialogInput = ""; desktopNeedsRedraw = true;
    } else if (key.printableChar == 'k' || key.printableChar == 'K') {
        fmDialogMode = DLG_NEW_DIR;  fmDialogInput = ""; desktopNeedsRedraw = true;
    } else if (key.printableChar == 'r' || key.printableChar == 'R' || key.normalizedKey == "F2") {
        if (FmEntry *fe = getFocusedEntry()) {
            fmDialogMode = DLG_RENAME; fmDialogInput = String(fe->name); desktopNeedsRedraw = true;
        }
    } else if (key.printableChar == 's' || key.printableChar == 'S') {
        fmSortMode = (FmSortMode)((fmSortMode + 1) % 3);
        sortEntries();
        rebuildFilteredList();
        fmSetToast(String("Siralama: ") + (fmSortMode == FM_SORT_NAME ? "Ad" : (fmSortMode == FM_SORT_SIZE ? "Boyut" : "Tur")));
    } else if (key.printableChar == 'i' || key.printableChar == 'I') {
        if (FmEntry *fe = getFocusedEntry()) showFileMetadata(fe->name);
    } else if (key.normalizedKey == "DEL" || key.printableChar == 'd' || key.printableChar == 'D') {
        if (getFocusedEntry() || countSelectedEntries() > 0) {
            fmDialogMode = DLG_CONFIRM_DELETE;
            desktopNeedsRedraw = true;
        }
    } else if ((key.printableChar == 'q' || key.printableChar == 'Q') && audioPlaying) {
        audioStop();
        fmSetToast("Ses durduruldu.");
    }
}
