// Included from game.cpp (after follow.inl).
// ---------------------------------------------------------------------------
// Rival races together: one more AI racer on the rival's side
//  A Blacklist rival race has one opponent, the rival. When both players race it together, both
//  games add one more AI racer (the "helper"): one more car to beat. It drives with the game's normal
//  racing AI (the same character the game uses for quick-race rivals, "character_smart") and the
//  catch-up of a normal racer, not the rival's.
//  All verified in the exe:
//   InitRacers 0x61DBE0 adds the racers: count = 1 - humans + GRaceParameters::GetNumOpponents
//   (0x5FACD0, called at 0x61DCB7; the event's "Opponents" attribute 0x5839FA1A), and for each i
//   GetOpponent(i) (0x5FD2D0, called at 0x61DCC8; thiscall, ret 4) gives the driver record that
//   AddRacer 0x601F90 puts into the next GRacerInfo slot (GRaceStatus+0x18 + n*0x194, n at +0x1958,
//   room for 16). The cars are built after that, one per racer slot, so the helper gets a car and a
//   grid slot like any racer. The race script reads the racer count after InitRacers, so its per-racer
//   tables include the helper. The other GetNumOpponents callers (0x426CA6, 0x431533: "> 0" tests;
//   0x611902: knockout) are left alone.
//   Outside a career, GetOpponent of a rival race returns 0x5E1880(0x4549B0("character_smart")) for
//   every index; the helper gets that driver in every mode.
//   AddRacer names a career rival race's racers after the rival (0x600730, called at 0x601FC7): the
//   helper keeps the usual AI name instead.
//   AI skill 0x5FF990 (called once, at 0x429644, per AI racer with its GRacerInfo) raises the floor of
//   every racer in a rival race (IsBossRace 0x5FBD90 at 0x5FFA2E): for the helper that test says "no",
//   so it paces itself like a racer in a normal career race.
//  Both games add the helper when they are linked (or [Debug] BossHelperSolo), so the racer lists
//  match. The game that joins builds the starter's helper from its roster (the entry marked as the helper,
//  else entry = opponent count). The helper always gets a full parts record of its model (with none it
//  had only its wheels, no body): see CoopRace::ChooseHelperCar. The client's racers follow the host's
//  by racer slot and role (traffic.inl), so a rival and a helper of the same model can't swap.
// ---------------------------------------------------------------------------
namespace {
    constexpr uintptr_t NumOppCall = 0x61DCB7, NumOppFn = 0x5FACD0;
    constexpr uintptr_t GetOppCall = 0x61DCC8, GetOppFn = 0x5FD2D0;
    constexpr uintptr_t RivalNameCall = 0x601FC7, RivalNameFn = 0x600730;
    constexpr uintptr_t SkillCall = 0x429644, SkillFn = 0x5FF990;
    constexpr uintptr_t SkillBossCall = 0x5FFA2E, IsBossRaceFn = 0x5FBD90;
    void* g_skillRacer = nullptr;      // the GRacerInfo whose skill 0x5FF990 is working out

    char* RaceStatusPtr() { char* rs = nullptr; Mem::Read(0x91E000, rs); return rs; }
    bool IsHelperRacer(void* ri) {
        char* rs = RaceStatusPtr();
        if (!ri || !rs || !g_helperOn) return false;
        for (int h = 0; h < g_helperN && h < MAX_PLAYERS; ++h)
            if (g_helperSlots[h] >= 0 && ri == rs + 0x18 + g_helperSlots[h] * 0x194) return true;
        return false;
    }
    bool IsExtraRacerInfo(void* ri) {
        char* rs = RaceStatusPtr();
        if (!ri || !rs) return false;
        for (int k = 0; k < MAX_PLAYERS; ++k) if (g_xRacerSlot[k] >= 0 && ri == rs + 0x18 + g_xRacerSlot[k] * 0x194) return true;
        return false;
    }
    bool IsPartnerRacer(void* ri) {
        char* rs = RaceStatusPtr();
        return ri && rs && g_partnerOn && g_partnerSlot >= 0 && ri == rs + 0x18 + g_partnerSlot * 0x194;
    }

