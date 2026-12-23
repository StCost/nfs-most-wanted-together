// NFS MW Together (MWT) for Need for Speed: Most Wanted (2005) v1.3: plugin entry, per-frame tick, test commands.

#include <winsock2.h>
#include <windows.h>
#include <string>
#include <cstdio>
#include "log.h"
#include "perf.h"
#include <vector>
#include <share.h>
#include "config.h"
#include "net.h"
#include "prologueutil.h"
#include "rivalgateutil.h"
#include "hornutil.h"
#include "modeutil.h"
#include "noticeutil.h"
#include "tickutil.h"
#include "exitutil.h"
#include "overlay.h"
#include "together.h"
#include "nativeui.h"
#include "logo.h"
#include "game.h"
#include "input.h"
#include "mem.h"


namespace {
    char     g_dir[MAX_PATH];
    bool     g_netOk = false;
    bool     g_netUsed = false;   // a session ran: the co-op ticks keep running after it stops, to clean up
    bool     g_gameOk = false;
    uint32_t g_lastOverlay = 0;
    bool     g_keyWasDown = false;
    bool     g_ghostKeyWasDown = false;
    bool     g_ghostOn = true;
    std::string g_spawnMsg;
    bool        g_bgBoot = false;             // booting without focus
    HWND        g_prevForeground = nullptr;   // the window that had focus when the game started
    bool        g_coopHere = true;            // this profile may play co-op (career started; prologue done, or [Coop] Prologue)
    bool        g_inPrologue = false;         // this career is in the prologue
    bool        g_careerStarted = true;       // this profile has started its career
bool        g_forceActive = false;        // test command "active 1": keep the game's application-active flag set (no focus taken)
int         g_prologueStep = 0;           // prologue events done (Prologue::MiaStep = on the way to Mia)
bool        g_noProfile = false;          // no profile loaded yet (title screen, main menu before it)
    const char* g_coopStatus = "";            // overlay line when co-op is off because of the prologue
    // A short notice for the player: in the game's own banner (the EA Trax chyron) when it can show one,
    // otherwise as a line in the corner (drawn by the overlay, also when the overlay is hidden).
    // The game's C++ runtime reports a fatal error (e.g. R6025 "pure virtual function call") in a box
    // with Abort / Retry / Ignore, none of which can save the game. Show one plain box instead.
    // speed.exe v1.3 has the VC7.1 static runtime: __crtMessageBoxA (0x7DE140) loads MessageBoxA with
    // GetProcAddress the first time it is needed and keeps it in a static (0x9BAEDC, .data, 0 until
    // then): "cmp dword ptr [0x9BAEDC], 0" at 0x7DE154, "call dword ptr [0x9BAEDC]" at 0x7DE2A4
    // (found from the push of the "MessageBoxA" string at 0x7DE175). Storing our function there sends
    // the runtime's box to us; nothing in user32 or in the game's code is changed.
    bool IsRuntimeError(const char* text, const char* caption) {
        auto has = [](const char* s, const char* w) { return s && strstr(s, w) != nullptr; };
        return has(caption, "Visual C++") || has(text, "Runtime Error") || has(text, "Debug Error") || has(text, "R6025") || has(text, "R6016");
    }
    int WINAPI hk_MessageBoxA(HWND h, LPCSTR text, LPCSTR caption, UINT type) {
        if (IsRuntimeError(text, caption)) {
            // no heap here (static buffers): the heap may be what broke
            static char one[1024], msg[1024];
            strncpy_s(one, text ? text : "", _TRUNCATE);
            for (char* p = one; *p; ++p) if (*p == '\r' || *p == '\n') *p = ' ';   // the whole message on one line (R60xx / abnormal termination)
            LOG("CRASH: the game's runtime stopped it: %s", one);
            Game::LogStack("CRASH: runtime error from");
            Net::SendBye();
            const char* r = text ? strstr(text, "R60") : nullptr;
            _snprintf_s(msg, _TRUNCATE, "Need for Speed: Most Wanted crashed.\n\n%s%sPlease send scripts\\MWTogether.log from the game folder to the mod's authors.",
                        text ? (r ? r : text) : "", text ? "\n\n" : "");
            MessageBoxExA(nullptr, msg, "NFS MW Together", MB_OK | MB_ICONERROR | MB_TOPMOST, 0);
            TerminateProcess(GetCurrentProcess(), 3);
        }
        return MessageBoxExA(h, text, caption, type, 0);
    }
    void InstallCrashDialog() {
        static const uint8_t cmpSlot[7] = { 0x83, 0x3D, 0xDC, 0xAE, 0x9B, 0x00, 0x00 };   // cmp dword ptr [0x9BAEDC], 0
        static const uint8_t callSlot[6] = { 0xFF, 0x15, 0xDC, 0xAE, 0x9B, 0x00 };        // call dword ptr [0x9BAEDC]
        uint8_t a[7], b[6]; void* cur = nullptr;
        if (!Mem::SafeRead((const void*)0x7DE154, a, 7) || memcmp(a, cmpSlot, 7) || !Mem::SafeRead((const void*)0x7DE2A4, b, 6) || memcmp(b, callSlot, 6)) {
            LOG("Crash dialog: runtime message box not found (unexpected bytes) - left as is"); return;
        }
        if (!Mem::Read(0x9BAEDC, cur) || cur) { LOG("Crash dialog: runtime message box already set (%p) - left as is", cur); return; }
        void* hk = (void*)&hk_MessageBoxA;
        if (Mem::Write(0x9BAEDC, hk)) LOG("Crash dialog: plain error box installed");
    }
    // A notice for the player: in the centre of the screen, green, or orange for a problem (Game::QueueNotice)
    void Toast(const std::string& s, bool warn = false, Game::NoticeIcon icon = Game::IconNone) {
        if (g_gameOk) Game::QueueNotice(s, warn, icon);
        LOG("Notice: %s%s", warn ? "(warning) " : "", s.c_str());
    }

    const char* FlowName(int s) {
        switch (s) {
        case 6:  return "in game";
        case 3:  return "front end";
        case -1: return "unknown";
        default: return "loading/other";
        }
    }

