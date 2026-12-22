#include "WebUi.h"

#include "DmxOutput.h"
#include "NetworkDmx.h"
#include "NodeSettings.h"
#include "WebScript.h"
#include "WebStyle.h"
#include <Update.h>
#include <WebServer.h>

extern WebServer server;

namespace {
constexpr char HtmlType[] = "text/html; charset=utf-8";
constexpr char AssetVersion[] = FIRMWARE_VERSION;
bool webRestartPending = false;
bool updateOk = false;
bool updateStarted = false;
size_t reportedKilobytes = 0;

String htmlEscape(const String &value) {
  String escaped;
  escaped.reserve(value.length());
  for (size_t i = 0; i < value.length(); ++i) {
    switch (value[i]) {
      case '&': escaped += F("&amp;"); break;
      case '<': escaped += F("&lt;"); break;
      case '>': escaped += F("&gt;"); break;
      case '"': escaped += F("&quot;"); break;
      case '\'': escaped += F("&#39;"); break;
      default: escaped += value[i];
    }
  }
  return escaped;
}

void jsonString(String &json, const char *value) {
  json += '"';
  while (*value) {
    const unsigned char c = *value++;
    if (c == '"' || c == '\\') json += '\\';
    json += c < ' ' ? ' ' : char(c);
  }
  json += '"';
}

void pageStart(String &html, const String &title) {
  html += F("<!doctype html><html lang='en'><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<meta name='color-scheme' content='light dark'><link rel='icon' href='data:,'><title>");
  html += htmlEscape(title);
  html += F("</title><link rel='stylesheet' href='/style.css?v=");
  html += AssetVersion;
  html += F("'><script>try{const t=localStorage.getItem('theme');"
            "if(t)document.documentElement.dataset.theme=t}catch(_){}</script>"
            "</head><body><div class='shell'>");
}

void pageEnd(String &html) {
  html += F("</div><script src='/app.js?v=");
  html += AssetVersion;
  html += F("' defer></script></body></html>");
}

void masthead(String &html, const String &title, const String &subtitle, bool ap = false) {
  html += F("<header class='masthead'><span class='dot");
  if (ap) html += F(" ap");
  html += F("'></span><div class='id'><h1>");
  html += htmlEscape(title);
  html += F("</h1><p class='readout'>");
  html += htmlEscape(subtitle);
  html += F("</p></div><button type='button' id='theme' class='icon lg' "
            "aria-label='Switch theme'></button></header>");
}

void rowStart(String &html, const char *name, const char *id = nullptr) {
  html += F("<div class='row'><span class='lbl'>");
  if (id) {
    html += F("<label for='");
    html += id;
    html += F("'>");
  }
  html += name;
  if (id) html += F("</label>");
  html += F("</span>");
}

void textRow(String &html, const char *label, const char *id, const String &value,
             unsigned limit, bool secret = false, bool required = false) {
  rowStart(html, label, id);
  html += F("<input type='");
  html += secret ? "password" : "text";
  html += F("' name='");
  html += id;
  html += F("' id='");
  html += id;
  html += F("' maxlength='");
  html += String(limit);
  html += F("' value='");
  html += htmlEscape(value);
  html += "'";
  if (secret) html += F(" autocomplete='new-password' placeholder='Leave blank to keep password'");
  if (required) html += F(" required");
  html += F("></div>");
}

void radio(String &html, const char *name, unsigned value, bool checked,
           const char *label, bool live = false) {
  const String id = String(name) + String(value);
  html += F("<input type='radio' name='");
  html += name;
  html += F("' id='");
  html += id;
  html += F("' value='");
  html += String(value);
  html += "'";
  if (checked) html += F(" checked");
  if (live) html += F(" data-live");
  html += F("><label for='");
  html += id;
  html += F("'>");
  html += label;
  html += F("</label>");
}

void toggle(String &html, const char *name, bool checked, bool live = false) {
  html += F("<label class='sw'><input type='checkbox' id='");
  html += name;
  html += F("' name='");
  html += name;
  html += F("' value='1'");
  if (checked) html += F(" checked");
  if (live) html += F(" data-live");
  html += F("><i></i></label>");
}

void messagePage(int status, const String &title, const char *detail,
                 const IPAddress &target = IPAddress(), bool reconnect = false) {
  String html;
  html.reserve(1700);
  pageStart(html, title);
  masthead(html, title, settings.nodeName);
  html += F("<section class='panel'><p class='foot'");
  if (reconnect) html += F(" id='reconnect'");
  html += F(" style='border-top:0'>");
  html += detail;
  html += F("</p></section><div class='pagefoot'>");
  if (uint32_t(target)) {
    const String ip = target.toString();
    html += F("<a class='btn link' href='http://");
    html += ip;
    html += F("/'>Open ");
    html += ip;
    html += F("</a>");
  }
  html += F("<a class='btn link' href='/'>Configuration</a></div>");
  pageEnd(html);
  server.send(status, HtmlType, html);
}

void handleRoot() {
  const bool ap = settings.networkMode == AccessPointMode;
  const bool wifi = settings.networkMode == WiFiMode;
  const bool sacn = settings.protocolMode == 1;
  String html;
  html.reserve(7200);
  pageStart(html, settings.nodeName);
  String subtitle = String(ap ? "AP Mode" : wifi ? "Wi-Fi" : "Ethernet") + " / " +
                    activeIPAddress().toString() + " / v" FIRMWARE_VERSION;
  masthead(html, settings.nodeName, subtitle, ap);

  html += F("<section class='panel'><div class='legend'>Art-Net nodes"
            "<button type='button' id='refresh' class='icon' aria-label='Refresh nodes'>"
            "<svg viewBox='0 0 24 24' aria-hidden='true'><path d='M20 11a8 8 0 1 0-2 6m2-12v6h-6'/></svg>"
            "</button></div><ul id='nodes' class='nodes'></ul>"
            "<p id='discovery-status' class='foot' aria-live='polite'></p></section>"
            "<form id='settings' method='POST' action='/config'>"
            "<section class='panel'><div class='legend'>Node</div>");
  textRow(html, "Node name", "nodeName", settings.nodeName, 32, false, true);
  rowStart(html, "Link");
  html += F("<div class='seg' role='group' aria-label='Link'>");
  radio(html, "network", 0, !ap && !wifi, "Ethernet");
  radio(html, "network", 1, wifi, "Wi-Fi");
  if (ap) radio(html, "network", 2, true, "Stay in AP mode");
  html += F("</div></div><div id='wifi'>");
  textRow(html, "Wi-Fi network", "ssid", settings.ssid, 32);
  textRow(html, "Wi-Fi password", "password", "", 64, true);
  rowStart(html, "Open Wi-Fi network", "clearPassword");
  toggle(html, "clearPassword", false);
  html += F("<p class='hint'>Clear the saved password when joining an open network.</p></div></div>");
  rowStart(html, "Fixed IP address", "static");
  toggle(html, "static", settings.useStaticIP);
  html += F("</div><div id='fixed'>");
  textRow(html, "IP address", "staticIP", settings.staticIP, 15);
  textRow(html, "Subnet mask", "subnet", settings.subnet, 15);
  textRow(html, "Gateway", "gateway", settings.gateway, 15);
  html += F("</div></section><section class='panel'><div class='legend'>Patch</div>");
  rowStart(html, "Input protocol");
  html += F("<div class='seg' role='group' aria-label='Input protocol'>");
  radio(html, "protocol", 0, settings.protocolMode == 0, "Art-Net");
  radio(html, "protocol", 1, sacn, "sACN");
  radio(html, "protocol", 2, settings.protocolMode == 2, "Both");
  html += F("</div></div>");
  for (size_t i = 0; i < DmxPortCount; ++i) {
    const String port = String(char('A' + i));
    const String id = "universe" + port;
    rowStart(html, ("DMX " + port + " universe").c_str(), id.c_str());
    html += "<input type='number' name='" + id + "' id='" + id + "' required min='";
    html += sacn ? "1' max='63999" : "0' max='32767";
    html += F("' value='");
    html += String(settings.universes[i] + (sacn ? 1 : 0));
    html += F("'></div>");
  }
  html += F("<div class='patch'><p class='patchhead'>Universe map</p>");
  for (size_t i = 0; i < DmxPortCount; ++i) {
    const String port = String(char('A' + i));
    html += "<div class='grp'><b>DMX " + port + "</b><div class='cells'><span id='patch" + port + "' class='u'>";
    html += sacn ? "sACN U" : "Art-Net U";
    html += String(settings.universes[i] + (sacn ? 1 : 0));
    html += F("</span></div></div>");
  }
  html += F("<p class='tally'>3 outputs / 512 channels each. Repeat a universe to mirror it.</p></div></section>"
            "<div id='save' class='dock'><span class='note'>Apply network and patch changes.</span>"
            "<button class='btn go' type='submit'>Save &amp; restart</button></div></form>"
            "<section class='panel'><div class='legend'>Hardware and output "
            "<span class='tag live' id='live-state' aria-live='polite'>Live</span></div>");
  rowStart(html, "Flip OLED display", "screenRotation");
  toggle(html, "screenRotation", settings.screenRotation, true);
  html += F("</div>");
  rowStart(html, "DMX merge");
  html += F("<div class='seg' role='group' aria-label='DMX merge'>");
  radio(html, "merge", 0, settings.mergeMode == 0, "HTP", true);
  radio(html, "merge", 1, settings.mergeMode == 1, "LTP", true);
  html += F("</div><p class='hint'>HTP takes the highest level per channel. LTP follows "
            "the source that last changed each channel.</p></div>");
  rowStart(html, "On loss of signal");
  html += F("<div class='seg' role='group' aria-label='On loss of signal'>");
  radio(html, "loss", 0, settings.lossMode == 0, "Hold last look", true);
  radio(html, "loss", 1, settings.lossMode == 1, "Blackout", true);
  html += F("</div></div><p class='foot'>TX / DE (GPIO) &middot; A 17/16 &middot; B 26/33 &middot; C 13/14</p></section>"
            "<div class='pagefoot'><a class='btn link' href='/update'>Firmware update</a>"
            "<span>Built " FIRMWARE_BUILD_DATE "</span></div>");
  pageEnd(html);
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, HtmlType, html);
}

