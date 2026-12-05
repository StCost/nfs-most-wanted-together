// Which part of the game each player is in (Career, Challenge Series, Quick Race), from the front end's
// game mode bits (cFrontendDatabase +0x12C: 1 career, 2 challenge, 4 quick race; cleared only at the main
// menu), sent in CarState::feMode. The notice "<name> entered <mode>" shows when a player's mode changes.
// Pure logic, tested in test_util.
#pragma once
#include <cstdint>

namespace ModeUtil {
    enum Mode : uint8_t { ModeNone = 0, ModeCareer = 1, ModeChallenge = 2, ModeQuickRace = 3 };

    inline uint8_t FromFeBits(uint32_t bits) {
        if (bits & 1) return ModeCareer;
        if (bits & 2) return ModeChallenge;
        if (bits & 4) return ModeQuickRace;
        return ModeNone;
    }
    inline const char* Name(uint8_t m) {
        switch (m) { case ModeCareer: return "Career"; case ModeChallenge: return "Challenge Series"; case ModeQuickRace: return "Quick Race"; }
        return "";
    }
    // one per other player: the mode to announce now, or ModeNone. The main menu (ModeNone) in between is no
    // change (Career -> main menu -> Career says nothing); the first mode seen after they connect is news only
    // when it isn't the career everyone starts in.
    struct Tracker {
        bool    seen = false;
        uint8_t announced = ModeNone;
        uint8_t Update(uint8_t m) {
            if (m == ModeNone || m > ModeQuickRace) return ModeNone;
            if (!seen) { seen = true; announced = m; return m != ModeCareer ? m : ModeNone; }
            if (m == announced) return ModeNone;
            announced = m;
            return m;
        }
        void Reset() { *this = Tracker{}; }
    };
}
