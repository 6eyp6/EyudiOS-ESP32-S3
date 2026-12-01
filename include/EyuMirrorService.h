#ifndef EYU_MIRROR_SERVICE_H
#define EYU_MIRROR_SERVICE_H

#include <Arduino.h>

#define EYU_MIRROR_TCP_PORT 8092

void initEyuMirror();
void startEyuMirror();
void stopEyuMirror();
void startEyuMirrorTcp();
void stopEyuMirrorTcp();
bool isEyuMirrorActive();
bool isEyuMirrorSerialActive();
bool isEyuMirrorTcpActive();
bool isEyuMirrorTcpServerRunning();
void eyuMirrorSendFrame();
void eyuMirrorProcessIncoming();

#endif // EYU_MIRROR_SERVICE_H
