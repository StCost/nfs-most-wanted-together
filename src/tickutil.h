#pragma once
// GetTickCount() deadlines (tests\test_pursuit.cpp). A deadline of 0 means "not set yet": a plain signed
// compare against 0 goes wrong once the tick count passes 0x80000000 (about 24.9 days of uptime).
#include <cstdint>

namespace Tick {
    // A "next time" deadline: due when unset, else once now has reached it.
    inline bool Due(uint32_t now, uint32_t next) { return next == 0 || (int32_t)(now - next) >= 0; }
    // A "hold until" deadline: active only when set and still ahead of now.
    inline bool Before(uint32_t now, uint32_t until) { return until != 0 && (int32_t)(until - now) > 0; }
    // true when due; the next one `ms` later. For work a few times a second is enough for.
    inline bool Every(uint32_t now, uint32_t& next, uint32_t ms) {
        if (!Due(now, next)) return false;
        next = (now + ms) | 1;
        return true;
    }
}
