// ---- the other players' pursuit bars: copies of the game's own BUSTED / EVADE strip, stacked under ours (above our COOLDOWN bar) ----
// (speed.exe 1.3; HUD_SingleRace.fng, 640x480 units, origin at the screen centre, +y down.)
// The meter is drawn by PursuitBoard (Update 0x57AEE0; BustedMeter 0x568EB0 is an empty stub) with FEng
// objects of the HUD package, all under one parent group (0xAB9C1D4D):
//   0x7B422BA3  the chase meter: label panel y 161..193 (BUSTED / EVADE), the strip at y 196 (5 high)
//       0xE0E0169B BUSTED far (54 wide, grows left)    0x8EEEBD33 BUSTED near (48, grows left)
//       0x47A4E2A9 the middle mark (script only)       0x8E3653A6 EVADE near (48, grows right)
//       0x30F39A6F EVADE far (54, grows right)         0x988B8325 the track (216)
//       0x8C20A763 / 0x6A144066 the backup timer panel and text (below the strip)
//       0xBAE10529 the label panel, 0x6BF5C681 / 0x0B3DF9DF the words BUSTED / EVADE (above the strip)
// Only the chase meter is copied. A player in their cooldown keeps their strip: the same copy, filled from the
// middle out in the game's cooldown blue (SharedPursuit::CooldownFill) - each player has their own pursuit.
// The fill is the WIDTH of a segment (FEngSetSize 0x5155E0), then the fixed edge is put back
// (FEngSetBottomRight 0x524E20 / FEngSetTopLeft 0x524CC0) - the game's own steps at 0x57B2B0..0x57B612.
//
// The copy: FEGroup::Clone (vtable slot 1, 0x5C49C0; the game does the same for the credits lines at
// 0x533207) copies a group with everything in it. What the copy constructor (0x5C31A0) leaves out:
//   - the object's data (+0x2C, size +0x30) is zeroed: copied here;
//   - +0x58 (the cached render object) is not initialised: zeroed here (a crash at draw / unload otherwise).
// And so the copy never talks to the real HUD: its name hashes are cleared (FEngFindObject finds the
// originals), its message responses get an id nobody sends, and its scripts lose their events
// (FEEventList::SetCount 0x5B5350) - the originals' scripts tell the cop row to show and play sounds.
// The copies are added to the same parent (FEGroup::AddObject 0x5B5420), so the package updates, draws and
// frees them with the rest. Render contexts are handed out per frame (FEngine::RenderGroup 0x5BB9C0).
// One copy per chased player (up to 7), made when first needed.
//
// Position: every group script carries its own position (track "7" = data +0x1C), so a plain write to the
// data is undone by the scripts. FEObject::SetPosition (0x5B8190, thiscall(const float[3], bool relative))
// shifts the data AND that track in every script of the object - used to put the copies under our strip.
// Shown / hidden with the groups' own fade scripts 0x5079C8F8 / 0x33113AC, as PursuitBoard does.
#include "fecopy.h"

namespace {
namespace PB {
    constexpr uint32_t kChase = 0x7B422BA3, kCool = 0x84A226EC;
    constexpr uint32_t kBustFar = 0xE0E0169B, kBustNear = 0x8EEEBD33, kMid = 0x47A4E2A9, kEvadeNear = 0x8E3653A6,
                       kEvadeFar = 0x30F39A6F, kTrack = 0x988B8325, kBackupPanel = 0x8C20A763, kBackupText = 0x6A144066;
    // script names (FEHashUpper): INIT, SHOW, HIDE, PULSE, ALERT; the two fades are not in the exe by name
    constexpr uint32_t sInit = 0x1744B3, sShow = 0x1CA7C0, sHide = 0x16A259, sPulse = 0x3826A28, sAlert = 0x26DED57,
                       sFadeIn = 0x5079C8F8, sFadeOut = 0x33113AC, sFlipIn = 0x13F51124;
    // Stacked under ours: only the moving strip (and its ticks), the label panel stays ours alone. With no chase
    // meter of our own up, the first copy shows whole, in our meter's place, and the others under it.
    // Every count, the same even gaps; our backup timer moves down with them (pursuitutil.h). Our COOLDOWN meter: above it
    constexpr float kFull = SharedPursuit::kBarFull, kThinH = SharedPursuit::kBarThinH, kGap = SharedPursuit::kBarGap;
    using SharedPursuit::StripDown; using SharedPursuit::StripUp; using SharedPursuit::OwnGap; using SharedPursuit::BackupDown;
    constexpr int kBars = MAX_PLAYERS - 1;  // every other player
    // [UI] NameTags: the strip's top (our meter's place) and the tags' room beside it (the track: x -108..108)
    // (measured on a 1080p shot: the track runs x -106.7..110.7, so the two sides differ)
    constexpr float kStripY = 193.7f, kTagXL = 108.f, kTagXR = 112.f, kTagH = 6.f;
    // a copy that failed (the HUD mid-load, a race HUD, an exception) is tried again this much later - never given
    // up for good: the same addresses come back with every race (a pursuit from a race kept no strip after it)
    constexpr DWORD kRetryMs = 10000;
    constexpr int kMaxTries = 3;            // then not for this package any more (a failure that repeats isn't transient)
    // the shown value follows the player's at this rate (1/s; the packets come ~every 50 ms, in steps)
    constexpr float kFollowRate = 12.f;
    constexpr uint32_t kLabelPanel = 0xBAE10529, kLabelBusted = 0x6BF5C681, kLabelEvade = 0x0B3DF9DF;
    const char* const kPkgName = "HUD_SingleRace.fng";
    // A player's strip: their car colour in place of green / red, and under our own meter thinner and dimmer
    // than it (the user: a name label didn't fit the game's style)
    constexpr float kThin = 0.5f, kDim = 0.6f;
    // our COOLDOWN meter has its label panel UNDER the strip (y ~201..216; the chase meter's is above it): in our
    // cooldown the copies stack up from our strip instead (13 Dec, the user: above it, not under the panel)
    constexpr int kStripMax = 32;

