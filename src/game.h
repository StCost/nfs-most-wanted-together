#pragma once
#include "net.h"
#include <string>

// a test hook's switch in a per-frame path: the switch in dev builds, a constant false in release (compiled out)
#ifdef MWT_DEVTOOLS
#define DEV_ON(x) (x)
#else
#define DEV_ON(x) false
#endif

// Everything that touches speed.exe internals lives behind this interface.
namespace Game {
    bool Init();                 // verify exe version / addresses
    int  GameFlowState();        // 6 = in game (driving), -1 = unknown

    // Fill 'out' with the local player's car state. Returns false if no car (menus/loading).
    bool ReadLocalCar(CarState& out);

    // Drive the "ghost" car to the remote player's state. Called every frame while connected.
    // Returns a short status string for the overlay.
    std::string UpdateGhost(const Net::Snapshot& latest, const Net::Snapshot& prev, bool enabled);
    void UpdateExtras();   // the cars of the players beyond the partner (3+ players)

    // Called when the peer disconnects / ghost disabled, to give the car back to the game.
    void ReleaseGhost();

    std::string DebugInfo();     // extra lines for the overlay

    bool InstallVehicleFactoryHook(); // races: build one AI racer as the peer's car
    void OnFlow(int flow);            // call every frame with the game flow state
    bool ReadLocalCarInfo(CarInfo& out); // my car model + customization

    // Traffic sync (host sends its traffic, client mirrors it when near the host)
    bool InstallTrafficHooks();
    float SimTimeSec();           // game simulation clock (s)