bool numberArg(const char *name, unsigned low, unsigned high, unsigned &out) {
  const String value = server.arg(name);
  if (value.isEmpty() || value.length() > 5) return false;
  unsigned parsed = 0;
  for (size_t i = 0; i < value.length(); ++i) {
    if (value[i] < '0' || value[i] > '9') return false;
    parsed = parsed * 10 + value[i] - '0';
  }
  if (parsed < low || parsed > high) return false;
  out = parsed;
  return true;
}

void handleConfig() {
  if (webRestartPending) {
    server.send(409, "text/plain", "Restart already scheduled.");
    return;
  }
  NodeSettings next = settings;
  unsigned network, protocol, universe;
  if (!numberArg("network", 0, settings.networkMode == AccessPointMode ? 2 : 1, network) ||
      !numberArg("protocol", 0, 2, protocol)) {
    messagePage(400, "Settings rejected", "Choose a valid link, protocol and universe.");
    return;
  }

  next.nodeName = server.arg("nodeName");
  next.nodeName.trim();
  next.networkMode = network;
  next.protocolMode = protocol;
  for (size_t i = 0; i < DmxPortCount; ++i) {
    const String id = String("universe") + char('A' + i);
    if (!numberArg(id.c_str(), protocol == 1 ? 1 : 0, protocol == 1 ? 63999 : 32767, universe)) {
      messagePage(400, "Settings rejected", "Enter a valid universe for every DMX output.");
      return;
    }
    next.universes[i] = universe - (protocol == 1 ? 1 : 0);
  }
  if (network == WiFiMode) {
    next.ssid = server.arg("ssid");
    if (server.hasArg("clearPassword")) next.password = "";
    else if (!server.arg("password").isEmpty()) next.password = server.arg("password");
    if (next.ssid.isEmpty()) {
      messagePage(400, "Settings rejected", "Enter a Wi-Fi network name.");
      return;
    }
  }
  next.useStaticIP = server.hasArg("static");
  next.staticIP = server.arg("staticIP");
  next.subnet = server.arg("subnet");
  next.gateway = server.arg("gateway");
  next.staticIP.trim();
  next.subnet.trim();
  next.gateway.trim();
  IPAddress target;
  if (next.useStaticIP && (!target.fromString(next.staticIP) ||
      uint32_t(target) == 0 || uint32_t(target) == UINT32_MAX)) {
    messagePage(400, "Settings rejected", "Enter a valid fixed IPv4 address.");
    return;
  }
  if (next.nodeName.isEmpty() || next.nodeName.length() > 32 || next.ssid.length() > 32 ||
      next.password.length() > 64 || next.staticIP.length() > 15 ||
      next.subnet.length() > 15 || next.gateway.length() > 15) {
    messagePage(400, "Settings rejected", "Check the name and network field lengths.");
    return;
  }
  if (!saveSettings(next)) {
    messagePage(500, "Save failed", "The node could not write its settings.");
    return;
  }

  if (network == AccessPointMode) target = IPAddress(192, 168, 4, 1);
  const bool knownNewAddress = uint32_t(target) && target != activeIPAddress();
  webRestartPending = true;
  messagePage(200, "Saved", knownNewAddress
      ? "Wait for the node to restart, then open the address below."
      : "Waiting for the node to restart. If the address changes, read it on the OLED.",
      knownNewAddress ? target : IPAddress(), !knownNewAddress);
  scheduleRestart();
}

