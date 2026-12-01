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
    inline int Dist2(uint32_t a, uint32_t b);
    inline bool LooksAlike(uint32_t a, uint32_t b) { return Dist2(a, b) < 9000; }

    inline int Dist2(uint32_t a, uint32_t b) {
        int dr = (int)((a >> 16) & 0xFF) - (int)((b >> 16) & 0xFF);
        int dg = (int)((a >> 8) & 0xFF) - (int)((b >> 8) & 0xFF);
        int db = (int)(a & 0xFF) - (int)(b & 0xFF);
        return dr * dr + dg * dg + db * db;
    }

    // Colour of player slot k on this screen. The partner is drawn in their own car paint (peer, 0 =
    // unknown); every other slot 1..n-1 in its palette entry (the entries look unlike each other).
    // Only a slot whose entry looks like the partner's paint moves: to the free colour (palette or spare)
    // nearest its own entry - free = unlike the paint, the other slots' entries and earlier moved slots.
    // With none free, the one farthest from all of those. Nothing else shifts, so a repaint moves at
    // most the slots near that paint. It doesn't depend on which slot is the partner (slot 1 is handled the
    // same on the host, where it is the partner, as on a client), so for one paint every screen gives each
    // player the same colour.
    inline uint32_t SlotColor(const uint32_t* pal, int n, const uint32_t* spare, int ns, int k, uint32_t peer) {
        if (!pal || n <= 0) return 0;
        if (k < 0 || k >= n) k = 0;
        if (k == 0 || !peer || !LooksAlike(pal[k], peer)) return pal[k];
        if (!spare) ns = 0;
        uint32_t taken[64]; int nt = 0;
        taken[nt++] = peer;
        for (int j = 1; j < n && nt < 64; ++j)
            if (!LooksAlike(pal[j], peer)) taken[nt++] = pal[j];
        uint32_t pick = pal[k];
        for (int j = 1; j <= k; ++j) {                 // moved slots in order; each one's pick is taken
            if (!LooksAlike(pal[j], peer)) continue;
            uint32_t best = pal[j]; int bestNear = -1, bestFar = -1; bool free = false;
            for (int c = 1; c < n + ns; ++c) {
                uint32_t col = c < n ? pal[c] : spare[c - n];
                int minD = 1 << 30;
                for (int t = 0; t < nt; ++t) { int d = Dist2(col, taken[t]); if (d < minD) minD = d; }
                bool ok = minD >= 9000;
                int near = Dist2(col, pal[j]);
                if (ok && (!free || near < bestNear)) { free = true; best = col; bestNear = near; }
                else if (!free && minD > bestFar) { best = col; bestFar = minD; }
            }
            pick = best;
            if (nt < 64) taken[nt++] = pick;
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
