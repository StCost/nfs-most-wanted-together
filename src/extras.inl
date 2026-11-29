// More than two players: the cars of the players beyond the partner (Net slots other than ours and
// the partner's). Each is a spawned copy of their own car (model + tuning), driven by the snapshots
// the host relays, with collisions off (their hits are not shared). In free roam only: hidden while
// we or they are in an event, or in a cutscene.

struct ExtraGhost {
    void*    iv = nullptr;
    uint32_t key = 0, hash = 0;
    DWORD    nextTry = 0, noCarSince = 0;
    float    last[3] = {};
    int      fails = 0;
};
static ExtraGhost g_xg[MAX_PLAYERS];

// each player's colour on the maps and on its strip (by Net slot; the partner keeps its paint colour)
static uint32_t ExtraColor(int k) {
    static const uint32_t c[MAX_PLAYERS] = { 0xFFFFD040, 0xFF40C8FF, 0xFFFF8C30, 0xFF70F060, 0xFFFF60D0, 0xFFFFF060, 0xFFB090FF, 0xFFFF5050 };
    return c[(k < 0 || k >= MAX_PLAYERS) ? 0 : k];
}

static bool IsExtraGhost(void* iv) {
    if (!iv) return false;
    for (auto& g : g_xg) if (g.iv == iv) return true;
    return false;
}

static void ReleaseExtra(int k, const char* why, bool kill = true) {
    ExtraGhost& g = g_xg[k];
    if (g.iv) {
        LOG("Players: car of player %d removed (%s)", k, why);
        if (kill && Game::GameFlowState() == 6) KillVehicle(g.iv); else ForgetCar(g.iv);
    }
    g.iv = nullptr; g.key = g.hash = 0;
}

static void ExtrasTickImpl() {
    bool world = Game::GameFlowState() == 6 && LocalVehicle();
    if (!world) { for (int k = 0; k < MAX_PLAYERS; ++k) if (g_xg[k].iv) ReleaseExtra(k, "not in the world"); return; }
    bool hide = Game::CurrentEventHash() != 0 || NisActive();
    for (int k = 1; k < MAX_PLAYERS; ++k) {
        ExtraGhost& g = g_xg[k];
        if (!Net::ExtraConnected(k)) { if (g.iv) ReleaseExtra(k, "left"); g.fails = 0; continue; }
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
            if (GetTickCount() < g.nextTry) continue;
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
            LOG("Players: car of player %d (%s) spawned: %08X %p", k, Net::ExtraName(k), car->carKey, iv);
        }
        memcpy(g.last, s.pos, 12);
        void* rb = RigidBodyOf(g.iv);
        if (!rb) continue;              // the body comes a moment after the spawn
        SetCollisions(g.iv, false);
        RB_SetVec(rb, RB_SetOrientationQuat, s.rot);
        RB_SetVec(rb, RB_SetPosition, s.pos);
        RB_SetVec(rb, RB_SetLinearVelocity, s.linVel);
        RB_SetVec(rb, RB_SetAngularVelocity, s.angVel);
        if (g_cfg.syncControls) ApplyCarControls(g.iv, s);
        ApplyCarDamage(g.iv, s);
    }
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
