#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr size_t DmxSlotCount = 512;
constexpr int DmxDataPin = 17;
constexpr int DmxDirectionPin = 16; // Port A
constexpr int DmxBDirectionPin = 33;
constexpr int DmxCDirectionPin = 14;

// render writes all 512 slots and reports whether loss forced a blackout.
bool beginDmxOutput(bool (*render)(uint8_t *slots, uint32_t now));
