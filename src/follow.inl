// Included from game.cpp (after stream.inl, coopwin.inl).
// ---------------------------------------------------------------------------
// Going together to a Blacklist pursuit (milestone / bounty, started from the Blacklist screen): the game
// asks "start?" (InGameDialog.fng) and then moves the player's car to the pursuit's start. The player who
// started it sends where they were moved; the other player's game loads the world there and puts their car
// behind them, a little to the left, facing the same way, and a pursuit starts on them there too (each
// player's own: the sender's Blacklist pursuit, a plain one for the one who came along).
// ([Coop] JoinBlacklistPursuits, off by default since 12 Dec: only the player who starts it goes)
// ---------------------------------------------------------------------------
namespace {
    struct FollowTarget { bool pending = false; float pos[3], fwd[3], right[3], quat[4]; DWORD loadAt = 0, moveAt = 0; };
    FollowTarget g_follow;
    DWORD g_followChaseAt = 0, g_followChaseUntil = 0;   // we came along: start our pursuit there (tries until then)

    void ArmFollowChase(DWORD now, const char* how) {
        g_followChaseAt = now + 1000; g_followChaseUntil = now + 15000;
        LOG("Follow: %s - a pursuit starts on us there too", how);
    }
    // the pursuit on us, once we are next to the other player at their Blacklist pursuit (the game may start
    // none while no cop is around yet: tried again every 3 s for 15 s)
    void FollowChaseTick(DWORD now) {
        if (!g_followChaseAt || (int)(now - g_followChaseAt) < 0) return;
        if (g_localChased || Game::CurrentEventHash() || (int)(now - g_followChaseUntil) > 0) {
            LOG("Follow: %s", g_localChased ? "our pursuit runs at their Blacklist pursuit" : Game::CurrentEventHash() ? "in an event now - no pursuit started" : "no pursuit came - given up");
            g_followChaseAt = 0;
            return;
        }
        g_followChaseAt = now + 3000;
        bool ok = DebugForcePursuitImpl();
        LOG("Follow: starting a pursuit on us at the other player's Blacklist pursuit - %s", ok ? "requested" : "no cop manager");
    }

    // A dialog and then a long jump is also the map's "go to the safe house" (and leaving it): only a jump
    // that a pursuit on us follows within 10 s is a Blacklist pursuit. The other player is asked then.
    void FollowSenderTick(void* me) {
        static DWORD dialogAt = 0, jumpAt = 0; static float last[3], jumpTo[3]; static bool haveLast = false; static float jumpDist = 0;
        DWORD now = GetTickCount();
        static uint32_t nextLook = 0;
        if (Tick::Every(now, nextLook, 100) && FEScreens::IsPushed("InGameDialog.fng")) dialogAt = now;
        void* rb = RigidBodyOf(me);
        if (!rb) { haveLast = false; return; }
        const float* p = RB_GetVec(rb, RB_GetPosition);
        if (haveLast && Dist(last, p) > 300.f && dialogAt && now - dialogAt < 6000 && !Game::CurrentEventHash()) {
            jumpAt = now; jumpDist = Dist(last, p); dialogAt = 0; memcpy(jumpTo, p, 12);
        }
        // a Blacklist pursuit starts where it put us; a patrol that spots us after driving off (out of the safe
        // house, after a map jump) is not one
        if (jumpAt && Dist(jumpTo, p) > 150.f) { jumpAt = 0; LOG("Follow: moved %.0f m after a dialog, then drove off - not a Blacklist pursuit, not shared", jumpDist); }
        if (jumpAt && now - jumpAt > 10000) { jumpAt = 0; LOG("Follow: moved %.0f m after a dialog, but no pursuit followed (safe house, map jump) - not shared", jumpDist); }
        if (jumpAt && g_localChased && !Game::CurrentEventHash()) {
            float f[3], r[3];
            VCall<void(__thiscall*)(void*, float*)>(rb, 13)(rb, f);
            VCall<void(__thiscall*)(void*, float*)>(rb, 14)(rb, r);
            const float* q = RB_GetVec(rb, RB_GetOrientation);
            Net::SendFollow(p, f, r, q);
            jumpAt = 0;
            LOG("Follow: moved %.0f m after the Blacklist dialog and a pursuit started - asking the other player to come along", jumpDist);
        }
        memcpy(last, p, 12); haveLast = true;
    }

