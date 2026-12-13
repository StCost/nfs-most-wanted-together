#pragma once
// Pursuits in co-op: the decisions that don't need the game, so the test suite covers them
// (tests\test_pursuit.cpp). pursuit.inl reads the game, asks these, and does what they say.
//
// Each player has their own pursuit, as in the plain game: heat, cooldown, escape, bust, bounty and
// milestones are that player's own. The cops are one world: the other players' cops (copies here, driven by
// their games) spot us, ram us and bust us as ours would, ramming one starts a pursuit on us, and the cops
// of our pursuit go after whichever chased player is closer. A free player sees the others' chases on the
// minimap and gets the "spotted" notice; their pursuit bars show once we are chased too.
#include <cstdint>
#include "net.h"

namespace SharedPursuit {
    // The game's own limit: a pursuit sees its perpetrator while some cop saw them in the last 7 s
    // (AIPursuit::OnTask compares the time since seen with the float at 0x890858 = 7.0).
    constexpr float SEEN_LIMIT_S = 7.0f;
    // A mirrored in-pursuit cop counts as seeing the local player when it is close enough in the
    // LOCAL world (the copy's interpolated body, not the owner's remote coordinates or a traffic id).
    constexpr float PEER_COP_SEES_PLAYER_M = 45.f;
    inline bool PeerCopSeesPlayer(bool isCop, bool inPursuit, const float* copPos, const float* playerPos,
                                  float maxDist = PEER_COP_SEES_PLAYER_M) {
        if (!isCop || !inPursuit || !copPos || !playerPos || !(maxDist > 0.f)) return false;
        float dx = copPos[0] - playerPos[0], dy = copPos[1] - playerPos[1], dz = copPos[2] - playerPos[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (!(d2 == d2)) return false;
        return d2 <= maxDist * maxDist;
    }

    // ---- the other player's patrol cops ----------------------------------------------------------
    // Near the host the client spawns no patrol cops of its own (traffic.inl), so the patrol cops around
    // both players belong to one game, and only that game's player can draw their attention (the game's
    // own spotting knows only its own player). The other game decides for its player with the copy of
    // that cop, by the game's own rule (AICopManager 0x429EF0): a perpetrator a cop sees starts a pursuit
    // when faster than 29.06 m/s (the float at 0x891694, 65 mph) or at heat level 4 and up (recognised).
    constexpr float PATROL_SEES_M = 40.f;            // a patrol cop notices a car this close in front of it
    constexpr float PATROL_SEES_ANY_DIR_M = 15.f;    // ...or this close in any direction
    constexpr float PATROL_SPEEDING_MS = 29.056772f; // 0x891694
    constexpr int   PATROL_RECOGNISE_HEAT = 4;       // heat level (int of the heat) from which no speeding is needed
    // facing: cos of the angle between the cop's forward and the direction from the cop to the player
    inline bool PatrolCopSpotsPlayer(float dist, float facing, float speedMs, float heat = 0.f) {
        if (!(dist >= 0.f) || dist > PATROL_SEES_M) return false;
        if (!(dist <= PATROL_SEES_ANY_DIR_M || facing >= 0.f)) return false;
        return speedMs > PATROL_SPEEDING_MS || (heat == heat && (int)heat >= PATROL_RECOGNISE_HEAT);
    }

    // ---- the other player's cops while we are already wanted (chase or cooldown) ----------------------
    // Our game's pursuit only counts its own cops as seeing us, and the other game's cops are only copies
    // here, so a cop of theirs right next to us never kept us in the chase or ended our
    // cooldown. Their copy counts as seeing us by the same rules our game
    // uses for a patrol cop, without the speeding part (we are already wanted): a cop chasing there within
    // PEER_COP_SEES_PLAYER_M, a patrol one close in any direction or in front of it. Not in a hiding spot.
    inline bool PeerCopSpotsWanted(bool copInPursuit, float dist, float facing) {
        if (!(dist >= 0.f)) return false;
        if (copInPursuit) return dist <= PEER_COP_SEES_PLAYER_M;
        if (dist > PATROL_SEES_M) return false;
        return dist <= PATROL_SEES_ANY_DIR_M || facing >= 0.f;
    }
    // A ram of one of their cops counts as being seen for this long (ms).
    constexpr uint32_t PEER_COP_HIT_SEEN_MS = 1500;
    inline bool PeerCopKeepsUsSeen(bool inPursuit, bool hiding, bool engage, bool copSees, uint32_t sinceHitMs) {
        if (!inPursuit || hiding || !engage) return false;
        return copSees || sinceHitMs < PEER_COP_HIT_SEEN_MS;
    }

    // The minimap shows a cop of ours only while we are chased and once it is engaged with us (DrawCops 0x579E00:
    // IPursuitAI slot 35). The other player's cops (copies here, no IPursuitAI) follow the same rule: shown once
    // one of them has seen us (PeerCopSpotsWanted) in this pursuit, for PEER_COP_ENGAGED_MS after it last did -
    // not as soon as it exists or chases the other player. showAll: the game's own "all cops" switch (0x91CF00).
    constexpr uint32_t PEER_COP_ENGAGED_MS = 30000;
    inline bool PeerCopOnOurMap(bool showAll, bool chased, bool everSawUs, uint32_t sinceSawUsMs) {
        if (showAll) return true;
        return chased && everSawUs && sinceSawUsMs <= PEER_COP_ENGAGED_MS;
    }

    // ---- cops of our pursuit going after the other player ------------------------------------------
    // Each game's pursuit cops chase that game's player. When both are chased, a cop of ours that is
    // clearly closer to the other player's car goes after it (AITarget::Aquire), and comes back to us
    // once that player is far from it or we are clearly closer. At least one cop always stays on us.
    constexpr float RETARGET_RANGE_M = 60.f;    // the other player this close to the cop...
    constexpr float RETARGET_MARGIN_M = 10.f;   // ...and this much closer to it than we are
    constexpr float RELEASE_RANGE_M = 90.f;     // back on us when the other player is farther than this
    constexpr float RELEASE_MARGIN_M = 25.f;    // or when we are this much closer to the cop than they are
    inline bool CopChasesPeer(bool chasingPeerNow, float dMe, float dPeer) {
        if (!(dMe >= 0.f) || !(dPeer >= 0.f)) return false;   // unknown (NaN): stay on us
        if (chasingPeerNow) return dPeer <= RELEASE_RANGE_M && !(dMe + RELEASE_MARGIN_M < dPeer);
        return dPeer < RETARGET_RANGE_M && dPeer + RETARGET_MARGIN_M < dMe;
    }

    // The pursuit bar as the HUD shows it, for the other player's screen: kind 0 not chased, 1 the chase
    // (-100 busted .. +100 evade), 2 the cooldown (share done).
    constexpr float BUSTED_AT_S = 5.0f;
    struct Bar { int8_t value; uint8_t kind; };

    // The other player's cops are copies here with no AI, so our game's bust timer (AIPursuit +0xDC, busted past
    // BUSTED_AT_S) never counts them. One of them this close while we are this slow fills it as a cop of ours
    // would; away again (or moving) it drains, twice as fast.
    constexpr float PEER_COP_BUST_M = 12.f;
    constexpr float PEER_COP_BUST_SPEED = 8.f;     // m/s (~29 km/h)
    // Once pinned, a little more room before it lets go: the cop copy's pose jitters, and at the edge the meter
    // went up and down in turns.
    constexpr float PEER_COP_LET_GO_M = PEER_COP_BUST_M + 3.f;
    constexpr float PEER_COP_LET_GO_SPEED = PEER_COP_BUST_SPEED + 2.f;
    inline bool PeerCopPinsUs(float copDist, float speed, bool pinnedNow = false) {
        if (!(copDist >= 0.f)) return false;
        return pinnedNow ? copDist <= PEER_COP_LET_GO_M && speed < PEER_COP_LET_GO_SPEED
                         : copDist <= PEER_COP_BUST_M && speed < PEER_COP_BUST_SPEED;
    }
    // The meter the HUD shows (+1 busted .. -1 evaded) with their cop's bust time in it. The game's pursuit task
    // drains its own bust timer every ~0.4 s (it counts no cop of the other player), and we put ours back each
    // frame: the shown meter shook. The board gets at least our share, so it fills smoothly.
    inline float MeterWithPeerBust(float v, float peerBustS) {
        if (!(peerBustS > 0.f)) return v;
        float p = peerBustS / BUSTED_AT_S;
        if (p > 0.99f) p = 0.99f;
        return v > p ? v : p;
    }
    inline float PeerCopBustStep(float t, bool pinned, float dtS) {
        if (!(dtS > 0.f)) return t;
        if (dtS > 0.5f) dtS = 0.5f;                  // a hitch (pause, loading) is not seconds next to a cop
        t = pinned ? t + dtS : t - 2.f * dtS;
        return !(t > 0.f) ? 0.f : t > BUSTED_AT_S + 1.f ? BUSTED_AT_S + 1.f : t;
    }

    // The partner bar on the game's own meter (peerbar.inl). The meter's v runs +1 busted .. -1 evaded, so a
    // chase value on the wire (-100 busted .. +100 evade) is -value / 100.
    inline float Clamp(float f, float lo, float hi) { return !(f > lo) ? lo : f > hi ? hi : f; }
    inline float MeterV(int value) { return -Clamp((float)value, -100.f, 100.f) / 100.f; }
    // The other players' strips stacked under our meter, or above our COOLDOWN meter (peerbar.inl; HUD units, +y down, from our strip's top).
    // Every count, the same even gaps (the strip is kFull high, a thin one kThinH).
    constexpr float kBarFull = 5.f, kBarThinH = 2.5f, kBarGap = 3.f;
    // the k-th strip under our meter's place (0: in it)
    inline float StripDown(int k, float gap) { return k > 0 ? kBarFull + gap + (k - 1) * (kBarThinH + gap) : 0.f; }
    // the k-th thin strip ABOVE our meter's place (our COOLDOWN meter: its label panel is under the strip), up is minus
    inline float StripUp(int k, float gap) { return k > 0 ? -k * (kBarThinH + gap) : 0.f; }
    // Our backup timer panel (top kBackupAt under our strip's top) moves down with the stack: it keeps its own
    // distance to the strip above it (1.10.10 moved it only once the stack reached it, so with one or two players
    // it sat between our strip and theirs). At most kBackupRoom (the bottom of the screen); the gaps shrink to fit,
    // never below the distance left to the panel (7 strips: 1.3).
    constexpr float kBackupAt = 15.f, kBackupRoom = 18.f;
    inline float OwnGap(int m) {   // m strips under ours, then the panel: m + 1 gaps
        float g = (kBackupAt + kBackupRoom - kBarFull - m * kBarThinH) / (m + 1);
        return g < kBarGap ? g : kBarGap;
    }
    inline float BackupDown(int m, float gap) {   // m strips under ours
        if (m <= 0) return 0.f;
        float d = m * (kBarThinH + gap);
        return d < kBackupRoom ? d : kBackupRoom;
    }
    // a shown value easing toward the latest one (rate 1/s; 0 s = no step); jumps the last bit so it lands
    inline float FollowValue(float shown, float target, float dtS, float rate) {
        if (!(dtS > 0.f)) return shown;
        float k = dtS * rate; if (k > 1.f) k = 1.f;
        float v = shown + (target - shown) * k;
        return (v - target < 0.005f && target - v < 0.005f) ? target : v;
    }
    // PursuitBoard::Update's fill: each segment as a share of its full width; the far ones flash (ALERT) past
    // half, the middle mark pulses while |v| < 0.1
    struct ChaseFill { float bustFar, bustNear, evadeNear, evadeFar; bool bustAlert, evadeAlert, midPulse; };
    // Another player's COOLDOWN on their strip (bar kind 2, value 0..100 done): the same segments, filled from
    // the middle out to both ends (near first, then far), in the game's cooldown blue - the chase fills one side
    // only, so the two never look alike. wNear / wFar: the segments' full widths.
    constexpr uint32_t COOLDOWN_RGB = 0x7D7DFF;    // the game's own cooldown meter (HUD 0xCF817638: 125, 125, 255)
    struct CoolFill { float near_, far_; };        // 0..1 of each segment, the same on both sides
    inline CoolFill CooldownFill(int value, float wNear, float wFar) {
        float p = Clamp((float)value, 0.f, 100.f) / 100.f;
        float half = wNear + wFar;
        if (!(half > 0.f)) return { p, p };
        float len = p * half;
        CoolFill f;
        f.near_ = wNear > 0.f ? Clamp(len / wNear, 0.f, 1.f) : 1.f;
        f.far_ = wFar > 0.f ? Clamp((len - wNear) / wFar, 0.f, 1.f) : 1.f;
        return f;
    }
    inline ChaseFill ChaseMeterFill(float v) {
        ChaseFill f;
        f.bustFar = v > 0.5f ? (v - 0.5f) * 2.f : 0.f;
        f.bustNear = v > 0.5f ? 0.9f : v > 0.1f ? v * 2.f - 0.1f : 0.f;
        f.evadeNear = v < -0.5f ? 1.f : v < -0.1f ? v * -2.f - 0.1f : 0.f;
        f.evadeFar = v < -0.5f ? (v + 0.5f) * -2.f : 0.f;
        f.bustAlert = v > 0.5f; f.evadeAlert = v < -0.5f;
        f.midPulse = v < 0.1f && v > -0.1f;
        return f;
    }

    // From the game's own meter value (TimeUntilBusted: +1 busted .. -1 evaded); kind 2 only in the cooldown:
    // on the wire as -100 busted .. +100 evade, so older builds read it as before.
    inline Bar BarFromMeter(bool active, bool cooling, bool busted, float timeUntilBusted, float left, float need) {
        if (!active) return { 0, 0 };
        float t = timeUntilBusted == timeUntilBusted ? timeUntilBusted : 0.f;
        float v = busted ? 1.f : (t < 0.99f ? t : 0.99f);
        if (cooling) {
            float done = need > 0.f ? 1.f - left / need : 0.f;
            done = !(done > 0.f) ? 0.f : done > 1.f ? 1.f : done;
            return { (int8_t)(done * 100.f + 0.5f), 2 };
        }
        // (still in the chase, unseen long enough: TimeUntilBusted is already -1 there, 0x444907 - a full evade)
        if (v < -1.f) v = -1.f;
        float w = -v * 100.f;
        return { (int8_t)(w < 0.f ? w - 0.5f : w + 0.5f), 1 };
    }

    // ---- where the other players' cops engage us ---------------------------------------------------
    // Both in free roam, or both in the same event (Challenge Series, a career pursuit / milestone event, a
    // race with cops): their cops are around us there. A player in another event, in a menu or loading: no.
    enum class Place { None, FreeRoam, SameEvent };
    struct Where { bool inGame; uint32_t eventHash; bool racing; };
    inline Place SharedPlace(const Where& me, const Where& peer) {
        if (!me.inGame || !peer.inGame) return Place::None;
        if (!me.eventHash && !peer.eventHash && !me.racing && !peer.racing) return Place::FreeRoam;
        if (me.eventHash && me.eventHash == peer.eventHash) return Place::SameEvent;
        return Place::None;
    }
    // Open-world driving with cops: free roam, and a Challenge Series pursuit both of us are in (no opponents).
    // Not a race with cops, not another event.
    inline bool OpenWorldShared(bool localFreeRoam, Place place, bool pursuitChallenge) {
        return localFreeRoam || (place == Place::SameEvent && pursuitChallenge);
    }
    // The other players' bars (peerbar.inl) in an event: a race with cops hides the police HUD (the game's meter
    // flagged invisible, or no pursuit of ours), so theirs stay hidden too. A Challenge Series pursuit is driven
    // as in free roam - its meter flag says nothing there (1.10.8 showed no bar of the partner's in it at all).
    inline bool EventHidesPeerBars(bool inEvent, bool pursuitChallenge) {
        return inEvent && !pursuitChallenge;
    }
    // The other player's cops in an event both of us are in (a Challenge Series tollbooth or sprint, a
    // career race with cops): each game runs its own cops, and theirs are only mirrors here that the
    // game's own spotting never sees. So their cops engage us as in free roam: a chasing one close to
    // us or a patrol one we speed past starts a pursuit here, and so does ramming one. Never on the
    // results / win screens, in a cutscene or before the race has started (the start countdown).
    inline bool PeerCopsEngage(bool openWorld, Place place, bool resultsFreeze, bool cutscene, bool raceStarting) {
        if (resultsFreeze || cutscene) return false;
        if (openWorld) return true;
        return place == Place::SameEvent && !raceStarting;
    }
    // On the results / win / Continue screens of an event (our racer finished or is out, or a
    // PostRace screen is up) nobody drives: the pursuit must not move on - no bust meter, no new
    // pursuit, no spotting. (1.7.4: a player was busted on the win screen.)
    inline bool PursuitFrozenForResults(bool inEvent, bool localDone, bool resultsScreen) {
        return resultsScreen || (inEvent && localDone);
    }

    // ---- the other players' chases, seen by a player who is not in them ----------------------------------
    // A cop chasing the other player passes us: it notices us as the game's cops notice a car they pass - we
    // drive or speed, or our heat is already up. At heat 1 standing still (or crawling) it ignores us, also
    // while we are wanted (it doesn't keep us in the chase or end our cooldown then).
    constexpr float CHASING_COP_NOTICES_MS = 5.f;      // ~18 km/h: driving, not parked or crawling
    constexpr int   CHASING_COP_RECOGNISE_HEAT = 2;    // heat level from which a stopped car is recognised
    inline bool ChasingCopNotices(float speedMs, float heat) {
        if (!(speedMs == speedMs) || !(heat == heat)) return false;
        return speedMs >= CHASING_COP_NOTICES_MS || (int)heat >= CHASING_COP_RECOGNISE_HEAT;
    }
    // Their cops on our minimap: as the game shows a free player the cops of a chase around them, every cop
    // chasing there; the others as our own (only while we are chased and once it has seen us).
    inline bool PeerCopOnMap(bool showAll, bool chased, bool everSawUs, uint32_t sinceSawUsMs, bool copChasingThere) {
        if (copChasingThere) return true;
        return PeerCopOnOurMap(showAll, chased, everSawUs, sinceSawUsMs);
    }
    // The other players' pursuit bars only while we are chased ourselves (our meter on screen).
    inline bool PeerBarsShown(int ownMeter) { return ownMeter != 0; }
}
