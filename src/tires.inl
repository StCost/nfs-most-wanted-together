// Flat tyres (tiresutil.h). Nothing is polled: the game's own puncture and repair calls tell us when our
// car's tyres change and we send that (PKT_TIRES); again when who sees us changes (a player joins, an event
// starts, we get another car). On another player's car here only its owner's state counts: spikes on our
// screen don't pop their tyres, and what our game repairs is put back.

namespace {
    constexpr uintptr_t ISpikeableId = 0x68CC70, IDamageableId = 0x405000;
    // the two racer damage classes: vtable slot of Puncture (ISpikeable 3) and ResetDamage (IDamageable 4)
    constexpr uintptr_t PunctureSlot[2] = { 0x8AD308, 0x8AD664 }, ResetSlot[2] = { 0x8AD334, 0x8AD690 };
    constexpr uintptr_t PunctureFn = 0x69C730, ResetFn = 0x69C930;
    typedef void(__thiscall* Puncture_t)(void*, unsigned);
    typedef void(__thiscall* Reset_t)(void*);

    uint8_t  g_tireMine = 0;              // what we last sent
    DWORD    g_tireStamp = 0, g_tireRepeatAt = 0;
    void*    g_tireCar = nullptr;         // our car at the last tick
    uint32_t g_tireEvent = 0, g_tireFlatAt = 0;
    uint32_t g_tireSince[MAX_PLAYERS] = {};   // Net::SlotSince of the player the state below belongs to
    bool     g_tireJoined = false;            // someone new since our last send to all
    uint8_t  g_tireWant[MAX_PLAYERS] = {};
    uint32_t g_tireWantStamp[MAX_PLAYERS] = {};
    bool     g_tireHave[MAX_PLAYERS] = {}, g_tireDirty[MAX_PLAYERS] = {};
    void*    g_tireOn[MAX_PLAYERS] = {};  // the car we last put their state on
}

static void* PeerCarOf(int k) { return k == Net::PrimarySlot() ? g_ghost : g_xg[k].iv; }

// the player whose car here owns this interface (ISpikeable / IDamageable); -1: not a player's car
static int TirePeerOf(void* itf, uintptr_t id) {
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        void* iv = PeerCarOf(k);
        if (iv && IsVehicle(iv) && Find(iv, id) == itf) return k;
    }
    return -1;
}

static void SendMyTires(bool changedNow) {
    g_tireStamp = GetTickCount();
    g_tireRepeatAt = changedNow ? (g_tireStamp + Tires::RepeatMs) | 1 : 0;
    Net::SendTires(g_tireMine, g_tireStamp);
}

// our car's tyres were just popped or repaired: read them and tell the others if they differ
static void ReadMyTires() {
    void* me = LocalVehicle();
    void* sp = me ? Find(me, ISpikeableId) : nullptr;
    if (!sp) return;
    uint8_t t[4] = {};
    for (int i = 0; i < 4; ++i) if (!Mem::Read((uintptr_t)sp + 0x1C + i, t[i])) return;
    uint8_t s = Tires::Pack(t);
    if (s == g_tireMine) return;
    g_tireMine = s;
    LOG("Tyres: ours are now %02X - sent", s);
    SendMyTires(true);
}