    struct Bar {                                                // one copy of the meter
        void* c = nullptr;                                      // the copy
        void* seg[5] = {};                                      // in it: BUSTED far, near, the middle, EVADE near, far
        void* hide[2] = {}; int hideN = 0;                      // parts that never show (the backup timer)
        void* lbl[3] = {}; int lblN = 0;                        // the label panel and its two words
        float down = 0;                                         // applied now: its offset (down)
        float shownV = 0; DWORD shownAt = 0;                    // the value on the strip now (follows the player's)
        int kind = 0;                                           // shown now: 1 their chase, 2 their cooldown
        void* strip[kStripMax] = {}; int stripN = 0;            // every image of the strip (track, segments, ticks)
        float stripH[kStripMax] = {}; int stripA[kStripMax] = {};   // their own height and alpha
        int stripRgb[kStripMax][3] = {};   // their own colour (red, green, blue at +0..+8): back after a tint
        bool tinted = false;               // a colour of ours is on the segments now
        float thin = 0;                                         // applied now: the height scale when thinner and dimmer (0: full)
    };
    struct State {
        void* pkg = nullptr;
        void* chase = nullptr;                                  // the game's own chase meter
        void* cool = nullptr;                                   // the game's own cooldown meter (may be missing: then the chase meter's flag)
        void* parChase = nullptr;                               // its parent group (null: the package's own list)
        Bar bar[kBars]; int nb = 0;                             // the copies made so far
        float wFar = 54.f, wNear = 48.f;                        // the full widths
        void* backup[2] = {}; int backupN = 0;                  // the game's own backup timer (panel, text): moved down
        float downBackup[2] = {};                               // applied now: their offsets (down)
        int objects = 0;
        bool ready = false;
        DWORD growFailAt = 0; int growFails = 0;                // another copy failed: tried again kRetryMs later, kMaxTries times
        void* deadPkg = nullptr; void* deadChase = nullptr;     // cloning failed for this package: tried again kRetryMs later
        DWORD deadAt = 0; int deadTries = 0;                    // failures in a row for this package
        void* recopiedPkg = nullptr; void* recopiedChase = nullptr;   // copied a second time here once already
        bool forced = false, forceCool = false; int forceValue = 0, forceCount = 1; // test: DebugPeerBar
        bool forceBackup = false;                               // test: our backup timer shown
        float loggedBackup = 0.f;                               // the backup timer's offset last logged
    } g;

    // the shared helpers (fecopy.h): object fields, lists, the copy's shape
    using FECopy::B; using FECopy::Type; using FECopy::Hash; using FECopy::Data; using FECopy::Next;
    using FECopy::FirstChild; using FECopy::ChildCount; using FECopy::Sane; using FECopy::InList;
    using FECopy::IsChild; using FECopy::FindParent; using FECopy::Dirty; using FECopy::SameShape;
    using FECopy::CloneGroup;

    void* Package() {
        void* fe = nullptr;
        if (!Mem::Read(0x91CADC, fe) || !fe) return nullptr;
        return ((void*(__thiscall*)(void*, const char*))0x516AF0)(fe, kPkgName);          // cFEng::FindPackage
    }
    void* Find(void* pkg, uint32_t hash, int type) {
        void* o = ((void*(__thiscall*)(void*, uint32_t))0x5B8550)(pkg, hash);             // FEPackage::FindObjectByHash
        return (o && Sane(o) && Type(o) == type && Sane(Data(o), 0x44)) ? o : nullptr;
    }

    bool ScriptIs(void* o, uint32_t hash) { return ((bool(__cdecl*)(void*, uint32_t))0x514DA0)(o, hash); }          // FEngIsScriptSet
    void SetScript(void* o, uint32_t hash) { ((void(__cdecl*)(void*, uint32_t, bool))0x514D10)(o, hash, true); }    // FEngSetScript (from its start)
    void Want(void* o, uint32_t hash) { if (o && !ScriptIs(o, hash)) SetScript(o, hash); }
    void SetPos(void* o, const float* v, bool relative) {
        ((void(__thiscall*)(void*, const float*, bool))0x5B8190)(o, v, relative);         // FEObject::SetPosition
    }
    void MoveBy(void* o, float dy) {
        if (!o || dy == 0.f) return;
        float v[3] = { 0.f, dy, 0.f };
        SetPos(o, v, true);
    }
    void HideNow(void* o) {              // gone at once, whatever the script state: the HIDE script and alpha 0
        if (!o) return;
        Want(o, sHide);
        *(int*)(Data(o) + 0x0C) = 0;
        Dirty(o);
    }

