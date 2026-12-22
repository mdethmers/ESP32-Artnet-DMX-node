#include "DmxMerger.h"

#include <string.h>

namespace {
constexpr uint32_t ArtNetSourceTimeoutMs = 10000;
constexpr uint32_t ArtNetBlackoutTimeoutMs = 5000;
constexpr uint32_t SacnSourceTimeoutMs = 2500;
}

void DmxMerger::configure(bool latestTakesPrecedence, bool blackoutOnLoss) {
  latest = latestTakesPrecedence;
  blackout = blackoutOnLoss;
}

void DmxMerger::clearSources() {
  for (Source &source : sources) source.used = false;
  received = false;
}

void DmxMerger::expire(uint32_t now) {
  for (Source &source : sources) {
    const uint32_t timeout = source.id.sacn ? SacnSourceTimeoutMs : ArtNetSourceTimeoutMs;
    if (source.used && now - source.lastSeen >= timeout) source.used = false;
  }
}

bool DmxMerger::accept(const DmxSourceId &id, uint8_t sequence, uint8_t priority,
                       const uint8_t *levels, size_t count, uint32_t now, bool terminated) {
  if (count > DmxSlotCount) return false;
  expire(now);
  Source *matching = nullptr;
  Source *vacant = nullptr;
  Source *lowest = nullptr;
  const size_t begin = id.sacn ? ArtNetCapacity : 0;
  const size_t end = id.sacn ? ArtNetCapacity + SacnCapacity : ArtNetCapacity;
  for (size_t i = begin; i < end; ++i) {
    Source &source = sources[i];
    if (!source.used) {
      if (!vacant) vacant = &source;
      continue;
    }
    if (memcmp(source.id.bytes, id.bytes, sizeof(id.bytes)) == 0) {
      matching = &source;
      break;
    }
    if (!lowest || source.priority < lowest->priority) lowest = &source;
  }

  if (matching && (id.sacn || (sequence && matching->sequence))) {
    const int delta = int(sequence) - int(matching->sequence);
    if (id.sacn) {
      // E1.31 discards duplicates and packets up to 19 sequence steps behind.
      const uint8_t behind = uint8_t(-delta);
      if (behind < 20) return false;
    } else {
      const int forward = (delta + 255) % 255;
      if (forward == 0 || forward > 127) return false;
    }
  }
  if (terminated) {
    if (matching) matching->used = false;
    return false;
  }

  Source *source = matching ? matching : vacant;
  if (!source && id.sacn && lowest && priority > lowest->priority) source = lowest;
  if (!source) return false;

  const size_t oldCount = matching ? source->count : 0;
  ++order;
  for (size_t i = 0; i < count; ++i) {
    if (i >= oldCount || levels[i] != source->levels[i]) source->changed[i] = order;
  }
  memcpy(source->levels, levels, count);
  source->id = id;
  source->sequence = sequence;
  source->priority = priority;
  source->count = count;
  source->lastSeen = now;
  source->used = true;
  lastFrame = now;
  received = true;
  return true;
}

bool DmxMerger::render(uint8_t *slots, uint32_t now) {
  expire(now);
  const Source *active[ArtNetCapacity + SacnCapacity];
  size_t activeCount = 0;
  uint8_t priority = 0;
  bool fresh = false;
  for (const Source &source : sources) {
    if (!source.used) continue;
    if (source.id.sacn || now - source.lastSeen < ArtNetBlackoutTimeoutMs) fresh = true;
    if (source.priority < priority) continue;
    if (source.priority > priority) activeCount = 0;
    priority = source.priority;
    active[activeCount++] = &source;
  }
  if (!activeCount || (blackout && !fresh)) {
    if (blackout) {
      if (activeCount) clearSources();
      memset(lastLook, 0, DmxSlotCount);
    }
    memcpy(slots, lastLook, DmxSlotCount);
    return blackout;
  }

  memset(slots, 0, DmxSlotCount);
  if (latest) {
    for (size_t slot = 0; slot < DmxSlotCount; ++slot) {
      const Source *owner = nullptr;
      for (size_t i = 0; i < activeCount; ++i) {
        const Source *source = active[i];
        if (slot < source->count && (!owner ||
            int32_t(source->changed[slot] - owner->changed[slot]) > 0)) {
          owner = source;
        }
      }
      if (owner) slots[slot] = owner->levels[slot];
    }
  } else {
    for (size_t i = 0; i < activeCount; ++i) {
      const Source &source = *active[i];
      for (size_t slot = 0; slot < source.count; ++slot) {
        if (source.levels[slot] > slots[slot]) slots[slot] = source.levels[slot];
      }
    }
  }
  memcpy(lastLook, slots, DmxSlotCount);
  return false;
}

uint8_t DmxMerger::artNetSources(uint32_t now) {
  expire(now);
  return uint8_t(sources[0].used) + uint8_t(sources[1].used);
}

bool DmxMerger::activity(uint32_t now) const {
  return received && now - lastFrame < 1000;
}
