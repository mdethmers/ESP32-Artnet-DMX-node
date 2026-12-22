# ESP32 Art-Net to DMX node

This firmware adapts the [original ESP32 pixel controller](https://github.com/mdethmers/ESP32-Artnet-Node-receiver) to three independent DMX512 outputs on the three-port ESP32 board. It retains the W5500 and Wi-Fi settings, OLED and BOOT menu, status pixel, Art-Net discovery, and browser-based firmware updates.

## Wiring

Pin assignments follow the 2026-12-22 ESP32-DEVKITC-32D schematic. Ports A, B and C use UART2, UART1 and UART0 respectively. All RX pins are unused. Port C takes over UART0, so application serial logging is disabled. USB flashing remains available after reset.

| CA-IS3092VW port | TX | RX | DE |
| --- | --- | --- | --- |
| A | GPIO17 | GPIO27 | GPIO16 |
| B | GPIO26 | GPIO32 | GPIO33 |
| C | GPIO13 | GPIO35 | GPIO14 |

| Peripheral | ESP32 pins |
| --- | --- |
| W5500 MISO, MOSI, SCLK, CS | GPIO19, GPIO23, GPIO18, GPIO5 |
| W5500 INT, RST | GPIO4, GPIO25 |
| OLED SDA, SCL | GPIO21, GPIO22 (128x32 SSD1306 at 0x3C) |
| Status LED (NEO) | GPIO2 |
| H1 auxiliary inputs (pins 6, 7) | GPIO34, GPIO36 |
| BOOT button | GPIO0 |

## Build and upload

```powershell
pio run -e esp32-dmx
pio run -e esp32-dmx -t upload --upload-port COMx
```

Replace `COMx` with the board’s serial port for a USB upload. For an already-running DMX node, use **Firmware update** in the web interface and select `.pio/build/esp32-dmx/firmware.bin`.

For Arduino IDE, open `ArtNetToDmx/ArtNetToDmx.ino` and select **ESP32 Dev Module**, Espressif ESP32 core **2.0.17**, and a partition scheme with OTA slots. Install WebServer_ESP32_W5500 **1.5.3**, Adafruit NeoPixel, Adafruit SSD1306 and its dependencies, and the [original Art-Net fork at the pinned revision](https://github.com/mdethmers/artnetesp32v2/tree/0dc826ecb884f123b3232336f620010e0313686f). The PlatformIO profile selects these dependencies and the partition scheme automatically.

## Set up the node

1. Connect Ethernet and open the address shown on the OLED. To configure without Ethernet, use the BOOT button to select AP mode, join the node’s Wi-Fi network, then open `192.168.4.1`.
2. Set the link and input protocol, then enter a universe for each of **DMX A**, **DMX B** and **DMX C**. Use **Save & restart**. For Art-Net, enter **0 / 1 / 2** for independent outputs, **0 / 0 / 2** to mirror A and B, or **0 / 0 / 0** to mirror all three. Upgrading from a single-output version assigns the previous universe to all three ports.
3. Choose **HTP** or **LTP** in **Hardware and output**. Merge mode, loss behavior, and OLED rotation take effect live and are saved immediately.

A short BOOT press cycles **Ethernet → Wi-Fi → AP → Firmware Info → Ethernet**. In Ethernet mode, hold BOOT for over one second and release to toggle DHCP and fixed IP. The OLED shows the node name, IP, protocol and merge mode, cycling through the three port assignments. The status pixel is yellow at startup, blinking red while waiting for a link, green when ready, green with short amber flashes during data activity, and blue in AP mode.

## Merge and output

- **HTP** takes the highest eligible value per channel. **LTP** takes the value from the eligible source that most recently changed that channel. An unchanged frame refreshes the source timeout and preserves channel ownership.
- Art-Net uses a zero-based Port-Address. sACN uses a one-based universe. In **Both** mode, Art-Net U0 pairs with sACN U1, U1 pairs with U2, and so on.
- Each distinct universe tracks two Art-Net sources by IP and Physical and up to eight sACN sources by CID. sACN uses the packet’s universe priority. In **Both** mode, Art-Net sources have priority 100. The selected merge rule applies among sources at the highest active priority.
- The node checks the W5500 physical link about five times a second. A link drop clears active sources and applies the selected loss mode on the next DMX frame, even if the node still has an IP address.
- When the link stays up, Art-Net sources expire from the merge after 10 seconds and sACN sources after 2.5 seconds. **Blackout** also sends zeros if every source goes quiet for 5 seconds for Art-Net or 2.5 seconds for sACN. **Hold last look** keeps the last output when all sources are gone. Startup output is zero.
- Each UART sends a zero start code and 512 slots at 250 kbaud, 8N2, targeting 40 frames per second. Ports assigned to the same universe share one merged frame and loss timer. Per-address sACN priority, network frame synchronization, and RDM are outside this firmware’s scope.
