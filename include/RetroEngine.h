#ifndef RETRO_ENGINE_H
#define RETRO_ENGINE_H

#include <Arduino.h>

class RetroEngine {
public:
    RetroEngine();
    ~RetroEngine();

    bool init(String romPath);
    void update();
    void render();
    void handleInput();
    void stop();

    volatile bool isRunning;
    String currentRomPath;
    char gameTitle[17];
    uint32_t frameCount;
    float fps;
};

extern RetroEngine retroEngine;
extern volatile bool showRetro;
extern bool retroUseI2S; // false = Buzzer (varsayilan), true = I2S DAC

extern int retroRomCount;
extern String retroRomPaths[16];
extern String retroRomNames[16];
extern int retroSelectedRom;

void scanRetroRoms();
void drawRetroWindow();
void handleRetroWindowInput(struct ParsedKey key);

void openRetro(String romPath);
void closeRetro();

#endif // RETRO_ENGINE_H
