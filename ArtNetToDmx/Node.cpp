#include <Arduino.h>

#define DEBUG_ETHERNET_WEBSERVER_PORT Serial
#define _ETHERNET_WEBSERVER_LOGLEVEL_ 1
#include <WebServer_ESP32_W5500.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_NeoPixel.h>

#include "DmxOutput.h"
#include "NetworkDmx.h"
#include "NodeSettings.h"
#include "WebUi.h"
#include "W5500Link.h"

namespace {
constexpr uint8_t BootPin = 0;
constexpr uint8_t StatusLedPin = 2;
constexpr uint8_t EthernetResetPin = 25;
constexpr uint8_t OledSda = 21;
constexpr uint8_t OledScl = 22;
constexpr uint8_t OledAddress = 0x3C;
constexpr uint32_t NoAddress = 0;

Adafruit_SSD1306 display(128, 32, &Wire, -1); // GPIO4 is reserved for W5500 INT.
Adafruit_NeoPixel statusLed(1, StatusLedPin, NEO_GRB + NEO_KHZ800);
bool oledReady = false;
bool ethernetStarted = false;
bool ethernetLinkUp = false;
bool accessPointStarted = false;
bool listenerStarted = false;
bool dmxReady = false;
bool staticAddressApplied = false;
bool otaStatus = false;
bool restartPending = false;
uint32_t restartAt = 0;
uint32_t nextListenAttempt = 0;
uint32_t shownColor = UINT32_MAX;
IPAddress listeningAddress;
String screenKey;

const char *modeLabel(uint8_t mode) {
  const char *const labels[] = {"Ethernet", "Wi-Fi", "AP Mode", "Firmware Info"};
  return labels[mode];
}

void setStatusLed(uint8_t r, uint8_t g, uint8_t b) {
  const uint32_t color = statusLed.Color(r / 2, g / 2, b / 2);
  if (color == shownColor) return;
  statusLed.setPixelColor(0, color);
  statusLed.show();
  shownColor = color;
}

void drawWiFiIcon() {
  for (int bar = 0; bar < 3; ++bar) {
    const int height = 2 + 2 * bar;
    display.drawFastVLine(120 + 2 * bar, 29 - height, height, SSD1306_WHITE);
  }
}

void drawStatus(const String &a, const String &b = "", const String &c = "",
                const String &d = "", bool wifi = false) {
  if (!oledReady) return;
  const String key = a + '\n' + b + '\n' + c + '\n' + d + (wifi ? "\nW" : "");
  if (key == screenKey) return;
  screenKey = key;
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setTextWrap(false);
  display.setCursor(0, 0);
  display.print(a);
  display.setCursor(0, 8);
  display.print(b);
  display.setCursor(0, 16);
  display.print(c);
  display.setCursor(0, 24);
  display.print(d);
  if (wifi) drawWiFiIcon();
  display.display();
}

bool usableAddress(IPAddress address) {
  const uint32_t value = address;
  return value != NoAddress && value != UINT32_MAX;
}

bool validSubnet(IPAddress subnet) {
  uint32_t mask = 0;
  for (int octet = 0; octet < 4; ++octet) mask = (mask << 8) | subnet[octet];
  const uint32_t inverse = ~mask;
  return mask != 0 && inverse != 0 && (inverse & (inverse + 1)) == 0;
}

void configureStaticAddress(bool wifi) {
  IPAddress ip, subnet, gateway;
  if (!settings.useStaticIP) return;
  if (!ip.fromString(settings.staticIP) || !usableAddress(ip)) {
    Serial.println("Invalid static IP, using DHCP");
    return;
  }
  if (!subnet.fromString(settings.subnet) || !validSubnet(subnet)) {
    subnet = (ip[0] == 2 || ip[0] == 10) ? IPAddress(255, 0, 0, 0)
                                         : IPAddress(255, 255, 255, 0);
  }
  if (!gateway.fromString(settings.gateway) ||
      ((uint32_t(gateway) ^ uint32_t(ip)) & uint32_t(subnet)) != 0) {
    gateway = IPAddress(0, 0, 0, 0);
  }
  staticAddressApplied = wifi ? WiFi.config(ip, gateway, subnet)
                              : ETH.config(ip, gateway, subnet);
  if (!staticAddressApplied) Serial.println("Static address rejected, using DHCP");
}

void onDmxLinkEvent(WiFiEvent_t event) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      setDmxNetworkLink(true);
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
    case ARDUINO_EVENT_WIFI_STA_STOP:
      setDmxNetworkLink(false);
      break;
    default:
      break;
  }
}

