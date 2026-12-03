#pragma once
// The game's own menus for MW Together (src/nativeui.cpp): the parts that don't need the game, so the
// tests cover them - the merged string table, typed-text cleanup and what happens at start.
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include "togetherutil.h"

namespace NativeUtil {

// One entry of the game's string table (RecordTable, sorted by hash; binary-searched by SearchForString)
struct StringRec { uint32_t hash; const char* str; };

// The game's table plus ours, sorted by hash. A hash the game already has keeps the game's string.
inline std::vector<StringRec> MergeStrings(const StringRec* game, int n, const std::vector<StringRec>& ours) {
    std::vector<StringRec> v(game, game + (n > 0 ? n : 0));
    std::vector<uint32_t> have; have.reserve(v.size());
    for (const StringRec& r : v) have.push_back(r.hash);
    std::sort(have.begin(), have.end());
    for (const StringRec& r : ours)
        if (!std::binary_search(have.begin(), have.end(), r.hash)) v.push_back(r);
    std::stable_sort(v.begin(), v.end(), [](const StringRec& a, const StringRec& b) { return a.hash < b.hash; });
    return v;
}

// Text typed in the game's own text entry: only what the field takes, at most its length
inline std::string CleanText(TogetherUtil::Field f, const std::string& in) {
    std::string out;
    for (char c : in) {
        if (!TogetherUtil::Accepts(f, c)) continue;
        if ((int)out.size() >= TogetherUtil::MaxLen(f)) break;
        out += c;
    }
    return out;
}

// What the start does.
//   askAtMenu:  the quick start stops at the main menu until Host / Join is picked there
//   openPage:   the overlay page opens by itself (the game's menus couldn't be extended)
//   netAtStart: host / join right away with the saved settings
struct StartPlan { bool askAtMenu; bool openPage; bool netAtStart; };
inline StartPlan PlanStart(bool setupDone, bool autoConnect, bool nativeMenus) {
    bool ask = !setupDone || !autoConnect;
    return { ask && nativeMenus, ask && !nativeMenus, !ask };
}

// A name as the main menu's profile box can show it: only characters the menu font has (printable
// ASCII), at most 15, no spaces around it.
inline std::string MenuName(const std::string& in) {
    std::string o;
    for (unsigned char c : in) if (c >= 0x20 && c < 0x7F && o.size() < 15) o += (char)c;
    while (!o.empty() && o.back() == ' ') o.pop_back();
    size_t a = o.find_first_not_of(' ');
    return a == std::string::npos ? std::string() : o.substr(a);
}
// The main menu's name stack: our profile name stays in the game's own box; while connected, the other
// players' names (the alias of the career profile each plays) go in copies of that box stacked above it,
// the nearest first. Empty names are left out; at most kMaxOtherNames (7 others in an 8-player game).
constexpr int kMaxOtherNames = 7;
inline std::vector<std::string> OtherMenuNames(const std::vector<std::string>& others, bool connected) {
    std::vector<std::string> out;
    if (!connected) return out;
    for (const std::string& n : others) {
        std::string c = MenuName(n);
        if (!c.empty() && (int)out.size() < kMaxOtherNames) out.push_back(c);
    }
    return out;
}

// One Together screen (main menu Together, pause Together, and Options > Together):
// Connection, Connect to IP (Join only), Reconnect on launch, Partner marker, Show nicknames, Auto save, Free drag steering, the start /
// stop action, then the remaining settings. The list fits in the 9 visible row slots.
enum Row {
    W_MODE, W_HOSTIP, W_AUTO, W_MARKER, W_NAMES, W_AUTOSAVE, W_FREEDRAG, W_START, W_COUNT
};
enum class Screen { Settings, Connect };

inline std::vector<int> TogetherRows(Screen /*screen*/, bool host) {
    std::vector<int> v;
    v.push_back(W_MODE);
    if (!host) v.push_back(W_HOSTIP);
    v.push_back(W_AUTO);
    v.push_back(W_MARKER);
    v.push_back(W_NAMES);
    v.push_back(W_AUTOSAVE);
    v.push_back(W_FREEDRAG);
    v.push_back(W_START);
    return v;
}

// The action row: Host mode uses Start Host / Stop Host; Join mode uses Connect / Disconnect.
inline const char* ConnectionActionTitle(bool host, bool running) {
    if (host) return running ? "Stop Host" : "Start Host";
    return running ? "Disconnect" : "Connect";
}

// Type into the visible row (do not open the game's text-entry page). The game's
// BeginTextInput hides the value on Pause_Options.fng and, on a mouse click, can
// open a blank page on Options.fng too. Esc ends the edit; Back then leaves.
inline bool SoftEditPackage(const char* pkg) {
    if (!pkg || !pkg[0]) return false;
    auto eq = [](const char* a, const char* b) {
        while (*a && *b) {
            unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
            if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
            if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
            if (ca != cb) return false;
        }
        return !*a && !*b;
    };
    return eq(pkg, "Pause_Options.fng") || eq(pkg, "Options.fng");
}

// A blocked EXITCOMPLETE must not start or finish a text edit. A mouse click on
// an Options row can raise EXITCOMPLETE without PAD_ACCEPT; treating that as
// Enter opened a soft-edit and left the player stuck on a blank screen.
inline bool BeginEditOnBlockedLeave() { return false; }

// After soft-edit starts we wait for the opening Enter (or a gamepad-mapped
// Accept that Widescreen Fix may hold) to go up, so that key does not also
// commit the field. Esc always cancels, even during this wait. If the key
// stays down (sticky Accept), stop waiting after SoftWaitReleaseMs.
constexpr unsigned SoftWaitReleaseMs = 250;
inline bool SoftWaitReleaseDone(bool enterDown, unsigned waitedMs,
                                unsigned timeoutMs = SoftWaitReleaseMs) {
    return !enterDown || waitedMs >= timeoutMs;
}

// One key on the Together screen (Enter, Esc), polled each time the game reads its keyboard.
// It acts once per press, on the down edge; a press that acted (or that ended a text edit)
// stays hidden from the game until it is let go, so one press can't also confirm, reopen
// the field or make the screen leave. A press that did not act passes to the game.
struct KeyLatch { bool prev = false; bool eating = false; };
enum class KeyStep { Pass, Act, Swallow };
inline KeyStep StepKey(KeyLatch& k, bool down) {
    bool edge = down && !k.prev;
    k.prev = down;
    if (!down) { k.eating = false; return KeyStep::Pass; }
    if (k.eating) return KeyStep::Swallow;
    return edge ? KeyStep::Act : KeyStep::Pass;
}
// The key was handled somewhere else this poll (the text edit): eat it while it stays down.
inline void HoldKey(KeyLatch& k, bool down) { k.prev = down; k.eating = down; }

// The same for the pad's buttons (XInput bits): a button that was already down when the
// edit started (the A that opened it) has to go up before it counts.
inline bool PadEdge(uint16_t now, uint16_t prev, uint16_t bit) { return (now & bit) && !(prev & bit); }

// The game's own text entry takes keys two FE ticks after it opens. If it never does (no FE ticks
// reach the screen) the row is typed in our own way instead.
constexpr unsigned NativeEntryWaitMs = 1500;
inline bool NativeEntryStalled(bool wentLive, unsigned waitedMs, unsigned limitMs = NativeEntryWaitMs) {
    return !wentLive && waitedMs >= limitMs;
}

// The row while it is being typed: the text and a cursor, so it is plain that typing goes there.
inline std::string SoftEditShown(const std::string& text) { return text + "_"; }

// A window of `slots` rows over `count` rows. MoveScroll steps `focus` by `dir` and
// shifts `scroll` only when the new focus would leave the window (including wrap).
// When every row fits, moved is false so the game can change the highlight itself.
struct ScrollView { int scroll; int focus; bool moved; };

inline int ClampScroll(int count, int slots, int scroll) {
    if (slots <= 0 || count <= slots) return 0;
    if (scroll < 0) return 0;
    if (scroll > count - slots) return count - slots;
    return scroll;
}

inline int VisibleIndex(int count, int slots, int scroll, int logical) {
    int sc = ClampScroll(count, slots, scroll);
    int vis = (slots > 0 && count > slots) ? slots : count;
    if (logical < sc || logical >= sc + vis) return -1;
    return logical - sc;
}

inline ScrollView MoveScroll(int count, int slots, int scroll, int focus, int dir) {
    ScrollView o{ scroll, focus, false };
    if (count <= 0) return o;
    if (slots <= 0) slots = count;
    int next = focus + dir;
    if (next < 0) next = count - 1;
    else if (next >= count) next = 0;
    o.focus = next;
    if (count <= slots) { o.scroll = 0; return o; }
    int sc = scroll;
    if (next < sc) sc = next;
    else if (next >= sc + slots) sc = next - slots + 1;
    sc = ClampScroll(count, slots, sc);
    o.scroll = sc;
    o.moved = (sc != scroll);
    return o;
}

// The game's text entry ends its string with a blinking caret: '|' while it shows, ' ' while it is
// hidden. The two glyphs aren't the same width, so a centred value moved sideways every blink. Pick a
// caret (the game's '|' first) and a run of spaces that measure the same in this font, and use them for
// the two states: the text then stays put. width(s) is the game's own measure of the whole string (so
// the last letter's kerning counts). Strings that don't end in the caret slot are left as they are.
constexpr const wchar_t* kCaretGlyphs = L"|Il1";
template <class Width>
std::wstring SteadyCaretText(const std::wstring& shown, Width width) {
    if (shown.empty()) return shown;
    wchar_t last = shown.back();
    if (last != L'|' && last != L' ') return shown;
    std::wstring base = shown.substr(0, shown.size() - 1);
    std::wstring bestCaret = L"|";
    int bestSpaces = 1;
    float bestErr = -1.0f;
    for (const wchar_t* g = kCaretGlyphs; *g; ++g) {
        float on = width(base + *g);
        for (int k = 0; k <= 4; ++k) {
            float off = width(base + std::wstring((size_t)k, L' '));
            float err = on > off ? on - off : off - on;
            // a later glyph only wins when it is clearly closer (the game's '|' looks right)
            float margin = g == kCaretGlyphs ? 0.0f : 0.25f;
            if (bestErr < 0.0f || err + margin < bestErr) { bestErr = err; bestCaret = std::wstring(1, *g); bestSpaces = k; }
        }
    }
    return last == L'|' ? base + bestCaret : base + std::wstring((size_t)bestSpaces, L' ');
}

}  // namespace NativeUtil
