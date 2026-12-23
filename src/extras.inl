// More than two players: the cars of the players beyond the partner (Net slots other than ours and
// the partner's). Each is a spawned copy of their own car (model + tuning), driven by the snapshots
// the host relays. Collisions work like the partner's: on once the two cars don't overlap, off while
// their snapshots stall or for a moment after a spawn / jump; an impact our car takes next to theirs
// is sent to them (Net::SendHitTo) and pushes their car on their screen. Hidden while we or they are
// in an event without the other, or in a cutscene. In a race together their car is the racer slot built
// for them (bosshelper.inl hk_NumOpponents, game.cpp BuildExtraRacer): its AI off, driven by their
// snapshots, named after them and given their race progress, so the standings rank them.

struct ExtraGhost {
    void*    iv = nullptr;
    uint32_t key = 0, hash = 0;
    DWORD    nextTry = 0, noCarSince = 0;
    float    last[3] = {};
    int      fails = 0;
    bool     coll = false;        // collisions on for this car now
    bool     racer = false;       // iv is their racer car (the race's, not spawned by us)
    DWORD    holdUntil = 0;       // spawned / jumped: collisions stay off until then
    DWORD    contactAt = 0;       // last time it was next to our car (a hit they send is applied then)
};
static ExtraGhost g_xg[MAX_PLAYERS];

// each player's colour on the maps and on its strip (by Net slot; the partner keeps its paint colour)
static uint32_t ExtraColor(int k) {
    // slots 1..7 look unlike each other (slot 0, the host, is always the partner or ourselves: never drawn
    // from here); slot 7 was red, too close to slot 2's orange
    static const uint32_t c[MAX_PLAYERS] = { 0xFFFFD040, 0xFF40C8FF, 0xFFFF8C30, 0xFF70F060, 0xFFFF60D0, 0xFFFFF060, 0xFFB090FF, 0xFF20D0A0 };
    static const uint32_t spare[] = { 0xFFC000FF, 0xFFA0FF00, 0xFF3050FF, 0xFFFF2060 };   // purple, lime, deep blue, crimson
    // a colour like the partner's car paint moves to the nearest free one (two cars of one colour)
    return Paint::SlotColor(c, MAX_PLAYERS, spare, 4, k, Game::PeerBlipColor());
}

static bool IsExtraGhost(void* iv) {
    if (!iv) return false;
    for (auto& g : g_xg) if (g.iv == iv) return true;
    return false;
}

static void ReleaseExtra(int k, const char* why, bool kill = true) {
    ExtraGhost& g = g_xg[k];
    if (g.iv && g.racer) LOG("Players: racer of player %d let go (%s)", k, why);
    else if (g.iv) {
        LOG("Players: car of player %d removed (%s)", k, why);
        if (kill && Game::GameFlowState() == 6) KillVehicle(g.iv); else ForgetCar(g.iv);
    }
    g.iv = nullptr; g.key = g.hash = 0; g.coll = false; g.racer = false;
}

