// Included from game.cpp (after event.inl).
// ---------------------------------------------------------------------------
// Horn ([Coop] Horn): in co-op the speedbreaker is off (CoopRulesImpl), so holding its key / button sounds
// our car's horn, and the other players hear it from our car (quieter with distance). Decisions and numbers:
// hornutil.h (tested). Only while co-op is linked; solo the speedbreaker works as in the plain game.
//
// Game side (speed.exe v1.3, read from the code):
//  Held: the human car's IInputPlayer (handle 0x403F80, vtable 0x8AC658); action queue at +0x10, queue+0x270 =
//    the bindings object, +4 = list head, nodes {next, prev, +0x14 action id, +0x20 current value}; the poll
//    writes 1 / 0 for a button every frame. GAMEBREAKER = action 8. Presses also reach IPlayer slot 20
//    ToggleGameBreaker 0x6EDD10 (vtable 0x8B0B10): hooked, a press there sounds the horn for TAP_MS.
//  Sound: the traffic horn's own path (CSIS_BeginHonk 0x4E6ED0 / CSIS_UpdateHOnk 0x4EFF40 / CSIS_EndHonk
//    0x4DE150) without a traffic car: a 0x28 block from Csis new 0x831667 (cdecl), {+0 instance, +4 sample
//    0..50, +8 volume 0..0x7FFF, +0xC pitch 4.12, +0x10 azimuth, +0x14 0, +0x18 25000, +0x1C 0, +0x20 0x7FFF,
//    +0x24 0}; Csis::Class::CreateInstance 0x831A8A(class 0x914924, blk+4, blk) (cdecl; < 0: bind the
//    "ENV_STATIC" descriptor 0x8F0288 with 0x83198B (thiscall on the class) and retry); SetMemberData
//    0x83179C (thiscall on the instance, blk+4); stop 0x831782 (thiscall on the instance) + free 0x831682.
//  Sample: the horn sample of a traffic car is byte [[EAX_CarState+0x208]+0x4C]; car states hang off the
//    CarSoundConn list (array 0x913E74, count 0x913E7C; conn +0x14 = EAX_CarState, state +0x228 context
//    (0 player, 1 AI, 2 cop, 3 traffic), +0x40 position).
// ---------------------------------------------------------------------------
namespace {
    namespace HU = Horn;
    constexpr uintptr_t CsisNew = 0x831667, CsisFree = 0x831682, CsisCreate = 0x831A8A, CsisBindClass = 0x83198B;
    constexpr uintptr_t CsisSetData = 0x83179C, CsisStop = 0x831782;
    constexpr uintptr_t EnvStaticClass = 0x914924, EnvStaticDesc = 0x8F0288;
    constexpr uintptr_t ToggleBreakerFn = 0x6EDD10, ToggleBreakerSlot = 0x8B0B10 + 20 * 4;
    constexpr uintptr_t SoundConns = 0x913E74, SoundConnCount = 0x913E7C;
    constexpr int DefaultHornSample = 2;    // used until a traffic car's horn sample is seen (see HornSample)

    struct HornVoice {
        int32_t* blk = nullptr;   // the Csis block while it sounds
        int      volume = 0;          // what the sound system has now
        int      sample = 0;
        float    gain = 0.f;           // the attack / release envelope, 0..1 (hornutil.h EnvelopeStep)
        int      target = 0;           // the volume at full gain (kept through the release)
        int      azimuth = 0;          // where it sounds from (block +0x10, hornutil.h Azimuth); 0 = ahead / our own
        float    bearing = 0.f;        // (log) the same in degrees, + = right
        bool     retryPending = false;   // the sound system gave no instance: not asked again before retryAt
        DWORD    retryAt = 0;
    };
    HornVoice g_ownHorn;
    HornVoice g_slotHorn[MAX_PLAYERS];
    const char* HornVoiceName(const void* v) {
        static const char* slot[] = { "slot0", "slot1", "slot2", "slot3", "slot4", "slot5", "slot6", "slot7" };
        if (v == &g_ownHorn) return "own";
        for (int k = 0; k < MAX_PLAYERS && k < 8; ++k) if (v == &g_slotHorn[k]) return slot[k];
        return "?";
    }
    bool      g_hornHooked = false;
    bool      g_hornOwnOn = false;          // our horn sounds now (sent in CarState::pad2[1])
    bool      g_hornHaveTap = false;
    DWORD     g_hornTapAt = 0;
    bool      g_hornTestActive = false;      // test command `horn`: sounds until g_hornTestUntil
    DWORD     g_hornTestUntil = 0;
    int       g_hornTestSample = -1;
    int       g_hornSeenSample = -1;         // the first traffic horn sample seen this session
    int       g_hornPresses = 0, g_hornHeard = 0;
    bool      g_hornTrace = false;           // test command `horntrace`: log every volume the sound system gets

