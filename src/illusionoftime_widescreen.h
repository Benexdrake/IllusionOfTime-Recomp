/* Illusion of Time 16:9 mod (plugin "illusionoftime.widescreen"). */
#ifndef ILLUSIONOFTIME_WIDESCREEN_H
#define ILLUSIONOFTIME_WIDESCREEN_H

#include "snes/ppu.h"

enum { kIotWsFrameWidth = 398, kIotWsFrameHeight = 224 };

int IotWsActive(void);
int IotWsFrameWidth(void);
/* Call every frame in GameDrawPpuFrame, after PpuSetExtraSpace ran. */
void IotWsApplyPolicy(Ppu *ppu);

#endif
