#pragma once
#include <string>

struct Config {
    bool        isHost = true;        // [Network] Mode = host | client
    std::string peerIp = "127.0.0.1"; // [Network] HostIP (client only)
    std::string clientIp;             // [Network] ClientIP (host only, optional): send to the client too,
                                      // so firewalls on both sides see the traffic as a reply
    int         port = 47555;         // [Network] Port (both sides bind it)
    int         sendRateHz = 60;      // [Network] SendRate
    int         maxPlayers = 8;       // [Network] MaxPlayers (host): 2..8 players counting the host
    std::string playerName = "Player";// the name we go by: our career profile's alias (TogetherUtil::PlayerName)
    std::string legacyName;           // [Player] Name of an older ini: only a stand-in before any profile is known
    bool        autoStart = false;     // [AutoStart] Enabled - dev builds only; release ignores this section
    int         autoStartDelayMs = 2500;   // [AutoStart] DelayMs - wait in the menu before the first press
    int         autoStartIntervalMs = 1500;// [AutoStart] IntervalMs - between presses
    std::string autoStartSequence = "@WS_MW_LS_Splash.fng,ENTER,@MC_Main.fng,ENTER,@MainMenu.fng,ENTER,@MainMenu_Sub.fng,ENTER,WAIT,WAIT,WAIT,WAIT,ENTER,@Dialog.fng,LEFT,ENTER"; // [AutoStart] Sequence
    bool        hideCursor = true;    // [Window] HideCursor - hide the Windows arrow over the game
    bool        showOverlay = true;   // [Debug] Overlay
    bool        testKeys = false;
#ifdef MWT_DEVTOOLS
    bool        testSkipIntro = false;   // [Debug] TestSkipIntro - skip EA/PSA/attract (dev builds only)
    bool        testPressStart = false;  // [Debug] TestPressStart - press START on the title screen
#endif
    bool        noSpeedbreaker = true;   // [Coop] NoSpeedbreaker
    bool        horn = true;             // [Coop] Horn - in co-op the speedbreaker bind sounds the horn, heard by the others
    int         hornSound = -1;          // [Coop] HornSound - the horn sample 0..50; -1 = a traffic car's horn
    int         hornAttackMs = 30;       // [Coop] HornAttackMs - the horn fades in over this long (0 = instant)
    int         hornReleaseMs = 150;     // [Coop] HornReleaseMs - and fades out over this long after letting go
    bool        hornPositional = true; // [Coop] HornPositional - the other players' horns come from where their car is (direction), not only quieter with distance
    bool        noPause = true;          // [Coop] NoPause - the world keeps running while a pause menu / map is open (connected only)
    bool        streamAroundPeer = true; // [Coop] StreamAroundPeer - load the world around the other player (full physics there)
    bool        skipLoadComplete = false; // [Start] SkipLoadComplete - dev only: confirm the profile load screen
    std::string lastProfile;             // [Start] LastProfile - written by the mod: the profile loaded last
    std::string iniFile;                 // the ini this was loaded from (the mod writes LastProfile there)
    bool        gameNotices = true;       // [UI] GameNotices - notices in the game's message line (centre of the screen; banner in cutscenes / menus)
    int         hideHudKey = 0x70;       /* VK_F1 */      // [UI] HideHudKey - hides the minimap (with heat) and the speedometer; 0 = off
    bool        friendMarker = true;      // [UI] FriendMarker - a chevron in the partner's car colour over their car (at the screen edge when off screen)
    bool        freeDragSteering = true;  // [Race] FreeDragSteering - drag races steer freely instead of the lanes
    bool        autoSave = true;          // [Career] AutoSave - save the career after races, milestones, challenges and pursuits
    bool        nameTags = true;          // [UI] NameTags - each other player's 3-letter name tag on the chevron, the minimap blip and the pursuit bar
    int         noticeSeconds = 10;       // [UI] NoticeSeconds - how long a notice stays on screen (2..60)
    bool        gamepadHotplug = true;    // [Input] GamepadHotplug - pick up pads connected while the game runs
    bool        keepPadBindings = true;   // [Input] KeepPadBindings - starting without the pad keeps its bindings
    bool        startInBackground = false; // [Window] StartInBackground - dev only: return focus, boot muted in the background
    bool        syncWeather = true;
    bool        followToPursuits = false; // [Coop] JoinBlacklistPursuits - come along when the other player starts a Blacklist pursuit (off: only they go)      // [Coop] SyncWeather - the client shows the host's rain
    bool        noSlowMotion = false;    // [Coop] NoSlowMotion - 1: no slow-motion moments while connected (speed traps, finish, crash cams); 0 (default): as in the plain game
    bool        coopPrologue = true;     // [Coop] Prologue - co-op already in the prologue (both games run its chain, kept together at each start)
    bool        catchUpLeader = true;    // [Coop] CatchUpLeader - AI catch-up follows whichever player is ahead
    bool        partnerInRivalRaces = true; // [Coop] PartnerInRivalRaces - a rival race together has a racer slot for the other player (in the standings)
    bool        fixedOpponents = true;   // [Coop] FixedOpponents - every start of an event gets the same AI racers (names, cars, tuning)
    bool        bossHelper = true;       // [Coop] BossHelper - co-op Blacklist rival races get one more AI racer (normal AI)
    bool        bossHelperSolo = false;  // [Debug] BossHelperSolo - test: the extra rival-race racer also when not connected
    bool        startTogether = true;    // [Coop] StartTogether - hold the loading screen (and the grid) until the other player has loaded
    int         maxCars = 64;            // [Traffic] MaxCars - cars in the world (the game's 20 + room for the other player's copies), 20..64
    bool        separateGridSlots = true; // [Coop] SeparateGridSlots - client: move off the grid slot both games give their own player
    int         syncStoryScenes = 1;     // [Coop] SyncStoryScenes - 0 off, 1 the other game waits while one watches a story scene
                                         // (+ skip only when both voted), 2 also plays the same story movie there
    int         readyDelayMs = 0;        // [Debug] ReadyDelayMs - test: report "ready" this much later
    bool        sharedWins = true;       // [Career] SharedWins - a win by either player counts for both
    bool        bootTrace = false;       // [Debug] BootTrace - log memory-card / controller state changes while booting
    bool        perf = false;            // [Debug] Perf - log fps / frame times / mod cost every 5 s
    bool        autoPilot = false;       // [Debug] AutoPilot - the AI drives the local car in free roam and races (F5 toggles)
    bool        syncDamage = true;       // [Ghost] SyncDamage - show the other player's dents / broken lights
    bool        syncControls = true;     // [Ghost] SyncControls - show the other player's steering / lights / nitrous
    bool        autoPilotNos = true;     // [Debug] AutoPilotNos - the autopilot uses nitrous on straights
    bool        runInBackground = true;  // [Coop] RunInBackground - keep running when the window loses focus
    std::string autoStartTarget = "freeroam"; // [AutoStart] Target - freeroam | safehouse | race
    std::string testEvent = "15.1.1"; // [Debug] TestEvent - event F7 starts
    bool        trafficSync = true;   // [Traffic] Sync
    bool        trafficSharedInRaces = true; // [Traffic] SharedInRaces - in races the client's own traffic cars follow the host's
    bool        trafficSmoothHandover = true; // [Traffic] SmoothHandover - no cars vanish / pop in when the client enters or leaves the host's traffic
    bool        trafficNoSpawnNearPlayers = true; // [Traffic] NoSpawnNearPlayers - no new traffic / cops (or copies of the other
                                          // player's cars) appear right in front of a player, within ~60 m
    int         trafficMirrorClass = 4; // [Traffic] MirrorClass - driver class for mirror cars (4 = none, 6 = remote)     // [Debug] TestKeys - F10/F11 spawn/remove a test car
    int         toggleKey = 0x77;     // [Debug] ToggleKey (VK code, default F8)
    // [Debug] Net* - dev-only UDP simulator (delay / jitter / loss / duplicate / reorder).
    // Release builds leave these at 0 and ignore the ini keys.
    int         netDelayMs = 0;
    int         netJitterMs = 0;
    int         netLossPercent = 0;
    int         netDuplicatePercent = 0;
    int         netReorderPercent = 0;
    bool        ghostEnabled = true;  // [Ghost] Enabled
    int         interpDelayMs = 100;  // [Ghost] InterpDelayMs - show the remote car this far in the past
    bool        ghostCollisions = false; // [Ghost] Collisions

    void Load(const char* iniPath);
};

extern Config g_cfg;
