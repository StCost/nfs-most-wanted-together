// ---- the race standings list: more rows than the game's 4, for every racer that fits ----
// (speed.exe 1.3; the race HUDs' LeaderBoardGroup, 640x480 units, origin at the screen centre, +y down.)
// The list is the HUD widget LeaderBoard (vtable 0x8A237C; its ILeaderBoard at +0x30, vtable 0x8A234C). The
// constructor (0x59F0F0) finds, for row 1..4, in package +0x10 (FEngFindObject 0x524850):
//   +0x234 LBData_n (name, or the gap / BUSTED / KO, switching every 90 frames: +0x228 count, +0x22C which)
//   +0x244 LeaderText_n (place, "%$d")   +0x254 OL_ICON_(n+1)   +0x264 LBBacking_n (script 0x249DB7B7 on our row)
// +0x230 the group LeaderBoardGroup (0x5ED609A1, flat: the 16 objects), +0x38 the racer count, +0x40 our row.
// Update (vtable slot 1, 0x58C160) draws rows 0..3 only; its rows' data are fixed arrays of 4.
//
// Here: the group is copied (FEGroup::Clone, made a silent twin as peerbar.inl does - fecopy.h), each copy
// 4 rows lower (rows are 18 apart), and its rows are filled every frame after the game's Update: the name
// (or BUSTED / KO), the place, our row lit. The game's rows show places 1..4, the copies the next ones
// (Standings::RowPlace picks a window around ours when there are still more racers than rows).
// Under the list sit the info panels (lap / time, 3 groups of the same parent); they move down together for a
// second extra row, never into the tach (Standings::ExtraRowsFit, with the places measured on the HUD dump).
#include "fecopy.h"

namespace {
namespace LbRows {
    constexpr uint32_t kGroup = 0x5ED609A1;
    constexpr uint32_t kData1 = 0x2AF89FD7, kPlace1 = 0x4183E0A1, kIcon1 = 0x51F5B673, kBack1 = 0x4FDDD64C;
    constexpr uint32_t sInit = 0x1744B3, sHide = 0x16A259, sLit = 0x249DB7B7, sRollOut = 0x33113AC, sRollIn = 0x5079C8F8;   // the data text's scripts at the name <-> value switch (Update 0x58C1E6 / 0x58C23C): the roll out (squashed to a line) and in ("Appear", up from 10 below), 160 ms each
    constexpr uint32_t kPanels[3] = { 0xEA903012, 0x3F8644CA, 0xD60FC075 };
    // the HUD dump (HUD_SingleRace.fng): the group at (23,-173) in its parent, the panels at y -82 / -47 / -11.8;
    // absolute: the 4th row's bottom -80.2, the panels' -44.9..-12.9, -9.9..22.1, 25.3..57.3, the tach from 71
    constexpr float kGroupY = -173.f, kPanelY[3] = { -82.f, -47.f, -11.8f };
    constexpr float kListBottom = -80.2f, kFloor = 71.f, kRowH = 18.f, kMargin = 2.f;
    constexpr Standings::Panel kPanelAt[3] = { { -44.9f, -12.9f, true }, { -9.9f, 22.1f, true }, { 25.3f, 57.3f, true } };
    constexpr int kCopies = (Standings::kMaxRows - Standings::kRows) / Standings::kRows;
    constexpr int kExtra = kCopies * Standings::kRows;
    constexpr DWORD kRetryMs = 10000;

    using FECopy::B; using FECopy::Type; using FECopy::Hash; using FECopy::Data; using FECopy::Sane;

