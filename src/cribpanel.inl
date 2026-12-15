// ---- the safehouse career panel (Career Completion / Bounty / Cash) for every player in the lobby ----
// (speed.exe 1.3) The safe house menu is uiCareerCrib; its Setup (0x532220) fills the panel once:
//   FEPrintf(pkg, FEHashUpper("CAREER_DATA"), "%d%s", GameCompletionStats.career, "%" / " %")   (0x5324C0)
//   FEPrintf(pkg, FEHashUpper("BOUNTY_DATA"), "%$d", FEPlayerCarDB::GetTotalBounty)             (0x5324F8)
//   FEPrintf(pkg, FEHashUpper("CASH_DATA"),   "%$d", profile +0xB4)                             (0x53251F)
// with pkg the screen's package name (screen +0x10). cFrontendDatabase 0x91CF90, its user profile +0x10.
#include "fecopy.h"

namespace {
namespace Crib {
    using FECopy::B; using FECopy::Type; using FECopy::Hash; using FECopy::Data; using FECopy::Sane;
    using FECopy::Next; using FECopy::FirstChild; using FECopy::ChildCount;

    uint32_t HashUpper(const char* s) { return ((uint32_t(__cdecl*)(const char*))0x5AF1C0)(s); }   // FEHashUpper

    struct Stats { int pct = -1, bounty = 0, cash = 0; };
    // ours, from the profile (false: no career profile loaded)
    bool ReadOwn(Stats& out) {
        __try {
            uint8_t* fedb = nullptr; uint8_t* up = nullptr;
            if (!Mem::Read(0x91CF90, fedb) || !fedb || !Mem::Read((uintptr_t)fedb + 0x10, up) || !up) return false;
            alignas(8) uint8_t gcs[64] = {};
            ((void*(__thiscall*)(void*, void*))0x5A8780)(fedb, gcs);              // cFrontendDatabase::GetGameCompletionStats
            out.pct = gcs[1];
            out.bounty = (int)((uint32_t(__thiscall*)(void*))0x590500)(up + 0x414);   // FEPlayerCarDB::GetTotalBounty
            Mem::Read((uintptr_t)up + 0xB4, out.cash);
            return out.pct >= 0 && out.pct <= 100;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

#ifdef MWT_DEVTOOLS
    // test: two copies of one profile show the same numbers
    bool SetOwnCash(int cash) {
        __try {
            uint8_t* fedb = nullptr; uint8_t* up = nullptr;
            if (!Mem::Read(0x91CF90, fedb) || !fedb || !Mem::Read((uintptr_t)fedb + 0x10, up) || !up) return false;
            *(int*)(up + 0xB4) = cash;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
#endif

    // the others', by net slot. The name is kept with the numbers: a slot that empties or gets another
    // player (someone leaves, a new host takes over) shows nothing until that player's own numbers arrive.
    constexpr DWORD kSendMs = 3000, kStaleMs = 10000;
    struct Peer { Stats s; DWORD at = 0; char name[64] = {}; };
    Peer g_peers[MAX_PLAYERS];
    DWORD g_lastSend = 0;
    void OnPeerStats(int slot, int pct, int bounty, int cash) {
        if (slot < 0 || slot >= MAX_PLAYERS) return;
        Peer& p = g_peers[slot];
        if (p.s.pct != pct || p.s.bounty != bounty || p.s.cash != cash || !p.at)
            LOG("Safehouse panel: %s has career %d%%, bounty %d, cash %d", Net::SlotName(slot), pct, bounty, cash);
        p.s.pct = pct; p.s.bounty = bounty; p.s.cash = cash;
        p.at = GetTickCount();
        strncpy_s(p.name, Net::SlotName(slot), _TRUNCATE);
    }
    bool Fresh(int slot) {
        const Peer& p = g_peers[slot];
        return p.at && GetTickCount() - p.at < kStaleMs && p.name[0] && strncmp(p.name, Net::SlotName(slot), sizeof(p.name) - 1) == 0;
    }

    // ---- the others' panels: copies of ours, stacked above it, their name in the striped header ----
    constexpr int kPerColumn = 3;
    constexpr uint32_t kHeaderShade = 0xC6AFDD7E;
    constexpr float kRowStep = 106.f, kColumnStep = 244.f, kNameUp = 26.f;   // FE units (the panel is 235 x 104)
    struct Card { void* panel; void* value[3]; void* name; void* nameValue; int shown; };   // shown: -1 unknown, 0, 1
    Card g_cards[MAX_PLAYERS - 1];
    void* g_pkg = nullptr; void* g_src = nullptr; void* g_srcParent = nullptr;
    int g_fake = 0;   // test: "crib fake <n>" - n made-up players

    struct Entry { const char* name; Stats s; };
    int Entries(Entry* out) {
        static const char* fakes[] = { "Razor", "Bull", "Ronnie", "Baron", "Webster", "Ming", "Jewels" };
        int n = 0;
        for (int k = 0; k < MAX_PLAYERS && n < MAX_PLAYERS - 1; ++k)
            if (Fresh(k)) out[n++] = { Net::SlotName(k), g_peers[k].s };
        for (int i = 0; i < g_fake && n < MAX_PLAYERS - 1; ++i) {
            Entry e; e.name = fakes[i]; e.s.pct = 10 + i * 12; e.s.bounty = 150000 * (i + 1); e.s.cash = 4321 * (i + 1);
            out[n++] = e;
        }
        return n;
    }
    bool Hidden(void* o) { return (*(uint32_t*)(B(o) + 0x1C) & 1) != 0; }
    // the game sets the label texts at run time (language hash, +0x60): a copy still has the screen file's wording
    void CopyLabels(void* src, void* panel) {
        const char* names[3] = { "CAREER_DATA", "BOUNTY_DATA", "CASH_DATA" };
        void* g = FirstChild(src);
        for (int i = 0, n = ChildCount(src); i < n && g && i < 16; ++i, g = Next(g)) {
            if (Type(g) != 5) continue;
            bool statRow = false;
            void* o = FirstChild(g);
            for (int k = 0, m = ChildCount(g); k < m && o && k < 8; ++k, o = Next(o))
                for (const char* v : names) if (Hash(o) == HashUpper(v)) statRow = true;
            if (!statRow) continue;
            o = FirstChild(g);
            for (int k = 0, m = ChildCount(g); k < m && o && k < 8; ++k, o = Next(o)) {
                bool value = false;
                for (const char* v : names) if (Hash(o) == HashUpper(v)) value = true;
                uint32_t label = *(uint32_t*)(B(o) + 0x60);
                void* twin = value || Type(o) != 2 || !label ? nullptr : FECopy::FindTwin(src, panel, Hash(o));
                if (twin) ((void(__cdecl*)(void*, uint32_t))0x515C00)(twin, label);   // FEngSetLanguageHash
            }
        }
    }

    bool BuildCard(void* pkg, void* src, void* srcParent, void* row, int i, Card& c) {
        void* panel = FECopy::CloneGroup(src);
        int count = 0;
        if (!panel || !FECopy::SameShape(src, panel, 0, &count)) return false;   // (an unattached copy stays unused)
        FECopy::Finish(src, panel);
        void* nameRow = FECopy::CloneGroup(row);
        count = 0;
        if (!nameRow || !FECopy::SameShape(row, nameRow, 0, &count)) return false;
        FECopy::Finish(row, nameRow);
        const char* names[3] = { "CAREER_DATA", "BOUNTY_DATA", "CASH_DATA" };
        for (int k = 0; k < 3; ++k) {
            c.value[k] = FECopy::FindTwin(src, panel, HashUpper(names[k]));
            if (!c.value[k]) return false;
        }
        c.nameValue = FECopy::FindTwin(row, nameRow, HashUpper("CAREER_DATA"));
        c.name = nullptr;
        void* o = FirstChild(nameRow);
        for (int k = 0, n = ChildCount(nameRow); k < n && o && k < 8; ++k, o = Next(o))
            if (o != c.nameValue && Type(o) == 2) c.name = o;
        if (!c.nameValue || !c.name) return false;
        FECopy::MoveBy(nameRow, 0.f, -kNameUp);
        FECopy::AddTo(pkg, panel, nameRow);
        FECopy::MoveBy(panel, kColumnStep * (i / kPerColumn), -kRowStep * (i % kPerColumn + 1));
        FECopy::AddTo(pkg, srcParent, panel);
        c.panel = panel; c.shown = -1;
        return true;
    }
    void ForgetCards() { memset(g_cards, 0, sizeof(g_cards)); g_pkg = g_src = g_srcParent = nullptr; }
    void Show(Card& c, void* src, bool on) {
        if (c.shown == (on ? 1 : 0)) return;
        c.shown = on ? 1 : 0;
        FECopy::SetVisible(c.panel, on);
        if (on) { FECopy::MatchHidden(src, c.panel); FECopy::SetVisible(c.nameValue, false); CopyLabels(src, c.panel);
            // the header's dark strip draws over the name: off on the copies (the stripes stay)
            if (void* strip = FECopy::FindTwin(src, c.panel, kHeaderShade)) FECopy::SetVisible(strip, false);
        }
    }
    // a failed copy is tried again later, a few times only: every try uses UI memory
    constexpr int kMaxTries = 3;
    constexpr DWORD kRetryMs = 10000;
    int g_buildFails = 0, g_faults = 0;
    DWORD g_buildFailAt = 0;
    void UpdateCards() {
        void* fe = nullptr;
        if (!Mem::Read(0x91CADC, fe) || !fe) return;
        void* pkg = FECopy::FindPackage(fe, "MainMenu_Sub.fng");      // the safe house menu's package
        void* data = pkg ? FECopy::FindByHash(pkg, HashUpper("CAREER_DATA")) : nullptr;
        if (!data) { ForgetCards(); return; }                          // not there: our copies went with it
        void* row = nullptr; void* src = nullptr; void* srcParent = nullptr;
        void* top = FECopy::TopLevel(pkg);
        if (!FECopy::FindParent(top, nullptr, data, &row, 0) || !row) return;
        if (!FECopy::FindParent(top, nullptr, row, &src, 0) || !src) return;
        if (!FECopy::FindParent(top, nullptr, src, &srcParent, 0)) return;
        if (pkg != g_pkg || src != g_src) { ForgetCards(); g_pkg = pkg; g_src = src; g_srcParent = srcParent; g_buildFails = 0; }   // a new visit gets its own tries
        bool visible = !Hidden(src) && !Hidden(data);
        for (void* a = srcParent; visible && a; ) {
            visible = !Hidden(a);
            void* up = nullptr;
            if (!FECopy::FindParent(top, nullptr, a, &up, 0)) break;
            a = up;
        }
        Entry e[MAX_PLAYERS - 1];
        int n = visible ? Entries(e) : 0;
        for (int i = 0; i < MAX_PLAYERS - 1; ++i) {
            Card& c = g_cards[i];
            // the screen was rebuilt (a copy of ours has no hash; one of the game's objects at that address does)
            if (c.panel && (!FECopy::IsChild(pkg, g_srcParent, c.panel) || Hash(c.panel) != 0)) c = Card{};
            if (i >= n) { if (c.panel) Show(c, src, false); continue; }
            if (!c.panel) {
                if (g_buildFails >= kMaxTries || (g_buildFails && GetTickCount() - g_buildFailAt < kRetryMs)) continue;
                if (!BuildCard(pkg, src, g_srcParent, row, i, c)) {
                    c = Card{}; ++g_buildFails; g_buildFailAt = GetTickCount();
                    LOG("Safehouse panel: could not copy the panel (try %d of %d)", g_buildFails, kMaxTries);
                    continue;
                }
                g_buildFails = 0;
                LOG("Safehouse panel: panel %d added for %s", i + 1, e[i].name);
            }
            Show(c, src, true);
            auto print = (int(__cdecl*)(void*, const char*, ...))0x515D70;   // FEPrintf(FEString*, fmt, ...)
            print(c.name, "%s", e[i].name);
            print(c.value[0], "%d%%", e[i].s.pct);
            print(c.value[1], "%$d", e[i].s.bounty);
            print(c.value[2], "%$d", e[i].s.cash);
        }
    }
    void HideCardsGuarded() {
        __try { for (Card& c : g_cards) if (c.panel) FECopy::SetVisible(c.panel, false); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    // after a few faults the panels stay off: copying again every tick would fill the UI memory
    void UpdateCardsGuarded() {
        if (g_faults >= kMaxTries) return;
        __try { UpdateCards(); }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            HideCardsGuarded(); ForgetCards(); ++g_faults;
            LOG("Safehouse panel: fault %d of %d", g_faults, kMaxTries);
        }
    }

    const char* GoSafeHouse() {   // test: Game_JumpToSafeHouse, from free roam
        __try { ((void(__cdecl*)())0x6052B0)(); return "jumping to the safe house"; } __except (EXCEPTION_EXECUTE_HANDLER) { return "exception"; }
    }

    void Dump(void* o, int depth) {
        if (!o || depth > 6 || !Sane(o)) return;
        float x = 0, y = 0, sx = 0, sy = 0;
        ((void(__cdecl*)(void*, float*, float*))0x514FD0)(o, &x, &y);             // FEngGetTopLeft
        ((void(__cdecl*)(void*, float*, float*))0x515520)(o, &sx, &sy);           // FEngGetSize
        uint32_t* d = (uint32_t*)Data(o);
        LOG("crib %*s%p type %d hash %08X flags %08X at %.1f,%.1f size %.1f x %.1f data %08X %08X %08X %08X vt %08X",
            depth * 2, "", o, Type(o), Hash(o), *(uint32_t*)(B(o) + 0x1C), x, y, sx, sy,
            d ? d[0] : 0, d ? d[1] : 0, d ? d[2] : 0, d ? d[3] : 0, *(uint32_t*)o);
        if (Type(o) != 5) return;
        void* c = FirstChild(o);
        for (int i = 0, n = ChildCount(o); i < n && c && i < 64; ++i, c = Next(c)) Dump(c, depth + 1);
    }
    const char* DumpGuarded(const char* pkgName) {
        __try {
            void* fe = nullptr;
            if (!Mem::Read(0x91CADC, fe) || !fe) return "no FE";
            void* pkg = FECopy::FindPackage(fe, pkgName);
            if (!pkg) return "no such package";
            for (const char* n : { "CAREER_DATA", "BOUNTY_DATA", "CASH_DATA", "PLAYER_MASTER" })
                LOG("crib name %s = %08X -> %p", n, HashUpper(n), FECopy::FindByHash(pkg, HashUpper(n)));
            void* data = FECopy::FindByHash(pkg, HashUpper("CAREER_DATA"));
            void* par = nullptr; void* gpar = nullptr;
            if (data) FECopy::FindParent(FECopy::TopLevel(pkg), nullptr, data, &par, 0);
            if (par) FECopy::FindParent(FECopy::TopLevel(pkg), nullptr, par, &gpar, 0);
            LOG("crib data %p parent %p grandparent %p", data, par, gpar);
            Dump(gpar ? gpar : par, 0);
            return "dumped to the log";
        } __except (EXCEPTION_EXECUTE_HANDLER) { return "exception"; }
    }
}
}

namespace Game {
    void CribTick(bool connected) {
        Net::OnCribStats = &Crib::OnPeerStats;
        if (!connected) for (auto& q : Crib::g_peers) q.at = 0;
        DWORD now = GetTickCount();
        static DWORD lastDraw = 0;
        if (now - lastDraw >= 100) { lastDraw = now; if (GameFlowState() == 3) Crib::UpdateCardsGuarded(); else Crib::ForgetCards(); }
        if (!connected) return;
        if (now - Crib::g_lastSend < Crib::kSendMs) return;
        Crib::g_lastSend = now;
        Crib::Stats s;
        // all zero = the career is not loaded yet (a new one already has its starting cash)
        if (Crib::ReadOwn(s) && (s.pct || s.bounty || s.cash)) Net::SendCribStats(s.pct, s.bounty, s.cash);
    }
    // test: "crib stats" (ours and the others') | "crib go" | "crib fake <n>" | "crib cash <n>" | "crib dump <package.fng>"
    std::string DebugCrib(const char* args) {
        std::string a = args ? args : "";
        if (a == "stats") {
            Crib::Stats s;
            if (!Crib::ReadOwn(s)) return "crib: no career profile";
            char b[160]; sprintf_s(b, "crib: career %d%%, bounty %d, cash %d", s.pct, s.bounty, s.cash);
            std::string r = b;
            for (int k = 0; k < MAX_PLAYERS; ++k) {
                if (!Crib::Fresh(k)) continue;
                const Crib::Stats& o = Crib::g_peers[k].s;
                sprintf_s(b, " | %s: career %d%%, bounty %d, cash %d", Net::SlotName(k), o.pct, o.bounty, o.cash);
                r += b;
            }
            return r;
        }
        if (a.rfind("fake ", 0) == 0) { Crib::g_fake = atoi(a.c_str() + 5); return "crib: " + std::to_string(Crib::g_fake) + " made-up players"; }
#ifdef MWT_DEVTOOLS
        if (a.rfind("cash ", 0) == 0) return Crib::SetOwnCash(atoi(a.c_str() + 5)) ? "crib: cash set" : "crib: no career profile";
#endif
        if (a == "go") return std::string("crib: ") + Crib::GoSafeHouse();
        if (a.rfind("dump ", 0) == 0) return std::string("crib: ") + Crib::DumpGuarded(a.c_str() + 5);
        return "crib: stats | go | fake <n> | cash <n> | dump <package.fng>";
    }
}
