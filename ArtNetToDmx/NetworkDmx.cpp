#include "NetworkDmx.h"

#include "DmxMerger.h"
#include <artnetESP32V2.h>
#include <lwip/igmp.h>
#include <lwip/pbuf.h>
#include <lwip/priv/tcpip_priv.h>
#include <lwip/udp.h>

namespace {
constexpr uint16_t ArtNetPort = 6454;
constexpr uint16_t SacnPort = 5568;
constexpr uint8_t ArtNetPriority = 100;
constexpr uint8_t ArtNetOnly = 0;
constexpr uint8_t SacnOnly = 1;
constexpr uint8_t ArtNetId[] = {'A', 'r', 't', '-', 'N', 'e', 't', 0};
constexpr uint8_t AcnId[] = {'A', 'S', 'C', '-', 'E', '1', '.', '1', '7', 0, 0, 0};
constexpr size_t MaxNodes = 32;
constexpr uint32_t NodeExpiryMs = 15000;

DmxMerger merger;
portMUX_TYPE mergeMux = portMUX_INITIALIZER_UNLOCKED;
bool networkLinkUp = false;
DiscoveredNode discovered[MaxNodes] = {};
portMUX_TYPE discoveryMux = portMUX_INITIALIZER_UNLOCKED;

uint16_t readBE16(const uint8_t *value) {
  return (uint16_t(value[0]) << 8) | value[1];
}

bool pduLengthValid(const uint8_t *data, size_t total, size_t offset) {
  const uint16_t field = readBE16(data + offset);
  return (field & 0xF000) == 0x7000 && (field & 0x0FFF) == total - offset;
}

void recordNode(const uint8_t *packet, const ip_addr_t *address, uint32_t now) {
  const IPAddress ip(ip4_addr_get_u32(ip_2_ip4(address)));
  portENTER_CRITICAL(&discoveryMux);
  DiscoveredNode *slot = &discovered[0];
  for (DiscoveredNode &node : discovered) {
    if (node.ip == ip) {
      slot = &node;
      break;
    }
    if (uint32_t(node.ip) == 0 ||
        (uint32_t(slot->ip) != 0 && now - node.lastSeen > now - slot->lastSeen)) {
      slot = &node;
    }
  }
  slot->ip = ip;
  memcpy(slot->name, packet + 26, sizeof(slot->name) - 1);
  slot->name[sizeof(slot->name) - 1] = '\0';
  slot->lastSeen = now;
  portEXIT_CRITICAL(&discoveryMux);
}

// The original fork assembles pixel frames without keeping source identity.
// Reuse its Art-Net PCB and discovery poll sender. Receive individual packets
// on that PCB so IPv4/Physical and CID remain available for merging.
class NetworkReceiver : public artnetESP32V2 {
 public:
  bool begin(IPAddress ip, const char *name, uint8_t protocol, uint16_t requestedUniverse,
             bool dhcp);
  void end();

 private:
  struct Operation {
    tcpip_api_call_data call;
    NetworkReceiver *receiver;
  };

  static err_t openSockets(tcpip_api_call_data *call);
  static err_t closeSockets(tcpip_api_call_data *call);
  static void receiveArtNet(void *arg, udp_pcb *pcb, pbuf *packet,
                            const ip_addr_t *address, uint16_t port);
  static void receiveSacn(void *arg, udp_pcb *pcb, pbuf *packet,
                          const ip_addr_t *address, uint16_t port);
  void handleArtNet(const uint8_t *data, size_t size, const ip_addr_t *address);
  void handleSacn(const uint8_t *data, size_t size);
  void replyToPoll(const ip_addr_t *destination, uint32_t now);

