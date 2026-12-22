#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr size_t DmxSlotCount = 512;
constexpr size_t DmxPortCount = 3;
using DmxPatch = uint16_t[DmxPortCount];
using DmxFrame = uint8_t[DmxSlotCount + 1];
using DmxRenderer = void (*)(DmxFrame *frames);

void disableDmxOutputs();
bool beginDmxOutput(DmxRenderer render);