// collisions of player k's car: like the partner's (UpdateGhostImpl) - off while their snapshots stall,
// for a moment after a spawn / jump and during our own teleport hold; back on once the boxes are apart
static void ExtraCollisions(int k, ExtraGhost& g, void* rb, const Net::Snapshot& snap) {
    DWORD now = GetTickCount();
    // seen from a client their states come through the host (relayed): a longer gap before it counts as a hitch
    bool hitch = HitUtil::StateHitch(snap.valid && snap.s.hasCar, now - snap.recvTick,
                                     HitUtil::HitchMsFor(!g_cfg.isHost));
    bool peerReset = snap.valid && (snap.s.pad2[0] & 2) != 0;
    if (peerReset) BlinkCar(k, g.iv);
    bool resetting = peerReset || ResetBlinking(LocalVehicle());
    bool hold = resetting || Tick::Before(now, g.holdUntil) || g_protectHolding || Tick::Before(now, g_noHitUntil);
    bool tooClose = false;
    if (void* lrb = RigidBodyOf(LocalVehicle())) {
        const float* lp = RB_GetVec(lrb, RB_GetPosition);
        const float* xp = RB_GetVec(rb, RB_GetPosition);
        if (lp && xp) {
            if (Dist(lp, xp) < 8.f) g.contactAt = now ? now : 1;
            float lh[3], xh[3];
            ReadHalfExtents(lrb, lh); ReadHalfExtents(rb, xh);
            HitUtil::Obb a, b;
            HitUtil::ObbFromPose(lp, RB_GetVec(lrb, RB_GetOrientation), lh, a);
            HitUtil::ObbFromPose(xp, RB_GetVec(rb, RB_GetOrientation), xh, b);
            tooClose = HitUtil::ObbsOverlapWithClearance(a, b);
        }
    }
    bool want = HitUtil::WantPlayerCollide(g_cfg.ghostCollisions, hitch, hold, tooClose, g.coll);
    if (want != g.coll) LOG("Players: collisions with player %d %s%s", k, want ? "ON" : "OFF",
                            want ? "" : hitch ? " (hitch)" : hold ? " (teleport)" : tooClose ? " (overlap)" : "");
    g.coll = want;
    SetCollisions(g.iv, want);      // every frame: a race start / reset turns object collisions back on
}

