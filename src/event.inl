#include "quickraceutil.h"
#include "modeutil.h"
#include "rollutil.h"
#include "qrcarutil.h"
static void QrTakeCars(uint32_t hash);   // (quick race cars, below)
static void QrRestoreSafe();
static bool LocalChased();   // (our own pursuit is running; pursuit.inl)
// Included from game.cpp (uses its vehicle helpers).
// ---------------------------------------------------------------------------
// Shared event start
//  When a player engages a career event (race parameters appear while roaming), their game sends the
//  event ID. The other game (if it's in free roam) looks the event up, teleports its car onto the
//  event's start marker and accepts the "engage event" dialog through Macro (input.cpp), so both
//  load the same event through the game's own flow (career bookkeeping stays intact).
// Verified/known addresses (v1.3):
//  GRaceStatus::fObj          *(0x91E000)   +0x1960 mPlayMode (0 roaming, 1 racing)
//                                            +0x1964 mRaceContext (0 quick race, 1 online, 2 career)
//                                            +0x1968 mRaceParms (GRaceParameters*)
//  GRaceDatabase::mObj        *(0x91E004)
//  GRaceDatabase::GetRaceFromHash   0x5FB710  thiscall(db, uint32 hash) -> GRaceParameters*
//  GRaceParameters::GetEventID      0x5FBA70  thiscall(parms) -> const char*
//  GRaceParameters::GetStartPosition 0x5FAD10 thiscall(parms, Vector3* out)
// ---------------------------------------------------------------------------
static Prologue::Peer PeerPrologue(int k = -1);   // a player's prologue state (k: the Net slot; the partner by default; below)
// the other player's Blacklist rival (CarState pad[2]; 0 = unknown / no state)
// a player's Blacklist rival (k: the Net slot; the partner when not another connected player)
static int PeerCareerBin(int k = -1) {
    bool extra = k >= 0 && k != Net::PrimarySlot() && k != Net::SelfSlot() && Net::ExtraConnected(k);
    const Net::Snapshot& p = extra ? Net::ExtraLatest(k) : Net::Latest();
    return p.valid ? p.s.pad[2] : 0;
}
namespace {
    void*    g_lastParms = nullptr;          // race parameters we last saw on this machine
    uint32_t g_handledHash = 0; DWORD g_handledAt = 0;   // invitation we already acted on (repeats are ignored)
    uint32_t g_curEventHash = 0;             // event we are in (0 = none), sent with our state
    char     g_curEventId[40] = ""; int g_curEventCtx = 0; bool g_curEventOver = false;   // ...its context, and our run of it is over (finished / results up)
    // the event we left last after our run of it was over (finished, results up): a partner's restart of it pulls us back,
    // with its own context. A deliberate quit (pause menu, a lost pursuit) isn't recorded.
    CoopRace::LeftEvent g_left; char g_leftEventId[40] = "";
    int      g_eventFromOverride = -1;   // the player whose event we join now, when it isn't the last invitation's sender
    int EventFrom() { return g_eventFromOverride >= 0 ? g_eventFromOverride : Net::LastEventFrom(); }
    char     g_eventStatus[96] = "";

    void* RaceStatus() { void* p = nullptr; Mem::Read(0x91E000, p); return p; }
    void* CurrentParms(int* playMode = nullptr, int* context = nullptr) {
        void* rs = RaceStatus();
        if (!rs) return nullptr;
        void* parms = nullptr;
        Mem::Read((uintptr_t)rs + 0x1968, parms);
        if (playMode) Mem::Read((uintptr_t)rs + 0x1960, *playMode);
        if (context) Mem::Read((uintptr_t)rs + 0x1964, *context);
        return parms;
    }
    const char* EventIdOf(void* parms) {
        if (!parms) return nullptr;
        const char* id = ((const char*(__thiscall*)(void*))0x5FBA70)(parms);
        return (id && Mem::IsReadable(id, 1)) ? id : nullptr;
    }
    uint32_t HashName(const char* s) { return ((uint32_t(__cdecl*)(const char*))0x4519D0)(s); }

    // Challenge Series events run with race context 0 like quick races, but only they have a preset
    // player car (GRaceParameters::GetPlayerCarType 0x5FC5C0 returns a non-empty name).
    bool IsChallengeEvent(void* parms) {
        if (!parms) return false;
        // a Blacklist rival's career event with a preset car (the final pursuit 1.8.1 in the returned BMW)
        // is not a Challenge Series event: it's joined from free roam like any rival event
        if (((bool(__thiscall*)(void*))0x5FBD90)(parms)) return false;
        const char* car = ((const char*(__thiscall*)(void*))0x5FC5C0)(parms);
        return car && Mem::IsReadable(car, 2) && (unsigned char)car[0] >= 0x20 && (unsigned char)car[0] < 0x7F;   // a printable name
    }
    uint32_t EventHashOf(void* parms) {           // GRaceParameters::GetEventHash (0x5FAB40)
        return parms ? ((uint32_t(__thiscall*)(void*))0x5FAB40)(parms) : 0;
    }

    // Start an event the way the game does (found by RE of the Safe House race sheet / Blacklist):
    //  free roam (flow 6, roaming): 0x5FDCB0 thiscall(GManager = *(0x91E00C), eventHash)
    //  front end (flow 3):          db = *(0x91E004); c = db->0x603440(parms); db->0x600AB0(c, 2 /*career*/);
    //                               db->0x5E39E0(c); 0x57ECA0()  (GameFlowManager::LoadTrack)
    DWORD g_closeMenusUntil = 0;   // our event menus are closed until then (joining the other player's event)

    // Quit to the main menu like the pause menu's "Quit" does: EQuitToFE(1, "MainMenu.fng") from the
    // event pool (0x627400 alloc, ctor 0x62FE40 thiscall(reason, screen) queues it; found by RE of the
    // callers at 0x5502FF / 0x5A4983). A Challenge Series event or quick race of the other player is
    // only joined from the menus.
    bool QuitToFrontEnd() {
        void* ev = ((void*(__cdecl*)(uint32_t))0x627400)(0x10);
        if (!ev) return false;
        ((void*(__thiscall*)(void*, int, const char*))0x62FE40)(ev, 1, (const char*)0x89AE54);
        return true;
    }
    // one notice per invitation and kind (the invitation is repeated)
    void NoticeOnce(uint32_t hash, int kind, const char* text, bool warn) {
        static uint32_t lastHash = 0; static int lastKind = -1;
        if (hash == lastHash && kind == lastKind) return;
        lastHash = hash; lastKind = kind;
        Game::QueueNotice(text, warn);
    }

    // Joining the other player's rival race: their roster (rival, helper) comes with the invitation and is
    // repeated with it. Wait up to CoopRace::kRosterWaitMs for it, so both games build the same helper
    // (with none, each game built its own). False = wait (keep the invitation and retry).
    bool RosterReadyFor(uint32_t hash, void* parms, const char* eventId) {
        static uint32_t waitHash = 0; static DWORD waitSince = 0, lastCall = 0, lastLog = 0;
        DWORD now = GetTickCount();
        if (waitHash != hash || now - lastCall > 10000) { waitHash = hash; waitSince = now; lastLog = 0; }
        lastCall = now;
        bool boss = false;
        __try { boss = parms && ((bool(__thiscall*)(void*))0x5FBD90)(parms); } __except (EXCEPTION_EXECUTE_HANDLER) { boss = false; }
        bool fresh = PeerRosterFresh();
        if (CoopRace::WaitForRoster(boss, g_cfg.bossHelper, fresh, now - waitSince)) {
            if (!lastLog) { lastLog = now; LOG("Event: %s is a rival race - waiting for the other player's racer list first", eventId); }
            return false;
        }
        if (boss && g_cfg.bossHelper && lastLog)
            LOG("Event: %s - %s after %lu ms", eventId, fresh ? "the other player's racer list is here" : "no racer list from the other player, our own helper", (unsigned long)(now - waitSince));
        lastLog = 0;
        return true;
    }

