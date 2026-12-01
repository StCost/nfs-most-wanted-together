// ---------------------------------------------------------------------------
// Race intro cutscene: which car plays which part.
//
//  The cutscene (NISActivity) finds its cars by name: "car1".."car8" (cops "cop%d"). The names are given
//  through its car interface (vtable 0x8B0D78) slot 1, NISActivity::AddCar 0x6FC920 (thiscall, this = that
//  interface, UCrc32 name by value, IVehicle*; ret 8): it drops the old entry of that name and maps the
//  name to the car. CAnimScene (0x44AE50) and NIS_RevManager::Update (0x4C5770) look the names up again.
//  A race intro (0x641384) names us "car1", then the AI racers "car2".."carN" in slot order, then the other
//  players' racers (added after the AI ones since 8 players). Its scenes animate the first four or so: the
//  other players were never in it. So each normal AI racer's name goes to a player's racer (the partner
//  first, then by Net slot), and that AI racer gets the player's later name, which the scene doesn't use.
//  A rival and its helpers keep theirs. Only the names move: after the intro the race places every car on
//  its own grid slot as before (a player's racer is driven by that player's own game anyway).
// ---------------------------------------------------------------------------
namespace {
    constexpr uintptr_t NisAddCarSlot = 0x8B0D7C, NisAddCarFn = 0x6FC920, StringHash32Fn = 0x5CC240;
    constexpr uintptr_t RaceIntroAddCarRet = 0x641384;   // the race intro's naming loop (sub_640F00)
    uint32_t NisNameHash(const char* s) { return ((uint32_t(__cdecl*)(const char*))StringHash32Fn)(s); }
    // "car3" / "cop2" for a name hash we know, else the hash
    std::string NisCarName(uint32_t h) {
        char b[16];
        for (int i = 1; i <= 16; ++i) {
            sprintf_s(b, "car%d", i); if (NisNameHash(b) == h) return b;
            sprintf_s(b, "cop%d", i); if (NisNameHash(b) == h) return b;
        }
        sprintf_s(b, "%08X", h);
        return b;
    }
    std::string IntroCarWho(void* iv) {
        if (!iv) return "none";
        if (iv == LocalVehicle()) return "us";
        if (iv == g_replacedRacer) return "the partner's racer";
        for (int k = 0; k < MAX_PLAYERS; ++k) if (g_xRacerIv[k] == iv) return "player " + std::to_string(k) + "'s racer";
        if (void* ri = RacerInfoOf(iv)) {
            int slot = RacerSlotOfInfo(ri);
            int role = RacerRoleOfSlot(slot);
            return "AI racer slot " + std::to_string(slot) + (role == CoopRace::kRoleRival ? " (rival)" : role == CoopRace::kRoleHelper ? " (helper)" : "");
        }
        return "another car";
    }
    void LogNisAdd(uint32_t name, void* iv, void* ret) {
        LOG("Intro: %s -> %p (%s), from %p", NisCarName(name).c_str(), iv, IntroCarWho(iv).c_str(), ret);
    }
    void LogNisSwap(void* was) { LOG("Intro:   (in place of %s - the cutscene shows every player)", IntroCarWho(was).c_str()); }
    // this intro's swaps: player racer put into an AI racer's part, and that AI racer
    void* g_introIn[MAX_PLAYERS] = {}; void* g_introOut[MAX_PLAYERS] = {}; int g_introN = 0;
    void* g_introQueue[MAX_PLAYERS] = {}; int g_introQN = 0, g_introQNext = 0;
    bool IsPlayerRacer(void* iv) { return iv && (iv == g_replacedRacer || IsExtraRacerCar(iv)); }
    void IntroStart() {
        g_introN = g_introQN = g_introQNext = 0;
        if (!g_coopLinked) return;   // (the race parameters are set only after the intro names its cars)
        if (g_replacedRacer) g_introQueue[g_introQN++] = g_replacedRacer;
        for (int k = 0; k < MAX_PLAYERS && g_introQN < MAX_PLAYERS; ++k)
            if (g_xRacerIv[k] && g_xRacerIv[k] != g_replacedRacer && g_xRacerIv[k] != LocalVehicle()) g_introQueue[g_introQN++] = g_xRacerIv[k];
    }
    // the car this name should go to
    void* IntroCarFor(void* iv) {
        if (!iv) return iv;
        for (int i = 0; i < g_introN; ++i) if (g_introIn[i] == iv) return g_introOut[i];   // the player's own later name
        if (g_introQNext >= g_introQN || IsPlayerRacer(iv) || iv == LocalVehicle()) return iv;
        void* ri = RacerInfoOf(iv);
        if (!ri || RacerRoleOfSlot(RacerSlotOfInfo(ri)) != CoopRace::kRoleNormal) return iv;   // rival / helper / not a racer
        void* in = g_introQueue[g_introQNext++];
        if (g_introN < MAX_PLAYERS) { g_introIn[g_introN] = in; g_introOut[g_introN] = iv; ++g_introN; }
        return in;
    }
    void* IntroCarForSafe(uint32_t name, uint32_t car1, void* iv) {
        __try {
            if (name == car1) IntroStart();
            return IntroCarFor(iv);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return iv; }
    }
    void __fastcall hk_NisAddCar(void* self, void*, uint32_t name, void* iv) {
        void* ret = _ReturnAddress();
        static uint32_t car1 = 0;
        if (!car1) car1 = NisNameHash("car1");
        void* use = ret == (void*)RaceIntroAddCarRet ? IntroCarForSafe(name, car1, iv) : iv;
        __try { LogNisAdd(name, use, ret); if (use != iv) LogNisSwap(iv); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        ((void(__thiscall*)(void*, uint32_t, void*))NisAddCarFn)(self, name, use);
    }
}
static bool InstallIntroCarsHook() {
    uintptr_t cur = 0;
    bool ok = Mem::Read(NisAddCarSlot, cur) && cur == NisAddCarFn &&
              Mem::PatchPointer((void*)NisAddCarSlot, (void*)&hk_NisAddCar) != nullptr;
    LOG("Intro: cutscene car names %s", ok ? "watched" : "NOT watched (vtable slot differs)");
    return ok;
}
