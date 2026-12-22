#pragma once

#include <Arduino.h>
#include "DmxOutput.h"

#define FIRMWARE_VERSION "1.1.0"
#define FIRMWARE_BUILD_DATE __DATE__

enum NetworkMode : uint8_t { EthernetMode, WiFiMode, AccessPointMode, InfoMode };

struct NodeSettings {
  String nodeName = "Artnet DMX Node";
  String ssid;
  String password;
  String staticIP = "192.168.1.100";
  String subnet;
  String gateway;
  bool useStaticIP = false;
  bool screenRotation = false;
  uint8_t networkMode = EthernetMode;
  uint8_t protocolMode = 0;
  DmxPatch universes = {};
  uint8_t mergeMode = 0;
  uint8_t lossMode = 0;
};

extern NodeSettings settings;

void loadSettings();
bool saveSettings(const NodeSettings &next);
void applyLiveSettings();
IPAddress activeIPAddress();
bool isNetworkReady();
void showOtaStatus(const String &message, uint8_t red, uint8_t green, uint8_t blue);
void clearOtaStatus();
void scheduleRestart();