void startNetwork() {
  switch (settings.networkMode) {
    case EthernetMode:
      ethernetStarted = beginW5500(MISO_GPIO, MOSI_GPIO, SCK_GPIO, CS_GPIO,
                                   INT_GPIO, SPI_CLOCK_MHZ, ETH_SPI_HOST);
      if (ethernetStarted) configureStaticAddress(false);
      else Serial.println("W5500 initialization failed");
      break;
    case WiFiMode:
      WiFi.onEvent(onDmxLinkEvent);
      WiFi.mode(WIFI_STA);
      WiFi.setAutoReconnect(true);
      configureStaticAddress(true);
      if (!settings.ssid.isEmpty()) WiFi.begin(settings.ssid.c_str(), settings.password.c_str());
      break;
    case AccessPointMode:
      WiFi.mode(WIFI_AP);
      accessPointStarted = WiFi.softAP(settings.nodeName.c_str());
      if (!accessPointStarted) Serial.println("Access point initialization failed");
      break;
  }
}

void updateEthernetLink(uint32_t now) {
  static uint32_t lastCheck = 0;
  if (!ethernetStarted || now - lastCheck < 200) return;
  lastCheck = now;
  bool up;
  if (!readW5500Link(up) || up == ethernetLinkUp) return;
  ethernetLinkUp = up;
  setDmxNetworkLink(up);
  Serial.println(up ? "W5500 physical link up" : "W5500 physical link down");
}

void updateListener(uint32_t now) {
  if (settings.networkMode == AccessPointMode || settings.networkMode == InfoMode) return;
  const IPAddress address = activeIPAddress();
  if (listenerStarted && (!isNetworkReady() || address != listeningAddress)) {
    endNetworkDmx();
    listenerStarted = false;
    nextListenAttempt = now;
  }
  if (!listenerStarted && isNetworkReady() && int32_t(now - nextListenAttempt) >= 0) {
    listenerStarted = beginNetworkDmx(address, settings.nodeName.c_str(),
                                      settings.protocolMode, settings.universe,
                                      !staticAddressApplied);
    if (listenerStarted) {
      listeningAddress = address;
      Serial.print("DMX network listener ready at ");
      Serial.println(address);
    } else {
      Serial.println("DMX listener initialization failed");
      nextListenAttempt = now + 1000;
    }
  }
}

void updateIndicators(uint32_t now) {
  if (otaStatus || restartPending) return;
  if (settings.networkMode == InfoMode) {
    drawStatus("ESP32 Art-Net DMX", "Firmware v" FIRMWARE_VERSION,
               "Built " FIRMWARE_BUILD_DATE);
    setStatusLed(0, 0, 0);
    return;
  }
  if (!isNetworkReady()) {
    const char *message = "Waiting for Wi-Fi";
    if (settings.networkMode == EthernetMode) {
      message = ethernetStarted ? "Waiting for Ethernet" : "W5500 error";
    } else if (settings.networkMode == AccessPointMode) {
      message = "AP startup failed";
    }
    drawStatus(message, settings.nodeName);
    setStatusLed(now % 1000 < 500 ? 255 : 0, 0, 0);
    return;
  }
  if (settings.networkMode == AccessPointMode) {
    drawStatus("AP Mode", settings.nodeName, "IP: " + activeIPAddress().toString());
    setStatusLed(0, 0, 255);
    return;
  }
  const bool wifi = settings.networkMode == WiFiMode;
  String patch;
  if (settings.protocolMode != 1) patch = "AN:" + String(settings.universe);
  if (settings.protocolMode == 2) patch += ' ';
  if (settings.protocolMode != 0) patch += "sACN:" + String(settings.universe + 1);
  const String ipLine = String(wifi ? "WiFi: " : staticAddressApplied ? "Static " : "DHCP: ") +
                        activeIPAddress().toString();
  if (!listenerStarted || !dmxReady) {
    drawStatus(settings.nodeName, ipLine, patch, dmxReady ? "Listener error" : "UART error", wifi);
    setStatusLed(now % 1000 < 500 ? 255 : 0, 0, 0);
    return;
  }
  drawStatus(settings.nodeName, ipLine, patch, settings.mergeMode == 0 ? "HTP" : "LTP", wifi);
  if (dmxDataActive(now) && now % 500 < 80) setStatusLed(255, 150, 0);
  else setStatusLed(0, 255, 0);
}

