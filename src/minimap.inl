// Included from game.cpp (after traffic.inl).
// ---------------------------------------------------------------------------
// Minimap markers for remote players
//  The HUD minimap draws AI-racer icons in Minimap::DrawRacers (0x57A110, thiscall, called once from
//  Minimap::Update at 0x59DD04). It reads VEHICLE_LIST 7 (REMOTE) only in online sessions, else list 3
//  (AIRACERS). Our spawned remote-player cars (DRIVER_REMOTE) are in list 7, so offline they never got
//  an icon. This replacement draws list 3 and then list 7 into the same 8 icon slots
//  (Minimap+0xF0..+0x10C = MMICON_AIRACER_0..7), with remote players pinned to the radar's edge.
//  Calls (same as the original): IVehicle vtable +0x88 IsActive, +0x4 GetSimable;
//  0x579840 cdecl(bVector2* pos, bVector2* dir, ISimable*); 0x5675D0 Minimap::DrawIcon
//  thiscall(pos*, dir*, FEObject* icon, bool pinToEdge); 0x514C70 cdecl(FEObject*) hides an icon.
// ---------------------------------------------------------------------------
#include "nametag.h"
#include "fecopy.h"
// [UI] NameTags: a player's 3-letter tag (nametag.h: the same on every game), "" for nobody / tags off.
// Worked out again twice a second from the names of the players here (us included: a clash goes by slot).
static const char* SlotTag(int slot) {
    static NameTag::Tag tags[MAX_PLAYERS]; static DWORD at = 0;
    if (slot < 0 || slot >= MAX_PLAYERS || !g_cfg.nameTags) return "";
    DWORD now = GetTickCount();
    if (!at || now - at >= 500) {
        at = now | 1;
        const char* names[MAX_PLAYERS] = {}; bool present[MAX_PLAYERS] = {};
        for (int k = 0; k < MAX_PLAYERS; ++k) {
            if (k == Net::SelfSlot()) { names[k] = g_cfg.playerName.c_str(); present[k] = true; }
            else { names[k] = Net::SlotName(k); present[k] = k == Net::PrimarySlot() ? Net::Stats().connected : Net::ExtraConnected(k); }
        }
        NameTag::All(names, present, MAX_PLAYERS, tags);
    }
    return tags[slot].s;
}

namespace {
    constexpr uintptr_t MinimapRacersCall = 0x59DD04, MinimapRacersFn = 0x57A110;