  char nodeName[33] = {};
  uint16_t universe = 0;
  ip4_addr_t localAddress = {};
  ip4_addr_t multicast = {};
  bool multicastJoined = false;
  bool dhcpActive = false;
  uint8_t receiveBuffer[126 + DmxSlotCount];
};

NetworkReceiver receiver;

bool NetworkReceiver::begin(IPAddress ip, const char *name, uint8_t protocol,
                            uint16_t requestedUniverse, bool dhcp) {
  strlcpy(nodeName, name, sizeof(nodeName));
  protocolMode = protocol;
  universe = requestedUniverse;
  dhcpActive = dhcp;
  localAddress.addr = uint32_t(ip);
  const uint16_t sacnUniverse = universe + 1;
  IP4_ADDR(&multicast, 239, 255, sacnUniverse >> 8, sacnUniverse & 0xFF);
  Operation operation = {{}, this};
  if (tcpip_api_call(openSockets, &operation.call) != ERR_OK) {
    end();
    return false;
  }
  if (protocolMode != ArtNetOnly && !multicastJoined) {
    Serial.println("sACN multicast join failed; listening for unicast");
  }
  return true;
}

void NetworkReceiver::end() {
  Operation operation = {{}, this};
  tcpip_api_call(closeSockets, &operation.call);
  portENTER_CRITICAL(&discoveryMux);
  for (auto &entry : discovered) entry.ip = IPAddress();
  portEXIT_CRITICAL(&discoveryMux);
}

err_t NetworkReceiver::openSockets(tcpip_api_call_data *call) {
  auto &self = *reinterpret_cast<Operation *>(call)->receiver;
  if (!self._init()) return ERR_MEM;
  const err_t artNetResult = udp_bind(self._pcb, IP_ADDR_ANY, ArtNetPort);
  if (artNetResult != ERR_OK) return artNetResult;
  ip_set_option(self._pcb, SOF_BROADCAST);
  udp_recv(self._pcb, receiveArtNet, &self);

  if (self.protocolMode == ArtNetOnly) return ERR_OK;
  self._sacn_pcb = udp_new_ip_type(IPADDR_TYPE_V4);
  if (!self._sacn_pcb) return ERR_MEM;
  const err_t sacnResult = udp_bind(self._sacn_pcb, IP_ADDR_ANY, SacnPort);
  if (sacnResult != ERR_OK) return sacnResult;
  udp_recv(self._sacn_pcb, receiveSacn, &self);
  self.multicastJoined = igmp_joingroup(&self.localAddress, &self.multicast) == ERR_OK;
  return ERR_OK;
}

err_t NetworkReceiver::closeSockets(tcpip_api_call_data *call) {
  auto &self = *reinterpret_cast<Operation *>(call)->receiver;
  if (self.multicastJoined) {
    igmp_leavegroup(&self.localAddress, &self.multicast);
    self.multicastJoined = false;
  }
  if (self._pcb) {
    udp_remove(self._pcb);
    self._pcb = nullptr;
  }
  if (self._sacn_pcb) {
    udp_remove(self._sacn_pcb);
    self._sacn_pcb = nullptr;
  }
  // Once both sockets are closed, no packet from the old connection can
  // restore a source. The next DMX frame applies the configured loss mode.
  portENTER_CRITICAL(&mergeMux);
  merger.clearSources();
  portEXIT_CRITICAL(&mergeMux);
  return ERR_OK;
}

void NetworkReceiver::receiveArtNet(void *arg, udp_pcb *, pbuf *packet,
                                  const ip_addr_t *address, uint16_t) {
  auto &self = *static_cast<NetworkReceiver *>(arg);
  const size_t size = std::min<size_t>(sizeof(self.receiveBuffer), packet->tot_len);
  if (pbuf_copy_partial(packet, self.receiveBuffer, size, 0) == size && IP_IS_V4(address)) {
    self.handleArtNet(self.receiveBuffer, size, address);
  }
  pbuf_free(packet);
}

void NetworkReceiver::receiveSacn(void *arg, udp_pcb *, pbuf *packet,
                                const ip_addr_t *, uint16_t) {
  auto &self = *static_cast<NetworkReceiver *>(arg);
  const size_t size = packet->tot_len;
  if (size <= sizeof(self.receiveBuffer) && pbuf_copy_partial(packet, self.receiveBuffer, size, 0) == size) {
    self.handleSacn(self.receiveBuffer, size);
  }
  pbuf_free(packet);
}

void NetworkReceiver::handleArtNet(const uint8_t *data, size_t size,
                                  const ip_addr_t *address) {
  if (size < 10 || memcmp(data, ArtNetId, sizeof(ArtNetId)) != 0) return;
  if (ip4_addr_get_u32(ip_2_ip4(address)) == localAddress.addr) return;
  const uint16_t opcode = uint16_t(data[8]) | (uint16_t(data[9]) << 8);
  const uint32_t now = millis();
  if (opcode == 0x2100 && size >= 108) {
    recordNode(data, address, now);
    return;
  }
  if (size < 14 || readBE16(data + 10) < 14) return;
  if (opcode == 0x2000) {
    if (protocolMode == SacnOnly) return;
    if ((data[12] & 0x20) &&
        (size < 18 || universe > readBE16(data + 14) || universe < readBE16(data + 16))) {
      return;
    }
    replyToPoll(address, now);
    return;
  }
  if (opcode != 0x5000 || protocolMode == SacnOnly || size < 18) return;

  const uint16_t artUniverse = (uint16_t(data[15] & 0x7F) << 8) | data[14];
  const uint16_t count = readBE16(data + 16);
  if (artUniverse != universe || count < 2 || count > DmxSlotCount ||
      (count & 1) || count > size - 18) return;

  DmxSourceId source;
  const uint32_t ip = ip4_addr_get_u32(ip_2_ip4(address));
  memcpy(source.bytes, &ip, sizeof(ip));
  source.bytes[4] = data[13];
  portENTER_CRITICAL(&mergeMux);
  if (networkLinkUp) {
    merger.accept(source, data[12], ArtNetPriority, data + 18, count, millis(), false);
  }
  portEXIT_CRITICAL(&mergeMux);
}

void NetworkReceiver::handleSacn(const uint8_t *data, size_t size) {
  if (size < 126 || readBE16(data) != 0x0010 || readBE16(data + 2) != 0 ||
      memcmp(data + 4, AcnId, sizeof(AcnId)) != 0 ||
      !pduLengthValid(data, size, 16) || !pduLengthValid(data, size, 38) ||
      !pduLengthValid(data, size, 115) || data[18] || data[19] || readBE16(data + 20) != 4 ||
      data[40] || data[41] || readBE16(data + 42) != 2 ||
      readBE16(data + 113) != universe + 1 || data[108] > 200 ||
      (data[112] & 0x80) || data[117] != 2 || data[118] != 0xA1 ||
      readBE16(data + 119) != 0 || readBE16(data + 121) != 1 || data[125] != 0) {
    return;
  }
  const uint16_t properties = readBE16(data + 123);
  if (properties < 1 || properties > DmxSlotCount + 1 || properties != size - 125) return;

  DmxSourceId source;
  source.sacn = true;
  memcpy(source.bytes, data + 22, sizeof(source.bytes));
  portENTER_CRITICAL(&mergeMux);
  if (networkLinkUp) {
    merger.accept(source, data[111], data[108], data + 126,
                  properties - 1, millis(), (data[112] & 0x40) != 0);
  }
  portEXIT_CRITICAL(&mergeMux);
}

void NetworkReceiver::replyToPoll(const ip_addr_t *destination, uint32_t now) {
  uint8_t reply[239] = {};
  memcpy(reply, ArtNetId, sizeof(ArtNetId));
  reply[9] = 0x21;
  memcpy(reply + 10, &localAddress.addr, 4);
  reply[14] = ArtNetPort & 0xFF;
  reply[15] = ArtNetPort >> 8;
  reply[17] = 1;
  reply[18] = (universe >> 8) & 0x7F;
  reply[19] = (universe >> 4) & 0x0F;
  reply[21] = 0xFF; // OEM unknown
  strlcpy(reinterpret_cast<char *>(reply + 26), nodeName, 18);
  strlcpy(reinterpret_cast<char *>(reply + 44), nodeName, 64);
  strlcpy(reinterpret_cast<char *>(reply + 108), "#0001 [0000] ESP32 DMX", 64);
  reply[173] = 1;
  reply[174] = 0x80; // One DMX output.
  portENTER_CRITICAL(&mergeMux);
  reply[182] = 0x80 | (merger.artNetSources(now) > 1 ? 0x08 : 0) |
               (merger.latestTakesPrecedence() ? 0x02 : 0);
  portEXIT_CRITICAL(&mergeMux);
  reply[190] = universe & 0x0F;
  const netif *incoming = ip_current_input_netif();
  if (incoming && incoming->hwaddr_len == 6) memcpy(reply + 201, incoming->hwaddr, 6);
  memcpy(reply + 207, &localAddress.addr, 4);
  reply[211] = 1;
  reply[212] = 0x1D | (dhcpActive ? 0x02 : 0); // sACN, 15-bit addressing, DHCP, and web UI.
  reply[213] = 0xF0; // Continuous output with RDM and RDM discovery disabled.

  pbuf *packet = pbuf_alloc(PBUF_TRANSPORT, sizeof(reply), PBUF_RAM);
  if (!packet) return;
  if (pbuf_take(packet, reply, sizeof(reply)) == ERR_OK) {
    udp_sendto(_pcb, packet, destination, ArtNetPort);
  }
  pbuf_free(packet);
}
}

