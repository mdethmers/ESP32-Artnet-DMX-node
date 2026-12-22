#pragma once

#include <Arduino.h>
#include "DmxOutput.h"

struct DiscoveredNode {
  IPAddress ip;
  char name[18];
  uint32_t lastSeen;
};

bool prepareDmxPatch(const DmxPatch &universes);
bool beginNetworkDmx(IPAddress ip, const char *name, uint8_t protocol,
                     bool dhcp);
void endNetworkDmx();
void setDmxNetworkLink(bool up);
void setDmxMergeOptions(uint8_t mode, uint8_t loss);
bool dmxDataActive(uint32_t now);
void renderNetworkDmx(DmxFrame *frames);
bool pollNetworkNodes();
size_t snapshotNetworkNodes(DiscoveredNode *nodes, size_t capacity);