    struct Row { void* data = nullptr; void* place = nullptr; void* icon = nullptr; void* back = nullptr; bool shown = true; };
    struct State {
        void* widget = nullptr; void* pkg = nullptr; void* grp = nullptr; void* parent = nullptr;
        void* copy[kCopies] = {}; int nc = 0;
        Row row[kExtra];
        void* panel[3] = {}; float panelDown = 0.f;          // applied now
        bool layoutOk = false, ready = false, growDead = false;   // growDead: a copy failed, no more for this list
        DWORD failAt = 0; void* failGrp = nullptr; int fails = 0;
        int shown = 0;                                      // extra rows shown last frame
        void* pending = nullptr;                            // a copy being added (hidden if that throws)
        void* seenGrp = nullptr;                            // the list's group this frame (the failure's group)
        bool validNow = false;                              // our copies checked valid this frame (else a fault only forgets them)
        char pkgName[64] = "";                              // the list's package (Tick: still loaded?)
        DWORD updFrame = 0, updAt = 0;                      // the game's last Update of the list (Tick's frame count)
        uint8_t lastGap = 0xFF;                             // the list's mode last frame (the switch is logged in dev builds)
    } g;
    DWORD g_frame = 0;                                      // Tick's frames
    int& g_racers = g_lbRacers; int& g_localPlace = g_lbLocalPlace; int& g_rows = g_lbRows;   // game.cpp (hk_LbRowPlace)
    int g_force = 0;                                        // test: 'lbrows <n>' - racers shown as if n

    void* Find(void* pkg, uint32_t hash) {
        void* o = FECopy::FindByHash(pkg, hash);
        return (o && Sane(o) && Sane(Data(o), 0x44)) ? o : nullptr;
    }
    bool ScriptIs(void* o, uint32_t hash) { return ((bool(__cdecl*)(void*, uint32_t))0x514DA0)(o, hash); }          // FEngIsScriptSet
    void Want(void* o, uint32_t hash) { if (o && !ScriptIs(o, hash)) ((void(__cdecl*)(void*, uint32_t, bool))0x514D10)(o, hash, true); }
    float PosY(void* o) { return *(float*)(Data(o) + 0x20); }     // data +0x1C: the position (x, y, z)
    bool Near(float a, float b) { return a - b < 0.6f && b - a < 0.6f; }
    bool Hidden(void* o) {
        return (*(uint32_t*)(B(o) + 0x1C) & 1) || ScriptIs(o, sHide) || ScriptIs(o, sRollOut);
    }
    void SetShown(Row& r, bool on) {
        if (r.shown == on) return;
        void* objs[3] = { r.data, r.place, r.back };
        for (void* o : objs) if (o) FECopy::SetVisible(o, on);
        r.shown = on;
    }

    void MovePanels(float want) {
        if (want == g.panelDown) return;
        for (void* p : g.panel) if (p) FECopy::MoveBy(p, 0.f, want - g.panelDown);
        g.panelDown = want;
    }
    void Forget() { State keep = g; g = State{}; g.failAt = keep.failAt; g.failGrp = keep.failGrp; g.fails = keep.fails; }