    // Shared event start
    bool InstallEventSync();
    bool InstallMinimapHook();     // remote players get minimap icons
    bool InstallWorldMapHook();    // ...and a world map icon
    void EventTick(bool connected);
    const char* EventStatus();
    void CoopRulesTick(bool connected);
    void PauseRuleTick(bool connected);
    std::string ToggleAutopilot();
    bool ShowChyron(const char* title, const char* line2, const char* line3);
    // a small game icon left of a notice (the HUD message's own: takedowns, speed traps, split times)
    enum NoticeIcon { IconNone, IconCops, IconSpeedTrap, IconTimer };
    void QueueNotice(const std::string& text, bool warn, NoticeIcon icon = IconNone);   // centre of the screen, orange when warn (boot.inl)
    void StickyNotice(const char* text);  // a notice that stays up until StickyNotice(nullptr) (boot.inl)
    void VersionWarning(const std::string& text);   // "" or the version mismatch: kept up in the game's own UI (boot.inl)
    void NoticeTick();                  // shows the queued notices (every frame)   // the game's song-title banner with our text
    void ChyronTick();                  // keeps our banner up for [UI] NoticeSeconds (every frame)
    bool CoopAllowed();                 // this career may play co-op now (career started; the prologue only with [Coop] Prologue)
    struct PrologueState { bool careerStarted; bool inPrologue; int step; bool noProfile = false; };
    PrologueState PrologueNow();        // the prologue: in it?, prologue events done (cached, event.inl)
    bool InstallNoSlowMotion();
    bool InstallWeatherSync();
    bool InstallHorn();                 // [Coop] Horn (horn.inl)
    void HornTick(bool linked);         // our horn from the speedbreaker bind, the other players' from their states
    bool HornOn();                      // our horn sounds now (CarState::pad2[1])
    bool SpikeHeld();                   // a spike strip popped one of our tyres a moment ago (CarState::pad2[1] bit 1)
    std::string DebugHorn(const char* args);   // test: `horn [seconds] [sample]`
    std::string DebugHornTrace();       // test: `horntrace` toggles a log line per horn volume change
    std::string DebugHorns();           // test: sound cars' horn samples, bind state
#ifdef MWT_DEVTOOLS
    std::string DebugFollowSend();      // test 'followtest': send a Blacklist-pursuit follow from our spot
#endif
    void InstallFollow();               // [Coop] JoinBlacklistPursuits: come along to a Blacklist pursuit (off by default)
    void FollowTick(bool linked);          // [Coop] SyncWeather: the client shows the host's rain
    void WeatherTick(bool connected);         // [Coop] NoSlowMotion: everything in real time while connected                 // this profile may play co-op (career started, prologue done)
    void SetCoopLinked(bool linked);    // co-op features on/off this frame (connected and both allowed)
    uint8_t RaceStage();                // 0 none, 1 loading / intro, 2 on the grid
    bool StartedNow();                  // this event's race is on: past the start hold (the cars may drive)
    bool GridReadyNow();                // this event's intro is over (from its first frame, before the start hold)
    const char* StartStatus();          // "waiting for <name> to load..." while we hold the start
    uint32_t CurrentEventHash();        // event we are in, 0 = none
    std::string DebugRestart();
    std::string DebugRamSide();                 // test: beside the other player's moving car, drifting into it
    std::string DebugNoBust(bool on);           // test: "nobust on|off" - the bust meter stays empty
    std::string DebugCarBase(const char* args);   // test: 'carbase <2..20>|off' - the game's own car limit
    std::string DebugTrafGap(const char* args);   // test: 'trafgap <ms>' (host) - one traffic car not sent
    std::string DebugTrafWatch(bool on);          // test: 'trafwatch on|off' (client) - log copies the owner stopped sending
    std::string DebugRacers();                  // test: 'racers' - the race's racers here
    std::string DebugRamSpeed(const char* args);  // test: 'ramspeed <km/h>' - the speed of 'ram' / 'ram cop'
    std::string DebugCopWreck();                  // test: 'copwreck' - wreck the nearest of their cops here
    std::string DebugSideShove(bool on);        // test: "sideshove on|off" - the side-by-side push limit
    bool ResetBlinks();                        // our car is blinking after a reset (CarState::pad2[0] bit 1)
    std::string DebugReset();                   // test: reset our car onto the road, like the reset key
    std::string DebugRam(bool cop = false);   // test: hit the other player's car (cop: their nearest police car)
    std::string DebugPos();             // test: our position and speed
    std::string DebugStartTrace();      // test: log our car and the start hold every 0.25 s for 60 s
    std::string DebugLbRows(const char* args);     // test: 'lbrows <n>' - the race standings as if n racers | 'lbrows off'
    void CribTick(bool connected);                 // send our career stats to the others, keep theirs (cribpanel.inl)
    std::string DebugCrib(const char* args);       // test: 'crib stats' | 'crib dump <package.fng>' - the safehouse career panel
    std::string DebugPeerBar(const char* args);    // test: 'peerbar chase <-100..100> [players 1..7] | off | dump' - fixed strips
    std::string DebugOldRules(const char* args);   // test: 'oldrules 0|1' - 1.10.12 traffic hand-off / spawn rules
    std::string DebugTeleport(const char* args);   // test: 'tp x y z' puts our car there (2 m up, stopped)
    bool CloseInGameOverlays();         // PAD_BACK the top in-game FE overlay (pause, map, SMS, ...); true if one was / is still open
    std::string DebugNisSkip();         // test: press skip on the current cutscene
    std::string DebugStopOpponents();   // test: AI opponents stop driving (so a player wins)
    std::string DebugCash();            // test: career cash and whether the current event is won
    std::string DebugWatchLoad(const char* arg);  // test: "watchload <s>" - log the movie / NIS loading gates every second
    void LoadStateTick();
    void PursuitLoadFixTick();
    void BudgetTick();
    std::string ToggleHud();             // F1 ([UI] HideHudKey) / test command "hud": hide the minimap and the speedometer
    void HudTick();
    std::string DebugCineCams(bool on);
    void CinematicCamsRestore();          // the game's Jump Cams checks back (game exit, mod unload)
    std::string DebugHudScan();          // test: "hudscan" - every HUD object with its data, to find screen positions
    std::string DebugDrawWatch(bool on);   // test: "drawwatch on|off" - log cars that stop being drawn and come back
    std::string DebugFixedLists();       // test: "fixedlists" - every fixed-capacity table in the exe's data, capacity and fill                   // car budget summary (evicted / refused cars) every 30 s           // the final pursuit's 2-minute loading wait: clear the cop manager's timer
    uint32_t FeGameModeBits();                    // cFrontendDatabase +0x12C: 1 career, 2 challenge, 4 quick race
    bool QrOnCarScreen();                         // on the Quick Race car screen: the car there is our pick (qrcarutil.h)
    bool ReadQrCarInfo(CarInfo& out);             // the car our quick race is built with (model + parts)
    void ModeNoticeTick();                        // "<name> entered Quick Race" when another player's mode changes
    std::string DebugResultsRestart();            // test: "resultsrestart" - press Restart on the results / winner's screen
    std::string DebugFreeRoam();                  // test: "freeroam" - leave the front end (safe house) into career free roam
    std::string FEPad(const char* args);          // test: "fe left Dialog.fng" - a pad message to a front-end screen
    std::string FEAccept(const char* package);   // test: send PAD_ACCEPT to a front-end screen         // test: restart the current race
    void AutopilotTick();               // [Debug] AutoPilot: AI drives in free roam / races      // test key: the game's AI drives the local car   // no pause while connected + race restart sync
    bool InstallRestartSync();
    bool InstallStreamHook();
    void InstallBootPatches();          // call from DllMain (before the front end starts)
    void InstallExitWatch(bool plugins);   // why the game quit (exitwatch.inl): DllMain (false), and at the first frame (true: the other plugins too)
    void LogStack(const char* tag);     // the return addresses on the stack, as one log line
    void LogFault(const char* tag, void* exceptionPointers);   // an exception: its code, address (module+offset) and the stack at the fault
    void BootTick();                  // profile-load confirm / TestPressStart (dev builds)
    void PursuitResultTick();
    bool InstallNisHook();              // cutscene skip voting
    void NisTick(bool connected);
    uint32_t NisSceneHash();
    uint32_t NisVoteHash();
    // Story scenes outside events ([Coop] SyncStoryScenes, story.inl)
    uint32_t SceneHash();               // for the state packet: the story movie we watch, else NisSceneHash()
    void     RivalGateTick(bool linked);   // our Blacklist rival race waits for a partner who isn't ready (rivalgate.inl)
    uint8_t  RivalGatePad(bool allowed);   // CarState pad[1]: co-op allowed + our rival race open (rivalgateutil.h)
    uint8_t  CareerBin();               // career rival number (15 .. 1, 16 = prologue, 0 = no profile)
    bool InstallStoryHooks();           // skip voting on story movies
    void StoryTick(bool connected);     // the other player's story scene: wait / watch along
    bool StoryPauseWanted();            // the world must pause now (the co-op "no pause" rule steps aside)
    const char* StoryStatus();
    std::string DebugIcons();                  // test: log the minimap icons drawn in the next second (GPS target etc.)
    std::string DebugStory(const char* arg);   // test: "story" state / "story <movie>" play a movie here
    bool TakeRestartIgnoredNotice(std::string* who = nullptr);    // true once after the partner restarted while our race was over (who: another player's name, "" = the partner)
    void DragSteerTick();
    std::string DebugDragHandling(const char* a);   // test: "draghandling on|off|kick" - our car's drag handling, a spin test
    std::string DebugAutoSaveOption(int on);   // test command: the profile's own autosave option (-1 = read)               // [Race] FreeDragSteering: no lanes in drag races (dragsteer.inl)
    void AutoSaveTick();                // [Career] AutoSave: save after events, pursuits, milestones (autosave.inl)
    std::string DebugGround();                      // test: ground height / physics mode of our car and the AI cars
    std::string DebugRoadblock(const char* arg);    // test: build a roadblock now ("plain" / "spikes"), or "list"
    std::string DebugRivalGate(const char* arg);    // test: rival gate state; "force" gates as if the partner weren't ready, "auto" undoes it
    std::string DebugBodies();                      // test: every car's BODY part and render state (cars without a body)
    std::string DebugCareerBin(const char* arg);    // test: set the current Blacklist rival (test profiles only)
    bool InstallCatchUp();              // AI catch-up measured against the leading human
    bool InstallCoopWin();              // shared wins
    void CoopWinTick(bool connected, const Net::Snapshot& peer);
    uint8_t LocalFinishRank(void* localRacerInfo);
    void PlayerNameTick();              // our name = our career profile's alias (see profile.inl)
    void SetDataDir(const char* dir);   // scripts\ folder
    const char* NisStatus();
    std::string DebugStartEvent(const char* eventId);   // F7 test
    std::string DebugListEvents();   // test command 'events': log every event ID with race type / boss / preset car
    void TiresTick(uint32_t eventHash);   // tires.inl: flat tyres resent / put back when needed
    void TrafficTick(bool connected, const Net::Snapshot& peer);
    void OnRaceRestart();           // drop mirrored / leftover cops (vanilla unload can miss co-op copies)
    void PursuitTick(bool connected, const Net::Snapshot& peer);   // cops may chase the other player
    void LbRowsTick();              // the race standings' extra rows hidden when the game stops updating the list (lbrows.inl)
    void MarkerTick(bool linked);   // the partner marker over their car / at the screen edge (marker.inl)
    void InstallCarPoolSize();      // DllMain: a bigger car model pool with MaxCars > 20 (budget.inl)
    void InstallFastMemSize();      // DllMain: a bigger small-object arena (FastMem ran out: crash, budget.inl)
    void RoadblockTick(bool linked);   // police roadblocks the same in both games (roadblock.inl)
    int16_t LocalPursuitHeat();
    bool InstallPursuitHooks();                 // own pursuits: their cops on minimap / radar, their bust time
    void FillSharedPursuit(CarState& s);        // pursuitFlags / pursuitBar of our own pursuit for the state packet
    int  TrafficCount();          // mirror cars alive (the other player's cars shown here)
    int  TrafficSentCount();      // our cars in the last traffic packet sent
    bool TrafficSuppressed();     // client: own traffic switched off

    // Test: spawn a copy of the local car (same model + tuning) nearby / remove it.
    std::string DebugSpawnClone();
    std::string DebugKillClone();
    std::string DebugSpawnCop();   // F12 (TestKeys=1): spawn a patrol cop
    std::string DebugForcePursuit(int heat = 1); // test command 'pursuit [N]': the cops start a pursuit on us (heat N, 1..5)
    std::string DebugPuncture();   // test command 'puncture': pop one of our tyres like a spike strip (the spike notice)
    std::string DebugKillCops();   // test command 'uncop': remove every police car (lets a pursuit end in an escape)
    uint32_t LocalBlipColor();     // ARGB from local BASE_PAINT, or 0 to leave the game's colour
    uint32_t PeerBlipColor();      // ARGB from the friend's synced (or fake) record, or 0
    void RefreshBlipColors(bool force = false);   // re-read when the paint record changes (once a second; force: now)
#ifdef MWT_DEVTOOLS
    std::string DebugFakeFriend(); // test: spawn a purple-paint friend car + blip (no second PC)
    std::string DebugNosHeld();    // test 'nosheld': the autopilot holds nitrous all the time, also on an empty tank
#endif
}