    // The minimap blips' name tags: an icon's place is its position (data [7], [8]) plus its parent groups'
    // (found by a walk of the HUD packages, again every 2 s); the tag goes over it.
    struct IconBase { void* icon = nullptr; float x = 0, y = 0; DWORD at = 0; bool ok = false; };
    IconBase g_iconBase[8];
    Overlay::HudTag g_blipTags[Overlay::MAX_HUD_TAGS]; int g_blipTagN = 0;
    bool ParentOffset(void* first, void* what, float px, float py, float& ox, float& oy, int depth, int& budget) {
        for (void* o = first; o && --budget > 0; o = FECopy::Next(o)) {     // budget: objects looked at in all
            if (!FECopy::Sane(o)) return false;
            if (o == what) { ox = px; oy = py; return true; }
            if (FECopy::Type(o) != 5 || depth >= 10) continue;
            const float* d = (const float*)FECopy::Data(o);
            if (!FECopy::Sane((void*)d, 0x24)) continue;
            if (ParentOffset(FECopy::FirstChild(o), what, px + d[7], py + d[8], ox, oy, depth + 1, budget)) return true;
        }
        return false;
    }
    bool IconPlace(int slot, void* icon, float& x, float& y, float& half) {
        IconBase& b = g_iconBase[slot];
        DWORD now = GetTickCount();
        if (b.icon != icon || now - b.at >= 2000) {
            b.icon = icon; b.at = now; b.ok = false;
            void* fe = nullptr;
            if (Mem::Read(0x91CADC, fe) && fe)
                for (const char* name : { "HUD_SingleRace.fng", "HUD.fng" }) {
                    void* pkg = FECopy::FindPackage(fe, name);
                    int budget = 3000;
                    if (pkg && FECopy::Sane(pkg, 0x54) && ParentOffset(FECopy::TopLevel(pkg), icon, 0, 0, b.x, b.y, 0, budget)) { b.ok = true; break; }
                }
        }
        const float* d = (const float*)FECopy::Data(icon);
        if (!b.ok || !FECopy::Sane((void*)d, 0x24)) return false;
        float sx = 0, sy = 0;
        ((void(__cdecl*)(void*, float*, float*))0x515520)(icon, &sx, &sy);                 // FEngGetSize
        x = b.x + d[7]; y = b.y + d[8]; half = sy > 0 && sy < 64 ? sy / 2 : 5.f;
        return x == x && y == y && fabsf(x) < 1000 && fabsf(y) < 1000;
    }
    void AddBlipTag(int iconSlot, void* icon, int playerSlot, uint32_t color) {
        const char* t = SlotTag(playerSlot);
        if (!*t || g_blipTagN >= Overlay::MAX_HUD_TAGS) return;
        __try {
            float x, y, half;
            if (!IconPlace(iconSlot, icon, x, y, half)) return;
            Overlay::HudTag& h = g_blipTags[g_blipTagN++];
            h = Overlay::HudTag{};
            strncpy_s(h.text, t, 3);
            h.color = color ? color : 0xFFFFFFFF; h.x = x; h.y = y - half - 0.5f; h.h = 9.f; h.anchor = Overlay::TagAnchor::Above;
            for (bool moved = true; moved; ) {          // blips close together: the tags stack up instead of overlapping
                moved = false;
                for (int i = 0; i < g_blipTagN - 1; ++i)
                    if (fabsf(g_blipTags[i].x - h.x) < 18.f && fabsf(g_blipTags[i].y - h.y) < h.h) { h.y = g_blipTags[i].y - h.h - 0.5f; moved = true; }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // Friend blips use the friend's BASE_PAINT RGB (Game::PeerBlipColor); 0 keeps the slot's own
    // colour. The 8 icon slots are shared with AI racers, so every other use of a slot gets the
    // slot's own colour back. The local player's icons are Minimap+0x8C / +0x90
    // (PLAYERCARINDICATOR / PLAYERCARINDICATOR2), drawn just before this hook.
    void* g_slotIcon[8] = {}; uint32_t g_slotOrig[8] = {};
    void PaintSlot(int slot, void* icon, bool isPeer, uint32_t extraColor = 0) {
        if (g_slotIcon[slot] != icon) {                     // first sight of this icon: remember its colour
            int c[4] = {};
            ((int* (__cdecl*)(int*, void*))0x515830)(c, icon);                      // FEngGetColor
            g_slotOrig[slot] = ((uint32_t(__thiscall*)(int*))0x5B2D80)(c);         // FEColor -> ARGB
            g_slotIcon[slot] = icon;
        }
        uint32_t want = extraColor ? extraColor : (isPeer && Game::PeerBlipColor()) ? Game::PeerBlipColor() : g_slotOrig[slot];
        ((void(__cdecl*)(void*, uint32_t))0x5157E0)(icon, want);                    // FEngSetColor
    }
    uint32_t FEngNameHash(const char* s) { uint32_t h = 0xFFFFFFFF; for (; *s; ++s) h = h * 33 + (uint8_t)*s; return h; }
    void* FindHudObject(const char* pkgName, const char* objName) {
        void* fe = nullptr;
        Mem::Read(0x91CADC, fe);
        if (!fe) return nullptr;
        void* pkg = ((void*(__thiscall*)(void*, const char*))0x516AF0)(fe, pkgName);
        if (!pkg) return nullptr;
        void* obj = ((void*(__thiscall*)(void*, uint32_t))0x5B8550)(pkg, FEngNameHash(objName));
        int type = 0;
        if (!obj || !Mem::Read((uintptr_t)obj + 0x18, type) || type != 1) return nullptr;
        return obj;
    }
    void PaintLocalPlayer(void* minimap) {
        if (!g_coopLinked || !Net::Stats().connected) return;   // solo: the game's own arrow, as in vanilla
        uint32_t want = Game::LocalBlipColor();
        if (!want) return;
        if (minimap) {
            for (int off : { 0x8C, 0x90 }) {
                void* icon = nullptr;
                if (!Mem::Read((uintptr_t)minimap + off, icon) || !icon) continue;
                ((void(__cdecl*)(void*, uint32_t))0x5157E0)(icon, want);            // FEngSetColor
            }
        }
        static const char* pkgs[] = { "HUD_SingleRace.fng", "HUD.fng" };
        static const char* names[] = { "PLAYERCARINDICATOR", "PLAYERCARINDICATOR2" };
        for (const char* pkg : pkgs)
            for (const char* nm : names)
                if (void* obj = FindHudObject(pkg, nm))
                    ((void(__cdecl*)(void*, uint32_t))0x5157E0)(obj, want);
    }
    bool IsFriendVehicle(void* iv) { return iv && (iv == g_ghost || iv == g_debugFriend); }

    void __fastcall hk_MinimapRacers(void* minimap, void*) {
        PaintLocalPlayer(minimap);
        g_blipTagN = 0;
        int slot = 0;
        const int lists[2] = { (int)VL_AIRACERS, 7 /*REMOTE*/ };
        for (int list : lists) {
            void** b = nullptr;
            int n = ListSize(list, &b);
            for (int i = 0; i < n && slot < 8; ++i) {
                void* iv = ListGet(list, i);
                if (!IsVehicle(iv)) continue;
                if (!VCall<bool(__thiscall*)(void*)>(iv, 34)(iv)) continue;      // IsActive
                void* sim = VCall<void* (__thiscall*)(void*)>(iv, 1)(iv);        // GetSimable
                if (!sim) continue;
                float pos[2], dir[2];
                ((void(__cdecl*)(float*, float*, void*))0x579840)(pos, dir, sim);
                void* icon = *(void**)((uint8_t*)minimap + 0xF0 + slot * 4);
                if (!icon) continue;
                ((void(__thiscall*)(void*, float*, float*, void*, bool))0x5675D0)(minimap, pos, dir, icon, list == 7);
                int xk = 0; for (int k = 1; k < MAX_PLAYERS; ++k) if (g_xg[k].iv == iv) xk = k;
                PaintSlot(slot, icon, IsFriendVehicle(iv), xk ? ExtraColor(xk) : 0);
                if (g_coopLinked && (xk || IsFriendVehicle(iv)))
                    AddBlipTag(slot, icon, xk ? xk : Net::PrimarySlot(), xk ? ExtraColor(xk) : Game::PeerBlipColor());
                ++slot;
            }
        }
        // the other player's car, wherever the game keeps it (spawned car, or a racer in a race)
        bool ghostDrawn = false;
        {
            void** b = nullptr;
            int n7 = ListSize(7, &b);
            for (int i = 0; i < n7; ++i) {
                void* v = ListGet(7, i);
                if (v == g_ghost || v == g_debugFriend) ghostDrawn = true;
            }
            if (ListContains(VL_AIRACERS, g_ghost) || ListContains(VL_AIRACERS, g_debugFriend)) ghostDrawn = true;
            static int lastN7 = -1; static void* lastGhost = nullptr; static bool lastDrawn = false;
            if (n7 != lastN7 || g_ghost != lastGhost || ghostDrawn != lastDrawn) {   // on a change only
                lastN7 = n7; lastGhost = g_ghost; lastDrawn = ghostDrawn;
                LOG("Minimap: remote list %d car(s), ghost %p %s", n7, g_ghost, ghostDrawn ? "in a drawn list" : "drawn directly");
            }
        }
        void* friendIv = IsVehicle(g_ghost) ? g_ghost : g_debugFriend;
        if (!ghostDrawn && slot < 8 && IsVehicle(friendIv) && ListContains(-1, friendIv)) {
            void* sim = VCall<void* (__thiscall*)(void*)>(friendIv, 1)(friendIv);
            void* icon = *(void**)((uint8_t*)minimap + 0xF0 + slot * 4);
            if (sim && icon) {
                float pos[2], dir[2];
                ((void(__cdecl*)(float*, float*, void*))0x579840)(pos, dir, sim);
                ((void(__thiscall*)(void*, float*, float*, void*, bool))0x5675D0)(minimap, pos, dir, icon, true);
                PaintSlot(slot, icon, true);
                if (g_coopLinked) AddBlipTag(slot, icon, Net::PrimarySlot(), Game::PeerBlipColor());
                ++slot;
            }
        }
        for (; slot < 8; ++slot) {
            void* icon = *(void**)((uint8_t*)minimap + 0xF0 + slot * 4);
            if (icon) ((void(__cdecl*)(void*))0x514C70)(icon);
        }
        PaintLocalPlayer(minimap);   // again after racer icons, in case a later draw reset the colour
        Overlay::SetHudTags(Overlay::TagsMinimap, g_blipTags, g_blipTagN);
    }
}

// Test command 'icons': logs every minimap icon drawn in the next second (position, pinned to the edge,
// call site), e.g. to find the GPS target of a story drive. The call sites of Minimap::DrawIcon are
// patched on first use only.
namespace {
    constexpr uintptr_t kDrawIconSites[] = { 0x56787A, 0x579FA7, 0x579FC1, 0x57A012, 0x57A19C, 0x57A260, 0x57A2D4, 0x594EF4 };
    DWORD g_iconsUntil = 0;
    template <int I>
    void __fastcall hk_DrawIconLog(void* mm, void*, float* pos, float* dir, void* icon, bool pin) {
        if (GetTickCount() < g_iconsUntil && pos)
            LOG("Icons: site %06X icon %p pos %.1f %.1f pin %d", (unsigned)kDrawIconSites[I], icon, pos[0], pos[1], (int)pin);
        ((void(__thiscall*)(void*, float*, float*, void*, bool))0x5675D0)(mm, pos, dir, icon, pin);
    }
}
std::string Game::DebugIcons() {
    static bool installed = false, ok = true;
    if (!installed) {
        installed = true;
        void* const hooks[] = { (void*)&hk_DrawIconLog<0>, (void*)&hk_DrawIconLog<1>, (void*)&hk_DrawIconLog<2>, (void*)&hk_DrawIconLog<3>,
                                (void*)&hk_DrawIconLog<4>, (void*)&hk_DrawIconLog<5>, (void*)&hk_DrawIconLog<6>, (void*)&hk_DrawIconLog<7> };
        for (int i = 0; i < 8; ++i) ok &= PatchCallChecked(kDrawIconSites[i], 0x5675D0, hooks[i]);
    }
    g_iconsUntil = GetTickCount() + 1000;
    return ok ? "logging minimap icons for 1 s" : "logging minimap icons for 1 s (some call sites didn't match)";
}

bool Game::InstallMinimapHook() {
    bool ok = PatchCallChecked(MinimapRacersCall, MinimapRacersFn, (void*)&hk_MinimapRacers);
    LOG("Minimap: remote-player icons %s", ok ? "hooked" : "NOT hooked (call site mismatch)");
    return ok;
}