    // first: the first copy (it also finds the game's own backup timer and the widths)
    void Note(void* orig, void* copy, Bar& b, bool first) {
        switch (Hash(orig)) {
        case kBustFar: b.seg[0] = copy; break;      case kBustNear: b.seg[1] = copy; break;
        case kMid: b.seg[2] = copy; break;          case kEvadeNear: b.seg[3] = copy; break;
        case kEvadeFar: b.seg[4] = copy; break;
        case kTrack: { float w = *(float*)(Data(orig) + 0x38); if (first && w > 20.f && w < 2000.f) { g.wFar = w * 0.25f; g.wNear = w * (48.f / 216.f); } break; }
        case kLabelPanel: case kLabelBusted: case kLabelEvade:
            if (b.lblN < 3) b.lbl[b.lblN++] = copy;
            break;
        case kBackupPanel: case kBackupText:
            if (b.hideN < 2) b.hide[b.hideN++] = copy;
            if (first && g.backupN < 2) g.backup[g.backupN++] = orig;
            break;
        }
        switch (Hash(orig)) {
        case kLabelPanel: case kLabelBusted: case kLabelEvade: case kBackupPanel: case kBackupText: return;
        }
        if (Type(orig) == 1 && b.stripN < kStripMax) {
            float sx = 0, sy = 0;
            ((void(__cdecl*)(void*, float*, float*))0x515520)(orig, &sx, &sy);              // FEngGetSize
            b.strip[b.stripN] = copy; b.stripH[b.stripN] = sy; b.stripA[b.stripN] = *(int*)(Data(orig) + 0x0C); memcpy(b.stripRgb[b.stripN], Data(orig), 12); ++b.stripN;
        }
    }
    // make the copy a full, silent twin of the original (SameShape checked first)
    void Finish(void* orig, void* copy, Bar& b, bool first) {
        memcpy(Data(copy), Data(orig), *(uint32_t*)(B(orig) + 0x30));
        *(void**)(B(copy) + 0x58) = nullptr;                 // no cached render object yet
        Note(orig, copy, b, first);
        *(uint32_t*)(B(copy) + 0x10) = 0;                    // found by nobody
        int n = 0;
        for (void* r = *(void**)(B(copy) + 0x3C); r && n < 64 && Sane(r, 0x18); r = Next(r), ++n)
            *(uint32_t*)(B(r) + 0x0C) = 0xDEAD0000u + n;      // a message nobody sends
        n = 0;
        for (void* s = *(void**)(B(copy) + 0x4C); s && n < 64 && Sane(s, 0x34); s = Next(s), ++n)
            if (*(int*)(B(s) + 0x24)) ((void(__thiscall*)(void*, int))0x5B5350)(B(s) + 0x24, 0);   // FEEventList::SetCount(0)
        Dirty(copy);
        if (Type(orig) != 5) return;
        void* co = FirstChild(orig); void* cc = FirstChild(copy);
        for (int i = 0, c = ChildCount(orig); i < c && co && cc; ++i, co = Next(co), cc = Next(cc)) Finish(co, cc, b, first);
    }
    // the place the group's scripts give it (the base key of the position track: +0x18 in a 0x38-byte track
    // whose data offset byte, +7, is 7) - our own group may be mid-flip when it is copied
    bool ScriptPos(void* o, float out[3]) {
        int n = 0;
        for (void* s = *(void**)(B(o) + 0x4C); s && n < 64 && Sane(s, 0x34); s = Next(s), ++n) {
            int tracks = *(uint8_t*)(B(s) + 0x1C); uint8_t* t = *(uint8_t**)(B(s) + 0x20);
            if (!t || !Sane(t, (size_t)tracks * 0x38)) continue;
            for (int i = 0; i < tracks; ++i, t += 0x38)
                if ((int8_t)t[7] == 7 && t[1] == 0x0C) { memcpy(out, t + 0x18, 12); return true; }
        }
        return false;
    }
    void Add(void* pkg, void* parent, void* obj) {
        if (parent) ((void(__thiscall*)(void*, void*))0x5B5420)(parent, obj);           // FEGroup::AddObject
        else ((void(__thiscall*)(void*, void*))0x50DB90)(pkg, obj);                     // FEPackage::AddObject
    }
    // a fresh copy: at its scripts' own place, full size, hidden
    void Settle(void* copy) {
        float p[3];
        if (ScriptPos(copy, p)) SetPos(copy, p, false);
        float* size = (float*)(Data(copy) + 0x38);
        size[0] = size[1] = size[2] = 1.f;
        HideNow(copy);
    }

