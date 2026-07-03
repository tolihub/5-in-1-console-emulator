#ifndef NOFRENDO_HOST_H
#define NOFRENDO_HOST_H

#include <circle/types.h>

void NofrendoHostSetROMData(const u8 *pData, unsigned nSize);
void NofrendoHostBeginFrame(u16 *pFrameBuffer);
void NofrendoHostResetInput();
void NofrendoHostRequestSingleFrame();

#endif
