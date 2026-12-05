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
//  [Coop] SharedPursuits (see the second half of this file). Free roam: everything below. Both in the
//  same event (Challenge Series, a career pursuit event, a race with cops): the cooldown / escape rule
//  (frozen until both are in cooldown, escape together), their cops engage us (a chasing one close to
//  us, a patrol one we speed past, ramming one, or their pursuit starting close to us starts one here),
//  and busted together (a bust fails the event for both: the other game busts its player too). Free
//  roam: shared heat, the other player's cops on the minimap and the radar detector, ramming one of
//  their cops starts a pursuit here. Evade bar is personal; a bust in a pursuit we share busts both.
//  The cooldown is one for both: a full evade bar waits at the evade limit until the other player's
//  is full too, then both enter the cooldown; when either is spotted in it, both leave it (even from a
//  hiding spot). Escape completes only when both have finished. A safe house (open in the cooldown, as
//  in the game) evades that player as usual, and PURSUIT_SAFEHOUSE ends the others' pursuit there too and
//  takes them into the safehouse (the game's own entry). The other player's strip is drawn under ours (peerbar.inl: a copy of the game's own).
//  While both are in cooldown the cooldown is one: the one further on sets it for both, and if one
//  player is in a hiding spot the other's cooldown runs at the hiding-spot speed too.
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
    DWORD g_pursuitEndedAt = 0;      // our free-roam pursuit ended then, in co-op (SharedPursuit::InNewPursuitGrace)
    bool FreeRoamHere();
    bool __fastcall hk_NewPursuitFor(void* self, void*, void* iv) {
        if (g_pursuitFrozen && iv && iv == LocalVehicle()) return false;   // the world runs on under that menu in co-op
        if (iv && iv == LocalVehicle() && FreeRoamHere() && SharedPursuit::InNewPursuitGrace(g_pursuitEndedAt, GetTickCount())) {
            static DWORD logged = 0;
            if (logged != g_pursuitEndedAt) { logged = g_pursuitEndedAt; LOG("Pursuit: a cop would start a new pursuit on us - held, our last one ended under 20 s ago"); }
            return false;
        }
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

static void PursuitTickImpl(bool connected, const Net::Snapshot& peer);
static void SharedPursuitTickImpl(bool connected, const Net::Snapshot& peer);
static void PeerBarTickImpl(bool connected, const Net::Snapshot& peer);
struct PeerBarWant { int value; uint32_t color; char tag[4]; };   // one chased player's strip (value -100..100; colour 0: the game's own; tag: [UI] NameTags, "" none)
static int PeerBarNativeSet(const PeerBarWant* w, int n, int own);   // peerbar.inl: copies of the game's own meter (guards itself)
static bool GameHudOff();                                         // peerbar.inl: the game switched its whole HUD off (look-back)
static bool PeerBarForced(PeerBarWant* w, int* n);      // test: DebugPeerBar
static void HidePeerBar() { PeerBarNativeSet(nullptr, 0, 0); }
static bool g_noBust = false;   // test: 'nobust on' - the bust meter stays empty (a parked test car isn't busted)
static void ApplyPeerBreakers();   // pursuit breakers: the partner's, on our map

void Game::PursuitTick(bool connected, const Net::Snapshot& peer) {
    if (!g_ok) return;
    __try { SharedPursuitTickImpl(connected, peer); }
    __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Pursuit: exception in the shared pursuit"); }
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
// Shared pursuits ([Coop] SharedPursuits=1, free roam only: neither player in an event or a race)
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
//  So: enter cooldown is vanilla. Freeze / Reset write +0x124 / +0x128 (never down to the
//  "seen" limit, which would cancel cooldown). HoldEscape keeps a sliver of time left so
//  evade level stays < 1 until the other player has also finished.
//  Heat: IPerpetrator (handle 0x4037E0) on the player's car (AIPerpVehicle vtable 0x892250): slot 1
//    GetHeat 0x409400 (fld [ecx+0x1C]), slot 2 SetHeat 0x409060 (raises the heat-level events too;
//    Game_SetWorldHeat 0x612660 calls the same slot).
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
                       P_CoolNeed = 0x104, P_Search = 0x124, P_SinceSeen = 0x128,
                       P_UnseenInState = 0x130, P_Status = 0x218;
    enum { PS_CHASE = 0, PS_BACKUP = 1, PS_COOLDOWN = 2, PS_BUSTED = 3, PS_EVADED = 4 };
    constexpr uintptr_t DrawCopsCall = 0x59DCFD, DrawCopsFn = 0x579E00;
    constexpr uintptr_t RadarCall = 0x6F2170, RadarFn = 0x6EDE30;
    constexpr uintptr_t GManagerPtr = 0x91E00C;
    constexpr uint32_t P_EvadeLevel = 0xFC;
    // Hiding spots. The human driver's update (0x4293D0) clears IPerpetrator +0x2C (hidden from cars) and
    // +0x2D (hidden from helicopters) every tick, then sets them while the player stands in a "Car" /
    // "Heli" hiding zone during the cooldown (evade level >= 0.05, after 0.05 s there). AIPursuit::OnTask
    // asks them through IPerpetrator slots 11 / 12 (AIPerpVehicle vtable 0x892250: 0x433360 / 0x433370)
    // at 0x444829 / 0x444835 and, while hidden and not seen, adds rate x dt to the search time (+0x124
    // here; rate = the heat level's attribute 0x7FCEE250, else 3.0 at 0x890604): the faster cooldown.
    // The cops' sight checks (0x416540, 0x4170D0) ask the same slots; we answer "hidden" only to OnTask.
    constexpr uint32_t PERP_HiddenCar = 0x2C, PERP_HiddenHeli = 0x2D;
    constexpr uintptr_t PerpVtable = 0x892250, PerpHiddenCarFn = 0x433360, PerpHiddenHeliFn = 0x433370;
    constexpr uintptr_t OnTaskAsksHiddenCar = 0x44482C, OnTaskAsksHiddenHeli = 0x444838;   // return addresses

    struct SharedState {
        uint16_t heat100 = 0;        // what we send (refreshed every 50 ms)
        uint8_t  flags = 0;
        uint8_t  bustSeq = 0;
        uint16_t left10 = 0;
        int8_t   bar = 0;                // our pursuit bar, sent for the other player's screen (SharedPursuit::BarFromMeter)
        uint8_t  barKind = 0;
        bool     localBusted = false;    // our own pursuit is busted right now (any pursuit: free roam, event, prologue)
        SharedPursuit::ReadyDebounce peerReady[MAX_PLAYERS];   // each other player's ready, debounced (shared cooldown decisions), by net slot
        DWORD    coolEnteredAt = 0;       // when our cooldown began (SharedPursuit::InCooldownGrace)
        bool     peerReadyBeforeCool = false; // their bar was full as we entered it (else no grace: we went in alone)
        float    peerBust = 0.f;          // seconds one of their cops has pinned us (SharedPursuit::PeerCopBustStep)
        DWORD    peerBustAt = 0;
        DWORD    peerBustLog = 0;
        bool     peerPinned = false;      // one of their cops pins us now (PeerCopPinsUs lets go a little later)
        void*    peerBustPursuit = nullptr;  // the pursuit peerBust belongs to (a new one starts empty)
        void*    backHoldPursuit = nullptr; // left the cooldown for the partner: back at full evade, not the middle
        float    backHoldSince = 0.f; DWORD backHoldUntil = 0;
        void*    stalePursuit = nullptr;  // the wait was undone: P_CoolLeft still holds the old value until the game's task runs
        float    staleLeft = -1.f;
        uint32_t staleUntil = 0;
        bool     boardHoldEvade = false;  // our evade bar is held full for the other player (no cooldown yet): the HUD too
        bool     holdValid = false;       // waited at the evade limit: the progress then, put back at the cooldown (UndoEvadeWait)
        float    holdProgress = 0.f;
        void*    holdPursuit = nullptr;   // the pursuit that snapshot belongs to
        float    coolPrevLeft = -1.f;     // cooldown left at the last tick (progress per tick, EscapeHoldLeft)
        float    coolPerTick = 0.f;       // the most progress seen in one tick of this cooldown
        bool     coolSkipRate = false;    // we moved the meter ourselves (catch-up, the undone evade wait): don't measure that step
        SharedPursuit::HeatTracker heat[MAX_PLAYERS];   // by net slot, as the rest of these arrays
        SharedPursuit::BustTracker bust[MAX_PLAYERS];
        void*    lastBustedPursuit = nullptr;
        DWORD    bustingForPeerAt = 0;      // we bust ourselves because they were busted: not reported back
        DWORD    pendingBustUntil = 0;     // busting us because they were busted in our event (until then)
        bool     pendingStarted = false;
        uint32_t pendingEvent = 0;
        DWORD    nextForce = 0;
        SharedPursuit::EventBust eventBust[MAX_PLAYERS];
        bool     peerCopsEngage = false;   // their cops may start a pursuit on us now (SharedPursuit::PeerCopsEngage)
        bool     copsEngage[MAX_PLAYERS] = {};   // the same for each other player's cops (by net slot, the primary's too)
        bool     anyCopsEngage = false;    // anyone's
        int      lastStatus = -2;
        int      lastCool = -1;
        DWORD    lastCopHit = 0;
        DWORD    peerCopHitAt = 0;        // we rammed one of their cops while chased (counts as seen)
        DWORD    peerSpotLog = 0;
        bool     peerSpotting = false;   // one of their cops sees us now (for the log)
        int      radarCops = -1, mapCops = -1;
        bool     peerCopsShown = false;   // their cops on our minimap / radar detector: same place (free roam or same event)
        bool     sentEvaded = false;     // keep PURSUIT_EVADED on the wire after the pursuit object is gone
        DWORD    safehouseAt = 0;        // we drove into the safehouse (the game's own entry): PURSUIT_SAFEHOUSE for a while
        void*    followedSafehouse = nullptr;   // our pursuit we already ended because a partner drove in
        DWORD    jumpSafehouseAt = 0;    // we follow a partner in: take us to the safehouse once the escape screens close
        DWORD    jumpScreensClosedAt = 0;   // ...the escape screens closed then (or never showed)
        bool     jumpSawScreens = false;
        uint32_t lastEvent = 0;          // our event: a new one clears an old escape signal
        bool     peerChasedInEvent[MAX_PLAYERS] = {};   // their pursuit was live in this same event
        bool     peerLiveWithOurs[MAX_PLAYERS] = {};    // their pursuit was live while this pursuit of ours was
        void*    sharedHidePerp = nullptr;    // our IPerpetrator: its pursuit runs the cooldown as if hidden
        float    catchUpLogged = 0.f;
        float    catchUpLeftSeen = -1.f;      // our P_CoolLeft when we last added a catch-up
        uint8_t  copsNow = 0, copsInvolved = 0;        // ours, for the wire
        int      peerCopsNow = 0, peerCopsInvolved = 0; // theirs, added on our board while both chases are on
        bool     pursuitChallenge = false;   // a Challenge Series pursuit someone shares with us (pcShared)
    } g_sp;

    // IPerpetrator slots 11 / 12 (hidden from cars / helicopters). Vanilla for everyone, except that our
    // pursuit's OnTask hears "hidden" while the other player hides for both of us (SharedPursuit::ShareHidingSpot).
    bool __fastcall hk_PerpHiddenCar(void* self, void*) {
        if (*((uint8_t*)self + PERP_HiddenCar)) return true;
        return self == g_sp.sharedHidePerp && (uintptr_t)_ReturnAddress() == OnTaskAsksHiddenCar;
    }
    bool __fastcall hk_PerpHiddenHeli(void* self, void*) {
        if (*((uint8_t*)self + PERP_HiddenHeli)) return true;
        return self == g_sp.sharedHidePerp && (uintptr_t)_ReturnAddress() == OnTaskAsksHiddenHeli;
    }
    bool PatchPerpHidden() {
        uintptr_t s11 = PerpVtable + 11 * 4, s12 = PerpVtable + 12 * 4, c11 = 0, c12 = 0;
        if (!Mem::Read(s11, c11) || !Mem::Read(s12, c12)) return false;
        if (c11 != PerpHiddenCarFn || c12 != PerpHiddenHeliFn) return false;
        return Mem::PatchPointer((void*)s11, (void*)&hk_PerpHiddenCar) && Mem::PatchPointer((void*)s12, (void*)&hk_PerpHiddenHeli);
    }

    // HUD pursuit board (IPursuitBoard vtable 0x8A2428): slot 2 SetIsHiding(bool), slot 3 SetTimeUntilHidden(float)
    // write [this+9] / [this+0xC]; a time > 0 shows the cooldown meter's HIDDEN backing. While the other player
    // hides for both of us our cooldown runs at the hiding-spot speed, so our board says HIDDEN too.
    constexpr uintptr_t BoardVtable = 0x8A2428, BoardSetIsHidingFn = 0x568C90, BoardSetTimeUntilHiddenFn = 0x568CA0;
    // The game sets the time only while it hides us itself: the 1 we forced stayed on the board after the shared
    // hiding spot ended, and the next cooldown (a new pursuit) showed the HIDDEN backing with no word (reported, 1.9.7).
    uint8_t* g_forcedBoard = nullptr;   // the board we forced HIDDEN on (put back by UnforceBoardHidden)
    void __fastcall hk_BoardSetIsHiding(uint8_t* self, void*, bool hiding) {
        if (g_sp.sharedHidePerp) { hiding = true; g_forcedBoard = self; }
        self[9] = hiding ? 1 : 0;
    }
    void __fastcall hk_BoardSetTimeUntilHidden(uint8_t* self, void*, float t) {
        if (g_sp.sharedHidePerp && !(t > 0.f)) { t = 1.f; g_forcedBoard = self; }
        *(float*)(self + 0xC) = t;
    }
    void UnforceBoardHidden() {
        uint8_t* b = g_forcedBoard;
        g_forcedBoard = nullptr;
        uintptr_t vt = 0;
        if (!b || !Mem::Read((uintptr_t)b, vt) || vt != BoardVtable || !Mem::IsReadable(b, 0x10)) return;   // the HUD was rebuilt
        b[9] = 0; *(float*)(b + 0xC) = 0.f;   // our own hiding spot sets them again on its next update
        LOG("Pursuit: HIDDEN on the HUD put back (the shared hiding spot is over)");
    }
    // slot 4 SetTimeUntilBusted(float v, bool): v +1 busted .. -1 evaded; at -1 the board turns into the COOLDOWN
    // meter (PursuitBoard::Update 0x57AF9C). While we wait at a full evade bar for the other player there is no
    // cooldown yet (the user: a cooldown only for both at once), so the board stays the chase meter, evade full.
    constexpr uintptr_t BoardSetTimeUntilBustedFn = 0x595A40;
    void __fastcall hk_BoardSetTimeUntilBusted(void* self, void*, float v, bool flag) {
        if (g_sp.boardHoldEvade && !flag && v <= -1.f) v = -0.999f;
        if (!flag && v > -1.f && g_sp.lastStatus != PS_COOLDOWN) v = SharedPursuit::MeterWithPeerBust(v, g_sp.peerBust);   // never in the cooldown meter
        ((void(__thiscall*)(void*, float, bool))BoardSetTimeUntilBustedFn)(self, v, flag);
    }
    bool PatchBoardHidden() {
        uintptr_t s2 = BoardVtable + 2 * 4, s3 = BoardVtable + 3 * 4, s4 = BoardVtable + 4 * 4, c2 = 0, c3 = 0, c4 = 0;
        if (!Mem::Read(s2, c2) || !Mem::Read(s3, c3) || !Mem::Read(s4, c4)) return false;
        if (c2 != BoardSetIsHidingFn || c3 != BoardSetTimeUntilHiddenFn || c4 != BoardSetTimeUntilBustedFn) return false;
        return Mem::PatchPointer((void*)s2, (void*)&hk_BoardSetIsHiding) && Mem::PatchPointer((void*)s3, (void*)&hk_BoardSetTimeUntilHidden) &&
               Mem::PatchPointer((void*)s4, (void*)&hk_BoardSetTimeUntilBusted);
    }
    // slot 10 SetNumCopsInPursuit(int) / slot 13 SetTotalNumCopsInvolved(int): the board shows the sum of both
    // chases while both are on (each game has its own cops and backup; the partner's are only mirrors here,
    // never in our pursuit, so nothing is counted twice). Destroyed / damaged come from the shared tally.
    constexpr uintptr_t BoardSetCopsNowFn = 0x568D60, BoardSetCopsInvolvedFn = 0x568E80;
    void __fastcall hk_BoardSetCopsNow(void* self, void*, int n) {
        ((void(__thiscall*)(void*, int))BoardSetCopsNowFn)(self, n + g_sp.peerCopsNow);
    }
    void __fastcall hk_BoardSetCopsInvolved(void* self, void*, int n) {
        ((void(__thiscall*)(void*, int))BoardSetCopsInvolvedFn)(self, n + g_sp.peerCopsInvolved);
    }
    bool PatchBoardCops() {
        uintptr_t s10 = BoardVtable + 10 * 4, s13 = BoardVtable + 13 * 4, c10 = 0, c13 = 0;
        if (!Mem::Read(s10, c10) || !Mem::Read(s13, c13)) return false;
        if (c10 != BoardSetCopsNowFn || c13 != BoardSetCopsInvolvedFn) return false;
        return Mem::PatchPointer((void*)s10, (void*)&hk_BoardSetCopsNow) && Mem::PatchPointer((void*)s13, (void*)&hk_BoardSetCopsInvolved);
    }

    template <typename T> T PRead(void* p, uint32_t off) { T v{}; Mem::Read((uintptr_t)p + off, v); return v; }
    template <typename T> void PWrite(void* p, uint32_t off, T v) { Mem::Write((uintptr_t)p + off, v); }
    using namespace SharedPursuit;

    void ForceLocalEscape(void* pursuit) {
        if (!pursuit) return;
        PWrite<float>(pursuit, P_EvadeLevel, 1.f);
        int st = PRead<int>(pursuit, P_Status);
        if (st == PS_COOLDOWN) {
            float search = PRead<float>(pursuit, P_Search), since = PRead<float>(pursuit, P_SinceSeen);
            float need = PRead<float>(pursuit, P_CoolNeed);
            CompleteCooldown(need, search, since);
            PWrite<float>(pursuit, P_Search, search);
            PWrite<float>(pursuit, P_SinceSeen, since);
            return;
        }
        if (st == PS_EVADED || st == PS_BUSTED) return;
        PWrite<int>(pursuit, P_Status, PS_EVADED);
        __try {
            void* vt = nullptr, *fn = nullptr;
            if (Mem::Read((uintptr_t)pursuit, vt) && vt && Mem::Read((uintptr_t)vt + 0x8C, fn) && fn)
                ((bool(__thiscall*)(void*))fn)(pursuit);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // The safehouse entry: FEngHud::JoyHandle (0x57C849), in the cooldown inside the "safehouse" trigger, calls
    // IPursuit slot 76 (vtable 0x892770 + 0x130) AIPursuit::EndPursuitEnteringSafehouse 0x40B040 (this = the
    // IPursuit*: status 4, evade level 1, +0x240 enter-safehouse-on-done). AICopManager::PursuitIsEvaded then
    // posts the escape with that flag (slot 77 GetEnterSafehouseOnDone) and the game takes the player in. We
    // hook the vtable slot to tell the others, and call 0x40B040 directly (not through the slot) to follow them.
    constexpr uintptr_t EndInSafehouseFn = 0x40B040, EndInSafehouseSlot = 0x892770 + 0x130;
    void __fastcall hk_EndPursuitEnteringSafehouse(void* p, void*) {
        DWORD t = GetTickCount();
        g_sp.safehouseAt = t ? t : 1;
        ((void(__thiscall*)(void*))EndInSafehouseFn)(p);
    }
    bool PatchSafehouseEntry() {
        uintptr_t cur = 0;
        if (!Mem::Read(EndInSafehouseSlot, cur) || cur != EndInSafehouseFn) return false;
        return Mem::PatchPointer((void*)EndInSafehouseSlot, (void*)&hk_EndPursuitEnteringSafehouse) != nullptr;
    }
    // The trip inside: the escape screens' close posts MEnterSafeHouse("safehouse") to the gameplay script
    // (only inside the zone does that lead anywhere), whose answer is its JumpToSafeHouse binding,
    // Game_JumpToSafeHouse 0x6052B0 (cdecl, no args: queues EQuitToFE(garage 2, "MainMenu_Sub.fng")). Away from
    // the zone the message did nothing (two-game test), so a follower calls the binding itself.
    constexpr uintptr_t JumpToSafeHouseFn = 0x6052B0;
    void JumpToSafehouse() {
        __try { ((void(__cdecl*)())JumpToSafeHouseFn)(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    void ArmSafehouseJump() {
        DWORD t = GetTickCount();
        g_sp.jumpSafehouseAt = t ? t : 1;
        g_sp.jumpScreensClosedAt = 0; g_sp.jumpSawScreens = false;
    }
    bool EndPursuitInSafehouse(void* pursuit) {
        __try {
            PWrite<float>(pursuit, P_BustTimer, 0.f);   // a near-full bust meter must not bust us on the next tick (status 3 over 4)
            ((void(__thiscall*)(void*))EndInSafehouseFn)(pursuit);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return true;
    }
    void EnterSafehouseWithPartner(void* pursuit) {
        if (EndPursuitInSafehouse(pursuit)) ArmSafehouseJump();
    }
    // the pending jump waits for these: a front end queued under a pause, the map, SMS, a dialog or a load can
    // leave the front end stuck
    bool SafehouseJumpBlocked() {
        static const char* const kOver[] = { "Pause_Main.fng", "Pause_Options.fng", "Pause_PCDisplayOptions.fng",
            "Options_PC_Controller.fng", "WorldMapMain.fng", "SMS_Mailboxes.fng", "SMS_MailBoxes.fng", "SMS_Message.fng",
            "InGame_MC_Main.fng", "InGame_MC_Main_GC.fng", "InGameDialog.fng", "EngageEventDialog.fng", "GenericDialog_MED.fng",
            "Dialog.fng", "Loading.fng", "WS_Loading.fng", "PC_Loading.fng", "Loading_Tips.fng", "FadeScreenNoLoadingBar.fng" };
        for (const char* n : kOver) if (FEScreens::IsPushed(n)) return true;
        return NisActive();
    }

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
    int PeerCopSpottingUs(void* me, float* distOut) {
        void* rb = me ? RigidBodyOf(me) : nullptr;
        if (!rb) return -1;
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
            if (SharedPursuit::PeerCopSpotsWanted((m.s[m.n - 1].e.flags & 4) != 0, d, facing) && PeerCopHasSight(m, cp, mp)) {
                if (distOut) *distOut = d;
                return (int)m.id;
            }
        }
        return -1;
    }
}

// ---- 7. cost to state / bounty: both players get credit (see SharedPursuit::TallyShare) ----
//  IPursuit counters (only ever raised by the game; slot 56 0x40AA00 prices them into Cost to State):
//    +0x13C cops immobilized (slot 38; also GManager stat "cops_destroyed_in_pursuit")  +0x154 roadblocks
//    dodged (slot 58, stat "roadblocks_dodged")  +0x15C cops damaged (slot 60, "cops_damaged")  +0x16C spike
//    strips dodged (slot 63, "tire_spikes_dodged")  +0x174 property damage $ (slot 61, via IPerpetrator
//    slot 6 0x409410 which also adds to the perp's cost +0x20)  +0x158 +0x168 +0x17C +0x180 +0x184 +0x188
//    the other priced counters (slots 59, 62, 64..67). The rap sheet (0x580170) reads them at the end.
//  IPerpetrator bounty: +0x28 (slot 14 0x4094C0 adds) and +0x24 (slot 15 0x409480 adds); both are
//    "bounty_in_pursuit" (0x601400). Not shared: helicopters deployed +0x150 / units +0x138 (the
//    game sets those itself) and infractions (personal tickets).
namespace {
    constexpr uint32_t TallyOff[SharedPursuit::T_COUNT] = {
        0x13C, 0x154, 0x158, 0x15C, 0x168, 0x16C, 0x174, 0x17C, 0x180, 0x184, 0x188, 0x28, 0x24 };
    constexpr uintptr_t GM_SetStat = 0x5EDA20, GM_GetStat = 0x5EDBC0;
    constexpr uintptr_t S_CopsDestroyedInPursuit = 0x891120, S_CopsDestroyed = 0x892EF0, S_Roadblocks = 0x892B98,
                        S_Spikes = 0x892B7C, S_CopsDamaged = 0x890EB0;
    SharedPursuit::TallyShare g_tally;
    uint32_t g_bustedEvent = 0;      // we were busted in this run of this event (coopwin.inl clears it)
    uint32_t g_tallyId = 0, g_tallyPeerCount = 0;
    SharedPursuit::TallyFrom g_tallyFrom[MAX_PLAYERS];   // the extra players' counts (the primary one's: g_tally)
    uint32_t g_tallyCountOf[MAX_PLAYERS] = {};
    void*    g_tallyPursuit = nullptr;
    DWORD    g_tallyNext = 0, g_tallySendUntil = 0;
}
// busted in this run of the current event (event.inl: a restart from the other player is not queued then)
static bool LocalBustedThisRun() {
    uint32_t ev = Game::CurrentEventHash();
    return ev && g_bustedEvent == ev;
}
namespace {

    bool TallyRead(void* pursuit, void* perp, int32_t* v) {
        for (int i = 0; i < SharedPursuit::T_COUNT; ++i) {
            void* base = i >= SharedPursuit::T_BOUNTY28 ? perp : pursuit;
            v[i] = 0;
            if (base && !Mem::Read((uintptr_t)base + TallyOff[i], v[i])) return false;
            if (v[i] < 0) v[i] = 0;
        }
        return true;
    }
    void SetStat(uintptr_t name, float v) {
        void* gm = nullptr;
        if (Mem::Read(GManagerPtr, gm) && gm) ((void(__thiscall*)(void*, const char*, float))GM_SetStat)(gm, (const char*)name, v);
    }
    // only a stat the game already keeps in this context (an unset one reads -1)
    void AddStatIfSet(uintptr_t name, int add) {
        void* gm = nullptr;
        if (add <= 0 || !Mem::Read(GManagerPtr, gm) || !gm) return;
        float cur = ((float(__thiscall*)(void*, const char*))GM_GetStat)(gm, (const char*)name);
        if (cur >= 0.f) SetStat(name, cur + (float)add);
    }
    // ---- a cop the other player's game counted as immobilized: the takedown on our screen too ----
    //  The game's message for a cop taken down reads what AIPursuit::IncNumCopsDestroyed 0x418F30
    //  (thiscall, IVehicle* cop; IPursuit slot 39) sets: the cop's type +0xF8, its rep points +0xF4 and the
    //  bonus multiplier +0xEC/+0xF0, then the bounty (IPerpetrator slot 14) and +0x13C. The tally only raised
    //  +0x13C, so nothing showed. Now, with a wrecked copy of one of their cops here, the game's own call
    //  counts it (each copy once); the bounty it gave comes off the bounty the tally still adds.
    struct Credited { uint16_t id; void* iv; };
    Credited g_takedownIds[16] = {}; int g_takedownNext = 0;     // id + car: a restarted game re-uses ids
    void* PeerWreckToCredit(uint16_t& id) {
        void* best = nullptr; float bestD = 1e9f;
        void* me = RigidBodyOf(LocalVehicle());
        const float* mp = me ? RB_GetVec(me, RB_GetPosition) : nullptr;
        for (auto& m : g_mirrors) {
            if (!m.used || !m.iv || !m.n || m.racer || m.bound) continue;
            uint16_t f = m.s[m.n - 1].e.flags;
            if (!(f & 1) || !(f & TE_WRECKED) || !IsVehicle(m.iv)) continue;
            if (g_lastTrafficPkt - m.lastSeen > 1200) continue;   // their game no longer sends it: an old wreck
            bool done = false;
            for (auto& t : g_takedownIds) if (t.id == m.id && t.iv == m.iv) done = true;
            if (done) continue;
            void* rb = RigidBodyOf(m.iv);
            float d = (rb && mp) ? Dist(RB_GetVec(rb, RB_GetPosition), mp) : 1e8f;
            if (d < bestD) { bestD = d; best = m.iv; id = m.id; }
        }
        return best;
    }
    // how many of n cops the game's own call counted; *bounty: what it added to the perp's +0x28
    //  The game's bounty uses our heat and combo; never more than the bounty their game counted (budget).
    int TakedownsHere(void* pursuit, void* perp, int n, int budget, int* bounty) {
        int done = 0; *bounty = 0;
        if (budget < 0) budget = 0;
        for (int k = 0; k < n; ++k) {
            uint16_t id = 0;
            void* cop = PeerWreckToCredit(id);
            if (!cop) break;
            g_takedownIds[g_takedownNext] = { id, cop }; g_takedownNext = (g_takedownNext + 1) % 16;
            int32_t c0 = PRead<int32_t>(pursuit, 0x13C), b0 = perp ? PRead<int32_t>(perp, 0x28) : 0;
            __try { VCall<void(__thiscall*)(void*, void*)>(pursuit, 39)(pursuit, cop); }
            __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Pursuit: exception counting the other player's takedown here"); }
            if (PRead<int32_t>(pursuit, 0x13C) != c0 + 1) {   // not counted there (pursuit not active): direct
                PWrite<int32_t>(pursuit, 0x13C, c0 + 1);
            }
            int got = 0;
            if (perp) {
                got = PRead<int32_t>(perp, 0x28) - b0;
                if (got > budget - *bounty) { got = budget - *bounty; PWrite<int32_t>(perp, 0x28, b0 + got); }
                if (got < 0) got = 0;
                *bounty += got;
            }
            ++done;
            LOG("Pursuit: the other player's cop %u was taken down - shown here as a takedown (bounty +%d)",
                (unsigned)id, got);
        }
        return done;
    }
    void TallyApply(void* pursuit, void* perp, const int32_t* add) {
        using namespace SharedPursuit;
        int byGame = 0, gameBounty = 0;
        if (add[T_COPS_DESTROYED] > 0) byGame = TakedownsHere(pursuit, perp, add[T_COPS_DESTROYED], add[T_BOUNTY28], &gameBounty);
        for (int i = 0; i < T_COUNT; ++i) {
            int32_t a = add[i];
            if (i == T_COPS_DESTROYED) a -= byGame;
            if (i == T_BOUNTY28) a -= gameBounty;
            if (a <= 0) continue;
            if (i == T_PROPERTY) {
                int32_t before = PRead<int32_t>(pursuit, TallyOff[i]);
                if (perp) VCall<void(__thiscall*)(void*, int)>(perp, 6)(perp, a);   // the game's own path
                if (PRead<int32_t>(pursuit, TallyOff[i]) <= before)                     // not counted there: direct
                    PWrite<int32_t>(pursuit, TallyOff[i], before + a);
            } else if (i == T_BOUNTY28) {
                if (perp) VCall<void(__thiscall*)(void*, int)>(perp, 14)(perp, a);  // the game's gates apply
            } else if (i == T_BOUNTY24) {
                if (perp) VCall<void(__thiscall*)(void*, int)>(perp, 15)(perp, a);
            } else {
                PWrite<int32_t>(pursuit, TallyOff[i], PRead<int32_t>(pursuit, TallyOff[i]) + a);
            }
        }
        if (add[T_COPS_DESTROYED] > 0) {
            SetStat(S_CopsDestroyedInPursuit, (float)PRead<int32_t>(pursuit, TallyOff[T_COPS_DESTROYED]));
            AddStatIfSet(S_CopsDestroyed, add[T_COPS_DESTROYED]);
        }
        AddStatIfSet(S_Roadblocks, add[T_ROADBLOCKS]);
        AddStatIfSet(S_Spikes, add[T_SPIKES]);
        AddStatIfSet(S_CopsDamaged, add[T_COPS_DAMAGED]);
    }
}
// live: our pursuit runs (not busted / escaped). joint: theirs runs too, in the same place (jointOf: the
// extra players', by net slot).
static void SharedTallyTick(void* pursuit, void* perp, bool live, bool joint, const bool* jointOf) {
    using namespace SharedPursuit;
    DWORD now = GetTickCount();
    if (!Tick::Due(now, g_tallyNext)) return;
    g_tallyNext = now + 250;
    int32_t cur[T_COUNT];
    if (live && pursuit != g_tallyPursuit) {
        g_tallyPursuit = pursuit;
        g_tallyId = g_tallyId ? g_tallyId + 1 : (GetTickCount() | 1);   // first id from the clock: a restarted game does not reuse old ids
        if (TallyRead(pursuit, perp, cur)) TallyStart(g_tally, cur);
    }
    if (!live) {
        if (g_tally.live) { TallyStop(g_tally); g_tallySendUntil = now + 3000; }
        g_tallyPursuit = nullptr;
    } else if (TallyRead(pursuit, perp, cur)) {
        TallyObserve(g_tally, cur);
    }
    uint32_t pid = 0, cnt = 0; int32_t theirs[T_COUNT];
    if (Net::PeerPursuitStats(pid, theirs, cnt) && cnt != g_tallyPeerCount) {
        g_tallyPeerCount = cnt;
        theirs[T_ROADBLOCKS] = 0;   // personal: each player counts the roadblocks they drove through (roadblock.inl)
        theirs[T_SPIKES] = 0;       // and their spike strips, the same way
        TallyPeer(g_tally, pid, theirs, joint);
    }
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        if (k == Net::SelfSlot() || k == Net::PrimarySlot()) continue;
        if (!Net::ExtraConnected(k)) { g_tallyFrom[k] = TallyFrom{}; g_tallyCountOf[k] = 0; continue; }
        if (!Net::PursuitStatsOf(k, pid, theirs, cnt) || cnt == g_tallyCountOf[k]) continue;
        g_tallyCountOf[k] = cnt;
        theirs[T_ROADBLOCKS] = 0; theirs[T_SPIKES] = 0;
        TallyPeerFrom(g_tally, g_tallyFrom[k], pid, theirs, jointOf && jointOf[k]);
    }
    int32_t add[T_COUNT];
    if (live && TallyToAdd(g_tally, add)) {
        TallyApply(pursuit, perp, add);
        if (TallyRead(pursuit, perp, cur)) TallyGave(g_tally, add, cur);
        int cost = VCall<int(__thiscall*)(void*)>(pursuit, 56)(pursuit);
        LOG("Pursuit: credit from the other player - cops immobilized +%d, damaged +%d, roadblocks +%d, spikes +%d, property $%d, "
            "other $%lld, bounty +%d (cost to state here now $%d)",
            add[T_COPS_DESTROYED], add[T_COPS_DAMAGED], add[T_ROADBLOCKS], add[T_SPIKES], add[T_PROPERTY],
            (long long)(TallyCost(add) - 5000LL * add[T_COPS_DESTROYED] - 250LL * add[T_COPS_DAMAGED] - add[T_PROPERTY]),
            add[T_BOUNTY28] + add[T_BOUNTY24], cost);
    }
    static DWORD nextSend = 0;
    if ((g_tally.live || Tick::Before(now, g_tallySendUntil)) && Tick::Due(now, nextSend)) {
        nextSend = now + 500;
        Net::SendPursuitStats(g_tallyId, g_tally.own);
    }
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
    // (in the prologue only while both are on the same step of its chain: a pursuit there must not pull a
    // player who is in another scripted part of it)
    Game::PrologueState pst = Game::PrologueNow();
    bool on = g_cfg.sharedPursuits && connected && g_coopLinked && Prologue::SameStep(pst.inPrologue, pst.step, PeerPrologue());
    // Free roam: the whole shared pursuit. Both in the same event (Challenge Series, a career pursuit
    // event or race): only the cooldown / escape together (sections 5 and the status we send).
    SharedPursuit::Place place = on ? SharedPlaceNow(peer) : SharedPursuit::Place::None;
    bool freeRoam = on && FreeRoamHere();
    bool sameEvent = place == SharedPursuit::Place::SameEvent;
    // The other players: the primary partner first, then the extras (all share the pursuit).
    struct Other { int slot; const Net::Snapshot* s; SharedPursuit::Place place; bool here; };
    Other others[MAX_PLAYERS]; int nOthers = 0;
    others[nOthers++] = { Net::PrimarySlot(), &peer, place, on && (freeRoam ? PeerInFreeRoam(peer) : sameEvent) };
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        if (k == Net::SelfSlot() || k == Net::PrimarySlot()) continue;
        // (the prologue: only a player on our step of the chain, as for the partner)
        if (!on || !Net::ExtraConnected(k) || !Net::ExtraLatest(k).valid ||
            !Prologue::SameStep(pst.inPrologue, pst.step, PeerPrologue(k))) {
            // gone (or we are alone): a player who comes back starts over
            g_sp.heat[k] = {}; g_sp.bust[k] = {}; g_sp.peerReady[k] = {}; g_sp.eventBust[k] = {};
            g_sp.peerChasedInEvent[k] = g_sp.peerLiveWithOurs[k] = false;
            continue;
        }
        const Net::Snapshot& xs = Net::ExtraLatest(k);
        SharedPursuit::Place xp = SharedPlaceNow(xs);
        others[nOthers++] = { k, &xs, xp, freeRoam ? PeerInFreeRoam(xs) : xp == SharedPursuit::Place::SameEvent };
    }
    // A Challenge Series pursuit (race type 8) is open-world driving with cops and no opponents: there
    // the whole pursuit is shared as in free roam too (heat, joining their chase, their cops spotting
    // us), except the safehouse.
    bool pcShared = false;
    bool anySameEvent = sameEvent;
    for (int i = 1; i < nOthers; ++i) anySameEvent = anySameEvent || others[i].place == SharedPursuit::Place::SameEvent;
    // 3+ players: in an event with any of them (not only the first partner) our pursuit is shared there too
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
        if (g_sp.jumpSafehouseAt) {   // following a partner in: after the escape screens (they show up a moment later)
            DWORD nowJ = GetTickCount(), waited = nowJ - g_sp.jumpSafehouseAt;
            // a front end already on its way (the game's own entry in the zone) leaves state 6 first: no second one
            if (ev || Game::GameFlowState() != 6 || waited > SharedPursuit::SAFEHOUSE_JUMP_WINDOW_MS) {
                if (waited > SharedPursuit::SAFEHOUSE_JUMP_WINDOW_MS) LOG("Pursuit: safehouse trip dropped (the escape screens stayed up)");
                g_sp.jumpSafehouseAt = 0;
            } else if (screen) {   // the window runs from the screens' close: reading them takes as long as it takes
                g_sp.jumpSawScreens = true; g_sp.jumpScreensClosedAt = 0; g_sp.jumpSafehouseAt = nowJ ? nowJ : 1;
            }
            else {
                if (!g_sp.jumpScreensClosedAt && (g_sp.jumpSawScreens || waited > SharedPursuit::SAFEHOUSE_NO_SCREENS_MS))
                    g_sp.jumpScreensClosedAt = nowJ ? nowJ : 1;
                if (g_sp.jumpScreensClosedAt && nowJ - g_sp.jumpScreensClosedAt > SharedPursuit::SAFEHOUSE_JUMP_SETTLE_MS && !SafehouseJumpBlocked()) {
                    g_sp.jumpSafehouseAt = 0;
                    LOG("Pursuit: escape screens %s - into the safehouse with the other player", g_sp.jumpSawScreens ? "closed" : "never showed");
                    JumpToSafehouse();
                }
            }
        }
        static bool lastFreeze = false;
        if (resultsFreeze != lastFreeze) {
            lastFreeze = resultsFreeze;
            LOG("Pursuit: %s", resultsFreeze ? "results screen - pursuit and bust meter frozen for us" : "results closed - pursuit runs again");
        }
        if (resultsFreeze) openWorld = false;
        g_pursuitFrozen = resultsFreeze && connected;
    }
    g_sp.peerCopsShown = here && !resultsFreeze;
    // their cops spot / hit / pull us in: free roam and a pursuit challenge as before, and now any event
    // both of us are in (a Challenge Series tollbooth race with cops: their cops ignored us there)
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
    for (int i = 0; i < nOthers; ++i)
        SharedPursuit::EventSeenTogether(g_sp.eventBust[others[i].slot], others[i].place == SharedPursuit::Place::SameEvent,
                                         Game::CurrentEventHash(), now);
    {
        static SharedPursuit::Place lastPlace = SharedPursuit::Place::None;
        if (place != lastPlace && on) {
            if (place == SharedPursuit::Place::SameEvent) LOG("Pursuit: both in event %08X - %s", Game::CurrentEventHash(),
                                                             pcShared ? "pursuit challenge: heat, chase, cooldown, escape and cost to state are shared"
                                                                      : "cooldown, escape and cost to state are shared");
            else if (lastPlace == SharedPursuit::Place::SameEvent) LOG("Pursuit: no longer in the same event");
        }
        lastPlace = place;
    }
    // A pursuit in a race must still be able to spawn cops next to the other player: this flag is
    // the local pursuit, not "shared free-roam pursuit is active".
    void* meAll = LocalVehicle();
    void* pursuitAll = meAll ? PursuitOf(meAll) : nullptr;
    g_localChased = pursuitAll != nullptr;
    {   // the 20 s with no new pursuit on us: only after a shared free-roam pursuit really ended
        static bool hadAll = false, wasFree = false, lastBusted = false;
        static int lastSt = -1;
        if (SharedPursuit::StartNewPursuitGrace(hadAll, pursuitAll != nullptr, meAll != nullptr, wasFree, lastSt, lastBusted)) {
            g_pursuitEndedAt = now ? now : 1;
            LOG("Pursuit: ours ended - no new pursuit on us for %u s", SharedPursuit::NEW_PURSUIT_GRACE_MS / 1000);
        }
        if (!freeRoam) g_pursuitEndedAt = 0;   // alone, an event, the safehouse: the plain game's pursuits again
        hadAll = pursuitAll != nullptr; wasFree = freeRoam;
        lastSt = pursuitAll ? PRead<int>(pursuitAll, P_Status) : -1;
        lastBusted = pursuitAll && PRead<uint8_t>(pursuitAll, P_PerpBusted) != 0;
    }
    bool newGrace = freeRoam && SharedPursuit::InNewPursuitGrace(g_pursuitEndedAt, now);
    if ((resultsFreeze || DEV_ON(g_noBust)) && pursuitAll && PRead<float>(pursuitAll, P_BustTimer) > 0.f)
        PWrite<float>(pursuitAll, P_BustTimer, 0.f);       // results screen (or the test's 'nobust'): no bust meter (slot 79's own reset)
    if (DEV_ON(g_noBust)) if (void* me = LocalVehicle()) RepairCar(me, "test: nobust - our car kept whole (a totaled car is busted)");
    g_sp.localBusted = pursuitAll && (PRead<uint8_t>(pursuitAll, P_PerpBusted) || PRead<int>(pursuitAll, P_Status) == PS_BUSTED);
    if (g_sp.localBusted)
        if (uint32_t ev = Game::CurrentEventHash()) g_bustedEvent = ev;   // a pursuit challenge run is lost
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

    // ---- the other player is chased: so are we, wherever we are (one shared pursuit) ----
    // Only a pursuit that has just started there pulls us in (within 30 s of its start), and never right after
    // our own pursuit ended: at an escape the two games end a moment apart, and the later one must not drag
    // the earlier one back into a chase. "Right after" = NEW_PURSUIT_GRACE_MS, the same time in which no game of
    // ours starts a new pursuit at all, so a chase starting after it pulls everyone in.
    static bool peerWasActive[MAX_PLAYERS] = {}; static DWORD peerStartAt[MAX_PLAYERS] = {}, ownEndAt = 0; static bool hadOwn = false;
    int joinOf = -1;   // the other player whose fresh pursuit pulls us in (index into others)
    for (int i = 0; i < nOthers; ++i) {
        const Net::Snapshot& o = *others[i].s; int k = others[i].slot;
        bool sameEv = others[i].place == SharedPursuit::Place::SameEvent;
        bool act = o.valid && (o.s.pursuitFlags & PURSUIT_ACTIVE) && o.s.gameFlowState == 6 &&
                   (!o.s.eventHash || (sameEv && o.s.eventHash == Game::CurrentEventHash()));
        if (act && !peerWasActive[k]) peerStartAt[k] = now;
        peerWasActive[k] = act;
        if (act && joinOf < 0 && now - peerStartAt[k] < 30000 && g_sp.copsEngage[k]) joinOf = i;
    }
    for (int k = 0; k < MAX_PLAYERS; ++k) {     // not in the list (gone): its next pursuit is fresh again
        bool listed = false;
        for (int i = 0; i < nOthers; ++i) listed |= others[i].slot == k;
        if (!listed) peerWasActive[k] = false;
    }
    // "<name> spotted by the police", on every player's screen, the spotted one's too: for the player whose
    // pursuit starts while nobody else's runs (one pulled into it is not news), in free roam, once in 15 s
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
            if (!act[i] || was[i] || !free[i] || (lastSaid && now - lastSaid <= 15000)) continue;
            bool other = false;
            for (int j = 0; j <= MAX_PLAYERS; ++j) other |= j != i && was[j] && act[j];
            if (other) continue;
            lastSaid = now;
            Game::QueueNotice((name[i].empty() ? std::string("A player") : name[i]) + " spotted by the police", true, Game::IconCops);
            break;
        }
        memcpy(was, act, sizeof(was));
    }
    if (hadOwn && !pursuit) ownEndAt = now;
    hadOwn = pursuit != nullptr;
    bool joinOpen = joinOf > 0 ? !resultsFreeze && OpenWorldShared(freeRoam, others[joinOf].place, pcShared) : openWorld;
    if (me && joinOf >= 0 && g_sp.copsEngage[others[joinOf].slot] && !pursuit && !newGrace && (!ownEndAt || now - ownEndAt > SharedPursuit::NEW_PURSUIT_GRACE_MS)) {
        static DWORD nextJoin = 0;
        float peerDist = -1.f;
        if (!joinOpen) {   // in a race: only when we are close to them
            void* mrb = RigidBodyOf(me);
            if (joinOf == 0) {
                void* orb = RigidBodyOf(g_ghost);
                if (orb && mrb) peerDist = Dist(RB_GetVec(orb, RB_GetPosition), RB_GetVec(mrb, RB_GetPosition));
            } else if (mrb) peerDist = Dist(others[joinOf].s->s.pos, RB_GetVec(mrb, RB_GetPosition));   // their last state
        }
        if (Tick::Due(now, nextJoin) && SharedPursuit::JoinTheirPursuit(joinOpen, true, peerDist)) {
            nextJoin = now + 20000;   // if the game starts none (no cops around yet), try again later
            bool ok = DebugForcePursuitImpl();
            LOG("Pursuit: %s is chased%s - %s", PlayerLogName(others[joinOf].slot).c_str(), joinOpen ? "" : " close to us in this event",
                ok ? "starting the same pursuit on us" : "no cop manager, no pursuit");
        }
    }
    // ---- the other player's cops spot us too: a chasing one close to our car, or a patrol one we speed past ----
    if (me && !pursuit && g_sp.anyCopsEngage && !newGrace) {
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
                    nextSpot = now + 15000;
                    bool ok = DebugForcePursuitImpl();
                    LOG("Pursuit: %s's cop %u spotted us (%.0f m) - %s", PlayerLogName(m.owner).c_str(), (unsigned)m.id, d, ok ? "starting a pursuit on us" : "no cop manager");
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

    // ---- our own pursuit, as the other game sees it ----
    g_sp.heat100 = 0; g_sp.flags = 0; g_sp.left10 = 0; g_sp.bar = 0; g_sp.barKind = 0; g_sp.copsNow = 0; g_sp.copsInvolved = 0;
    {   // a new event (or back to free roam): an escape from before is not news there
        uint32_t ev = Game::CurrentEventHash();
        if (ev != g_sp.lastEvent) {
            g_sp.lastEvent = ev; g_sp.sentEvaded = false;
            for (bool& c : g_sp.peerChasedInEvent) c = false;
        }
    }
    bool busted = false, bailed = false;
    int status = -1;
    float left = 0.f;
    if (pursuit) {
        busted = PRead<uint8_t>(pursuit, P_PerpBusted) != 0;
        bailed = PRead<uint8_t>(pursuit, P_Bailed) != 0;
        status = PRead<int>(pursuit, P_Status);
        left = PRead<float>(pursuit, P_CoolLeft);
        // after the undone wait P_CoolLeft keeps the finished meter (0) until the game's pursuit task runs: it
        // went out as "finished" and the partner's cooldown caught up to 0 - an instant escape (two-game test)
        // (for 1.5 s, not only while it still reads the old value: the next run of it went on to "finished" too)
        if (g_sp.stalePursuit == pursuit && status == PS_COOLDOWN && (left == g_sp.staleLeft || (int)(GetTickCount() - g_sp.staleUntil) < 0)) {
            float l = PRead<float>(pursuit, P_CoolNeed) - (PRead<float>(pursuit, P_Search) + PRead<float>(pursuit, P_SinceSeen));
            left = l > 0.f ? l : 0.f;
        } else g_sp.stalePursuit = nullptr;
        if (!busted && !bailed && status != PS_BUSTED && status != PS_EVADED) {
            g_sp.flags |= PURSUIT_ACTIVE;
            {   // AIPursuit::GetNumCops 0x433C90 / GetTotalNumCopsInvolved 0x4339D0
                int n = PRead<int>(pursuit, 0x20), all = PRead<int>(pursuit, 0x138);
                g_sp.copsNow = (uint8_t)(n < 0 ? 0 : n > 255 ? 255 : n);
                g_sp.copsInvolved = (uint8_t)(all < 0 ? 0 : all > 255 ? 255 : all);
            }
            // evade bar / seen: local cops only (vanilla). Mirrored peer cops must not fill or empty it.
            if (SeenByOwnCops(pursuit)) g_sp.flags |= PURSUIT_SEEN;
            if (status == PS_COOLDOWN) g_sp.flags |= PURSUIT_COOLDOWN;
            float unseen = PRead<float>(pursuit, P_UnseenInState), sinceSeen = PRead<float>(pursuit, P_SinceSeen);
            if (EvadeBarFull((g_sp.flags & PURSUIT_SEEN) != 0, status == PS_COOLDOWN, unseen, sinceSeen))
                g_sp.flags |= PURSUIT_READY;
            g_sp.left10 = LeftToWire(left);
            // in a hiding spot (the game's own flags, never the ones we answer for the other player's)
            if (status == PS_COOLDOWN && me)
                if (void* hp = Find(me, IPerpetratorHandle))
                    if (PRead<uint8_t>(hp, PERP_HiddenCar) || PRead<uint8_t>(hp, PERP_HiddenHeli)) g_sp.flags |= PURSUIT_HIDING;
            // the other player's cops see us too (our game knows only its own): a cop of theirs next to us keeps
            // us in the chase, and in cooldown it spots us again - the game's own "seen" (time since seen 0)
            {
                float d = -1.f;
                if (me && g_sp.anyCopsEngage) NotePeerCopsSeeingUs(me, now);
                int id = (me && g_sp.anyCopsEngage) ? PeerCopSpottingUs(me, &d) : -1;
                bool hidingNow = status == PS_COOLDOWN && me && [&] {
                    void* hp = Find(me, IPerpetratorHandle);
                    return hp && (PRead<uint8_t>(hp, PERP_HiddenCar) || PRead<uint8_t>(hp, PERP_HiddenHeli));
                }();
                uint32_t sinceHit = g_sp.peerCopHitAt ? now - g_sp.peerCopHitAt : 0xFFFFFFFFu;
                if (SharedPursuit::PeerCopKeepsUsSeen(true, hidingNow, g_sp.anyCopsEngage, id >= 0, sinceHit)) {
                    bool ownSeen = (g_sp.flags & PURSUIT_SEEN) != 0;
                    // OnTask: seen -> search 0, cooldown ends. Also when ours count as seeing us: their "seen" is any
                    // sighting in the last 7 s, the game's evade bar ran on regardless (1.9.6: it filled under their cop)
                    PWrite<float>(pursuit, P_SinceSeen, 0.f);
                    g_sp.flags |= PURSUIT_SEEN;
                    g_sp.flags &= ~PURSUIT_READY;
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
        if (status == PS_EVADED) { g_sp.flags |= PURSUIT_EVADED; g_sp.sentEvaded = true; }
        else if (status != PS_BUSTED && (g_sp.flags & PURSUIT_ACTIVE)) g_sp.sentEvaded = false;
    } else if (g_sp.sentEvaded) {
        g_sp.flags |= PURSUIT_EVADED;   // pursuit object already gone: keep the escape signal on the wire
    }
    if (g_sp.flags & (PURSUIT_ACTIVE | PURSUIT_BUSTED)) { g_sp.safehouseAt = 0; g_sp.jumpSafehouseAt = 0; }   // a later pursuit / a bust: that safehouse entry is old news
    if (SharedPursuit::SafehouseSignal(g_sp.safehouseAt, now)) g_sp.flags |= PURSUIT_SAFEHOUSE | PURSUIT_EVADED;
    else g_sp.safehouseAt = 0;
    if (status == PS_COOLDOWN && g_sp.lastStatus != PS_COOLDOWN) g_sp.coolEnteredAt = now;
    if (status != g_sp.lastStatus) {
        if (on && (status >= 0 || g_sp.lastStatus >= 0))
            LOG("Pursuit: ours %s -> %s", StatusName(g_sp.lastStatus < -1 ? -1 : g_sp.lastStatus), StatusName(status));
        g_sp.lastStatus = status;
    }
    // ---- 4. busted: count our own busts (the other game busts its player too if it shares this pursuit) ----
    if (!(g_sp.flags & PURSUIT_ACTIVE)) { ForgetPeerCopsSawUs(); g_sp.peerBust = 0.f; g_sp.peerPinned = false; }   // a new pursuit: their cops have to find us again
    if (!pursuit || !busted) g_sp.lastBustedPursuit = nullptr;   // the next pursuit may get the same address
    if (pursuit && busted && pursuit != g_sp.lastBustedPursuit) {
        g_sp.lastBustedPursuit = pursuit;
        g_sp.pendingBustUntil = 0;
        if (g_sp.bustingForPeerAt && now - g_sp.bustingForPeerAt < 15000)
            LOG("Pursuit: busted here too, as the other player was");
        else if (on) {
            ++g_sp.bustSeq;
            LOG("Pursuit: we were busted (count %u) - %s", (unsigned)g_sp.bustSeq,
                Game::CurrentEventHash() ? "in an event the other player is busted with us" : "the other player is busted too if they're in this pursuit with us");
        }
        g_sp.bustingForPeerAt = 0;
    }
    if (!on) {
        // alone again (they left / disconnected): our pursuit is the plain game's from here on
        if (g_sp.sharedHidePerp || g_sp.peerSpotting || g_sp.peerCopHitAt)
            LOG("Pursuit: the other player is gone - our pursuit and cooldown run as in the plain game");
        g_sp.peerBust = 0.f; g_sp.peerBustAt = 0; g_sp.peerPinned = false; g_sp.peerReadyBeforeCool = false;
        for (auto& h : g_sp.heat) h = {};
        for (auto& b : g_sp.bust) b = {};
        g_sp.pendingBustUntil = 0; g_sp.lastCool = -1; g_sp.peerCopsEngage = false;
        for (bool& e : g_sp.copsEngage) e = false;
        g_sp.anyCopsEngage = false;
        g_sp.holdValid = false; g_sp.coolPrevLeft = -1.f; g_sp.coolPerTick = 0.f; g_sp.coolSkipRate = false;
        g_sp.sentEvaded = false;
        g_sp.boardHoldEvade = false; g_sp.peerCopsNow = g_sp.peerCopsInvolved = 0;   // the board stops counting them
        if (g_sp.sharedHidePerp) UnforceBoardHidden();
        g_sp.sharedHidePerp = nullptr;
        g_sp.peerCopHitAt = 0; g_sp.peerSpotting = false;
        ForgetPeerCopsSawUs();
        if (g_tally.live) SharedPursuit::TallyStop(g_tally);
        g_tallyPursuit = nullptr;
        return;
    }
    bool peerHere = others[0].here;

    // ---- 1. heat: the hottest of us all, every way ----
    void* perp = (me && openWorld && !NisActive()) ? Find(me, IPerpetratorHandle) : nullptr;
    if (perp) {
        float mine = VCall<float(__thiscall*)(void*)>(perp, 1)(perp);
        g_sp.heat100 = HeatToWire(mine);
        float take = 0.f;
        for (int i = 0; i < nOthers; ++i) {
            SharedPursuit::HeatTracker& ht = g_sp.heat[others[i].slot];
            float t = others[i].here ? HeatToTake(ht, mine, others[i].s->s.heat100) : 0.f;
            if (!others[i].here) ht.lastPeer = 0;   // a gap: their next value is a baseline (synced stays)
            if (t > take) take = t;
        }
        if (take > 0.f) {
            VCall<void(__thiscall*)(void*, float)>(perp, 2)(perp, take);
            g_sp.heat100 = HeatToWire(take);
            LOG("Pursuit: heat %.2f -> %.2f (the other player's heat)", mine, take);
        }
    } else for (auto& h : g_sp.heat) h.lastPeer = 0;

    // ---- 4. the other player was busted: in an event both of us are in it fails the event for both, and in free
    //      roam a pursuit we share busts both - so we are busted too (the game's own arrest and cutscene) ----
    {
        uint32_t ev = Game::CurrentEventHash();
        bool bustedHere = pursuitAll && (PRead<uint8_t>(pursuitAll, P_PerpBusted) || PRead<int>(pursuitAll, P_Status) == PS_BUSTED);
        for (int i = 0; i < nOthers; ++i) {
            const Net::Snapshot& o = *others[i].s; int k = others[i].slot;
            if (!o.valid || !PeerJustBusted(g_sp.bust[k], o.s.bustSeq)) continue;
            bool ourLive = pursuitAll && (g_sp.flags & PURSUIT_ACTIVE);
            if (BustWithThem(g_sp.eventBust[k], ev, now, resultsFreeze, bustedHere)) {
                g_sp.pendingBustUntil = now + SHARED_BUST_TRY_MS; g_sp.pendingStarted = false; g_sp.pendingEvent = ev;
                g_sp.nextForce = 0;
                LOG("Pursuit: the other player was busted in event %08X - %s", ev,
                    pursuitAll ? "busting us too (the event is lost for both)" : "no pursuit here, starting one to bust us too");
            } else if (BustTogetherInFreeRoam(ev, ourLive, g_sp.peerLiveWithOurs[k], resultsFreeze, bustedHere)) {
                g_sp.pendingBustUntil = now + SHARED_BUST_TRY_MS; g_sp.pendingStarted = false; g_sp.pendingEvent = 0;
                g_sp.nextForce = 0;
                LOG("Pursuit: the other player was busted in our shared pursuit - busting us too");
            } else if (ev && bustedHere) LOG("Pursuit: the other player was busted - we already are");
            else if (ev && resultsFreeze) LOG("Pursuit: the other player was busted - we are done with this event, nothing happens");
            else LOG("Pursuit: the other player was busted - %s", ev ? "not in the same event, ours continues" : "not in a pursuit with us, nothing happens here");
        }
        if (g_sp.pendingBustUntil) {
            if (ev != g_sp.pendingEvent || resultsFreeze || (int)(now - g_sp.pendingBustUntil) > 0) {
                LOG("Pursuit: gave up busting us with the other player (%s)", ev != g_sp.pendingEvent ? "left the event" :
                                                                              resultsFreeze ? "results screen" : "no pursuit came");
                g_sp.pendingBustUntil = 0;
            } else if (bustedHere) {
                g_sp.pendingBustUntil = 0;
            } else if (pursuitAll && !PRead<uint8_t>(pursuitAll, P_Bailed)) {
                PWrite<float>(pursuitAll, P_BustTimer, 10.f);   // above the 5 s limit: the game busts us on its next sim tick
                g_sp.bustingForPeerAt = now;
            } else if (!pursuitAll && !g_sp.pendingEvent) {
                g_sp.pendingBustUntil = 0;          // free roam: our pursuit ended meanwhile - nothing to bust
            } else if (!pursuitAll && Tick::Due(now, g_sp.nextForce)) {
                g_sp.nextForce = now + 2500;
                bool ok = DebugForcePursuitImpl();
                if (!g_sp.pendingStarted) LOG("Pursuit: starting a pursuit to bust us with the other player - %s", ok ? "requested" : "no cop manager");
                g_sp.pendingStarted = true;
            }
        }
    }

    // ---- 5. cooldown: enter immediately; freeze / reset the meter; escape only when both finish ----
    // peer.evaded is honoured even if they already left free roam (they entered a safehouse).
    int coolNow = -1;
    void* hidePerp = nullptr;
    View mine{};
    mine.inPursuit = (g_sp.flags & PURSUIT_ACTIVE) != 0;
    mine.seen = (g_sp.flags & PURSUIT_SEEN) != 0;
    mine.cooling = status == PS_COOLDOWN;
    mine.left = left;
    mine.ready = (g_sp.flags & PURSUIT_READY) != 0;
    mine.busted = busted;
    mine.hiding = (g_sp.flags & PURSUIT_HIDING) != 0;
    // cooldown progress per tick (a hiding spot, ours or shared, starts at its ~3x rate); our hold margin
    if (mine.cooling && !mine.seen) {
        float d = g_sp.coolPrevLeft - left;
        // P_CoolLeft moves only on the game's own pursuit task (~400 ms): a step we caused (catch-up, undone
        // wait) is the next change of it, however many frames later, and is not measured
        if (g_sp.coolPrevLeft >= 0.f && d != 0.f) {
            if (!g_sp.coolSkipRate && d > g_sp.coolPerTick) g_sp.coolPerTick = d;
            g_sp.coolSkipRate = false;
        }
        g_sp.coolPrevLeft = left;
    } else { g_sp.coolPrevLeft = -1.f; g_sp.coolPerTick = 0.f; g_sp.coolSkipRate = false; }
    float seedTick = PURSUIT_TICK_S * (mine.hiding || g_sp.sharedHidePerp ? 3.f : 1.f);
    float holdLeft = EscapeHoldLeft(g_sp.coolPerTick > seedTick ? g_sp.coolPerTick : seedTick);
    // the cooldown starts after a wait at the evade limit: the wait doesn't count (the progress goes back)
    bool undidWait = false;
    if (g_sp.holdValid && (!pursuit || pursuit != g_sp.holdPursuit || mine.seen)) g_sp.holdValid = false;
    float need0 = (g_sp.holdValid && status == PS_COOLDOWN) ? PRead<float>(pursuit, P_CoolNeed) : 0.f;
    // (OnTask sets the requirement every run before the cooldown can start (0x443D5E): 0 only without heat
    // attributes - nothing to undo then)
    if (g_sp.holdValid && status == PS_COOLDOWN && need0 > 0.f) {
        g_sp.holdValid = false;
        float search = PRead<float>(pursuit, P_Search), since = PRead<float>(pursuit, P_SinceSeen);
        UndoEvadeWait(need0, g_sp.holdProgress, search, since);
        PWrite<float>(pursuit, P_Search, search);
        PWrite<float>(pursuit, P_SinceSeen, since);
        undidWait = true; g_sp.coolSkipRate = true;
        float before = left;
        g_sp.stalePursuit = pursuit; g_sp.staleLeft = left; g_sp.staleUntil = GetTickCount() + 1500;
        // what is left now, here and on the wire: the old value still held the wait (a finished meter, sent as 0)
        left = need0 - (search + since);
        if (left < 0.f) left = 0.f;
        mine.left = left;
        g_sp.left10 = LeftToWire(left);
        LOG("Pursuit: cooldown after the wait at the evade limit - %.1f s left (%.1f before; the wait doesn't count)", left, before);
    }
    mine.held = mine.cooling && !mine.seen && (g_sp.lastCool == (int)Cool::HoldEscape || left <= holdLeft);
    // The others we share the cooldown with decide as one partner (SharedPursuit::MergePeers).
    View theirsOf[MAX_PLAYERS], theirsInOf[MAX_PLAYERS]; int nCool = 0;
    View theirs0{}, theirsIn0{};     // the primary partner's, when nobody shares the cooldown
    bool groupHere = false;
    for (int i = 0; i < nOthers; ++i) {
        const Net::Snapshot& o = *others[i].s; int k = others[i].slot;
        bool sameEv = others[i].place == SharedPursuit::Place::SameEvent;
        View t = o.valid ? FromWire(o.s.pursuitFlags, o.s.coolLeft10) : View{};
        // their "ready" debounced (SharedPursuit::DebounceReady): every route into and out of the shared cooldown
        // (the evade hold, back to the chase) decides on it, so a flicker of theirs can't make ours flap. A fresh
        // pursuit of theirs (or none) starts it over.
        bool theirReadyRaw = t.ready;
        if (!t.inPursuit || !(g_sp.flags & PURSUIT_ACTIVE)) g_sp.peerReady[k] = SharedPursuit::ReadyDebounce{};
        else t.ready = SharedPursuit::DebounceReady(g_sp.peerReady[k], t.ready, now);
        // into the cooldown only while their bar is full right now too (debounced it stayed "ready" for 0.7 s
        // after they were spotted: we went in alone, and straight back out - the user's flip-flop)
        View tIn = t; tIn.ready = t.ready && theirReadyRaw && !t.seen;
        // In an event their escape counts only once their pursuit was live in this event (an older
        // escape signal must not end ours - that would win the event for us).
        if (sameEv && t.inPursuit) g_sp.peerChasedInEvent[k] = true;
        if (!sameEv) g_sp.peerChasedInEvent[k] = false;
        // their pursuit live during this pursuit of ours (reset whenever ours isn't live)
        if (!mine.inPursuit) g_sp.peerLiveWithOurs[k] = false;
        else if (o.valid && t.inPursuit) g_sp.peerLiveWithOurs[k] = true;
        bool evadedHere = o.valid && PeerEscapeCounts(others[i].place, t.evaded, g_sp.peerChasedInEvent[k], g_sp.peerLiveWithOurs[k]);
        if (!evadedHere) t.evaded = tIn.evaded = false;
        if (i == 0) { theirs0 = t; theirsIn0 = tIn; }
        if (others[i].here || evadedHere) {
            theirsOf[nCool] = t; theirsInOf[nCool] = tIn; ++nCool;
            groupHere = groupHere || others[i].here;
        }
    }
    View theirs = nCool ? MergePeers(theirsOf, nCool) : theirs0;
    View theirsIn = nCool ? MergePeers(theirsInOf, nCool) : theirsIn0;
    bool peerForCool = nCool > 0;
    {   // a partner drove into the safehouse: our pursuit (shared with theirs) ends there too and the game takes
        // us in, as if we had driven in ourselves - in a chase or in the cooldown
        if (!pursuitAll) g_sp.followedSafehouse = nullptr;
        int who = -1;
        for (int i = 0; i < nOthers && who < 0; ++i) {
            const Net::Snapshot& o = *others[i].s;
            if (o.valid && (o.s.pursuitFlags & PURSUIT_SAFEHOUSE) && g_sp.peerLiveWithOurs[others[i].slot]) who = others[i].slot;
        }
        if (SharedPursuit::FollowIntoSafehouse(who >= 0, who >= 0, pursuit && mine.inPursuit && !busted, freeRoam,
                                               resultsFreeze, pursuit && pursuit == g_sp.followedSafehouse)) {
            g_sp.followedSafehouse = pursuit;
            EnterSafehouseWithPartner(pursuit);
            peerForCool = false;   // ended: no cooldown decision on it this tick
            LOG("Pursuit: %s drove into the safehouse - ours ends there too (%s), into the safehouse", PlayerLogName(who).c_str(), StatusName(status));
        }
    }
    if (g_sp.backHoldPursuit) {
        if (pursuit != g_sp.backHoldPursuit || mine.seen || (int)(now - g_sp.backHoldUntil) > 0) g_sp.backHoldPursuit = nullptr;
        else if (status != PS_COOLDOWN) {
            float since = g_sp.backHoldSince > SEEN_LIMIT_S + 0.5f ? g_sp.backHoldSince : SEEN_LIMIT_S + 0.5f;
            PWrite<float>(pursuit, P_SinceSeen, since);
            PWrite<float>(pursuit, P_UnseenInState, HOLD_UNSEEN_S);
            g_sp.backHoldPursuit = nullptr;
            LOG("Pursuit: out of the cooldown for the other player - our evade bar stays full (%.1f s unseen)", since);
        }
    }
    if (status != PS_COOLDOWN) g_sp.peerReadyBeforeCool = peerForCool && theirsIn.ready;
    if ((g_sp.flags & PURSUIT_ACTIVE) && peerForCool) {
        Decision d = groupHere || theirs.evaded ? DecideCooldown(mine, mine.cooling ? theirs : theirsIn, true) : Decision{ Cool::Free };
        if (d.what == Cool::BackToChase && g_sp.peerReadyBeforeCool && InCooldownGrace(status == PS_COOLDOWN, now - g_sp.coolEnteredAt))
            d = Decision{ Cool::Free };
        coolNow = (int)d.what;
        if (d.what == Cool::ForceEscape) {
            // not once the event is over for us: the game started a pursuit again on every forced escape
            // (the screen flashed "evaded" / "pursuit" for seconds on a pursuit challenge win)
            if (!resultsFreeze) ForceLocalEscape(pursuit);
            if (coolNow != g_sp.lastCool && !resultsFreeze) LOG("Pursuit: the other player evaded (safehouse) - ending ours as an escape");
            // our escape's results are up: their escape is used up. The game can keep (or start again) a chase
            // with the cops still around - their old escape must not end that one too, or every closed results
            // screen brought the next one (the host's endless escape / milestone screens while the partner
            // waited in the safehouse). It counts again once their pursuit is live with ours.
            if (resultsFreeze) {
                bool used = false;
                for (int k = 0; k < MAX_PLAYERS; ++k) if (g_sp.peerLiveWithOurs[k]) { g_sp.peerLiveWithOurs[k] = false; used = true; }
                if (used) LOG("Pursuit: the other player's escape ended ours - it ends no later chase of ours");
            }
        } else if (d.what == Cool::HoldEvade && pursuit && status != PS_COOLDOWN) {
            // the game starts the cooldown once the unseen time passes 2.5 s: keep it just under
            if (PRead<float>(pursuit, P_UnseenInState) > HOLD_UNSEEN_S) PWrite<float>(pursuit, P_UnseenInState, HOLD_UNSEEN_S);
            if (mine.ready && (!g_sp.holdValid || g_sp.holdPursuit != pursuit)) {   // the wait starts once ours is full
                g_sp.holdValid = true; g_sp.holdPursuit = pursuit;
                g_sp.holdProgress = PRead<float>(pursuit, P_Search) + PRead<float>(pursuit, P_SinceSeen);
            }
        } else if (d.what == Cool::BackToChase && pursuit && status == PS_COOLDOWN) {
            // seen: the game ends the cooldown (as for a spot). We were not seen ourselves: once out, our evade
            // bar is put back full (held there by HoldEvade) - not reset to the middle
            if (!g_sp.backHoldPursuit) { g_sp.backHoldPursuit = pursuit; g_sp.backHoldSince = PRead<float>(pursuit, P_SinceSeen); g_sp.backHoldUntil = now + 2000; }
            PWrite<float>(pursuit, P_SinceSeen, 0.f);
        } else if (d.what == Cool::HoldEscape && pursuit && status == PS_COOLDOWN && !mine.seen) {
            float search = PRead<float>(pursuit, P_Search), since = PRead<float>(pursuit, P_SinceSeen);
            float need = PRead<float>(pursuit, P_CoolNeed);
            DelayProgress(need, holdLeft, search, since);
            PWrite<float>(pursuit, P_Search, search);
            PWrite<float>(pursuit, P_SinceSeen, since);
            g_sp.left10 = 0;   // finished, as the partner sees it (we only hold it back)
        } else if (d.what == Cool::Free && mine.held && pursuit && status == PS_COOLDOWN && groupHere &&
                   theirs.inPursuit && !theirs.busted && !g_sp.pendingBustUntil && CooldownFinished(theirs)) {
            // the wait is over: escape now, not after the held-back rest of the meter (both escape together).
            // Only when they finished too: near the end with no hold (left under the margin), or with them busted
            // (we are being busted with them), the meter runs on as usual.
            float search = PRead<float>(pursuit, P_Search), since = PRead<float>(pursuit, P_SinceSeen);
            CompleteCooldown(PRead<float>(pursuit, P_CoolNeed), search, since);
            PWrite<float>(pursuit, P_Search, search);
            PWrite<float>(pursuit, P_SinceSeen, since);
        }
        // both in cooldown: one cooldown (the one further on), and the hiding spot of either counts for both
        if (d.what == Cool::Free && groupHere && !resultsFreeze && pursuit && status == PS_COOLDOWN && !undidWait) {
            // to whoever is furthest on (each of them catches up the same way)
            float add = 0.f, theirLeft = theirs.left;
            bool shareHide = false;
            for (int i = 0; i < nCool; ++i) {
                float a = CooldownCatchUp(mine, theirsOf[i], true);
                if (a > add) { add = a; theirLeft = theirsOf[i].left; }
                shareHide = shareHide || ShareHidingSpot(mine, theirsOf[i], true);
            }
            // P_CoolLeft is only recomputed by the game's own pursuit task: while it hasn't run since our
            // last catch-up (pause menu, a sim stall) the same difference must not be added again
            if (add > 0.f && mine.left == g_sp.catchUpLeftSeen) add = 0.f;
            if (add > 0.f) {
                g_sp.coolSkipRate = true;
                g_sp.catchUpLeftSeen = mine.left;
                float search = PRead<float>(pursuit, P_Search);
                PWrite<float>(pursuit, P_Search, search + add);
                if (add >= 1.f || g_sp.catchUpLogged == 0.f) {
                    g_sp.catchUpLogged = add;
                    LOG("Pursuit: cooldown caught up with the other player's (%.1f s left here -> %.1f s, as there)", mine.left, theirLeft);
                }
            }
            if (shareHide && me) hidePerp = Find(me, IPerpetratorHandle);
        } else { g_sp.catchUpLogged = 0.f; g_sp.catchUpLeftSeen = -1.f; }
        if (coolNow != g_sp.lastCool) {
            if (d.what == Cool::HoldEvade) LOG("Pursuit: %s evade bar is not full - no cooldown until both are full",
                                               theirsIn.ready ? "our" : "the other player's");
            else if (d.what == Cool::BackToChase) LOG("Pursuit: the other player is not in the cooldown (spotted) - we leave it too, back to the chase%s",
                                                       mine.hiding ? " (from a hiding spot)" : "");
            else if (d.what == Cool::HoldEscape) LOG("Pursuit: our cooldown is finished - waiting for the other player to finish before we escape");
            else if (d.what != Cool::ForceEscape && theirs.inPursuit) LOG("Pursuit: cooldown runs as usual (%s here, %s there)",
                                           mine.seen ? "seen" : (mine.cooling ? "in cooldown" : "hiding"),
                                           theirs.seen ? "seen" : (theirs.cooling ? "in cooldown" : "hiding"));
        }
    }
    g_sp.boardHoldEvade = coolNow == (int)Cool::HoldEvade && pursuit && status != PS_COOLDOWN;
    g_sp.lastCool = coolNow;
    if (hidePerp != g_sp.sharedHidePerp) {
        if (hidePerp) LOG("Pursuit: the other player is in a hiding spot - our cooldown runs at the hiding-spot speed too (HUD: HIDDEN)");
        else if (g_sp.sharedHidePerp) LOG("Pursuit: hiding spot no longer shared (%s)",
                                         !theirs.hiding ? "they left it" : mine.hiding ? "we are in one ourselves" : "not both in cooldown");
        g_sp.sharedHidePerp = hidePerp;
        if (!hidePerp) UnforceBoardHidden();
    }

    // ---- 7. cost to state / bounty: what either of you earned counts for both ----
    {
        bool live = pursuit && (g_sp.flags & PURSUIT_ACTIVE) && !busted;
        View t0 = theirs0;
        bool joint = live && peerHere && t0.inPursuit && !t0.busted;
        int pn = joint && peer.valid ? peer.s.copsNow : 0, pa = joint && peer.valid ? peer.s.copsInvolved : 0;
        bool jointOf[MAX_PLAYERS] = {};
        for (int i = 1; i < nOthers; ++i) {     // the extra players' cops count on our board too
            const Net::Snapshot& o = *others[i].s;
            View t = FromWire(o.s.pursuitFlags, o.s.coolLeft10);
            jointOf[others[i].slot] = live && others[i].here && t.inPursuit && !t.busted;
            if (jointOf[others[i].slot]) { pn += o.s.copsNow; pa += o.s.copsInvolved; }
        }
        void* perpAll = (pursuit && me) ? Find(me, IPerpetratorHandle) : nullptr;
        SharedTallyTick(pursuit, perpAll, live, joint, jointOf);
        if (pn != g_sp.peerCopsNow || pa != g_sp.peerCopsInvolved) {
            if (pn || pa || g_sp.peerCopsInvolved) LOG("Pursuit: board adds the partner's cops - %d chasing, %d involved", pn, pa);
            g_sp.peerCopsNow = pn; g_sp.peerCopsInvolved = pa;
        }
    }

    // status line every 5 s while either of you is chased
    static DWORD nextLog = 0;
    if ((pursuit || (peer.valid && (peer.s.pursuitFlags & PURSUIT_ACTIVE))) && Tick::Due(now, nextLog)) {
        nextLog = now + 5000;
        uint8_t pf = peer.valid ? peer.s.pursuitFlags : 0;
        LOG("Pursuit: shared - here %s%s%s, %.1f s left, heat %.2f | there %s%s%s, %.1f s left, heat %.2f",
            StatusName(status), (g_sp.flags & PURSUIT_SEEN) ? " seen" : "",
            (g_sp.flags & PURSUIT_HIDING) ? " hiding" : (g_sp.sharedHidePerp ? " hiding (theirs)" : ""), left, g_sp.heat100 / 100.f,
            (pf & PURSUIT_ACTIVE) ? ((pf & PURSUIT_COOLDOWN) ? "cooldown" : "chase") : (pf & PURSUIT_BUSTED) ? "busted" : "none",
            (pf & PURSUIT_SEEN) ? " seen" : "", (pf & PURSUIT_HIDING) ? " hiding" : "", peer.valid ? peer.s.coolLeft10 / 10.f : 0.f, peer.valid ? peer.s.heat100 / 100.f : 0.f);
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
        auto chased = [](const Net::Snapshot& p) {
            return p.valid && p.s.pursuitBarKind == 1 && SharedPlaceNow(p) != SharedPursuit::Place::None;
        };
        if (connected && chased(peer)) {
            w[n].value = peer.s.pursuitBar; w[n].color = Game::PeerBlipColor(); strncpy_s(w[n].tag, SlotTag(Net::PrimarySlot()), 3); ++n;
        }
        for (int k = 0; k < MAX_PLAYERS && n < MAX_PLAYERS - 1; ++k) {
            if (k == Net::SelfSlot() || k == Net::PrimarySlot() || !Net::ExtraConnected(k)) continue;
            const Net::Snapshot& xs = Net::ExtraLatest(k);
            if (chased(xs)) { w[n].value = xs.s.pursuitBar; w[n].color = ExtraColor(k); strncpy_s(w[n].tag, SlotTag(k), 3); ++n; }
        }
    }
    // (1.8.0 asked FEScreens::ListAll for exactly the plain HUD - never true in a pursuit, so it never showed)
    const char* why = forced ? nullptr : !g_cfg.sharedPursuits ? "SharedPursuits=0" : !connected || !g_coopLinked ? "not linked"
                    : !n ? "nobody is chased here" : nullptr;
    if (!why) why = Game::GameFlowState() != 6 || !LocalVehicle() ? "not in the world" : NisActive() ? "a cutscene"
                    : g_sp.localBusted ? "we are busted"
                    : !FEScreens::IsPushed("HUD_SingleRace.fng") ? "no HUD"
                    : GameHudOff() ? "the game's HUD is off (look-back)"
                    : FEScreens::InGameMenuOpen() ? "a menu is open"
                    : nullptr;
    if (why && strcmp(why, lastWhy)) { lastWhy = why; if (n) LOG("Pursuit: the other players' bars not shown - %s", why); }
    if (!why) lastWhy = "";
    else n = 0;
    int own = 0;                         // our own meter on screen: 1 the chase, 2 the cooldown, 3 the chase + backup timer
    if (void* mp = n ? PursuitOf(LocalVehicle()) : nullptr) {
        int st = PRead<int>(mp, P_Status);
        own = st == PS_COOLDOWN ? 2 : st == PS_BACKUP ? 3 : st == PS_CHASE ? 1 : 0;
    }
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
// and the hit reaches the owner as a push, so neither game counted it. Our game counts it now (shared
// with the partner through the tally); TE_RAMMED marks a counted cop on both sides.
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
    if (!g_cfg.sharedPursuits || !g_coopLinked || !OwnerCopsEngage(owner)) return;   // free roam, or the same event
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
    s.heat100 = g_sp.heat100;
    s.pursuitFlags = g_sp.flags;
    s.bustSeq = g_sp.bustSeq;
    s.coolLeft10 = g_sp.left10;
    s.pursuitBar = g_sp.bar;
    s.pursuitBarKind = g_sp.barKind;
    s.copsNow = g_sp.copsNow;
    s.copsInvolved = g_sp.copsInvolved;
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
        {   // as our own cops: only while we are chased, and once that cop has seen us (engaged)
            uint32_t since = 0;
            bool saw = PeerCopSawUs(m.id, GetTickCount(), &since);
            if (!SharedPursuit::PeerCopOnOurMap(showAll != 0, !none, saw, since)) continue;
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
    if (!g_cfg.sharedPursuits || !g_coopLinked || !g_sp.peerCopsShown) return;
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
    int added = (g_cfg.sharedPursuits && g_coopLinked && g_sp.peerCopsShown) ? AddPeerCopsToList(&oldSize, saved) : 0;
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
    if (!g_cfg.sharedPursuits) { LOG("Pursuit: SharedPursuits=0 - each player has their own heat and pursuit"); return false; }
    bool m = PatchCallChecked(DrawCopsCall, DrawCopsFn, (void*)&hk_DrawCops);
    bool r = PatchCallChecked(RadarCall, RadarFn, (void*)&hk_RadarDetector);
    bool sh = PatchSafehouseEntry();
    LOG("Pursuit: safehouse entry %s", sh ? "shared (one drives in, all go in)" : "NOT shared (vtable slot differs)");
    bool hs = PatchPerpHidden();
    bool hb = PatchBoardHidden();
    bool bc = PatchBoardCops();
    LOG("Pursuit: shared pursuits on (minimap cops %s, radar detector %s, shared hiding spot %s, HIDDEN on the HUD %s, summed cop counts %s)",
        m ? "hooked" : "NOT hooked", r ? "hooked" : "NOT hooked", hs ? "ok" : "FAIL", hb ? "ok" : "FAIL", bc ? "ok" : "FAIL");
    return m && r;
}

#ifdef MWT_DEVTOOLS
// test 'safehouse': what the HUD's safehouse button does in the trigger (through the vtable slot, so the
// others are told as on a real entry). In a chase as well, unlike the game.
static int DebugEnterSafehouseImpl(void* p) {
    __try {
        void* vt = nullptr, *fn = nullptr;
        if (!Mem::Read((uintptr_t)p, vt) || !vt || !Mem::Read((uintptr_t)vt + 0x130, fn) || !fn) return 1;
        ((void(__thiscall*)(void*))fn)(p);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 2; }
    return 0;
}
std::string Game::DebugEnterSafehouse() {
    void* me = LocalVehicle();
    void* p = me ? PursuitOf(me) : nullptr;
    if (!p) return "no pursuit";
    int r = DebugEnterSafehouseImpl(p);
    if (r == 0) ArmSafehouseJump();   // away from the zone: as a follower (inside it the game's own trip goes first)
    return r == 0 ? "entering the safehouse (as the game's own entry)" : r == 1 ? "no pursuit vtable" : "failed";
}
#endif