    // the copies are still ours (the package is loaded again with every race, often at the same addresses)
    bool StillValid(void* w, void* grp) {
        if (!g.ready || w != g.widget || grp != g.grp) return false;
        for (int i = 0; i < g.nc; ++i)
            if (!FECopy::IsChild(g.pkg, g.parent, g.copy[i]) || Hash(g.copy[i]) != 0) return false;
        for (void* p : g.panel) if (p && !FECopy::IsChild(g.pkg, g.parent, p)) return false;
        return true;
    }
    const char* Setup(void* w, void* grp) {
        Forget();
        g.widget = w; g.grp = grp;
        const char* name = nullptr; void* fe = nullptr;
        if (!Mem::Read((uintptr_t)w + 0x10, name) || !name || !Mem::IsReadable(name, 4)) return "no package name";
        if (!Mem::Read(0x91CADC, fe) || !fe) return "no FE";
        strncpy_s(g.pkgName, name, _TRUNCATE);
        g.pkg = FECopy::FindPackage(fe, name);
        if (!g.pkg || !Sane(g.pkg, 0x54)) return "the package is not loaded";
        if (Find(g.pkg, kGroup) != grp || Type(grp) != 5) return "the list's group is not LeaderBoardGroup";
        if (!FECopy::FindParent(FECopy::TopLevel(g.pkg), nullptr, grp, &g.parent, 0) || !g.parent) return "the list's group has no parent group";
        // the panels: in the same parent and where the dump has them, else the rows stop above the first
        bool ok = Near(PosY(grp), kGroupY);
        char why[160] = ""; size_t wl = 0;
        for (int i = 0; i < 3; ++i) {
            void* p = Find(g.pkg, kPanels[i]);
            if (p && Type(p) == 5 && FECopy::IsChild(g.pkg, g.parent, p) && Near(PosY(p), kPanelY[i])) g.panel[i] = p;
            else {
                ok = false;
                wl += sprintf_s(why + wl, sizeof(why) - wl, " panel %d %s%s y %.1f;", i + 1, !p ? "missing" : Type(p) != 5 ? "not a group" : "",
                                p && !FECopy::IsChild(g.pkg, g.parent, p) ? " not beside the list" : "", p ? PosY(p) : 0.f);
            }
        }
        if (why[0]) LOG("Race: standings - layout:%s", why);
        g.layoutOk = ok;
        LOG("Race: standings - list %s, layout %s (group y %.1f)", name, ok ? "as expected" : "NOT as expected - no extra rows", PosY(grp));
        g.ready = true;
        return nullptr;
    }
    // one more copy of the group: 4 more rows
    const char* AddCopy() {
        if (g.nc >= kCopies) return "no room";
        void* c = FECopy::CloneGroup(g.grp);
        if (!c) return "the group is not a plain FEGroup (or out of memory)";
        int count = 0;
        if (!FECopy::SameShape(g.grp, c, 0, &count)) return "the copy does not match the original";
        FECopy::Finish(g.grp, c);
        for (int i = 0; i < Standings::kRows; ++i)              // (checked before it is added: a bad copy is never shown)
            if (!FECopy::FindTwin(g.grp, c, kData1 + i) || !FECopy::FindTwin(g.grp, c, kPlace1 + i) || !FECopy::FindTwin(g.grp, c, kBack1 + i))
                return "a row is not in the group";
        g.pending = c;
        FECopy::AddTo(g.pkg, g.parent, c);
        FECopy::MoveBy(c, 0.f, kRowH * Standings::kRows * (g.nc + 1));
        for (int i = 0; i < Standings::kRows; ++i) {
            Row& r = g.row[g.nc * Standings::kRows + i];
            r = Row{};
            r.data = FECopy::FindTwin(g.grp, c, kData1 + i);
            r.place = FECopy::FindTwin(g.grp, c, kPlace1 + i);
            r.icon = FECopy::FindTwin(g.grp, c, kIcon1 + i);
            r.back = FECopy::FindTwin(g.grp, c, kBack1 + i);
            Want(r.data, sInit); Want(r.place, sInit); Want(r.back, sInit);
            if (r.icon) FECopy::SetVisible(r.icon, false);  // (what it marks isn't known: never shown)
            SetShown(r, false);
        }
        g.copy[g.nc++] = c; g.pending = nullptr;
        LOG("Race: standings - rows %d..%d copied (%p, %d objects)", g.nc * 4 + 1, g.nc * 4 + 4, c, count);
        return nullptr;
    }