void checkBootButton(uint32_t now) {
  static bool held = false;
  static uint32_t pressedAt = 0;
  const bool down = digitalRead(BootPin) == LOW;
  if (down == held) return;
  held = down;
  if (down) {
    pressedAt = now;
    return;
  }
  const uint32_t duration = now - pressedAt;
  if (duration < 100 || otaStatus || restartPending) return;

  NodeSettings next = settings;
  if (duration > 1000 && settings.networkMode == EthernetMode) {
    next.useStaticIP = !next.useStaticIP;
    drawStatus("Switching to", next.useStaticIP ? "Static IP" : "DHCP",
               next.useStaticIP ? next.staticIP : "");
  } else {
    next.networkMode = (settings.networkMode + 1) % (InfoMode + 1);
    drawStatus("Switching Mode...", modeLabel(next.networkMode));
  }
  if (saveSettings(next)) {
    restartPending = true;
    restartAt = now + 1000;
  } else {
    Serial.println("Could not save BOOT button setting");
  }
}
} // namespace

WebServer server(80);

IPAddress activeIPAddress() {
  switch (settings.networkMode) {
    case EthernetMode: return ethernetStarted ? ETH.localIP() : IPAddress();
    case WiFiMode: return WiFi.localIP();
    case AccessPointMode: return WiFi.softAPIP();
    default: return IPAddress();
  }
}

bool isNetworkReady() {
  if (!usableAddress(activeIPAddress())) return false;
  switch (settings.networkMode) {
    case EthernetMode: return ethernetStarted && ethernetLinkUp;
    case WiFiMode: return WiFi.status() == WL_CONNECTED;
    case AccessPointMode: return accessPointStarted;
    default: return false;
  }
}

void applyLiveSettings() {
  setDmxMergeOptions(settings.mergeMode, settings.lossMode);
  if (oledReady) {
    display.setRotation(settings.screenRotation ? 2 : 0);
    screenKey = "";
  }
}

void showOtaStatus(const String &message, uint8_t red, uint8_t green, uint8_t blue) {
  otaStatus = true;
  drawStatus("OTA Update", message);
  setStatusLed(red, green, blue);
}

void clearOtaStatus() {
  otaStatus = false;
}

void scheduleRestart() {
  restartPending = true;
  restartAt = millis() + 1000;
}

void setupNode() {
  Serial.begin(115200);
  pinMode(BootPin, INPUT_PULLUP);
  pinMode(DmxDirectionPin, OUTPUT);
  digitalWrite(DmxDirectionPin, LOW);
  // Only port A transmits. Keep the other two drivers disabled.
  pinMode(DmxBDirectionPin, OUTPUT);
  digitalWrite(DmxBDirectionPin, LOW);
  pinMode(DmxCDirectionPin, OUTPUT);
  digitalWrite(DmxCDirectionPin, LOW);

  pinMode(EthernetResetPin, OUTPUT);
  digitalWrite(EthernetResetPin, LOW);
  delay(2);
  digitalWrite(EthernetResetPin, HIGH);
  delay(100);
  statusLed.begin();
  setStatusLed(255, 255, 0);
  loadSettings();

  Wire.begin(OledSda, OledScl);
  Wire.beginTransmission(OledAddress);
  if (Wire.endTransmission() == 0) {
    oledReady = display.begin(SSD1306_SWITCHCAPVCC, OledAddress, false, false);
  }
  applyLiveSettings();
  drawStatus("Initializing...", settings.nodeName);
  Serial.println("Art-Net DMX firmware v" FIRMWARE_VERSION " built " FIRMWARE_BUILD_DATE);

  if (settings.networkMode != InfoMode) {
    dmxReady = beginDmxOutput(renderNetworkDmx);
    if (!dmxReady) Serial.println("DMX UART initialization failed");
    startNetwork();
    setupWeb();
    server.begin();
  }
}

void loopNode() {
  static uint32_t lastUpdate = 0;
  const uint32_t now = millis();
  checkBootButton(now);
  if (restartPending && int32_t(now - restartAt) >= 0) ESP.restart();
  if (now - lastUpdate >= 25) {
    lastUpdate = now;
    updateEthernetLink(now);
    updateListener(now);
    updateIndicators(now);
  }
  if (settings.networkMode != InfoMode) server.handleClient();
  delay(2);
}