    void Forget() {             // the package is gone: nothing of ours is left to touch
        State keep = g;
        g = State{}; g.forced = keep.forced; g.forceCool = keep.forceCool; g.forceValue = keep.forceValue; g.forceCount = keep.forceCount; g.forceBackup = keep.forceBackup;
        g.deadPkg = keep.deadPkg; g.deadChase = keep.deadChase; g.deadAt = keep.deadAt; g.deadTries = keep.deadTries;
        g.recopiedPkg = keep.recopiedPkg; g.recopiedChase = keep.recopiedChase;
    }

    void MarkDead(void* pkg, void* chase) {
        g.deadTries = (pkg == g.deadPkg && chase == g.deadChase) ? g.deadTries + 1 : 1;
        g.deadPkg = pkg; g.deadChase = chase; g.deadAt = GetTickCount();
    }
    // one more copy of the meter (g.bar[g.nb])
    const char* AddBar() {
        if (g.nb >= kBars) return "no room";
        void* a = CloneGroup(g.chase);
        if (!a) return "the chase group is not a plain FEGroup (or out of memory)";
        int count = 0;
        // (a copy that cannot be finished is left alone, unattached: a few hundred bytes, once per HUD)
        if (!SameShape(g.chase, a, 0, &count)) return "the copy does not match the original";
        Bar& b = g.bar[g.nb];
        b = Bar{};
        Finish(g.chase, a, b, g.nb == 0);
        const char* bad = !b.seg[0] || !b.seg[1] || !b.seg[2] || !b.seg[3] || !b.seg[4] ? "the meter's segments are not in the group"
                        : b.lblN != 3 ? "the meter's label panel is not in the group" : nullptr;
        Settle(a);
        for (int i = 0; i < b.hideN; ++i) HideNow(b.hide[i]);
        Add(g.pkg, g.parChase, a);                  // (the package frees it; a bad copy is never shown)
        if (bad) { b = Bar{}; return bad; }
        // a later copy may be made while our own meter fades: its resting heights and alphas are the first copy's
        if (g.nb > 0 && b.stripN == g.bar[0].stripN) {
            memcpy(b.stripH, g.bar[0].stripH, sizeof(b.stripH)); memcpy(b.stripA, g.bar[0].stripA, sizeof(b.stripA)); memcpy(b.stripRgb, g.bar[0].stripRgb, sizeof(b.stripRgb));
        }
        b.c = a; g.objects += count; ++g.nb;
        return nullptr;
    }
    const char* Setup(void* pkg) {
        Forget();
        g.pkg = pkg;
        g.chase = Find(pkg, kChase, 5);
        g.cool = Find(pkg, kCool, 5);
        if (pkg == g.deadPkg && g.chase == g.deadChase && (g.deadTries >= kMaxTries || GetTickCount() - g.deadAt < kRetryMs))
            return nullptr;                         // failed just now (or too often here), said so then
        if (!g.chase) return "the meter's group is not in the HUD (another HUD?)";
        if (!FindParent(*(void**)(B(pkg) + 0x4C), nullptr, g.chase, &g.parChase, 0)) return "the meter's group is not in the package's tree";
        if (const char* err = AddBar()) return err;
        g.ready = true;
        return nullptr;
    }

    // our copies are still the ones in this package (it is unloaded and loaded again with every race / restart,
    // often at the same addresses)
    bool StillValid(void* pkg) {
        if (!g.ready || pkg != g.pkg || Find(pkg, kChase, 5) != g.chase) return false;
        for (int i = 0; i < g.nb; ++i)
            if (!IsChild(pkg, g.parChase, g.bar[i].c) || Hash(g.bar[i].c) != 0) return false;   // a reload at the same address: not ours
        return true;
    }