// Our car's impacts with the other players' cars (3+): when our velocity drops sharply right next to
// one of them (pointing at it), send them what we lost 250 ms later - the partner's car has its own
// check in UpdateGhostImpl (g_hitT0), and an impact being measured there is not counted twice.
static void ExtraHitsTick() {
    static float prevV[3], hitV0[3]; static DWORD prevT = 0, hitT0 = 0; DWORD& lastSent = g_lastHitSent; static int hitK = 0;
    void* lrb = RigidBodyOf(LocalVehicle());
    if (!lrb) { prevT = 0; hitT0 = 0; return; }
    const float* lp = RB_GetVec(lrb, RB_GetPosition);
    const float* lv = RB_GetVec(lrb, RB_GetLinearVelocity);
    if (!lp || !lv) return;
    DWORD now = GetTickCount();
    if (Tick::Before(now, g_noHitUntil) || g_pushFrom) hitT0 = 0;
    if (!hitT0 && !g_hitT0 && !Tick::Before(now, g_noHitUntil) && !g_pushFrom && prevT && now - prevT < 100 && now - lastSent > 600) {
        float d0[3] = { prevV[0] - lv[0], 0, prevV[2] - lv[2] };
        if (sqrtf(d0[0] * d0[0] + d0[2] * d0[2]) > 3.f) {
            float best = 6.f;
            for (int k = 1; k < MAX_PLAYERS; ++k) {
                ExtraGhost& g = g_xg[k];
                void* xrb = (g.iv && g.coll) ? RigidBodyOf(g.iv) : nullptr;
                const float* xp = xrb ? RB_GetVec(xrb, RB_GetPosition) : nullptr;
                if (!xp) continue;
                float d = Dist(lp, xp);
                if (d < best && HitPointsAt(d0, lp, xp)) { best = d; hitK = k; hitT0 = now; memcpy(hitV0, prevV, 12); }
            }
        }
    }
    if (hitT0 && now - hitT0 >= 250) {
        float dv[3] = { hitV0[0] - lv[0], hitV0[1] - lv[1], hitV0[2] - lv[2] };
        float mag = sqrtf(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
        hitT0 = 0; lastSent = now;
        if (mag > 4.f && Net::ExtraConnected(hitK)) {
            Net::SendHitTo(hitK, dv);
            LOG("Collision: hit player %d, lost %.0f km/h - sent to them", hitK, mag * 3.6f);
        }
    }
    memcpy(prevV, lv, 12); prevT = now;
}

// player k's game says its car hit ours (Net::OnHitFrom)
static void OnExtraHit(int k, const float* dv) {
    if (k <= 0 || k >= MAX_PLAYERS) return;
    __try {
        void* lrb = RigidBodyOf(LocalVehicle());
        if (!lrb || Game::GameFlowState() != 6) return;
        if (Tick::Before(GetTickCount(), g_noHitUntil)) return;
        const float* lp = RB_GetVec(lrb, RB_GetPosition);
        const float* peerPos = nullptr; const float* peerVel = nullptr; float ageS = 0.f;
        void* xrb = g_xg[k].iv ? RigidBodyOf(g_xg[k].iv) : nullptr;
        if (xrb) { peerPos = RB_GetVec(xrb, RB_GetPosition); peerVel = RB_GetVec(xrb, RB_GetLinearVelocity); }
        if (!peerPos) {
            const Net::Snapshot& p = Net::ExtraLatest(k);
            if (p.valid && p.s.hasCar) { peerPos = p.s.pos; peerVel = p.s.linVel; ageS = (GetTickCount() - p.recvTick) / 1000.f; }
        }
        bool recent = g_xg[k].contactAt && (GetTickCount() - g_xg[k].contactAt) < 600;
        char who[24]; sprintf_s(who, "player %d", k);
        ApplyPlayerHit(dv, lp, RB_GetVec(lrb, RB_GetLinearVelocity), peerPos, peerVel, ageS, recent, who);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// in a race together: player k's racer car (built for them) follows their snapshots
static void ExtraRaceTick(int k, ExtraGhost& g, void* xr, uint32_t ev) {
    if (g.iv != xr) {
        if (g.iv) ReleaseExtra(k, "their racer is here");
        g.iv = xr; g.racer = true; g.coll = false; g.holdUntil = GetTickCount() + 1500; g.key = g.hash = 0;
        LOG("Players: player %d (%s) races in racer slot %d (%p)", k, Net::ExtraName(k), g_xRacerSlot[k], xr);
    }
    DisableAI(xr);
    char* rs = nullptr;
    if (g_xRacerSlot[k] >= 0 && Mem::Read(0x91E000, rs) && rs) {   // their name in the standings
        static char names[MAX_PLAYERS][32];
        NetUtil::CopyHudName(names[k], Net::ExtraName(k));
        const char* nm = names[k];
        Mem::Write((uintptr_t)rs + 0x18 + g_xRacerSlot[k] * 0x194 + 0x08, nm);
    }
    void* rb = RigidBodyOf(xr);
    const Net::Snapshot& snap = Net::ExtraLatest(k);
    if (!rb || NisActive()) return;     // the intro animates the cars itself
    // not (yet) in this race on their side: their racer stands where the race put it
    if (!snap.valid || !snap.s.hasCar || !snap.s.inRace || snap.s.eventHash != ev) { SetCollisions(xr, false); g.coll = false; return; }
    CarState s = snap.s;
    if (!Net::SampleExtra(k, (double)g_cfg.interpDelayMs, s, nullptr)) s = snap.s;
    memcpy(g.last, s.pos, 12);
    RB_SetVec(rb, RB_SetOrientationQuat, s.rot);
    RB_SetVec(rb, RB_SetPosition, s.pos);
    RB_SetVec(rb, RB_SetLinearVelocity, s.linVel);
    RB_SetVec(rb, RB_SetAngularVelocity, s.angVel);
    if (g_cfg.syncControls) ApplyCarControls(xr, s);
    ApplyCarDamage(xr, s);
    ExtraCollisions(k, g, rb, snap);
}

static void HostExtraSlotsTick();   // game.cpp: grid slots for the other players (host)

static void ExtrasTickImpl() {
    bool world = Game::GameFlowState() == 6 && LocalVehicle();
    static DWORD evSince = 0;            // when this event started here (their free-roam car waits for their racer)
    static DWORD noEvSince = 0;          // since when no event (their racer goes back to the game after 2 s)
    if (!world) {
        evSince = 0;
        for (int k = 0; k < MAX_PLAYERS; ++k) if (g_xg[k].iv) ReleaseExtra(k, "not in the world");
        return;
    }
    HostExtraSlotsTick();
    uint32_t ev = Game::CurrentEventHash();
    bool hide = ev != 0 || NisActive();
    if (!ev) { evSince = 0; if (!noEvSince) noEvSince = GetTickCount() | 1; }
    else { noEvSince = 0; if (!evSince) evSince = GetTickCount(); }
    bool raceOver = noEvSince && (int)(GetTickCount() - noEvSince) > 2000;
    for (int k = 1; k < MAX_PLAYERS; ++k) {
        ExtraGhost& g = g_xg[k];
        void* xr = g_xRacerIv[k];
        // (the world id a racer gets once it is in the world differs from the one at its build: no
        // StillOurCar here - a car the game deleted is in its removed list)
        if (xr && (!IsVehicle(xr) || !ListContains(-1, xr) || WasRemovedByGame(xr))) {
            LOG("Players: racer of player %d is gone (%s)", k, !IsVehicle(xr) ? "not a car" : WasRemovedByGame(xr) ? "removed by the game" : "in no list");
            if (g.iv == xr) { g.iv = nullptr; g.racer = false; }
            ForgetCar(xr); g_xRacerIv[k] = xr = nullptr;
        }
        if (xr && !StillOurCar(xr)) KeepCar(xr);   // renew its world id
        if (g.racer && g.iv != xr) { g.iv = nullptr; g.racer = false; g.coll = false; }
        if (!Net::ExtraConnected(k)) {
            if (g.iv) ReleaseExtra(k, "left");
            if (xr) { SetCollisions(xr, false); DisableAI(xr); }     // stays parked in its racer slot
            g.fails = 0; continue;
        }
        // their racer: raced in this event (and no event for 2 s since), or built a minute ago and the
        // event never came (a race built from free roam has no event hash for its first moments)
        static bool raced[MAX_PLAYERS] = {}; static DWORD idleSince[MAX_PLAYERS] = {};
        if (!xr) { raced[k] = false; idleSince[k] = 0; }
        if (ev && xr) { raced[k] = true; idleSince[k] = 0; ExtraRaceTick(k, g, xr, ev); continue; }
        if (g.racer) ReleaseExtra(k, "the race is over");
        if (xr) {
            if (!idleSince[k]) idleSince[k] = GetTickCount() | 1;
            if (!(raced[k] ? raceOver : (int)(GetTickCount() - idleSince[k]) > 60000)) continue;
            // the race is over: their racer car goes back to the game (it clears the race's cars)
            LOG("Players: racer of player %d goes back to the game (%s)", k, raced[k] ? "the race is over" : "no race came");
            SetCollisions(xr, false); ForgetCar(xr); g_xRacerIv[k] = xr = nullptr;
            raced[k] = false; idleSince[k] = 0;
        }
        // an event starting here: their free-roam car stays a moment, so its model is still loaded when
        // the race builds their racer
        if (ev && g.iv && GetTickCount() - evSince < 15000) {
            if (!IsVehicle(g.iv) || !ListContains(-1, g.iv) || WasRemovedByGame(g.iv) || !StillOurCar(g.iv)) {
                LOG("Players: the game took the car of player %d", k);
                ForgetCar(g.iv); g.iv = nullptr; g.key = g.hash = 0; g.coll = false; g.nextTry = GetTickCount() + 1500;
            } else if (g.coll) { SetCollisions(g.iv, false); g.coll = false; }
            continue;
        }
        if (g.iv && (!StillOurCar(g.iv) || WasRemovedByGame(g.iv) || !IsVehicle(g.iv))) {
            LOG("Players: the game took the car of player %d", k);
            ForgetCar(g.iv); g.iv = nullptr; g.key = g.hash = 0; g.nextTry = GetTickCount() + 1500;
        }
        const Net::Snapshot& snap = Net::ExtraLatest(k);
        const CarInfo* car = Net::ExtraCar(k);
        bool there = snap.valid && snap.s.hasCar && snap.s.gameFlowState == 6 && !snap.s.inRace;
        if (hide || !there) {
            if (!there && g.iv) {   // their pause menu: keep it standing a while
                if (!g.noCarSince) g.noCarSince = GetTickCount();
                if (GetTickCount() - g.noCarSince < 20000) continue;
            }
            if (g.iv) ReleaseExtra(k, hide ? "an event or a cutscene here" : "not in the world");
            continue;
        }
        g.noCarSince = 0;
        if (!car) continue;
        if (g.iv && (car->carKey != g.key || car->customHash != g.hash)) ReleaseExtra(k, "changed car");
        CarState s = snap.s;
        if (!Net::SampleExtra(k, (double)g_cfg.interpDelayMs, s, nullptr)) s = snap.s;
        if (g.iv && Dist(g.last, s.pos) > 300.f) { ReleaseExtra(k, "jumped far"); g.nextTry = GetTickCount() + 1500; }
        if (!g.iv) {
            if (!Tick::Due(GetTickCount(), g.nextTry)) continue;
            float dir[3] = { 1, 0, 0 };
            float vlen = sqrtf(s.linVel[0] * s.linVel[0] + s.linVel[2] * s.linVel[2]);
            if (vlen > 1.f) { dir[0] = s.linVel[0] / vlen; dir[2] = s.linVel[2] / vlen; }
            float pos[3] = { s.pos[0], s.pos[1], s.pos[2] };
            void* iv = SpawnVehicle(car->carKey, car->hasCustom ? car->custom : nullptr, pos, dir, DRV_REMOTE);
            if (!iv && car->hasCustom) iv = SpawnVehicle(car->carKey, nullptr, pos, dir, DRV_REMOTE);
            if (!iv) {
                ++g.fails; g.nextTry = GetTickCount() + 2000;
                if (g.fails <= 3 || g.fails % 10 == 0) LOG("Players: spawning the car %08X of player %d failed (attempt %d)", car->carKey, k, g.fails);
                continue;
            }
            SetCollisions(iv, false);
            g.iv = iv; g.key = car->carKey; g.hash = car->customHash; g.fails = 0;
            g.coll = false; g.holdUntil = GetTickCount() + 1500;
            LOG("Players: car of player %d (%s) spawned: %08X %p", k, Net::ExtraName(k), car->carKey, iv);
        }
        memcpy(g.last, s.pos, 12);
        void* rb = RigidBodyOf(g.iv);
        if (!rb) continue;              // the body comes a moment after the spawn
        RB_SetVec(rb, RB_SetOrientationQuat, s.rot);
        RB_SetVec(rb, RB_SetPosition, s.pos);
        RB_SetVec(rb, RB_SetLinearVelocity, s.linVel);
        RB_SetVec(rb, RB_SetAngularVelocity, s.angVel);
        if (g_cfg.syncControls) ApplyCarControls(g.iv, s);
        ApplyCarDamage(g.iv, s);
        ExtraCollisions(k, g, rb, snap);
    }
    ExtraHitsTick();
    static DWORD lastLog = 0;
    if (GetTickCount() - lastLog > 10000) {
        int n = 0; for (auto& g : g_xg) if (g.iv) ++n;
        if (n) { lastLog = GetTickCount(); LOG("Players: %d players here, %d more cars shown", Net::PlayerCount(), n); }
    }
}

static void KillExtraGuarded(void* iv) {
    __try { if (Game::GameFlowState() == 6 && IsVehicle(iv)) KillVehicle(iv); else ForgetCar(iv); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void ExtrasTick() {
    __try { ExtrasTickImpl(); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG("Players: exception - removing the other cars");
        for (auto& g : g_xg) {
            void* iv = g.iv;
            g.iv = nullptr; g.key = g.hash = 0; g.nextTry = GetTickCount() + 3000;
            if (iv) KillExtraGuarded(iv);
        }
    }
}