    void FollowReceiverTick(void* me) {
        if (!g_follow.pending) return;
        DWORD now = GetTickCount();
        void* rb = RigidBodyOf(me);
        if (!rb || Game::CurrentEventHash() || now - g_follow.loadAt > 30000) { g_follow.pending = false; return; }
        Game::CloseInGameOverlays();   // peel menus during the world load, so the move finds a clear HUD
        float spot[3];
        for (int i = 0; i < 3; ++i) spot[i] = g_follow.pos[i] - g_follow.fwd[i] * 8.f - g_follow.right[i] * 3.f;
        spot[1] += 0.5f;
        if (Dist(RB_GetVec(rb, RB_GetPosition), g_follow.pos) < 150.f) {   // already there
            g_follow.pending = false;
            ArmFollowChase(now, "already within 150 m of the other player's Blacklist pursuit");
            return;
        }
        if ((int)(now - g_follow.moveAt) < 0) return;                       // the world there is still loading
        // a pause / map / SMS / Blacklist screen still open: close it first (the HUD after Back / unpause)
        if (Game::CloseInGameOverlays() && now - g_follow.moveAt < 8000) return;
        float zero[3] = { 0, 0, 0 };
        g_testJumpOkUntil = now + 500;
        RB_SetVec(rb, RB_SetPosition, spot); RB_SetVec(rb, RB_SetLinearVelocity, zero); RB_SetVec(rb, RB_SetAngularVelocity, zero);
        VCall<void(__thiscall*)(void*, const float*)>(rb, RB_SetOrientationQuat)(rb, g_follow.quat);
        g_follow.pending = false;
        ArmFollowChase(now, "moved behind the other player to their Blacklist pursuit");
    }
    void FollowTickSafe(bool linked) {
        __try {
            void* me = LocalVehicle();
            if (!me || Game::GameFlowState() != 6) return;
            if (linked) FollowSenderTick(me);   // always told: each receiver decides (JoinBlacklistPursuits)
            if (linked) FollowReceiverTick(me);
            if (linked) FollowChaseTick(GetTickCount()); else g_followChaseAt = 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) { g_follow.pending = false; g_followChaseAt = 0; }
    }
}

#ifdef MWT_DEVTOOLS
// test 'followtest': send the other players "I was moved to a Blacklist pursuit here" from where our car is
// (the packet a real Blacklist pursuit start sends), so the receiving side can be checked without the menus
static const char* DebugFollowSendRaw() {
    __try {
        void* rb = RigidBodyOf(LocalVehicle());
        if (!rb || !g_coopLinked) return "not linked / no car";
        float f[3], r[3];
        VCall<void(__thiscall*)(void*, float*)>(rb, 13)(rb, f);
        VCall<void(__thiscall*)(void*, float*)>(rb, 14)(rb, r);
        Net::SendFollow(RB_GetVec(rb, RB_GetPosition), f, r, RB_GetVec(rb, RB_GetOrientation));
        return "follow sent";
    } __except (EXCEPTION_EXECUTE_HANDLER) { return "exception"; }
}
std::string Game::DebugFollowSend() { return DebugFollowSendRaw(); }
#endif
void Game::FollowTick(bool linked) { if (g_ok) FollowTickSafe(linked); }
void Game::InstallFollow() {
    Net::OnFollow = [](const float* pos, const float* fwd, const float* right, const float* quat) {
        if (!g_coopLinked || Game::GameFlowState() != 6 || Game::CurrentEventHash()) return;
        if (!g_cfg.followToPursuits) {   // only they go: we stay and keep playing (and see them there as usual)
            LOG("Follow: %s went to a Blacklist pursuit - we stay here (JoinBlacklistPursuits=0)", SenderName().c_str());
            const char* who = Net::SlotName(Net::PacketFrom());
            Game::QueueNotice((who[0] ? std::string(who) : std::string("The other player")) + " started a Blacklist pursuit", false, Game::IconCops);
            return;
        }
        memcpy(g_follow.pos, pos, 12); memcpy(g_follow.fwd, fwd, 12); memcpy(g_follow.right, right, 12); memcpy(g_follow.quat, quat, 16);
        g_follow.loadAt = GetTickCount(); g_follow.moveAt = g_follow.loadAt + 4000; g_follow.pending = true;
        StreamHoldAt(pos, 20000);                                            // load the world there first
        LOG("Follow: %s went to a Blacklist pursuit - loading the world there, moving in 4 s", SenderName().c_str());
        const char* who = Net::SlotName(Net::PacketFrom());
        Game::QueueNotice((who[0] ? std::string(who) : std::string("The other player")) + " started a Blacklist pursuit", false, Game::IconCops);
    };
}
