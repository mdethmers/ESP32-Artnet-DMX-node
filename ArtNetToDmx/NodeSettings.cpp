#include "NodeSettings.h"

#include <Preferences.h>

namespace {
struct StoredSettings {
  uint8_t version;
  uint8_t networkMode;
  uint8_t protocolMode;
  uint8_t mergeMode;
  uint8_t lossMode;
  uint8_t useStaticIP;
  uint8_t screenRotation;
  uint16_t universe;
  char nodeName[33];
  char ssid[33];
  char password[65];
  char staticIP[16];
  char subnet[16];
  char gateway[16];
};

constexpr char SettingsNamespace[] = "artnet-dmx";
constexpr char SettingsKey[] = "settings";
}

NodeSettings settings;

void loadSettings() {
  Preferences preferences;
  if (!preferences.begin(SettingsNamespace, true)) return;

  StoredSettings stored = {};
  if (preferences.getBytesLength(SettingsKey) != sizeof(stored) ||
      preferences.getBytes(SettingsKey, &stored, sizeof(stored)) != sizeof(stored) ||
      stored.version != 1) {
    return;
  }

  settings.networkMode = stored.networkMode <= InfoMode ? stored.networkMode : uint8_t(EthernetMode);
  settings.protocolMode = stored.protocolMode <= 2 ? stored.protocolMode : 0;
  settings.mergeMode = stored.mergeMode <= 1 ? stored.mergeMode : 0;
  settings.lossMode = stored.lossMode <= 1 ? stored.lossMode : 0;
  settings.useStaticIP = stored.useStaticIP;
  settings.screenRotation = stored.screenRotation;
  if (stored.universe <= (settings.protocolMode == 1 ? 63998 : 32767)) {
    settings.universe = stored.universe;
  }
  if (stored.nodeName[0]) settings.nodeName = stored.nodeName;
  settings.ssid = stored.ssid;
  settings.password = stored.password;
  settings.staticIP = stored.staticIP;
  settings.subnet = stored.subnet;
  settings.gateway = stored.gateway;
}

bool saveSettings(const NodeSettings &next) {
  if (next.nodeName.isEmpty() || next.nodeName.length() > 32 ||
      next.ssid.length() > 32 || next.password.length() > 64 ||
      next.staticIP.length() > 15 || next.subnet.length() > 15 ||
      next.gateway.length() > 15 || next.networkMode > InfoMode ||
      next.protocolMode > 2 || next.mergeMode > 1 || next.lossMode > 1 ||
      next.universe > (next.protocolMode == 1 ? 63998 : 32767)) {
    return false;
  }

  StoredSettings stored = {};
  stored.version = 1;
  stored.networkMode = next.networkMode;
  stored.protocolMode = next.protocolMode;
  stored.mergeMode = next.mergeMode;
  stored.lossMode = next.lossMode;
  stored.useStaticIP = next.useStaticIP;
  stored.screenRotation = next.screenRotation;
  stored.universe = next.universe;
  next.nodeName.toCharArray(stored.nodeName, sizeof(stored.nodeName));
  next.ssid.toCharArray(stored.ssid, sizeof(stored.ssid));
  next.password.toCharArray(stored.password, sizeof(stored.password));
  next.staticIP.toCharArray(stored.staticIP, sizeof(stored.staticIP));
  next.subnet.toCharArray(stored.subnet, sizeof(stored.subnet));
  next.gateway.toCharArray(stored.gateway, sizeof(stored.gateway));

  Preferences preferences;
  return preferences.begin(SettingsNamespace, false) &&
         preferences.putBytes(SettingsKey, &stored, sizeof(stored)) == sizeof(stored);
}