static void __fastcall hk_Puncture(void* self, void*, unsigned i) {
    int peer = -1; bool mine = false; uint8_t before = 1;
    __try {
        peer = TirePeerOf(self, ISpikeableId);
        void* me = peer < 0 ? LocalVehicle() : nullptr;
        mine = me && Find(me, ISpikeableId) == self;
        if (mine && i < 4) Mem::Read((uintptr_t)self + 0x1C + i, before);
    } __except (EXCEPTION_EXECUTE_HANDLER) { peer = -1; mine = false; }
    if (peer >= 0) return;          // their car: only they decide
    ((Puncture_t)PunctureFn)(self, i);
    if (!mine) return;
    __try {
        if (!before) { g_spikeHitAt = GetTickCount(); g_spikeHave = true; LOG("Spikes: our tyre %u was punctured - the others get the notice", i); }
        ReadMyTires();
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void __fastcall hk_TireReset(void* self, void*) {
    ((Reset_t)ResetFn)(self);
    __try {
        int peer = TirePeerOf(self, IDamageableId);
        if (peer >= 0) g_tireDirty[peer] = true;       // put their flats back (next tick)
        else if (void* me = LocalVehicle()) if (Find(me, IDamageableId) == self) ReadMyTires();
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// put player k's tyres on their car here; false: no car to put them on yet
static bool ApplyPeerTires(int k, void* iv) {
    __try {
        if (!IsVehicle(iv)) return false;
        void* sp = Find(iv, ISpikeableId);
        if (!sp) return false;
        for (int i = 0; i < 4; ++i) {
            uint8_t want = Tires::Get(g_tireWant[k], i);
            uint8_t* t = (uint8_t*)sp + 0x1C + i;
            if (want && !*t) {
                ((Puncture_t)PunctureFn)(sp, (unsigned)i);
                if (want == 1) *(float*)((uint8_t*)sp + 0xC + i * 4) = 180.f;   // flat as long as theirs, not an AI's half second
            }
            if (want == 2 || !want) *t = want;
        }
        LOG("Tyres: player %d's car shows %02X", k, g_tireWant[k]);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// another player in the slot (or none): the old one's flats and stamps are not theirs
static void TireSlotCheck(int k) {
    uint32_t since = Net::SlotSince(k);
    if (since == g_tireSince[k]) return;
    g_tireSince[k] = since; g_tireHave[k] = false; g_tireWant[k] = 0; g_tireDirty[k] = false;
    if (since) g_tireJoined = true;       // seen by a packet or by the tick, whichever comes first
}

// a borrowed racer goes back to the AI: without the flats it showed for its player
static void ClearTires(void* iv) {
    __try {
        if (!IsVehicle(iv)) return;
        if (uint8_t* sp = (uint8_t*)Find(iv, ISpikeableId)) memset(sp + 0x1C, 0, 4);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void OnTiresPacket(int k, uint8_t state, uint32_t stamp) {
    if (k < 0 || k >= MAX_PLAYERS) return;
    TireSlotCheck(k);
    if (!Tires::Newer(stamp, g_tireWantStamp[k], g_tireHave[k])) return;
    g_tireWantStamp[k] = stamp;
    if (g_tireHave[k] && g_tireWant[k] == state) return;     // the repeat
    g_tireHave[k] = true; g_tireWant[k] = state; g_tireDirty[k] = true;
}

// Compares only (no game reads but our car's pointer): the events that need a resend / re-apply.
void Game::TiresTick(uint32_t eventHash) {
    if (!g_ok || Game::GameFlowState() != 6) { g_tireCar = nullptr; memset(g_tireOn, 0, sizeof(g_tireOn)); return; }
    bool peers = false;
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        TireSlotCheck(k);
        if (g_tireSince[k]) peers = true;
    }
    void* me = LocalVehicle();
    bool resync = g_tireJoined || (eventHash && eventHash != g_tireEvent) || me != g_tireCar;
    g_tireEvent = eventHash; g_tireCar = me;
    if (me) g_tireJoined = false;
    // while a tyre of ours is flat, a look every few seconds: the game blows it out (and may mend it) on its own,
    // and a player whose game lost the state (packet, short disconnect) gets it again
    bool flat = g_tireMine && Tick::Every(GetTickCount(), g_tireFlatAt, Tires::FlatMs);
    if (me && (resync || flat)) ReadMyTires();                        // sends by itself what changed
    if (resync && peers && me) SendMyTires(true);
    else if (flat && peers && me && GetTickCount() - g_tireStamp >= Tires::RepeatMs) SendMyTires(false);
    else if (g_tireRepeatAt && (int32_t)(GetTickCount() - g_tireRepeatAt) >= 0) SendMyTires(false);
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        if (!g_tireHave[k]) continue;
        void* iv = PeerCarOf(k);
        if (!iv) { g_tireOn[k] = nullptr; continue; }
        if (iv != g_tireOn[k]) g_tireDirty[k] = true;
        if (g_tireDirty[k] && ApplyPeerTires(k, iv)) { g_tireDirty[k] = false; g_tireOn[k] = iv; }
    }
}

static void InstallTireSync() {
    Net::OnTires = &OnTiresPacket;
    int n = 0;
    for (int i = 0; i < 2; ++i) {
        uintptr_t p = 0, r = 0;
        if (Mem::Read(PunctureSlot[i], p) && p == PunctureFn) { Mem::PatchPointer((void*)PunctureSlot[i], (void*)&hk_Puncture); ++n; }
        if (Mem::Read(ResetSlot[i], r) && r == ResetFn) { Mem::PatchPointer((void*)ResetSlot[i], (void*)&hk_TireReset); ++n; }
    }
    LOG("Tyres: puncture and repair hooks %d/4", n);
}
