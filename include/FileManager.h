#ifndef FILE_MANAGER_H
#define FILE_MANAGER_H

#include <Arduino.h>

struct Window;
struct ParsedKey;

// ============================================================
// EyudiOS Next-Gen File Manager (Movable Window + PSRAM + 3/8-bit Adaptive)
// ============================================================

enum FmFileKind : uint8_t {
    FM_KIND_DIR = 0,
    FM_KIND_SCRIPT,   // .eyu, .bgeyu
    FM_KIND_TEXT,     // .txt, .md, .json, .log, .ini, .cfg, .html, .css, .c, .h, .cpp
    FM_KIND_AUDIO,    // .mp3, .wav, .aac, .ogg
    FM_KIND_VIDEO,    // .mjpeg, .mjpg
    FM_KIND_IMAGE,    // .bmp
    FM_KIND_ARCHIVE,  // .zip
    FM_KIND_GAME,     // .gb, .gbc, .wad
    FM_KIND_OTHER
};

enum FmSortMode : uint8_t {
    FM_SORT_NAME = 0,
    FM_SORT_SIZE,
    FM_SORT_TYPE
};

struct FmEntry {
    char       name[96];
    uint32_t   size;
    bool       isDir;
    bool       selected;
    FmFileKind kind;
};

struct FmClipItem {
    char path[160];
    char name[96];
    bool isDir;
};

// Lifecycle & Core FS Operations (backward compatible signatures)
void openFileManager(const String &startPath = "");
void closeFileManager();
void scanFiles();
void editFile(String fileName);
void showFileMetadata(String fileName);
void deleteFile(String fileName);
void renameFile(String oldName, String newName);
void copyFile(String srcPath, String dstPath);
void moveFile(String srcPath, String dstPath);

// Window Rendering & Input Integration
void renderFileManager(Window &w);
bool handleFileManagerClick(Window &w, int mx, int my, bool ctrlHeld, bool shiftHeld);
bool handleFileManagerRightClick(Window &w, int mx, int my);
bool handleFileManagerMouseMove(Window &w, int mx, int my);
void handleFileManagerWheel(int delta);
bool handleFileManagerEscape();
void handleFileManagerInputKey(ParsedKey key);

#endif // FILE_MANAGER_H
