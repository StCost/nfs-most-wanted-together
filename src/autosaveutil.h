// [Career] AutoSave (autosave.inl): when the career saves by itself. Pure logic, tested in test_util.
// Something worth saving (an event over, a pursuit over, a milestone) only marks a save as due; it
// happens once the player is calm in free roam (no event, no pursuit, no menu, results or loading screen,
// no cutscene) for a moment, and never twice within a short time.
#pragma once
#include <cstdint>

namespace AutoSaveUtil {
    constexpr uint32_t kCalmMs = 3000;     // calm this long before saving (results / bust screens gone)
    constexpr uint32_t kMinGapMs = 20000;  // at most one save in this time

    struct Gate {
        bool        due = false;
        const char* reason = "";
        bool        calm = false;
        uint32_t    calmSince = 0;
        bool        saved = false;
        uint32_t    lastSave = 0;

        void Note(const char* why) { if (!due) reason = why; due = true; }
        // true: save now. The caller reports the result with Done.
        bool Due(bool enabled, bool calmNow, uint32_t now) {
            if (!enabled) { due = false; calm = false; return false; }
            if (!calmNow) { calm = false; return false; }
            if (!calm) { calm = true; calmSince = now; }
            if (!due || (uint32_t)(now - calmSince) < kCalmMs) return false;
            if (saved && (uint32_t)(now - lastSave) < kMinGapMs) return false;
            return true;
        }
        // saved: counted, the gap starts; not saved: still due, tried again after the calm time
        void Done(bool ok, uint32_t now) {
            if (ok) { due = false; saved = true; lastSave = now; }
            else calmSince = now;
        }
    };

    // the end of something worth saving, from two readings: an event over (free roam, or straight into
    // another event); a pursuit over (-1 = no pursuit, -2 = not known)
    inline bool EventEnded(uint32_t prevEventHash, uint32_t eventHash) { return prevEventHash != 0 && eventHash != prevEventHash; }
    inline bool PursuitEnded(int prevStatus, int status) { return prevStatus >= 0 && status < 0; }
}