bool beginNetworkDmx(IPAddress ip, const char *name, uint8_t protocol, uint16_t universe,
                     bool dhcp) {
  return receiver.begin(ip, name, protocol, universe, dhcp);
}

void endNetworkDmx() {
  receiver.end();
}

void setDmxNetworkLink(bool up) {
  portENTER_CRITICAL(&mergeMux);
  networkLinkUp = up;
  if (!up) merger.clearSources();
  portEXIT_CRITICAL(&mergeMux);
}

void setDmxMergeOptions(uint8_t mode, uint8_t loss) {
  portENTER_CRITICAL(&mergeMux);
  merger.configure(mode == 1, loss == 1);
  portEXIT_CRITICAL(&mergeMux);
}

bool dmxDataActive(uint32_t) {
  portENTER_CRITICAL(&mergeMux);
  const bool active = merger.activity(millis());
  portEXIT_CRITICAL(&mergeMux);
  return active;
}

bool renderNetworkDmx(uint8_t *slots, uint32_t) {
  portENTER_CRITICAL(&mergeMux);
  const bool blackout = merger.render(slots, millis());
  portEXIT_CRITICAL(&mergeMux);
  return blackout;
}

bool pollNetworkNodes() {
  return receiver.sendArtPoll();
}

size_t snapshotNetworkNodes(DiscoveredNode *nodes, size_t capacity) {
  size_t count = 0;
  portENTER_CRITICAL(&discoveryMux);
  const uint32_t now = millis();
  for (const auto &node : discovered) {
    if (count == capacity) break;
    if (uint32_t(node.ip) && now - node.lastSeen < NodeExpiryMs) nodes[count++] = node;
  }
  portEXIT_CRITICAL(&discoveryMux);
  return count;
}