    void SetWidthRight(void* o, float w) {       // the right edge stays (BUSTED side), as at 0x57B2B0
        float x = 0, y = 0, sx = 0, sy = 0, nx = 0, ny = 0;
        ((void(__cdecl*)(void*, float*, float*))0x515140)(o, &x, &y);                    // FEngGetBottomRight
        ((void(__cdecl*)(void*, float*, float*))0x515520)(o, &sx, &sy);                  // FEngGetSize
        if (sx == w) return;
        ((void(__cdecl*)(void*, float, float))0x5155E0)(o, w, sy);                       // FEngSetSize
        ((void(__cdecl*)(void*, float*, float*))0x515140)(o, &nx, &ny);
        ((void(__cdecl*)(void*, float, float))0x524E20)(o, x, ny);                       // FEngSetBottomRight
    }
    void SetWidthLeft(void* o, float w) {        // the left edge stays (EVADE side), as at 0x57B4CE
        float x = 0, y = 0, sx = 0, sy = 0, nx = 0, ny = 0;
        ((void(__cdecl*)(void*, float*, float*))0x514FD0)(o, &x, &y);                    // FEngGetTopLeft
        ((void(__cdecl*)(void*, float*, float*))0x515520)(o, &sx, &sy);
        if (sx == w) return;
        ((void(__cdecl*)(void*, float, float))0x5155E0)(o, w, sy);
        ((void(__cdecl*)(void*, float*, float*))0x514FD0)(o, &nx, &ny);
        ((void(__cdecl*)(void*, float, float))0x524CC0)(o, x, ny);                       // FEngSetTopLeft
    }
    // the game's own maths (PursuitBoard::Update): v +1 busted .. -1 evaded
    void FillChase(Bar& b, float v) {
        SharedPursuit::ChaseFill f = SharedPursuit::ChaseMeterFill(v);
        SetWidthRight(b.seg[0], f.bustFar * g.wFar);
        SetWidthRight(b.seg[1], f.bustNear * g.wNear);
        SetWidthLeft(b.seg[3], f.evadeNear * g.wNear);
        SetWidthLeft(b.seg[4], f.evadeFar * g.wFar);
        Want(b.seg[0], f.bustAlert ? sAlert : sInit);
        Want(b.seg[4], f.evadeAlert ? sAlert : sInit);
        Want(b.seg[2], f.midPulse ? sPulse : sShow);
    }
    // their cooldown (value 0..100 done): both sides from the middle out, no middle mark, no alerts
    void FillCool(Bar& b, int value) {
        SharedPursuit::CoolFill f = SharedPursuit::CooldownFill(value, g.wNear, g.wFar);
        SetWidthRight(b.seg[0], f.far_ * g.wFar);
        SetWidthRight(b.seg[1], f.near_ * g.wNear);
        SetWidthLeft(b.seg[3], f.near_ * g.wNear);
        SetWidthLeft(b.seg[4], f.far_ * g.wFar);
        Want(b.seg[0], sInit); Want(b.seg[4], sInit);
        Want(b.seg[2], sHide);
    }
    bool IsSeg(const Bar& b, void* o) { return o == b.seg[0] || o == b.seg[1] || o == b.seg[3] || o == b.seg[4]; }
    void SetHeight(void* o, float h) {          // the top edge stays: the gap under the strip above as it was (the user)
        float x = 0, y = 0, nx = 0, ny = 0, sx = 0, sy = 0;
        ((void(__cdecl*)(void*, float*, float*))0x515520)(o, &sx, &sy);
        if (sy == h) return;
        ((void(__cdecl*)(void*, float*, float*))0x514FD0)(o, &x, &y);                    // FEngGetTopLeft
        ((void(__cdecl*)(void*, float, float))0x5155E0)(o, sx, h);                       // FEngSetSize
        ((void(__cdecl*)(void*, float*, float*))0x514FD0)(o, &nx, &ny);
        ((void(__cdecl*)(void*, float, float))0x524CC0)(o, nx, y);                       // FEngSetTopLeft
    }
    // every frame: the segments in the player's car colour (col 0: the game's own); thin (under another strip):
    // every part at half height and 60% of its alpha
    // thin: the height scale (0: full size)
    void Tint(Bar& b, float thin, uint32_t col) {
        col &= 0xFFFFFF;
        for (int i = 0; i < b.stripN; ++i) {
            void* o = b.strip[i];
            if (thin != b.thin) SetHeight(o, thin ? b.stripH[i] * thin : b.stripH[i]);
            // (our own alpha only when thin or just back: the scripts' fades and pulses are left alone otherwise)
            int a = thin ? (int)(b.stripA[i] * kDim) : b.thin ? b.stripA[i] : *(int*)(Data(o) + 0x0C);
            if (o == b.seg[2] && b.kind == 2) a = 0;   // their cooldown has no middle mark (a thin strip's dim must not bring it back)
            if (col && IsSeg(b, o)) ((void(__cdecl*)(void*, uint32_t))0x5157E0)(o, ((uint32_t)a << 24) | col);   // FEngSetColor
            else if (!col && b.tinted && IsSeg(b, o)) {   // no colour of theirs (yet): the game's own again (not the cooldown blue)
                memcpy(Data(o), b.stripRgb[i], 12); *(int*)(Data(o) + 0x0C) = a; Dirty(o);
            }
            else if (*(int*)(Data(o) + 0x0C) != a) { *(int*)(Data(o) + 0x0C) = a; Dirty(o); }
        }
        b.thin = thin; b.tinted = col != 0;
    }
    void ShowGroup(void* grp, bool show) {
        if (show) { if (!ScriptIs(grp, sFadeIn)) SetScript(grp, sFadeIn); }
        else if (ScriptIs(grp, sFadeIn)) SetScript(grp, sFadeOut);
    }
    void MoveTo(void* o, float& applied, float want) {
        if (applied == want) return;
        MoveBy(o, want - applied);          // +y: down
        applied = want;
    }

    // The copies live in the game's pursuit group: when the game hides that whole group (a race HUD:
    // FEngSetInvisible 0x514C70 marks every child, ours too) and later shows only its own meter, ours stayed
    // invisible for good (a pursuit from a race kept no strip after it). Shown: a copy and all in it are
    // made visible again every frame (the same flag the game uses, +0x1C bit 0); the labels are hidden after.
    void MakeVisible(void* o, int depth) {
        if (!o || depth > 8) return;
        uint32_t& f = *(uint32_t*)(B(o) + 0x1C);
        if (f & 1) f = (f & ~1u) | 0x2400000;
        if (Type(o) != 5) return;
        void* c = FirstChild(o);
        for (int i = 0, n = ChildCount(o); i < n && c && i < 64; ++i, c = Next(c)) MakeVisible(c, depth + 1);
    }
    // the copy's label panel and words: the object's own invisible flag (+0x1C bit 0, as FEngSetInvisible /
    // FEngSetVisible 0x514C70 / 0x514CC0 set it), every frame - a parent shown again would show them too
    void ShowLabels(Bar& b, bool show) {
        for (int i = 0; i < b.lblN; ++i) {
            uint32_t& f = *(uint32_t*)(B(b.lbl[i]) + 0x1C);
            uint32_t want = show ? ((f & ~1u) | 0x2400000) : (f | 0x2400001);
            if (f != want) f = want;
        }
    }

