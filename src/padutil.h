// Controller bindings kept across a pad connected mid-game (src/pad.cpp).
// The joystick binding table (0x91F418) has 76 entries of 0x34 bytes. The profile stores only the
// first 19, and of each only +4, 0x30 bytes (0x56E180): the player's remappable driving
// actions. Every other entry (d-pad, menus, camera ...) comes only from the per-pad defaults 0x63CD80,
// which the game runs at start for the pad in slot 0. A pad connected later must get those defaults
// too, with the player's 19 entries put back after.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace PadUtil {
    constexpr size_t kEntrySize = 0x34;
    constexpr size_t kEntries = 76;
    constexpr size_t kProfileEntries = 19;
    constexpr size_t kTableSize = kEntrySize * kEntries;
    constexpr size_t kProfileBytes = kEntrySize * kProfileEntries;
    constexpr size_t kStoredOff = 4, kStoredSize = 0x30;   // the part of an entry the profile stores

    // table: the binding table after the new pad's defaults; before: a copy taken before them
    inline void KeepProfileEntries(uint8_t* table, const uint8_t* before) {
        for (size_t i = 0; i < kProfileEntries; ++i)
            memcpy(table + i * kEntrySize + kStoredOff, before + i * kEntrySize + kStoredOff, kStoredSize);
    }
    // runs the new pad's defaults (which note that pad as the bindings' owner); the player's bindings
    // still belong to the pad they were made for, so that owner is put back after
    template <class Defaults> inline void RunDefaultsKeepingOwner(uint32_t& bindingsFor, Defaults defaults) {
        uint32_t madeFor = bindingsFor;
        defaults();
        bindingsFor = madeFor;
    }
}
