#pragma once
// Decisions of the rolling-start freeze and of the restart-by-state follow (event.inl), pure so they are tested.
#include <cstdint>

namespace RollUtil {
    constexpr uint32_t kFreezeLimitMs = 15000;   // the freeze lets go by itself after this
    constexpr uint32_t kBackWaitMs = 1500;       // their restart message may still come this long

    struct Freeze {
        bool held = false;   // our request is in the game's pause counter
        bool used = false;   // once per start: the safety limit must not freeze it again
        uint32_t since = 0;
    };
    struct FreezeIn {
        int stage = 0;               // g_stage: 1 = waiting for the grid
        bool racingMode = false, nis = false, holding = false, connected = false, startTogether = true;
        bool pursuitChallenge = false;   // the rolling kind of start
        bool peerComing = false;         // another player is joining this event
        bool peerOnGrid = false;         // ... and is already on its grid
    };
    // freeze the world at the first frame: only a rolling start, only while the other player is still coming
    inline bool ShouldFreeze(const Freeze& f, const FreezeIn& in) {
        return in.stage == 1 && in.racingMode && !in.nis && !f.held && !f.used && !in.holding && in.connected && in.startTogether &&
               in.pursuitChallenge && in.peerComing && !in.peerOnGrid;
    }
    enum Release { Keep, Ready, PeerGone, SafetyLimit };
    inline Release ReleaseWhy(const Freeze& f, int stage, bool connected, uint32_t now) {
        if (!f.held) return Keep;
        if (stage != 1) return Ready;
        if (!connected) return PeerGone;
        if ((uint32_t)(now - f.since) > kFreezeLimitMs) return SafetyLimit;
        return Keep;
    }
    // the game's pause-request counter: ours is one count, taken once and given back once
    inline bool Take(Freeze& f, int& counter, uint32_t now) { if (f.held) return false; ++counter; f.held = f.used = true; f.since = now; return true; }
    inline bool Give(Freeze& f, int& counter) { if (!f.held) return false; f.held = false; if (counter > 0) --counter; return true; }
    // a new start (stage != 1 or another event) allows one more freeze
    inline void NewStart(Freeze& f) { f.used = false; }
    // a closed menu took our request away: put it back
    inline void Refresh(const Freeze& f, int& counter) { if (f.held && counter <= 0) counter = 1; }

    // one other player, seen from our results screen: did they restart while we still race / look at results?
    struct PeerBack { uint32_t outOf = 0, outGen = 0, backAt = 0; bool pressed = false; };
    enum Step { None, Started, Waiting, Press };
    struct BackIn {
        uint32_t event = 0;          // our event hash (0: not racing)
        bool peerOut = false;        // finished / out
        bool peerFresh = false;      // racing from the start again
        bool justRestarted = false;  // we restarted here less than 3 s ago
        bool ourOver = false;        // our run is over (out / results screen)
        uint32_t restartGen = 0;     // counts restarts done here
    };
    inline void Reset(PeerBack& b, uint32_t event) { if (!event) b.outOf = 0; b.backAt = 0; b.pressed = false; }
    inline Step Advance(PeerBack& b, const BackIn& in, uint32_t now) {
        if (in.peerOut && in.justRestarted) { b.backAt = 0; return None; }
        if (in.peerOut) { b.outOf = in.event; b.outGen = in.restartGen; b.backAt = 0; b.pressed = false; return None; }
        if (b.outOf != in.event || !in.peerFresh || b.pressed) return None;
        if (!in.ourOver) { b.backAt = 0; if (in.restartGen != b.outGen) b.outOf = 0; return None; }
        if (!b.backAt) { b.backAt = now | 1; return Started; }
        if ((uint32_t)(now - b.backAt) < kBackWaitMs) return Waiting;
        return Press;
    }
}