    bool PrologueEvent(void* parms) {
        const char* id = ((const char*(__thiscall*)(void*))0x5FBA70)(parms);
        return id && Mem::IsReadable(id, 4) && Prologue::IsPrologueEvent(id);
    }
    // The car skin slots a race of this event may fill: 16 only when every game has them (each sends its
    // count with its car state); the game that starts the event decides and the others follow (it comes with
    // the event), so every game builds the same racer list. Else the game's 12, as before. With them comes
    // how many racer cars the smallest car-model pool of all games holds (each sends it too), so the more AI
    // racers stop there: no AI racer is added that a pool would refuse.
    int EventMoreAiDecide(uint32_t hash) {
        int more = hash ? Net::EventMoreAi(hash) : -1;
        if (more >= 0) return more;
        bool all = g_skinSlots >= Opponents::kSkinSlots;
        int cars = RacerCarsHere();
        if (cars < 1) all = false;
        auto take = [&](const Net::Snapshot& s) {
            if (!(s.valid && s.s.skinSlots >= Opponents::kSkinSlots && s.s.racerCars > 0)) all = false;
            else if (s.s.racerCars < cars) cars = s.s.racerCars;
        };
        if (all && Net::Stats().connected) take(Net::Latest());
        for (int k = 1; all && k < MAX_PLAYERS; ++k) if (Net::ExtraConnected(k)) take(Net::ExtraLatest(k));
        more = all ? cars : 0;
        if (hash) Net::SetEventMoreAi(hash, more);
        if (all) LOG("Race: car skin slots for this event: 16 (every game has 16), up to %d racer cars (the smallest car model pool)", cars);
        else LOG("Race: car skin slots for this event: 12 (not every game has 16 and a car pool count)");
        return more;
    }
    int SharedSkinSlots(uint32_t hash) {
        return EventMoreAiDecide(hash) && g_skinSlots >= Opponents::kSkinSlots ? Opponents::kSkinSlots : Opponents::kGameSkinSlots;
    }
    // the racer cars a race of this event may have (more AI racers stop there; 16 without more AI racers)
    int SharedRacerCars(uint32_t hash) {
        int more = EventMoreAiDecide(hash);
        return more > 0 ? more : Opponents::kMaxRacers;
    }
    int BossNumOpponents(void* parms, int n) {
        g_helperOn = false; g_helperOpp = -1; g_helperSlot = -1; g_helperN = 0; g_bossRacerBuilds = 0; g_helperPeerRoster = false;
        for (int h = 0; h < MAX_PLAYERS; ++h) g_helperSlots[h] = -1;
        g_partnerOn = false; g_partnerOpp = -1; g_partnerSlot = -1;
        g_bossRaceOn = false; g_bossRivalKey = 0; g_bossRivalHasRec = false;
        __try {
            if (parms) g_bossRaceOn = ((bool(__thiscall*)(void*))IsBossRaceFn)(parms);
            bool linked = Net::Stats().connected && g_coopLinked;
            bool helper = g_cfg.bossHelper, partner = g_cfg.partnerInRivalRaces && linked && g_cfg.ghostEnabled && Net::PeerCar();
            if (!(helper || partner) || !parms || n < 1 || !(linked || g_cfg.bossHelperSolo)) return n;
            if (!g_bossRaceOn) return n;
            if (PrologueEvent(parms)) return n;   // never in the prologue's scripted races
            char* rs = RaceStatusPtr();
            int have = 0;
            // one helper for each player but one, so the rival's side has as many cars as the players
            // (the players come first: a rival race composites 14 car skins, us, the rival and every player
            // included - its intro shows 2 more cars)
            int players = linked ? Net::PlayerCount() : 1;
            int helpers = helper ? (players > 2 ? players - 1 : 1) : 0;
            int ss = SharedSkinSlots(EventHashOf(parms));
            if (helpers > ss - 2 - n - players) helpers = ss - 2 - n - players;
            if (helpers < 0) helpers = 0;
            if (helper && helpers < 1) helpers = 1;
            if (!rs || !Mem::Read((uintptr_t)rs + 0x1958, have) || have < 0) return n;
            while (helpers > 1 && have + n + helpers + (partner ? 1 : 0) > 16) --helpers;
            int extra = helpers + (partner ? 1 : 0);
            if (have + n + extra > 16) return n;
            int next = n;
            if (helpers) { g_helperOn = true; g_helperOpp = next; g_helperN = helpers; next += helpers; }
            // the partner's slot must be built as their car in this load too (the rival's next race may come
            // without a world load, and the "replaced once per load" flag would turn the slot into a free AI racer)
            if (partner) { g_partnerOn = true; g_partnerOpp = next++; g_racerReplacedThisLoad = false; g_replacedRacer = nullptr; }
            LOG("Race: rival race together - %d opponent(s) + %d helper racer(s)%s", n, helpers, partner ? " + the other player's racer slot" : "");
            return n + extra;
        } __except (EXCEPTION_EXECUTE_HANDLER) { g_helperOn = false; return n; }
    }
    // The event's AI opponents stay (3+ players that don't fit: the last ones make room, the same in every
    // game). The players' racers are added after them (and after a rival race's helper / partner slots),
    // and with more players than AI opponents more AI racers come last (as many AI as players: 8 players
    // race 8 AI; built as models the event's AI already loaded, hk_VehicleConstruct; the game that joins
    // builds the starter's from its roster) - the players' racers first, should the car memory run out.
    // so every game keeps the same AI racers on the same slots. First the
    // partner's (2+ players; built as their car by hk_VehicleConstruct), then one for each other player in
    // Net slot order (3+; every game gives the same opponent indexes to the same number of players).
    // At most 16 racers and 16 composited car skins (us included; a rival race's intro shows 2 more cars).
    // Any player may start the race: the host passes it on to everyone (event.inl), and every game adds the
    // same players' slots.
    int __fastcall hk_NumOpponents(void* parms, void*) {
        int n = ((int(__thiscall*)(void*))NumOppFn)(parms);
        int total = BossNumOpponents(parms, n);
        g_racerBuilds = 0; g_xOppFirst = -1; g_xOppN = 0; g_peerOpp = -1; g_xAiFirst = -1; g_xAiN = 0; g_xAiSrcN = 0;
        {   // the cars without a car stay known for the event (a restart may build no cars), until it changes
            uint32_t evh = parms ? EventHashOf(parms) : 0;
            if (evh != g_carlessEvent) { g_carlessEvent = evh; g_carlessSlots = 0; }
            g_carlessSent = 0; g_dropRemote = 0;   // the others tell theirs again for this build (every 3 s while racing)
            g_replacedOpp = -1;
        }
        g_oppSlotBase = -1;
        auto withMoreAi = [](int end) {   // the more AI racers after everyone else
            if (g_xAiN <= 0) return end;
            g_xAiFirst = end;
            LOG("Race: %d more AI racer(s) as many AI as players (opponents %d..%d, after the players' racers)", g_xAiN, end, end + g_xAiN - 1);
            return end + g_xAiN;
        };
        for (int k = 0; k < MAX_PLAYERS; ++k) { g_xRacerSlot[k] = -1; if (g_xRacerIv[k]) ForgetCar(g_xRacerIv[k]); g_xRacerIv[k] = nullptr; }
        __try {
            bool linked = Net::Stats().connected && g_coopLinked;
            if (!parms || n < 1 || !linked || PrologueEvent(parms)) return total;
            char* rs = RaceStatusPtr();
            int have = 0;
            if (!rs || !Mem::Read((uintptr_t)rs + 0x1958, have) || have < 0) return total;
            g_oppSlotBase = have;
            int ss = SharedSkinSlots(EventHashOf(parms));
            int room = Opponents::kMaxRacers - have - total, skins = (g_bossRaceOn ? ss - 2 : ss) - 1 - total;
            if (room > skins) room = skins;
            int added = 0;
            bool partnerWants = !g_partnerOn && g_cfg.ghostEnabled && Net::PeerCar() && !BossRaceStarting() && !PrologueRaceStarting();
            // 3+ players that don't fit: the last AI opponents make room (not in a rival race: that one is the rival).
            // The count of players comes with the event (Net::EventPlayers), so every game leaves out the same AI.
            if (!g_bossRaceOn && total == n) {
                uint32_t hash = EventHashOf(parms);
                int players = Net::EventPlayers(hash);
                if (players < 0) players = Net::PlayerCount() - 1;
                Net::SetEventPlayers(hash, players);     // (a restart of it leaves out the same)
                int drop = players >= 2 ? Opponents::AiOpponentsToDrop(have, n, players, ss) : 0;
                if (drop) {
                    total -= drop; room += drop;
                    LOG("Race: %d of the event's %d AI opponent(s) left out to make room for the players", drop, n);
                }
                int cars = SharedRacerCars(hash);
                int extra = (drop || players < 1) ? 0 : Opponents::ExtraAiOpponents(have, n, players, TestMinAi(), ss, cars);
                if (extra) {
                    g_xAiN = extra; g_xAiSrcN = total; room -= extra;
                    LOG("Race: %d more AI racer(s) for %d players, after the event's %d and the players' racers (%d racer cars at most: car model pool)", extra, players + 1, n, cars);
                } else if (!drop && players >= 1 && Opponents::ExtraAiOpponents(have, n, players, TestMinAi(), ss) > 0)
                    LOG("Race: no more AI racers - the car model pool holds %d racer cars", cars);
            }
            // the partner's racer (a rival race has its own slot for them: BossNumOpponents)
            if (room > 0 && partnerWants) {
                g_peerOpp = total; ++added;
                LOG("Race: the other player's racer = opponent %d, after the event's %d", g_peerOpp, total);
            }
            if (Net::PlayerCount() < 3) return withMoreAi(total + added);
            int m = 0, want = 0;
            for (int k = 1; k < MAX_PLAYERS; ++k) {
                if (!Net::ExtraConnected(k) || !Net::ExtraCar(k)) continue;
                ++want;
                if (m < room - added) g_xOppPlayer[m++] = k;
            }
            if (!m) { if (want) LOG("Race: no racer slot free for the %d other player(s)", want); return withMoreAi(total + added); }
            g_xOppFirst = total + added; g_xOppN = m;
            LOG("Race: %d racer slot(s) for the other players (opponents %d..%d%s)", m, g_xOppFirst,
                g_xOppFirst + m - 1, want > m ? ", the rest don't fit" : "");
            if (have + g_xOppFirst + m > 4)   // the HUD's standings list has 4 rows (InstallStandingsRows)
                LOG("Race: %d racers - the standings list shows %s", have + g_xOppFirst + m,
                    g_standingsRows ? "the leader and the places around ours" : "places 1-4");
            return withMoreAi(total + added + m);
        } __except (EXCEPTION_EXECUTE_HANDLER) { g_xOppN = 0; g_peerOpp = -1; g_xAiN = 0; g_xAiFirst = -1; return total; }
    }
    void* __fastcall hk_GetOpponent(void* parms, void*, int i) {
        bool isHelper = g_helperOn && i >= g_helperOpp && i < g_helperOpp + g_helperN, isPartner = (g_partnerOn && i == g_partnerOpp) || (g_peerOpp >= 0 && i == g_peerOpp);
        int xk = (g_xOppN > 0 && i >= g_xOppFirst && i < g_xOppFirst + g_xOppN) ? g_xOppPlayer[i - g_xOppFirst] : -1;
        if (g_xAiN > 0 && i >= g_xAiFirst && i < g_xAiFirst + g_xAiN) {   // one more AI racer (none in the event's list)
            int slot = -1; char* rs = RaceStatusPtr();
            if (rs) Mem::Read((uintptr_t)rs + 0x1958, slot);
            uint32_t ph = ((uint32_t(__cdecl*)(const char*))0x4549B0)("character_smart");
            LOG("Race: more AI racer %d = opponent %d, racer slot %d", i - g_xAiFirst + 1, i, slot);
            return ((void*(__cdecl*)(uint32_t))0x5E1880)(ph);
        }
        if (!isHelper && !isPartner && xk < 0) return ((void*(__thiscall*)(void*, int))GetOppFn)(parms, i);
        char* rs = RaceStatusPtr();
        int slot = -1;
        if (rs) Mem::Read((uintptr_t)rs + 0x1958, slot);   // AddRacer puts it into this slot next
        if (xk >= 0) {
            g_xRacerSlot[xk] = slot;
            uint32_t ph = ((uint32_t(__cdecl*)(const char*))0x4549B0)("character_smart");
            LOG("Race: racer of player %d = opponent %d, racer slot %d", xk, i, slot);
            return ((void*(__cdecl*)(uint32_t))0x5E1880)(ph);
        }
        if (isPartner) {
            if (g_partnerOn) g_partnerSlot = slot;
            uint32_t ph = ((uint32_t(__cdecl*)(const char*))0x4549B0)("character_smart");
            void* pd = ((void*(__cdecl*)(uint32_t))0x5E1880)(ph);
            LOG("Race: the other player's racer = opponent %d, racer slot %d", i, slot);
            return pd;   // a racer record; the car is built as theirs (vehicle factory) and its AI is switched off
        }
        int nth = i - g_helperOpp;
        if (nth >= 0 && nth < MAX_PLAYERS) g_helperSlots[nth] = slot;
        if (nth == 0) g_helperSlot = slot;
        uint32_t h = ((uint32_t(__cdecl*)(const char*))0x4549B0)("character_smart");
        void* drv = ((void*(__cdecl*)(uint32_t))0x5E1880)(h);
        LOG("Race: helper racer %d = opponent %d, racer slot %d, driver %p", nth + 1, i, slot, drv);
        return drv;
    }
    bool __fastcall hk_RivalName(void* ri, void*) {
        if (IsHelperRacer(ri) || IsPartnerRacer(ri) || IsExtraRacerInfo(ri)) return false;   // the usual name (the other player's is set later), not the rival's
        return ((bool(__thiscall*)(void*))RivalNameFn)(ri);
    }
    bool __fastcall hk_RacerSkill(void* rs, void*, void* ri, void* a, void* b, void* c, uint32_t d) {
        g_skillRacer = ri;
        bool r = ((bool(__thiscall*)(void*, void*, void*, void*, void*, uint32_t))SkillFn)(rs, ri, a, b, c, d);
        g_skillRacer = nullptr;
        return r;
    }
    bool __fastcall hk_SkillIsBossRace(void* parms, void*) {
        if (g_skillRacer && IsHelperRacer(g_skillRacer)) return false;   // a normal racer's catch-up
        return ((bool(__thiscall*)(void*))IsBossRaceFn)(parms);
    }

