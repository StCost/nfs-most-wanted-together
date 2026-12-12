#include "config.h"
#include "togetherutil.h"
#include "hornutil.h"
#include <windows.h>
#include <cstdlib>

Config g_cfg;

static std::string ReadStr(const char* ini, const char* sec, const char* key, const char* def) {
    char buf[1024];
    GetPrivateProfileStringA(sec, key, def, buf, sizeof(buf), ini);
    return buf;
}

static int ReadInt(const char* ini, const char* sec, const char* key, int def) {
    std::string s = ReadStr(ini, sec, key, "");
    if (s.empty()) return def;
    return (int)strtol(s.c_str(), nullptr, 0); // accepts 0x77 or 119
}

void Config::Load(const char* ini) {
    std::string mode = ReadStr(ini, "Network", "Mode", "host");
    isHost       = _stricmp(mode.c_str(), "client") != 0;
    peerIp       = ReadStr(ini, "Network", "HostIP", "127.0.0.1");
    if (peerIp.size() > 63) peerIp.resize(63);   // a host name or IP; longer would overflow the status texts (sprintf_s aborts)
    clientIp     = ReadStr(ini, "Network", "ClientIP", "");
    port         = ReadInt(ini, "Network", "Port", 47555);
    sendRateHz   = ReadInt(ini, "Network", "SendRate", 60);
    maxPlayers   = ReadInt(ini, "Network", "MaxPlayers", 8);
    legacyName   = ReadStr(ini, "Player", "Name", "");      // (no longer written: the profile alias is the name)
    autoStartDelayMs    = ReadInt(ini, "AutoStart", "DelayMs", 2500);
    autoStartIntervalMs = ReadInt(ini, "AutoStart", "IntervalMs", 1500);
    autoStartSequence   = ReadStr(ini, "AutoStart", "Sequence", "@WS_MW_LS_Splash.fng,ENTER,@MC_Main.fng,ENTER,@MainMenu.fng,ENTER,@MainMenu_Sub.fng,ENTER,WAIT,WAIT,WAIT,WAIT,ENTER,@Dialog.fng,LEFT,ENTER");
#ifdef MWT_DEVTOOLS
    autoStart = ReadInt(ini, "AutoStart", "Enabled", 0) != 0;
#else
    autoStart = false;   // release ignores [AutoStart] even if a leftover ini still has it
#endif
    hideCursor   = ReadInt(ini, "Window", "HideCursor", 1) != 0;
    showOverlay  = ReadInt(ini, "Debug", "Overlay", 0) != 0;
    testKeys     = ReadInt(ini, "Debug", "TestKeys", 0) != 0;
#ifdef MWT_DEVTOOLS
    testSkipIntro  = ReadInt(ini, "Debug", "TestSkipIntro", 0) != 0;
    testPressStart = ReadInt(ini, "Debug", "TestPressStart", 0) != 0;
#endif
    noSpeedbreaker = ReadInt(ini, "Coop", "NoSpeedbreaker", 1) != 0;
    horn = ReadInt(ini, "Coop", "Horn", 1) != 0;
    hornSound = ReadInt(ini, "Coop", "HornSound", -1);
    if (hornSound < -1 || hornSound > 50) hornSound = -1;
    hornAttackMs = Horn::ClampEnvelopeMs(ReadInt(ini, "Coop", "HornAttackMs", Horn::ATTACK_MS), Horn::ATTACK_MS);
    hornReleaseMs = Horn::ClampEnvelopeMs(ReadInt(ini, "Coop", "HornReleaseMs", Horn::RELEASE_MS), Horn::RELEASE_MS);
    hornPositional = ReadInt(ini, "Coop", "HornPositional", 1) != 0;
    noPause = ReadInt(ini, "Coop", "NoPause", 1) != 0;
    runInBackground = ReadInt(ini, "Coop", "RunInBackground", 1) != 0;
#ifdef MWT_DEVTOOLS
    autoPilot = ReadInt(ini, "Debug", "AutoPilot", 0) != 0;
    autoPilotNos = ReadInt(ini, "Debug", "AutoPilotNos", 1) != 0;
#else
    autoPilot = false;           // release ignores [Debug] AutoPilot
    autoPilotNos = ReadInt(ini, "Debug", "AutoPilotNos", 1) != 0;
#endif
    syncControls = ReadInt(ini, "Ghost", "SyncControls", 1) != 0;
    syncDamage = ReadInt(ini, "Ghost", "SyncDamage", 1) != 0;
    perf = ReadInt(ini, "Debug", "Perf", 0) != 0;
    bootTrace = ReadInt(ini, "Debug", "BootTrace", 0) != 0;
    sharedWins = ReadInt(ini, "Career", "SharedWins", 1) != 0;
    autoSave = ReadInt(ini, "Career", "AutoSave", 1) != 0;
    freeDragSteering = ReadInt(ini, "Race", "FreeDragSteering", 1) != 0;
    startTogether = ReadInt(ini, "Coop", "StartTogether", 1) != 0;
    separateGridSlots = ReadInt(ini, "Coop", "SeparateGridSlots", 1) != 0;
    maxCars = ReadInt(ini, "Traffic", "MaxCars", 64);
    // 64 at most: past ~64 cars in the world the game builds no more (PVehicle construction returns nothing - another
    // pool of the game, not looked into; it fails cleanly). Up to there the lists and the ride slots grow (budget.inl)
    if (maxCars < 20) maxCars = 20; if (maxCars > 64) maxCars = 64;
    coopPrologue = ReadInt(ini, "Coop", "Prologue", 1) != 0;
    catchUpLeader = ReadInt(ini, "Coop", "CatchUpLeader", 1) != 0;
    bossHelper = ReadInt(ini, "Coop", "BossHelper", 1) != 0;
    fixedOpponents = ReadInt(ini, "Coop", "FixedOpponents", 1) != 0;
#ifdef MWT_DEVTOOLS
    bossHelperSolo = ReadInt(ini, "Debug", "BossHelperSolo", 0) != 0;
#else
    bossHelperSolo = false;
#endif
    noSlowMotion = ReadInt(ini, "Coop", "NoSlowMotion", 0) != 0;
    partnerInRivalRaces = ReadInt(ini, "Coop", "PartnerInRivalRaces", 1) != 0;
    syncWeather = ReadInt(ini, "Coop", "SyncWeather", 1) != 0;
    // (12 Dec, the user: a Blacklist pursuit takes only the player who starts it. Was FollowToPursuits, default 1:
    //  that key is ignored now, so installs whose ini still has it =1 don't keep being pulled along)
    followToPursuits = ReadInt(ini, "Coop", "JoinBlacklistPursuits", 0) != 0;
    syncStoryScenes = ReadInt(ini, "Coop", "SyncStoryScenes", 1);
    if (syncStoryScenes < 0 || syncStoryScenes > 2) syncStoryScenes = 1;
#ifdef MWT_DEVTOOLS
    readyDelayMs = ReadInt(ini, "Debug", "ReadyDelayMs", 0);
#else
    readyDelayMs = 0;
#endif
#ifdef MWT_DEVTOOLS
    startInBackground = ReadInt(ini, "Window", "StartInBackground", 0) != 0;
#else
    startInBackground = false;   // release ignores [Window] StartInBackground
#endif
    gameNotices = ReadInt(ini, "UI", "GameNotices", 1) != 0;
    hideHudKey = ReadInt(ini, "UI", "HideHudKey", 0x70);
    friendMarker = ReadInt(ini, "UI", "FriendMarker", 1) != 0;
    nameTags = ReadInt(ini, "UI", "NameTags", 1) != 0;
    noticeSeconds = ReadInt(ini, "UI", "NoticeSeconds", 10);
    if (noticeSeconds < 2) noticeSeconds = 2;
    if (noticeSeconds > 60) noticeSeconds = 60;
    gamepadHotplug = ReadInt(ini, "Input", "GamepadHotplug", 1) != 0;
    keepPadBindings = ReadInt(ini, "Input", "KeepPadBindings", 1) != 0;
    lastProfile = ReadStr(ini, "Start", "LastProfile", "");
    playerName = TogetherUtil::PlayerName("", lastProfile, legacyName);
    iniFile = ini ? ini : "";
#ifdef MWT_DEVTOOLS
    skipLoadComplete = ReadInt(ini, "Start", "SkipLoadComplete", 0) != 0;
#else
    skipLoadComplete = false;   // release ignores [Start] SkipLoadComplete
#endif
    streamAroundPeer = ReadInt(ini, "Coop", "StreamAroundPeer", 1) != 0;
    autoStartTarget = ReadStr(ini, "AutoStart", "Target", "freeroam");
    testEvent    = ReadStr(ini, "Debug", "TestEvent", "15.1.1");
    trafficSync  = ReadInt(ini, "Traffic", "Sync", 1) != 0;
    trafficMirrorClass = ReadInt(ini, "Traffic", "MirrorClass", 4);
    trafficSharedInRaces = ReadInt(ini, "Traffic", "SharedInRaces", 1) != 0;
    trafficSmoothHandover = ReadInt(ini, "Traffic", "SmoothHandover", 1) != 0;
    trafficNoSpawnNearPlayers = ReadInt(ini, "Traffic", "NoSpawnNearPlayers", 1) != 0;
    toggleKey    = ReadInt(ini, "Debug", "ToggleKey", 0x77);
#ifdef MWT_DEVTOOLS
    netDelayMs = ReadInt(ini, "Debug", "NetDelayMs", 0);
    netJitterMs = ReadInt(ini, "Debug", "NetJitterMs", 0);
    netLossPercent = ReadInt(ini, "Debug", "NetLossPercent", 0);
    netDuplicatePercent = ReadInt(ini, "Debug", "NetDuplicatePercent", 0);
    netReorderPercent = ReadInt(ini, "Debug", "NetReorderPercent", 0);
    if (netDelayMs < 0) netDelayMs = 0;
    if (netDelayMs > 2000) netDelayMs = 2000;
    if (netJitterMs < 0) netJitterMs = 0;
    if (netJitterMs > 1000) netJitterMs = 1000;
    if (netLossPercent < 0) netLossPercent = 0;
    if (netLossPercent > 100) netLossPercent = 100;
    if (netDuplicatePercent < 0) netDuplicatePercent = 0;
    if (netDuplicatePercent > 100) netDuplicatePercent = 100;
    if (netReorderPercent < 0) netReorderPercent = 0;
    if (netReorderPercent > 100) netReorderPercent = 100;
#else
    netDelayMs = netJitterMs = netLossPercent = netDuplicatePercent = netReorderPercent = 0;
#endif
    ghostEnabled = ReadInt(ini, "Ghost", "Enabled", 1) != 0;
    interpDelayMs= ReadInt(ini, "Ghost", "InterpDelayMs", 100);
    ghostCollisions = ReadInt(ini, "Ghost", "Collisions", 1) != 0;
    if (sendRateHz < 1) sendRateHz = 1;
    if (sendRateHz > 120) sendRateHz = 120;
    if (maxPlayers < 2) maxPlayers = 2;
    if (maxPlayers > 8) maxPlayers = 8;
    if (port < 1 || port > 65535) port = 47555;        // would wrap when cast to a 16-bit port
    if (interpDelayMs < 0) interpDelayMs = 0;          // negative = showing the future (all extrapolation)
    if (interpDelayMs > 1000) interpDelayMs = 1000;
}
