#pragma once
// FECustomizationRecord is a table of 16-bit part indices (Unlimiter / MW v1.3).
// Body colour is CARSLOTID_BASE_PAINT = 0x4C (slot 76). The RGB itself lives on
// that CarPart as the RED / GREEN / BLUE attributes and is read at runtime.
#include <cstdint>
#include <cstring>

namespace Paint {
    constexpr int kBasePaintSlot = 76;
    constexpr int kBasePaintOff = kBasePaintSlot * 2; // 0x98

    inline int16_t SlotIndex(const uint8_t* rec, int size, int slot) {
        if (!rec || slot < 0 || size < (slot + 1) * 2) return -1;
        int16_t idx = 0;
        memcpy(&idx, rec + slot * 2, sizeof(idx));
        return idx;
    }

    inline int16_t BasePaintIndex(const uint8_t* rec, int size) {
        return SlotIndex(rec, size, kBasePaintSlot);
    }

    inline void SetBasePaintIndex(uint8_t* rec, int size, int16_t idx) {
        if (!rec || size < kBasePaintOff + 2) return;
        memcpy(rec + kBasePaintOff, &idx, sizeof(idx));
    }

    inline uint32_t PackArgb(int r, int g, int b) {
        auto clip = [](int x) -> uint32_t {
            if (x < 0) return 0;
            if (x > 255) return 255;
            return (uint32_t)x;
        };
        return 0xFF000000u | (clip(r) << 16) | (clip(g) << 8) | clip(b);
    }

    // Two colours a player can't tell apart on the map / bars (RGB distance, alpha ignored).
    inline bool LooksAlike(uint32_t a, uint32_t b) {
        int dr = (int)((a >> 16) & 0xFF) - (int)((b >> 16) & 0xFF);
        int dg = (int)((a >> 8) & 0xFF) - (int)((b >> 8) & 0xFF);
        int db = (int)(a & 0xFF) - (int)(b & 0xFF);
        return dr * dr + dg * dg + db * db < 9000;
    }

    // Colour of player slot k (players 3-8; the partner in slot primary shows their own paint, peer).
    // Slots take their own palette entry unless it looks like the partner's paint or an earlier slot's
    // colour; then the next free entry (wrapping). With no free entry the slot keeps its own.
    inline uint32_t SlotColor(const uint32_t* pal, int n, int k, int primary, uint32_t peer) {
        if (!pal || n <= 0) return 0;
        if (k < 0 || k >= n) k = 0;
        uint32_t used[64]; int nu = 0;
        if (peer) used[nu++] = peer;
        uint32_t pick = pal[k];
        for (int j = 1; j <= k && j < n; ++j) {
            if (j == primary) continue;
            pick = pal[j];
            for (int t = 0; t < n; ++t) {
                uint32_t c = pal[(j + t) % n];
                bool clash = false;
                for (int u = 0; u < nu && !clash; ++u) clash = LooksAlike(c, used[u]);
                if (!clash) { pick = c; break; }
            }
            if (nu < 64) used[nu++] = pick;
        }
        return pick;
    }

    // Higher is more like a vivid purple (high blue, some red, little green).
    // Returns -1 when the swatch is clearly not purple.
    inline int PurpleScore(int r, int g, int b) {
        if (b < 70 || b <= g || r <= g) return -1;
        return b * 2 + r - g * 3;
    }
}