void handleLive() {
  if (webRestartPending) {
    server.send(409, "text/plain", "Restart already scheduled.");
    return;
  }
  NodeSettings next = settings;
  unsigned value;
  if (numberArg("screenRotation", 0, 1, value)) next.screenRotation = value;
  else if (numberArg("merge", 0, 1, value)) next.mergeMode = value;
  else if (numberArg("loss", 0, 1, value)) next.lossMode = value;
  else {
    server.send(400, "text/plain", "Invalid live setting.");
    return;
  }
  const bool changed = next.screenRotation != settings.screenRotation ||
                       next.mergeMode != settings.mergeMode || next.lossMode != settings.lossMode;
  if (changed && !saveSettings(next)) {
    server.send(500, "text/plain", "Could not save live setting.");
    return;
  }
  if (changed) {
    settings = next;
    applyLiveSettings();
  }
  server.send(204);
}

void handleNodes() {
  const bool polling = server.hasArg("poll") && isNetworkReady() && pollNetworkNodes();
  DiscoveredNode nodes[32];
  const size_t count = snapshotNetworkNodes(nodes, 32);
  const String ip = activeIPAddress().toString();
  String json = F("{\"polling\":");
  json += polling ? "true" : "false";
  json += F(",\"nodes\":[{\"self\":true,\"ip\":");
  jsonString(json, ip.c_str());
  json += F(",\"name\":");
  jsonString(json, settings.nodeName.c_str());
  json += '}';
  for (size_t i = 0; i < count; ++i) {
    json += F(",{\"ip\":");
    jsonString(json, nodes[i].ip.toString().c_str());
    json += F(",\"name\":");
    jsonString(json, nodes[i].name);
    json += '}';
  }
  json += F("]}");
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, "application/json", json);
}