    // w[0..n): the chased players' bars, top first (value -100 busted .. +100 evade; colour 0: the game's own).
    // own: our own meter, 0 none, 1 the chase, 2 the cooldown, 3 the chase with the backup timer.
    // Returns how many show, -1 no copy at all (why: once per package)
    int Apply(const PeerBarWant* w, int n, int own, const char** why) {
        *why = nullptr;
        void* pkg = Package();
        if (!pkg || !Sane(pkg, 0x54)) { Forget(); return n ? -1 : 0; }
        if (g.ready && StillValid(pkg)) { g.recopiedPkg = g.recopiedChase = nullptr; }   // a later reload may copy again
        else if (g.ready) {
            // the HUD was loaded again (often at the same address): copy again, but at most twice in a row here
            bool samePlace = pkg == g.pkg && Find(pkg, kChase, 5) == g.chase;
            void* chase = g.chase;
            bool again = samePlace && g.recopiedPkg == pkg && g.recopiedChase == chase;
            Forget();
            if (again) {
                MarkDead(pkg, chase);
                *why = "the copies went missing again";
                return -1;
            }
            if (samePlace) { g.recopiedPkg = pkg; g.recopiedChase = chase; }
        }
        if (!g.ready) {
            if (!n) return 0;                       // copied when first needed
            const char* err = Setup(pkg);
            if (!g.ready) {
                if (err) { MarkDead(pkg, g.chase); *why = err; }
                return -1;
            }
            g.deadPkg = g.deadChase = nullptr; g.deadTries = 0;   // a good copy: earlier failures were passing
            LOG("Pursuit: player bars - cloned the game's meter (%d objects, copy %p, segments %.0f / %.0f)",
                g.objects, g.bar[0].c, g.wFar, g.wNear);
        }
        // more chased players than copies: one more each frame (a failure waits kRetryMs; the copies made still show)
        if (n > g.nb && g.nb < kBars && g.growFails < kMaxTries && (!g.growFailAt || GetTickCount() - g.growFailAt >= kRetryMs)) {
            if (const char* err = AddBar()) { g.growFailAt = GetTickCount(); ++g.growFails; LOG("Pursuit: player bars - no copy %d: %s", g.nb + 1, err); }
            else { g.growFailAt = 0; g.growFails = 0; LOG("Pursuit: player bars - copy %d made (%p)", g.nb, g.bar[g.nb - 1].c); }
        }
        // the game's own chase meter flagged invisible (+0x1C bit 0: FEngSetInvisible - a race hides the police HUD)
        bool meterHidden = (*(uint32_t*)(B(g.chase) + 0x1C) & 1) != 0;
        // in an event that hides it: none. In free roam it hides nothing - after a race in which a pursuit began the
        // flag stays set on the reloaded HUD (1.9.2 then showed no strip at all) while our meter is drawn all the same
        // (1.9.3/1.9.4 put the full copy right on top of it): there it is up, and the copies go under it
        // (a Challenge Series pursuit as free roam: SharedPursuit::EventHidesPeerBars)
        // (12 Dec, the user: in a race the other player's cooldown strip showed on its own while ours, in our own
        //  cooldown, was hidden by the race - so our cooldown meter's flag counts too)
        bool coolHidden = g.cool && (*(uint32_t*)(B(g.cool) + 0x1C) & 1) != 0;   // (no cooldown meter found: as before, shown)
        bool gameHides = ((own == 1 || own == 3) ? meterHidden : own == 2 ? coolHidden : false) &&
                         SharedPursuit::EventHidesPeerBars(Game::CurrentEventHash() != 0, g_sp.pursuitChallenge);
        {   // (on change only) what the game hides of our own meter now
            static int lastFlags = -1;
            int f = (own & 3) | (meterHidden ? 4 : 0) | (coolHidden ? 8 : 0) | (gameHides ? 16 : 0) | (g.cool ? 32 : 0);
            if (n && f != lastFlags) { lastFlags = f; LOG("Pursuit: player bars - our meter %d, chase meter %s, cooldown meter %s -> theirs %s",
                own, meterHidden ? "hidden" : "up", !g.cool ? "not found" : coolHidden ? "hidden" : "up", gameHides ? "hidden (the game hides ours)" : "shown"); }
        }
        // our chase meter, or our cooldown meter (the same place, HUD group 0x84A226EC) up: only the strips, under ours (our cooldown: above ours)
        bool ownUp = (own == 1 || own == 2 || own == 3) && !gameHides;
        int shown = !gameHides ? (n < g.nb ? n : g.nb) : 0;
        int first = ownUp ? 1 : 0;                  // the first copy's place in the stack
        bool above = ownUp && own == 2;
        float gap = ownUp && !above ? OwnGap(shown) : kGap;
        float backup = ownUp && !above ? BackupDown(shown, gap) : 0.f;             // the panel under the stack, as far as under ours
        if (DEV_ON(g.forceBackup)) for (int i = 0; i < g.backupN; ++i) Want(g.backup[i], sFadeIn);   // test: shown
        if (DEV_ON(g.backupN && backup != g.loggedBackup)) {   // (dev builds only: the backup timer test reads it)
            g.loggedBackup = backup;
            LOG("Pursuit: player bars - %d under ours, backup timer moved down %.1f", ownUp && !above ? shown : 0, backup);
        }
        for (int i = 0; i < g.backupN; ++i) MoveTo(g.backup[i], g.downBackup[i], backup);
        DWORD now = GetTickCount();
        Overlay::HudTag tags[kBars]; int nTags = 0;
        for (int i = 0; i < g.nb; ++i) {
            Bar& b = g.bar[i];
            bool on = i < shown;
            ShowGroup(b.c, on);
            if (!on) { b.shownAt = 0; b.kind = 0; continue; }
            float thin = ownUp || i > 0 ? kThin : 0.f;
            float at = above ? StripUp(i + first, gap) : StripDown(i + first, gap);
            MoveTo(b.c, b.down, at);
            MakeVisible(b.c, 0);
            for (int k = 0; k < b.hideN; ++k) HideNow(b.hide[k]);   // (made visible above: the backup timer stays hidden)
            ShowLabels(b, thin == 0.f);
            bool cool = w[i].kind == 2;
            // chase: -1 evade .. +1 busted; cooldown: 0 .. 1 done
            float target = cool ? SharedPursuit::Clamp((float)w[i].value, 0.f, 100.f) / 100.f : SharedPursuit::MeterV(w[i].value);
            // between packets it eases; a real step (seen / unseen, as on their own meter; chase <-> cooldown) at once
            bool jump = !b.shownAt || b.kind != w[i].kind || fabsf(target - b.shownV) > 0.3f;
            if (b.kind != w[i].kind && b.shownAt)
                LOG("Pursuit: player bars - row %d now %s", i + 1, cool ? "their cooldown" : "their chase");
            b.kind = w[i].kind;
            b.shownV = jump ? target : SharedPursuit::FollowValue(b.shownV, target, (now - b.shownAt) / 1000.f, kFollowRate);
            b.shownAt = now;
            if (cool) FillCool(b, (int)(b.shownV * 100.f + 0.5f)); else FillChase(b, b.shownV);
            Tint(b, thin, cool ? (0xFF000000u | SharedPursuit::COOLDOWN_RGB) : w[i].color);
            if (w[i].tag[0]) {   // [UI] NameTags: beside the strip, every other one on the other side (no room otherwise)
                Overlay::HudTag& t = tags[nTags++];
                memcpy(t.text, w[i].tag, 4); t.text[3] = 0;
                t.color = w[i].color ? w[i].color : 0xFFFFFFFF;
                bool left = (i % 2) == 0;
                t.anchor = left ? Overlay::TagAnchor::Left : Overlay::TagAnchor::Right;
                t.x = left ? -kTagXL : kTagXR;
                t.y = kStripY + at + (thin ? kThinH : kFull) / 2;
                float room = shown > 2 ? 2 * (kThinH + gap) - 1.f : 10.f;    // two rows between tags on one side
                t.h = room < kTagH ? room : kTagH;
                int a = -1;     // as see-through as the strip itself (dimmed when thin, the scripts' fades)
                for (int k = 0; k < b.stripN; ++k) if (IsSeg(b, b.strip[k])) a = std::max(a, *(int*)(Data(b.strip[k]) + 0x0C));
                t.alpha = a < 0 ? 255 : (uint8_t)std::min(255, a);
            }
        }
        Overlay::SetHudTags(Overlay::TagsBars, tags, nTags);
        return shown;
    }
    // test: "peerbar dump" - every object of the meter and of the copies, to the log
    void Dump(void* o, int depth, const char* tag) {
        if (!o || depth > 4) return;
        float x = 0, y = 0, sx = 0, sy = 0;
        ((void(__cdecl*)(void*, float*, float*))0x514FD0)(o, &x, &y);
        ((void(__cdecl*)(void*, float*, float*))0x515520)(o, &sx, &sy);
        uint32_t* d = (uint32_t*)Data(o);
        LOG("peerbar %s %*s%p type %d hash %08X flags %08X at %.1f,%.1f size %.1f x %.1f colour %08X %08X %08X %08X",
            tag, depth * 2, "", o, Type(o), Hash(o), *(uint32_t*)(B(o) + 0x1C), x, y, sx, sy,
            d ? d[0] : 0, d ? d[1] : 0, d ? d[2] : 0, d ? d[3] : 0);
        if (Type(o) != 5) return;
        void* c = FirstChild(o);
        for (int i = 0, n = ChildCount(o); i < n && c && i < 64; ++i, c = Next(c)) Dump(c, depth + 1, tag);
    }
    void DumpGuarded() {
        __try {
            Dump(g.chase, 0, "orig");
            for (int i = 0; i < g.nb; ++i) { char t[8]; sprintf_s(t, "copy%d", i); Dump(g.bar[i].c, 0, t); }
        } __except (EXCEPTION_EXECUTE_HANDLER) { LOG("peerbar dump: exception"); }
    }
    void BackupHome() {   // our backup timer back in place
        for (int i = 0; i < g.backupN; ++i) MoveTo(g.backup[i], g.downBackup[i], 0.f);
    }
    void CleanUp() {
        if (!g.ready) return;
        BackupHome();
        for (int i = 0; i < g.nb; ++i) HideNow(g.bar[i].c);
    }
    void CleanUpGuarded() {
        __try { BackupHome(); } __except (EXCEPTION_EXECUTE_HANDLER) {}   // first: a bad copy must not leave it down
        __try { CleanUp(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    int ApplyGuarded(const PeerBarWant* w, int n, int own, const char** why) {
        __try {
            return Apply(w, n, own, why);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // whatever it was: the copies are hidden if that still works, and this package's are not touched again
            void* pkg = g.pkg; void* chase = g.chase;
            CleanUpGuarded();
            Forget();
            MarkDead(pkg, chase);
            *why = "exception";
            return -1;
        }
    }
}
}

// n 0 hides them all. How many bars show.
static int PeerBarNativeSet(const PeerBarWant* w, int n, int own) {
    const char* why = nullptr;
    int r = PB::ApplyGuarded(w, n, own, &why);
    if (why) LOG("Pursuit: player bars - not shown, the game's meter could not be cloned: %s", why);
    return r < 0 ? 0 : r;
}
// The game's HUD switched off as a whole (look-back, and the other moments FEngHud::DetermineHudFeatures
// 0x57CA60 gives no features): the local IPlayer's GetHud (slot 8: +0x28, an FEngHud, vtable 0x8A2538),
// its IsHudVisible (slot 6, 0x5A0C20: the feature mask +0x18/+0x1C not empty). Our copies are made visible
// every frame (PB::MakeVisible), so without this they stayed on screen alone.
static bool GameHudOff() {
    __try {
        void** begin = nullptr;
        if (!Mem::Read(0x92D87C, begin) || !begin) return false;
        void* pl = nullptr;
        if (!Mem::Read((uintptr_t)begin, pl) || !pl || VTable(pl) != 0x8B0B10) return false;
        void* hud = nullptr;
        if (!Mem::Read((uintptr_t)pl + 0x28, hud) || !hud || VTable(hud) != 0x8A2538) return false;
        uint32_t lo = 0, hi = 0;
        Mem::Read((uintptr_t)hud + 0x18, lo); Mem::Read((uintptr_t)hud + 0x1C, hi);
        return (lo | hi) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// test: fixed bars, no other player needed - the first in the partner's colour, the others in the players' own
static bool PeerBarForced(PeerBarWant* w, int* n) {
    if (!PB::g.forced) return false;
    *n = PB::g.forceCount;
    for (int i = 0; i < *n; ++i) {
        int v = PB::g.forceValue - i * 30;              // a different fill on each
        if (PB::g.forceCool) { while (v < 0) v += 100; w[i].kind = 2; }
        else { while (v < -100) v += 200; w[i].kind = 1; }
        w[i].value = v;
        w[i].color = i ? ExtraColor(i + 1) : Game::PeerBlipColor();
        if (g_cfg.nameTags) sprintf_s(w[i].tag, "P%d", i + 2);
    }
    return true;
}

namespace Game {
    // test: "peerbar chase <-100..100> [players 1..7]" | "peerbar off" - fixed strips, no other player needed
    std::string DebugPeerBar(const char* args) {
        std::string a = args ? args : "";
        int v = 0, c = 1;
        bool cool = a.rfind("cool ", 0) == 0;
        int got = sscanf_s(a.c_str(), cool ? "cool %d %d" : "chase %d %d", &v, &c);
        if (got >= 1) {
            PB::g.forced = true; PB::g.forceCool = cool;
            PB::g.forceValue = (int)SharedPursuit::Clamp((float)v, cool ? 0.f : -100.f, 100.f);
            PB::g.forceCount = got == 2 ? (c < 1 ? 1 : c > PB::kBars ? PB::kBars : c) : 1;
        }
        else if (a == "off") { PB::g.forced = false; PB::g.forceBackup = false; return "peerbar: back to the other players' own bars"; }
        else if (a == "backup") { PB::g.forceBackup = true; return "peerbar: our backup timer shown"; }
        else if (a == "dump") { PB::DumpGuarded(); return "peerbar: dumped to the log"; }
        else return "peerbar chase <-100..100> [players 1..7] | peerbar cool <0..100> [players] | peerbar backup | peerbar off | peerbar dump";
        char buf[96];
        sprintf_s(buf, "peerbar: forced %s %d, %d players", cool ? "cooldown" : "chase", PB::g.forceValue, PB::g.forceCount);
        return buf;
    }
}
