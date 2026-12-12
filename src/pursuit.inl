// Included from game.cpp (after traffic.inl).
// ---------------------------------------------------------------------------
// Pursuits
//  Every player has their own heat and their own pursuit (the game runs it locally); the other
//  player's pursuit cops are shown as mirrors (traffic.inl sends AICOPS both ways).
//  When both players are in a pursuit, every cop of OUR pursuit that is clearly closer to the other
//  player's car than to ours switches its own target to that car (AITarget::Aquire) and rams it; at
//  least one cop always stays on us. Heat, busting and evading still track the local player only: a
//  cop chasing the other player does not count as seeing us (hook in AIPursuit::OnTask, below).
//  Patrol cops: near the host the client spawns none of its own, so the patrol cops around both
//  players belong to one game and the game's own spotting only knows that game's player. Each game
//  therefore lets the other player's patrol cops (the copies shown here) spot its own player:
//  speeding close past one of them starts a pursuit here (SharedPursuit::PatrolCopSpotsPlayer).
//
//  IVehicle vt+0xAC GetAIVehiclePtr -> IVehicleAI;  IVehicleAI vt+0xA0 GetPursuit -> IPursuit (or null)
//  IVehicleAI vt+0x64 GetTarget -> AITarget (+0x1C ISimable*, +0x2C valid)
//  IPursuit vt+0x08 GetTarget -> AITarget;  cops: IVehicle** at +0x18, count at +0x20
//  AITarget::Aquire(ISimable*) 0x423860 (thiscall). IPerpetrator handle 0x4037E0, vt+4 GetHeat
//
//  The other players' cops (the second half of this file): each player has their own pursuit, and the cops
//  are one world. Their cops (copies here) spot us (a chasing one we drive past, a patrol one we speed past),
//  keep us seen, bust us, and ramming one starts a pursuit on us - in free roam and in an event both of us
//  are in. Their cops show on our minimap and radar detector; their pursuit bars under ours once we are
//  chased too (peerbar.inl).
// ---------------------------------------------------------------------------
namespace {
    constexpr uintptr_t AquireFn = 0x423860, IPerpetratorHandle = 0x4037E0;
    // AIPursuit::OnTask (0x443BA0) takes the smallest IPursuitAI "time since target seen" (slot 29) of its
    // cops as the time since its perpetrator was seen: at 0x44416D `mov eax,[ebx]; mov ecx,ebx;
    // call [eax+0x74]`, ebx = the cop's IPursuitAI, edi = the cop (IVehicle*). A cop of ours that went
    // after the other player sees THEM: for those the hook answers "not seen", so a cop busy with the other
    // player never keeps our own pursuit from cooling down (the evade bar stays personal).
    constexpr uintptr_t PursuitSeenCall = 0x44416D;
    constexpr int MAX_RETARGET = 8;

    void* AIOf(void* iv) { return IsVehicle(iv) ? VCall<void* (__thiscall*)(void*)>(iv, 0xAC / 4)(iv) : nullptr; }
    void* PursuitOf(void* iv) {
        void* ai = AIOf(iv);
        return ai ? VCall<void* (__thiscall*)(void*)>(ai, 0xA0 / 4)(ai) : nullptr;
    }
    void* CopTarget(void* cop) {
        void* ai = AIOf(cop);
        return ai ? VCall<void* (__thiscall*)(void*)>(ai, 0x64 / 4)(ai) : nullptr;
    }
    void* SimOf(void* iv) { return iv ? VCall<void* (__thiscall*)(void*)>(iv, IV_GetSimable)(iv) : nullptr; }
    void Aquire(void* target, void* sim) { ((void(__thiscall*)(void*, void*))AquireFn)(target, sim); }

    void*  g_rtCops[MAX_RETARGET] = {};   // cops of our pursuit currently chasing the other player
    int    g_rtN = 0;
    double g_nextPursuitCheck = 0;
    float  g_notSeen = 1000.f;

    bool IsRetargeted(void* cop) {
        for (int i = 0; i < g_rtN; ++i) if (g_rtCops[i] == cop) return true;
        return false;
    }
    bool __stdcall RetargetedForSeen(void* cop) { return cop && IsRetargeted(cop); }
    void __declspec(naked) hk_PursuitCopSeen() {
        __asm {
            push edi
            call RetargetedForSeen
            test al, al
            jnz not_seen
            mov eax, [ebx]
            mov ecx, ebx
            jmp dword ptr [eax + 0x74]     // the original call; it returns to the game
        not_seen:
            fld dword ptr [g_notSeen]
            ret
        }
    }
    // AICopManager's new-pursuit check (0x42F570, every tick of its OnTask) walks the players list (vehicle
    // list 1), then the AI racers, and starts a pursuit on the first car for which 0x429EF0 (thiscall,
    // IVehicle* -> bool) says so: a perpetrator that a cop sees speeding (over 29.06 m/s, the float at
    // 0x891694), with a recent infraction, or at heat level 4+. The racer loop skips driver classes 0
    // (human) and 6 (remote); the players loop does not. The other player's car here is a DRIVER_REMOTE
    // car in the players list, and class 6 gets the human AI (AIVehicleHuman, a perpetrator; driver class
    // table at 0x887610). So a cop here could start THE pursuit on that copy instead of on us: cops chase
    // the copy, we get no pursuit (no heat mode, no pursuit HUD), and ours only starts when the copy is
    // removed - at the end of an event. Their own game runs their pursuit; here the copy is never a perp.
    constexpr uintptr_t NewPursuitCall1 = 0x42F5A5, NewPursuitCall2 = 0x42F605, NewPursuitFn = 0x429EF0;
    void* g_noPerpLogged[8] = {}; int g_noPerpNext = 0;   // cleared on a world load (a freed car's address comes back)
    bool  g_pursuitFrozen = false;   // results / race-over screen of an event (SharedPursuitTickImpl): no new pursuit on us
    bool __fastcall hk_NewPursuitFor(void* self, void*, void* iv) {
        if (g_pursuitFrozen && iv && iv == LocalVehicle()) return false;   // the world runs on under that menu in co-op
        if (iv && (iv == g_ghost || (IsVehicle(iv) && DriverClass(iv) == DRV_REMOTE))) {
            // 3+ players: the copies alternate here every tick, so each car is logged once (the last 8 remembered)
            bool seen = false;
            for (void* p : g_noPerpLogged) if (p == iv) { seen = true; break; }
            if (!seen) {
                g_noPerpLogged[g_noPerpNext] = iv; g_noPerpNext = (g_noPerpNext + 1) % 8;
                LOG("Pursuit: the other player's car here (%p) is never a pursuit target here - their own game chases them", iv);
            }
            return false;
        }
        return ((bool(__thiscall*)(void*, void*))NewPursuitFn)(self, iv);
    }
    bool PatchPursuitSeen() {
        const uint8_t expect[7] = { 0x8B, 0x03, 0x8B, 0xCB, 0xFF, 0x50, 0x74 };   // mov eax,[ebx]; mov ecx,ebx; call [eax+0x74]
        uint8_t bytes[7] = { 0xE8, 0, 0, 0, 0, 0x90, 0x90 };                    // call hook; nop; nop
        int32_t rel = (int32_t)((uintptr_t)&hk_PursuitCopSeen - (PursuitSeenCall + 5));
        memcpy(bytes + 1, &rel, 4);
        return Mem::PatchBytes(PursuitSeenCall, expect, bytes, 7);
    }

    // that cop back on the pursuit's own target (our car)
    void RetargetBack(void* pursuit, void* cop) {
        if (!pursuit || !ListContains(-1, cop)) return;
        void* pt = VCall<void* (__thiscall*)(void*)>(pursuit, 2)(pursuit);
        void* sim = nullptr;
        if (pt && Mem::Read((uintptr_t)pt + 0x1C, sim) && sim)
            if (void* t = CopTarget(cop)) Aquire(t, sim);
    }
    void ReleaseRetargets(void* pursuit) {
        if (!g_rtN) return;
        int n = g_rtN;
        for (int i = 0; i < n; ++i) RetargetBack(pursuit, g_rtCops[i]);
        g_rtN = 0;
        LOG("Pursuit: %d cop(s) back on the local player%s", n, pursuit ? "" : " (no pursuit any more)");
    }
}

