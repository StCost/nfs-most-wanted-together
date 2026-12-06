#pragma once
// FECustomizationRecord is a table of 16-bit part indices (Unlimiter / MW v1.3).
// Body colour is CARSLOTID_BASE_PAINT = 0x4C (slot 76). The RGB itself lives on
// that CarPart as the RED / GREEN / BLUE attributes and is read at runtime.
#include <cstdint>
#include <cstring>
#include <cstdio>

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
    // Texture name hash of the game (bStringHash 0x460BF0: x = x * 33 + c, from 0xFFFFFFFF).
    inline uint32_t TexHash(const char* s) {
        uint32_t x = 0xFFFFFFFFu;
        while (s && *s) x = x * 33u + (uint8_t)*s++;
        return x;
    }
    // car skin slots (the game's 12, raised to 16)
    constexpr int kSkinSlots = 16;
    // Hash of "DUMMY_WHEEL<n>" for n in 1..16 (0 otherwise), worked out once.
    inline uint32_t WheelHash(int n) {
        static uint32_t tab[kSkinSlots + 1] = {};
        if (n < 1 || n > kSkinSlots) return 0;
        if (!tab[n]) {
            char name[16];
            snprintf(name, sizeof(name), "DUMMY_WHEEL%d", n);
            tab[n] = TexHash(name);
        }
        return tab[n];
    }
    // Hash of "DUMMY_SKIN<n>" for n in 1..16 (0 otherwise), worked out once.
    inline uint32_t SkinHash(int n) {
        static uint32_t tab[kSkinSlots + 1] = {};
        if (n < 1 || n > kSkinSlots) return 0;
        if (!tab[n]) {
            char name[16];
            snprintf(name, sizeof(name), "DUMMY_SKIN%d", n);
            tab[n] = TexHash(name);
        }
        return tab[n];
    }
    // Rim slot of a missing rim texture: "DUMMY_WHEEL<n>" with n in 5..16 -> n, else 0. The game ships
    // only DUMMY_WHEEL1..4; slots 5..16 get a copy of DUMMY_WHEEL1 made at run time.
    inline int ExtraWheelSlot(uint32_t hash) {
        for (int n = 5; n <= kSkinSlots; ++n)
            if (WheelHash(n) == hash) return n;
        return 0;
    }
    // Skin slot of a missing skin texture: "DUMMY_SKIN<n>" with n in 13..16 -> n, else 0. The game ships
    // DUMMY_SKIN1..12; slots 13..16 get a copy of DUMMY_SKIN1 made at run time.
    inline int ExtraSkinSlot(uint32_t hash) {
        for (int n = 13; n <= kSkinSlots; ++n)
            if (SkinHash(n) == hash) return n;
        return 0;
    }
}
