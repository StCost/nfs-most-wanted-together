#pragma once
// Horn ([Coop] Horn): in co-op the speedbreaker is off, so its key / button sounds the car's horn instead,
// heard by every player (the other players' horns get quieter with distance). Pure logic, tested
// (tests\test_horn.cpp); the game side is horn.inl.
#include <cstdint>

namespace Horn {
    constexpr int GAMEBREAKER_ACTION = 8;      // the game's action id of the speedbreaker bind
    constexpr float HELD_THRESHOLD = 0.5f;     // a button binding reads 1 held / 0 released
    constexpr uint8_t STATE_BIT = 1;           // CarState::pad2[1] bit 0: the sender's horn sounds
    constexpr int MAX_VOLUME = 0x7FFF;
    constexpr int PITCH_1 = 0x1000;            // 4.12 fixed point: 1.0 = the sample's own pitch
    constexpr int MAX_SAMPLE = 50;             // the sample bank's last index
    constexpr float FULL_VOLUME_M = 10.f;      // closer than this: as loud as our own
    constexpr float SILENT_M = 150.f;          // farther than this: not heard
    constexpr unsigned TAP_MS = 600;           // a single press the game reports (no held value): this long
    constexpr unsigned STALE_MS = 700;         // no fresh state from that player for this long: their horn stops

    struct Binding { int action; float value; };
    inline bool BindHeld(const Binding* b, int n, int action = GAMEBREAKER_ACTION) {
        for (int i = 0; i < n; ++i)
            if (b[i].action == action && b[i].value >= HELD_THRESHOLD && b[i].value <= 2.f) return true;
        return false;
    }

    // the volume (0..MAX_VOLUME) of another player's horn `distM` metres away: full up to FULL_VOLUME_M,
    // then falling off (squared) to nothing at SILENT_M
    inline int Volume(float distM) {
        if (!(distM >= 0.f)) return 0;                  // NaN / negative: not heard
        if (distM <= FULL_VOLUME_M) return MAX_VOLUME;
        if (distM >= SILENT_M) return 0;
        float t = (SILENT_M - distM) / (SILENT_M - FULL_VOLUME_M);
        return (int)(MAX_VOLUME * t * t + 0.5f);
    }

    inline int ClampSample(int s) { return s < 0 ? 0 : s > MAX_SAMPLE ? MAX_SAMPLE : s; }

    // Our horn sounds while the bind is held, or for TAP_MS after a press the game reported (toggle call)
    inline bool OwnSounds(bool bindHeld, uint32_t nowMs, uint32_t lastTapMs, bool haveTap) {
        return bindHeld || (haveTap && nowMs - lastTapMs < TAP_MS);
    }
    // a pending wait (retry backoff, test horn) still runs: only compared while pending, so the tick
    // counter passing 2^31 never makes an idle timer look "in the future"
    inline bool Pending(bool pending, uint32_t nowMs, uint32_t untilMs) {
        return pending && (int32_t)(untilMs - nowMs) > 0;
    }
    // another player's horn: their state says so and it is fresh
    inline bool RemoteSounds(uint8_t pad2_1, uint32_t nowMs, uint32_t recvMs) {
        return (pad2_1 & STATE_BIT) != 0 && nowMs - recvMs < STALE_MS;
    }
}
