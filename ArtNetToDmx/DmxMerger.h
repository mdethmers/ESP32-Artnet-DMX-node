#pragma once

#include "DmxOutput.h"

// Art-Net sources use IPv4 plus Physical, while sACN sources use the packet CID.
struct DmxSourceId {
  uint8_t bytes[16] = {};
  bool sacn = false;
};

class DmxMerger {
 public:
  void configure(bool latestTakesPrecedence, bool blackoutOnLoss);
  void clearSources();
  bool accept(const DmxSourceId &id, uint8_t sequence, uint8_t priority,
              const uint8_t *levels, size_t count, uint32_t now, bool terminated);
  // True when signal loss is forcing all slots to zero.
  bool render(uint8_t *slots, uint32_t now);
  uint8_t artNetSources(uint32_t now);
  bool activity(uint32_t now) const;
  bool latestTakesPrecedence() const { return latest; }

 private:
  static constexpr size_t ArtNetCapacity = 2;
  static constexpr size_t SacnCapacity = 8;
  struct Source {
    DmxSourceId id;
    uint8_t levels[DmxSlotCount] = {};
    uint32_t changed[DmxSlotCount] = {};
    uint32_t lastSeen = 0;
    size_t count = 0;
    uint8_t sequence = 0;
    uint8_t priority = 0;
    bool used = false;
  };

  void expire(uint32_t now);

  Source sources[ArtNetCapacity + SacnCapacity];
  uint8_t lastLook[DmxSlotCount] = {};
  uint32_t order = 0;
  uint32_t lastFrame = 0;
  bool received = false;
  bool latest = false;
  bool blackout = false;
};
