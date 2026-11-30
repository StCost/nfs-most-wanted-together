#pragma once
// Player name tags ([UI] NameTags): the overhead marker, the minimap blip and the pursuit bar of each other
// player carry the first 3 letters of the name, upper case. Every game works them out the same way from the
// same slot names, so a player has the same tag on every screen.
#include <cstring>

namespace NameTag {
    constexpr int kLen = 3;
    struct Tag { char s[kLen + 1] = {}; };

    inline bool Same(const Tag& a, const Tag& b) { return !strcmp(a.s, b.s); }

    // The first kLen letters / digits of the name, upper case (other characters skipped); none: "P" + the
    // player number (slot + 1).
    inline Tag Base(const char* name, int slot) {
        Tag t; int n = 0;
        for (const char* p = name ? name : ""; *p && n < kLen; ++p) {
            char c = *p;
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) t.s[n++] = c;
        }
        if (!n) { t.s[0] = 'P'; t.s[1] = (char)('1' + slot % 9); }
        return t;
    }

    // Every present slot's tag, no two alike: the lower slot keeps its own, a later one with the same tag ends
    // in its player number ("MWT", "MW2"), else is "P" + it, else "#" + it (no name gives a '#').
    inline void All(const char* const* names, const bool* present, int n, Tag* out) {
        for (int k = 0; k < n; ++k) {
            out[k] = Tag{};
            if (!present[k]) continue;
            Tag base = Base(names[k], k);
            char d = (char)('1' + k % 9);
            Tag cand[3] = { base, base, Tag{} };
            size_t len = strlen(base.s);
            cand[1].s[len < (size_t)kLen ? len : kLen - 1] = d;
            cand[2].s[0] = 'P'; cand[2].s[1] = d;
            Tag last; last.s[0] = '#'; last.s[1] = d;
            out[k] = last;
            for (const Tag& c : cand) {
                bool taken = false;
                for (int j = 0; j < k; ++j) if (present[j] && Same(out[j], c)) taken = true;
                if (!taken) { out[k] = c; break; }
            }
        }
    }
}