void handleOtaPage() {
  String html;
  html.reserve(1500);
  pageStart(html, "Firmware update");
  masthead(html, "Firmware update", settings.nodeName + " / v" FIRMWARE_VERSION);
  html += F("<form method='POST' action='/doUpdate' enctype='multipart/form-data'>"
            "<section class='panel'><div class='legend'>New firmware</div>");
  rowStart(html, "Firmware file", "firmware");
  html += F("<input type='file' id='firmware' name='update' accept='.bin' required></div>"
            "<p class='foot'>Select a firmware .bin built for this ESP32 DMX node.</p>"
            "</section><div class='dock'><span class='note'>The node restarts after upload.</span>"
            "<button class='btn go' type='submit'>Upload</button></div></form>"
            "<div class='pagefoot'><a class='btn link' href='/'>Configuration</a></div>");
  pageEnd(html);
  server.send(200, HtmlType, html);
}

void handleOtaUpload() {
  if (webRestartPending) return;
  HTTPUpload &upload = server.upload();
  switch (upload.status) {
    case UPLOAD_FILE_START:
      updateOk = false;
      reportedKilobytes = 0;
      updateStarted = Update.begin(UPDATE_SIZE_UNKNOWN);
      showOtaStatus(updateStarted ? "Starting..." : "Update failed",
                    updateStarted ? 120 : 255, 0, updateStarted ? 120 : 0);
      break;
    case UPLOAD_FILE_WRITE: {
      if (updateStarted && Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
        Update.abort();
        updateStarted = false;
        showOtaStatus("Write failed", 255, 0, 0);
      }
      const size_t kilobytes = (upload.totalSize + upload.currentSize) / 1024;
      if (updateStarted && kilobytes >= reportedKilobytes + 64) {
        reportedKilobytes = kilobytes;
        showOtaStatus(String(kilobytes) + " KiB received", 120, 0, 120);
      }
      break;
    }
    case UPLOAD_FILE_END:
      updateOk = updateStarted && Update.end(true);
      updateStarted = false;
      showOtaStatus(updateOk ? "Complete! Rebooting" : "Update failed",
                    updateOk ? 0 : 255, updateOk ? 255 : 0, 0);
      break;
    case UPLOAD_FILE_ABORTED:
      if (updateStarted) Update.abort();
      updateStarted = false;
      updateOk = false;
      clearOtaStatus();
      break;
  }
}

void handleOtaResult() {
  if (webRestartPending) {
    server.send(409, "text/plain", "Restart already scheduled.");
    return;
  }
  if (!updateOk) {
    messagePage(400, "Update failed", "The upload did not complete. Check the firmware file and try again.");
    clearOtaStatus();
    return;
  }
  webRestartPending = true;
  messagePage(200, "Update installed", "Waiting for the node to restart.", IPAddress(), true);
  scheduleRestart();
}
}

void setupWeb() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/config", HTTP_POST, handleConfig);
  server.on("/live", HTTP_POST, handleLive);
  server.on("/nodes", HTTP_GET, handleNodes);
  server.on("/update", HTTP_GET, handleOtaPage);
  server.on("/doUpdate", HTTP_POST, handleOtaResult, handleOtaUpload);
  server.on("/style.css", HTTP_GET, [] {
    server.sendHeader(F("Cache-Control"), F("public, max-age=86400"));
    server.send_P(200, "text/css; charset=utf-8", CSS_STYLES);
  });
  server.on("/app.js", HTTP_GET, [] {
    server.sendHeader(F("Cache-Control"), F("public, max-age=86400"));
    server.send_P(200, "application/javascript; charset=utf-8", JS_CODE);
  });
}
