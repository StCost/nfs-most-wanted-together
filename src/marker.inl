// Included from game.cpp (after hud.inl).
// ---------------------------------------------------------------------------
// Player markers ([UI] FriendMarker): the game's thin chevron (texture ARROW_SKINNIER, in GLOBALB.BUN,
// always loaded) in the partner's paint colour (3+ players: the others' in their map colours), see-through,
// over their car - or at the edge of the screen pointing at them when they're off screen or behind.
// overlay.cpp draws them; this projects.
//  GetTextureInfo(hash, 0, 0)   0x503400 cdecl -> TextureInfo* (+0x24 name hash, +0 PlatInfo*,
//                                PlatInfo +0x18 = IDirect3DTexture9*: TextureInfoPlatInterface::Lock 0x6BED80)
//  eViews[EVIEW_PLAYER1]        0x919650: +0 PlatInfo* (view-projection 4x4 at +0x80, row vectors - what
//                                eViewPlatInterface::GetScreenPosition 0x6BE940 multiplies by), +8 Active
//  Render space = (game.z, -game.x, game.y) (inverse of ReadCamera's swizzle in traffic.inl).
// ---------------------------------------------------------------------------
namespace {
    constexpr uint32_t kChevronHash = 0x1A6D3D2C;      // "ARROW_SKINNIER" (FEng-style hash, h*33+c from ~0)
    constexpr float kMarkerHeight = 1.2f;              // over the car's centre, metres

    void* ChevronTexture() {
        void* ti = ((void*(__cdecl*)(uint32_t, int, int))0x503400)(kChevronHash, 0, 0);
        uint32_t nameHash = 0; void* plat = nullptr; void* tex = nullptr; void* vt = nullptr;
        if (!ti || !Mem::Read((uintptr_t)ti + 0x24, nameHash) || nameHash != kChevronHash) return nullptr;
        if (!Mem::Read((uintptr_t)ti, plat) || !plat || !Mem::Read((uintptr_t)plat + 0x18, tex) || !tex) return nullptr;
        if (!Mem::Read((uintptr_t)tex, vt) || !Mem::IsReadable(vt, 4)) return nullptr;
        return tex;
    }

    // a chevron over the car at gp, seen from our camera (M): false = none (right next to us)
    bool PlaceMarker(const float* gp, const float* M, uint32_t color, bool& closeBy, Overlay::Marker& m) {
        float camDist = -1.f;                                           // unknown: no hiding up close
        if (void* lrb = RigidBodyOf(LocalVehicle())) {
            if (const float* lp = RB_GetVec(lrb, RB_GetPosition)) {
                float dx = gp[0] - lp[0], dy = gp[1] - lp[1], dz = gp[2] - lp[2];
                camDist = sqrtf(dx * dx + dy * dy + dz * dz);
            }
        }
        closeBy = camDist >= 0.f && camDist < (closeBy ? 8.f : 5.f);   // on top of each other (e.g. the same spawn): none
        if (closeBy) return false;
        m.scale = NetUtil::MarkerScale(camDist < 0.f ? 0.f : camDist);
        m.color = color;
        m.tex = ChevronTexture();
        m.place = NetUtil::ProjectMarker(M, gp, kMarkerHeight);
        m.show = true;
        return true;
    }

    // why no markers at all now (nullptr = they may show); M = the camera's view-projection
    const char* MarkerGate(bool linked, float* M) {
        if (!g_cfg.friendMarker) return "FriendMarker=0";
        if (!linked || !g_coopLinked) return "not linked";
        if (Game::GameFlowState() != 6 || !LocalVehicle()) return "not in the world";
        if (NisActive()) return "a cutscene";
        if (g_sp.localBusted) return "we are busted";
        if (g_hudHidden) return "the HUD is hidden (F1)";
        if (!FEScreens::IsPushed("HUD_SingleRace.fng") && !FEScreens::IsPushed("HUD.fng")) return "no HUD";
        if (FEScreens::InGameMenuOpen()) return "a menu is open";
        uint8_t active = 0; uintptr_t plat = 0;
        if (!Mem::Read(0x919658, active) || !active || !Mem::Read(0x919650, plat) || !plat ||
            !Mem::SafeRead((void*)(plat + 0x80), M, 16 * sizeof(float)) || !NetUtil::FiniteWithin(M, 16, 1e7f)) return "no camera";
        return nullptr;
    }

    // the partner's marker (its paint colour) into m[primary slot], each other player's (its map colour) into m[k]
    const char* MarkerTickImpl(bool linked, Overlay::Marker* m) {
        float M[16];
        if (const char* why = MarkerGate(linked, M)) return why;
        for (int k = 0; k < MAX_PLAYERS; ++k) {                         // 3+ players: the others too
            static bool closeBy[MAX_PLAYERS] = {};
            void* xrb = k != Net::PrimarySlot() && g_xg[k].iv ? RigidBodyOf(g_xg[k].iv) : nullptr;
            const float* xp = xrb ? RB_GetVec(xrb, RB_GetPosition) : nullptr;
            if (xp && NetUtil::FiniteWithin(xp, 3, NetUtil::MAX_POS)) PlaceMarker(xp, M, ExtraColor(k), closeBy[k], m[k]);
        }
        void* grb = RigidBodyOf(g_ghost);
        const float* gp = grb ? RB_GetVec(grb, RB_GetPosition) : nullptr;
        if (!gp || !NetUtil::FiniteWithin(gp, 3, NetUtil::MAX_POS)) return "no car of theirs";
        static bool closeBy = false;
        if (!PlaceMarker(gp, M, Game::PeerBlipColor(), closeBy, m[Net::PrimarySlot()])) return "right next to us";
        return nullptr;
    }
}

static const char* MarkerTickSafe(bool linked, Overlay::Marker* m) {
    __try { return MarkerTickImpl(linked, m); } __except (EXCEPTION_EXECUTE_HANDLER) { return "exception"; }
}

void Game::MarkerTick(bool linked) {
    static const char* lastWhy = "-";
    Overlay::Marker m[MAX_PLAYERS];
    const char* why = g_ok ? MarkerTickSafe(linked, m) : "game not hooked";
    if (why) m[Net::PrimarySlot()] = Overlay::Marker{};
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        if (m[k].show) strncpy_s(m[k].tag, SlotTag(k), 3);        // [UI] NameTags
        Overlay::SetMarker(m[k], k);
    }
    bool others = false;                // 3+ players: the others' chevrons can show without the partner's
    for (int k = 0; k < MAX_PLAYERS; ++k) if (k != Net::PrimarySlot() && m[k].show) others = true;
    const char* w = why ? why : "";
    if (strcmp(w, lastWhy)) {
        if (!why) LOG("Marker: shown (chevron texture %s)", m[Net::PrimarySlot()].tex ? "found" : "missing - a drawn one");
        else if (others) LOG("Marker: no chevron for %s - %s", PlayerLogName(Net::PrimarySlot()).c_str(), why);
        else if (!*lastWhy) LOG("Marker: hidden - %s", why);
        lastWhy = w;                   // (the reasons are string literals)
    }
}