    // ---- the helper's spot on the start line ----
    // A rival race's grid has slots for its own two cars; the game put the helper (racer slot 2) well ahead
    // of everyone (reported: "too far forward, while we all got behind"). The race script saves every car's
    // spot (Lua SaveStartPositions 0x604E90, registered at 0x61EA13) before the intro and puts them back
    // after it (RestoreStartPositions 0x60AA50 -> 0x5E96D0 from GRacerInfo +0x170): right before that save
    // a helper that stands ahead of our row goes to a free slot of the grid behind us instead.
    constexpr uintptr_t SaveStartReg = 0x61EA13, SaveStartFn = 0x604E90;
    void FixHelperGridSpot(int nth);
    void FixHelperGridSpots() {
        for (int h = 0; h < g_helperN && h < MAX_PLAYERS; ++h) FixHelperGridSpot(h);
    }
    void FixHelperGridSpot(int nth) {
        if (!g_helperOn || g_helperSlots[nth] < 0) return;
        void* me = LocalVehicle();
        void* lrb = RigidBodyOf(me);
        char* rs = RaceStatusPtr();
        if (!lrb || !rs) return;
        void* helperRi = rs + 0x18 + g_helperSlots[nth] * 0x194;
        void* helper = nullptr;
        void** b = nullptr;
        for (int i = 0, total = ListSize(VL_ALL, &b); i < total && !helper; ++i) {
            void* iv = ListGet(VL_ALL, i);
            if (iv && iv != me && IsVehicle(iv) && RacerInfoOf(iv) == helperRi) helper = iv;
        }
        if (nth == 0) { char cars[512]; GridCarsText(lrb, cars, sizeof(cars)); LOG("Race: start grid before the intro (m ahead/right of us): %s", cars); }
        void* hrb = helper ? RigidBodyOf(helper) : nullptr;
        if (!hrb) { LOG("Race: the helper racer has no car yet - its start spot stays the game's"); return; }
        float f[3];
        VCall<void(__thiscall*)(void*, float*)>(lrb, 13 /*GetForwardVector*/)(lrb, f);
        const float* p = RB_GetVec(lrb, RB_GetPosition);
        const float* h = RB_GetVec(hrb, RB_GetPosition);
        float fl = sqrtf(f[0] * f[0] + f[2] * f[2]);
        if (!(fl > 0.1f)) return;
        float fx = f[0] / fl, fz = f[2] / fl, rx = fz, rz = -fx;
        float hAlong = (h[0] - p[0]) * fx + (h[2] - p[2]) * fz, hSide = (h[0] - p[0]) * rx + (h[2] - p[2]) * rz;
        if (hAlong <= 3.f && fabsf(h[1] - p[1]) < 4.f) {
            LOG("Race: the helper racer starts %.1f m ahead / %.1f m right of us - in our grid, kept", hAlong, hSide);
            return;
        }
        // the grid around us without the helper (the other player's racer counts: it has a slot)
        CoopRace::GridCar gc[24]; int n = 0;
        for (int i = 0, total = ListSize(VL_ALL, &b); i < total && n < 24; ++i) {
            void* iv = ListGet(VL_ALL, i);
            if (!iv || iv == me || iv == helper || !IsVehicle(iv)) continue;
            void* orb = RigidBodyOf(iv);
            const float* q = orb ? RB_GetVec(orb, RB_GetPosition) : nullptr;
            if (!q) continue;
            float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
            if (fabsf(dy) > 4.f || dx * dx + dz * dz > 40.f * 40.f) continue;
            gc[n].along = dx * fx + dz * fz; gc[n].side = dx * rx + dz * rz; ++n;
        }
        float along = 0.f, side = 0.f;
        bool found = CoopRace::GridSlotFor(gc, n, along, side);
        float to[3] = { p[0] + fx * along + rx * side, p[1] + 0.05f, p[2] + fz * along + rz * side }, zero[3] = { 0, 0, 0 };
        RB_SetVec(hrb, RB_SetPosition, to);
        RB_SetVec(hrb, RB_SetOrientationQuat, RB_GetVec(lrb, RB_GetOrientation));   // grid slots face the same way
        RB_SetVec(hrb, RB_SetLinearVelocity, zero); RB_SetVec(hrb, RB_SetAngularVelocity, zero);
        LOG("Race: the helper racer stood %.1f m ahead / %.1f m right of us - moved to %s %.1f m %s, %.1f m %s of us",
            hAlong, hSide, found ? "a free grid slot" : "behind us (no free slot read)",
            fabsf(along), along < 0 ? "behind" : "ahead", fabsf(side), side < 0 ? "left" : "right");
    }
    void __cdecl hk_SaveStartPositions() {
        __try { FixHelperGridSpots(); } __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Race: exception moving the helper to the grid"); }
        ((void(__cdecl*)())SaveStartFn)();
    }
}