    // Returns true while the invitation should be kept and retried (EventTickImpl, g_pending): a step
    // was taken (menu closed, results left, quit to the main menu) or we're loading. False when it's
    // done (started), or refused.
    bool OnEventPacket(uint32_t eventHash, const char* eventId, bool fromPeer = true, int sentContext = -1) {
        // the sender repeats an invitation for a few seconds (UDP may lose it): act on it once
        if (fromPeer && g_handledHash == eventHash && GetTickCount() - g_handledAt < 30000) return false;
        int flow = Game::GameFlowState();
        // Connecting while the partner is in an event, or their invitation arriving while our game still
        // boots (title, "Press START", profile load): nothing here may load a race or press anything in
        // those screens. The invitation is dropped (not kept); we join their next event.
        void* bootFlow = nullptr; uint8_t* fedb = nullptr;
        bool bootUp = !Mem::Read(0x91CF48, bootFlow) || bootFlow != nullptr;          // BootFlowManager::mInstance
        bool profile = Mem::Read(0x91CF90, fedb) && fedb && Mem::IsReadable(fedb + 3, 1) && fedb[3];   // FEDatabase: profile loaded
        if (fromPeer && !ExitUtil::RemoteEventCanAct(flow, bootUp, profile)) {
            static DWORD lastLog = 0;
            if (GetTickCount() - lastLog > 10000) { lastLog = GetTickCount(); LOG("Event: %s from the other player ignored in game flow %d - no front-end input; waiting for the next event", eventId, flow); }
            if (flow == 3) strcpy_s(g_eventStatus, "partner in an event - waiting");
            return false;
        }
        int mode = 0;
        void* cur = CurrentParms(&mode);
        const char* resultsScreen = FEScreens::IsPushed("PostRace_Results.fng") ? "PostRace_Results.fng"
                                  : FEScreens::IsPushed("InGamePhotoMaster.fng") ? "InGamePhotoMaster.fng"   // winner's photo
                                  // "race the rival" between rival races: continue like they did - only when both
                                  // careers are at the same rival (else ours would start a different rival's race)
                                  : (FEScreens::IsPushed("InGameRivalChallenge.fng") &&
                                     PeerCareerBin(EventFrom()) && PeerCareerBin(EventFrom()) == Game::CareerBin()) ? "InGameRivalChallenge.fng"
                                  : nullptr;
        if (cur && mode == 1 && fromPeer && EventHashOf(cur) != eventHash && resultsScreen) {
            void* db0 = nullptr; Mem::Read(0x91E004, db0);
            void* next = db0 ? ((void*(__thiscall*)(void*, uint32_t))0x5FB710)(db0, eventHash) : nullptr;
            // a Challenge Series event / quick race is joined too now: Continue to free roam, then to the menus
            if (!next || !Prologue::BossEventJoinable(((bool(__thiscall*)(void*))0x5FBD90)(next), eventId, Game::CareerBin(), PeerCareerBin(EventFrom()))) {
                static DWORD lastRefuseLog = 0;            // one we'd refuse in free roam anyway: stay on the results
                if (GetTickCount() - lastRefuseLog > 10000) { lastRefuseLog = GetTickCount(); LOG("Event: %s invited while we're on the results screen - not joined (a rival event of another Blacklist rival: ours #%d, theirs #%d)", eventId, (int)Game::CareerBin(), PeerCareerBin(EventFrom())); }
                return false;
            }
            // "race the rival": the game starts their next race by itself once we leave - their roster first
            if (!strcmp(resultsScreen, "InGameRivalChallenge.fng") && !RosterReadyFor(eventHash, next, eventId)) return true;
            static DWORD lastExit = 0;
            void* fe = nullptr;
            if (GetTickCount() - lastExit > 2500 && Mem::Read(0x91CADC, fe) && fe) {
                lastExit = GetTickCount();
                ((void(__thiscall*)(void*, uint32_t, const char*, uint32_t))0x516C50)(fe, 0x406415E3, resultsScreen, 0xFF);
                LOG("Event: %s invited while we're on the results screen - leaving it to join", eventId);
                // From "race the rival" the game starts the next rival race by itself (no start of ours below):
                // count it as joining theirs, so it isn't sent back and builds their opponents (rival, helper)
                if (!strcmp(resultsScreen, "InGameRivalChallenge.fng")) {
                    g_joiningEvent = eventHash; g_joinStartedAt = GetTickCount();
                    g_startingEventHash = eventHash;
                    g_usePeerRoster = g_peerRosterN > 0 && GetTickCount() - g_peerRosterAt < 5000;
                    g_peerRosterNext = 0;
                    LOG("Event: joining %s through the rival's next race - using %s", eventId, g_usePeerRoster ? "the peer's opponents" : "our own opponents (no roster received)");
                }
            }
            return true;                          // kept: the next try finds us in free roam
        }
        if (cur && fromPeer && EventHashOf(cur) == eventHash) return false;   // already in it
        if (cur && (mode == 1 || fromPeer)) {     // racing, or already loading into an event
            static DWORD lastLog = 0;
            if (GetTickCount() - lastLog > 5000) { lastLog = GetTickCount(); LOG("Event: %s requested but we're already in an event - %s", eventId, mode == 1 ? "not joined (we stay in ours)" : "waiting"); }
            if (mode == 1 && fromPeer) {          // driving another event: never yanked out of it (JoinUtil::Step::Busy)
                char t[128]; sprintf_s(t, "Your partner started %s - you're in another event, so you stay in yours", eventId);
                NoticeOnce(eventHash, 1, t, true);
                return false;
            }
            return fromPeer;                      // loading: retry
        }
        void* db = nullptr;
        Mem::Read(0x91E004, db);
        void* parms = db ? ((void*(__thiscall*)(void*, uint32_t))0x5FB710)(db, eventHash) : nullptr;
        if (!parms) { LOG("Event: unknown event %s (%08X)", eventId, eventHash); return false; }
        if (fromPeer && !Prologue::BossEventJoinable(((bool(__thiscall*)(void*))0x5FBD90)(parms), eventId, Game::CareerBin(), PeerCareerBin(EventFrom()))) {
            // a Blacklist rival's race or story event (Razor's races, the final pursuit) of a rival our career
            // isn't at: winning it here would count for the wrong rival
            static DWORD lastLog = 0;
            if (GetTickCount() - lastLog > 10000) { lastLog = GetTickCount(); LOG("Event: %s is a rival event of another Blacklist rival than ours (#%d) - not joined", eventId, (int)Game::CareerBin()); }
            return false;
        }
        // a rival race never pulls us out of a police chase (the sender's rival gate blocks it; this covers a
        // chase that began while their invitation was on its way)
        if (fromPeer && LocalChased() && ((bool(__thiscall*)(void*))0x5FBD90)(parms)) {
            NoticeOnce(eventHash, 4, "Your partner started the rival race - you're in a police chase, so you stay", true);
            LOG("Event: %s not joined - we're in a police chase", eventId);
            return false;
        }
        // a Challenge Series event (needs its preset car, which only a start from the menu builds) or a
        // quick race (context 0): from free roam we quit to the main menu first, then start it there
        bool frontEndOnly = sentContext == 0 || IsChallengeEvent(parms);
        if (const char* resultUp = FeClose::FreeRoamScreenToContinue(fromPeer, flow, cur != nullptr,
                FEScreens::IsPushed("PostRace_MilestoneRewards.fng"), FEScreens::IsPushed("PostRace_Pursuit.fng"),
                FEScreens::IsPushed("InGamePhotoMaster.fng"))) {
            static DWORD lastPress = 0;
            void* fe = nullptr;
            if (GetTickCount() - lastPress > 2500 && Mem::Read(0x91CADC, fe) && fe) {
                lastPress = GetTickCount();
                ((void(__thiscall*)(void*, uint32_t, const char*, uint32_t))0x516C50)(fe, 0x406415E3, resultUp, 0xFF);   // PAD_ACCEPT = Continue
                LOG("Event: %s invited while %s is up in free roam - Continue first", eventId, resultUp);
            }
            return true;                              // kept and retried once the screen is closed
        }
        if (fromPeer && flow == 6) {
            // a menu over the world (map, pause, SMS, Blacklist, ...): closed first, the event starts
            // with the next copy of the invitation. Started under the map, the map closed in the middle
            // of the race load and read our car while there was none (crash 0x54865F, the world map's destructor)
            if (Game::CloseInGameOverlays()) {
                LOG("Event: %s invited while a menu is open - closing it first", eventId);
                return true;                          // kept and retried
            }
            if (frontEndOnly) {
                static DWORD lastQuit = 0;
                if (GetTickCount() - lastQuit > 10000) {
                    lastQuit = GetTickCount();
                    if (QuitToFrontEnd()) {
                        LOG("Event: %s is a %s - quitting to the main menu to join it", eventId, IsChallengeEvent(parms) ? "Challenge Series event" : "quick race");
                        char t[128]; sprintf_s(t, "Your partner started %s - going to the main menu to join", eventId);
                        NoticeOnce(eventHash, 2, t, false);
                    } else LOG("Event: %s - could not quit to the main menu", eventId);
                }
                return true;                          // the main menu starts it (EventTickImpl retries)
            }
        }
        if (fromPeer && !RosterReadyFor(eventHash, parms, eventId)) return true;   // kept: retried with the next copy
        g_joiningEvent = fromPeer ? eventHash : 0;   // a local test start is sent on to the peer
        if (fromPeer) g_closeMenusUntil = GetTickCount() + 15000;   // close our event menus that may still be open
        g_startingEventHash = eventHash;             // lets the car factory know which event is loading
        // build the same AI opponents as the peer (roster packets arrive just before the event)
        g_usePeerRoster = fromPeer && g_peerRosterN > 0 && GetTickCount() - g_peerRosterAt < 5000;
        g_peerRosterNext = 0;
        if (fromPeer) LOG("Event: using %s", g_usePeerRoster ? "the peer's opponents" : "our own opponents (no roster received)");
        // free the vehicle budget so every racer can be built: the traffic mirrors go. Our free-roam copy
        // of the peer's car stays until the race has built their racer: while a car of that model
        // exists the model stays loaded, so the racer can be built as their car. (Removed first, a
        // partner who started far from us often had no model left here: their racer came out wrong or
        // not at all.) The game may still take that car if it needs the room (see Cache_OnQuery).
        {
            const CarInfo* pc = Net::PeerCar();
            if (g_ghost && g_ghostKind == GK_SPAWNED && pc && g_spawnedKey == pc->carKey && !IsChallengeEvent(parms)) {
                g_ghostYieldUntil = GetTickCount() + 15000;
                LOG("Event: keeping our copy of the other player's car until their racer is built");
            } else Game::ReleaseGhost();
        }
        g_racerReplacedThisLoad = false;   // a new race (also when started from free roam: no world load)
        g_replacedRacer = nullptr;
        g_noSpawnUntil = GetTickCount() + 8000;
        for (auto& m : g_mirrors) if (m.used) RemoveMirror(m);
        g_joinStartedAt = GetTickCount();
        if (flow == 6) {
            void* gm = nullptr;
            Mem::Read(0x91E00C, gm);
            if (!gm) { LOG("Event: no GManager"); return false; }
            ((void(__thiscall*)(void*, uint32_t))0x5FDCB0)(gm, eventHash);
            sprintf_s(g_eventStatus, "starting %s (free roam)", eventId);
            LOG("Event: starting %s from free roam (GManager 0x5FDCB0)", eventId);
            if (fromPeer) { g_handledHash = eventHash; g_handledAt = GetTickCount(); }   // only once it really started
        } else if (flow == 3) {
            void* c = ((void*(__thiscall*)(void*, void*))0x603440)(db, parms);
            if (!c) { LOG("Event: could not create the race for %s", eventId); return false; }
            // challenge events and quick races use context 0 (the world load then builds the preset car), career 2
            uint8_t qr[QuickRace::kSize];
            if (fromPeer && sentContext == 0 && !IsChallengeEvent(parms) && Net::ReceivedQuickRace(eventHash, qr)) {
                char d[128]; QuickRace::Describe(qr, d, sizeof(d));
                void* fdb = nullptr;
                if (QuickRace::Valid(qr) && Mem::Read(0x91CF90, fdb) && fdb) {
                    ((void(__thiscall*)(void*, void*, const uint8_t*))0x56DD20)(fdb, c, qr);   // cFrontendDatabase::FillCustomRace
                    LOG("Event: quick race settings from the other player: %s", d);
                    QrTakeCars(eventHash);
                } else LOG("Event: the other player's quick race settings not used (%s)", d);
            }
            ((void(__thiscall*)(void*, void*, int))0x600AB0)(db, c, fromPeer ? JoinUtil::LoadContext(sentContext, IsChallengeEvent(parms)) : (IsChallengeEvent(parms) ? 0 : 2));
            ((void(__thiscall*)(void*, void*))0x5E39E0)(db, c);
            ((void(__cdecl*)())0x57ECA0)();
            sprintf_s(g_eventStatus, "starting %s (menu)", eventId);
            LOG("Event: starting %s from the front end (LoadTrack)", eventId);
            if (fromPeer) { g_handledHash = eventHash; g_handledAt = GetTickCount(); }
        } else {
            static DWORD lastLoadLog = 0;
            if (!fromPeer || GetTickCount() - lastLoadLog > 5000) { lastLoadLog = GetTickCount(); LOG("Event: %s requested while loading (flow %d) - %s", eventId, flow, fromPeer ? "retrying" : "ignored"); }
            g_joiningEvent = 0;
            return fromPeer;
        }
        return false;
    }
}

namespace {
    int SharedSkinSlots(uint32_t hash);   // bosshelper.inl
    RosterEntry g_inviteRoster[kMaxRoster]; int g_inviteN = 0;
    uint32_t g_inviteHash = 0; char g_inviteId[40] = ""; DWORD g_inviteUntil = 0, g_inviteNext = 0;
    int      g_inviteCtx = -1;
    uint32_t g_inviteBusy = 0, g_inviteBusyHash = 0;   // players busy in another event when we invited them (bit = slot)
    // the other player's invitation we're still working towards (results -> free roam -> main menu -> load)
    JoinUtil::Pending g_pending; char g_pendingId[41] = ""; int g_pendingFrom = 0;   // (the Net slot that started it)
    uint32_t g_ownStartHash = 0; DWORD g_ownStartAt = 0;   // the event we started last (a client: the host passes it back)
    void SendInvite() {
        for (int i = 0; i < g_inviteN; ++i) {
            RosterPacket rp{};
            rp.index = (uint8_t)i; rp.count = (uint8_t)g_inviteN;
            rp.carKey = g_inviteRoster[i].key;
            rp.hasCustom = g_inviteRoster[i].hasCustom ? 1 : 0;
            rp.role = CoopRace::EncodeRosterRole(g_inviteRoster[i].role);   // 0 (= unknown) to 1.7.9 and older
            memcpy(rp.custom, g_inviteRoster[i].custom, sizeof(rp.custom));
            Net::SendRoster(rp);
        }
        Net::SendEvent(g_inviteHash, g_inviteId, g_inviteCtx);
    }
    DWORD g_restartResendAt[2] = { 0, 0 }; uint32_t g_restartResendHash = 0;
    uint32_t g_restartSeq = 0; DWORD g_ownRestartAt = 0;
    CoopRace::RestartSeen g_peerRestart;   // the other players' restarts (per slot)
    bool g_restartIgnoredNotice = false;   // the partner restarted while our race was already over
    int  g_restartNoticeFrom = -1;         // ... the slot of the one who did (-1: the partner)
}