    void OnFrame(IDirect3DDevice9*) {
        static bool firstFrame = true;
        if (firstFrame) {
            firstFrame = false;
            LOG("First frame rendered");
            g_gameOk = Game::Init();
            Game::InstallExitWatch(true);  // again, now with the other plugins in the game folder
            // Host / Join and the Together settings in the game's own menus (all patches checked first;
            // if they can't be made, the overlay page is the way in)
            Together::SetNativeMenus(g_gameOk && NativeUI::Install());
            if (Together::NetAtStart()) { g_netOk = Net::Init(); Together::NetworkResult(g_netOk); }
            else LOG("Net: waiting for Host / Join in the main menu");
        }
        // the in-game settings page saved a new name / colour / mode / address / port: reconnect (first thing in
        // the frame, before anything talks to the network)
        if (Together::TakeNetworkChange()) {
            g_netOk = Net::Restart();
            Together::NetworkResult(g_netOk);   // a failed start must not look like a running session
        }
        if (Together::TakeNetworkStop()) {
            // as if the others left: the ticks below see "not connected" and clean up
            if (g_netOk) { Net::SendBye(); Net::Stop(); g_netOk = false; }
            LOG("Net: session stopped from the Together menu");
        }
        // [Window] StartInBackground: once the game window exists, hand the focus back to the window
        // that had it before launch, and tell the game it's inactive (it mutes itself, like alt-tab).
        static int bgFrames = 0;
        if (g_cfg.startInBackground && bgFrames >= 0 && ++bgFrames > 3) {
            HWND gw = Overlay::GameWindow();
            if (gw) {
                bgFrames = -1;
                if (g_prevForeground && g_prevForeground != gw && IsWindow(g_prevForeground)) SetForegroundWindow(g_prevForeground);
                g_bgBoot = true;
                LOG("Window: started in the background (focus returned)");
            }
        }
        // While it boots in the background, keep the game's "application active" flag (0x982BEC) set
        // so its input polling and boot flow keep running (the profile screen is confirmed in boot.inl). Once in the world, tell it
        // that it's inactive (it mutes itself, like after alt-tab).
        if (g_bgBoot) {
            HWND gw = Overlay::GameWindow();
            if (GetForegroundWindow() == gw) g_bgBoot = false;            // the player clicked the game
            else if (Game::GameFlowState() == 6) {
                g_bgBoot = false;
                PostMessageA(gw, WM_ACTIVATE, WA_INACTIVE, 0);
                PostMessageA(gw, WM_ACTIVATEAPP, FALSE, 0);
                LOG("Window: in the world - muted until clicked");
            } else { int one = 1; Mem::Write(0x982BEC, one); }
        }

        if (g_forceActive) { int one = 1; Mem::Write(0x982BEC, one); }   // test command "active 1": the game runs as if focused
        Perf::FrameStart();
        if (g_gameOk) { Game::LoadStateTick(); Game::PursuitLoadFixTick(); Game::BudgetTick(); Game::HudTick(); }
        { Perf::Scope perfMenus(Perf::Menus);
        static int lastFlow = -2;
        int flowNow = Game::GameFlowState();
        Input::Tick();
        FEScreens::Tick();
        NativeUI::Tick();
        if (g_gameOk) Logo::Tick(g_dir);
        Together::Tick(flowNow);
        const bool hold = Together::HoldStart();    // the page is open: AutoStart waits
        const bool atMenu = Together::WaitAtMenu(); // Host / Join not picked yet: AutoStart stops at the main menu
        if (g_gameOk && !hold) Game::BootTick();
        if (g_gameOk) Game::PursuitResultTick();
        if (g_gameOk) Pad::Tick(flowNow);
        if (g_gameOk) Game::ChyronTick();
        // AutoStart (dev builds only): press keys through the title and menus. Release ignores it.
#ifdef MWT_DEVTOOLS
        if (!hold && !atMenu) AutoStart::Tick(flowNow);
#endif
        if (g_gameOk) Game::OnFlow(flowNow);

        // Tell the peer which car (model + tuning) I'm driving; Net resends on change / every 2 s.
        static uint32_t lastCarRead = 0;
        if (g_netOk && g_gameOk && GetTickCount() - lastCarRead > 1000) {
            lastCarRead = GetTickCount();
            CarInfo ci;
            if (Game::ReadLocalCarInfo(ci)) Net::SetLocalCar(ci);
            else if (Game::QrOnCarScreen() && Game::ReadQrCarInfo(ci)) Net::SetLocalCar(ci);   // the car we look at there
        }
        if (g_gameOk) Game::RefreshBlipColors();
        if (g_gameOk && g_netOk) Game::ModeNoticeTick();
        if (flowNow != lastFlow) {
            LOG("Game flow state %d -> %d (%s)", lastFlow, flowNow, FlowName(flowNow));
            lastFlow = flowNow;
        }

        }
        // Hotkeys: F8 overlay, F1 hide HUD (only while the game window is focused).
        // Hotkeys use the hooked DirectInput keyboard, so the release IAT has no async key import.
        bool down = Input::KeyDown(g_cfg.toggleKey);
        if (down && !g_keyWasDown) {
            Overlay::SetVisible(!Overlay::IsVisible());
            // remember it for the next launch
            WritePrivateProfileStringA("Debug", "Overlay", Overlay::IsVisible() ? "1" : "0", (std::string(g_dir) + "MWTogether.ini").c_str());
        }
        g_keyWasDown = down;
        {   // [UI] HideHudKey (F1): hide / show the minimap and the speedometer
            static bool hudWas = false;
            bool hd = g_cfg.hideHudKey && Input::KeyDown(g_cfg.hideHudKey);
            if (g_gameOk && hd && !hudWas) g_spawnMsg = Game::ToggleHud();
            hudWas = hd;
        }
#ifdef MWT_DEVTOOLS   // test keys ([Debug] TestKeys=1): only in dev builds
        bool gdown = (g_cfg.testKeys && Input::KeyDown(VK_F9));   // test key only: players hid each other by accident
        if (gdown && !g_ghostKeyWasDown) {
            g_ghostOn = !g_ghostOn;
            if (!g_ghostOn) Game::ReleaseGhost();
            LOG("Ghost %s", g_ghostOn ? "ON" : "OFF");
        }
        g_ghostKeyWasDown = gdown;

        // Debug: F10 spawn a clone of my car, F11 remove it
        static bool f10 = false, f11 = false;
        bool d10 = (g_cfg.testKeys && Input::KeyDown(VK_F10)), d11 = (g_cfg.testKeys && Input::KeyDown(VK_F11));
        if (g_cfg.testKeys && d10 && !f10) g_spawnMsg = Game::DebugSpawnClone();
        if (g_cfg.testKeys && d11 && !f11) g_spawnMsg = Game::DebugKillClone();
        static bool f7 = false;
        bool d7 = (g_cfg.testKeys && Input::KeyDown(VK_F7));
        if (g_cfg.testKeys && d7 && !f7) g_spawnMsg = Game::DebugStartEvent(g_cfg.testEvent.c_str());
        f7 = d7;
        static bool f5 = false;
        bool d5 = (g_cfg.testKeys && Input::KeyDown(VK_F5));
        if (g_cfg.testKeys && d5 && !f5 && Overlay::GameWindow() == GetForegroundWindow()) g_spawnMsg = Game::ToggleAutopilot();
        f5 = d5;
        static bool f12 = false;
        bool d12 = (g_cfg.testKeys && Input::KeyDown(VK_F12));
        if (g_cfg.testKeys && d12 && !f12) g_spawnMsg = Game::DebugSpawnCop();
        f12 = d12;
        f10 = d10; f11 = d11;
#endif

#ifdef MWT_DEVTOOLS   // test commands: only in dev builds (build.bat without MWT_RELEASE)
        // Test commands ([Debug] TestKeys=1): one command per line in scripts\MWTogether.cmd, the file is
        // deleted once read. Lets tests drive the game while it runs in the background.
        //   event <id> | events | restart | autopilot | cop | uncop | pursuit | clone | unclone | notice <text> | shot <file> | accept <package>
        //   | skipnis | story | story <movie> | rivalgate [force|auto]
        //   | roadblock [plain|spikes|list]
        static DWORD lastCmdCheck = 0;
        if (g_cfg.testKeys && g_gameOk && GetTickCount() - lastCmdCheck >= 500) {
            lastCmdCheck = GetTickCount();
            std::string cmdPath = std::string(g_dir) + "MWTogether.cmd";
            if (FILE* cf = _fsopen(cmdPath.c_str(), "r", _SH_DENYNO)) {
                char line[512];                 // long enough for a "shot <full path>"
                std::vector<std::string> cmds;
                while (fgets(line, sizeof(line), cf)) {
                    std::string s = line;
                    if (s.empty() || (s.back() != '\n' && !feof(cf))) {     // longer than the buffer: skip the whole line
                        int ch; while ((ch = fgetc(cf)) != EOF && ch != '\n') {}
                        LOG("Command: line too long - ignored");
                        continue;
                    }
                    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
                    if (!s.empty()) cmds.push_back(s);
                }
                fclose(cf);
                DeleteFileA(cmdPath.c_str());
                for (const std::string& c : cmds) {
                    std::string r;
                    if (c.rfind("event ", 0) == 0) r = Game::DebugStartEvent(c.substr(6).c_str());
                    else if (c == "event") r = Game::DebugStartEvent(g_cfg.testEvent.c_str());
                    else if (c == "events") r = Game::DebugListEvents();
                    else if (c == "restart") r = Game::DebugRestart();
                    else if (c == "horn" || c.rfind("horn ", 0) == 0) r = Game::DebugHorn(c.size() > 5 ? c.c_str() + 5 : "");
                    else if (c == "horns") r = Game::DebugHorns();
                    else if (c == "horntrace") r = Game::DebugHornTrace();
                    else if (c == "followtest") r = Game::DebugFollowSend();
                    else if (c == "autopilot") r = Game::ToggleAutopilot();
                    else if (c == "cop") r = Game::DebugSpawnCop();
                    else if (c == "uncop") r = Game::DebugKillCops();
                    else if (c == "puncture") r = Game::DebugPuncture();
                    else if (c == "ram") r = Game::DebugRam();
                    else if (c == "reset") r = Game::DebugReset();
                    else if (c == "ram cop") r = Game::DebugRam(true);
                    else if (c == "ram side") r = Game::DebugRamSide();
                    else if (c == "nobust on" || c == "nobust off") r = Game::DebugNoBust(c == "nobust on");
                    else if (c.rfind("carbase", 0) == 0) r = Game::DebugCarBase(c.size() > 8 ? c.c_str() + 8 : nullptr);
                    else if (c.rfind("trafgap", 0) == 0) r = Game::DebugTrafGap(c.size() > 8 ? c.c_str() + 8 : nullptr);
                    else if (c == "trafwatch on" || c == "trafwatch off") r = Game::DebugTrafWatch(c == "trafwatch on");
                    else if (c == "racers") r = Game::DebugRacers();
                    else if (c == "cinecams on" || c == "cinecams off") r = Game::DebugCineCams(c == "cinecams on");
                    else if (c.rfind("ramspeed", 0) == 0) r = Game::DebugRamSpeed(c.size() > 9 ? c.c_str() + 9 : nullptr);
                    else if (c == "copwreck") r = Game::DebugCopWreck();
                    else if (c == "sideshove on" || c == "sideshove off") r = Game::DebugSideShove(c == "sideshove on");
                    else if (c.rfind("draghandling ", 0) == 0) r = Game::DebugDragHandling(c.c_str() + 13);
                    else if (c == "neterr") { r = "neterr: error '"; r += Net::LastError(); r += "' | mismatch '"; r += Net::VersionMismatch(); r += "'"; }
                    else if (c == "pos") r = Game::DebugPos();
                    else if (c == "starttrace") r = Game::DebugStartTrace();
                    else if (c == "icons") r = Game::DebugIcons();
                    else if (c == "key enter") { Input::TapBackground(0x1C); r = "enter pressed (background)"; }
                    else if (c == "key esc") { Input::TapBackground(0x01); r = "escape pressed (background)"; }
                    else if (c.rfind("keyhold 0x", 0) == 0) {   // keyhold 0xNN <ms>: held that long (look-back)
                        char* e = nullptr; unsigned char k = (unsigned char)strtoul(c.c_str() + 8, &e, 16);
                        unsigned ms = e ? (unsigned)strtoul(e, nullptr, 10) : 0;
                        Input::TapBackground(k, ms ? ms : 120); r = "key held (background)";
                    }
                    else if (c.rfind("key 0x", 0) == 0) { Input::TapBackground((unsigned char)strtoul(c.c_str() + 4, nullptr, 16)); r = "key pressed (background)"; }
                    else if (c.rfind("together ", 0) == 0) r = Together::DebugCommand(c.substr(9));
                    else if (c.rfind("native ", 0) == 0) r = NativeUI::DebugCommand(c.substr(7));
                    else if (c.rfind("lbrows", 0) == 0) r = Game::DebugLbRows(c.size() > 7 ? c.substr(7).c_str() : "");
                    else if (c.rfind("crib", 0) == 0) r = Game::DebugCrib(c.size() > 5 ? c.substr(5).c_str() : "");
                    else if (c.rfind("peerbar", 0) == 0) r = Game::DebugPeerBar(c.size() > 8 ? c.substr(8).c_str() : "");
                    else if (c.rfind("oldrules", 0) == 0) r = Game::DebugOldRules(c.size() > 9 ? c.c_str() + 9 : "");
                    else if (c.rfind("tp ", 0) == 0) r = Game::DebugTeleport(c.substr(3).c_str());
                    else if (c == "skipnis") r = Game::DebugNisSkip();
                    else if (c == "story") r = Game::DebugStory("");
                    else if (c.rfind("story ", 0) == 0) r = Game::DebugStory(c.substr(6).c_str());
                    else if (c == "slowai") r = Game::DebugStopOpponents();
                    else if (c == "cash") r = Game::DebugCash();
                    else if (c.rfind("autosaveopt ", 0) == 0) r = Game::DebugAutoSaveOption(atoi(c.c_str() + 12));
                    else if (c == "ground") r = Game::DebugGround();
                    else if (c == "roadblock" || c.rfind("roadblock ", 0) == 0) r = Game::DebugRoadblock(c.size() > 10 ? c.substr(10).c_str() : "");
                    else if (c == "rivalgate" || c.rfind("rivalgate ", 0) == 0) r = Game::DebugRivalGate(c.size() > 10 ? c.substr(10).c_str() : "");
                    else if (c == "bodies") r = Game::DebugBodies();
                    else if (c.rfind("careerbin ", 0) == 0) r = Game::DebugCareerBin(c.substr(10).c_str());
                    else if (c == "pursuit") r = Game::DebugForcePursuit();
                    else if (c.rfind("pursuit ", 0) == 0) r = Game::DebugForcePursuit(atoi(c.c_str() + 8));
                    else if (c == "nosheld") r = Game::DebugNosHeld();
                    else if (c == "clone") r = Game::DebugSpawnClone();
                    else if (c == "unclone") r = Game::DebugKillClone();
                    else if (c.rfind("shot+ ", 0) == 0) { Overlay::Screenshot(c.substr(6), true); r = "screenshot with the overlay"; }
                    else if (c.rfind("shot ", 0) == 0) { Overlay::Screenshot(c.substr(5)); r = "screenshot"; }
                    else if (c.rfind("active ", 0) == 0) { g_forceActive = c.substr(7) == "1"; r = g_forceActive ? "application flag held active" : "application flag left to the game"; }
                    else if (c.rfind("watchload ", 0) == 0) r = Game::DebugWatchLoad(c.substr(10).c_str());
                    else if (c == "fixedlists") r = Game::DebugFixedLists();
                    else if (c == "drawwatch on" || c == "drawwatch off") r = Game::DebugDrawWatch(c == "drawwatch on");
                    else if (c == "stack") { Overlay::RequestStack(); r = "stack at the next frame"; }
                    else if (c == "screens") r = FEScreens::ListAll();
                    else if (c == "resultsrestart") r = Game::DebugResultsRestart();
                    else if (c == "hud") r = Game::ToggleHud();
                    else if (c == "hudscan") r = Game::DebugHudScan();
                    else if (c == "freeroam") r = Game::DebugFreeRoam();
        else if (c == "fakefriend") r = Game::DebugFakeFriend();
                    else if (c.rfind("fe ", 0) == 0) r = Game::FEPad(c.substr(3).c_str());
                    else if (c.rfind("accept ", 0) == 0) r = Game::FEAccept(c.substr(7).c_str());
                    else if (c.rfind("notice ", 0) == 0) { bool w = c.rfind("notice warn ", 0) == 0; Toast(c.substr(w ? 12 : 7), w); r = "notice queued"; }
                    else r = "unknown command";
                    LOG("Command '%s': %s", c.c_str(), r.c_str());
                    g_spawnMsg = r;
                }
            }
        }
#endif

        // --- networking ---
        static CarState local{};        // built at the send rate; the last one serves the frames between
        static bool haveLocal = false;
        if (!g_netOk) { local = CarState{}; haveLocal = false; }
        { Perf::Scope perfNet(Perf::Net);
        if (g_netOk) {
            Game::PlayerNameTick();
            Net::Poll();
            Net::Tick();

            g_coopHere = !g_gameOk || Game::CoopAllowed();
            Game::PrologueState pro = g_gameOk ? Game::PrologueNow() : Game::PrologueState{ true, false, 0 };
            Prologue::Peer peerPro = Prologue::Decode(Net::Latest().valid, Net::Latest().s.prologue);
            g_inPrologue = pro.inPrologue; g_careerStarted = pro.careerStarted; g_noProfile = pro.noProfile; g_prologueStep = pro.step;
            static double nextSend = 0;
            double nowMs = Net::NowMs();
            if (nowMs >= nextSend) {
                nextSend = (nowMs - nextSend > 100 ? nowMs : nextSend) + 1000.0 / g_cfg.sendRateHz;
                local = CarState{};
                local.gameFlowState = Game::GameFlowState();
                haveLocal = g_gameOk && Game::ReadLocalCar(local);
                local.hasCar = (haveLocal && g_coopHere) ? 1 : 0;   // in the prologue the other side shows nothing
                local.nisHash = g_gameOk ? Game::SceneHash() : 0;      // also during scenes without a car (cutscene or story movie)
                local.nisVote = g_gameOk ? Game::NisVoteHash() : 0;
                local.eventHash = g_gameOk ? Game::CurrentEventHash() : 0;
                local.pad[0] = g_gameOk ? Game::RaceStage() : 0;
                // co-op allowed here: past the prologue, or in it ([Coop] Prologue) towards a build that knows it
                // + whether our Blacklist rival's race is open (rivalgateutil.h; only with bit 0 set: older builds test != 0)
                local.pad[1] = g_gameOk ? Game::RivalGatePad(g_coopHere && Prologue::AllowedHere(pro.careerStarted, pro.inPrologue, g_cfg.coopPrologue, peerPro))
                                        : RivalGate::Encode(g_coopHere && Prologue::AllowedHere(pro.careerStarted, pro.inPrologue, g_cfg.coopPrologue, peerPro), false, false, 0);
                local.prologue = Prologue::Encode(pro.inPrologue, pro.step, pro.careerStarted, pro.noProfile);
                local.pad[2] = g_gameOk ? Game::CareerBin() : 0;      // career rival number (story scenes the other game may show)
                local.feMode = g_gameOk ? ModeUtil::FromFeBits(Game::FeGameModeBits()) : 0;   // Career / Challenge / Quick Race
                local.pad2[0] = (g_gameOk && Game::QrOnCarScreen()) ? 1 : 0;   // on our Quick Race car screen: the starter keeps our pick
                if (g_gameOk && Game::ResetBlinks()) local.pad2[0] |= 2;       // just reset onto the road: no collisions with us
                local.pad2[1] = (uint8_t)(((g_gameOk && Game::HornOn()) ? Horn::STATE_BIT : 0) |            // our horn sounds (hornutil.h)
                                          ((g_gameOk && Game::SpikeHeld()) ? Notice::SpikeStateBit : 0));   // a spike strip just popped our tyre (noticeutil.h)
                if (g_gameOk) Game::FillSharedPursuit(local);          // our own pursuit flags + bar for the others

                Net::SendState(local);
            }
        }

        }
        // --- ghost ---
        std::string ghostStatus = "off";
        const NetStats& st = Net::Stats();
        // Co-op only while both players are past the prologue (pad[1] = 1 from a peer that allows it;
        // a peer we have no state from yet counts as allowed).
        const Net::Snapshot& peerSnap = Net::Latest();
        bool peerAllowed = RivalGate::PeerAllowed(peerSnap.valid, peerSnap.s.pad[1]);   // bit 0 (the rest: rival gate)
        Prologue::Peer peerPro = Prologue::Decode(peerSnap.valid, peerSnap.s.prologue);
        bool phaseOk = Prologue::PhaseMatches(g_inPrologue, peerPro);      // both in the prologue, or both past it
        bool linked = st.connected && g_coopHere && peerAllowed && phaseOk;
        if (g_netOk) g_netUsed = true;
        const bool netTicks = g_netOk || g_netUsed;   // after Stop Host / Disconnect: run unlinked, like a peer that left
        if (g_gameOk) Game::SetCoopLinked(linked);
        if (g_gameOk) Game::RivalGateTick(linked);         // our Blacklist rival race waits for a partner who isn't ready
        {
            static bool toldHere = false, toldPeer = false;
            static bool toldOld = false;
            // nothing to say about the career parts while either game is still before its profile (title screen,
            // main menu): the first states there say "past the prologue" for a moment
            bool profilesKnown = !g_noProfile && !(peerSnap.valid && peerPro.noProfile);
            if (st.connected && !g_coopHere && !toldHere) {
                toldHere = true;
                if (!g_careerStarted && g_cfg.coopPrologue) { Toast("Start your career - co-op begins with its first race", false); LOG("Co-op: off until this profile starts its career"); }
                else { Toast("Finish the prologue first - co-op starts in free roam", true); LOG("Co-op: off - this profile is still in the prologue / career not started"); }
            }
            if (g_coopHere) toldHere = false;     // said again if it comes back (a new profile)
            if (st.connected && profilesKnown && g_coopHere && g_inPrologue && peerSnap.valid && !peerPro.supported && !toldOld) {
                toldOld = true;
                Toast("The other player's MW Together is older - co-op starts after the prologue", true);
                LOG("Co-op: off - we are in the prologue and the other player's build has no prologue co-op");
            }
            if (st.connected && profilesKnown && g_coopHere && peerAllowed && peerSnap.valid && peerPro.supported && !phaseOk && !peerPro.inPrologue && !toldPeer) {
                toldPeer = true;
                Toast((st.peerName.empty() ? std::string("The other player") : st.peerName) +
                      (peerPro.noCareer ? " hasn't started a career yet - co-op begins with its first race"
                       : Prologue::DrivingToMia(g_inPrologue, g_prologueStep) ? " is past the prologue - drive to Mia (GPS) to play together"
                       : " is past the prologue - co-op starts when you are too"), !peerPro.noCareer);
                LOG("Co-op: off - we are in the prologue, the other player is past it");
            }
            // (not while both are in the prologue: their first state may still say "not allowed" for a moment)
            bool bothInPrologue = g_inPrologue && peerPro.supported && peerPro.inPrologue;
            if (st.connected && profilesKnown && g_coopHere && !bothInPrologue && !peerPro.noCareer && (!peerAllowed || (peerSnap.valid && !phaseOk && peerPro.inPrologue)) && !toldPeer && !(g_inPrologue && !peerPro.supported)) {
                toldPeer = true;
                Toast((st.peerName.empty() ? std::string("The other player") : st.peerName) + (Prologue::DrivingToMia(peerPro.inPrologue, peerPro.step) ? " hasn't met Mia yet - co-op starts when they do" : " is still in the prologue - co-op starts when they reach free roam"), true);
                LOG("Co-op: off - the other player is still in the prologue");
            }
            if (!st.connected) toldPeer = false;
            {   // one-way connection: we hear them, they don't hear us (their firewall / VPN), or nobody answers
                static bool toldOneWay = false, toldNoAnswer = false; static DWORD inGameSince = 0;
                DWORD now = GetTickCount();
                if (!st.connected) toldOneWay = false;
                else if (!toldOneWay && now - st.connectedTick > 10000 && now - st.peerHearsUsTick > 10000) {
                    toldOneWay = true;
                    std::string who = st.peerName.empty() ? std::string("The other player") : st.peerName;
                    Toast(who + " doesn't receive your game - allow UDP " + std::to_string(g_cfg.port) + " in their PC's firewall", true);
                    LOG("Net: one-way - we receive the other player, they don't receive us (their firewall / VPN blocks UDP %d)", g_cfg.port);
                }
                if (g_gameOk && Game::GameFlowState() == 6) { if (!inGameSince) inGameSince = now; } else inGameSince = 0;
                if (st.connected) toldNoAnswer = false;
                else if (!g_cfg.isHost && !toldNoAnswer && !Net::VersionMismatch()[0] && inGameSince && now - inGameSince > 20000) {
                    toldNoAnswer = true;
                    Toast("No answer from the host - check the host's IP and allow UDP " + std::to_string(g_cfg.port) + " in this PC's firewall", true);
                    LOG("Net: no answer from the host %s - wrong IP, or a firewall blocks UDP %d", g_cfg.peerIp.c_str(), g_cfg.port);
                }
            }
            {   // careers at different Blacklist rivals: say so once (the rival screens and milestones differ then)
                // only a lasting difference: after beating a rival together the two careers move on a few seconds
                // apart (the win, the rival's screens, the autosave) - said then, it told the player to beat a rival
                // they had just beaten. So: both in free roam, out of any event, and still different 30 s later.
                static int toldMine = -1, toldTheirs = -1; static DWORD diffSince = 0;
                static uint32_t nextLook = 0;
                const Net::Snapshot& ps = Net::Latest();
                int mine = g_gameOk ? Game::CareerBin() : 0, theirs = ps.valid ? ps.s.pad[2] : 0;
                bool calm = g_gameOk && Game::GameFlowState() == 6 && !Game::CurrentEventHash() && ps.valid && ps.s.eventHash == 0 && ps.s.gameFlowState == 6;
                bool differ = st.connected && linked && mine >= 1 && mine <= 15 && theirs >= 1 && theirs <= 15 && mine != theirs && calm;
                if (!differ) diffSince = 0; else if (!diffSince) diffSince = GetTickCount();
                if (differ && GetTickCount() - diffSince > 30000 &&
                    (mine != toldMine || theirs != toldTheirs)) {
                    toldMine = mine; toldTheirs = theirs;
                    std::string who = st.peerName.empty() ? std::string("The other player") : st.peerName;
                    Toast(who + " is at Blacklist #" + std::to_string(theirs) + ", you are at #" + std::to_string(mine) +
                          (mine > theirs ? " - beat your rival to catch up" : " - they need to beat their rival to catch up"), true);
                    LOG("Career: different rivals - ours #%d, theirs #%d", mine, theirs);
                }
            }
            // say when it changes: off -> on (both past the prologue) and on -> off
            static int lastLinked = -1;
            int nowLinked = st.connected ? (linked ? 1 : 0) : -1;
            if (nowLinked != lastLinked) {
                if (nowLinked == 1 && lastLinked == 0) {
                    Toast("Co-op on - " + (st.peerName.empty() ? std::string("the other player") : st.peerName) + " is in your world now");
                    LOG("Co-op: on - both in the same part of the career (%s)", g_inPrologue ? "the prologue" : "past the prologue");
                } else if (nowLinked == 0) {
                    LOG("Co-op: off (%s)", !g_coopHere ? "this profile is in the prologue" : "the other player is in the prologue");
                }
                lastLinked = nowLinked;
            }
            g_coopStatus = !st.connected ? "" : !g_coopHere ? "off - finish the prologue first" : !peerAllowed ? "off - the other player is in the prologue"
                         : !phaseOk ? (g_inPrologue ? "off - you are in the prologue, the other player is past it" : "off - the other player is in the prologue") : "";
        }
        { Perf::Scope perfGhost(Perf::Ghost);
        if (netTicks && g_gameOk) Game::UpdateExtras();
        if (netTicks && g_gameOk) Game::TiresTick(Game::CurrentEventHash());
        if (g_netOk && g_gameOk && linked) {
            ghostStatus = Game::UpdateGhost(Net::Latest(), Net::Previous(), g_ghostOn && g_cfg.ghostEnabled);
            {   // the log says why the other car isn't there (the overlay may be hidden)
                static std::string lastGhost; static DWORD lastAt = 0;
                if (ghostStatus.rfind("waiting", 0) == 0 && ghostStatus != lastGhost && GetTickCount() - lastAt > 3000) {
                    const Net::Snapshot& ps = Net::Latest();
                    LOG("Ghost: %s | peer state %s, hasCar %d, flow %d, co-op allowed there %d",
                        ghostStatus.c_str(), ps.valid ? "yes" : "none", ps.valid ? ps.s.hasCar : -1, ps.valid ? ps.s.gameFlowState : -1, ps.valid ? ps.s.pad[1] : -1);
                    lastAt = GetTickCount();
                }
                if (ghostStatus != lastGhost) lastGhost = ghostStatus;
            }
        } else if (g_gameOk) {
            Game::ReleaseGhost();
        }
        }
        { Perf::Scope p(Perf::Traffic); if (netTicks && g_gameOk) Game::TrafficTick(linked, Net::Latest()); }
        { Perf::Scope p(Perf::Pursuit); if (netTicks && g_gameOk) Game::PursuitTick(linked, Net::Latest()); }
        if (g_gameOk) Game::LbRowsTick();
        if (netTicks && g_gameOk) Game::CribTick(linked && Net::Stats().connected);
        { Perf::Scope p(Perf::Marker); if (g_gameOk) Game::MarkerTick(g_netOk && linked && Net::Stats().connected); }
        { Perf::Scope p(Perf::Pursuit); if (netTicks && g_gameOk) Game::RoadblockTick(linked && Net::Stats().connected); }
        { Perf::Scope perfRules(Perf::Rules);
        if (netTicks && g_gameOk) Game::EventTick(linked);
        if (netTicks && g_gameOk) Game::CoopRulesTick(linked);
        if (netTicks && g_gameOk) Game::HornTick(linked);
        if (netTicks && g_gameOk) Game::WeatherTick(linked);
        if (netTicks && g_gameOk) Game::FollowTick(linked);
        if (netTicks && g_gameOk) Game::PauseRuleTick(linked);
        if (g_gameOk) Game::AutopilotTick();
        if (netTicks && g_gameOk) Game::NisTick(linked);
        if (netTicks && g_gameOk) Game::StoryTick(linked);
        if (netTicks && g_gameOk) Game::CoopWinTick(linked, Net::Latest());
        if (g_gameOk) Game::AutoSaveTick();
        if (g_gameOk) Game::DragSteerTick();
        Macro::Tick();
        }

        // --- join / leave notices ---
        {
            static bool wasConnected = false;
            static Notice::JoinNotice join;   // one "<name> joined", once their hello brought the name
            static std::string lastPeer;
            if (st.connected && !st.peerName.empty()) lastPeer = st.peerName;
            std::string joined = Notice::JoinTick(join, st.connected, st.peerName, GetTickCount());
            if (!joined.empty()) Toast(joined);
            if (st.connected != wasConnected) {
                if (!st.connected && g_netOk) Toast((lastPeer.empty() ? std::string("The other player") : lastPeer) + (Net::PeerSaidBye() ? " left" : " lost connection"), true);   // not after our own Stop
                wasConnected = st.connected;
            }
        }
        {   // 3+ players: the same for each other player
            static Notice::JoinNotice xJoin[MAX_PLAYERS];
            static bool xWas[MAX_PLAYERS] = {};
            static std::string xLast[MAX_PLAYERS];
            for (int k = 0; k < MAX_PLAYERS; ++k) {
                if (k == Net::PrimarySlot() || k == Net::SelfSlot()) continue;
                bool c = g_netOk && (g_cfg.isHost || st.connected) && Net::ExtraConnected(k);   // (the host keeps the others when the primary drops)
                std::string name = c ? Net::ExtraName(k) : "";
                if (!name.empty()) xLast[k] = name;
                std::string joined = Notice::JoinTick(xJoin[k], c, name, GetTickCount(), Notice::JoinNameWaitMs, "A player");
                if (!joined.empty()) Toast(joined);
                if (xWas[k] && !c && (g_cfg.isHost ? g_netOk : st.connected) && !Net::ExtraBecamePrimary(k)) Toast((xLast[k].empty() ? std::string("A player") : xLast[k]) + " left", true);   // (all at once when we go: that has its own notice)
                if (!c) xLast[k].clear();
                xWas[k] = c;
            }
        }
        {   // connected from the menus while another player is racing: say so - nothing here joins or presses anything
            static ExitUtil::BusyNotice busy[MAX_PLAYERS];
            for (int k = 0; k < MAX_PLAYERS; ++k) {
                bool primary = k == Net::PrimarySlot();
                if (k == Net::SelfSlot() && !primary) continue;
                bool c = primary ? st.connected : Net::ExtraConnected(k);
                const Net::Snapshot& p = primary ? Net::Latest() : Net::ExtraLatest(k);
                if (g_gameOk && ExitUtil::PeerBusyInMenuTick(busy[k], c, Game::GameFlowState(), p.valid,
                        p.valid ? p.s.gameFlowState : 0, p.valid ? p.s.eventHash : 0, p.valid && p.s.inRace && !p.s.finished)) {
                    std::string name = primary ? st.peerName : Net::ExtraName(k);
                    Toast((name.empty() ? std::string("The other player") : name) + " is in an event - you'll go together in the next one");
                    LOG("Co-op: connected in the menus while %s is in an event (%08X) - waiting", primary ? "the other player" : Net::ExtraName(k), p.s.eventHash);
                }
            }
        }
        // --- another player is in an event while we roam (or back): say so ---
        // Debounced: the new state must hold for 3 s while we have been roaming for 3 s, so the
        // start and end of a shared event (both switch within moments) say nothing.
        {
            static int shown[MAX_PLAYERS], pending[MAX_PLAYERS];
            static bool init = false;
            if (!init) { init = true; for (int k = 0; k < MAX_PLAYERS; ++k) shown[k] = pending[k] = -1; }
            static uint32_t pendingAt[MAX_PLAYERS] = {}, meRacingAt = 0;
            uint32_t nowT = GetTickCount();
            bool meRacing = (haveLocal && local.inRace) || Game::CurrentEventHash() != 0;   // also while loading into an event
            if (meRacing || !haveLocal) meRacingAt = nowT;
            for (int k = 0; k < MAX_PLAYERS; ++k) {
                bool primary = k == Net::PrimarySlot();
                if (k == Net::SelfSlot() && !primary) continue;
                const Net::Snapshot& pr = primary ? Net::Latest() : Net::ExtraLatest(k);
                if (primary ? !st.connected : !Net::ExtraConnected(k)) { shown[k] = pending[k] = -1; }
                else if (pr.valid && pr.s.hasCar && pr.s.gameFlowState == 6) {     // only clear samples count
                    int v = (pr.s.inRace && !pr.s.finished) ? 1 : 0;   // finished = on the results screen, not racing
                    if (shown[k] < 0) shown[k] = v;
                    if (v != pending[k]) { pending[k] = v; pendingAt[k] = nowT; }
                    if (pending[k] != shown[k] && nowT - pendingAt[k] > 3000 && nowT - meRacingAt > 3000) {
                        shown[k] = pending[k];
                        std::string name = primary ? st.peerName : Net::ExtraName(k);
                        std::string who = name.empty() ? std::string("The other player") : name;
                        Toast(shown[k] ? who + " is in a race - you'll go together in the next event" : who + " is back in free roam", false,
                              shown[k] ? Game::IconTimer : Game::IconNone);
                    }
                }
            }
        }
        std::string who;
        if (g_gameOk && Game::TakeRestartIgnoredNotice(&who)) Toast((!who.empty() ? who : st.peerName.empty() ? std::string("Your partner") : st.peerName) + " restarted the race - press Restart to race again");
        {   // connection problems the player should know about (shown once per message)
            static std::string lastErr;
            std::string ne = (!st.connected && !Net::VersionMismatch()[0]) ? Net::LastError() : "";   // also a failed start; a version mismatch has its own warning
            if (ne != lastErr) { if (!ne.empty()) Toast("Can't connect: " + ne, true); lastErr = ne; }
        }
        {   // waiting on the grid for the other player
            static std::string lastStart;
            std::string ss = g_gameOk ? Game::StartStatus() : "";
            if (ss != lastStart) { if (!ss.empty()) Toast(ss); lastStart = ss; }
        }
        {   // cutscene skip votes
            static std::string lastNis;
            std::string ns = g_gameOk ? Game::NisStatus() : "";
            if (ns != lastNis) { if (!ns.empty()) Toast("Cutscene: " + ns); lastNis = ns; }
        }
        {   // the other player's story scene (wait / watch along)
            static std::string lastStory;
            std::string ss = g_gameOk ? Game::StoryStatus() : "";
            if (ss != lastStory) { if (!ss.empty()) Toast(ss); lastStory = ss; }
        }
        if (g_gameOk) Game::NoticeTick();
        if (g_gameOk) Game::VersionWarning(g_netOk ? Net::VersionMismatch() : "");   // the whole time, in the game's own UI
        // --- overlay text (rebuild ~5x per second, texture upload is not free) ---
        uint32_t now = GetTickCount();
        Perf::Scope perfOverlay(Perf::Overlay);
        if (Overlay::IsVisible() && now - g_lastOverlay > 200) {
            g_lastOverlay = now;
            char buf[1024];
            std::string s;
            sprintf_s(buf, "MW Together %s  [%s]  F8: hide  ghost %s\n", MWT_VERSION,
                      g_cfg.isHost ? "HOST" : "CLIENT", g_ghostOn ? "ON" : "OFF");
            s += buf;

            if (!g_netOk) {
                sprintf_s(buf, "Network ERROR: %s\n", Net::LastError());
            } else if (st.connected) {
                sprintf_s(buf, "Connected: %s (%s)  ping %d ms  in/out %u/%u\n",
                          st.peerName.empty() ? "?" : st.peerName.c_str(), st.peerAddr.c_str(),
                          st.pingMs, st.packetsIn, st.packetsOut);
            } else if (g_cfg.isHost) {
                sprintf_s(buf, "Waiting for player on UDP port %d...\n", g_cfg.port);
            } else {
                sprintf_s(buf, "Connecting to %s:%d...\n", g_cfg.peerIp.c_str(), g_cfg.port);
            }
            s += buf;
            // why we are not connected, when the network told us (other mod version, our own address)
            if (g_netOk && !st.connected && Net::LastError()[0]) { s += "Problem: "; s += Net::LastError(); s += "\n"; }

            int flow = Game::GameFlowState();
            sprintf_s(buf, "Game: %s (%d)\n", FlowName(flow), flow);
            s += buf;
            if (haveLocal) {
                sprintf_s(buf, "You:  pos %.1f %.1f %.1f  %.0f km/h\n", local.pos[0], local.pos[1], local.pos[2], local.speedMps * 3.6f);
                s += buf;
            }
            const Net::Snapshot& r = Net::Latest();
            if (st.connected && r.valid) {
                if (r.s.hasCar)
                    sprintf_s(buf, "Peer: pos %.1f %.1f %.1f  %.0f km/h\n", r.s.pos[0], r.s.pos[1], r.s.pos[2], r.s.speedMps * 3.6f);
                else
                    sprintf_s(buf, "Peer: not driving (%s)\n", FlowName(r.s.gameFlowState));
                s += buf;
            }
            s += "Ghost: " + ghostStatus + "\n";
            if (st.connected && flow == 6) {
                char tb[96];
                if (g_cfg.isHost) sprintf_s(tb, "Traffic: sending %d cars, %d mirror cars\n", Game::TrafficSentCount(), Game::TrafficCount());
                else sprintf_s(tb, "Traffic: %s, %d mirror cars\n", Game::TrafficSuppressed() ? "host's" : "own", Game::TrafficCount());
                s += tb;
            }
            s += std::string("AutoStart: ") + AutoStart::Status() + "\n";
            if (Game::NisStatus()[0]) s += std::string("Cutscene: ") + Game::NisStatus() + "\n";
            if (g_gameOk && Game::StoryStatus()[0]) s += std::string("Story: ") + Game::StoryStatus() + "\n";
            if (g_coopStatus[0]) s += std::string("Co-op: ") + g_coopStatus + "\n";
            if (Game::EventStatus()[0]) s += std::string("Event: ") + Game::EventStatus() + "\n";
            if (flow == 3 && FEScreens::Current()[0]) s += std::string("Screen: ") + FEScreens::Current() + "\n";
            if (!g_spawnMsg.empty()) s += "Spawn test (F10/F11): " + g_spawnMsg + "\n";
            s += Game::DebugInfo();
            s += Perf::Summary();
            Overlay::SetText(s);
        }
    }
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);

        GetModuleFileNameA(mod, g_dir, MAX_PATH);
        char* slash = strrchr(g_dir, '\\');
        if (slash) slash[1] = 0;

        std::string logPath = std::string(g_dir) + "MWTogether.log";
        std::string iniPath = std::string(g_dir) + "MWTogether.ini";
        // renamed from CoopMod: carry the old settings over once
        if (GetFileAttributesA(iniPath.c_str()) == INVALID_FILE_ATTRIBUTES)
            CopyFileA((std::string(g_dir) + "CoopMod.ini").c_str(), iniPath.c_str(), TRUE);
        // first start: the release ships MWTogether.default.ini, so an update never overwrites your settings
        if (GetFileAttributesA(iniPath.c_str()) == INVALID_FILE_ATTRIBUTES)
            CopyFileA((std::string(g_dir) + "MWTogether.default.ini").c_str(), iniPath.c_str(), TRUE);
        Log::Init(logPath.c_str());
        LOG("NFS MW Together %s loading (dir %s)", MWT_VERSION, g_dir);

        g_cfg.Load(iniPath.c_str());
        Together::Init(iniPath.c_str());