// The game composites a racer's paint and vinyls into one of 4 skin slots (DUMMY_SKIN1..4, picked from a
// bit mask at 0x75D2A0; slots 5..12 are only used in its pre-composited mode). A race with every AI racer
// and every player needs more: 16 (8 players + 8 AI). The free-slot mask (0x903690, starts 0xFFF) gets
// bits 13..16 too; the game ships DUMMY_SKIN1..12 only, so 13..16 are copies made at run time (below).
// Slots 5..12 hold smaller textures: the compositor
// (0x73B010) caches the pixel indexes of the paint regions from the first texture it saw (table 0x9AF288,
// counts 0x9B0A1C, flag 0x9B0A18) and writing them into a smaller one went past it (crash). A texture of
// other dimensions gets its own indexes for that one composite; the cached ones are put back after.
namespace {
    constexpr uintptr_t CompositeFn = 0x73B010, CompositeCall = 0x74999C;
    constexpr uintptr_t SkinIdxTable = 0x9AF288, SkinIdxCounts = 0x9B0A1C, SkinIdxBuilt = 0x9B0A18;
    int g_skinW = 0, g_skinH = 0;        // the dimensions the cached indexes belong to
    int __cdecl hk_CompositeSkin(void* job) {
        auto fn = (int(__cdecl*)(void*))CompositeFn;
        int w = -1, h = -1;
        __try {
            char* tex = job ? *(char**)job : nullptr;
            if (tex) { w = *(uint16_t*)(tex + 0x44); h = *(uint16_t*)(tex + 0x46); }
        } __except (EXCEPTION_EXECUTE_HANDLER) { w = -1; }
        int& built = *(int*)SkinIdxBuilt;
        if (w < 0) return fn(job);
        if (!built) { int r = fn(job); if (built) { g_skinW = w; g_skinH = h; } return r; }
        if (w == g_skinW && h == g_skinH) return fn(job);
        static uint8_t tab[SkinIdxCounts - SkinIdxTable], cnt[0x10];
        int was = built;
        memcpy(tab, (void*)SkinIdxTable, sizeof(tab)); memcpy(cnt, (void*)SkinIdxCounts, sizeof(cnt));
        memset((void*)SkinIdxCounts, 0, sizeof(cnt)); built = 0;
        int r = fn(job);
        memcpy((void*)SkinIdxTable, tab, sizeof(tab)); memcpy((void*)SkinIdxCounts, cnt, sizeof(cnt)); built = was;
        static int logged = 0;
        if (logged++ < 4) LOG("Race: car skin %dx%d composited with its own paint indexes (cached ones are %dx%d)", w, h, g_skinW, g_skinH);
        return r;
    }
}
// Rim paint of the racers in skin slots 5..16. CompositeRim 0x7535E0 paints a racer's rim into DUMMY_WHEEL<slot>,
// but the game ships only DUMMY_WHEEL1..4 (CARS\TEXTURES.BIN): a car in slots 5..16 (raised above) had no rim
// texture to paint and drew the raw rim template - bare discs (with 3 AI racers the partner's racer got slot 5).
// Likewise DUMMY_SKIN13..16 (the game ships 1..12): a copy of DUMMY_SKIN1 (the size of slots 1..4).
// GetTextureInfo 0x503400 asks an empty stub 0x6CB320 (called at 0x503498) for a name no loaded pack has; we
// answer there with a copy of DUMMY_WHEEL1 / DUMMY_SKIN1 under the missing name, made once per slot and kept:
//  TextureInfo (0x7C; +0 PlatInfo*, +0x0C name[24], +0x24 hash, +0x44/+0x46 w/h, +0x4A bits) and its own
//  PlatInfo (+0/+4 list node, +0x14 D3DFORMAT, +0x18 IDirect3DTexture9*; see CreateD3DTexture 0x6DDD90) with
//  its own managed D3D texture of the same size, format and levels, pixels copied. The compositor writes the
//  rim through LockRect of that texture (0x73B470 -> LockImage 0x6BED80), so DUMMY_WHEEL1 itself is untouched.
namespace {
    constexpr uintptr_t TexStubCall = 0x503498, TexStubFn = 0x6CB320, GetTextureInfoFn = 0x503400;
    constexpr size_t kTexInfoSize = 0x7C, kPlatInfoCopy = 0x20, kPlatInfoSize = 0x40;
    // GetTextureInfo runs on the game's main thread only (car loads and the render), so no lock here.
    // [0] rims (DUMMY_WHEEL5..16), [1] skins (DUMMY_SKIN13..16), by slot
    void* g_extraTex[2][Paint::kSkinSlots + 1] = {};
    int g_extraTexTries[2][Paint::kSkinSlots + 1] = {};
    DWORD g_extraTexNext[2][Paint::kSkinSlots + 1] = {};   // a failed copy is tried again 2 s later (e.g. the source not loaded yet)