    void* RacerAt(void* rs, int place) {
        int n = ((int(__thiscall*)(void*))0x5DBEF0)(rs);                 // GRaceStatus::GetRacerCount
        for (int i = 0; i < n && i < 32; ++i) {
            void* ri = ((void*(__thiscall*)(void*, int))0x5DBED0)(rs, i); // GetRacerInfo(int)
            int p = 0;
            if (ri && Mem::Read((uintptr_t)ri + 0x10, p) && p == place) return ri;
        }
        return nullptr;
    }
    // The game's second mode (+0x22C, every 90 frames: Update 0x58C2AB..0x58C446) for one row: BUSTED / KO, "-----"
    // on our racer's row, else how far the racer is ahead (+) or behind (-) ours, in metres (feet without the
    // metric setting). A speed trap race (type 5, 0x58C32F): the racer's point total, the sum of its trap
    // speeds (GRacerInfo +0x120, what LocalPlayer::UpdateHud 0x6F1FBC hands the game's rows), "%$0.0f %s" in
    // km/h or mph. False: the row keeps its name. *shown (test log): the number printed.
    bool GapText(void* obj, void* rs, void* ri, void* ourRi, float* shown = nullptr) {
        if (!obj || !rs || !ri) return false;
        auto FEPrintf = (int(__cdecl*)(void*, const char*, ...))0x515D70;
        auto Str = (const char*(__cdecl*)(uint32_t))0x56BC60;            // GetTranslatedString
        uint8_t ko = 0, busted = 0;
        Mem::Read((uintptr_t)ri + 0x1C, ko); Mem::Read((uintptr_t)ri + 0x1F, busted);
        if (busted || ko) {
            const char* s = Str(busted ? 0x532B5186 : 0x5D82DBA2);
            if (!s) return false;
            FECopy::PrintfString(obj, s); return true;
        }
        void* parms = nullptr; void* opts = nullptr; void* o2 = nullptr; uint8_t metric = 0;
        if (!Mem::Read((uintptr_t)rs + 0x1968, parms) || !parms) return false;
        if (!Mem::Read(0x91CF90, opts) || !opts || !Mem::Read((uintptr_t)opts + 0x10, o2) || !o2 || !Mem::Read((uintptr_t)o2 + 0x3B, metric)) return false;
        if (((int(__thiscall*)(void*))0x5FAA20)(parms) == Standings::kTypeSpeedTrap) {
            float pts = 0.f;
            if (!Mem::Read((uintptr_t)ri + 0x120, pts)) return false;
            float v = Standings::TrapSpeedShown(pts, metric != 0);
            const char* unit = Str(metric ? 0x8569A25F : 0x8569AB44);
            FEPrintf(obj, (const char*)0x89D890, (double)v, unit ? unit : "");        // "%$0.0f %s"
            if (shown) *shown = v;
            return true;
        }
        if (ri == ourRi) { FEPrintf(obj, (const char*)0x8A15B4); return true; }        // "-----"
        float pct = 0.f, our = 0.f, len = 0.f;
        if (!ourRi) return false;
        if (!Mem::Read((uintptr_t)ri + 0x18, pct) || !Mem::Read((uintptr_t)ourRi + 0x18, our) || !Mem::Read((uintptr_t)rs + 0x4484, len)) return false;
        float m = Standings::GapMetres(pct, our, len);
        if (!metric) m *= 3.2808f;
        const char* unit = Str(metric ? 0xE2078322 : 0x2E8496B1);
        FEPrintf(obj, (const char*)(m >= 0.f ? 0x8A15A8 : 0x8A159C), (double)(m >= 0.f ? m : -m), unit ? unit : "");   // "+%$0.0f %s" / "-%$0.0f %s"
        if (shown) *shown = m;
        return true;
    }
    // test aid (dev builds): what a row past the 4th shows, once per switch of the list (name <-> value)
    void SaySwitch(int row, int place, void* ri, bool value, float shown) {
        const char* nm = nullptr;
        if (!ri || !Mem::Read((uintptr_t)ri + 8, nm) || !nm || !Mem::IsReadable(nm, 1)) nm = "?";
        if (value) LOG("Race: standings - row %d (place %d, %.20s) shows its value: %.1f", row, place, nm, shown);
        else LOG("Race: standings - row %d (place %d, %.20s) shows its name", row, place, nm);
    }
    void Fill(Row& r, void* rs, int place, bool ours, bool gap, void* ourRi, int say = 0) {
        char name[48] = "";
        void* ri = place <= g_racers ? RacerAt(rs, place) : nullptr;
        float shown = 0.f;
        bool value = gap && ri && GapText(r.data, rs, ri, ourRi, &shown);
        if (DEV_ON(say > 0)) SaySwitch(say, place, ri, value, shown);
        if (value) {
            ((int(__cdecl*)(void*, const char*, ...))0x515D70)(r.place, (const char*)0x89C2D0, place);
            Want(r.back, ours ? sLit : sInit);
            return;
        }
        if (ri) {
            uint8_t ko = 0, busted = 0; const char* nm = nullptr;
            Mem::Read((uintptr_t)ri + 0x1C, ko); Mem::Read((uintptr_t)ri + 0x1F, busted);
            const char* s = nullptr;
            if (busted || ko) s = ((const char*(__cdecl*)(uint32_t))0x56BC60)(busted ? 0x532B5186 : 0x5D82DBA2);   // GetTranslatedString
            else if (Mem::Read((uintptr_t)ri + 8, nm) && nm && Mem::IsReadable(nm, 1)) s = nm;
            if (s) strncpy_s(name, s, _TRUNCATE);
        }
        else if (g_force) sprintf_s(name, "RACER %d", place);
        FECopy::PrintfString(r.data, name);
        ((int(__cdecl*)(void*, const char*, ...))0x515D70)(r.place, (const char*)0x89C2D0, place);   // FEPrintf "%$d"
        Want(r.back, ours ? sLit : sInit);
    }