#ifndef MWT_DEVTOOLS
        if (g_cfg.testKeys) LOG("Debug: TestKeys=1 has no effect - this is a release build without test keys and commands");
        if (!g_cfg.iniFile.empty()) {
            const char* ini = g_cfg.iniFile.c_str();
            if (GetPrivateProfileIntA("Start", "SkipLoadComplete", 0, ini) != 0)
                LOG("Start: SkipLoadComplete=1 has no effect - this is a release build (dev only)");
            if (GetPrivateProfileIntA("Window", "StartInBackground", 0, ini) != 0)
                LOG("Window: StartInBackground=1 has no effect - this is a release build (dev only)");
            if (GetPrivateProfileIntA("Debug", "AutoPilot", 0, ini) != 0)
                LOG("Debug: AutoPilot=1 has no effect - this is a release build (dev only)");
        }
#endif
        Net::SetDataDir(g_dir);
        Game::SetDataDir(g_dir);

        // Front-end tweaks (code patches; applied before any menu exists, only if the bytes match v1.3).
        Perf::Enable(g_cfg.perf);
        g_prevForeground = GetForegroundWindow();
        Game::InstallBootPatches();
        Game::InstallCarPoolSize();        // before the game sizes its heaps
        Game::InstallFastMemSize();        // before the game's first small allocation
        Game::InstallExitWatch(false);     // log why the game quits (and keep a stale WM_QUIT from quitting it)
        InstallCrashDialog();
        Pad::InstallHooks();               // controller bindings guard (before the game creates its input devices)
        SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* e) -> LONG {
            LOG("CRASH: exception %08X at %p", (unsigned)e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress);
            Game::LogFault("CRASH", e);
            return EXCEPTION_CONTINUE_SEARCH;
        });
        if (g_cfg.runInBackground) {
            // message pump: always PeekMessage, never block in GetMessage while the window is inactive
            const uint8_t orig[2] = { 0x74, 0x0E }, patch[2] = { 0x90, 0x90 };
            LOG("Coop: keep running in background %s", Mem::PatchBytes(0x6C2245, orig, patch, 2) ? "enabled" : "NOT patched (bytes differ)");
        }
        g_ghostOn = g_cfg.ghostEnabled;
        Overlay::SetVisible(g_cfg.showOverlay);
        LOG("Config: mode=%s hostip=%s port=%d name=%s", g_cfg.isHost ? "host" : "client",
            g_cfg.peerIp.c_str(), g_cfg.port, g_cfg.playerName.c_str());

        // Sanity check: v1.3 speed.exe has its entry point at 0x7C4040.
        // (Patching the IAT is just a memory write, safe inside DllMain.)
        Overlay::SetText("MW Together " MWT_VERSION " loading...");
        Overlay::SetFrameCallback(&OnFrame);
        Overlay::SetCloseCallback([]() { if (g_gameOk) Game::CinematicCamsRestore(); if (g_netOk) Net::SendBye(); });
        if (!Input::InstallHooks())
            LOG("Failed to hook DirectInput - AutoStart disabled");
        if (!Overlay::InstallHooks())
            LOG("Failed to install D3D hooks - overlay and frame tick disabled");
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_gameOk) Game::CinematicCamsRestore();
        if (g_netOk) Net::Shutdown();
    }
    return TRUE;
}
