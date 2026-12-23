#pragma once
// Horn ([Coop] Horn): in co-op the speedbreaker is off, so its key / button sounds the car's horn instead,
// heard by every player (the other players' horns get quieter with distance). Pure logic, tested
// (tests\test_horn.cpp); the game side is horn.inl.
#include <cstdint>

#include <cmath>

namespace Horn {
    constexpr int GAMEBREAKER_ACTION = 8;      // the game's action id of the speedbreaker bind
    constexpr float HELD_THRESHOLD = 0.5f;     // a button binding reads 1 held / 0 released
    constexpr uint8_t STATE_BIT = 1;           // CarState::pad2[1] bit 0: the sender's horn sounds
    constexpr int MAX_VOLUME = 0x7FFF;
    constexpr int HORN_VOLUME = MAX_VOLUME / 2;   // the players' horns play at half the sound system's full volume
    constexpr int PITCH_1 = 0x1000;            // 4.12 fixed point: 1.0 = the sample's own pitch
    constexpr int MAX_SAMPLE = 50;             // the sample bank's last index
    constexpr float FULL_VOLUME_M = 10.f;      // closer than this: as loud as our own
    constexpr float SILENT_M = 150.f;          // farther than this: not heard
    constexpr unsigned TAP_MS = 600;           // a single press the game reports (no held value): this long
    constexpr unsigned STALE_MS = 700;         // no fresh state from that player for this long: their horn stops

    constexpr int ATTACK_MS = 30;              // [Coop] HornAttackMs: silence -> full this fast (no click)
    constexpr int RELEASE_MS = 150;            // [Coop] HornReleaseMs: full -> silence this fast after letting go
    constexpr int MAX_ENVELOPE_MS = 2000;

    // The horn's volume envelope: gain 0..1 rises by dtMs/attackMs while the horn is wanted and falls by
    // dtMs/releaseMs after; a time of 0 (or less) means instant. The voice stops once the gain is back at 0.
    inline float EnvelopeStep(float gain, bool on, float dtMs, int attackMs, int releaseMs) {
        if (!(gain >= 0.f)) gain = 0.f;                 // NaN
        if (!(dtMs > 0.f)) dtMs = 0.f;
        if (on) gain = attackMs > 0 ? gain + dtMs / (float)attackMs : 1.f;
        else gain = releaseMs > 0 ? gain - dtMs / (float)releaseMs : 0.f;
        return gain < 0.f ? 0.f : gain > 1.f ? 1.f : gain;
    }
    // the volume handed to the sound system: the voice's volume scaled by the gain, 0 only when silent
    inline int EnvelopeVolume(int volume, float gain) {
        if (volume <= 0 || !(gain > 0.f)) return 0;
        int v = (int)(volume * (gain > 1.f ? 1.f : gain) + 0.5f);
        return v < 1 ? 1 : v;
    }
    // A voice starting from silence starts at this gain, not one frame into the attack: a frame is 20..35 ms,
    // as long as the whole attack, so the first volume was already ~95% (a click, 12 Dec trace)
    constexpr float START_GAIN = 0.001f;
    // (attack 0 = instant: full volume from the first frame)
    inline float EnvelopeStart(float gain, bool sounding, bool on, int attackMs = ATTACK_MS) {
        return (on && !sounding && gain <= 0.f) ? (attackMs <= 0 ? 1.f : START_GAIN) : -1.f;
    }
    inline int ClampEnvelopeMs(int ms, int def) { return ms < 0 ? def : ms > MAX_ENVELOPE_MS ? MAX_ENVELOPE_MS : ms; }

    struct Binding { int action; float value; };
    inline bool BindHeld(const Binding* b, int n, int action = GAMEBREAKER_ACTION) {
        for (int i = 0; i < n; ++i)
            if (b[i].action == action && b[i].value >= HELD_THRESHOLD && b[i].value <= 2.f) return true;
        return false;
    }

    // the volume (0..HORN_VOLUME) of another player's horn `distM` metres away: full up to FULL_VOLUME_M,
    // then falling off (squared) to nothing at SILENT_M
    inline int Volume(float distM) {
        if (!(distM >= 0.f)) return 0;                  // NaN / negative: not heard
        if (distM <= FULL_VOLUME_M) return HORN_VOLUME;
        if (distM >= SILENT_M) return 0;
        float t = (SILENT_M - distM) / (SILENT_M - FULL_VOLUME_M);
        return (int)(HORN_VOLUME * t * t + 0.5f);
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

    // Where another player's horn sounds from: the Csis horn block's azimuth (+0x10), 0..0xFFFF for a full
    // circle around the listener. `fwd` / `right` are the listener's ahead / right directions, `to` points from
    // the listener to the horn (all in world space, any length). The angle is measured from straight ahead;
    // AZIMUTH_RIGHT_SIGN says which way it grows (+1: towards the right, -1: towards the left).
    constexpr int AZIMUTH_RIGHT_SIGN = 1;
    inline int Azimuth(const float* fwd, const float* right, const float* to, int rightSign = AZIMUTH_RIGHT_SIGN) {
        float a = fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2];
        float r = right[0] * to[0] + right[1] * to[1] + right[2] * to[2];
        if (!(a == a) || !(r == r) || (a == 0.f && r == 0.f)) return 0;    // on top of us / NaN: ahead
        float ang = atan2f(r * (float)rightSign, a);                         // -pi..pi, 0 = ahead
        int u = (int)lroundf(ang * (65536.f / 6.28318530718f));
        return u & 0xFFFF;
    }
    // the bearing in degrees (-180..180, + = right) of `to` from the listener, for the log
    inline float BearingDeg(const float* fwd, const float* right, const float* to) {
        float a = fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2];
        float r = right[0] * to[0] + right[1] * to[1] + right[2] * to[2];
        return (a == 0.f && r == 0.f) ? 0.f : atan2f(r, a) * 57.2957795f;
    }
}