    // after the game's own Update: the rows past the 4th
    void Apply(void* w) {
        void* grp = nullptr; int count = 0;
        Mem::Read((uintptr_t)w + 0x230, grp); Mem::Read((uintptr_t)w + 0x38, count);
        g.seenGrp = grp;
        void* rs = nullptr; Mem::Read(0x91E000, rs);
        int racers = g_force > g_racers ? g_force : g_racers;
        int want = racers - Standings::kRows;
        if (want > kExtra) want = kExtra;
        // shown: the group's own hidden bit only. Its scripts can't tell: slot 2 saw the list on screen while
        // the group still read as Hide / FadeOut, so no rows were ever added.
        // Its hidden bit is set too while the rows show (slot 2, fix3), so the game's first row (+0x234) decides.
        int why = 0; void* row1 = nullptr;
        Mem::Read((uintptr_t)w + 0x234, row1);
        if (grp) why = (*(uint32_t*)(B(grp) + 0x1C) & 1) | (ScriptIs(grp, sHide) ? 2 : 0) | (ScriptIs(grp, sRollOut) ? 4 : 0);
        bool rowUp = row1 && Sane(row1) && !(*(uint32_t*)(B(row1) + 0x1C) & 1);
        if (!rowUp) why |= 8;
        bool listUp = grp && count > 1 && rowUp;
        static int lastSaid = -1;   // test aid: why no rows, once per change (racers, list count, shown)
        int said = racers * 100000 + count * 1000 + why * 10 + (listUp ? 1 : 0) + (rs ? 2 : 0);
        if (DEV_ON(said != lastSaid)) {   // (dev builds only)
            lastSaid = said;
            LOG("Race: standings - update: %d racers (forced %d), list count %d, group %p %s (bit %d hide %d fade %d, row 1 hidden %d)", racers, g_force,
                count, grp, listUp ? "shown" : "hidden", why & 1, (why >> 1) & 1, (why >> 2) & 1, (why >> 3) & 1);
        }
        if (!grp || !rs || want <= 0 || !listUp) {
            if (g.ready && StillValid(w, grp)) { for (Row& r : g.row) if (r.back) SetShown(r, false); MovePanels(0.f); }
            g.shown = 0; g_rows = Standings::kRows;
            return;
        }
        if (!StillValid(w, grp)) {
            g_rows = Standings::kRows;                      // a new list: the game's rows plain until ours show
            if (grp != g.failGrp || GetTickCount() - g.failAt > 60000) g.fails = 0;   // (a later race: tried again)
            if (grp == g.failGrp && (g.fails >= 3 || GetTickCount() - g.failAt < kRetryMs)) { g_rows = Standings::kRows; return; }
            if (const char* err = Setup(w, grp)) {
                LOG("Race: standings - no extra rows: %s", err);
                g.failGrp = grp; g.failAt = GetTickCount(); ++g.fails; g.ready = false; g_rows = Standings::kRows;
                return;
            }
            g.fails = 0; g.failGrp = nullptr;
        }
        g.validNow = true;
        if (!g.layoutOk) { g_rows = Standings::kRows; return; }
        static int lastFit = -1;
        Standings::Panel panels[3];
        for (int i = 0; i < 3; ++i) { panels[i] = kPanelAt[i]; panels[i].visible = !Hidden(g.panel[i]); }
        float shift = 0.f;
        int fit = Standings::ExtraRowsFit(kListBottom, panels, 3, kFloor, kRowH, kMargin, want, &shift);
        if (fit != lastFit) {
            lastFit = fit;
            LOG("Race: standings - %d more wanted, %d fit (panels shown %d %d %d)", want, fit, panels[0].visible, panels[1].visible, panels[2].visible);
        }
        while (!g.growDead && g.nc * Standings::kRows < fit) {
            if (const char* err = AddCopy()) {
                LOG("Race: standings - rows past %d not copied: %s", g.nc * 4 + 4, err);
                g.growDead = true;
            }
        }
        if (fit > g.nc * Standings::kRows) fit = g.nc * Standings::kRows;
        if (fit < want) fit = Standings::ExtraRowsFit(kListBottom, panels, 3, kFloor, kRowH, kMargin, fit, &shift);
        MovePanels(shift);
        int rows = Standings::kRows + fit;
        uint8_t gap = 0; Mem::Read((uintptr_t)w + 0x22C, gap);      // the game's rows show the gaps now (every 90 frames)
        void* ourRi = g_localPlace > 0 ? RacerAt(rs, g_localPlace) : nullptr;
        int untilSwitch = 1; Mem::Read((uintptr_t)w + 0x228, untilSwitch);   // the game's count to the next switch: 0 = fading out
        bool flipped = g.lastGap != 0xFF && gap != g.lastGap;
        for (int i = 0; i < g.nc * Standings::kRows; ++i) {
            Row& r = g.row[i];
            bool on = i < fit;
            SetShown(r, on);
            if (!on) continue;
            int place = Standings::RowPlace(Standings::kRows + i, racers, g_localPlace, rows);
            Fill(r, rs, place, place == g_localPlace, gap != 0, ourRi, gap != g.lastGap ? Standings::kRows + i + 1 : 0);
            // the game's rows roll their text out, switch, and roll the new one in; ours did switch in place
            if (flipped) { if (r.data) ((void(__cdecl*)(void*, uint32_t, bool))0x514D10)(r.data, sRollIn, true); }
            else if (untilSwitch <= 0) Want(r.data, sRollOut);
            else if (r.data && ScriptIs(r.data, sRollOut)) Want(r.data, sRollIn);   // (a row not there at the switch itself)
        }
        g.lastGap = gap;
        if (fit != g.shown) LOG("Race: standings - %d racers, %d rows (panels down %.1f)", racers, rows, shift);
        g.shown = fit; g_rows = rows;
    }
    void ApplyGuarded(void* w) {
        g.validNow = false;
        __try { Apply(w); }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            void* grp = g.grp ? g.grp : g.seenGrp;
            if (g.validNow) {   // (only objects checked this frame: after a HUD reload they may be freed memory)
                __try { MovePanels(0.f); } __except (EXCEPTION_EXECUTE_HANDLER) {}
                for (int i = 0; i < g.nc; ++i) { __try { FECopy::SetVisible(g.copy[i], false); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
                if (g.pending) { __try { FECopy::SetVisible(g.pending, false); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
            }
            Forget();
            g.failGrp = grp; g.failAt = GetTickCount(); ++g.fails;
            g_rows = Standings::kRows;
            LOG("Race: standings - exception, no extra rows for this list");
        }
    }

    uintptr_t g_updateOrig = 0;
    // our racer in one of our rows: the game's rows light none (it keeps the last row it lit otherwise).
    // True: +0x40 holds -1 for this update only (`was`: the game's own value, put back right after).
    bool BeforeUpdate(void* w, int& was) {
        if (g_rows <= Standings::kRows || g_localPlace <= 0) return false;
        for (int row = 0; row < Standings::kRows; ++row)
            if (Standings::RowPlace(row, g_racers, g_localPlace, g_rows) == g_localPlace) return false;
        // -1 = no row is ours. In gap mode (+0x22C set) 0x58C160 then measures the gaps from row -1's percent
        // (+0x58 - 0x78: the 0x78 bytes before the rows, inside the widget) - wrong numbers, written over right
        // after the call (GameRowsGap) before anything draws them. The -1 stands only during that call: the
        // game's own value is back before anything else reads it.
        if (!Mem::Read((uintptr_t)w + 0x40, was)) return false;
        Mem::Write((uintptr_t)w + 0x40, -1);
        return true;
    }
    // gap mode with our racer in one of our rows: the game's 4 rows get the gaps to our racer (its own numbers
    // were measured from no row)
    void GameRowsGap(void* w) {
        uint8_t gap = 0; int count = 0; void* rs = nullptr;
        if (!Mem::Read((uintptr_t)w + 0x22C, gap) || !gap || !Mem::Read((uintptr_t)w + 0x38, count) || !Mem::Read(0x91E000, rs) || !rs) return;
        void* ourRi = RacerAt(rs, g_localPlace);
        for (int row = 0; row < Standings::kRows && row < count; ++row) {
            void* obj = nullptr;
            if (!Mem::Read((uintptr_t)w + 0x234 + 4 * row, obj) || !obj || !Sane(obj)) continue;
            int place = Standings::RowPlace(row, g_racers, g_localPlace, g_rows);
            GapText(obj, rs, RacerAt(rs, place), ourRi);
        }
    }
    void __fastcall hk_Update(void* w, void*, void* player) {
        int was = 0; bool held = false;
        __try { held = BeforeUpdate(w, was); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        ((void(__thiscall*)(void*, void*))g_updateOrig)(w, player);
        if (held) {
            Mem::Write((uintptr_t)w + 0x40, was);
            __try { GameRowsGap(w); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        ApplyGuarded(w);
        g.updFrame = g_frame; g.updAt = GetTickCount();   // (after: a new list's Setup clears the state)
    }

    // every frame: the game stops updating the list when the HUD goes (post-race photo, results, ...) and hides
    // its own 4 rows; ours are not in its row arrays, so they'd stay on screen. No Update for 3 frames and
    // 100 ms: ours hidden too (the next Update shows them again).
    void TickImpl() {
        ++g_frame;
        if (g.shown <= 0 || !g.ready || g_frame - g.updFrame < 3 || GetTickCount() - g.updAt < 100) return;
        void* fe = nullptr;
        bool loaded = g.pkgName[0] && Mem::Read(0x91CADC, fe) && fe && FECopy::FindPackage(fe, g.pkgName) == g.pkg;
        bool ours = loaded;
        for (int i = 0; ours && i < g.nc; ++i) ours = FECopy::IsChild(g.pkg, g.parent, g.copy[i]) && Hash(g.copy[i]) == 0;
        if (ours) {
            for (Row& r : g.row) if (r.back) SetShown(r, false);
            MovePanels(0.f);
        }
        LOG("Race: standings - list not updated (%s): extra rows %s", loaded ? "HUD gone" : "package unloaded", ours ? "hidden" : "forgotten");
        if (!ours) Forget();
        g.shown = 0; g_rows = Standings::kRows;
    }
    void Tick() {
        __try { TickImpl(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { Forget(); g_rows = Standings::kRows; LOG("Race: standings - exception in the frame check, extra rows forgotten"); }
    }
}
}

static void InstallLeaderBoardRows() {
    uintptr_t cur = 0;
    if (!Mem::Read(0x8A2380, cur) || cur != 0x58C160) {
        LOG("Race: standings list Update slot holds %08X - no extra rows", (unsigned)cur);
        return;
    }
    LbRows::g_updateOrig = cur;
    bool ok = Mem::PatchPointer((void*)0x8A2380, (void*)&LbRows::hk_Update) != nullptr;
    LOG("Race: standings list - more than 4 rows %s", ok ? "hooked" : "NOT hooked (patch failed)");
}

namespace Game {
    void LbRowsTick() { LbRows::Tick(); }
    // test: 'lbrows <n>' - the list as if n racers (the extra ones 'RACER n') | 'lbrows off'
    std::string DebugLbRows(const char* args) {
        int n = 0;
        if (args && sscanf_s(args, "%d", &n) == 1 && n >= 0) {
            LbRows::g_force = n > Standings::kMaxRows ? Standings::kMaxRows : n;
            char b[64]; sprintf_s(b, "lbrows: as if %d racers", LbRows::g_force); return b;
        }
        LbRows::g_force = 0;
        return "lbrows: off (lbrows <n> shows the list as if n racers)";
    }
}