    const char* HornVoiceName(const void* v);
    void HornTraceVol(const void* v, const char* what, int volume) {
        if (!g_hornTrace) return;
        const HornVoice* hv = (const HornVoice*)v;
        static LARGE_INTEGER f = {}; if (!f.QuadPart) QueryPerformanceFrequency(&f);
        LARGE_INTEGER c; QueryPerformanceCounter(&c);
        LOG("Horn trace: %s %s volume %d azimuth %d (they are at %.0f deg, + = right) at %.1f ms", HornVoiceName(v), what, volume,
            hv->blk ? hv->blk[4] : hv->azimuth, hv->bearing, c.QuadPart * 1000.0 / f.QuadPart);
    }

    // ---- Csis (raw: call inside __try) ----
    // *out gets the block as soon as an instance exists, so a fault after that can still stop it
    int32_t* HornStartRaw(int sample, int volume, int azimuth, int32_t** out) {
        int32_t* blk = ((int32_t*(__cdecl*)(uint32_t))CsisNew)(0x28);
        if (!blk) return nullptr;
        memset(blk, 0, 0x28);
        blk[1] = HU::ClampSample(sample);
        blk[6] = 25000; blk[8] = 0x7FFF;
        using CreateFn = int(__cdecl*)(void*, void*, void*);
        int r = ((CreateFn)CsisCreate)((void*)EnvStaticClass, blk + 1, blk);
        if (r < 0) {
            ((int(__thiscall*)(void*, void*))CsisBindClass)((void*)EnvStaticClass, (void*)EnvStaticDesc);
            r = ((CreateFn)CsisCreate)((void*)EnvStaticClass, blk + 1, blk);
        }
        if (r < 0 || !blk[0]) {
            ((void(__cdecl*)(void*))CsisFree)(blk);
            static int failed = 0;
            if (++failed <= 3) LOG("Horn: the sound system gave no horn instance (create %d)", r);
            return nullptr;
        }
        *out = blk;
        blk[2] = volume; blk[3] = HU::PITCH_1; blk[4] = azimuth & 0xFFFF;
        ((int(__thiscall*)(void*, void*))CsisSetData)((void*)blk[0], blk + 1);
        return blk;
    }
    void HornSetVolumeRaw(int32_t* blk, int volume, int azimuth) {
        if (!blk || !blk[0] || (blk[2] == volume && blk[4] == (azimuth & 0xFFFF))) return;
        blk[2] = volume; blk[4] = azimuth & 0xFFFF;
        ((int(__thiscall*)(void*, void*))CsisSetData)((void*)blk[0], blk + 1);
    }
    void HornStopRaw(int32_t* blk) {
        if (!blk) return;
        if (blk[0]) ((void(__thiscall*)(void*))CsisStop)((void*)blk[0]);
        ((void(__cdecl*)(void*))CsisFree)(blk);
    }
    // after an exception: stop the instance on its own (the block itself is left, it may be the fault)
    void HornStopAfterFault(int32_t* blk) {
        __try { if (blk && blk[0]) ((void(__thiscall*)(void*))CsisStop)((void*)blk[0]); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    // on / off / volume for one voice; returns false on an exception (the voice is stopped and dropped)
    bool HornVoiceSet(HornVoice& v, bool on, int sample, int volume) {
        DWORD now = GetTickCount();
        __try {
            if (!on || volume <= 0) { if (v.blk) { int32_t* b = v.blk; v.blk = nullptr; HornTraceVol(&v, "stop", 0); HornStopRaw(b); } return true; }
            if (!v.blk) {
                if (HU::Pending(v.retryPending, now, v.retryAt)) return true;   // last create failed: wait
                v.retryPending = false;
                v.sample = sample;
                HornStartRaw(sample, volume, v.azimuth, &v.blk);
                if (!v.blk) { v.retryPending = true; v.retryAt = now + 1000; return true; }
                HornTraceVol(&v, "start", volume);
            }
            else {
                if (v.blk[2] != volume || (g_hornTrace && abs(v.blk[4] - (v.azimuth & 0xFFFF)) > 1024)) HornTraceVol(&v, "set", volume);
                HornSetVolumeRaw(v.blk, volume, v.azimuth);
            }
            v.volume = volume;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            int32_t* b = v.blk; v.blk = nullptr; v.retryPending = true; v.retryAt = now + 1000;
            HornStopAfterFault(b);
            return false;
        }
    }

    // every frame: the horn wanted (on, at `volume`) or not; the envelope fades it in and out, the voice
    // starts with the first non-zero volume and stops once the release reaches silence
    bool HornVoiceDrive(HornVoice& v, bool on, int sample, int volume, float dtMs) {
        if (on && volume > 0) v.target = volume;
        else on = false;
        float start = HU::EnvelopeStart(v.gain, v.blk != nullptr, on, g_cfg.hornAttackMs);
        v.gain = start >= 0.f ? start : HU::EnvelopeStep(v.gain, on, dtMs, g_cfg.hornAttackMs, g_cfg.hornReleaseMs);
        int out = HU::EnvelopeVolume(v.target, v.gain);
        if (out <= 0) { v.gain = 0.f; return HornVoiceSet(v, false, 0, 0); }
        if (!on && !v.blk) { v.gain = 0.f; return true; }   // nothing sounding to fade out
        bool ok = HornVoiceSet(v, true, v.blk ? v.sample : sample, out);
        if (!v.blk) v.gain = 0.f;   // no voice from the sound system (it retries in 1 s): start from silence then, not at full volume
        return ok;
    }
    void HornVoiceCut(HornVoice& v) { v.gain = 0.f; HornVoiceSet(v, false, 0, 0); }

    // ---- the horn sample: a traffic car's ----
    struct SoundCarInfo { int context; int sample; float pos[3]; };
    int ListSoundCarsRaw(SoundCarInfo* out, int max) {
        uint8_t** arr = nullptr; int count = 0;
        if (!Mem::Read(SoundConns, arr) || !arr || !Mem::Read(SoundConnCount, count) || count <= 0 || count > 256) return 0;
        int n = 0;
        for (int i = 0; i < count && n < max; ++i) {
            uint8_t* conn = arr[i];
            if (!conn || !conn[0x11]) continue;
            uint8_t* cs = *(uint8_t**)(conn + 0x14);
            if (!cs) continue;
            SoundCarInfo& o = out[n++];
            o.context = *(const int*)(cs + 0x228);
            const uint8_t* layout = *(const uint8_t**)(cs + 0x208);
            o.sample = layout ? layout[0x4C] : -1;
            memcpy(o.pos, cs + 0x40, 12);
        }
        return n;
    }
    int ListSoundCars(SoundCarInfo* out, int max) {
        __try { return ListSoundCarsRaw(out, max); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
    // [Coop] HornSound >= 0: that one; else the first traffic car horn seen; else DefaultHornSample
    int HornSample() {
        if (g_hornTestSample >= 0) return g_hornTestSample;
        if (g_cfg.hornSound >= 0) return HU::ClampSample(g_cfg.hornSound);
        if (g_hornSeenSample < 0) {
            SoundCarInfo c[64];
            int n = ListSoundCars(c, 64);
            for (int i = 0; i < n; ++i)
                if (c[i].context == 3 && c[i].sample > 0 && c[i].sample <= HU::MAX_SAMPLE) {
                    g_hornSeenSample = c[i].sample;
                    LOG("Horn: using the traffic horn sample %d", g_hornSeenSample);
                    break;
                }
        }
        return g_hornSeenSample >= 0 ? g_hornSeenSample : DefaultHornSample;
    }

    // ---- our horn: the speedbreaker bind ----
    // In play (8 Dec, focused game) the speedbreaker binding's value stayed 0 while held: the game only
    // queues its presses, so hk_ToggleBreaker below does the work; the held value is a fallback.
    bool HornBindHeldRaw(void* iv) {
        uint8_t* ip = (uint8_t*)Find(iv, 0x403F80);
        if (!ip || VTable(ip) != 0x8AC658) return false;
        uint8_t* binds = *(uint8_t**)(ip + 0x10 + 0x270);
        if (!binds) return false;
        uint8_t* head = *(uint8_t**)(binds + 4);
        if (!head) return false;
        HU::Binding b[256]; int n = 0;
        for (uint8_t* node = *(uint8_t**)head; node && node != head && n < 256; node = *(uint8_t**)node) {
            b[n].action = *(const int*)(node + 0x14);
            b[n].value = *(const float*)(node + 0x20);
            ++n;
        }
        return HU::BindHeld(b, n);
    }
    // test: what the bind reader sees (found?, vtable, bindings, the ones with a value)
    void HornBindDumpRaw(void* iv, char* out, size_t cap) {
        uint8_t* ip = iv ? (uint8_t*)Find(iv, 0x403F80) : nullptr;
        if (!ip) { sprintf_s(out, cap, "input: none"); return; }
        uint8_t* binds = *(uint8_t**)(ip + 0x10 + 0x270);
        uint8_t* head = binds ? *(uint8_t**)(binds + 4) : nullptr;
        int len = sprintf_s(out, cap, "bindings found %d, held:", head ? 1 : 0);
        int n = 0;
        if (head)
            for (uint8_t* node = *(uint8_t**)head; node && node != head && n < 256; node = *(uint8_t**)node, ++n) {
                int a = *(const int*)(node + 0x14); float v = *(const float*)(node + 0x20);
                if (v != 0.f && len > 0 && (size_t)len < cap - 24) len += sprintf_s(out + len, cap - len, " %d=%.2f", a, v);
            }
        if (len > 0 && (size_t)len < cap - 16) sprintf_s(out + len, cap - len, " (%d)", n);
    }
    void HornBindDump(void* iv, char* out, size_t cap) {
        __try { HornBindDumpRaw(iv, out, cap); } __except (EXCEPTION_EXECUTE_HANDLER) { sprintf_s(out, cap, "input: fault"); }
    }
    bool HornBindHeld(void* iv) {
        __try { return iv && HornBindHeldRaw(iv); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    void __fastcall hk_ToggleBreaker(void* self, void*) {
        if (!g_rulesToggling && g_coopLinked && g_cfg.horn && g_cfg.noSpeedbreaker && Net::Stats().connected) {
            g_hornTapAt = GetTickCount(); g_hornHaveTap = true;
        }
        ((void(__thiscall*)(void*))ToggleBreakerFn)(self);
    }

    bool OurCarPos(float* pos) {
        __try {
            void* rb = RigidBodyOf(LocalVehicle());
            if (!rb) return false;
            memcpy(pos, RB_GetVec(rb, RB_GetPosition), 12);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    // The listener the game's own car sounds use (SFXCTL_3D*Pos, azimuth 0x4B5D70): player 0's camera, filled
    // by 0x4D5D40 every frame - world position (x, y) at 0x9144A0 and its view direction (x, y, unit) at 0x9144C0.
    // The game's world is Z up; car physics positions (ours, the snapshots) are Y up: world (x, y) = (phys z, -phys x).
    constexpr uintptr_t ListenerPos = 0x9144A0, ListenerDir = 0x9144C0;
    bool ListenerFrame(float* pos2, float* dir2) {
        __try {
            memcpy(pos2, (const void*)ListenerPos, 8); memcpy(dir2, (const void*)ListenerDir, 8);
            float l = dir2[0] * dir2[0] + dir2[1] * dir2[1];
            return l > 0.5f && l < 1.5f && pos2[0] == pos2[0] && pos2[1] == pos2[1];
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    inline void PhysToWorld2(const float* p, float* w) { w[0] = p[2]; w[1] = -p[0]; }
    void HornStopAll() {   // co-op / car gone: silent at once, no fade
        HornVoiceCut(g_ownHorn);
        for (auto& v : g_slotHorn) HornVoiceCut(v);
    }
    // ms since the last horn tick (0 on the first), from the performance counter
    float HornFrameMs() {
        static LARGE_INTEGER f = {}, last = {};
        if (!f.QuadPart) QueryPerformanceFrequency(&f);
        LARGE_INTEGER c; QueryPerformanceCounter(&c);
        float ms = last.QuadPart ? (float)((c.QuadPart - last.QuadPart) * 1000.0 / f.QuadPart) : 0.f;
        last = c;
        return ms > 250.f ? 250.f : ms;
    }
}

bool Game::InstallHorn() {
    if (!g_cfg.horn) { LOG("Horn: Horn=0 - the speedbreaker bind does nothing in co-op"); return false; }
    uintptr_t cur = 0;
    if (Mem::Read(ToggleBreakerSlot, cur) && cur == ToggleBreakerFn) {
        Mem::PatchPointer((void*)ToggleBreakerSlot, (void*)&hk_ToggleBreaker);
        g_hornHooked = true;
    }
    if (!g_cfg.noSpeedbreaker) LOG("Horn: NoSpeedbreaker=0 - the speedbreaker key keeps its own job; other players' horns are still heard");
    else LOG("Horn: the speedbreaker bind sounds the horn in co-op (press hook %s)", g_hornHooked ? "ok" : "FAIL");
    return g_hornHooked;
}

bool Game::HornOn() { return g_hornOwnOn; }

// Every frame: our horn from the bind, the other players' from their states.
void Game::HornTick(bool linked) {
    if (!g_cfg.horn) return;
    DWORD now = GetTickCount();
    float dtMs = HornFrameMs();
    bool live = g_ok && linked && Net::Stats().connected && GameFlowState() == 6 && !NisActive();
    float me[3] = {};
    void* iv = live ? LocalVehicle() : nullptr;
    if (!iv || !OurCarPos(me)) live = false;
    if (!live) {
        if (g_hornOwnOn) LOG("Horn: our horn off (co-op / car gone)");
        g_hornOwnOn = false; g_hornHaveTap = false;
        HornStopAll();
        return;
    }

    // ours
    if (g_hornTestActive && !HU::Pending(true, now, g_hornTestUntil)) { g_hornTestActive = false; g_hornTestSample = -1; }
    // the key sounds the horn only while the speedbreaker is off in co-op (NoSpeedbreaker=1)
    bool key = g_cfg.noSpeedbreaker && HU::OwnSounds(HornBindHeld(iv), now, g_hornTapAt, g_hornHaveTap);
    bool want = key || g_hornTestActive;
    bool ownStarted = !g_ownHorn.blk;
    HornVoiceDrive(g_ownHorn, want, want && !g_ownHorn.blk ? HornSample() : g_ownHorn.sample, HU::HORN_VOLUME, dtMs);
    if (want != g_hornOwnOn) {
        g_hornOwnOn = want;
        if (want) {
            if (++g_hornPresses <= 10 || g_hornPresses % 50 == 0)
                LOG("Horn: our horn on (sample %d, instance %08X, %d so far)", g_ownHorn.sample, (ownStarted && g_ownHorn.blk) ? (unsigned)g_ownHorn.blk[0] : 0u, g_hornPresses);
        } else if (g_hornPresses <= 10) LOG("Horn: our horn off (fading out over %d ms)", g_cfg.hornReleaseMs);
    }

    // theirs: from their car (HornPositional: the direction too, not only the distance)
    float lp[2] = {}, ld[2] = { 1, 0 };
    bool frame = false, asked = false;
    auto listener = [&] {   // read once, and only while a horn needs it (or the trace runs)
        if (asked) return;
        asked = true; frame = ListenerFrame(lp, ld);
    };
    // ahead / right of the listener in the world plane (the game's azimuth: +0x4000 = the view turned -90 deg)
    if (g_hornTrace) {
        listener();   // once in a while: is the conversion right? (the camera should sit near our car)
        static DWORD lastCheck = 0;
        if (now - lastCheck > 3000) {
            lastCheck = now; float mw[2]; PhysToWorld2(me, mw);
            LOG("Horn trace: listener %s at %.1f %.1f looking %.2f %.2f, our car (world) %.1f %.1f - %.1f m apart",
                frame ? "ok" : "NOT READ", lp[0], lp[1], ld[0], ld[1], mw[0], mw[1], sqrtf((mw[0] - lp[0]) * (mw[0] - lp[0]) + (mw[1] - lp[1]) * (mw[1] - lp[1])));
        }
    }
    int self = Net::SelfSlot(), prim = Net::PrimarySlot();
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        HornVoice& v = g_slotHorn[k];
        const Net::Snapshot* snap = nullptr;
        if (k == prim) snap = &Net::Latest();
        else if (k != self && Net::ExtraConnected(k)) snap = &Net::ExtraLatest(k);
        bool on = snap && snap->valid && snap->s.hasCar && HU::RemoteSounds(snap->s.pad2[1], now, snap->recvTick);
        int vol = 0; float d = 0;
        if (on) {
            float dx = snap->s.pos[0] - me[0], dy = snap->s.pos[1] - me[1], dz = snap->s.pos[2] - me[2];
            d = sqrtf(dx * dx + dy * dy + dz * dz);
            vol = HU::Volume(d);
            listener();
            const float lf[3] = { ld[0], ld[1], 0 }, lr[3] = { ld[1], -ld[0], 0 };
            float sw[2]; PhysToWorld2(snap->s.pos, sw);
            const float to[3] = { sw[0] - lp[0], sw[1] - lp[1], 0 };
            v.azimuth = frame && g_cfg.hornPositional ? HU::Azimuth(lf, lr, to) : 0;
            v.bearing = frame ? HU::BearingDeg(lf, lr, to) : 0.f;
        }
        bool was = v.blk != nullptr;
        HornVoiceDrive(v, on && vol > 0, on && vol > 0 && !v.blk ? HornSample() : v.sample, vol, dtMs);
        if (!was && v.blk && (++g_hornHeard <= 10 || g_hornHeard % 50 == 0))
            LOG("Horn: %s's horn on (%.0f m away, volume %d, sample %d, instance %08X, %d so far)",
                Net::SlotName(k), d, vol, v.sample, (unsigned)v.blk[0], g_hornHeard);
        if (was && !v.blk && g_hornHeard <= 10) LOG("Horn: %s's horn off", Net::SlotName(k));
    }
}

std::string Game::DebugHorn(const char* args) {
    if (!g_ok) return "game not recognised";
    float sec = 2.f; int sample = -1;
    if (args && *args) sscanf_s(args, "%f %d", &sec, &sample);
    if (!(sec > 0.f) || sec > 30.f) sec = 2.f;
    g_hornTestSample = sample >= 0 ? HU::ClampSample(sample) : -1;
    if (g_hornOwnOn || g_ownHorn.blk) HornVoiceCut(g_ownHorn), g_hornOwnOn = false;   // restart with the new sample
    g_hornTestUntil = GetTickCount() + (DWORD)(sec * 1000.f);
    g_hornTestActive = true;
    char buf[96]; sprintf_s(buf, "horn for %.1f s (sample %d)%s", sec, HornSample(), g_coopLinked && Net::Stats().connected ? "" : " - not linked: nothing sounds");
    return buf;
}
std::string Game::DebugHornTrace() { g_hornTrace = !g_hornTrace; return g_hornTrace ? "horn trace on" : "horn trace off"; }
// test: the sound cars' horn samples (traffic = context 3) and the speedbreaker bind values
std::string Game::DebugHorns() {
    if (!g_ok) return "game not recognised";
    SoundCarInfo c[64];
    int n = ListSoundCars(c, 64);
    int traffic = 0;
    for (int i = 0; i < n; ++i) {
        if (c[i].context == 3) ++traffic;
        LOG("Horn: sound car %d context %d sample %d at %.0f %.0f %.0f", i, c[i].context, c[i].sample, c[i].pos[0], c[i].pos[1], c[i].pos[2]);
    }
    void* iv = LocalVehicle();
    char dump[512]; HornBindDump(iv, dump, sizeof dump);
    LOG("Horn: %s", dump);
    char buf[128];
    sprintf_s(buf, "%d sound cars (%d traffic), horn sample %d, bind held %d, horns sounded %d", n, traffic, HornSample(), HornBindHeld(iv) ? 1 : 0, g_hornPresses);
    return buf;
}
