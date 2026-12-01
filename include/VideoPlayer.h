#ifndef VIDEO_PLAYER_H
#define VIDEO_PLAYER_H

#include "Globals.h"

// Video Oynatıcı Durum Tanımları
extern bool videoPlaying;
extern bool videoPaused;

// Video Oynatma & Kontrol Fonksiyonları
bool playVideo(const String& path, int fps = 25, const String& audioPath = "");
void stopVideo();
void pauseVideo();
void resumeVideo();
String videoStatus();

#endif // VIDEO_PLAYER_H