// Heat x10 of the local player's pursuit, 0 = not in a pursuit. Sent to the peer.
int16_t Game::LocalPursuitHeat() {
    if (!g_ok || Game::GameFlowState() != 6) return 0;
    __try {
        void* me = LocalVehicle();
        if (!PursuitOf(me)) return 0;
        float heat = 1.f;
        void* perp = Find(me, IPerpetratorHandle);
        if (perp) heat = VCall<float(__thiscall*)(void*)>(perp, 1)(perp);
        int h = (int)(heat * 10.f + 0.5f);
        return (int16_t)(h < 1 ? 1 : h);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

// Test command 'puncture': pop our first sound tyre the way a spike strip does (DamageRacer::Puncture, 0x69C730,
// through ISpikeable slot 3) - checks the spike notice for the other players without a roadblock
static void PunctureImpl(char* out, size_t n) {
    strcpy_s(out, n, "no car");
    __try {
        void* me = LocalVehicle();
        void* sp = me ? Find(me, 0x68CC70) : nullptr;
        if (!sp) strcpy_s(out, n, "no ISpikeable");
        else {
            int i = 0; uint8_t t = 0; while (i < 4 && (Mem::Read((uintptr_t)sp + 0x1C + i, t), t)) ++i;
            if (i >= 4) strcpy_s(out, n, "all four tyres are already punctured");
            else { VCall<void(__thiscall*)(void*, unsigned)>(sp, 3)(sp, (unsigned)i); sprintf_s(out, n, "punctured tyre %d", i); }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy_s(out, n, "exception"); }
}
std::string Game::DebugPuncture() {
    if (!g_ok || Game::GameFlowState() != 6) return "not in game";
    char buf[64]; PunctureImpl(buf, sizeof buf);
    return buf;
}
static void PursuitTickImpl(bool connected, const Net::Snapshot& peer);
static void SharedPursuitTickImpl(bool connected, const Net::Snapshot& peer);
static void PeerBarTickImpl(bool connected, const Net::Snapshot& peer);
struct PeerBarWant { int value; uint32_t color; char tag[4]; int kind; };   // one chased player's strip (kind 1 the chase: value -100..100; kind 2 their cooldown: 0..100 done; colour 0: the game's own; tag: [UI] NameTags, "" none)
static int PeerBarNativeSet(const PeerBarWant* w, int n, int own);   // peerbar.inl: copies of the game's own meter (guards itself)
static bool GameHudOff();                                         // peerbar.inl: the game switched its whole HUD off (look-back)
static bool PeerBarForced(PeerBarWant* w, int* n);      // test: DebugPeerBar
static void HidePeerBar() { PeerBarNativeSet(nullptr, 0, 0); }
static bool g_noBust = false;   // test: 'nobust on' - the bust meter stays empty (a parked test car isn't busted)
static void ApplyPeerBreakers();   // pursuit breakers: the partner's, on our map

namespace { DWORD g_spikeHitAt = 0; bool g_spikeHave = false; DWORD g_escAt = 0; bool g_escHave = false; }
bool Game::SpikeHeld() { return Notice::SpikeHeld(GetTickCount(), g_spikeHitAt, g_spikeHave); }

void Game::PursuitTick(bool connected, const Net::Snapshot& peer) {
    if (!g_ok) return;
    __try { SharedPursuitTickImpl(connected, peer); }
    __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Pursuit: exception in the pursuit tick"); }
    __try { PeerBarTickImpl(connected, peer); }
    __except (EXCEPTION_EXECUTE_HANDLER) { HidePeerBar(); }
    __try { PursuitTickImpl(connected, peer); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_rtN = 0; LOG("Pursuit: exception"); }
}

// Test command 'uncop': remove every police car, so a pursuit can end in an escape (test of
// [UI] SkipPursuitResults on one machine).
static int DebugKillCopsImpl(bool* inPursuit) {
    int killed = 0;
    __try {
        *inPursuit = PursuitOf(LocalVehicle()) != nullptr;
        void** b = nullptr;
        for (int i = ListSize(VL_AICOPS, &b) - 1; i >= 0; --i) {
            void* c = ListGet(VL_AICOPS, i);
            if (c && IsVehicle(c) && c != g_ghost && !IsMirrorCar(c)) { KillVehicle(c); ++killed; }   // not the other player's cops
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return killed;
}
std::string Game::DebugKillCops() {
    if (!g_ok || GameFlowState() != 6) return "not in game";
    bool inPursuit = false;
    int n = DebugKillCopsImpl(&inPursuit);
    char buf[80];
    sprintf_s(buf, "removed %d police car(s), pursuit %s", n, inPursuit ? "active" : "none");
    return buf;
}
// Test command 'pursuit': start a pursuit on the local player the way the game's scripts do
// (ForcePursuitStart, 0x60AAC0 cdecl(int minHeatLevel); needs the cop manager *0x92C67C).
static bool DebugForcePursuitImpl(int heat = 1) {
    __try {
        void* mgr = nullptr;
        if (!Mem::Read(0x92C67C, mgr) || !mgr) return false;
        ((void(__cdecl*)(int))0x60AAC0)(heat);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// 'pursuit N' (test): N = the pursuit's lowest heat level (1..5), for repros with many cops
std::string Game::DebugForcePursuit(int heat) {
    if (!g_ok || GameFlowState() != 6) return "not in game";
    if (heat < 1) heat = 1; if (heat > 5) heat = 5;
    return DebugForcePursuitImpl(heat) ? "pursuit start requested (heat " + std::to_string(heat) + ")" : "no cop manager";
}

// ---------------------------------------------------------------------------
// The other players' cops, and our pursuit as the others see it
//
//  AIPursuit (ctor 0x442D00) carries IPursuit at +0x48 (vtable 0x892770). The getters in that vtable
//  give the fields below, relative to the IPursuit* that IVehicleAI::GetPursuit returns:
//    +0xDC  busted timer (slot 24 TimeUntilBusted; slot 79 SetBustedTimerToZero writes 0)
//    +0xE8  perp busted (slot 29 IsPerpBusted)   +0xE9 bailed (slot 68 BailPursuit sets it)
//    +0xFC  evade level 0..1 (slot 7)            +0x100 cooldown time left (slot 8)
//    +0x104 cooldown time needed (slot 9 returns it minus 7)
//    +0x114 perp in sight (slot 10)              +0x118 last known position (slot 14)
//    +0x218 status: 0 chase, 1 backup, 2 cooldown, 3 busted, 4 evaded (slot 69)
//  AIPursuit::OnTask (0x443BA0, this = AIPursuit+8, so its offsets are these + 0x40) each sim tick:
//    busted timer += rate; busted when it is above 5.0 (0x890DA4) and not busted / bailed yet: then
//      +0xE8 = 1, status 3 and the arrest message (0x20D60DBF) - the game's own busted flow.
//    +0x128 "time since seen" = min(+0x128 + dt, every cop's IPursuitAI::GetTimeSinceTargetSeen
//      (IPursuitAI 0x4038E0, slot 29)); seen while it is <= 7.0 (0x890858): then +0x124 (search
//      time) = 0 and the last known position = the player's.
//    progress = +0x124 + +0x128; evade level = progress / needed; not seen for 2.5 s in the current
//      state (+0x130 > 0x890D34) starts the cooldown (+0x12C = 1, status 2); evade level >= 1 is the
//      escape (status 4); seen again during the cooldown ends it (status 0). Left = needed - progress.
//  A cop of the other player's that sees us writes +0x128 = 0: the game's own "seen".
//  Heat: IPerpetrator (handle 0x4037E0) on the player's car (AIPerpVehicle vtable 0x892250): slot 1
//    GetHeat 0x409400 (fld [ecx+0x1C]).
//  Pursuit start: ForcePursuitStart 0x60AAC0 cdecl(int minHeat) (the `pursuit` test command).
//  Minimap: Minimap::DrawCops 0x579E00 thiscall(IVehicle* player), called at 0x59DCFD. It draws
//    VEHICLE_LIST 4 (AICOPS) into 8 icons at Minimap+0xD0, only while the player is in a pursuit,
//    only cops whose IPursuitAI (slot 35) says engaged; colour flashes by Minimap+0xC0 when the cop's
//    slot 5 GetInPursuit. Our mirror cops are not in list 4 and have no IPursuitAI: we draw them into
//    the icons it left hidden (after it ran).
//  Radar detector: 0x6EDE30 thiscall(a, b) (LocalPlayer, called at 0x6F2170) walks list 4 for the
//    nearest cop within 300 m (skips helis, inactive and destroyed cars) and feeds the HUD radar
//    detector (IRadarDetector 0x565A30, its slot 1 also sets 0x91CEF8, which the sound reads). We put
//    our mirror cops into list 4 for the length of that one call.
// ---------------------------------------------------------------------------
namespace {
    constexpr uint32_t P_BustTimer = 0xDC, P_PerpBusted = 0xE8, P_Bailed = 0xE9, P_CoolLeft = 0x100,
                       P_CoolNeed = 0x104, P_Status = 0x218;
    enum { PS_CHASE = 0, PS_BACKUP = 1, PS_COOLDOWN = 2, PS_BUSTED = 3, PS_EVADED = 4 };
    constexpr uintptr_t DrawCopsCall = 0x59DCFD, DrawCopsFn = 0x579E00;
    constexpr uintptr_t RadarCall = 0x6F2170, RadarFn = 0x6EDE30;
    constexpr uint32_t P_SinceSeen = 0x128;
    // the hiding-spot flags the human driver's update (0x4293D0) sets on IPerpetrator in a hiding zone during
    // the cooldown: +0x2C hidden from cars, +0x2D from helicopters (AIPursuit::OnTask then fills the cooldown faster)
    constexpr uint32_t PERP_HiddenCar = 0x2C, PERP_HiddenHeli = 0x2D;

    struct SharedState {
        uint8_t  flags = 0;              // PURSUIT_* of our own pursuit, for the others' log / notices
        int8_t   bar = 0;                // our pursuit bar, sent for the other player's screen (SharedPursuit::BarFromMeter)
        uint8_t  barKind = 0;
        bool     localBusted = false;    // our own pursuit is busted right now (any pursuit: free roam, event, prologue)
        float    peerBust = 0.f;          // seconds one of their cops has pinned us (SharedPursuit::PeerCopBustStep)
        DWORD    peerBustAt = 0;
        DWORD    peerBustLog = 0;
        bool     peerPinned = false;      // one of their cops pins us now (PeerCopPinsUs lets go a little later)
        void*    peerBustPursuit = nullptr;  // the pursuit peerBust belongs to (a new one starts empty)
        void*    lastBustedPursuit = nullptr;
        bool     peerCopsEngage = false;   // their cops may start a pursuit on us now (SharedPursuit::PeerCopsEngage)
        bool     copsEngage[MAX_PLAYERS] = {};   // the same for each other player's cops (by net slot, the primary's too)
        bool     anyCopsEngage = false;    // anyone's
        int      lastStatus = -2;
        DWORD    lastCopHit = 0;
        DWORD    peerCopHitAt = 0;        // we rammed one of their cops while chased (counts as seen)
        DWORD    peerSpotLog = 0;
        bool     peerSpotting = false;   // one of their cops sees us now (for the log)
        int      radarCops = -1, mapCops = -1;
        bool     peerCopsShown = false;   // their cops on our minimap / radar detector: same place (free roam or same event)
        bool     pursuitChallenge = false;   // a Challenge Series pursuit we are in with another player
    } g_sp;

    // HUD pursuit board (IPursuitBoard vtable 0x8A2428) slot 4 SetTimeUntilBusted(float v, bool): v +1 busted .. -1
    // evaded. The other players' cops are copies here that our pursuit's bust timer never counts: the meter shows
    // their bust time too (SharedPursuit::MeterWithPeerBust), never in the cooldown meter.
    constexpr uintptr_t BoardVtable = 0x8A2428, BoardSetTimeUntilBustedFn = 0x595A40;
    void __fastcall hk_BoardSetTimeUntilBusted(void* self, void*, float v, bool flag) {
        if (!flag && v > -1.f && g_sp.lastStatus != PS_COOLDOWN) v = SharedPursuit::MeterWithPeerBust(v, g_sp.peerBust);
        ((void(__thiscall*)(void*, float, bool))BoardSetTimeUntilBustedFn)(self, v, flag);
    }
    bool PatchBoardBust() {
        uintptr_t s4 = BoardVtable + 4 * 4, c4 = 0;
        if (!Mem::Read(s4, c4) || c4 != BoardSetTimeUntilBustedFn) return false;
        return Mem::PatchPointer((void*)s4, (void*)&hk_BoardSetTimeUntilBusted) != nullptr;
    }

    template <typename T> T PRead(void* p, uint32_t off) { T v{}; Mem::Read((uintptr_t)p + off, v); return v; }
    template <typename T> void PWrite(void* p, uint32_t off, T v) { Mem::Write((uintptr_t)p + off, v); }
    using namespace SharedPursuit;

    bool FreeRoamHere() {
        if (Game::GameFlowState() != 6 || Game::CurrentEventHash() != 0) return false;
        void* rs = nullptr; int mode = 0;
        return !(Mem::Read(0x91E000, rs) && rs && Mem::Read((uintptr_t)rs + 0x1960, mode) && mode == 1);
    }
    bool PeerInFreeRoam(const Net::Snapshot& p) {
        return p.valid && p.s.hasCar && p.s.gameFlowState == 6 && p.s.eventHash == 0 && !p.s.inRace;
    }
    // Free roam on both sides, or both in the same event (see SharedPursuit::SharedPlace)
    SharedPursuit::Place SharedPlaceNow(const Net::Snapshot& p) {
        SharedPursuit::Where me{ Game::GameFlowState() == 6, Game::CurrentEventHash(), !FreeRoamHere() && Game::CurrentEventHash() == 0 };
        SharedPursuit::Where them{ p.valid && p.s.hasCar && p.s.gameFlowState == 6, p.valid ? p.s.eventHash : 0u, p.valid && p.s.inRace != 0 };
        return SharedPursuit::SharedPlace(me, them);
    }
    bool VehActive(void* iv) { return VCall<bool(__thiscall*)(void*)>(iv, 34)(iv); }        // 0x688200
    bool VehIsHeli(void* iv) {                                                                // class == *0x92C4F4
        const uint32_t* c = VCall<const uint32_t* (__thiscall*)(void*)>(iv, 17)(iv);         // 0x688080
        uint32_t cls = 0, heli = 0;
        return c && Mem::Read((uintptr_t)c, cls) && Mem::Read(0x92C4F4, heli) && cls == heli;
    }
    // A cop of OUR pursuit saw us in the last 7 s (the game's own rule, without any co-op hold)
    bool SeenByOwnCops(void* pursuit) {
        void** cops = nullptr; int n = 0;
        if (!Mem::Read((uintptr_t)pursuit + 0x18, cops) || !Mem::Read((uintptr_t)pursuit + 0x20, n) || !cops || n <= 0 || n > 64) return false;
        for (int i = 0; i < n; ++i) {
            void* c = nullptr;
            if (!Mem::Read((uintptr_t)&cops[i], c) || !IsVehicle(c) || !VehActive(c)) continue;
            if (VCall<bool(__thiscall*)(void*)>(c, 31)(c)) continue;                         // destroyed
            if (IsRetargeted(c)) continue;                                                   // it sees the other player
            void* pai = Find(c, 0x4038E0);
            if (pai && VCall<float(__thiscall*)(void*)>(pai, 29)(pai) <= SharedPursuit::SEEN_LIMIT_S) return true;
        }
        return false;
    }
    const char* StatusName(int s) {
        switch (s) { case -1: return "none"; case PS_CHASE: return "chase"; case PS_BACKUP: return "backup";
                     case PS_COOLDOWN: return "cooldown"; case PS_BUSTED: return "busted"; case PS_EVADED: return "escaped"; }
        return "?";
    }
    // a mirror of one of the other player's cops (spawned here, driven by their snapshots)
    bool IsPeerCop(const Mirror& m, bool inPursuitOnly) {
        if (!m.used || !m.iv || !m.n || m.racer || m.bound) return false;
        uint16_t f = m.s[m.n - 1].e.flags;
        return (f & 1) && !(f & TE_WRECKED) && (!inPursuitOnly || (f & 4)) && IsVehicle(m.iv) &&   // a wreck there is no cop here
               !(m.wreckSent && VCall<bool(__thiscall*)(void*)>(m.iv, 31)(m.iv));                   // nor one we wrecked here (until theirs says so)
    }
    // a copy of their cops that can see or bust us: still a live cop there (sent in the last 1.2 s - a car the
    // other game removed, e.g. a wreck left from an older pursuit, is no longer sent) and not a wreck here either
    // (reported: wrecked cops on the road still saw us and started a pursuit)
    // the cops of the player who owns this copy may start a pursuit on us now (where we are with that player)
    bool PursuitChallengeShared() { return g_sp.pursuitChallenge; }
    bool OwnerCopsEngage(int owner) { return owner >= 0 && owner < MAX_PLAYERS && g_sp.copsEngage[owner]; }
    bool PeerCopCanSee(const Mirror& m) {
        if (!IsPeerCop(m, false) || !VehActive(m.iv) || !OwnerCopsEngage(m.owner)) return false;
        if (g_lastTrafficPkt - m.lastSeen > 1200) return false;   // cops share packet slots in turns: a live one can miss ~0.5 s
        return !VCall<bool(__thiscall*)(void*)>(m.iv, 31)(m.iv);                    // destroyed here
    }
    // The game's own sight test for its cops (AIVehicleCopCar::CanSeeTarget 0x416540): the segment between the two
    // cars, both raised 0.5 m, through WCollisionMgr::CheckHitWorld 0x7854B0 (thiscall on a {0, 3} manager;
    // (const Vector4 seg[2], WorldCollisionInfo& (ctor 0x4048C0), mask 3); nonzero: something in the way).
    // Without it their cops saw us through buildings (the user). Kept 300 ms per cop; a helicopter always sees.
    bool WorldBlocksSight(const float* a, const float* b) {
        __try {
            uint32_t mgr[2] = { 0, 3 };
            alignas(16) float seg[8] = { a[0], a[1] + 0.5f, a[2], 1.f, b[0], b[1] + 0.5f, b[2], 1.f };
            alignas(16) uint8_t info[0x100] = {};
            ((void(__thiscall*)(void*))0x4048C0)(info);
            return ((int(__thiscall*)(void*, const float*, void*, unsigned))0x7854B0)(mgr, seg, info, 3) != 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    struct PeerCopSight { uint16_t id; DWORD at; bool clear; };
    PeerCopSight g_peerCopSight[32] = {};
    bool PeerCopHasSight(const Mirror& m, const float* cp, const float* mp) {
        if (VehIsHeli(m.iv)) return true;
        DWORD now = GetTickCount();
        int slot = 0;
        for (int i = 0; i < 32; ++i) {
            if (g_peerCopSight[i].id == m.id && g_peerCopSight[i].at) {
                if (now - g_peerCopSight[i].at < 300) return g_peerCopSight[i].clear;
                slot = i; break;
            }
            if ((int)(g_peerCopSight[i].at - g_peerCopSight[slot].at) < 0) slot = i;
        }
        bool clear = !WorldBlocksSight(cp, mp);
        g_peerCopSight[slot] = PeerCopSight{ m.id, now ? now : 1, clear };
        return clear;
    }
    // when each of the other player's cops last saw us in our current pursuit (minimap: SharedPursuit::PeerCopOnOurMap)
    struct PeerCopSeen { uint16_t id; DWORD at; };
    PeerCopSeen g_peerCopSeen[32] = {};
    void NotePeerCopSawUs(uint16_t id, DWORD now) {
        int freeSlot = -1, oldest = 0;
        for (int i = 0; i < 32; ++i) {
            if (g_peerCopSeen[i].id == id) { g_peerCopSeen[i].at = now ? now : 1; return; }
            if (!g_peerCopSeen[i].id && freeSlot < 0) freeSlot = i;
            if ((int)(g_peerCopSeen[i].at - g_peerCopSeen[oldest].at) < 0) oldest = i;
        }
        int s = freeSlot >= 0 ? freeSlot : oldest;
        g_peerCopSeen[s] = PeerCopSeen{ id, now ? now : 1 };
    }
    bool PeerCopSawUs(uint16_t id, DWORD now, uint32_t* since) {
        for (auto& x : g_peerCopSeen) if (x.id == id && x.at) { *since = now - x.at; return true; }
        return false;
    }
    void ForgetPeerCopsSawUs() { for (auto& x : g_peerCopSeen) x = PeerCopSeen{}; }
    // every copy of their cops that sees us now (chased): remembered for the minimap
    void NotePeerCopsSeeingUs(void* me, DWORD now) {
        void* rb = me ? RigidBodyOf(me) : nullptr;
        if (!rb) return;
        const float* mp = RB_GetVec(rb, RB_GetPosition);
        for (auto& m : g_mirrors) {
            if (!PeerCopCanSee(m)) continue;
            void* crb = RigidBodyOf(m.iv);
            if (!crb) continue;
            const float* cp = RB_GetVec(crb, RB_GetPosition);
            float d = Dist(cp, mp);
            if (!(d <= SharedPursuit::PEER_COP_SEES_PLAYER_M)) continue;
            float fwd[3] = {};
            VCall<void(__thiscall*)(void*, float*)>(crb, 13 /*GetForwardVector*/)(crb, fwd);
            float to[3] = { mp[0] - cp[0], mp[1] - cp[1], mp[2] - cp[2] };
            float facing = d > 0.01f ? (fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2]) / d : 1.f;
            if (SharedPursuit::PeerCopSpotsWanted((m.s[m.n - 1].e.flags & 4) != 0, d, facing) && PeerCopHasSight(m, cp, mp)) NotePeerCopSawUs(m.id, now);
        }
    }
    // The nearest copy of their cops (any, chasing or not) and our speed. Returns its id, or -1.
    int NearestPeerCop(void* me, float* distOut, float* speedOut) {
        void* rb = me ? RigidBodyOf(me) : nullptr;
        if (!rb) return -1;
        const float* mp = RB_GetVec(rb, RB_GetPosition);
        const float* mv = RB_GetVec(rb, RB_GetLinearVelocity);
        if (speedOut) *speedOut = sqrtf(mv[0] * mv[0] + mv[1] * mv[1] + mv[2] * mv[2]);
        int best = -1; float bd = 1e9f;
        for (auto& m : g_mirrors) {
            if (!PeerCopCanSee(m) || VehIsHeli(m.iv)) continue;                 // a helicopter busts nobody
            void* crb = RigidBodyOf(m.iv);
            if (!crb) continue;
            const float* cp = RB_GetVec(crb, RB_GetPosition);
            float d = Dist(cp, mp);
            if (d < bd && (d > SharedPursuit::PEER_COP_LET_GO_M || PeerCopHasSight(m, cp, mp))) { bd = d; best = (int)m.id; }   // (a wall between: no bust)
        }
        if (best >= 0 && distOut) *distOut = bd;
        return best;
    }
    // One of the other player's cops (its copy here, at its local interpolated place - not the owner's
    // remote coordinates or a traffic id) sees us while we are already wanted. Returns its id, or -1.
    // chasingNotices: a cop chasing there counts (SharedPursuit::ChasingCopNotices: not while we are parked at heat 1).
    int PeerCopSpottingUs(void* me, float* distOut, bool chasingNotices) {
        void* rb = me ? RigidBodyOf(me) : nullptr;
        if (!rb) return -1;
        const float* mp = RB_GetVec(rb, RB_GetPosition);
        for (auto& m : g_mirrors) {
            if (!PeerCopCanSee(m)) continue;
            bool chasingThere = (m.s[m.n - 1].e.flags & 4) != 0;
            if (chasingThere && !chasingNotices) continue;
            void* crb = RigidBodyOf(m.iv);
            if (!crb) continue;
            const float* cp = RB_GetVec(crb, RB_GetPosition);
            float d = Dist(cp, mp);
            if (!(d <= SharedPursuit::PEER_COP_SEES_PLAYER_M)) continue;
            float fwd[3] = {};
            VCall<void(__thiscall*)(void*, float*)>(crb, 13 /*GetForwardVector*/)(crb, fwd);
            float to[3] = { mp[0] - cp[0], mp[1] - cp[1], mp[2] - cp[2] };
            float facing = d > 0.01f ? (fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2]) / d : 1.f;
            if (SharedPursuit::PeerCopSpotsWanted(chasingThere, d, facing) && PeerCopHasSight(m, cp, mp)) {
                if (distOut) *distOut = d;
                return (int)m.id;
            }
        }
        return -1;
    }
}

namespace {
    uint32_t g_bustedEvent = 0;      // we were busted in this run of this event (coopwin.inl clears it)
    // GManager stats (roadblock.inl counts the other player's roadblocks we drive through)
    constexpr uintptr_t GManagerPtr = 0x91E00C, GM_SetStat = 0x5EDA20, GM_GetStat = 0x5EDBC0;
    constexpr uintptr_t S_Roadblocks = 0x892B98, S_Spikes = 0x892B7C;
    void SetStat(uintptr_t name, float v) {
        void* gm = nullptr;
        if (Mem::Read(GManagerPtr, gm) && gm) ((void(__thiscall*)(void*, const char*, float))GM_SetStat)(gm, (const char*)name, v);
    }
}
// busted in this run of the current event (event.inl: a restart from the other player is not queued then)
static bool LocalBustedThisRun() {
    uint32_t ev = Game::CurrentEventHash();
    return ev && g_bustedEvent == ev;
}

static void ForgetNoPerpLogged() {
    for (void*& p : g_noPerpLogged) p = nullptr;
    g_noPerpNext = 0;
}

static void SharedPursuitTickImpl(bool connected, const Net::Snapshot& peer) {
    using namespace SharedPursuit;
    DWORD now = GetTickCount();
    static DWORD next = 0;
    if (!Tick::Due(now, next)) return;
    next = now + 50;
    // (in the prologue only while both are on the same step of its chain: their cops must not reach a player
    // who is in another scripted part of it)
    Game::PrologueState pst = Game::PrologueNow();
    bool on = connected && g_coopLinked && Prologue::SameStep(pst.inPrologue, pst.step, PeerPrologue());
    SharedPursuit::Place place = on ? SharedPlaceNow(peer) : SharedPursuit::Place::None;
    bool freeRoam = on && FreeRoamHere();
    bool sameEvent = place == SharedPursuit::Place::SameEvent;
    // The other players: the primary partner first, then the extras.
    struct Other { int slot; const Net::Snapshot* s; SharedPursuit::Place place; };
    Other others[MAX_PLAYERS]; int nOthers = 0;
    others[nOthers++] = { Net::PrimarySlot(), &peer, place };
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        if (k == Net::SelfSlot() || k == Net::PrimarySlot()) continue;
        if (!on || !Net::ExtraConnected(k) || !Net::ExtraLatest(k).valid ||
            !Prologue::SameStep(pst.inPrologue, pst.step, PeerPrologue(k))) continue;
        const Net::Snapshot& xs = Net::ExtraLatest(k);
        others[nOthers++] = { k, &xs, SharedPlaceNow(xs) };
    }
    // A Challenge Series pursuit (race type 8) is open-world driving with cops and no opponents: there their
    // cops engage us as in free roam.
    bool pcShared = false;
    bool anySameEvent = sameEvent;
    for (int i = 1; i < nOthers; ++i) anySameEvent = anySameEvent || others[i].place == SharedPursuit::Place::SameEvent;
    bool here = freeRoam || anySameEvent;
    if (anySameEvent) {
        void* rs = nullptr; void* parms = nullptr;
        if (Mem::Read(0x91E000, rs) && rs && Mem::Read((uintptr_t)rs + 0x1968, parms) && parms)
            pcShared = ((int(__thiscall*)(void*))0x5FAA20)(parms) == CoopRace::kTypePursuitChallenge;
    }
    g_sp.pursuitChallenge = pcShared;
    bool openWorld = OpenWorldShared(freeRoam, place, pcShared);
    // results / win / Continue screens: no bust meter, nothing new starts (see PursuitFrozenForResults)
    bool resultsFreeze = false;
    {
        bool done = false; uint32_t ev = Game::CurrentEventHash();
        if (ev) if (void* ri = RacerInfoOfLocal()) {
            uint8_t fin = 0; uint32_t outs = 0;
            Mem::Read((uintptr_t)ri + 0x21, fin); Mem::Read((uintptr_t)ri + 0x1C, outs);
            done = fin || outs;
        }
        // busted in this run: the event is over for us (its race-over menu is up while the world runs on in
        // co-op) - no second bust there, and nobody's cops start a pursuit on us until a restart
        if (ev && g_bustedEvent == ev) done = true;
        bool screen = FEScreens::IsPushed("PostRace_Results.fng") || FEScreens::IsPushed("PostRace_Pursuit.fng") ||
                      FEScreens::IsPushed("PostRace_MilestoneRewards.fng") || FEScreens::IsPushed("InGamePhotoMaster.fng");
        resultsFreeze = Game::GameFlowState() == 6 && PursuitFrozenForResults(ev != 0, done, screen);
        static bool lastFreeze = false;
        if (resultsFreeze != lastFreeze) {
            lastFreeze = resultsFreeze;
            LOG("Pursuit: %s", resultsFreeze ? "results screen - pursuit and bust meter frozen for us" : "results closed - pursuit runs again");
        }
        if (resultsFreeze) openWorld = false;
        g_pursuitFrozen = resultsFreeze && connected;
    }
    g_sp.peerCopsShown = here && !resultsFreeze;
    // their cops spot / hit / bust us: free roam, a pursuit challenge, and any event both of us are in
    {
        uint8_t stage = Game::RaceStage();
        bool engage = SharedPursuit::PeerCopsEngage(openWorld, place, resultsFreeze, NisActive(),
                                                    stage == 1 || stage == CoopRace::kStageLoadHeld);
        if (engage != g_sp.peerCopsEngage && (engage || g_sp.peerCopsEngage))
            LOG("Pursuit: the other player's cops %s", engage ? (openWorld ? "can start a pursuit on us (open world)"
                                                                         : "can start a pursuit on us in this event too")
                                                          : "no longer start a pursuit on us");
        g_sp.peerCopsEngage = engage;
        for (bool& e : g_sp.copsEngage) e = false;
        g_sp.copsEngage[Net::PrimarySlot()] = engage;
        g_sp.anyCopsEngage = engage;
        for (int i = 1; i < nOthers; ++i) {     // the extra players' cops: where we are with each of them
            bool ow = !resultsFreeze && OpenWorldShared(freeRoam, others[i].place, pcShared);
            bool e = SharedPursuit::PeerCopsEngage(ow, others[i].place, resultsFreeze, NisActive(),
                                                   stage == 1 || stage == CoopRace::kStageLoadHeld);
            g_sp.copsEngage[others[i].slot] = e;
            g_sp.anyCopsEngage = g_sp.anyCopsEngage || e;
        }
    }
    {
        static SharedPursuit::Place lastPlace = SharedPursuit::Place::None;
        if (place != lastPlace && on) {
            if (place == SharedPursuit::Place::SameEvent) LOG("Pursuit: both in event %08X - their cops engage us, each pursuit is that player's own", Game::CurrentEventHash());
            else if (lastPlace == SharedPursuit::Place::SameEvent) LOG("Pursuit: no longer in the same event");
        }
        lastPlace = place;
    }
    // A pursuit in a race must still be able to spawn cops next to the other player: this flag is
    // the local pursuit, wherever we are.
    void* meAll = LocalVehicle();
    void* pursuitAll = meAll ? PursuitOf(meAll) : nullptr;
    g_localChased = pursuitAll != nullptr;
    if ((resultsFreeze || DEV_ON(g_noBust)) && pursuitAll && PRead<float>(pursuitAll, P_BustTimer) > 0.f)
        PWrite<float>(pursuitAll, P_BustTimer, 0.f);       // results screen (or the test's 'nobust'): no bust meter (slot 79's own reset)
    if (DEV_ON(g_noBust)) if (void* me = LocalVehicle()) RepairCar(me, "test: nobust - our car kept whole (a totaled car is busted)");
    g_sp.localBusted = pursuitAll && (PRead<uint8_t>(pursuitAll, P_PerpBusted) || PRead<int>(pursuitAll, P_Status) == PS_BUSTED);
    if (g_sp.localBusted)
        if (uint32_t ev = Game::CurrentEventHash()) g_bustedEvent = ev;   // this run of the event is lost - for us only
    {   // Restart on the race-over menu after a bust doesn't raise the restart flag (coopwin.inl's new-run reset
        // misses it): that menu closing back to the race (Restart; Quit leaves the event) starts a new run
        static bool sawRaceOver = false;
        uint32_t ev = Game::CurrentEventHash();
        bool bustedRun = ev && g_bustedEvent == ev;
        bool menu = FEScreens::IsPushed("Pause_Main.fng");
        bool bustedNow = g_sp.localBusted;
        if (!bustedRun) sawRaceOver = false;
        else if (menu) sawRaceOver = true;
        else if (sawRaceOver && !bustedNow && FEScreens::IsPushed("HUD_SingleRace.fng")) {
            sawRaceOver = false; g_bustedEvent = 0;
            LOG("Pursuit: restarted from the race-over menu - a new run, the pursuit runs again");
        }
    }
    void* me = here ? meAll : nullptr;
    void* pursuit = here ? pursuitAll : nullptr;

    // Our own spike hit: a new punctured tyre (ISpikeable 0x68CC70 holds a byte per tyre at +0x1C, set by
    // DamageRacer::Puncture 0x69C730, which SpikeStrip::OnCollide calls). The others get it in CarState::pad2[1]
    {
        static void* lastCar = nullptr; static int before = 0;
        int n = 0;
        if (void* sp = meAll ? Find(meAll, 0x68CC70) : nullptr) {
            for (int i = 0; i < 4; ++i) if (PRead<uint8_t>(sp, 0x1C + i)) ++n;
        }
        if (meAll != lastCar) { lastCar = meAll; before = n; }          // another car: not a hit
        if (Notice::NewPuncture(before, n)) {
            g_spikeHitAt = now; g_spikeHave = true;
            LOG("Spikes: our tyre was punctured (%d of 4) - the others get the notice", n);
        }
    }
    // "<name> got busted" / "<name> hit spikes" / "<name> escaped the cops" for every OTHER player's event (never our own: the one it
    // happens to sees no notice)
    static bool wasBusted[MAX_PLAYERS] = {}, wasSpike[MAX_PLAYERS] = {}, wasCool[MAX_PLAYERS] = {};
    if (!on) { memset(wasBusted, 0, sizeof wasBusted); memset(wasSpike, 0, sizeof wasSpike); memset(wasCool, 0, sizeof wasCool); }
    if (on) {
        auto see = [&](int k, bool linked, const Net::Snapshot& sn, const std::string& nm) {
            bool b = linked && sn.valid && (sn.s.pursuitFlags & PURSUIT_BUSTED) != 0;
            bool sp = linked && sn.valid && sn.s.hasCar && (sn.s.pad2[1] & Notice::SpikeStateBit) != 0;
            if (sp && now - sn.recvTick >= 1500) sp = wasSpike[k];       // packets stalled: keep the state, no second notice
            bool esc = linked && sn.valid && (sn.s.pursuitFlags & PURSUIT_ESCAPED) != 0;
            if (Notice::Rose(wasCool[k], esc)) {
                LOG("Notice: %s escaped the cops - shown to us", nm.c_str());
                Game::QueueNotice(Notice::About(nm, "escaped the cops"), false);
            }
            if (Notice::Rose(wasBusted[k], b)) {
                LOG("Notice: %s got busted - shown to us", nm.c_str());
                Game::QueueNotice(Notice::About(nm, "got busted"), true, Game::IconCops);
            }
            if (Notice::Rose(wasSpike[k], sp)) {
                LOG("Notice: %s hit spikes - shown to us", nm.c_str());
                Game::QueueNotice(Notice::About(nm, "hit spikes"), true);
            }
        };
        int ps = Net::PrimarySlot();
        see(ps, connected, peer, Net::Stats().peerName);
        for (int k = 0; k < MAX_PLAYERS; ++k) {
            if (k == ps || k == Net::SelfSlot()) continue;
            bool c = Net::ExtraConnected(k);
            see(k, c, c ? Net::ExtraLatest(k) : peer, c ? Net::ExtraName(k) : std::string());
        }
    }
    // "<name> spotted by the police", on every OTHER player's screen (not the spotted one's own): for each player
    // whose own pursuit starts in free roam, once in 15 s
    if (on) {
        static bool was[MAX_PLAYERS + 1] = {};      // net slots, then us
        bool act[MAX_PLAYERS + 1] = {}, free[MAX_PLAYERS + 1] = {};
        std::string name[MAX_PLAYERS + 1];
        auto chased = [](const Net::Snapshot& p) { return p.valid && (p.s.pursuitFlags & PURSUIT_ACTIVE) && p.s.gameFlowState == 6; };
        int ps = Net::PrimarySlot();
        if (connected && chased(peer)) { act[ps] = true; free[ps] = !peer.s.eventHash; name[ps] = Net::Stats().peerName; }
        for (int k = 0; k < MAX_PLAYERS; ++k) {
            if (k == ps || k == Net::SelfSlot() || !Net::ExtraConnected(k)) continue;
            const Net::Snapshot& xs = Net::ExtraLatest(k);
            if (chased(xs)) { act[k] = true; free[k] = !xs.s.eventHash; name[k] = Net::ExtraName(k); }
        }
        act[MAX_PLAYERS] = pursuit != nullptr; free[MAX_PLAYERS] = !Game::CurrentEventHash(); name[MAX_PLAYERS] = g_cfg.playerName;
        static DWORD lastSaid = 0;
        for (int i = 0; i <= MAX_PLAYERS; ++i) {
            if (!act[i] || was[i] || !free[i] || i == MAX_PLAYERS || (lastSaid && now - lastSaid <= 15000)) continue;   // i == MAX_PLAYERS is us
            lastSaid = now;
            LOG("Notice: %s spotted by the police - shown to us", name[i].c_str());
            Game::QueueNotice((name[i].empty() ? std::string("A player") : name[i]) + " spotted by the police", true, Game::IconCops);
            break;
        }
        memcpy(was, act, sizeof(was));
    }
    // ---- the other player's cops spot us too: a chasing one we drive past, or a patrol one we speed past ----
    if (me && !pursuit && g_sp.anyCopsEngage) {
        static DWORD nextSpot = 0;
        void* myRb = RigidBodyOf(me);
        if (myRb && Tick::Due(now, nextSpot)) {
            const float* mp = RB_GetVec(myRb, RB_GetPosition);
            const float* mv = RB_GetVec(myRb, RB_GetLinearVelocity);
            float speed = sqrtf(mv[0] * mv[0] + mv[1] * mv[1] + mv[2] * mv[2]);
            float heat = 0.f;
            if (void* pp = Find(me, IPerpetratorHandle)) heat = VCall<float(__thiscall*)(void*)>(pp, 1)(pp);
            for (auto& m : g_mirrors) {
                if (!PeerCopCanSee(m)) continue;
                void* rb = RigidBodyOf(m.iv);
                if (!rb) continue;
                const float* cp = RB_GetVec(rb, RB_GetPosition);
                float d = Dist(cp, mp);
                if (m.s[m.n - 1].e.flags & 4) {          // a cop in a pursuit there
                    if (d >= SharedPursuit::PEER_COP_SEES_PLAYER_M || !PeerCopHasSight(m, cp, mp)) continue;
                    if (!SharedPursuit::ChasingCopNotices(speed, heat)) {   // it passes a parked car at heat 1
                        static DWORD nextIgnoreLog = 0;
                        if (Tick::Due(now, nextIgnoreLog)) {
                            nextIgnoreLog = now + 10000;
                            LOG("Pursuit: %s's chasing cop %u passes us (%.0f m, %.0f km/h, heat %.1f) - not noticed", PlayerLogName(m.owner).c_str(), (unsigned)m.id, d, speed * 3.6f, heat);
                        }
                        continue;
                    }
                    nextSpot = now + 15000;
                    bool ok = DebugForcePursuitImpl();
                    LOG("Pursuit: %s's cop %u spotted us (%.0f m, %.0f km/h, heat %.1f) - %s", PlayerLogName(m.owner).c_str(), (unsigned)m.id, d, speed * 3.6f, heat,
                        ok ? "starting a pursuit on us" : "no cop manager");
                    break;
                }
                // a patrol cop there: it sees us speeding past it (the game's own spotting only knows its own player)
                float fwd[3] = {};
                VCall<void(__thiscall*)(void*, float*)>(rb, 13 /*GetForwardVector*/)(rb, fwd);
                float to[3] = { mp[0] - cp[0], mp[1] - cp[1], mp[2] - cp[2] };
                float facing = d > 0.01f ? (fwd[0] * to[0] + fwd[1] * to[1] + fwd[2] * to[2]) / d : 1.f;
                if (d <= SharedPursuit::PATROL_SEES_M) {   // reported: their patrol cops never chase us - why not, when one is close
                    static DWORD nextNearLog = 0;
                    if (Tick::Due(now, nextNearLog)) {
                        nextNearLog = now + 10000;
                        LOG("Pursuit: %s's patrol cop %u is %.0f m from us (%s of it, %.0f km/h, heat %.1f) - %s", PlayerLogName(m.owner).c_str(), (unsigned)m.id, d,
                            facing >= 0.f ? "in front" : "behind", speed * 3.6f, heat,
                            !SharedPursuit::PatrolCopSpotsPlayer(d, facing, speed, heat) ? "not speeding / not seen" :
                            PeerCopHasSight(m, cp, mp) ? "it sees us" : "a wall between");
                    }
                }
                if (SharedPursuit::PatrolCopSpotsPlayer(d, facing, speed, heat) && PeerCopHasSight(m, cp, mp)) {
                    nextSpot = now + 15000;
                    bool ok = DebugForcePursuitImpl();
                    LOG("Pursuit: %s's patrol cop %u saw us (%.0f m, %.0f km/h, heat %.1f) - %s", PlayerLogName(m.owner).c_str(), (unsigned)m.id, d, speed * 3.6f, heat,
                        ok ? "starting a pursuit on us" : "no cop manager");
                    break;
                }
            }
        }
    }

    // ---- our own pursuit, as the others see it (their bars, notices, logs) ----
    g_sp.flags = 0; g_sp.bar = 0; g_sp.barKind = 0;
    bool busted = false, bailed = false;
    int status = -1;
    float left = 0.f;
    if (pursuit) {
        busted = PRead<uint8_t>(pursuit, P_PerpBusted) != 0;
        bailed = PRead<uint8_t>(pursuit, P_Bailed) != 0;
        status = PRead<int>(pursuit, P_Status);
        left = PRead<float>(pursuit, P_CoolLeft);
        if (!busted && !bailed && status != PS_BUSTED && status != PS_EVADED) {
            g_sp.flags |= PURSUIT_ACTIVE;
            // seen: local cops only (vanilla). Mirrored peer cops never fill or empty our evade bar by themselves.
            if (SeenByOwnCops(pursuit)) g_sp.flags |= PURSUIT_SEEN;
            if (status == PS_COOLDOWN) g_sp.flags |= PURSUIT_COOLDOWN;
            // the other player's cops see us too (our game knows only its own): a cop of theirs next to us keeps
            // us in the chase, and in cooldown it spots us again - the game's own "seen" (time since seen 0).
            // A chasing one of theirs passes us parked at heat 1 (ChasingCopNotices), as when we are not wanted.
            {
                float d = -1.f;
                void* mrb = me ? RigidBodyOf(me) : nullptr;
                const float* mv = mrb ? RB_GetVec(mrb, RB_GetLinearVelocity) : nullptr;
                float speed = mv ? sqrtf(mv[0] * mv[0] + mv[1] * mv[1] + mv[2] * mv[2]) : 0.f;
                float heat = 0.f;
                if (void* pp = me ? Find(me, IPerpetratorHandle) : nullptr) heat = VCall<float(__thiscall*)(void*)>(pp, 1)(pp);
                if (me && g_sp.anyCopsEngage) NotePeerCopsSeeingUs(me, now);
                int id = (me && g_sp.anyCopsEngage) ? PeerCopSpottingUs(me, &d, SharedPursuit::ChasingCopNotices(speed, heat)) : -1;
                bool hidingNow = status == PS_COOLDOWN && me && [&] {
                    void* hp = Find(me, IPerpetratorHandle);
                    return hp && (PRead<uint8_t>(hp, PERP_HiddenCar) || PRead<uint8_t>(hp, PERP_HiddenHeli));
                }();
                uint32_t sinceHit = g_sp.peerCopHitAt ? now - g_sp.peerCopHitAt : 0xFFFFFFFFu;
                if (SharedPursuit::PeerCopKeepsUsSeen(true, hidingNow, g_sp.anyCopsEngage, id >= 0, sinceHit)) {
                    bool ownSeen = (g_sp.flags & PURSUIT_SEEN) != 0;
                    PWrite<float>(pursuit, P_SinceSeen, 0.f);
                    g_sp.flags |= PURSUIT_SEEN;
                    if (!g_sp.peerSpotting || now - g_sp.peerSpotLog > 5000) {
                        g_sp.peerSpotLog = now;
                        if (id >= 0) LOG("Pursuit: the other player's cop %d sees us (%.0f m, %s)%s", id, d,
                                         status == PS_COOLDOWN ? "in cooldown - back to the chase" : "chase",
                                         ownSeen ? " - our cops see us too" : "");
                        else LOG("Pursuit: we rammed the other player's cop - seen (%s)", status == PS_COOLDOWN ? "cooldown ends" : "chase");
                    }
                    g_sp.peerSpotting = true;
                } else if (g_sp.peerSpotting) {
                    g_sp.peerSpotting = false;
                    LOG("Pursuit: the other player's cops no longer see us%s", hidingNow ? " (hiding spot)" : "");
                }
            }
            {   // their cops bust us too: one next to us while we are (nearly) stopped fills our bust meter
                float d = -1.f, speed = 99.f;
                int id = (me && g_sp.anyCopsEngage && status != PS_COOLDOWN) ? NearestPeerCop(me, &d, &speed) : -1;
                bool pinned = id >= 0 && SharedPursuit::PeerCopPinsUs(d, speed, g_sp.peerPinned);
                g_sp.peerPinned = pinned;
                float dt = g_sp.peerBustAt ? (now - g_sp.peerBustAt) / 1000.f : 0.f;
                g_sp.peerBustAt = now;
                if (dt > 1.f || pursuit != g_sp.peerBustPursuit) g_sp.peerBust = 0.f;
                g_sp.peerBustPursuit = pursuit;   // not ticked for a while: a new pursuit (or a pause), start empty
                bool was = g_sp.peerBust > 0.f;
                g_sp.peerBust = SharedPursuit::PeerCopBustStep(g_sp.peerBust, pinned, dt);
                if (DEV_ON(g_noBust)) g_sp.peerBust = 0.f;   // test: 'nobust' also keeps the partner's cops from busting us
                if (g_sp.peerBust > 0.f && PRead<float>(pursuit, P_BustTimer) < g_sp.peerBust)
                    PWrite<float>(pursuit, P_BustTimer, g_sp.peerBust);   // past BUSTED_AT_S the game busts us itself
                if (pinned && (!was || now - g_sp.peerBustLog > 3000)) {
                    g_sp.peerBustLog = now;
                    LOG("Pursuit: the other player's cop %d is on us (%.0f m, %.0f km/h) - bust meter %.1f s", id, d, speed * 3.6f, g_sp.peerBust);
                } else if (was && g_sp.peerBust <= 0.f) LOG("Pursuit: away from the other player's cops - their bust meter drained");
            }
        }
        {   // our bar for the other player's screen (after the "seen" above: their cops count too): exactly what our
            // own meter shows - LocalPlayer::UpdateHud (0x6F1946) gives the board busted ? 1 : min(TimeUntilBusted, 0.99)
            // (AIPursuit::TimeUntilBusted 0x40AEC0: the bust timer over a base the pursuit task sets from the cops'
            // distance, our speed and the time unseen - not a plain timer ratio, which left the strip empty or jumping)
            float t = SharedPursuit::MeterWithPeerBust(((float(__thiscall*)(void*))0x40AEC0)(pursuit), g_sp.peerBust);
            SharedPursuit::Bar b = SharedPursuit::BarFromMeter((g_sp.flags & PURSUIT_ACTIVE) != 0, status == PS_COOLDOWN, busted, t,
                left, PRead<float>(pursuit, P_CoolNeed));
            g_sp.bar = b.value; g_sp.barKind = b.kind;
        }
        if (busted) g_sp.flags |= PURSUIT_BUSTED;
    }
    // an escape is the game's own EVADED status (not a pursuit that merely stopped being sent, e.g. leaving free roam)
    // (the EVADED status lasts a few ms and a slow frame can skip it: a cooldown that ends with the pursuit gone while
    // we are still in the world counts too; leaving free roam makes `here` false, so that is no escape)
    if ((status == PS_EVADED && g_sp.lastStatus != PS_EVADED) ||
        (here && status < 0 && (g_sp.lastStatus == PS_COOLDOWN || g_sp.lastStatus == PS_EVADED))) { g_escAt = now; g_escHave = true; }
    if (Notice::SpikeHeld(now, g_escAt, g_escHave)) g_sp.flags |= PURSUIT_ESCAPED;
    if (status != g_sp.lastStatus) {
        if (on && (status >= 0 || g_sp.lastStatus >= 0))
            LOG("Pursuit: ours %s -> %s", StatusName(g_sp.lastStatus < -1 ? -1 : g_sp.lastStatus), StatusName(status));
        g_sp.lastStatus = status;
    }
    if (!(g_sp.flags & PURSUIT_ACTIVE)) { ForgetPeerCopsSawUs(); g_sp.peerBust = 0.f; g_sp.peerPinned = false; }   // a new pursuit: their cops have to find us again
    if (!pursuit || !busted) g_sp.lastBustedPursuit = nullptr;   // the next pursuit may get the same address
    if (pursuit && busted && pursuit != g_sp.lastBustedPursuit) {
        g_sp.lastBustedPursuit = pursuit;
        if (on) LOG("Pursuit: we were busted - our own pursuit; the other players' go on");
    }
    if (!on) {
        // alone again (they left / disconnected): our pursuit is the plain game's from here on
        if (g_sp.peerSpotting || g_sp.peerCopHitAt || g_sp.peerBust > 0.f)
            LOG("Pursuit: the other player is gone - their cops no longer see or bust us");
        g_sp.peerBust = 0.f; g_sp.peerBustAt = 0; g_sp.peerPinned = false; g_sp.peerCopsEngage = false;
        for (bool& e : g_sp.copsEngage) e = false;
        g_sp.anyCopsEngage = false;
        g_sp.peerCopHitAt = 0; g_sp.peerSpotting = false;
        ForgetPeerCopsSawUs();
        return;
    }

    // status line every 5 s while either of you is chased
    static DWORD nextLog = 0;
    if ((pursuit || (peer.valid && (peer.s.pursuitFlags & PURSUIT_ACTIVE))) && Tick::Due(now, nextLog)) {
        nextLog = now + 5000;
        uint8_t pf = peer.valid ? peer.s.pursuitFlags : 0;
        LOG("Pursuit: here %s%s, %.1f s cooldown left, heat %.1f | there %s%s, heat %.1f",
            StatusName(status), (g_sp.flags & PURSUIT_SEEN) ? " seen" : "", left, Game::LocalPursuitHeat() / 10.f,
            (pf & PURSUIT_ACTIVE) ? ((pf & PURSUIT_COOLDOWN) ? "cooldown" : "chase") : (pf & PURSUIT_BUSTED) ? "busted" : "none",
            (pf & PURSUIT_SEEN) ? " seen" : "", peer.valid ? peer.s.pursuitHeat / 10.f : 0.f);
    }
}

// ---- cops of our pursuit go after whichever player is closer (SharedPursuit::CopChasesPeer) ----
// ---- the other players' pursuit strips under ours (bottom centre; peerbar.inl: copies of the game's own) ----
// One for each player chased in the same place as us (free roam, or the same event), the partner first, over
// the plain HUD only (not over menus, the map or a cutscene).
static void PeerBarTickImpl(bool connected, const Net::Snapshot& peer) {
    static int lastShown = -1;
    static const char* lastWhy = "";
    PeerBarWant w[MAX_PLAYERS - 1] = {};
    int n = 0;
    bool forced = PeerBarForced(w, &n);                       // test: fixed bars, no other player needed
    if (!forced) {
        // in a chase, or in its cooldown (12 Dec, the user: a player's strip vanished when their cooldown began)
        auto chased = [](const Net::Snapshot& p) {
            return p.valid && (p.s.pursuitBarKind == 1 || p.s.pursuitBarKind == 2) && SharedPlaceNow(p) != SharedPursuit::Place::None;
        };
        if (connected && chased(peer)) {
            w[n].value = peer.s.pursuitBar; w[n].kind = peer.s.pursuitBarKind; w[n].color = Game::PeerBlipColor();
            strncpy_s(w[n].tag, SlotTag(Net::PrimarySlot()), 3); ++n;
        }
        for (int k = 0; k < MAX_PLAYERS && n < MAX_PLAYERS - 1; ++k) {
            if (k == Net::SelfSlot() || k == Net::PrimarySlot() || !Net::ExtraConnected(k)) continue;
            const Net::Snapshot& xs = Net::ExtraLatest(k);
            if (chased(xs)) { w[n].value = xs.s.pursuitBar; w[n].kind = xs.s.pursuitBarKind; w[n].color = ExtraColor(k); strncpy_s(w[n].tag, SlotTag(k), 3); ++n; }
        }
    }
    // (1.8.0 asked FEScreens::ListAll for exactly the plain HUD - never true in a pursuit, so it never showed)
    const char* why = forced ? nullptr : !connected || !g_coopLinked ? "not linked"
                    : !n ? "nobody is chased here" : nullptr;
    if (!why) why = Game::GameFlowState() != 6 || !LocalVehicle() ? "not in the world" : NisActive() ? "a cutscene"
                    : g_sp.localBusted ? "we are busted"
                    : !FEScreens::IsPushed("HUD_SingleRace.fng") ? "no HUD"
                    : GameHudOff() ? "the game's HUD is off (look-back)"
                    : FEScreens::InGameMenuOpen() ? "a menu is open"
                    : nullptr;
    if (why && strcmp(why, lastWhy)) { lastWhy = why; if (n) LOG("Pursuit: the other players' bars not shown - %s", why); }
    if (why) n = 0;
    int own = 0;                         // our own meter on screen: 1 the chase, 2 the cooldown, 3 the chase + backup timer
    if (void* mp = n ? PursuitOf(LocalVehicle()) : nullptr) {
        int st = PRead<int>(mp, P_Status);
        own = st == PS_COOLDOWN ? 2 : st == PS_BACKUP ? 3 : st == PS_CHASE ? 1 : 0;
    }
    if (n && !forced && !SharedPursuit::PeerBarsShown(own)) {   // only while we are chased too
        if (strcmp(lastWhy, "we are not chased")) { lastWhy = "we are not chased"; LOG("Pursuit: the other players' bars not shown - we are not chased"); }
        n = 0;
    } else if (!why) lastWhy = "";   // (1.12.0 cleared it before this check: the line above was logged every frame)
    // in an event with no pursuit of ours the game shows no police HUD (a race): theirs neither
    if (n && !forced && own == 0 && SharedPursuit::EventHidesPeerBars(Game::CurrentEventHash() != 0, g_sp.pursuitChallenge)) n = 0;
    int shown = PeerBarNativeSet(w, n, own);   // (no copy of the meter: said in the log once, nothing shown)
    if (shown != lastShown) {
        lastShown = shown;
        if (shown) LOG("Pursuit: the other players' bars shown (%d)", shown); else LOG("Pursuit: the other players' bars hidden");
    }
}

// Every cop car that joins the world (newly listed, or active again) comes fresh: the game reuses
// its car objects and sometimes sent out a wreck (1.9.3). Not on the first look after a load (the
// cops standing there then are not new), not the partner's cop copies (repaired when we build them),
// and not a car active again where it went to sleep: that is the same wreck, not a reused car (a
// takedown came back to life and was paid again when the other player hit it).
static void RepairNewCops() {
    static void* seen[48] = {}; static float seenPos[48][3] = {}; static int nSeen = 0; static bool armed = false;
    static void* active[48] = {}; static int nActive = 0;
    if (Game::GameFlowState() != 6) { nSeen = nActive = 0; armed = false; return; }
    void* now[48] = {}; float nowPos[48][3] = {}; int n = 0;
    void* nowActive[48] = {}; int nNowActive = 0;
    void** b = nullptr;
    int cnt = ListSize(VL_AICOPS, &b);
    for (int i = 0; i < cnt && n < 48; ++i) {
        void* c = ListGet(VL_AICOPS, i);
        if (!c || !IsVehicle(c) || c == g_ghost || IsMirrorCar(c)) continue;
        void* rb = RigidBodyOf(c);
        const float* p = rb ? RB_GetVec(rb, RB_GetPosition) : nullptr;
        int k = 0;
        while (k < nSeen && seen[k] != c) ++k;
        bool known = k < nSeen;
        bool woke = known && p && Dist(p, seenPos[k]) < 30.f;   // asleep in place, active again
        // the place it went to sleep: an inactive car keeps its last active spot (the game may move it while asleep)
        bool keepOld = known && (!p || !VehActive(c));
        if (n < 48) { now[n] = c; if (keepOld) memcpy(nowPos[n], seenPos[k], 12); else if (p) memcpy(nowPos[n], p, 12); ++n; }
        if (!VehActive(c)) continue;
        bool wasActive = false;
        for (int j = 0; j < nActive && !wasActive; ++j) wasActive = active[j] == c;
        if (nNowActive < 48) nowActive[nNowActive++] = c;
        if (!wasActive && armed && !woke) {
            RepairCar(c, "a cop the game put back into the world");
            if (CopRammed(c)) { MarkCopRammed(c, false); LOG("Cops: a cop back in the world still counted as rammed - cleared"); }
        }
    }
    memcpy(seen, now, sizeof(seen)); memcpy(seenPos, nowPos, sizeof(seenPos)); nSeen = n;
    memcpy(active, nowActive, sizeof(active)); nActive = nNowActive; armed = true;
}

static void PursuitTickImpl(bool connected, const Net::Snapshot& peer) {
    double now = Net::LocalClockMs();
    if (g_nextPursuitCheck - now > 1000) g_nextPursuitCheck = now;   // sim clock restarted
    if (now < g_nextPursuitCheck) return;
    g_nextPursuitCheck = now + 400;
    RepairNewCops();
    __try { PeerCopRamTick(); } __except (EXCEPTION_EXECUTE_HANDLER) { g_ramPendingIv = nullptr; }
    ApplyPeerBreakers();
    void* me = LocalVehicle();
    // our pursuit whether or not the other player is still there: after a disconnect the cops we sent after
    // their car must come back to us. (Up to 1.7.14 the pursuit was looked up only while connected, so at a
    // disconnect they were "released" with no pursuit to put them back on us and kept chasing the other
    // player's car - our cooldown / hiding spot then never came, HIDDEN never showed.)
    void* ownPursuit = Game::GameFlowState() == 6 ? PursuitOf(me) : nullptr;
    void* pursuit = connected ? ownPursuit : nullptr;
    void* other = g_ghost;
    {   // one status line every 5 s while either of us is being chased
        static DWORD nextLog = 0;
        int n0 = 0; if (pursuit) Mem::Read((uintptr_t)pursuit + 0x20, n0);
        if ((pursuit || (peer.valid && peer.s.pursuitHeat > 0)) && Tick::Due(GetTickCount(), nextLog)) {
            nextLog = GetTickCount() + 5000;
            int mirrors = 0; for (auto& m : g_mirrors) if (m.used && m.iv && m.n && (m.s[m.n - 1].e.flags & 1)) ++mirrors;
            LOG("Pursuit: mine %s (%d cops, %d on the other player, heat %.1f) | theirs heat %.1f, %d of their cops shown here",
                pursuit ? "yes" : "no", n0, g_rtN, Game::LocalPursuitHeat() / 10.f, peer.valid ? peer.s.pursuitHeat / 10.f : 0.f, mirrors);
        }
    }
    bool peerInPursuit = peer.valid && peer.s.hasCar && peer.s.pursuitHeat > 0;
    void* otherRb = RigidBodyOf(other);
    void* myRb = RigidBodyOf(me);
    void* sim = SimOf(other);
    if (!pursuit || !peerInPursuit || !otherRb || !myRb || !sim) { ReleaseRetargets(ownPursuit); return; }

    void** cops = nullptr; int n = 0;
    Mem::Read((uintptr_t)pursuit + 0x18, cops);
    Mem::Read((uintptr_t)pursuit + 0x20, n);
    if (!cops || n <= 0 || n > 64) { ReleaseRetargets(pursuit); return; }
    const float* op = RB_GetVec(otherRb, RB_GetPosition);
    const float* mp = RB_GetVec(myRb, RB_GetPosition);

    // decide per cop (helicopters stay on us); ground cops only
    struct C { void* cop; float dMe; bool want; } c[64]; int nc = 0;
    for (int i = 0; i < n && nc < 64; ++i) {
        void* cop = nullptr;
        if (!Mem::Read((uintptr_t)&cops[i], cop) || !IsVehicle(cop) || !VehActive(cop) || VehIsHeli(cop)) continue;
        if (VCall<bool(__thiscall*)(void*)>(cop, 31)(cop)) continue;                 // destroyed
        void* rb = RigidBodyOf(cop);
        if (!rb) continue;
        const float* p = RB_GetVec(rb, RB_GetPosition);
        float dMe = Dist(p, mp), dPeer = Dist(p, op);
        c[nc].cop = cop; c[nc].dMe = dMe;
        c[nc].want = SharedPursuit::CopChasesPeer(IsRetargeted(cop), dMe, dPeer);
        ++nc;
    }
    // at least one cop stays on us: the one closest to us
    int onUs = 0, closest = -1;
    for (int i = 0; i < nc; ++i) {
        if (!c[i].want) ++onUs;
        if (closest < 0 || c[i].dMe < c[closest].dMe) closest = i;
    }
    if (!onUs && closest >= 0) c[closest].want = false;

    // apply: back on us first, then the new ones (up to MAX_RETARGET)
    void* keep[MAX_RETARGET]; int nk = 0;
    for (int i = 0; i < g_rtN; ++i) {
        void* cop = g_rtCops[i];
        bool stays = false;
        for (int j = 0; j < nc; ++j) if (c[j].cop == cop) { stays = c[j].want; break; }
        if (stays && nk < MAX_RETARGET) keep[nk++] = cop;
        else { RetargetBack(pursuit, cop); LOG("Pursuit: cop %p back on the local player", cop); }
    }
    for (int i = 0; i < nk; ++i) g_rtCops[i] = keep[i];
    g_rtN = nk;
    for (int i = 0; i < nc && g_rtN < MAX_RETARGET; ++i) {
        if (!c[i].want || IsRetargeted(c[i].cop)) continue;
        g_rtCops[g_rtN++] = c[i].cop;
        LOG("Pursuit: cop %p goes after the other player (%.0f m from us, closer to them)", c[i].cop, c[i].dMe);
    }
    // re-apply every check: the pursuit logic may put a cop back on us
    for (int i = 0; i < g_rtN; ++i) {
        void* t = CopTarget(g_rtCops[i]);
        void* cur = nullptr;
        if (t && Mem::Read((uintptr_t)t + 0x1C, cur) && cur != sim) Aquire(t, sim);
    }
}

// ---- 3. we rammed one of the other player's cops (traffic.inl MirrorHitTick) ----
// ---- rams on the other player's cops count as damaged cops (1.9.4) ----
// The game counts a cop as damaged when the perp hits it (AIPerpVehicle::OnCausedCollision 0x4299B0): once
// per cop, IPursuitAI slot 27 GetDamagedByPerp / slot 26 SetDamagedByPerp, then IPursuit slot 60
// NotifyCopDamaged 0x40AF40 (+0x15C, stat "cops_damaged"). The other player's cops are only copies here
// and the hit reaches the owner as a push, so neither game counted it. Our game counts it now (for our
// own pursuit); TE_RAMMED marks a counted cop on both sides.
static bool CopRammed(void* iv) {
    void* pai = iv ? Find(iv, 0x4038E0) : nullptr;
    return pai && VCall<bool(__thiscall*)(void*)>(pai, 27)(pai);
}
static void MarkCopRammed(void* iv, bool on) {
    void* pai = iv ? Find(iv, 0x4038E0) : nullptr;
    if (pai) VCall<void(__thiscall*)(void*, bool)>(pai, 26)(pai, on);
}
void* g_ramPendingIv = nullptr; static DWORD g_ramPendingUntil = 0;
// The copies of their cops have no pursuit AI here (no IPursuitAI: 1.10.10 logs showed every ram on them
// "hit" but never counted), so "counted" is kept on our copy (Mirror::ramCounted, cleared when their game
// re-uses the car for a new cop), or the owner's TE_RAMMED (a cop either player already rammed).
static Mirror* MirrorOfIv(void* iv) {
    for (auto& m : g_mirrors) if (m.used && m.iv == iv) return &m;
    return nullptr;
}
static bool PeerCopCounted(Mirror* m, void* iv) {
    if (m && (m->ramCounted || (m->n && (m->s[m->n - 1].e.flags & TE_RAMMED)))) return true;
    return Find(iv, 0x4038E0) && CopRammed(iv);
}
static bool CreditPeerCopRam(void* mirrorIv) {
    void* p = PursuitOf(LocalVehicle());
    if (!p || !mirrorIv || !IsVehicle(mirrorIv)) return false;
    Mirror* m = MirrorOfIv(mirrorIv);
    // only a live copy of one of their cops (its owner's cop flag) - or a cop of ours with pursuit AI. The
    // copies have no IPursuitAI (the 1.10.10 guard, which never let a ram on them count); NotifyCopDamaged
    // (0x40AF40) needs none: it calls only the car's IVehicle (+4, then +0x34 on that) and its pursuit's list.
    bool theirCop = m && m->n && (m->s[m->n - 1].e.flags & 1);
    if (!theirCop && !Find(mirrorIv, 0x4038E0)) return false;
    if (!PRead<uint8_t>(p, 0xA8)) {                                              // (NotifyCopDamaged's own check)
        static DWORD said = 0;
        if (GetTickCount() - said > 5000) { said = GetTickCount(); LOG("Pursuit: rammed the other player's cop - our pursuit doesn't count damaged cops yet (+0xA8 off)"); }
        return false;
    }
    if (PeerCopCounted(m, mirrorIv)) { LOG("Pursuit: rammed the other player's cop - already counted as damaged"); return true; }
    MarkCopRammed(mirrorIv, true);
    __try {
        VCall<void(__thiscall*)(void*, void*)>(p, 60)(p, mirrorIv);              // NotifyCopDamaged: +1 cops damaged
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        MarkCopRammed(mirrorIv, false);                                          // not counted: the next ram tries again
        LOG("Pursuit: rammed the other player's cop - counting it failed (exception)");
        return false;
    }
    if (m) m->ramCounted = true;
    LOG("Pursuit: rammed the other player's cop - counted as a damaged cop (now %d)", PRead<int>(p, 0x15C));
    return true;
}
static void PeerCopRamTick() {   // a ram that started our pursuit: counted once the pursuit is there
    if (!g_ramPendingIv) return;
    if ((int)(GetTickCount() - g_ramPendingUntil) > 0) { g_ramPendingIv = nullptr; return; }
    bool alive = false;
    for (auto& m : g_mirrors) if (m.used && m.iv == g_ramPendingIv) alive = true;
    if (!alive) { g_ramPendingIv = nullptr; return; }
    if (CreditPeerCopRam(g_ramPendingIv)) g_ramPendingIv = nullptr;
}

static void SharedPursuitCopHit(uint16_t mirrorId, void* mirrorIv, int owner) {
    if (!g_coopLinked || !OwnerCopsEngage(owner)) return;   // free roam, or the same event
    __try {
        if (!CreditPeerCopRam(mirrorIv) && mirrorIv && !PeerCopCounted(MirrorOfIv(mirrorIv), mirrorIv)) { g_ramPendingIv = mirrorIv; g_ramPendingUntil = GetTickCount() + 4000; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    DWORD now = GetTickCount();
    if (now - g_sp.lastCopHit < 3000) return;
    g_sp.lastCopHit = now;
    if (PursuitOf(LocalVehicle())) {
        g_sp.peerCopHitAt = now ? now : 1;   // counts as seen (ends our cooldown, see the pursuit tick)
        LOG("Pursuit: hit the other player's cop %u - we are chased, it counts as seeing us", (unsigned)mirrorId);
        return;
    }
    bool ok = DebugForcePursuitImpl();
    LOG("Pursuit: hit the other player's cop %u - %s", (unsigned)mirrorId, ok ? "starting a pursuit on us" : "no cop manager, no pursuit");
}

void Game::FillSharedPursuit(CarState& s) {
    s.skinSlots = (uint8_t)g_skinSlots;   // (bosshelper.inl: whether races may get more AI racers)
    s.racerCars = (uint16_t)RacerCarsHere();   // (and how many: the car-model pool's room)
    s.pursuitFlags = g_sp.flags;
    s.pursuitBar = g_sp.bar;
    s.pursuitBarKind = g_sp.barKind;
}

// ---- 2. the other player's cops on the minimap and the radar detector ----
static void DrawPeerCopsImpl(void* mm, void* playerIv) {
    // which of the 8 cop icons did the game's DrawCops leave free? (the same walk it does)
    uint8_t showAll = 0; Mem::Read(0x91CF00, showAll);
    void* p = PursuitOf(playerIv);
    bool none = !showAll && (!p || VCall<bool(__thiscall*)(void*)>(p, 11)(p));          // IsPursuitBailed
    int slot = 0;
    if (!none) {
        void** b = nullptr;
        int n = ListSize(VL_AICOPS, &b);
        for (int i = 0; i < n && slot < 8; ++i) {
            void* c = ListGet(VL_AICOPS, i);
            if (!IsVehicle(c) || !VehActive(c) || VehIsHeli(c)) continue;
            ++slot;
        }
    }
    int counter = 0; Mem::Read((uintptr_t)mm + 0xC0, counter);
    int drawn = 0;
    for (auto& m : g_mirrors) {
        if (slot >= 8) break;
        if (!IsPeerCop(m, false) || !VehActive(m.iv) || VehIsHeli(m.iv)) continue;
        if (g_lastTrafficPkt - m.lastSeen > 500) continue;   // the other game no longer sends it (despawned there): no marker
        {   // a cop chasing there always (as the game shows a free player a chase around them); the others as our
            // own cops: only while we are chased, and once that cop has seen us (engaged)
            uint32_t since = 0;
            bool saw = PeerCopSawUs(m.id, GetTickCount(), &since);
            bool chasingThere = (m.s[m.n - 1].e.flags & 4) != 0;   // a cop in a pursuit in its own game
            if (!SharedPursuit::PeerCopOnMap(showAll != 0, !none, saw, since, chasingThere)) continue;
        }
        void* sim = VCall<void* (__thiscall*)(void*)>(m.iv, IV_GetSimable)(m.iv);
        void* icon = nullptr;
        if (!sim || !Mem::Read((uintptr_t)mm + 0xD0 + slot * 4, icon) || !icon) continue;
        float pos[2], dir[2];
        ((void(__cdecl*)(float*, float*, void*))0x579840)(pos, dir, sim);
        ((void(__thiscall*)(void*, float*, float*, void*, bool))0x5675D0)(mm, pos, dir, icon, false);
        uint32_t col = counter <= 2 ? 0xFF0000FF : (counter >= 4 && counter <= 6) ? 0xFFA00000 : 0xFFCCCCCC;   // as a chasing cop
        ((void(__cdecl*)(void*, uint32_t))0x5157E0)(icon, col);
        ++slot; ++drawn;
    }
    if (drawn != g_sp.mapCops) { g_sp.mapCops = drawn; LOG("Minimap: %d of the other player's cops shown", drawn); }
}
void __fastcall hk_DrawCops(void* mm, void*, void* playerIv) {
    ((void(__thiscall*)(void*, void*))DrawCopsFn)(mm, playerIv);
    if (!g_coopLinked || !g_sp.peerCopsShown) return;
    __try { DrawPeerCopsImpl(mm, playerIv); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// Our mirror cops into VEHICLE_LIST 4 (behind the game's own entries, within its capacity) for one call
static int AddPeerCopsToList(uint32_t* oldSize, void** saved) {
    __try {
        uintptr_t bucket = Addr::VehicleLists + VL_AICOPS * Addr::VehicleBucket;
        void** b = nullptr; uint32_t cap = 0, size = 0;
        if (!Mem::Read(bucket + 4, b) || !Mem::Read(bucket + 8, cap) || !Mem::Read(bucket + 0xC, size) || !b || size > cap || cap > 64) return 0;
        int n = 0;
        for (auto& m : g_mirrors) {
            if (n >= 8 || size + n >= cap) break;
            if (!IsPeerCop(m, false) || ListContainsOne(VL_AICOPS, m.iv)) continue;
            saved[n] = b[size + n];
            b[size + n] = m.iv;
            ++n;
        }
        if (n) { *oldSize = size; uint32_t ns = size + n; Mem::Write(bucket + 0xC, ns); }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
static void RemovePeerCopsFromList(uint32_t oldSize, int n, void** saved) {
    __try {
        uintptr_t bucket = Addr::VehicleLists + VL_AICOPS * Addr::VehicleBucket;
        void** b = nullptr; uint32_t size = 0;
        if (!Mem::Read(bucket + 4, b) || !Mem::Read(bucket + 0xC, size) || !b) return;
        if (size == oldSize + n) {
            for (int i = 0; i < n; ++i) b[oldSize + i] = saved[i];
            Mem::Write(bucket + 0xC, oldSize);
        } else LOG("Radar: the cop list changed during the radar update (%u -> %u) - left as it is", oldSize + n, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void __fastcall hk_RadarDetector(void* self, void*, uint32_t a, uint32_t b) {
    uint32_t oldSize = 0; void* saved[8] = {};
    int added = (g_coopLinked && g_sp.peerCopsShown) ? AddPeerCopsToList(&oldSize, saved) : 0;
    ((void(__thiscall*)(void*, uint32_t, uint32_t))RadarFn)(self, a, b);
    if (added) RemovePeerCopsFromList(oldSize, added, saved);
    if (added != g_sp.radarCops && (added || g_sp.radarCops > 0)) {
        g_sp.radarCops = added;
        LOG("Radar: %d of the other player's cops in the radar detector", added);
    }
}

// ---- pursuit breakers: when one of us sets one off, its map icon goes off for both ----
// The breaker handler (0x620DF0) ends with GManager(0x91E00C)->HideBreakerIconsNear(pos, 20 m) (0x5E4850,
// clears bit 0 of +2 on every type-0xC map icon in range; RestorePursuitBreakerIcons 0x5E48F0 turns them
// back on when their track section loads again, as in the single-player game).
constexpr uintptr_t BreakerIconOffCall = 0x620EC0, BreakerIconOffFn = 0x5E4850, BreakerGManager = 0x91E00C;
static float g_breakerIn[4][4]; static int g_breakerFrom[4]; static volatile LONG g_breakerInN = 0;
void __fastcall hk_BreakerIconOff(void* gm, void*, const float* pos, float radius) {
    ((void(__thiscall*)(void*, const float*, float))BreakerIconOffFn)(gm, pos, radius);
    __try {
        if (g_coopLinked && pos) { Net::SendBreaker(pos, radius); LOG("Pursuit breaker: we set one off - its icon goes off for the partner too"); }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static void OnBreakerPacket(const float* pos, float radius) {
    LONG n = g_breakerInN;
    if (n >= 4) return;
    memcpy(g_breakerIn[n], pos, 12); g_breakerIn[n][3] = radius; g_breakerFrom[n] = Net::PacketFrom();
    g_breakerInN = n + 1;
}
// on the game thread (PursuitTick)
static void ApplyPeerBreakers() {
    LONG n = g_breakerInN;
    if (!n) return;
    g_breakerInN = 0;
    void* gm = nullptr;
    if (Game::GameFlowState() != 6 || !Mem::Read(BreakerGManager, gm) || !gm) return;
    static DWORD lastLog = 0;
    for (LONG i = 0; i < n; ++i) {
        ((void(__thiscall*)(void*, const float*, float))BreakerIconOffFn)(gm, g_breakerIn[i], g_breakerIn[i][3]);
        if (GetTickCount() - lastLog > 2000) {
            lastLog = GetTickCount();
            if (Net::PlayerCount() < 3) LOG("Pursuit breaker: the partner set one off - its icon is off here too");
            else LOG("Pursuit breaker: %s set one off - its icon is off here too", PlayerLogName(g_breakerFrom[i]).c_str());
        }
    }
}

bool Game::InstallPursuitHooks() {
    bool brk = PatchCallChecked(BreakerIconOffCall, BreakerIconOffFn, (void*)&hk_BreakerIconOff);
    Net::OnBreaker = &OnBreakerPacket;
    LOG("Pursuit breaker: shared map icons %s", brk ? "on" : "FAIL (call site differs)");
    bool seen = PatchPursuitSeen();
    LOG("Pursuit: cops chasing the other player %s count as seeing us", seen ? "no longer" : "STILL (seen hook failed)");
    bool np1 = PatchCallChecked(NewPursuitCall1, NewPursuitFn, (void*)&hk_NewPursuitFor);
    bool np2 = PatchCallChecked(NewPursuitCall2, NewPursuitFn, (void*)&hk_NewPursuitFor);
    LOG("Pursuit: the other player's car %s a pursuit target here (new-pursuit check %s/%s)",
        np1 && np2 ? "is never" : "may still be", np1 ? "ok" : "FAIL", np2 ? "ok" : "FAIL");
    bool m = PatchCallChecked(DrawCopsCall, DrawCopsFn, (void*)&hk_DrawCops);
    bool r = PatchCallChecked(RadarCall, RadarFn, (void*)&hk_RadarDetector);
    bool bb = PatchBoardBust();
    LOG("Pursuit: each player has their own pursuit; the other players' cops see, ram and bust us (minimap cops %s, radar detector %s, their bust time on our meter %s)",
        m ? "hooked" : "NOT hooked", r ? "hooked" : "NOT hooked", bb ? "ok" : "FAIL");
    return m && r;
}


