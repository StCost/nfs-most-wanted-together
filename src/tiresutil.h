#pragma once
#include <cstdint>

// Flat tyres of a player's car. The game keeps a byte per tyre (ISpikeable 0x68CC70 +0x1C): 0 sound,
// 1 punctured, 2 blown out. Only the car's owner decides; the others get it when it changes (PKT_TIRES).
namespace Tires {
    constexpr uint32_t RepeatMs = 1000;   // a change is sent once more, this long after (UDP may drop it)
    constexpr uint32_t FlatMs = 5000;     // while a tyre is flat its owner looks again, and resends, this often
    // the four bytes in two bits each
    inline uint8_t Pack(const uint8_t t[4]) {
        uint8_t s = 0;
        for (int i = 0; i < 4; ++i) s |= (uint8_t)((t[i] > 2 ? 2 : t[i]) << (i * 2));
        return s;
    }
    inline uint8_t Get(uint8_t state, int i) { return (uint8_t)((state >> (i * 2)) & 3); }
    inline bool Valid(uint8_t state) { for (int i = 0; i < 4; ++i) if (Get(state, i) == 3) return false; return true; }
    // a packet that arrived late (stamp: the sender's tick count at the change) doesn't undo a newer one
    inline bool Newer(uint32_t stamp, uint32_t last, bool haveLast) { return !haveLast || (int32_t)(stamp - last) >= 0; }
    // what the owner sends this tick: 0 nothing, 1 a change (repeated once after RepeatMs), 2 a plain resend
    inline int SendKind(bool resync, bool flat, bool peers, bool me, uint32_t now, uint32_t stamp, uint32_t repeatAt) {
        if (resync && peers && me) return 1;
        if (flat && peers && me && now - stamp >= RepeatMs) return 2;
        if (repeatAt && (int32_t)(now - repeatAt) >= 0) return 2;
        return 0;
    }
}