// Close the top in-game FE overlay with PAD_BACK (FEngHash 0x911AB364), as if Back was pressed,
// so we return to the driving HUD (and unpause). One screen per call, at most every 400 ms,
// so a stacked menu (Options over Pause, SMS over the world) peels cleanly. Movies, the HUD,
// loading screens and post-race results are left alone (see feutil.h).
bool Game::CloseInGameOverlays() {
    if (Game::GameFlowState() != 6) return false;   // a stale close timer must never Back out of the front end
    __try {
        const char* open = FEScreens::NextCloseableOverlay();
        if (!open) return false;
        static DWORD lastBack = 0;
        DWORD now = GetTickCount();
        if (now - lastBack < 400) return true;
        void* fe = nullptr;
        if (!Mem::Read(0x91CADC, fe) || !fe) return false;
        lastBack = now;
        ((void(__thiscall*)(void*, uint32_t, const char*, uint32_t))0x516C50)(fe, 0x911AB364, open, 0xFF);
        LOG("FE: closing %s (PAD_BACK) so the world is clear", open);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Joined the other player's event while one of our menus was still open: keep closing until the HUD.
static void CloseEventMenusSafe() { Game::CloseInGameOverlays(); }

static void EventTickImpl(bool connected) {
    if (!connected) g_closeMenusUntil = 0;   // a menu-closing timer never outlives the session it was for
    int mode = 0, ctx = 0;
    void* parms = CurrentParms(&mode, &ctx);
    static uint32_t nextResults = 0;
    if (parms && parms == g_lastParms && Tick::Every(GetTickCount(), nextResults, 100)) {   // our run is over: its results are up (a restart starts a new run)
        void* ri = RacerInfoOfLocal(); uint8_t fin = 0;
        bool read = ri && Mem::Read((uintptr_t)ri + 0x21, fin);
        bool results = FEScreens::IsPushed("PostRace_Results.fng") || FEScreens::IsPushed("PostRace_Pursuit.fng") || FEScreens::IsPushed("InGamePhotoMaster.fng");
        // only a results / photo screen ends the run: quitting from the pause menu marks our racer finished
        // for a moment before the event goes, and that quit must not count as a finished run
        if (results) g_curEventOver = true;
        else if (read && !fin) g_curEventOver = false;
    }
    if (parms != g_lastParms) {
        g_lastParms = parms;
        const char* id = EventIdOf(parms);
        if (!parms && g_curEventHash) { g_left.Leave(g_curEventHash, g_curEventCtx, g_curEventOver, GetTickCount()); strcpy_s(g_leftEventId, g_curEventId); }
        g_curEventHash = (parms && id) ? EventHashOf(parms) : 0;
        g_curEventOver = false;
        if (parms && id) { strncpy_s(g_curEventId, id, _TRUNCATE); g_curEventCtx = ctx; }
        if (!parms) g_handledHash = 0;                         // event over: the same one may be started again
        if (!parms) g_startingEventHash = 0;
        if (!parms) Net::SetOwnQuickRace(0, nullptr);          // our quick race is over: its settings go no further
        if (g_inviteHash && g_inviteHash != g_curEventHash) g_inviteHash = 0;   // we left it: stop inviting
        if (parms && id) {
            uint32_t h = EventHashOf(parms);
            LOG("Event: race parameters now %s (%08X), mode %d, context %d", id, h, mode, ctx);
            // we started it because the peer did: don't echo - but the host passes an event a client started
            // on to every player (the clients only hear the host; the one who started it is in it already)
            bool joined = h == g_joiningEvent, relay = joined && g_cfg.isHost && Net::PlayerCount() >= 3;
            if (joined) g_joiningEvent = 0;
            if (joined && !relay) {
                sprintf_s(g_eventStatus, "joined %s", id);
            } else if (Prologue::IsPrologueEvent(id)) {
                // the prologue: the other game loads the same event by itself (its own chain), the start waits for it
                LOG("Event: prologue event - not sent (each game runs its own prologue, the start waits for the other player)");
            } else if (connected && JoinUtil::InviteContext(ctx)) {   // career, Challenge Series, quick race
                // our AI opponents first, so the peer builds the same ones. Kept and repeated for a
                // few seconds (SendInvite) until the peer is in the race too.
                g_inviteN = g_localRosterN;
                for (int i = 0; i < g_inviteN; ++i) g_inviteRoster[i] = g_localRoster[i];
                g_inviteHash = h; strncpy_s(g_inviteId, id, _TRUNCATE); g_inviteCtx = ctx;
                g_inviteBusy = 0; g_inviteBusyHash = h;
                g_ownStartHash = h; g_ownStartAt = GetTickCount();
                g_inviteUntil = GetTickCount() + 12000; g_inviteNext = GetTickCount() + 1500;   // long enough for a partner to leave a results screen
                SharedSkinSlots(h);   // decided now (if its racers didn't yet), so it comes with the invitation
                SendInvite();
                LOG("Event: sent %d opponent(s) to peer", g_inviteN);
                sprintf_s(g_eventStatus, "started %s - inviting peer", id);
                LOG("Event: sent %s to peer", id);
            }
        }
        g_localRosterN = 0;        // the next event collects its own opponents
        g_usePeerRoster = false;
    }
    // repeat the invitation until the peer is in the race (or 6 s passed)
    if (g_inviteHash) {
        DWORD now = GetTickCount();
        bool late = (int)(now - (g_inviteUntil - 12000)) > 4000;   // still so after 4 s (a results screen is left by then)
        // a partner still on the results of the previous race reports inRace too: only being in OUR event counts.
        // The host invites every player; one driving another event stays in it (their side says so too).
        bool allIn = true;
        for (int k = 0; k < MAX_PLAYERS; ++k) {
            bool primary = k == Net::PrimarySlot();
            if (k == Net::SelfSlot() && !primary) continue;
            if (!primary && (!g_cfg.isHost || !Net::ExtraConnected(k))) { g_inviteBusy &= ~(1u << k); continue; }   // (a new player in this slot is invited)
            const Net::Snapshot& s = primary ? Net::Latest() : Net::ExtraLatest(k);
            if (s.valid && s.s.inRace && s.s.eventHash == g_inviteHash) continue;
            if (g_inviteBusy & (1u << k)) continue;
            if (connected && s.valid && late && JoinUtil::PeerBusyElsewhere(g_inviteHash, s.s.eventHash, s.s.inRace != 0, s.s.finished != 0)) {
                g_inviteBusy |= 1u << k;
                char t[128];
                if (Net::PlayerCount() >= 3) {
                    const char* n = Net::SlotName(k);
                    LOG("Event: %s is in another event (%08X) - not inviting them into %s", *n ? n : "a player", s.s.eventHash, g_inviteId);
                    sprintf_s(t, "%s is in another event - %s without them", *n ? n : "A player", g_inviteId);
                    NoticeOnce(g_inviteHash, 100 + k, t, true);
                } else {
                    LOG("Event: the other player is in another event (%08X) - not inviting them into %s", s.s.eventHash, g_inviteId);
                    sprintf_s(t, "Your partner is in another event - %s without them", g_inviteId);
                    NoticeOnce(g_inviteHash, 3, t, true);
                }
                sprintf_s(g_eventStatus, "started %s - partner busy", g_inviteId);
                continue;
            }
            allIn = false;
        }
        if (!connected || (int)(now - g_inviteUntil) > 0 || allIn) g_inviteHash = 0;
        else if ((int)(now - g_inviteNext) >= 0) { g_inviteNext = now + 1500; SendInvite(); }
    }
    {   // while joining their event, an event menu of ours may still be open: close it (twice a second)
        static DWORD next = 0;
        if (g_closeMenusUntil && (int)(g_closeMenusUntil - GetTickCount()) > 0 && Tick::Due(GetTickCount(), next)) { next = GetTickCount() + 500; CloseEventMenusSafe(); }
    }
    // the other player's invitation we're working towards: retry each second until we're in it
    if (g_pending.hash) {
        DWORD now = GetTickCount();
        const Net::Snapshot& pr = g_pendingFrom == Net::PrimarySlot() ? Net::Latest() : Net::ExtraLatest(g_pendingFrom);
        int flow = Game::GameFlowState();
        static int lastFlow = -1; static DWORD flowSince = 0; static DWORD nextTry = 0;
        if (flow != lastFlow) { lastFlow = flow; flowSince = now; }
        if (!connected || !g_coopLinked ||
            !JoinUtil::KeepPending(g_pending, now, pr.valid ? pr.s.eventHash : 0, pr.valid && pr.s.gameFlowState == 6, g_curEventHash == g_pending.hash)) {
            if (g_curEventHash != g_pending.hash) LOG("Event: stopped working towards %s (partner left it, or it took too long)", g_pendingId);
            g_pending = JoinUtil::Pending{};
        } else if (now - flowSince > 2000 && Tick::Due(now, nextTry)) {   // a new screen settles first (the main menu)
            nextTry = now + 1000;
            bool keep = false;
            __try { keep = OnEventPacket(g_pending.hash, g_pendingId, true, g_pending.context); } __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Event: exception joining"); }
            if (!keep && g_handledHash != g_pending.hash) g_pending = JoinUtil::Pending{};   // refused / busy
            else if (g_handledHash == g_pending.hash) g_pending = JoinUtil::Pending{};       // started
        }
    }
    if (g_joiningEvent && GetTickCount() - g_joinStartedAt > 20000) {
        LOG("Event: joining timed out");
        strcpy_s(g_eventStatus, "join timed out");
        g_joiningEvent = 0;
    }
}

// ---- quick race cars (qrcarutil.h) ----
// The front end's car list: db = *0x91CF90, profile = *(db +0x10), its stable (FEPlayerCarDB) at profile
// +0x414: FECarRecord (0x14 bytes: +0 handle, +8 vehicle key = model key, +0x10 customization, 0xFF = stock)
// by index (GetCarByIndex 0x56ECF0, 200 of them) or handle (GetCarRecordByHandle 0x56ECC0), their parts
// (GetCustomizationRecordByHandle 0x56F100). Quick race settings db +0x1C, 11 of 0x18 bytes, SelectedCar[0]
// at +0x10 of each (the car the race is built with, QuickGame::CreateCars 0x6F47A0); db +0x18 the race type.
namespace QrCar {
    constexpr int kRaceTypes = 11;
    uintptr_t Db() { uintptr_t d = 0; return (Mem::Read(0x91CF90, d) && d) ? d : 0; }
    uintptr_t Stable() {
        uintptr_t d = Db(), prof = 0;
        return (d && Mem::Read(d + 0x10, prof) && prof) ? prof + 0x414 : 0;
    }
    uintptr_t SelectedCarAt(int type) { uintptr_t d = Db(); return (d && type >= 0 && type < kRaceTypes) ? d + 0x2C + type * 0x18 : 0; }
    int RaceType() { uintptr_t d = Db(); int t = -1; return (d && Mem::Read(d + 0x18, t) && t >= 0 && t < kRaceTypes) ? t : -1; }
    uintptr_t RecordByHandle(uintptr_t stable, uint32_t h) {
        return stable ? (uintptr_t)((void*(__thiscall*)(uintptr_t, uint32_t))0x56ECC0)(stable, h) : 0;
    }
    // the car our quick race is built with now: its model and parts
    bool Read(CarInfo& out) {
        uintptr_t st = Stable(), at = SelectedCarAt(RaceType());
        uint32_t h = 0;
        if (!st || !at || !Mem::Read(at, h)) return false;
        uintptr_t rec = RecordByHandle(st, h);
        uint32_t key = 0; uint8_t cust = 0xFF;
        if (!rec || !Mem::Read(rec + 8, key) || !key) return false;
        Mem::Read(rec + 0x10, cust);
        memset(&out, 0, sizeof(out));
        out.carKey = key;
        if (cust != 0xFF) {
            const void* c = ((const void*(__thiscall*)(uintptr_t, uint8_t))0x56F100)(st, cust);
            if (c && Mem::IsReadable(c, CUSTOM_RECORD_SIZE)) { memcpy(out.custom, c, CUSTOM_RECORD_SIZE); out.hasCustom = 1; }
        }
        uint32_t fh = 2166136261u;
        for (int i = 0; i < CUSTOM_RECORD_SIZE; ++i) { fh ^= out.custom[i]; fh *= 16777619u; }
        out.customHash = fh;
        return true;
    }
    // our unlocked stock cars (the Quick Race car screen's stock list: filter 0xF0001, unlock filter 1)
    int StockPool(uint32_t* keys, int cap) {
        uintptr_t st = Stable(); int n = 0;
        if (!st) return 0;
        for (int i = 0; i < 200 && n < cap; ++i) {
            uintptr_t rec = (uintptr_t)((void*(__thiscall*)(uintptr_t, int))0x56ECF0)(st, i);
            uint32_t h = 0, key = 0;
            if (!rec || !Mem::Read(rec, h) || h == 0xFFFFFFFFu || !Mem::Read(rec + 8, key) || !key) continue;
            if (!((bool(__thiscall*)(uintptr_t, uint32_t))0x56F180)(rec, 0xF0001)) continue;
            if (!((bool(__cdecl*)(int, uint32_t, int))0x58A9F0)(1, h, 0)) continue;
            keys[n++] = key;
        }
        return n;
    }
    uint32_t g_lastKey = 0;                 // the car we last told the others (our car screen / our start)
    uint32_t g_saved[kRaceTypes] = {};      // our own picks before a joined race set its car (back afterwards)
    bool     g_savedValid = false;
    // our quick race is built with this model in every race type: its stock list record, else any of ours
    bool Use(uint32_t key) {
        uintptr_t st = Stable();
        if (!st || !key) return false;
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < 200; ++i) {
                uintptr_t rec = (uintptr_t)((void*(__thiscall*)(uintptr_t, int))0x56ECF0)(st, i);
                uint32_t h = 0, k = 0;
                if (!rec || !Mem::Read(rec, h) || h == 0xFFFFFFFFu || !Mem::Read(rec + 8, k) || k != key) continue;
                if (pass == 0 && !((bool(__thiscall*)(uintptr_t, uint32_t))0x56F180)(rec, 0xF0001)) continue;
                if (!g_savedValid) {
                    for (int t = 0; t < kRaceTypes; ++t) if (uintptr_t at = SelectedCarAt(t)) Mem::Read(at, g_saved[t]);
                    g_savedValid = true;
                }
                for (int t = 0; t < kRaceTypes; ++t) if (uintptr_t at = SelectedCarAt(t)) Mem::Write(at, h);
                return true;
            }
        return false;
    }
    // after the joined race: our own picks back
    void Restore() {
        if (!g_savedValid) return;
        g_savedValid = false;
        for (int t = 0; t < kRaceTypes; ++t) if (uintptr_t at = SelectedCarAt(t)) Mem::Write(at, g_saved[t]);
        LOG("Event: quick race cars - our own picks back");
    }
    // we are on the Quick Race car screen (Car_Select.fng in quick race mode): the car there is our pick
    bool OnCarScreen() {
        void* fe = nullptr;
        if (Game::GameFlowState() != 3 || !(Game::FeGameModeBits() & 4) || !Mem::Read(0x91CADC, fe) || !fe) return false;
        return ((bool(__thiscall*)(void*, const char*))0x516B50)(fe, "Car_Select.fng");
    }
    // the slots that race with us, and whether each is on its own car screen now
    template <class F> void ForOthers(F f) {
        int ps = Net::PrimarySlot();
        for (int k = 0; k < MAX_PLAYERS; ++k) {
            if (k == Net::SelfSlot()) continue;
            if (k == ps) { if (Net::Stats().connected && Net::Latest().valid) f(k, Net::Latest()); }
            else if (Net::ExtraConnected(k)) f(k, Net::ExtraLatest(k));
        }
    }
}
static void QrRestoreSafe() { __try { QrCar::Restore(); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
// the picks are set at the race brief or on an invitation, in the menus - well before the race builds the
// cars: they may end only once a race used them (or, never raced, after a minute back in free roam)
static DWORD g_qrPicksAt = 0;      // 0: no picks of ours standing
static bool  g_qrPicksRaced = false;
static void QrPicksSet() { g_qrPicksAt = GetTickCount() | 1; g_qrPicksRaced = false; }
bool Game::QrOnCarScreen() { __try { return QrCar::OnCarScreen(); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Game::ReadQrCarInfo(CarInfo& out) {
    __try { if (!QrCar::Read(out)) return false; QrCar::g_lastKey = out.carKey; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// we start a quick race: every other player's car is decided now, before our race builds their racers
static void QrPickCars(uint32_t hash) {
    CarInfo mine;
    if (QrCar::Read(mine)) { QrCar::g_lastKey = mine.carKey; Net::SetLocalCar(mine); }   // ours: what we picked (sent now)
    uint32_t pool[200]; int n = QrCar::StockPool(pool, 200);
    uint32_t keys[MAX_PLAYERS] = {};
    QrCar::ForOthers([&](int k, const Net::Snapshot& s) {
        bool own = (s.s.pad2[0] & 1) != 0;
        keys[k] = QrCars::PickFor(own, pool, n, (uint32_t)rand() ^ (GetTickCount() * 2654435761u) ^ (uint32_t)k);
        Net::SetCarOverride(k, keys[k]);
        if (keys[k]) LOG("Event: quick race car for player %d: random stock car %08X (of %d)", k, keys[k], n);
        else LOG("Event: quick race car for player %d: their own pick (on their car screen)", k);
    });
    Net::SetOwnQrCars(hash, keys);
    QrPicksSet();
}
// we join one: our car is the one its starter picked for us (none: our own pick), the others' picks stand in
// for their cars until they drive them
static void QrTakeCars(uint32_t hash) {
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        uint32_t key = Net::QrCarFor(hash, k);
        if (k == Net::SelfSlot()) {
            if (!key) {
                // our own pick: the car we last told them (it may be another race type's, or not confirmed yet)
                bool ok = QrCar::g_lastKey && QrCar::Use(QrCar::g_lastKey);
                LOG("Event: quick race car - our own pick %08X%s", QrCar::g_lastKey, ok ? "" : " (as the game has it)");
                continue;
            }
            bool ok = QrCar::Use(key);
            LOG("Event: quick race car %08X picked for us by the starter%s", key, ok ? "" : " - NOT in our car list, our own pick instead");
            CarInfo mine;   // tell them now: their stand-in for our car ends on it (QrCars::OverrideEnds)
            if (!ok && QrCar::Read(mine)) { QrCar::g_lastKey = mine.carKey; Net::SetLocalCar(mine); }
        } else Net::SetCarOverride(k, key);   // (0: none - their own car report counts)
    }
    QrPicksSet();
}

// Quick race starts fill the race from the settings (FillCustomRace 0x56DD20, called from the brief
// 0x7B4779 and from 0x7AB4E8): we keep a copy for that event, sent with our invitation (quickraceutil.h).
static uintptr_t g_qrFillOrig = 0;
static void __fastcall hk_QrFill(void* db, void*, void* race, const uint8_t* settings) {
    ((void(__thiscall*)(void*, void*, const uint8_t*))g_qrFillOrig)(db, race, settings);
    __try {
        uint32_t h = EventHashOf(race);
        if (h && settings && QuickRace::Valid(settings)) {
            Net::SetOwnQuickRace(h, settings);
            if (Net::Stats().connected && g_coopLinked) QrPickCars(h);
            else { uint32_t none[MAX_PLAYERS] = {}; Net::SetOwnQrCars(h, none); }
            char d[128]; QuickRace::Describe(settings, d, sizeof(d));
            LOG("Event: our quick race %08X: %s", h, d);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static void InstallQuickRaceSettings() {
    const uintptr_t at[2] = { 0x7B4779, 0x7AB4E8 };
    for (uintptr_t a : at) {
        uint8_t op = 0; int32_t rel = 0;
        if (!Mem::Read(a, op) || !Mem::Read(a + 1, rel) || op != 0xE8 || a + 5 + rel != 0x56DD20) {
            LOG("Event: quick race settings NOT shared (game code differs at %08X)", (unsigned)a);
            return;
        }
    }
    for (uintptr_t a : at) g_qrFillOrig = Mem::PatchCall(a, (void*)&hk_QrFill);
    LOG("Event: quick race settings shared (laps, opponents, traffic, difficulty, catch-up, cops, direction)");
}

static void JoinPeerEvent(uint32_t hash, const char* id, int ctx, int from);
bool Game::InstallEventSync() {
    InstallQuickRaceSettings();
    Net::OnRoster = [](const RosterPacket& p) {
        if (!g_coopLinked || p.index >= kMaxRoster || p.count > kMaxRoster) return;
        // a new roster only after a pause: repeats of the same invitation must not reset it mid-build
        // (and a roster from another player than the last one: two players starting at once never mix)
        static int rosterFrom = -1;
        int from = Net::LastRosterFrom();
        if ((GetTickCount() - g_peerRosterAt > 3000 || from != rosterFrom) && !g_usePeerRoster) g_peerRosterN = 0;
        rosterFrom = from;
        RosterEntry& r = g_peerRoster[p.index];
        r.key = p.carKey; r.hasCustom = p.hasCustom != 0;
        r.role = CoopRace::DecodeRosterRole(p.role);
        memcpy(r.custom, p.custom, sizeof(r.custom));
        memcpy(r.name, p.name, sizeof(r.name)); r.name[23] = 0;
        if (p.index + 1 > g_peerRosterN) g_peerRosterN = p.index + 1;
        g_peerRosterAt = GetTickCount();
    };
    Net::OnEvent = [](uint32_t hash, const char* id) { JoinPeerEvent(hash, id, Net::LastEventContext(), Net::LastEventFrom()); };
    Net::OnRacerDrop = [](uint32_t hash, uint16_t slots) {   // another game has no car for these AI racers (coopwin.inl)
        if (hash != Game::CurrentEventHash()) return;   // another event's (late copies)
        if (hash != g_dropRemoteEvent) { g_dropRemoteEvent = hash; g_dropRemote = 0; }
        if ((g_dropRemote | slots) != g_dropRemote) LOG("Race: another player has no car for AI racer slots %04X", (unsigned)(slots & ~g_dropRemote));
        g_dropRemote |= slots;
    };
    return true;
}

// The other player's event (an invitation, or their restart of the event we just left): ctx and from are that event's
static void JoinPeerEvent(uint32_t hash, const char* id, int ctx, int from) {
        if (!g_coopLinked) return;     // one of us is in the prologue and the other past it: no shared events
        if (Prologue::IsPrologueEvent(id) || Game::PrologueNow().inPrologue) { LOG("Event: %s from the other player ignored - in the prologue each game runs its own chain", id); return; }
        if (!g_cfg.isHost && Net::PlayerCount() >= 3 && hash == g_ownStartHash && GetTickCount() - g_ownStartAt < 30000) {
            static DWORD lastLog = 0;
            if (GetTickCount() - lastLog > 10000) { lastLog = GetTickCount(); LOG("Event: %s passed back by the host - we started it, not joined again", id); }
            return;
        }
        // the partner's car named in the invitation not here yet: wait for it (the invitation comes again every 1.5 s),
        // at most kCarWaitMs - their racer is built from the car we have when the race loads
        if (g_pending.hash != hash) {   // (one wait per event; a wait older than 30 s is a new invitation)
            constexpr DWORD kCarWaitMs = 4000, kForgetMs = 30000;
            struct Wait { uint32_t hash; DWORD since; bool done; };
            static Wait waits[4] = {}; static int next = 0;
            DWORD now = GetTickCount();
            Wait* w = nullptr;
            for (Wait& x : waits) if (x.hash == hash && now - x.since < kForgetMs) w = &x;
            if (w && w->done) {}                                         // decided for this invitation already
            else if (!Net::EventCarArrived(hash)) {
                if (!w) { w = &waits[next]; next = (next + 1) % 4; *w = Wait{ hash, now, false }; LOG("Event: %s - waiting for the other player's car first", id); }
                if (now - w->since < kCarWaitMs) return;
                LOG("Event: %s - the other player's car didn't come in %u s, joining with the last one seen", id, kCarWaitMs / 1000);
            } else if (w) LOG("Event: %s - their car is here (%u ms)", id, now - w->since);
            if (w) w->done = true;   // joining now: no new wait for this invitation (its next copies)
        }
        bool keep = false;
        g_eventFromOverride = from;
        __try { keep = OnEventPacket(hash, id, true, ctx); } __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Event: exception handling peer event"); }
        g_eventFromOverride = -1;
        if (keep && g_pending.hash != hash) {   // a step on the way (menu, results, main menu): keep working on it
            g_pending.hash = hash; g_pending.since = GetTickCount(); g_pending.context = ctx; g_pendingFrom = from;
            strncpy_s(g_pendingId, id, _TRUNCATE);
        }
}

void Game::EventTick(bool connected) {
    if (!g_ok) return;
    __try { EventTickImpl(connected); } __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Event: exception"); }
}

const char* Game::EventStatus() { return g_eventStatus; }

// Test (F7, TestKeys=1): start an event here exactly as if the peer had started it, but without the
// "don't echo" flag, so once it engages it is also sent to the peer.
static bool DebugStartEventSafe(const char* eventId) {
    void* db = nullptr;
    __try {
        // the test key takes an event ID string: find its race to get the game's event hash
        Mem::Read(0x91E004, db);
        void* parms = db ? ((void*(__thiscall*)(void*, uint32_t))0x5FB710)(db, HashName(eventId)) : nullptr;
        OnEventPacket(parms ? EventHashOf(parms) : HashName(eventId), eventId, false);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Test command 'events': list the career / challenge events of the race database (IDs "<bin>.<x>.<y>",
// tried for bin 0..20, x 0..9, y 0..15 (0..99 in bin 19) through GRaceDatabase::GetRaceParameters 0x5FB710). Logged per
// event: race type (GRaceParameters 0x5FAA20: 0 sprint, 1 circuit, 2 drag, 3 lap knockout, 4 tollbooth,
// 5 speedtrap, ... 8 pursuit challenge), boss race (0x5FBD90) and the preset car of challenge events
// (0x5FC5C0, attribute 0xC0EEB909 - empty for career events).
static int ListEventsSafe(char* lastLine, size_t n) {
    int found = 0;
    void* db = nullptr;
    __try {
        if (!Mem::Read(0x91E004, db) || !db) return -1;
        char id[16];
        for (int b = 0; b <= 20; ++b) {
            int inBin = 0;
            const int ymax = b == 19 ? 99 : 15;      // bin 19 = Challenge Series, 19.8.1 ...
            for (int x = 0; x <= 9; ++x) for (int y = 0; y <= ymax; ++y) {
                sprintf_s(id, "%d.%d.%d", b, x, y);
                void* p = ((void*(__thiscall*)(void*, uint32_t))0x5FB710)(db, HashName(id));
                if (!p) continue;
                int type = ((int(__thiscall*)(void*))0x5FAA20)(p);
                bool boss = ((bool(__thiscall*)(void*))0x5FBD90)(p);
                char car[40] = "";
                __try {
                    const uint8_t* a = ((const uint8_t*(__thiscall*)(void*))0x5FC5C0)(p);
                    if (a && Mem::IsReadable(a, 24) && a[0] >= '0' && a[0] <= 'z') sprintf_s(car, " car %.24s", (const char*)a);   // the attribute holds the name inline
                } __except (EXCEPTION_EXECUTE_HANDLER) { car[0] = 0; }
                LOG("Events: %-8s type %d%s%s", id, type, boss ? " BOSS" : "", car);
                ++found; ++inBin;
            }
            if (inBin) sprintf_s(lastLine, n, "bin %d: %d", b, inBin);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
    return found;
}
std::string Game::DebugListEvents() {
    if (!g_ok) return "game not recognised";
    char last[64] = "";
    int n = ListEventsSafe(last, sizeof(last));
    if (n == -1) return "no race database";
    if (n == -2) return "exception (list may be partial)";
    char buf[96]; sprintf_s(buf, "%d events logged (\"Events:\" lines)", n);
    return buf;
}
std::string Game::DebugStartEvent(const char* eventId) {
    if (!g_ok) return "game not recognised";
    if (!DebugStartEventSafe(eventId)) return "exception";
    return std::string("test start of event ") + eventId;
}

// ---------------------------------------------------------------------------
// Co-op rules: no speedbreaker (slowing time can't work when two games share one world).
//  Local IPlayer = first entry of the PLAYER_LIST local bucket (mBegin at 0x92D87C); its concrete vtable
//  is 0x8B0B10: slot 16 InGameBreaker (byte +0x34), 18 ResetGameBreaker(bool full) (false -> meter
//  [+0x38] = 0.0), 20 ToggleGameBreaker.
// ---------------------------------------------------------------------------
static bool g_rulesToggling = false;   // CoopRulesImpl switches the speedbreaker off itself (not a horn press, horn.inl)
static void CoopRulesImpl() {
    void** begin = nullptr;
    if (!Mem::Read(0x92D87C, begin) || !begin) return;
    void* pl = nullptr;
    if (!Mem::Read((uintptr_t)begin, pl) || !pl || VTable(pl) != 0x8B0B10) return;
    bool active = VCall<bool(__thiscall*)(void*)>(pl, 16)(pl);
    if (active) { g_rulesToggling = true; VCall<void(__thiscall*)(void*)>(pl, 20)(pl); g_rulesToggling = false; LOG("Co-op: speedbreaker switched off"); }
    float meter = 0;
    if (Mem::Read((uintptr_t)pl + 0x38, meter) && meter > 0.f)
        VCall<void(__thiscall*)(void*, bool)>(pl, 18)(pl, false);
}

// No slow motion in co-op: every slow-motion moment (speed trap flash, pursuit start / crash / finish
// cameras, the speedbreaker, GameSpeed) goes through one time-scale provider, the local player's method 1
// (0x6F4D10, vtable entries 0x8B09A4 and 0x8B0A14). The sim kernel step 0x6F6CF0 multiplies its dt by
// what it returns. While co-op is on we return 1.0: the cameras still play, just in real time.
namespace {
    using TimeScaleFn = float(__thiscall*)(void*, float, float);
    float __fastcall hk_TimeScale(void* self, void*, float dt, float cur) {
        if (g_cfg.noSlowMotion && g_coopLinked && Net::Stats().connected) return 1.0f;
        return ((TimeScaleFn)0x6F4D10)(self, dt, cur);
    }
}
bool Game::InstallNoSlowMotion() {
    int n = 0;
    for (uintptr_t slot : { (uintptr_t)0x8B09A4, (uintptr_t)0x8B0A14 }) {
        uintptr_t cur = 0;
        if (Mem::Read(slot, cur) && cur == 0x6F4D10) { Mem::PatchPointer((void*)slot, (void*)&hk_TimeScale); ++n; }
    }
    LOG("Co-op: real-time (no slow motion) hook %d/2", n);
    return n == 2;
}

void Game::CoopRulesTick(bool connected) {
    if (!g_ok || !connected || !g_cfg.noSpeedbreaker || GameFlowState() != 6) return;
    __try { CoopRulesImpl(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// ---------------------------------------------------------------------------
// No pause in co-op: SimKernel_ShouldRun (0x6EF150) stops the simulation while the front end has a
// pause request (pause menu, world map). Skipping that one check (jz -> jmp at 0x6EF1B1) keeps the
// world running while the menu still works. Only while connected; solo play pauses as usual.
// Race restarts: ERestartRace's constructor (0x6307F0) sets "restart pending" (byte 0x91CF28). We watch
// it and tell the peer, which creates the same event (0x627400(8) alloc + ctor) while racing.
// ---------------------------------------------------------------------------
namespace {
    bool  g_noPausePatched = false;
    bool  g_restartFromPeer = false;
    DWORD g_restartFromPeerAt = 0;   // when we pressed Restart on our results screen for the peer (it restarts a moment later)
    uint8_t g_lastRestartFlag = 0;
    DWORD g_restartHereAt = 0;       // the last restart here (flag edge or unflagged), for CoopRace::NewRestartHere
    uint32_t g_ownRunRestarts = 0;   // restarts here with no flag (Restart on our own winner's photo): a new run
    uint32_t g_restartGen = 0;       // every restart here, flagged or not, once (CoopRace::NewRestartHere): the start hold, grid slots

    void SetNoPause(bool on) {
        if (on == g_noPausePatched) return;
        const uint8_t jz[2] = { 0x74, 0x11 }, jmp[2] = { 0xEB, 0x11 };
        bool ok = on ? Mem::PatchBytes(0x6EF1B1, jz, jmp, 2) : Mem::PatchBytes(0x6EF1B1, jmp, jz, 2);
        if (ok) g_noPausePatched = on;
        LOG("Coop: pause menu %s%s", on ? "no longer stops the world" : "pauses again", ok ? "" : " (patch FAILED)");
    }

    bool TriggerRestart() {
        void* m = ((void*(__cdecl*)(uint32_t))0x627400)(8);
        if (!m) return false;
        ((void*(__thiscall*)(void*))0x6307F0)(m);
        return true;
    }
}

// ---------------------------------------------------------------------------
// Start together. Each game loads an event at its own speed. CarState::pad[0] carries our stage in the
// current event: 1 = loading / intro cutscene, 2 = on the grid (intro over). The game that gets there
// first freezes its simulation (the front-end pause request counter 0x91CAE4, with the co-op "no
// pause" patch lifted for the moment) until the other one is ready too, or 20 s pass with them no longer
// loading (CoopRace::StartHoldTimedOut: while they still load or play the intro, up to 2 minutes).
// ---------------------------------------------------------------------------
namespace {
    uint8_t  g_stage = 0;
    uint32_t g_stageEvent = 0;
    bool     g_sawNis = false, g_holding = false;
    DWORD    g_modeSince = 0, g_holdSince = 0, g_readyAt = 0;
    DWORD    g_peerLoadingAt = 0;          // the other player was last seen loading (the start hold)
    char     g_startStatus[64] = "";
    bool     g_prologueHeld = false;   // the hold waited for a partner still on the way (prologue)
    bool     g_waitPrimary = false;    // the hold still waits for the partner (Net::Latest)
    bool     g_waitExtra[MAX_PLAYERS] = {};          // ... and for these other players (3+)
    CoopRace::HoldClock g_extraClock[MAX_PLAYERS];
    DWORD    g_extraSince[MAX_PLAYERS] = {};         // when the hold's clock started for them
    bool     g_extraChain[MAX_PLAYERS] = {};         // waited for by the prologue's rules (on the way by their chain)
    DWORD    g_extraMenuSince[MAX_PLAYERS] = {};     // ... and in the menus since
    DWORD    g_primaryMenuSince = 0;                 // the prologue hold: the first client back in the menus since
    // A Challenge Series pursuit starts ROLLING (~40 m/s from the first frame, no intro): waiting the usual
    // 3.8 s on the "grid" before the hold let the first player's car roll ~160 m, and the other one started
    // later from the spot (12 Dec). There the world stops at its first frame until we are ready (then the
    // hold takes over, or both go): both cars start from the game's one start spot.
    RollUtil::Freeze g_roll;     // (rollutil.h: held = our pause request is in; used = once per start)
    void RollFreezeRelease(const char* why) {
        if (!g_roll.held) return;
        int req = 0;
        bool have = Mem::Read(0x91CAE4, req);
        RollUtil::Give(g_roll, req);
        if (have) Mem::Write(0x91CAE4, req);
        LOG("Start: rolling start let go (%s, held %.1f s)", why, (GetTickCount() - g_roll.since) / 1000.f);
    }

    void ReleaseHold(const char* why) {
        if (!g_holding) return;
        g_holding = false;
        g_prologueHeld = false;
        g_waitPrimary = false;
        for (int k = 0; k < MAX_PLAYERS; ++k) g_waitExtra[k] = g_extraChain[k] = false;
        int req = 0;
        if (Mem::Read(0x91CAE4, req) && req > 0) { --req; Mem::Write(0x91CAE4, req); }
        g_startStatus[0] = 0;
        g_primaryMenuSince = 0;
        LOG("Start: go (%s, waited %.1f s)", why, (GetTickCount() - g_holdSince) / 1000.f);
    }
    // a fault in the hold tick: let go of the hold all the same, its pause request too (left set, the game stayed paused)
    void ReleaseHoldSafe() {
        __try { ReleaseHold("hold error"); } __except (EXCEPTION_EXECUTE_HANDLER) { g_holding = false; }
        __try { RollFreezeRelease("hold error"); } __except (EXCEPTION_EXECUTE_HANDLER) { g_roll.held = false; }
    }
}

// coming = already in this event, or still on the way to it (no event yet and we invited them /
// they invited us). A player in ANOTHER event, or roaming and ignoring us, is not waited for.
// (while our invitation is still being repeated the player may be leaving the previous race's results)
static bool SlotComing(int k, const Net::Snapshot& s, uint32_t hash) {
    if (!s.valid || !hash) return false;
    if (s.s.eventHash == hash) return true;
    bool busy = g_inviteBusyHash == hash && (g_inviteBusy & (1u << k));
    return (!busy && g_inviteHash == hash) || (s.s.eventHash == 0 && g_handledHash == hash);
}
static const char* HoldName(int k) {
    const char* n = Net::SlotName(k);
    return *n ? n : "the other player";
}
// the prologue: the hold has no 20 s limit while the other player is still on the way here by their chain,
// or already in this event but not on its grid yet (each prologue start runs a story movie of ~50 s first)
static bool PrologueHoldOn(uint32_t hash, const Net::Snapshot& pr) {
    Game::PrologueState st = Game::PrologueNow();
    return st.inPrologue && PeerPrologue().inPrologue && (pr.s.eventHash != hash || !CoopRace::OnGridStage(pr.s.pad[0]));
}
// Our car on the ground at a race start. The race puts the cars on the grid a little above the road, and
// they drop onto it. Our car's ride height (body position above the road) is learned while it rests or
// drives level in free roam; on the grid the car is put at the road + that height, so nothing drops.
namespace {
    float    g_myRide = 0;       // learned ride height of our current car (m), 0 = not known yet
    uint32_t g_myRideModel = 0;
    void LearnRideHeight() {
        static DWORD next = 0;
        DWORD now = GetTickCount();
        if (!Tick::Due(now, next)) return;
        next = now + 500;
        void* me = LocalVehicle(); void* rb = me ? RigidBodyOf(me) : nullptr;
        if (!rb || g_curEventHash) return;
        uint32_t model = ModelKeyOf(me);
        if (model != g_myRideModel) { g_myRideModel = model; g_myRide = 0; }
        const float* p = RB_GetVec(rb, RB_GetPosition); const float* v = RB_GetVec(rb, RB_GetLinearVelocity);
        if (fabsf(v[1]) > 0.2f) return;                          // jumping, falling, on a steep slope
        float g = 0;
        if (!GroundHeightAt(p, g)) return;
        float d = p[1] - g;
        if (d < 0.1f || d > 2.5f) return;
        g_myRide = g_myRide > 0 ? g_myRide * 0.8f + d * 0.2f : d;
    }
    // minAbove: how far over its ride height the car must be. A car we never drove in free roam (a Challenge
    // Series car) has no learned ride height: only a clear drop (minAbove >= 0.25 m) is cut, to a usual 0.75 m
    bool g_guessSnapped = false;   // set down to a guessed height once in this settle window (a tall car would bounce)
    void SnapToGround(const char* when, float minAbove = 0.03f) {
        void* me = LocalVehicle(); void* rb = me ? RigidBodyOf(me) : nullptr;
        if (!rb) return;
        bool known = g_myRide > 0 && ModelKeyOf(me) == g_myRideModel;
        if (!known && (minAbove < 0.25f || g_guessSnapped)) return;
        float ride = known ? g_myRide : 0.75f;
        const float* p = RB_GetVec(rb, RB_GetPosition);
        const float* v = RB_GetVec(rb, RB_GetLinearVelocity);
        if (v[0] * v[0] + v[2] * v[2] > 1.f) return;            // driving (a jump), not standing on the grid
        float g = 0;
        if (!GroundHeightAt(p, g)) return;
        float d = p[1] - g;
        if (d < ride + minAbove || d > ride + 4.f) return;      // already down (or something odd below us)
        float to[3] = { p[0], g + ride, p[2] }, zero[3] = { 0, 0, 0 };
        RB_SetVec(rb, RB_SetPosition, to);
        RB_SetVec(rb, RB_SetLinearVelocity, zero);
        if (!known) g_guessSnapped = true;
        LOG("Start: our car put on the road %s (was %.2f m above it, ride height %.2f m%s)", when, d - ride, ride, known ? "" : ", a guess");
    }
    void SnapToGroundSafe(const char* when, float minAbove = 0.03f) { __try { SnapToGround(when, minAbove); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    DWORD g_settleUntil = 0;     // a moment after the intro / a restart: a car put back above the road is set down on it
    void LearnRideHeightSafe() { __try { LearnRideHeight(); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
}

#ifdef MWT_DEVTOOLS
static void PosSafe(char* out, size_t n);   // coopwin.inl
static DWORD g_startTraceUntil = 0;          // test "starttrace": our car, mode and hold every 0.25 s for 60 s
std::string Game::DebugStartTrace() { g_startTraceUntil = GetTickCount() + 60000; return "start trace on for 60 s"; }
#endif
static void StartSyncTickImpl(bool connected) {
    LearnRideHeightSafe();
    DWORD now = GetTickCount();
#ifdef MWT_DEVTOOLS
    if (g_startTraceUntil && (int)(now - g_startTraceUntil) < 0 && Game::GameFlowState() == 6) {
        static DWORD next = 0;
        if ((int)(now - next) >= 0) {
            next = now + 250;
            char b[128]; PosSafe(b, sizeof(b)); int m = -1; CurrentParms(&m); int req = 0; Mem::Read(0x91CAE4, req);
            LOG("StartTrace: %s | mode %d nis %d stage %d holding %d req %d", b, m, Game::NisSceneHash() != 0, g_stage, g_holding, req);
        }
    }
#endif
    uint32_t hash = g_curEventHash;
    const Net::Snapshot& pr = Net::Latest();
    // a restart puts the cars back on the grid, again a little above the road (seen 2-2.4 m): set down too
    static uint8_t lastRestart = 0;
    uint8_t restart = 0; Mem::Read(0x91CF28, restart);
    static uint32_t lastGen = 0;   // (a restart from our own winner's photo raises no flag: g_restartGen counts both, once)
    bool again = g_restartGen != lastGen;
    lastGen = g_restartGen;
    if (again) {   // back on the grid: ready again only once the cars are there
        g_settleUntil = now + 6000; g_guessSnapped = false;
        if (g_stage >= 2) { g_stage = 1; g_readyAt = 0; g_modeSince = 0; }
    }
    else if (!restart && lastRestart && g_settleUntil) g_settleUntil = now + 3000;
    lastRestart = restart;
    if (!hash || Game::GameFlowState() != 6) { g_stage = hash ? 1 : 0; g_stageEvent = hash; g_sawNis = false; g_modeSince = 0; g_readyAt = 0; ReleaseHold("event over"); RollFreezeRelease("event over"); RollUtil::NewStart(g_roll); return; }
    if (hash != g_stageEvent) { g_stageEvent = hash; g_stage = 1; g_sawNis = false; g_modeSince = 0; g_readyAt = 0; RollUtil::NewStart(g_roll); }
    int mode = 0; void* parms = CurrentParms(&mode);
    // (the prologue's events start with a story movie over the world: not on the grid while it plays)
    bool nis = Game::NisSceneHash() != 0 || (Game::PrologueNow().inPrologue && Game::SceneHash() != 0);
    if (nis) g_sawNis = true;
    if (mode == 1) { if (!g_modeSince) g_modeSince = now; } else g_modeSince = 0;
    // on the grid: the intro cutscene is over (or the event has none: 3 s of racing mode without one)
    bool ready = mode == 1 && !nis && g_modeSince && (g_sawNis || now - g_modeSince > 3000);
    if (g_stage == 1 && ready) {
        if (!g_readyAt) { g_readyAt = now; g_settleUntil = now + 2500; g_guessSnapped = false; SnapToGroundSafe("on the grid"); }
        // the race puts the cars on the grid a little above the road: let them land (0.8 s) before the hold
        // stops the world - holding at once left them hanging, and they dropped onto the road at the go
        int settle = g_cfg.readyDelayMs > 800 ? g_cfg.readyDelayMs : 800;     // (ReadyDelayMs: test, pretend to load slowly)
        if ((int)(now - g_readyAt) < settle) ready = false;
    }
    if (g_settleUntil && (int)(now - g_settleUntil) < 0 && mode == 1 && !nis) SnapToGroundSafe("settling", 0.25f);
    else if (g_settleUntil && (int)(now - g_settleUntil) >= 0) { g_settleUntil = 0; g_guessSnapped = false; }
    // a rolling (pursuit challenge) start: stop the world at its first frame while another player is coming
    if (g_stage != 1) RollUtil::NewStart(g_roll);
    {
        RollUtil::FreezeIn fin;
        fin.stage = g_stage; fin.racingMode = mode == 1; fin.nis = nis; fin.holding = g_holding; fin.connected = connected; fin.startTogether = g_cfg.startTogether;
        fin.pursuitChallenge = fin.peerComing = true;           // (the game is asked below, only once the cheap conditions hold)
        if (parms && RollUtil::ShouldFreeze(g_roll, fin)) {
            fin.pursuitChallenge = ((int(__thiscall*)(void*))0x5FAA20)(parms) == CoopRace::kTypePursuitChallenge;
            fin.peerComing = SlotComing(Net::PrimarySlot(), pr, hash);
            fin.peerOnGrid = pr.valid && pr.s.eventHash == hash && CoopRace::OnGridStage(pr.s.pad[0]);
            int req = 0;
            if (RollUtil::ShouldFreeze(g_roll, fin) && Mem::Read(0x91CAE4, req)) {
                RollUtil::Take(g_roll, req, now); Mem::Write(0x91CAE4, req);
                LOG("Start: rolling start - our car held at its first frame");
            }
        }
    }
    RollUtil::Release rel = RollUtil::ReleaseWhy(g_roll, g_stage, connected, now);
    if (rel != RollUtil::Keep) RollFreezeRelease(rel == RollUtil::Ready ? "ready" : rel == RollUtil::PeerGone ? "the other player is gone" : "safety limit");
    else if (g_roll.held) { int req = 0; if (Mem::Read(0x91CAE4, req) && req <= 0) { RollUtil::Refresh(g_roll, req); Mem::Write(0x91CAE4, req); } }   // a closed menu took ours
    if (g_stage == 1 && ready) {
        g_stage = 2;
        SnapToGroundSafe("before the start hold");
        bool peerComing = SlotComing(Net::PrimarySlot(), pr, hash);
        Game::PrologueState pst = Game::PrologueNow();
        bool prologueWait = Prologue::WaitForPeer(pst.inPrologue, pst.step, PeerPrologue(), pr.valid && pr.s.eventHash == hash);
        if (prologueWait) peerComing = true;           // the prologue: they come to this start by their own chain
        bool peerReady = pr.valid && pr.s.eventHash == hash && CoopRace::OnGridStage(pr.s.pad[0]);
        bool waitPrimary = peerComing && !peerReady;
        // 3+ players: each other player on the way here too (in the prologue also by their own chain)
        bool waitExtra[MAX_PLAYERS] = {}; int firstExtra = -1, firstChain = -1;
        for (int k = 0; k < MAX_PLAYERS; ++k) {
            if (k == Net::SelfSlot() || k == Net::PrimarySlot() || !Net::ExtraConnected(k)) continue;
            const Net::Snapshot& x = Net::ExtraLatest(k);
            // (only a player whose prologue co-op is on: their game holds for us too, as the partner's link)
            bool chain = RivalGate::PeerAllowed(x.valid, x.s.pad[1]) &&
                         Prologue::WaitForPeer(pst.inPrologue, pst.step, PeerPrologue(k), x.valid && x.s.eventHash == hash);
            if (!(SlotComing(k, x, hash) || chain) || (x.s.eventHash == hash && CoopRace::OnGridStage(x.s.pad[0]))) continue;
            waitExtra[k] = true;
            if (firstExtra < 0) firstExtra = k;
            if (chain && x.s.eventHash != hash && firstChain < 0) firstChain = k;
        }
        if (connected && g_cfg.startTogether && (waitPrimary || firstExtra >= 0) && !g_holding) {
            int req = 0;
            if (Mem::Read(0x91CAE4, req)) {
                ++req; Mem::Write(0x91CAE4, req); g_holding = true; g_holdSince = g_peerLoadingAt = now; g_prologueHeld = PrologueHoldOn(hash, pr);
                g_waitPrimary = waitPrimary; g_primaryMenuSince = 0;
                for (int k = 0; k < MAX_PLAYERS; ++k) {
                    g_waitExtra[k] = waitExtra[k]; g_extraClock[k] = CoopRace::HoldClock{};
                    g_extraSince[k] = now; g_extraChain[k] = false; g_extraMenuSince[k] = 0;
                }
            }
            const char* who = HoldName(waitPrimary ? Net::PrimarySlot() : firstExtra);
            // only the prologue's wait (minutes, by their own chain) says so; the short wait for a slower load
            // is silent - the loading screens are held for each other already, this only evens out the rest
            if (prologueWait && pr.s.eventHash != hash) sprintf_s(g_startStatus, "waiting for %s to catch up", who);
            else if (firstChain >= 0) sprintf_s(g_startStatus, "waiting for %s to catch up", HoldName(firstChain));
            else g_startStatus[0] = 0;
            LOG("Start: on the grid first - waiting for %s", who);
        } else if (!g_holding)   // (12 Dec: in Challenge Series pursuits the host drove off before the client was there)
            LOG("Start: on the grid - no wait (the other player: event %08X, stage %d, coming %d, ready %d, invite %08X, linked %d)",
                pr.valid ? pr.s.eventHash : 0, pr.valid ? (int)pr.s.pad[0] : -1, (int)peerComing, (int)peerReady, g_inviteHash, (int)connected);
        RollFreezeRelease(g_holding ? "the start hold takes over" : "the others are ready");   // (after the hold's own request)
    }
    if (g_holding) {
        { int req = 0; if (Mem::Read(0x91CAE4, req) && req <= 0) { req = 1; Mem::Write(0x91CAE4, req); } }   // a closed menu took ours (as the story hold)
        const char* why = nullptr;      // the last player no longer waited for, and why
        bool status = true;             // the "is loading" line is ours to set (not the prologue's)
        int loadingSlot = -1, firstChainNow = -1;   // (the first other player still coming by their chain)
        if (g_waitPrimary) {
            // the other player still on the way: unloading the last world, loading this one, or in its intro
            bool loading = pr.valid && CoopRace::PeerLoadingToStart(hash, pr.s.eventHash, pr.s.gameFlowState, pr.s.pad[0]);
            if (loading) { g_peerLoadingAt = now; loadingSlot = Net::PrimarySlot(); }
            if (!connected || !pr.valid) why = "the other player is gone";
            else if (pr.s.eventHash == hash && CoopRace::OnGridStage(pr.s.pad[0])) why = "both ready";
            else if (PrologueHoldOn(hash, pr)) {
                g_prologueHeld = true; status = false;
                if (now - g_holdSince > 15 * 60 * 1000) why = "waited 15 minutes in the prologue";
                else if (!Prologue::WaitForPeer(true, Game::PrologueNow().step, PeerPrologue(), false))
                    why = "the other player is not on the way here";
                else {   // back in the menus for 30 s (quit their career): not coming
                    DWORD& menuSince = g_primaryMenuSince;
                    if (pr.s.gameFlowState != 3) menuSince = 0; else if (!menuSince) menuSince = now;
                    if (menuSince && now - menuSince > 30000) { menuSince = 0; why = "the other player is in the menus"; }
                }
            }
            else if (g_prologueHeld && (g_prologueHeld = false, true)) { g_holdSince = g_peerLoadingAt = now; status = false; }   // they arrived: the usual 20 s to load from now
            else if (CoopRace::StartHoldTimedOut((int)(now - g_holdSince), (int)(now - g_peerLoadingAt)))
                why = now - g_holdSince >= (DWORD)CoopRace::kStartHoldLoadingMaxMs ? "waited 2 minutes" : "waited long enough";
            else {
                // roaming with no event, or in a different one, for 1.5 s: they are not coming
                static DWORD elsewhereSince = 0;
                bool elsewhere = pr.s.eventHash != hash && pr.s.gameFlowState == 6 && pr.s.hasCar && now - g_holdSince > 3000;
                if (!elsewhere) elsewhereSince = 0; else if (!elsewhereSince) elsewhereSince = now;
                if (elsewhere && now - elsewhereSince > 1500) { elsewhereSince = 0; why = "the other player is not joining"; }
            }
            if (why) {
                g_waitPrimary = false;
                if (Net::PlayerCount() >= 3) LOG("Start: not waiting for %s any more (%s)", HoldName(Net::PrimarySlot()), why);
            }
        }
        for (int k = 0; k < MAX_PLAYERS; ++k) {
            if (!g_waitExtra[k]) continue;
            const Net::Snapshot& x = Net::ExtraLatest(k);
            bool live = connected && Net::ExtraConnected(k) && x.valid;
            if (live) {   // the prologue: still on the way here by their own chain (as for the partner above)
                if (x.s.gameFlowState != 3) g_extraMenuSince[k] = 0; else if (!g_extraMenuSince[k]) g_extraMenuSince[k] = now;
                Game::PrologueState ps = Game::PrologueNow();
                bool onGrid = x.s.eventHash == hash && CoopRace::OnGridStage(x.s.pad[0]);
                // (their prologue co-op off: not waited for by the chain, the usual hold)
                Prologue::ChainWait cw = !RivalGate::PeerAllowed(x.valid, x.s.pad[1]) ? Prologue::ChainWait::Arrived
                    : Prologue::ChainWaitVerdict(ps.inPrologue, ps.step, PeerPrologue(k), onGrid, now - g_extraSince[k],
                                                 g_extraMenuSince[k] ? now - g_extraMenuSince[k] : 0);
                if (cw == Prologue::ChainWait::Wait) {
                    g_extraChain[k] = true; status = false;
                    if (firstChainNow < 0) firstChainNow = k;
                    continue;
                }
                if (cw == Prologue::ChainWait::Stop) {
                    g_waitExtra[k] = false; g_extraChain[k] = false;
                    why = now - g_extraSince[k] > 15u * 60 * 1000 ? "waited 15 minutes in the prologue"
                                                                  : "a player is not on the way here";
                    LOG("Start: not waiting for %s any more (%s)", HoldName(k), why);
                    continue;
                }
                // arrived: the usual 20 s to load from now
                if (g_extraChain[k]) { g_extraChain[k] = false; g_extraSince[k] = now; g_extraClock[k] = CoopRace::HoldClock{}; }
            }
            CoopRace::HoldPeer hp{ live, x.s.eventHash, (int)x.s.gameFlowState, x.s.pad[0], x.s.hasCar != 0 };
            CoopRace::HoldVerdict v = CoopRace::HoldPeerVerdict(hash, hp, now, g_extraSince[k], g_extraClock[k]);
            if (v == CoopRace::kHoldWait) {
                if (loadingSlot < 0 && CoopRace::PeerLoadingToStart(hash, hp.event, hp.flow, hp.stage)) loadingSlot = k;
                continue;
            }
            g_waitExtra[k] = false;
            why = v == CoopRace::kHoldReady ? "everyone ready" : v == CoopRace::kHoldGone ? "a player is gone"
                : v == CoopRace::kHoldTimedOut ? "waited long enough" : "a player is not joining";
            LOG("Start: not waiting for %s any more (%s)", HoldName(k), why);
        }
        bool waiting = g_waitPrimary;
        for (int k = 0; k < MAX_PLAYERS; ++k) waiting = waiting || g_waitExtra[k];
        if (!waiting) ReleaseHold(why ? why : "everyone ready");
        else if (firstChainNow >= 0 && !(g_waitPrimary && g_prologueHeld))   // not the partner's chain: name who it is
            sprintf_s(g_startStatus, "waiting for %s to catch up", HoldName(firstChainNow));
        else if (status) {
            // still loading (the last race's world, this one, or its intro cutscene): say so after 2 s
            if (loadingSlot >= 0 && now - g_holdSince > 2000) sprintf_s(g_startStatus, "%s is loading", HoldName(loadingSlot));
            else if (loadingSlot < 0) g_startStatus[0] = 0;
        }
    }
}

// Start together at the loading screen (CoopRace::HoldLoadingScreen). The game's "finished loading" step
// (FinishedGameLoading 0x6627E0: game flow 6, the loading screen popped, the world and the intro cutscene
// go) is the game flow manager's callback (+0 fn, +4 param, +8 name at 0x925E70), which 0x662930 sets.
// Its service 0x6596A0 clears the slot and calls the callback; a callback that puts itself back in the
// slot is called again on the next frame. Ours (put there by patching the pointer 0x662930 stores) does
// that while the other player still loads, so the loading screen stays up - on the game's own loop.
namespace {
    bool  g_loadHeld = false;
    DWORD g_loadHeldSince = 0;
    constexpr uintptr_t FinishedLoadingFn = 0x6627E0, FinishedLoadingStore = 0x662936, FlowCallback = 0x925E70;
    constexpr uintptr_t FinishedLoadingName = 0x8A8F0C;   // "FinishedGameLoading"
}
static bool LoadHoldWantedImpl() {
    DWORD now = GetTickCount();
    int mode = 0;
    void* parms = CurrentParms(&mode);
    const char* id = parms ? EventIdOf(parms) : nullptr;
    uint32_t hash = (parms && id) ? EventHashOf(parms) : 0;
    // each other player in the event (the partner first; 3+: every other player too)
    CoopRace::LoadHoldInputs in[MAX_PLAYERS]{}; int slotOf[MAX_PLAYERS]; int n = 0;
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        bool primary = k == Net::PrimarySlot();
        if ((k == Net::SelfSlot() && !primary) || (!primary && !Net::ExtraConnected(k))) continue;
        const Net::Snapshot& pr = primary ? Net::Latest() : Net::ExtraLatest(k);
        CoopRace::LoadHoldInputs& i = in[n]; slotOf[n] = k; ++n;
        i.enabled = Net::Stats().connected && g_coopLinked && g_cfg.startTogether;
        i.event = hash;
        i.prologue = Game::PrologueNow().inPrologue;
        i.peerValid = pr.valid;
        i.peerComing = SlotComing(k, pr, hash);
        i.peerEvent = pr.valid ? pr.s.eventHash : 0;
        i.peerFlow = pr.valid ? pr.s.gameFlowState : 0;
        i.peerStage = pr.valid ? pr.s.pad[0] : 0;
        i.peerElsewhere = pr.valid && pr.s.gameFlowState == 6 && pr.s.hasCar && pr.s.eventHash != hash;
        i.heldMs = g_loadHeld ? (int)(now - g_loadHeldSince) : 0;
    }
    bool hold = CoopRace::HoldLoadingScreenAny(in, n);
    if (hold && !g_loadHeld) {
        g_loadHeld = true; g_loadHeldSince = now;
        int who = Net::PrimarySlot();
        for (int i = 0; i < n; ++i) if (CoopRace::HoldLoadingScreen(in[i])) { who = slotOf[i]; break; }
        LOG("Start: loaded first - the loading screen waits for %s", HoldName(who));
    } else if (!hold && g_loadHeld) {
        LOG("Start: both loaded - the event starts (held the loading screen %.1f s)", (now - g_loadHeldSince) / 1000.f);
    }
    return hold;
}
static bool LoadHoldWantedSafe() {
    __try { return LoadHoldWantedImpl(); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void __cdecl hk_FinishedGameLoading(int param) {
    if (LoadHoldWantedSafe()) {                    // again on the next frame (the service sees the same callback)
        Mem::Write<uintptr_t>(FlowCallback, (uintptr_t)&hk_FinishedGameLoading);
        Mem::Write<int>(FlowCallback + 4, param);
        Mem::Write<uintptr_t>(FlowCallback + 8, FinishedLoadingName);
        return;
    }
    g_loadHeld = false;
    ((void(__cdecl*)(int))FinishedLoadingFn)(param);
}
static void InstallLoadHold() {
    uintptr_t expect = FinishedLoadingFn, ours = (uintptr_t)&hk_FinishedGameLoading;
    bool ok = Mem::PatchBytes(FinishedLoadingStore, &expect, &ours, 4);
    LOG("Start: loading screens held for each other %s", ok ? "hooked" : "NOT hooked (unexpected code)");
}

// our racer is out of this race: finished, or knocked out / busted / wrecked (GRacerInfo +0x21 finished,
// +0x1C..+0x1F the "out" flags AllHumanPlayersDone 0x60E0A0 checks)
static bool LocalRacerOut() {
    void* ri = RacerInfoOfLocal();
    if (!ri) return false;
    uint32_t outs = 0; uint8_t fin = 0;
    return (Mem::Read((uintptr_t)ri + 0x1C, outs) && outs) || (Mem::Read((uintptr_t)ri + 0x21, fin) && fin);
}
// sent as CarState::pad[0]: 3 = on the grid stage, but out of the race already (older builds read >= 2 as
// "on the grid" - still right for them)
static bool LocalBustedThisRun();   // pursuit.inl
uint8_t Game::RaceStage() {
    if (g_loadHeld) return CoopRace::kStageLoadHeld;
    // out of the run (knocked out, wrecked, or busted in it): "out" for the others, who race on
    if (g_stage == 2) { __try { if (LocalRacerOut() || LocalBustedThisRun()) return 3; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    return g_stage;
}
bool Game::StartedNow() { return g_curEventHash && g_stageEvent == g_curEventHash && g_stage >= 2 && !g_holding; }
bool Game::GridReadyNow() { return g_curEventHash && g_stageEvent == g_curEventHash && g_readyAt != 0; }
const char* Game::StartStatus() { return g_startStatus; }

// The other player restarted while our race is over (we're on its results screen): normally their
// restart message presses Restart there for us. If that message never comes (their restart from the results
// screen, a lost packet), their state says it too: they are in this same event again, racing from the
// start, after we saw them out of it - then we press Restart on our results screen ourselves.
static bool PressRestartOnResults();
namespace { RollUtil::PeerBack g_peerBack[MAX_PLAYERS]; }
static void PeerRestartByState(bool connected) {
    int mode = 0;
    void* parms = CurrentParms(&mode);
    uint32_t h = (parms && mode == 1) ? EventHashOf(parms) : 0;
    // each other player (the partner, and 3+: every other player)
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        bool primary = k == Net::PrimarySlot();
        if (k == Net::SelfSlot() && !primary) continue;
        RollUtil::PeerBack& pb = g_peerBack[k];
        if (!primary && !Net::ExtraConnected(k)) { pb = RollUtil::PeerBack(); continue; }   // (a new player in this slot starts over)
        const Net::Snapshot& pr = primary ? Net::Latest() : Net::ExtraLatest(k);
        if (!connected || !g_coopLinked || !h || !pr.valid || pr.s.eventHash != h) { RollUtil::Reset(pb, h); continue; }
        RollUtil::BackIn in;
        in.event = h;
        in.peerOut = pr.s.finished || pr.s.pad[0] == 3;                 // on their results screen / out of the race
        in.peerFresh = !pr.s.finished && (pr.s.pad[0] == 1 || pr.s.pad[0] == CoopRace::kStageLoadHeld || (pr.s.pad[0] == 2 && pr.s.inRace));
        // (just after a restart here their last run's "out" may still come in a packet or two: not a new one)
        in.justRestarted = g_restartHereAt && GetTickCount() - g_restartHereAt < 3000;
        in.restartGen = g_restartGen;
        bool wasOut = pb.outOf == h;
        // we restarted with them already - or we still race this run (their loss doesn't end it): their new run
        // waits for our finish, then we press Restart here too
        // (12 Dec, Challenge #29: the wait started at a restart, while our results screen was still up, and
        //  was never cleared - our next finish pressed Restart at once, though the other player was just racing on)
        in.ourOver = LocalRacerOut() || FEScreens::IsPushed("PostRace_Results.fng") || FEScreens::IsPushed("InGamePhotoMaster.fng");
        RollUtil::Step st = RollUtil::Advance(pb, in, GetTickCount());
        if (in.peerOut && !in.justRestarted && !wasOut) LOG("Race: %s is out of this run (finished / out) - their restart is looked for", primary ? "the other player" : Net::SlotName(k));
        if (st == RollUtil::Started) { LOG("Race: our run is over and %s races this event from the start - Restart here in 1.5 s unless their message comes (out flags %d, results %d, photo %d)", primary ? "the other player" : Net::SlotName(k), (int)LocalRacerOut(), (int)FEScreens::IsPushed("PostRace_Results.fng"), (int)FEScreens::IsPushed("InGamePhotoMaster.fng")); continue; }
        if (st != RollUtil::Press) continue;
        for (RollUtil::PeerBack& o : g_peerBack) o.pressed = true;           // one press for everyone
        if (PressRestartOnResults()) { g_restartFromPeer = true; g_restartFromPeerAt = GetTickCount(); g_peerRestart.Ran(k, GetTickCount()); LOG("Race: %s is racing this event again (no restart message came) - pressing Restart on our results screen too", primary ? "the other player" : Net::SlotName(k)); }
        else { LOG("Race: %s is racing this event again, but no results screen is up here - Restart there to join", primary ? "the other player" : Net::SlotName(k)); g_restartIgnoredNotice = true; g_restartNoticeFrom = primary ? -1 : k; }
        return;
    }
}
static void RestartTickImpl(bool connected) {
    __try { PeerRestartByState(connected); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    uint8_t flag = 0;
    Mem::Read(0x91CF28, flag);
    // a restart here: the flag's edge, or (no flag: Restart on our own winner's photo) our racer's "finished"
    // dropping back to 0 in the same event
    static uint32_t finEvent = 0; static bool lastFin = false, dropArmed = true, lastWasDrop = false;
    int fmode = 0;
    void* fparms = CurrentParms(&fmode);
    uint32_t fev = (fparms && fmode == 1 && Game::GameFlowState() == 6) ? EventHashOf(fparms) : 0;
    uint8_t fin = 0; float progress = 100.f;
    void* fri = fev ? RacerInfoOfLocal() : nullptr;
    bool finRead = fri && Mem::Read((uintptr_t)fri + 0x21, fin) && Mem::Read((uintptr_t)fri + 0x18, progress);
    bool edge = flag && !g_lastRestartFlag;
    bool unflagged = !edge && finRead && CoopRace::RunRestartedUnflagged(fev, finEvent, lastFin, fin != 0, dropArmed, progress);
    if (edge) dropArmed = false;
    else if (finRead && !fin) dropArmed = true;
    if (finRead || !fev) { finEvent = fev; lastFin = finRead && fin != 0; }   // (racer unreadable a moment: unknown, kept)
    DWORD now = GetTickCount();
    bool newRestart = CoopRace::NewRestartHere(edge, unflagged, g_restartHereAt != 0, lastWasDrop, now - g_restartHereAt);
    if (edge && !newRestart && g_restartFromPeer && g_restartFromPeerAt == 0) g_restartFromPeer = false;   // (a skipped edge: never left set)
    if (newRestart) {
        g_restartHereAt = now; lastWasDrop = !edge; ++g_restartGen;
        if (!edge) { ++g_ownRunRestarts; LOG("Race: the race restarted here with no restart flag (Restart on the winner's photo)"); }
        Game::OnRaceRestart();
        // we did it because the peer did (a Restart pressed on our results screen fires only when its winner's
        // photo closes - the player may sit there a while, so that one counts for 2 minutes)
        if (g_restartFromPeer && (!g_restartFromPeerAt || GetTickCount() - g_restartFromPeerAt < 120000)) { g_restartFromPeer = false; g_restartFromPeerAt = 0; }
        else if (connected) {
            if (!g_restartSeq) g_restartSeq = GetTickCount();     // differs after a relaunch
            ++g_restartSeq; g_ownRestartAt = GetTickCount();
            Net::SendRestart(fev ? fev : EventHashOf(fparms), g_restartSeq);
            g_restartResendHash = fev ? fev : EventHashOf(fparms);   // twice more, in case it was lost
            g_restartResendAt[0] = GetTickCount() + 700; g_restartResendAt[1] = GetTickCount() + 1600;
            LOG("Race: restarted here - telling the peer");
        }
    }
    g_lastRestartFlag = flag;
    for (DWORD& at : g_restartResendAt)
        if (at && (int)(GetTickCount() - at) >= 0) { at = 0; if (connected) Net::SendRestart(g_restartResendHash, g_restartSeq); }
}

void Game::PauseRuleTick(bool connected) {
    if (!g_ok) return;
    __try {
        if (g_holding) {   // each player waited for by their own clock (an extra on the prologue's chain: 15 min)
            DWORD now = GetTickCount();
            CoopRace::HoldPart parts[MAX_PLAYERS + 1]; int n = 0;
            parts[n++] = { g_waitPrimary, now - g_holdSince, g_prologueHeld };
            for (int k = 0; k < MAX_PLAYERS; ++k) parts[n++] = { g_waitExtra[k], now - g_extraSince[k], g_extraChain[k] };
            if (CoopRace::StartHoldSafetyOver(parts, n, now - g_holdSince, g_prologueHeld)) ReleaseHold("safety limit");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { ReleaseHoldSafe(); }
    __try {
        StartSyncTickImpl(connected);
        // while we wait on the grid, or a story scene holds / plays over the world, the pause must bite
        SetNoPause(connected && g_cfg.noPause && !g_holding && !g_roll.held && !Game::StoryPauseWanted());
        RestartTickImpl(connected);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool Game::TakeRestartIgnoredNotice(std::string* who) {
    bool v = g_restartIgnoredNotice; g_restartIgnoredNotice = false;
    if (who) *who = v && g_restartNoticeFrom >= 0 ? Net::SlotName(g_restartNoticeFrom) : "";
    return v;
}

// The results / winner's screen's own Restart: its button sends 0xE1A57D51, which the post-race handler
// (0x5A764C -> 0x5A7880) answers with its dismiss event (0x625870) and the restart - right away, or, with
// the winner's photo (InGamePhotoMaster) up, once that screen has closed (flag 0x91CF40). The same message
// from us is exactly a press of Restart there - an ERestartRace of our own on a finished race crashed.
static bool LocalBustedThisRun();   // pursuit.inl
static bool PeerOutOfThisRun(int slot);   // coopwin.inl
static bool WeStillRace();                 // coopwin.inl
static bool PressRestartOnResults() {
    void* fe = nullptr;
    if (!Mem::Read(0x91CADC, fe) || !fe) return false;
    // one press only: with both screens up, a second Restart could take the immediate path under the photo
    for (const char* pkg : { "InGamePhotoMaster.fng", "PostRace_Results.fng" }) {
        if (!FEScreens::IsPushed(pkg)) continue;
        ((void(__thiscall*)(void*, uint32_t, const char*, uint32_t))0x516C50)(fe, 0xE1A57D51, pkg, 0xFF);
        return true;
    }
    return false;
}
// ---- the part of the game each player is in (modeutil.h) ----
uint32_t Game::FeGameModeBits() {
    uintptr_t db = 0; uint32_t bits = 0;
    return (Mem::Read(0x91CF90, db) && db && Mem::Read(db + 0x12C, bits)) ? bits : 0;
}
void Game::ModeNoticeTick() {
    // quick race picks stand in for the players' cars only for that race: they end once we are out of any event
    // (free roam or the menus) for 5 s after a race used them - not in the menus between the brief (or the
    // invitation) and the race, nor on the first frames of the race, before the event is known. Picks no race
    // used end after a minute in free roam.
    static uint32_t nextPicks = 0;
    if (Tick::Every(GetTickCount(), nextPicks, 100)) {
        static DWORD idleSince = 0;
        int flow = Game::GameFlowState();
        DWORD now = GetTickCount();
        bool inEvent = CurrentEventHash() != 0;
        if (g_qrPicksAt && flow == 6 && inEvent) g_qrPicksRaced = true;
        bool mayEnd = g_qrPicksAt && (g_qrPicksRaced || (flow == 6 && now - g_qrPicksAt > 60000));
        if (mayEnd && (flow == 3 || flow == 6) && !inEvent) {
            if (!idleSince) idleSince = now | 1;
            else if (now - idleSince > 5000) { Net::ClearCarOverrides(); QrRestoreSafe(); g_qrPicksAt = 0; idleSince = 0; LOG("Event: quick race car picks ended"); }
        } else idleSince = 0;
    }
    static ModeUtil::Tracker t[MAX_PLAYERS];
    auto look = [](ModeUtil::Tracker& tr, bool on, const Net::Snapshot& s, const std::string& name) {
        if (!on || !s.valid) { tr.Reset(); return; }
        uint8_t m = tr.Update(s.s.feMode);
        if (m == ModeUtil::ModeNone) return;
        std::string who = name.empty() ? std::string("Your partner") : name;
        LOG("Mode: %s entered %s", who.c_str(), ModeUtil::Name(m));
        QueueNotice(who + " entered " + ModeUtil::Name(m), false);
    };
    int ps = Net::PrimarySlot();
    for (int k = 0; k < MAX_PLAYERS; ++k) {
        if (k == Net::SelfSlot()) continue;
        if (k == ps) look(t[k], Net::Stats().connected, Net::Latest(), Net::Stats().peerName);
        else look(t[k], Net::ExtraConnected(k), Net::ExtraLatest(k), Net::ExtraName(k));
    }
}

std::string Game::DebugResultsRestart() { return PressRestartOnResults() ? "Restart pressed on the results screen" : "no results screen up"; }

bool Game::InstallRestartSync() {
    InstallLoadHold();
    Net::OnRestart = [](uint32_t hash, uint32_t seq) {
        if (!g_coopLinked) return;
        int from = Net::PacketFrom();
        __try {
            int mode = 0;
            void* parms = CurrentParms(&mode);
            uint8_t pending = 0;
            Mem::Read(0x91CF28, pending);
            if (g_peerRestart.Repeat(from, seq)) return;                      // a repeat of one we already handled
            LOG("Race: the other player restarted (event %08X, ours %08X, mode %d, flow %d)", hash, EventHashOf(parms), mode, Game::GameFlowState());
            if (g_ownRestartAt && GetTickCount() - g_ownRestartAt < 2500) LOG("Race: ... we restarted at the same moment - nothing to do");
            if (hash && EventHashOf(parms) != hash) {
                g_peerRestart.Take(from, seq);                                  // its repeats are not logged again
                // the race we just left (results closed, back in free roam): their restart takes us back into it
                bool ownRestart = g_ownRestartAt && GetTickCount() - g_ownRestartAt < 2500;
                bool followingPeer = g_restartFromPeer && g_restartFromPeerAt && GetTickCount() - g_restartFromPeerAt < 5000;
                int leftCtx = 0;
                if (!parms && Game::GameFlowState() == 6 && g_left.Rejoin(hash, GetTickCount(), ownRestart, followingPeer, &leftCtx)) {
                    LOG("Race: the other player restarted %s, which we just left - joining it again (context %d)", g_leftEventId, leftCtx);
                    char id[40]; strcpy_s(id, g_leftEventId);
                    JoinPeerEvent(hash, id, leftCtx, from);
                    return;
                }
                LOG("Race: peer restarted a different event - ignored");
                return;
            }
            g_peerRestart.Take(from, seq);
            if (g_ownRestartAt && GetTickCount() - g_ownRestartAt < 2500) return;   // we both restarted at once
            if (g_peerRestart.JustRan(from, GetTickCount())) { LOG("Race: ... the same restart as another player's we just followed - nothing to do"); return; }
            if (Game::GameFlowState() != 6 || mode != 1 || pending) { LOG("Race: peer restarted, but we're not racing - ignored"); return; }
            {   // our race is over (finished, the results / winner's screen is up): the game's own restart from
                // there goes through that screen - an ERestartRace queued now crashed (0x4E7D40, null object)
                void* ri = RacerInfoOfLocal(); uint8_t fin = 0;
                if (ri) Mem::Read((uintptr_t)ri + 0x21, fin);
                // busted in this run (also when the other player's bust busted us): the race-over menu is up, and the
                // same ERestartRace would crash there - the player presses Restart on it
                if (fin || LocalBustedThisRun() || FEScreens::IsPushed("PostRace_Results.fng") || FEScreens::IsPushed("InGamePhotoMaster.fng")) {
                    if (PressRestartOnResults()) { for (RollUtil::PeerBack& o : g_peerBack) o.pressed = true; g_restartFromPeer = true; g_restartFromPeerAt = GetTickCount(); g_peerRestart.Ran(from, GetTickCount()); LOG("Race: peer restarted - pressing Restart on our results screen too"); }
                    else { LOG("Race: peer restarted, but our race is already over and no results screen is up - Restart there to join"); g_restartIgnoredNotice = true; g_restartNoticeFrom = from; }
                    return;
                }
            }
            // a player out of this run restarted (their losing screen's Restart): we restart with them, also while
            // we still race it
            if (PeerOutOfThisRun(from) && WeStillRace()) LOG("Race: %s restarted from their losing screen - we restart with them", from == Net::PrimarySlot() ? "the other player" : Net::SlotName(from));
            // the start hold freezes our grid (or the intro runs): an ERestartRace queued then crashed both
            // games (0x4E7D40, the intro's sound stream) - the peer is on its own new grid, our hold waits for it
            if (g_holding || g_roll.held || NisActive()) { LOG("Race: peer restarted while our grid is held / the intro runs - not restarted here"); return; }
            g_restartFromPeer = true; g_restartFromPeerAt = 0;
            if (!TriggerRestart()) { g_restartFromPeer = false; LOG("Race: restart failed"); return; }
            g_peerRestart.Ran(from, GetTickCount());
            LOG("Race: peer restarted the race - restarting here too");
        } __except (EXCEPTION_EXECUTE_HANDLER) { LOG("Race: exception restarting"); }
    };
    return true;
}
// Test command: restart the current race here (the restart is then sent to the peer as usual).
static const char* DebugRestartSafe() {
    __try {
        int mode = 0; CurrentParms(&mode);
        if (Game::GameFlowState() != 6 || mode != 1) return "not racing";
        if (LocalBustedThisRun()) return "busted - the race-over menu is up, use its Restart (a queued restart crashes there)";
        if (g_holding || g_roll.held || NisActive()) return "on the held grid / intro - a restart now crashes (0x4E7D40)";
        return TriggerRestart() ? "restarting the race" : "restart failed";
    } __except (EXCEPTION_EXECUTE_HANDLER) { return "exception"; }
}
std::string Game::DebugRestart() {
    if (!g_ok) return "game not recognised";
    return DebugRestartSafe();
}
uint32_t Game::CurrentEventHash() { return g_curEventHash; }

// The prologue. Profile: FEDatabase *0x91CF90, loaded flag byte +3, user profile +0x10: +0xAC bit 0 =
// career started, +0xB0 == 0x10 = prologue (the same checks DirectFreeRoam uses); racing a 16.x event
// counts as the prologue too. The prologue is a fixed chain of scripted events that each game loads by
// itself after the last one (no free roam in between). Without [Coop] Prologue, or with a partner whose
// build doesn't know it, co-op starts after the prologue (as before). With it, both games run their own
// chain and the start-together hold keeps them on the same step (prologueutil.h).
// Step = prologue events done (GRaceDatabase 0x5DCA70(eventHash, 2), the check boot.inl uses).
namespace {
    bool PrologueRaceDone(void* db, const char* id) {
        void* p = ((void*(__thiscall*)(void*, uint32_t))0x5FB710)(db, HashName(id));
        return p && ((bool(__thiscall*)(void*, uint32_t, int))0x5DCA70)(db, EventHashOf(p), 2);
    }
    Game::PrologueState g_prologue{ false, false, 0 };
    DWORD g_prologueAt = 0;
    void ReadPrologueRaw() {
        Game::PrologueState st{ false, false, 0 };
        uint8_t* fedb = nullptr; uint8_t* up = nullptr; void* db = nullptr;
        if (Mem::Read(0x91CF90, fedb) && fedb && fedb[3] && Mem::Read((uintptr_t)fedb + 0x10, up) && up) {
            st.careerStarted = (up[0xAC] & 1) != 0;
            int mode = 0;
            const char* id = EventIdOf(CurrentParms(&mode));             // the last race stays set in free roam:
            st.inPrologue = st.careerStarted && (up[0xB0] == 0x10 || (mode == 1 && Prologue::IsPrologueEvent(id)));   // only racing one counts
            if (st.inPrologue && Mem::Read(0x91E004, db) && db)
                for (const char* e : Prologue::kEvents) if (PrologueRaceDone(db, e)) ++st.step;
        } else { st.careerStarted = true; st.noProfile = true; }          // no profile loaded yet: as before (no notices about it)
        if (st.careerStarted != g_prologue.careerStarted || st.inPrologue != g_prologue.inPrologue || st.step != g_prologue.step)
            LOG("Prologue: %s (career %s, prologue events done %d)", st.inPrologue ? "in the prologue" : "not in the prologue",
                st.careerStarted ? "started" : "not started", st.step);
        g_prologue = st;
    }
}
Game::PrologueState Game::PrologueNow() {
    if (!g_ok) return { true, false, 0 };
    DWORD now = GetTickCount();
    if (now - g_prologueAt > 500) {
        g_prologueAt = now;
        __try { ReadPrologueRaw(); } __except (EXCEPTION_EXECUTE_HANDLER) { g_prologue = { true, false, 0 }; }
    }
    return g_prologue;
}
static Prologue::Peer PeerPrologue(int k) {
    if (k >= 0 && k != Net::PrimarySlot() && (k == Net::SelfSlot() || !Net::ExtraConnected(k)))
        return Prologue::Decode(false, 0);   // nobody there: no state
    const Net::Snapshot& p = (k < 0 || k == Net::PrimarySlot()) ? Net::Latest() : Net::ExtraLatest(k);
    return Prologue::Decode(p.valid, p.s.prologue);
}
bool Game::CoopAllowed() {
    PrologueState st = PrologueNow();
    return st.careerStarted && (!st.inPrologue || g_cfg.coopPrologue);
}
void Game::SetCoopLinked(bool linked) { g_coopLinked = linked; }
