// Quick race settings shared with the event invitation (event.inl, net.cpp). Pure logic, tested.
// The block is cFrontendDatabase's RaceSettings as FillCustomRace (0x56DD20) reads it: +4 laps,
// +5 direction (1 = reversed), +7 AI opponents, +8 difficulty, +9 heat (with cops), +0xA traffic,
// +0xB catch-up, +0xC cops.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace QuickRace {
    constexpr int kSize = 16;
    enum { kLaps = 4, kDir = 5, kOpp = 7, kDiff = 8, kHeat = 9, kTraffic = 10, kCatchUp = 11, kCops = 12 };

    // a sane block (anything else is not used: a wrong read must never start a broken race)
    inline bool Valid(const uint8_t* s) {
        return s && s[kLaps] <= 10 && s[kOpp] <= 7 && s[kDiff] <= 2 && s[kTraffic] <= 4 &&
               s[kCatchUp] <= 1 && s[kCops] <= 1 && s[kDir] <= 1 && s[kHeat] <= 10;
    }
    inline void Describe(const uint8_t* s, char* out, size_t n) {
        static const char* const kDiffName[3] = { "easy", "medium", "hard" };
        snprintf(out, n, "%d lap(s), %d opponent(s), %s, traffic %d, catch-up %s, cops %s%s", s[kLaps], s[kOpp],
                 s[kDiff] <= 2 ? kDiffName[s[kDiff]] : "?", s[kTraffic], s[kCatchUp] ? "on" : "off",
                 s[kCops] ? "on" : "off", s[kDir] == 1 ? ", reversed" : "");
    }

    // Our own block (the race we start) and the ones that came with invitations, by event hash.
    struct Store {
        struct Entry { uint32_t hash = 0; uint8_t s[kSize] = {}; };
        Entry own, recv[4];
        int next = 0;

        void SetOwn(uint32_t hash, const uint8_t* s) { own.hash = hash; memcpy(own.s, s, kSize); }
        void ClearOwn() { own.hash = 0; }
        // an invitation for hash: with a block (s) it's kept, without one any old block for it is dropped
        void Received(uint32_t hash, const uint8_t* s) {
            if (!hash) return;
            for (Entry& e : recv) if (e.hash == hash) { if (s) memcpy(e.s, s, kSize); else e.hash = 0; return; }
            if (!s) return;
            Entry& e = recv[next]; next = (next + 1) % 4;
            e.hash = hash; memcpy(e.s, s, kSize);
        }
        // what goes out with our invitation (quick races only, context 0): ours, or the one we joined with
        bool ForSend(uint32_t hash, int context, uint8_t* out) const {
            if (!hash || context != 0) return false;
            if (own.hash == hash) { memcpy(out, own.s, kSize); return true; }
            return ForJoin(hash, out);
        }
        // what a joining game fills its race with: only a block that came with an invitation
        bool ForJoin(uint32_t hash, uint8_t* out) const {
            if (!hash) return false;
            for (const Entry& e : recv) if (e.hash == hash) { memcpy(out, e.s, kSize); return true; }
            return false;
        }
    };
}
