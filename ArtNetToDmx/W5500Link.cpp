#include "W5500Link.h"

#include <WiFi.h>
#include <esp_eth.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <tcpip_adapter.h>

extern "C" {
#include <w5500/esp_eth/esp_eth_w5500.h>
#include <w5500/esp_eth/w5500.h>
esp_eth_mac_t *w5500_begin(int miso, int mosi, int sck, int cs, int interruptPin,
                          int clockMHz, int spiHost);
}

extern bool tcpipInit();

namespace {
esp_eth_mac_t *w5500Mac = nullptr;
constexpr uint32_t PhyLinkBit = 1;
}

bool beginW5500(int miso, int mosi, int sck, int cs, int interruptPin, int clockMHz, int spiHost) {
  if (!tcpipInit()) return false;

  uint8_t macAddress[6];
  if (esp_read_mac(macAddress, ESP_MAC_ETH) != ESP_OK) return false;

  tcpip_adapter_set_default_eth_handlers();
  esp_netif_config_t netifConfig = ESP_NETIF_DEFAULT_ETH();
  esp_netif_t *netif = esp_netif_new(&netifConfig);
  if (!netif) return false;

  // Reuse the library's SPI/MAC driver. Keep its MAC pointer for PHY reads on
  // the same locked SPI connection that the Ethernet driver uses.
  esp_eth_mac_t *mac = w5500_begin(miso, mosi, sck, cs, interruptPin, clockMHz, spiHost);
  eth_phy_config_t phyConfig = ETH_PHY_DEFAULT_CONFIG();
  phyConfig.autonego_timeout_ms = 0;
  phyConfig.reset_gpio_num = -1;
  esp_eth_phy_t *phy = mac ? esp_eth_phy_new_w5500(&phyConfig) : nullptr;
  esp_eth_handle_t driver = nullptr;
  esp_eth_netif_glue_handle_t glue = nullptr;
  if (mac && phy) {
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    if (esp_eth_driver_install(&config, &driver) == ESP_OK &&
        mac->set_addr(mac, macAddress) == ESP_OK) {
      glue = esp_eth_new_netif_glue(driver);
      if (glue && esp_netif_attach(netif, glue) == ESP_OK) {
        esp_netif_set_hostname(netif, "ESP32_W5500");
        if (esp_eth_start(driver) == ESP_OK) {
          w5500Mac = mac;
          // Keep the library's startup delay before the caller configures a static IP.
          delay(50);
          return true;
        }
      }
    }
  }

  if (glue) esp_eth_del_netif_glue(glue);
  if (driver) esp_eth_driver_uninstall(driver);
  if (phy) phy->del(phy);
  if (mac) mac->del(mac);
  esp_netif_destroy(netif);
  return false;
}

bool readW5500Link(bool &up) {
  uint32_t config = 0;
  // W5500 ignores the PHY address. PHYCFGR bit 0 is physical link status.
  if (!w5500Mac || w5500Mac->read_phy_reg(w5500Mac, 0, W5500_REG_PHYCFGR, &config) != ESP_OK) {
    return false;
  }
  up = (config & PhyLinkBit) != 0;
  return true;
}
