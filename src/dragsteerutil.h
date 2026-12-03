// [Race] FreeDragSteering patch state (dragsteer.inl). Pure logic, tested in test_util.
#pragma once

namespace DragSteerUtil {
    enum State { Unknown = -1, Lanes = 0, Free = 1, Failed = 2 };
    // what to do this frame: true = write the patch for `want` (Free / Lanes) now
    inline bool ShouldPatch(int state, bool want, bool inRace) {
        if (state == Failed || inRace) return false;      // never in the middle of a race
        if (state == Unknown) return want;                 // off at start: the game's own code is already there
        return state != (want ? Free : Lanes);
    }
    inline int After(int state, bool want, bool ok) {
        if (!ok) return Failed;
        (void)state;
        return want ? Free : Lanes;
    }
}
