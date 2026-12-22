#pragma once

#include <Arduino.h>

struct DiscoveredNode {
  IPAddress ip;
  char name[18];
  uint32_t lastSeen;
};

bool beginNetworkDmx(IPAddress ip, const char *name, uint8_t protocol, uint16_t universe,
                     bool dhcp);
void endNetworkDmx();
void setDmxNetworkLink(bool up);
void setDmxMergeOptions(uint8_t mode, uint8_t loss);
bool dmxDataActive(uint32_t now);
bool renderNetworkDmx(uint8_t *slots, uint32_t now);
bool pollNetworkNodes();
size_t snapshotNetworkNodes(DiscoveredNode *nodes, size_t capacity);
