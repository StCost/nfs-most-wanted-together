// [Career] AutoSave: the career is saved by itself after a race or other event, a milestone or a
// pursuit (escaped or busted), once back in free roam - also when the profile's own autosave is off.
//
// The game's own autosave (speed.exe v1.3): an EAutoSave event (0x620930) after the results screen
// (PhotoFinishScreen 0x5A7FD2), GRaceStatus::SetRoaming (0x5FE5AE) and GManager::NotifyPursuitEnded
// (0x602827) asks MemoryCard (*0x91CB20) for a save (+0x1F) only if ShouldDoAutoSave(false) (0x5184D0)
// agrees: the profile's autosave option on (cFrontendDatabase *0x91CF90 ->+0x10 ->+0x38), not in a boss
// race. MemoryCard::Tick (0x563D10) then calls StartAutoSave(false) (0x562AB0) once no SMS is pending.
// We call StartAutoSave(true) ourselves (forced: what the game does after its memory card screens,
// UIMemcardBase::InitComplete 0x562EF4): it shows the small autosave icon and writes the profile.
// Ours only fills in when the game's own can't: with the profile's autosave option on, the game saves by
// itself and ours stands down. Blacklist rival races are left to the game's own flow (it saves after the
// marker picks, which ours could otherwise cut into).
#include "autosaveutil.h"

namespace AutoSave {
    AutoSaveUtil::Gate g_gate;
    void Note(const char* why) {
        if (!g_cfg.autoSave) return;
        if (!g_gate.due) LOG("AutoSave: save due after %s", why);
        g_gate.Note(why);
    }
    // our event and pursuit, read here (the co-op ticks don't run without a session)
    void Read(uint32_t* eventHash, int* pursuitStatus, bool* rival) {
        *eventHash = 0; *pursuitStatus = -1; *rival = false;
        __try {
            void* parms = CurrentParms();
            if (parms && EventIdOf(parms)) { *eventHash = EventHashOf(parms); *rival = ((bool(__thiscall*)(void*))0x5FBD90)(parms); }
            void* p = PursuitOf(LocalVehicle());
            if (p) *pursuitStatus = PRead<int>(p, P_Status);
        } __except (EXCEPTION_EXECUTE_HANDLER) { *pursuitStatus = -2; }
    }
    // results, bust, rewards, loading and fade screens: the game is still busy with what just ended
    // (not FadeScreen.fng: the game keeps it pushed all through free roam)
    bool BusyScreen() {
        static const char* const kBusy[] = { "PostRace_Results.fng", "PostRace_Pursuit.fng", "PostRace_MilestoneRewards.fng",
            "InGameRivalChallenge.fng", "InGameRivalBio.fng",
            "Infractions.fng", "FadeScreenNoLoadingBar.fng", "Loading.fng", "Loading_Tips.fng",
            "Loading_Controller.fng", "PC_Loading.fng", "WS_Loading.fng", "WS_Loading_Controller.fng" };
        for (const char* s : kBusy) if (FEScreens::IsPushed(s)) return true;
        return FEScreens::InGameMenuOpen();
    }
    enum Result { NotNow, Saved, GameSaves };
    Result Save() {
        __try {
            uint8_t* card = nullptr; uint8_t* db = nullptr; uint8_t* user = nullptr; uint8_t ready = 0, asked = 0, own = 0;
            if (!Mem::Read(0x91CB20, card) || !card) return NotNow;
            if (Mem::Read((uintptr_t)card + 0x1F, asked) && asked) return GameSaves;   // the game's own autosave is on its way
            if (!Mem::Read(0x91CF90, db) || !db || !Mem::Read((uintptr_t)db + 3, ready) || !ready) return NotNow;   // StartAutoSave's own check
            if (Mem::Read((uintptr_t)db + 0x10, user) && user && Mem::Read((uintptr_t)user + 0x38, own) && own) return GameSaves;   // the profile's autosave is on
            ((void(__thiscall*)(void*, bool))0x562AB0)(card, true);
            return Saved;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return NotNow; }
    }
}

void Game::AutoSaveTick() {
    static uint32_t prevEvent = 0; static int prevPursuit = -1; static bool prevRival = false;
    if (GameFlowState() != 6) return;                                  // menus / loading: readings kept, the save waits
    static uint32_t nextLook = 0;
    if (!Tick::Every(GetTickCount(), nextLook, 250)) return;
    uint32_t ev = 0; int pursuit = -1; bool rival = false;
    AutoSave::Read(&ev, &pursuit, &rival);
    if (pursuit == -2) return;                                          // not readable this frame
    if (AutoSaveUtil::EventEnded(prevEvent, ev)) {
        if (prevRival) LOG("AutoSave: a Blacklist rival race ended - the game's own flow saves after the markers");
        else AutoSave::Note("an event");
    }
    if (AutoSaveUtil::PursuitEnded(prevPursuit, pursuit)) AutoSave::Note("a pursuit");
    prevEvent = ev; prevPursuit = pursuit; prevRival = rival;
    DWORD now = GetTickCount();
    bool due = AutoSave::g_gate.due;                                   // the screens are only asked about when a save waits
    bool nis = due && NisActive(), prologue = due && Game::PrologueNow().inPrologue, busy = due && AutoSave::BusyScreen();
    bool calm = due && ev == 0 && pursuit < 0 && !nis && !prologue && !busy;
    static DWORD lastWhy = 0;
    if (AutoSave::g_gate.due && !calm && GetTickCount() - lastWhy > 15000) {   // a save waits: say what for
        lastWhy = GetTickCount();
        LOG("AutoSave: waiting (event %08X, pursuit %d, cutscene %d, prologue %d, screen %d)", ev, pursuit, (int)nis, (int)prologue, (int)busy);
    }
    if (!AutoSave::g_gate.Due(g_cfg.autoSave, calm, now)) return;
    static bool toldBusy = false;
    AutoSave::Result r = AutoSave::Save();
    bool ok = r != AutoSave::NotNow;
    const char* why = AutoSave::g_gate.reason;
    AutoSave::g_gate.Done(ok, now);
    if (ok || !toldBusy) LOG("AutoSave: %s (after %s)", r == AutoSave::Saved ? "saving the career" : r == AutoSave::GameSaves ? "the game saves by itself (its autosave option is on) - not saving twice"
                                                         : "not now - the game's memory card is busy or not ready, trying again", why);
    toldBusy = !ok;
}

std::string Game::DebugAutoSaveOption(int on) {
    uint8_t* db = nullptr; uint8_t* user = nullptr; uint8_t v = 0;
    if (!Mem::Read(0x91CF90, db) || !db || !Mem::Read((uintptr_t)db + 0x10, user) || !user) return "no profile";
    if (on >= 0) { uint8_t w = on ? 1 : 0; Mem::SafeWrite(user + 0x38, &w, 1); }
    Mem::Read((uintptr_t)user + 0x38, v);
    char buf[64]; sprintf_s(buf, "the game's autosave option is %s", v ? "on" : "off");
    return buf;
}