    bool IsBlockFormat(D3DFORMAT f) {
        return f == D3DFMT_DXT1 || f == D3DFMT_DXT2 || f == D3DFMT_DXT3 || f == D3DFMT_DXT4 || f == D3DFMT_DXT5;
    }
    IDirect3DTexture9* CopyD3DTexture(IDirect3DTexture9* src) {
        IDirect3DDevice9* dev = nullptr;
        if (!src || !Mem::Read(0x982BDC, dev) || !dev) return nullptr;
        D3DSURFACE_DESC d{};
        if (FAILED(src->GetLevelDesc(0, &d))) return nullptr;
        DWORD levels = src->GetLevelCount();
        IDirect3DTexture9* t = nullptr;
        if (FAILED(dev->CreateTexture(d.Width, d.Height, levels, 0, d.Format, D3DPOOL_MANAGED, &t, nullptr)) || !t) return nullptr;
        for (DWORD l = 0; l < levels; ++l) {
            D3DSURFACE_DESC ld{};
            D3DLOCKED_RECT a{}, b{};
            bool locked = SUCCEEDED(src->GetLevelDesc(l, &ld)) && SUCCEEDED(src->LockRect(l, &a, nullptr, D3DLOCK_READONLY));
            if (locked && FAILED(t->LockRect(l, &b, nullptr, 0))) { src->UnlockRect(l); locked = false; }
            if (!locked) { t->Release(); return nullptr; }   // no copy with unfilled levels (garbage on far rims)
            UINT rows = IsBlockFormat(ld.Format) ? (ld.Height + 3) / 4 : ld.Height;
            UINT row = (UINT)(a.Pitch < b.Pitch ? a.Pitch : b.Pitch);
            for (UINT y = 0; y < rows; ++y) memcpy((char*)b.pBits + y * b.Pitch, (const char*)a.pBits + y * a.Pitch, row);
            t->UnlockRect(l); src->UnlockRect(l);
        }
        return t;
    }
    void* MakeTexCopy(uint32_t srcHash, const char* name, uint32_t hash) {
        auto get = (char*(__cdecl*)(uint32_t, int, int))GetTextureInfoFn;
        char* src = get(srcHash, 0, 0);
        if (!src || *(uint32_t*)(src + 0x24) != srcHash) return nullptr;
        char* srcPlat = *(char**)src;
        IDirect3DTexture9* srcTex = srcPlat ? *(IDirect3DTexture9**)(srcPlat + 0x18) : nullptr;
        IDirect3DTexture9* t = CopyD3DTexture(srcTex);
        if (!t) return nullptr;
        char* ti = (char*)calloc(1, kTexInfoSize + 4);
        char* plat = (char*)calloc(1, kPlatInfoSize);
        if (!ti || !plat) { free(ti); free(plat); t->Release(); return nullptr; }
        memcpy(ti, src, kTexInfoSize);
        memcpy(plat, srcPlat, kPlatInfoCopy);
        *(char**)(plat + 0) = plat; *(char**)(plat + 4) = plat;            // in no list: an unlink is a no-op
        *(IDirect3DTexture9**)(plat + 0x18) = t;
        *(char**)ti = plat;
        *(char**)(ti + 4) = ti + 4; *(char**)(ti + 8) = ti + 4;            // likewise for its pack-list node
        memset(ti + 0x0C, 0, 24);
        snprintf(ti + 0x0C, 24, "%s", name);
        *(uint32_t*)(ti + 0x24) = hash;
        return ti;
    }
    void* __cdecl hk_TexStub(uint32_t hash) {
        int k = 0, n = Paint::ExtraWheelSlot(hash);
        if (!n) { k = 1; n = Paint::ExtraSkinSlot(hash); }
        if (!n) return ((void*(__cdecl*)(uint32_t))TexStubFn)(hash);
        if (g_extraTex[k][n]) return g_extraTex[k][n];
        DWORD now = GetTickCount();
        if (g_extraTexTries[k][n] && (int)(now - g_extraTexNext[k][n]) < 0) return nullptr;
        ++g_extraTexTries[k][n]; g_extraTexNext[k][n] = now + 2000;
        const char* kind = k ? "DUMMY_SKIN" : "DUMMY_WHEEL";
        char name[24]; snprintf(name, sizeof(name), "%s%d", kind, n);
        void* ti = nullptr;
        __try { ti = MakeTexCopy(k ? Paint::SkinHash(1) : Paint::WheelHash(1), name, hash); } __except (EXCEPTION_EXECUTE_HANDLER) { ti = nullptr; }
        g_extraTex[k][n] = ti;
        if (ti) LOG("Race: %s texture %s made (a copy of %s1)", k ? "skin" : "rim", name, kind);
        else if (g_extraTexTries[k][n] % 30 == 1) LOG("Race: %s texture %s NOT made (try %d)", k ? "skin" : "rim", name, g_extraTexTries[k][n]);
        return ti;
    }
}
static bool InstallExtraTextures() {
    Paint::ExtraWheelSlot(0); Paint::ExtraSkinSlot(0);   // works out the name hashes now, not inside a texture lookup
    bool ok = PatchCallChecked(TexStubCall, TexStubFn, (void*)&hk_TexStub);
    LOG("Race: rim textures for skin slots 5..16 and skins 13..16 %s", ok ? "hooked" : "NOT hooked (texture lookup differs)");
    return ok;
}
static void InstallSkinSlots() {
    if (!PatchCallChecked(CompositeCall, CompositeFn, (void*)&hk_CompositeSkin)) {
        LOG("Race: car skin slots NOT raised (compositor call differs)"); return;   // 5+ would crash without it
    }
    // 16 slots: the pick loop goes to 16, slots 5..16 get the composited kind, and the free-slot mask
    // (0x903690, 0xFFF at start: no car has a slot before the first world load) gets bits 13..16. Those
    // slots need their skin and rim textures first (copies, InstallExtraTextures): without the hook, 12.
    static const uint8_t pick[3] = {0x83, 0xFA, 0x04}, kind[3] = {0x83, 0xFF, 0x04};   // cmp edx,4 / cmp edi,4
    constexpr uintptr_t SkinFreeMask = 0x903690;
    uint32_t mask = 0;
    bool more = InstallExtraTextures() && Mem::Read(SkinFreeMask, mask) && mask == 0xFFF;
    uint8_t n = more ? 0x10 : 0x0C;
    const uint8_t pickNew[3] = {0x83, 0xFA, n}, kindNew[3] = {0x83, 0xFF, n};
    bool ok = Mem::PatchBytes(0x747F20, kind, kindNew, 3) && Mem::PatchBytes(0x75D2B4, pick, pickNew, 3);   // kind first: alone it is harmless
    if (ok && more) { uint32_t m16 = 0xFFFF; if (Mem::Write(SkinFreeMask, m16)) g_skinSlots = Opponents::kSkinSlots; }
    if (!ok) LOG("Race: car skin slots NOT raised (code differs)");
    else if (g_skinSlots == Opponents::kSkinSlots) LOG("Race: car skin slots 16");
    else LOG("Race: car skin slots 12 (no 13..16: texture copies not hooked, or the free-slot mask is %08X)", mask);
}
static void InstallBossHelper() {
    InstallSkinSlots();   // needed with or without the helper: the other player's racer takes a slot too
    // the two racer-list hooks go together (a count without the driver would index past the event's list)
    uint8_t op1 = 0, op2 = 0; int32_t r1 = 0, r2 = 0;
    bool sites = Mem::Read(NumOppCall, op1) && Mem::Read(NumOppCall + 1, r1) && op1 == 0xE8 && NumOppCall + 5 + r1 == NumOppFn &&
                 Mem::Read(GetOppCall, op2) && Mem::Read(GetOppCall + 1, r2) && op2 == 0xE8 && GetOppCall + 5 + r2 == GetOppFn;
    if (!sites) { LOG("Race: rival-race helper NOT hooked (call sites differ)"); return; }
    Mem::PatchCall(NumOppCall, (void*)&hk_NumOpponents);
    Mem::PatchCall(GetOppCall, (void*)&hk_GetOpponent);
    bool n = PatchCallChecked(RivalNameCall, RivalNameFn, (void*)&hk_RivalName);
    bool s = PatchCallChecked(SkillCall, SkillFn, (void*)&hk_RacerSkill) &&
             PatchCallChecked(SkillBossCall, IsBossRaceFn, (void*)&hk_SkillIsBossRace);
    uint8_t expect[5] = { 0x68, 0, 0, 0, 0 }, repl[5] = { 0x68, 0, 0, 0, 0 };     // push SaveStartPositions (Lua binding)
    uint32_t fnOld = SaveStartFn, fnNew = (uint32_t)(uintptr_t)&hk_SaveStartPositions;
    memcpy(expect + 1, &fnOld, 4); memcpy(repl + 1, &fnNew, 4);
    bool g = Mem::PatchBytes(SaveStartReg, expect, repl, 5);
    LOG("Race: rival-race helper hooked (%s; own name %s, normal catch-up %s, start spot %s)", g_cfg.bossHelper ? "on" : "off in the ini",
        n ? "yes" : "NO", s ? "yes" : "NO", g ? "yes" : "NO");
}
